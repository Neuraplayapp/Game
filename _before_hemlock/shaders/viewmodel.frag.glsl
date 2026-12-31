#version 460

#extension GL_EXT_nonuniform_qualifier : require
#extension GL_EXT_ray_query : enable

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
} frame;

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
#include "local_damage.glsl"

layout(set = 1, binding = 18) uniform accelerationStructureEXT tlas;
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
#include "rt_alpha.glsl"

layout(push_constant) uniform PushConstants {
    mat4 model;
    uint materialIndex;
    float swing;
    float pad;
} pc;

layout(location = 0) in vec3 vWorldPos;
layout(location = 1) in vec3 vNormal;
layout(location = 2) in vec2 vUv;

layout(location = 0) out vec4 outColor;

const float PI = 3.14159265359;

// GGX distribution + Smith visibility + Schlick Fresnel. The visibility term
// already folds in 1/(4*NoV*NoL); the caller multiplies by NoL.
vec3 ggxLight(vec3 N, vec3 V, vec3 L, vec3 F0, float alpha, float alpha2,
              float NdotV) {
    const float NoL = max(dot(N, L), 0.0);
    if (NoL <= 0.0) return vec3(0.0);
    const vec3 H = normalize(V + L);
    const float NoH = max(dot(N, H), 0.0);
    const float VoH = max(dot(V, H), 0.0);
    const float dDen = NoH * NoH * (alpha2 - 1.0) + 1.0;
    const float D = alpha2 / (PI * dDen * dDen + 1e-7);
    const float k = alpha * 0.5;
    const float gv = NdotV / (NdotV * (1.0 - k) + k);
    const float gl = NoL / (NoL * (1.0 - k) + k);
    const float G = gv * gl / (4.0 * NdotV * NoL + 1e-5);
    const vec3 F = F0 + (vec3(1.0) - F0) * pow(1.0 - VoH, 5.0);
    return F * (D * G * NoL);
}

