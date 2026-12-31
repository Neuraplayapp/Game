#version 460

// Slice 5: temporal reprojection + accumulation for the half-res volumetric pass.
// Reads the raw raymarch output and the previous history frame, reprojects using
// the G-buffer motion vectors, rejects depth discontinuities, and writes the
// current history image (ping-pong selected by push constant parity).

layout(local_size_x = 16, local_size_y = 16) in;

layout(set = 1, binding = 25) uniform sampler2D motionVectorsTex;
layout(set = 1, binding = 26) uniform sampler2D viewZTex;
layout(set = 1, binding = 56) uniform sampler2D volHistA;
layout(set = 1, binding = 57) uniform sampler2D volHistB;
layout(set = 1, binding = 60) uniform sampler2D volRawTex;
layout(set = 1, binding = 58, rgba16f) uniform writeonly image2D volHistAOut;
layout(set = 1, binding = 59, rgba16f) uniform writeonly image2D volHistBOut;

layout(push_constant) uniform Push {
    int parity;    // 0 writes histA (reads histB), 1 writes histB (reads histA)
    float blend;   // new-frame weight (0.05..0.5)
    float reset;   // 1 on first frame / resize / re-enable
    float pad0;
} pc;

void main() {
    const ivec2 p = ivec2(gl_GlobalInvocationID.xy);
    const ivec2 size = imageSize(volHistAOut);
    if (p.x >= size.x || p.y >= size.y) {
        return;
    }
    const vec3 raw = texelFetch(volRawTex, p, 0).rgb;
    const ivec2 fullSize = textureSize(viewZTex, 0);
    const vec2 uv = (vec2(p) + 0.5) / vec2(size);
    const ivec2 fp = clamp(ivec2(uv * vec2(fullSize)), ivec2(0), fullSize - 1);
    const float currZ = texelFetch(viewZTex, fp, 0).r;
    const vec2 mv = texelFetch(motionVectorsTex, fp, 0).xy;
    const vec2 prevUv = uv + mv;

    vec3 color = raw;
    if (pc.reset < 0.5 && prevUv.x >= 0.0 && prevUv.y >= 0.0 && prevUv.x <= 1.0 && prevUv.y <= 1.0) {
        vec4 hist;
        if (pc.parity == 0) {
            hist = texture(volHistB, prevUv);
        } else {
            hist = texture(volHistA, prevUv);
        }
        const float zc = min(currZ, 60000.0);
        const float zp = min(hist.a, 60000.0);
        const bool reject = abs(zp - zc) > max(0.25 * zc, 0.5);
        if (!reject) {
            color = mix(hist.rgb, raw, clamp(pc.blend, 0.01, 1.0));
        }
    }
    const float storedZ = min(currZ, 60000.0);
    if (pc.parity == 0) {
        imageStore(volHistAOut, p, vec4(max(color, vec3(0.0)), storedZ));
    } else {
        imageStore(volHistBOut, p, vec4(max(color, vec3(0.0)), storedZ));
    }
}
