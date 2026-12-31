#version 460
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_EXT_ray_query : enable
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_shader_explicit_arithmetic_types_int64 : require

// Slice 5: half-resolution ray-marched volumetric fog / god rays.
// Sun visibility rays use VK_KHR_ray_query against the scene TLAS.
// Output is temporally accumulated by volumetric_temporal.comp.glsl and
// depth-aware bilaterally upsampled in composite.comp.glsl.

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
    vec4 slice5Params0; // x = hemisphereAmbientFloor, y = enabled, z = density, w = scattering
    vec4 slice5Params1; // x = anisotropy, y = heightFalloff, z = sunBoost, w = steps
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
#include "rt_alpha.glsl"

layout(set = 1, binding = 18) uniform accelerationStructureEXT tlas;
layout(set = 1, binding = 26) uniform sampler2D viewZTex;

struct GpuPointLight {
    vec4 posRadius;
    vec4 colorIntensity;
    vec4 dirCone; // xyz luminaire axis, w = cos outer cone
    vec4 params;  // x = cos inner cone, y = type, z = IES profile index (0 = none), w = shadow
};
layout(std430, set = 1, binding = 54) readonly buffer PointLightBuffer {
    vec4 header;
    GpuPointLight lights[];
} pointLights;

#include "ies_lookup.glsl"

layout(set = 1, binding = 55, rgba16f) uniform writeonly image2D volOut;

