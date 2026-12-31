#version 460

// Non-DLSS spatial upscale: Catmull-Rom bicubic from the internal render
// resolution (taaTex) to the output resolution (frame.screenOutput). Used when
// the adaptive pixel budget renders 4K below native so 60 fps holds with DLSS
// disabled; the pass is skipped entirely at native scale.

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
    vec4 skyTint;
    vec4 paintParams;
    vec4 screenOutput;
} frame;

layout(set = 1, binding = 30) uniform sampler2D taaTex;

layout(location = 0) out vec4 outColor;

vec4 catmullRomWeights(float f) {
    const float f2 = f * f;
    const float f3 = f2 * f;
    return vec4(
        -0.5 * f3 + f2 - 0.5 * f,
        1.5 * f3 - 2.5 * f2 + 1.0,
        -1.5 * f3 + 2.0 * f2 + 0.5 * f,
        0.5 * f3 - 0.5 * f2);
}

void main() {
    const ivec2 inSize = textureSize(taaTex, 0);
    const vec2 outSize = max(frame.screenOutput.xy, vec2(1.0));
    const vec2 uv = gl_FragCoord.xy / outSize;
    const vec2 inPos = uv * vec2(inSize) - 0.5;
    const ivec2 base = ivec2(floor(inPos));
    const float fx = inPos.x - float(base.x);
    const float fy = inPos.y - float(base.y);
    const vec4 wx = catmullRomWeights(fx);
    const vec4 wy = catmullRomWeights(fy);
    vec3 sum = vec3(0.0);
    float wsum = 0.0;
    for (int j = 0; j < 4; ++j) {
        const float wyj = wy[j];
        const int sy = clamp(base.y + j - 1, 0, inSize.y - 1);
        for (int i = 0; i < 4; ++i) {
            const int sx = clamp(base.x + i - 1, 0, inSize.x - 1);
            const float w = wx[i] * wyj;
            sum += texelFetch(taaTex, ivec2(sx, sy), 0).rgb * w;
            wsum += w;
        }
    }
    const vec3 rgb = max(sum / max(wsum, 1e-4), vec3(0.0));
    outColor = vec4(rgb, 1.0);
}
