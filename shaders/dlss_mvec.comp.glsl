#version 460

// Copies the resolved RGBA16F motion-vector G-buffer (.xy = UV delta to the
// previous frame) into a compact RG16F target for DLSS, which expects a
// two-channel float motion vector texture.

layout(local_size_x = 16, local_size_y = 16, local_size_z = 1) in;

layout(set = 0, binding = 0) uniform sampler2D motionTex;
layout(set = 0, binding = 1, rg16f) uniform writeonly image2D mvecOut;

void main() {
    const ivec2 p = ivec2(gl_GlobalInvocationID.xy);
    const ivec2 size = imageSize(mvecOut);
    if (p.x >= size.x || p.y >= size.y) {
        return;
    }
    const vec2 mv = texelFetch(motionTex, p, 0).xy;
    imageStore(mvecOut, p, vec4(mv, 0.0, 0.0));
}
