#version 460

// Energy-conserving bloom chain (no brightness cut-off):
//   mode 0: 4x4 box downsample of the final HDR image into quarter-res A
//   mode 1: 9-tap separable gaussian, horizontal, A -> B
//   mode 2: 9-tap separable gaussian, vertical, B -> A
// The tonemap pass adds a small share (2-5%) of A back before exposure.

layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;

layout(push_constant) uniform BloomPush {
    int mode;
    float pad0;
    float pad1;
    float pad2;
} pc;

layout(set = 1, binding = 50) uniform sampler2D rainHdrTex;
layout(set = 1, binding = 71, rgba16f) uniform image2D bloomAOut;
layout(set = 1, binding = 72, rgba16f) uniform image2D bloomBOut;

const float kWeights[5] = float[](0.2042, 0.1802, 0.1238, 0.0663, 0.0276);

void main() {
    const ivec2 p = ivec2(gl_GlobalInvocationID.xy);
    if (pc.mode == 0) {
        const ivec2 dstSize = imageSize(bloomAOut);
        if (p.x >= dstSize.x || p.y >= dstSize.y) {
            return;
        }
        const ivec2 srcSize = textureSize(rainHdrTex, 0);
        const vec2 uv0 = (vec2(p) + 0.5) / vec2(dstSize);
        const ivec2 base = ivec2(floor(uv0 * vec2(srcSize))) - 2;
        vec3 sum = vec3(0.0);
        for (int j = 0; j < 4; ++j) {
            for (int i = 0; i < 4; ++i) {
                const ivec2 sp = clamp(base + ivec2(i, j), ivec2(0), srcSize - 1);
                sum += texelFetch(rainHdrTex, sp, 0).rgb;
            }
        }
        imageStore(bloomAOut, p, vec4(max(sum / 16.0, vec3(0.0)), 1.0));
    } else if (pc.mode == 1) {
        const ivec2 size = imageSize(bloomBOut);
        if (p.x >= size.x || p.y >= size.y) {
            return;
        }
        const ivec2 srcSize = imageSize(bloomAOut);
        const ivec2 q = clamp(p, ivec2(0), srcSize - 1);
        vec3 sum = imageLoad(bloomAOut, q).rgb * kWeights[0];
        for (int i = 1; i < 5; ++i) {
            const ivec2 l = clamp(p + ivec2(-i, 0), ivec2(0), srcSize - 1);
            const ivec2 r = clamp(p + ivec2(i, 0), ivec2(0), srcSize - 1);
            sum += (imageLoad(bloomAOut, l).rgb + imageLoad(bloomAOut, r).rgb) * kWeights[i];
        }
        imageStore(bloomBOut, p, vec4(max(sum, vec3(0.0)), 1.0));
    } else {
        const ivec2 size = imageSize(bloomAOut);
        if (p.x >= size.x || p.y >= size.y) {
            return;
        }
        const ivec2 srcSize = imageSize(bloomBOut);
        const ivec2 q = clamp(p, ivec2(0), srcSize - 1);
        vec3 sum = imageLoad(bloomBOut, q).rgb * kWeights[0];
        for (int i = 1; i < 5; ++i) {
            const ivec2 u = clamp(p + ivec2(0, -i), ivec2(0), srcSize - 1);
            const ivec2 d = clamp(p + ivec2(0, i), ivec2(0), srcSize - 1);
            sum += (imageLoad(bloomBOut, u).rgb + imageLoad(bloomBOut, d).rgb) * kWeights[i];
        }
        imageStore(bloomAOut, p, vec4(max(sum, vec3(0.0)), 1.0));
    }
}
