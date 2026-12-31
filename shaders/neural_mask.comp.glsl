#version 460

// Slice 5 / DLSS 5 future-proof hook: optional per-pixel Neural Rendering Mask
// (R8_UNORM) derived from the visibility buffer and material flags.
//   mode 0 = all geometry
//   mode 1 = structures (non alpha-cutout materials)
//   mode 2 = foliage / cutout materials

layout(local_size_x = 16, local_size_y = 16) in;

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

layout(set = 1, binding = 11) uniform usampler2D visibilityTex;
layout(set = 1, binding = 23) readonly buffer TriangleMaterialBuffer { uint triangleMaterials[]; };
layout(set = 1, binding = 61, r8) uniform writeonly image2D neuralMaskOut;

layout(push_constant) uniform Push {
    int mode;
    float intensity;
    float tone;
    float pad0;
} pc;

void main() {
    const ivec2 p = ivec2(gl_GlobalInvocationID.xy);
    const ivec2 size = imageSize(neuralMaskOut);
    if (p.x >= size.x || p.y >= size.y) {
        return;
    }
    const uvec2 vis = texelFetch(visibilityTex, p, 0).xy;
    float mask = 0.0;
    if (vis.x != 0xFFFFFFFFu && vis.y != 0xFFFFFFFFu) {
        const uint mat = triangleMaterials[vis.x];
        const uint reserved = materials[mat].reserved;
        const bool cutout = (reserved & 1u) != 0u;
        if (pc.mode <= 0) {
            mask = 1.0;
        } else if (pc.mode == 1) {
            mask = cutout ? 0.0 : 1.0;
        } else {
            mask = cutout ? 1.0 : 0.0;
        }
        mask *= clamp(pc.intensity, 0.0, 1.0) * clamp(1.0 + pc.tone, 0.0, 2.0);
    }
    imageStore(neuralMaskOut, p, vec4(clamp(mask, 0.0, 1.0)));
}
