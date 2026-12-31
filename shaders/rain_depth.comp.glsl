#version 460
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_EXT_ray_query : enable

#include "weather_common.glsl"

layout(local_size_x = 16, local_size_y = 16) in;

layout(set = 0, binding = 2) uniform FrameUBO {
    mat4 viewProj;
    vec4 cameraPos;
    vec4 lightDir;
    vec4 lightColor;
    vec4 frustumPlanes[6];
    vec4 screen;
    mat4 invViewProj;
    mat4 prevViewProj;
    mat4 viewProjUnjittered;
    mat4 prevViewProjUnjittered;
    mat4 view;
    mat4 prevView;
    vec4 jitterPixels;
    vec4 weatherTime;
    vec4 weatherWind;
    vec4 weatherSky;
    vec4 weatherFog;
    vec4 weatherExtra;
    vec4 weatherExtra2;
    vec4 pomParams0;
    vec4 pomParams1;
    vec4 pomParams2;
    vec4 weatherExtra3;
    vec4 weatherExtra4;
    vec4 weatherExtra5;
    vec4 lensParams0;
    vec4 lensParams1;
    vec4 lensParams2;
    vec4 lensParams3;
    vec4 lensParams4;
    vec4 terrainParams0;
    vec4 slice5Params0;
    vec4 slice5Params1;
    vec4 slice5Params2;
} frame;

layout(set = 0, binding = 0) uniform sampler2D textures[];
struct GpuMaterial {
    vec4 baseColorFactor;
    vec4 emissiveFactor;
    float metallicFactor;
    float roughnessFactor;
    uint baseColorTexture;
    uint metallicRoughnessTexture;
    uint normalTexture;
    uint occlusionTexture;
    uint emissiveTexture;
    uint reserved;
    uint heightTexture;
    uint pad1;
    uint pad2;
    uint pad3;
    uint altBaseColorTexture;
    uint altMetallicRoughnessTexture;
    uint altNormalTexture;
    uint altOcclusionTexture;
    uint altHeightTexture;
    uint alt2BaseColorTexture;
    uint alt2MetallicRoughnessTexture;
    uint alt2NormalTexture;
    uint alt2OcclusionTexture;
    uint alt2HeightTexture;
    uint alt3BaseColorTexture;
    uint alt3MetallicRoughnessTexture;
    uint alt3NormalTexture;
    uint alt3OcclusionTexture;
    uint alt3HeightTexture;
    uint pad4;
};
layout(std430, set = 0, binding = 1) readonly buffer MaterialBuffer { GpuMaterial materials[]; };
struct Vertex { float px, py, pz; float nx, ny, nz; float u, v; };
struct Instance {
    mat4 model;
    uint materialIndex;
    uint meshletStart;
    uint meshletCount;
    uint triangleBase;
    vec4 lodParams;
    vec4 damageParams;
    vec4 crackA;
    vec4 crackB;
    vec4 crackC;
    vec4 crackD;
    vec4 crackE;
    vec4 crackF;
    vec4 windParams;
};
layout(set = 1, binding = 0) readonly buffer VertexBuffer { Vertex vertices[]; };
layout(set = 1, binding = 1) readonly buffer IndexBuffer { uint indices[]; };
layout(set = 1, binding = 3) readonly buffer InstanceBuffer { Instance instances[]; };
layout(set = 1, binding = 23) readonly buffer TriangleMaterialBuffer { uint triangleMaterials[]; };
layout(set = 1, binding = 22) readonly buffer LightingBuffer {
    float sunDirectionX;
    float sunDirectionY;
    float sunDirectionZ;
    float sunIntensity;
    float sunColorR;
    float sunColorG;
    float sunColorB;
    float sunAngularRadius;
    float iblIntensity;
    float skyRotation;
    float giIntensity;
    float rtMaxDistance;
    int giSamplesPerPixel;
    uint flags;
    float temporalHistoryWeight;
    float debugView;
    float skyBlend;
    float skySunDirX;
    float skySunDirY;
    float skySunDirZ;
    float foliageTranslucency;
    float fabricSheen;
    float giShadowSampleCount;
    float skyMultiScatter;
    float skyDiscIntensity;
    float denoiserBlend;
} lighting;
#include "local_damage.glsl"

layout(set = 1, binding = 18) uniform accelerationStructureEXT tlas;
#include "rt_alpha.glsl"
layout(set = 1, binding = 48, r32f) uniform writeonly image2D rainDepthImage;
layout(std430, set = 1, binding = 52) writeonly buffer LensExposureBuffer {
    float camExposed;
    float pad0;
    float pad1;
    float pad2;
} lensExposure;

void main() {
    const ivec2 p = ivec2(gl_GlobalInvocationID.xy);
    const ivec2 sz = imageSize(rainDepthImage);
    if (p.x >= sz.x || p.y >= sz.y) {
        return;
    }
    const vec2 uv = (vec2(p) + 0.5) / vec2(sz);
    const vec2 xz = frame.cameraPos.xz + (uv - 0.5) * WEATHER_RAIN_MAP_EXTENT;
    const vec3 ro = vec3(xz.x, frame.cameraPos.y + 80.0, xz.y);
    const vec3 rd = vec3(0.0, -1.0, 0.0);
    float roofY = -10000.0;
    rayQueryEXT rq;
    rayQueryInitializeEXT(rq, tlas,
        gl_RayFlagsNoneEXT, // closest hit, alpha-tested per texel
        RT_MASK_ALL, ro, 0.001, rd, 200.0);
    RT_TRAVERSE(rq, ro, rd);
    if (rayQueryGetIntersectionTypeEXT(rq, true) != gl_RayQueryCommittedIntersectionNoneEXT) {
        roofY = ro.y - max(rayQueryGetIntersectionTEXT(rq, true), 0.0);
    }
    imageStore(rainDepthImage, p, vec4(roofY, 0.0, 0.0, 1.0));

    // Single-thread PCF camera sky-exposure probe for lens-drop accumulation.
    if (p.x == 0 && p.y == 0) {
        const float softness = max(frame.weatherExtra3.x, 0.0);
        float openSum = 0.0;
        float weightSum = 0.0;
        for (int dy = -1; dy <= 1; ++dy) {
            for (int dx = -1; dx <= 1; ++dx) {
                const float weight = (dx == 0 && dy == 0) ? 4.0 : ((dx == 0 || dy == 0) ? 2.0 : 1.0);
                const vec2 off = vec2(float(dx), float(dy)) * (softness / 3.0);
                const vec3 cro = vec3(frame.cameraPos.x + off.x, frame.cameraPos.y + 80.0,
                    frame.cameraPos.z + off.y);
                float cRoof = -10000.0;
                rayQueryEXT crq;
                rayQueryInitializeEXT(crq, tlas,
                    gl_RayFlagsNoneEXT, // closest hit, alpha-tested per texel
                    RT_MASK_ALL, cro, 0.001, rd, 200.0);
                RT_TRAVERSE(crq, cro, rd);
                if (rayQueryGetIntersectionTypeEXT(crq, true) !=
                    gl_RayQueryCommittedIntersectionNoneEXT) {
                    cRoof = cro.y - max(rayQueryGetIntersectionTEXT(crq, true), 0.0);
                }
                const float open = (cRoof > frame.cameraPos.y + 0.2) ? 0.0 : 1.0;
                openSum += open * weight;
                weightSum += weight;
            }
        }
        lensExposure.camExposed = openSum / max(weightSum, 1.0);
    }
}
