#version 450

layout(local_size_x = 8, local_size_y = 8) in;

layout(set = 1, binding = 9, r32f) uniform writeonly image2D hiZOut[16];
layout(set = 1, binding = 10) uniform sampler2D prevDepth;
layout(set = 1, binding = 13) uniform sampler2D hiZFull;

layout(push_constant) uniform Push {
    int srcMip;
    int dstMip;
    int dstW;
    int dstH;
    int srcW;
    int srcH;
} pc;

void storeMip(int mip, ivec2 coord, float value) {
    const vec4 v = vec4(value, 0.0, 0.0, 0.0);
    if (mip == 0) imageStore(hiZOut[0], coord, v);
    else if (mip == 1) imageStore(hiZOut[1], coord, v);
    else if (mip == 2) imageStore(hiZOut[2], coord, v);
    else if (mip == 3) imageStore(hiZOut[3], coord, v);
    else if (mip == 4) imageStore(hiZOut[4], coord, v);
    else if (mip == 5) imageStore(hiZOut[5], coord, v);
    else if (mip == 6) imageStore(hiZOut[6], coord, v);
    else if (mip == 7) imageStore(hiZOut[7], coord, v);
    else if (mip == 8) imageStore(hiZOut[8], coord, v);
    else if (mip == 9) imageStore(hiZOut[9], coord, v);
    else if (mip == 10) imageStore(hiZOut[10], coord, v);
    else if (mip == 11) imageStore(hiZOut[11], coord, v);
    else if (mip == 12) imageStore(hiZOut[12], coord, v);
    else if (mip == 13) imageStore(hiZOut[13], coord, v);
    else if (mip == 14) imageStore(hiZOut[14], coord, v);
    else imageStore(hiZOut[15], coord, v);
}

void main() {
    const ivec2 dst = ivec2(gl_GlobalInvocationID.xy);
    if (dst.x >= pc.dstW || dst.y >= pc.dstH) {
        return;
    }
    float value;
    if (pc.srcMip < 0) {
        value = texelFetch(prevDepth, dst, 0).x;
    } else {
        const ivec2 srcMin = clamp(dst * 2, ivec2(0), ivec2(pc.srcW - 1, pc.srcH - 1));
        const ivec2 srcMax = clamp(dst * 2 + ivec2(1), ivec2(0), ivec2(pc.srcW - 1, pc.srcH - 1));
        value = 0.0;
        for (int y = srcMin.y; y <= srcMax.y; ++y) {
            for (int x = srcMin.x; x <= srcMax.x; ++x) {
                value = max(value, texelFetch(hiZFull, ivec2(x, y), pc.srcMip).x);
            }
        }
    }
    storeMip(pc.dstMip, dst, value);
}