float hash12(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

float hgPhase(float mu, float g) {
    const float g2 = g * g;
    const float denom = max(1.0 + g2 - 2.0 * g * mu, 1e-4);
    return (1.0 - g2) / (12.5663706 * denom * sqrt(denom));
}

void main() {
    const ivec2 p = ivec2(gl_GlobalInvocationID.xy);
    const ivec2 size = imageSize(volOut);
    if (p.x >= size.x || p.y >= size.y) {
        return;
    }
    const float enabled = frame.slice5Params0.y;
    if (enabled <= 0.5) {
        imageStore(volOut, p, vec4(0.0));
        return;
    }
    const float density = max(frame.slice5Params0.z, 0.0);
    const float scattering = max(frame.slice5Params0.w, 0.0);
    const float anisotropy = clamp(frame.slice5Params1.x, -0.95, 0.95);
    const float heightFalloff = max(frame.slice5Params1.y, 0.0);
    const float sunBoost = max(frame.slice5Params1.z, 0.0);
    const int steps = clamp(int(frame.slice5Params1.w + 0.5), 4, 128);
    if (density <= 1e-6 || scattering <= 1e-6) {
        imageStore(volOut, p, vec4(0.0));
        return;
    }

    const ivec2 fullSize = textureSize(viewZTex, 0);
    const vec2 uv = (vec2(p) + 0.5) / vec2(size);
    const vec2 ndc = uv * 2.0 - 1.0;
    const vec4 farPoint = frame.invViewProj * vec4(ndc, 1.0, 1.0);
    const vec3 rayDir = normalize(farPoint.xyz / farPoint.w - frame.cameraPos.xyz);
    const vec4 centerWorld = frame.invViewProj * vec4(0.0, 0.0, 1.0, 1.0);
    const vec3 forward = normalize(centerWorld.xyz / centerWorld.w - frame.cameraPos.xyz);
    const float cosF = max(dot(rayDir, forward), 1e-3);

    const ivec2 fp = clamp(ivec2(uv * vec2(fullSize)), ivec2(0), fullSize - 1);
    const float viewZ = texelFetch(viewZTex, fp, 0).r;
    const float sceneDist = (viewZ < 1e5) ? min(viewZ / cosF, 400.0) : 160.0;
    if (sceneDist <= 0.05) {
        imageStore(volOut, p, vec4(0.0));
        return;
    }

    const vec3 sunDir = normalize(frame.lightDir.xyz);
    const float mu = dot(rayDir, sunDir);
    const float phase = hgPhase(mu, anisotropy);
    const vec3 sunRadiance = frame.lightColor.rgb * frame.lightDir.w * sunBoost;
    const float rain = clamp(frame.weatherTime.y, 0.0, 1.0);
    const float densityScale = mix(0.85, 1.25, rain);
    // Temporal + per-pixel stratum dither (interleaved gradient noise): breaks
    // ray-march slice bands into noise that the temporal resolve cleans up.
    const float ign = fract(52.9829189 * fract(dot(vec2(p) + 0.5, vec2(0.06711056, 0.00583715))));
    const float jitter = fract(ign + hash12(vec2(p) + vec2(frame.weatherTime.x * 61.7, 17.3)));

    // Near-field fog starts at the weather fog start distance (15-18 m) so
    // close subjects keep full contrast and never sit behind a uniform haze.
    const float fogStart = clamp(frame.weatherFog.y, 0.0, 120.0);
    const float marchStart = min(sceneDist, fogStart);
    const float marchLen = max(sceneDist - marchStart, 0.0);
    if (marchLen <= 1e-3) {
        imageStore(volOut, p, vec4(0.0));
        return;
    }

    const int lightCount = clamp(int(pointLights.header.x + 0.5), 0, 16);
    const float stepLen = marchLen / float(steps);
    vec3 acc = vec3(0.0);
    float sunVis = 1.0;
    bool haveSunVis = false;
    for (int i = 0; i < 128; ++i) {
        if (i >= steps) {
            break;
        }
        const float t = marchStart + (float(i) + jitter) * stepLen;
        const vec3 pos = frame.cameraPos.xyz + rayDir * t;
        const float h = exp(-max(pos.y, 0.0) * heightFalloff);
        const float d = density * densityScale * h;
        if (d <= 1e-7) {
            continue;
        }
        // Sun visibility ray against the TLAS. The in-scatter is already
        // piecewise constant per march step, so tracing every other step and
        // reusing the result for its neighbour halves volumetric TLAS traffic
        // with no extra shadow-edge quantisation beyond one step.
        if (!haveSunVis || (i & 1) == 0) {
            rayQueryEXT rq;
            rayQueryInitializeEXT(rq, tlas,
                gl_RayFlagsTerminateOnFirstHitEXT,
                RT_MASK_ALL, pos, 0.05, sunDir, 180.0);
            RT_TRAVERSE(rq, pos, sunDir);
            sunVis = (rayQueryGetIntersectionTypeEXT(rq, true) == gl_RayQueryCommittedIntersectionNoneEXT)
                ? 1.0 : 0.0;
            haveSunVis = true;
        }
        vec3 inScatter = sunRadiance * phase * sunVis;
        inScatter += vec3(0.30, 0.36, 0.48) * 0.03;
        for (int j = 0; j < 16; ++j) {
            if (j >= lightCount) {
                break;
            }
            const vec3 lp = pointLights.lights[j].posRadius.xyz;
            const float radius = max(pointLights.lights[j].posRadius.w, 0.01);
            const vec3 toL = lp - pos;
            const float dist2 = dot(toL, toL);
            if (dist2 >= radius * radius) {
                continue;
            }
            const float dist = sqrt(dist2);
            const vec3 L = toL / max(dist, 1e-4);
            const float nd = clamp(1.0 - pow(dist / radius, 4.0), 0.0, 1.0);
            const float atten = nd * nd / max(dist2, 0.60);
            const float lpPhase = hgPhase(dot(rayDir, L), anisotropy * 0.85);
            const vec3 lc = pointLights.lights[j].colorIntensity.rgb;
            const float li = pointLights.lights[j].colorIntensity.w;
            const int iesIndex = int(pointLights.lights[j].params.z + 0.5);
            const float iesFactor = iesIndex > 0
                ? iesLookup(iesIndex, -L, pointLights.lights[j].dirCone.xyz) : 1.0;
            // Clamp lantern volumetric scattering (about 75% lower than the old
            // 6.0 gain) and cap each light's per-step in-scatter so bright
            // Lantern_01 point lights never bloom into thick fog.
            const vec3 scatter = lc * (li * atten * lpPhase * 1.5 * iesFactor);
            inScatter += min(scatter, vec3(0.30));
        }
        acc += inScatter * (d * scattering * stepLen);
    }
    imageStore(volOut, p, vec4(max(acc, vec3(0.0)), 1.0));
}