void main() {
    const uint mi = pc.materialIndex;
    const vec4 baseCol = materials[mi].baseColorFactor *
        texture(textures[nonuniformEXT(materials[mi].baseColorTexture)], vUv);
    const vec4 mr = texture(textures[nonuniformEXT(materials[mi].metallicRoughnessTexture)], vUv);
    const float roughness = clamp((mr.g > 1e-4 ? mr.g : mr.r) *
        materials[mi].roughnessFactor, 0.05, 1.0);
    const float metallic = clamp(mr.b * materials[mi].metallicFactor, 0.0, 1.0);
    const vec2 normalTS = texture(
        textures[nonuniformEXT(materials[mi].normalTexture)], vUv).xy * 2.0 - 1.0;

    vec3 N = normalize(vNormal);
    const vec3 V = normalize(frame.cameraPos.xyz - vWorldPos);
    if (dot(N, V) < 0.0) N = -N;
    const vec3 dp1 = dFdx(vWorldPos);
    const vec3 dp2 = dFdy(vWorldPos);
    const vec2 duv1 = dFdx(vUv);
    const vec2 duv2 = dFdy(vUv);
    const vec3 dp2perp = cross(dp2, N);
    const vec3 dp1perp = cross(N, dp1);
    const vec3 T = dp2perp * duv1.x + dp1perp * duv2.x;
    const vec3 B = dp2perp * duv1.y + dp1perp * duv2.y;
    const float det = max(dot(T, T), dot(B, B));
    if (det > 1e-12) {
        const float invmax = inversesqrt(det);
        N = normalize((T * normalTS.x + B * normalTS.y) * invmax + N);
    }

    const vec3 L = normalize(frame.lightDir.xyz);
    const float NdotV = max(dot(N, V), 1e-4);
    // Viewmodel lighting is hand-tuned: the world sun/IBL can swing by 4x with
    // weather, which blew the steel to flat white. Keep both in a narrow range.
    const vec3 sunColor = frame.lightColor.rgb * min(frame.lightDir.w, 6.0) * 0.42;
    const float ibl = clamp(lighting.iblIntensity, 0.25, 1.0);
    const vec3 sunDirN = normalize(frame.lightDir.xyz);
    const vec3 F0 = mix(vec3(0.04), baseCol.rgb, metallic);
    const float alpha = max(roughness * roughness, 0.045);
    const float alpha2 = alpha * alpha;

    // Metal facets (blade ridge bevels, fuller, guard blocks, gauntlet plates)
    // need a tight specular lobe plus a Fresnel rim or they read as a flat slab.

    float shadow = 1.0;
    const float sunNdotL = max(dot(N, L), 0.0);
    if ((lighting.flags & 1u) != 0u && sunNdotL > 0.0) {
        const vec3 origin = vWorldPos + N * 0.02;
        const float maxDistance = max(lighting.rtMaxDistance, 0.001);
        rayQueryEXT rq;
        rayQueryInitializeEXT(rq, tlas,
            gl_RayFlagsTerminateOnFirstHitEXT,
            RT_MASK_ALL, origin, 0.001, L, maxDistance);
        RT_TRAVERSE(rq, origin, L);
        if (rayQueryGetIntersectionTypeEXT(rq, true) !=
            gl_RayQueryCommittedIntersectionNoneEXT) {
            shadow = 0.0;
        }
    }

    const vec3 diffColor = baseCol.rgb * (1.0 - metallic);
    const mat3 viewToWorld = transpose(mat3(frame.view));
    // Camera-locked key from upper-left and a cool rim from behind-right so the
    // viewmodel keeps volume and edge separation in shade or low sun.
    const vec3 keyDir = normalize(viewToWorld * vec3(-0.52, 0.58, 0.62));
    const vec3 rimDir = normalize(viewToWorld * vec3(0.70, 0.28, -0.60));
    const vec3 keyCol = vec3(1.00, 0.96, 0.90) * 1.25;
    const vec3 rimCol = vec3(0.52, 0.62, 0.78) * 0.85;

    const float sunN = max(dot(N, L), 0.0);
    const float keyN = max(dot(N, keyDir), 0.0);
    const float rimN = max(dot(N, rimDir), 0.0);

    vec3 outCol = diffColor * (sunColor * sunN * shadow / PI +
        keyCol * keyN * 0.30 + rimCol * rimN * 0.22);
    outCol += ggxLight(N, V, L, F0, alpha, alpha2, NdotV) * sunColor * shadow;
    outCol += ggxLight(N, V, keyDir, F0, alpha, alpha2, NdotV) * keyCol;
    outCol += ggxLight(N, V, rimDir, F0, alpha, alpha2, NdotV) * rimCol * 0.6;

    // Environment reflection: high-contrast horizon band + sun lobe + ground.
    // Metals take almost all their brightness from this term.
    const vec3 R = reflect(-V, N);
    const float horizon = smoothstep(-0.35, 0.55, R.y);
    vec3 env = mix(vec3(0.075, 0.065, 0.055), vec3(0.50, 0.58, 0.72), horizon);
    env += vec3(0.42, 0.47, 0.56) * pow(max(1.0 - abs(R.y) * 1.15, 0.0), 8.0) * 0.55;
    env += frame.lightColor.rgb * pow(max(dot(R, sunDirN), 0.0), 18.0) * 2.4;
    env *= ibl;
    const vec3 Fenv = F0 + (max(vec3(1.0 - roughness), F0) - F0) * pow(1.0 - NdotV, 5.0);
    const vec3 envSpec = env * Fenv * mix(0.55, 1.0, metallic) * 0.62 /
        (1.0 + roughness * roughness * 1.6);
    const vec3 envDiff = env * diffColor * 0.55;
    const float rimFresnel = pow(1.0 - NdotV, 4.0) * (0.25 + 0.55 * metallic);
    outCol += envSpec + envDiff + rimCol * rimFresnel * 0.35 * (0.4 + F0);
    // Soft shoulder so a grazing blade flat stays metallic instead of clipping,
    // then AgX/exposure grade it like the rest of the linear scene.
    outCol = outCol / (1.0 + outCol * 0.30);
    outColor = vec4(outCol, 1.0);
}
