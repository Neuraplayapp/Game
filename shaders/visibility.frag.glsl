#version 450

#extension GL_EXT_nonuniform_qualifier : require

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
layout(set = 1, binding = 23) readonly buffer TriangleMaterialBuffer { uint triangleMaterials[]; };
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
layout(set = 1, binding = 3) readonly buffer InstanceBuffer { Instance instances[]; };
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

#include "local_damage.glsl"
#include "waterfall.glsl"

layout(location = 0) flat in uint vTriangleBase;
layout(location = 1) flat in uint vInstanceIndex;
layout(location = 2) in vec2 vUv;
layout(location = 3) flat in int vLodLevel;
layout(location = 4) flat in vec2 vLodFade;
layout(location = 5) in vec3 vWorldPos;

layout(location = 0) out uvec2 outVisibility;

void main() {
    // Dithered LOD crossfade: the per-pixel noise and the complementary keep
    // predicates guarantee exactly one LOD survives in any transition band.
    if (vLodLevel <= 2) {
        const float n = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
        bool keep;
        if (vLodLevel == 0) keep = n >= vLodFade.x;
        else if (vLodLevel == 1) keep = (n < vLodFade.x) && (n >= vLodFade.y);
        else keep = n < vLodFade.y;
        if (!keep) discard;
    }
    const uint triIndex = vTriangleBase + uint(gl_PrimitiveID);
    const uint materialIndex = triangleMaterials[triIndex];
    if ((materials[materialIndex].pad2 & MAT_WATERFALL) != 0u) {
        const mat4 fall = instances[vInstanceIndex].model;
        const vec2 size = vec2(length(fall[0].xyz) * 0.34, length(fall[1].xyz));
        const float seed = fract(dot(fall[3].xz, vec2(0.37, 0.73))) + vUv.y * 0.0;
        const float d = waterfallDensity(fract(vUv), size, frame.weatherTime.x, seed);
        const float ign = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
        if (d < mix(0.30, 0.58, ign)) discard;
    }
    const uint alphaInfo = materials[materialIndex].reserved;
    if ((alphaInfo & 1u) != 0u) {
        const float cutoff = float(alphaInfo >> 1u) / 100000.0;
        const vec4 baseColor = materials[materialIndex].baseColorFactor *
            textureLod(textures[nonuniformEXT(materials[materialIndex].baseColorTexture)], vUv, 0.0);
        float threshold = cutoff;
        // Hair, brows and lashes on characters (pad1 bit 2): a hard cutoff turns soft
        // strands into speckled blocks. Dither the threshold; TAA resolves it to a smooth
        // edge. Only with jitter active, i.e. when a temporal resolve is running.
        if ((materials[materialIndex].pad1 & 4u) != 0u &&
            dot(frame.jitterPixels.xy, frame.jitterPixels.xy) > 0.0) {
            const vec2 np = gl_FragCoord.xy + frame.jitterPixels.xy * vec2(97.0, 61.0);
            const float ign = fract(52.9829189 * fract(dot(np, vec2(0.06711056, 0.00583715))));
            threshold = mix(max(cutoff - 0.35, 0.04), min(cutoff + 0.35, 0.96), ign);
        }
        if (baseColor.a < threshold) {
            discard;
        }
    }
    // Localized Crack -> Detach -> Collapse: rip fragments out of the surface
    // strictly inside the local impact radius. Both the main visibility pass and
    // the ray-traced shadow/GI passes (see hybrid_common/resolve) skip these
    // fragments so sunlight and shadows punch straight through the hole.
    const Instance inst = instances[vInstanceIndex];
    if (inst.crackB.w > 0.5 &&
        localCrackedAt(vWorldPos, inst.crackA.xyz, inst.crackE.xyz, inst.crackA.w, inst.crackB.x, inst.crackB.y)) {
        discard;
    }
    if (inst.crackD.w > 0.5 &&
        localCrackedAt(vWorldPos, inst.crackC.xyz, inst.crackF.xyz, inst.crackC.w, inst.crackD.x, inst.crackD.y)) {
        discard;
    }
    outVisibility = uvec2(triIndex, vInstanceIndex);
}
