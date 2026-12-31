#version 460

layout(set = 1, binding = 26) uniform sampler2D viewZTex;

layout(location = 0) in vec2 vUv;
layout(location = 1) in float vAlpha;
layout(location = 2) in vec3 vColor;
layout(location = 3) in float vViewDepth;
layout(location = 0) out vec4 outColor;

float dustHash(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

void main() {
    const float sceneZ = texelFetch(viewZTex, ivec2(gl_FragCoord.xy), 0).r;
    if (vViewDepth > sceneZ + 0.06) {
        discard;
    }
    const float r = length(vUv);
    const float soft = smoothstep(1.0, 0.10, r);
    if (soft <= 0.002) {
        discard;
    }
    const float grain = 0.86 + 0.28 * dustHash(floor(gl_FragCoord.xy * 0.5));
    const float alpha = clamp(vAlpha * soft * grain, 0.0, 0.85);
    const vec3 col = vColor * (0.82 + 0.18 * soft);
    outColor = vec4(col, alpha);
}
