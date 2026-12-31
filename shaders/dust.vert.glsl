#version 460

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

struct DustParticle {
    vec4 posSize; // xyz = centre, w = base radius (m)
    vec4 params;  // x = alpha, y = tint kind, z = age/life, w = unused
};
layout(std430, set = 1, binding = 67) readonly buffer DustParticles { DustParticle particles[]; };

layout(location = 0) out vec2 vUv;
layout(location = 1) out float vAlpha;
layout(location = 2) out vec3 vColor;
layout(location = 3) out float vViewDepth;

void main() {
    const DustParticle p = particles[gl_InstanceIndex];
    if (p.params.x <= 0.0005 || p.posSize.w <= 0.0001) {
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
        vUv = vec2(0.0);
        vAlpha = 0.0;
        vColor = vec3(0.0);
        vViewDepth = 0.0;
        return;
    }
    const vec3 center = p.posSize.xyz;
    const float ageNorm = clamp(p.params.z, 0.0, 1.0);
    const bool isSpark = p.params.y > 2.5;
    const float radius = p.posSize.w * (isSpark ? (1.15 - 0.85 * ageNorm) : (0.65 + 1.15 * ageNorm));
    const vec3 right = normalize(vec3(frame.view[0][0], frame.view[1][0], frame.view[2][0]));
    const vec3 up = normalize(vec3(frame.view[0][1], frame.view[1][1], frame.view[2][1]));
    float u = -1.0;
    float v = -1.0;
    if (gl_VertexIndex == 1) { u = 1.0; v = -1.0; }
    else if (gl_VertexIndex == 2) { u = 1.0; v = 1.0; }
    else if (gl_VertexIndex == 3) { u = -1.0; v = -1.0; }
    else if (gl_VertexIndex == 4) { u = 1.0; v = 1.0; }
    else if (gl_VertexIndex == 5) { u = -1.0; v = 1.0; }
    const vec3 world = center + right * (u * radius) + up * (v * radius);
    const vec4 clip = frame.viewProjUnjittered * vec4(world, 1.0);
    if (clip.w <= 0.01) {
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
        vUv = vec2(0.0);
        vAlpha = 0.0;
        vColor = vec3(0.0);
        vViewDepth = 0.0;
        return;
    }
    gl_Position = clip;
    vUv = vec2(u, v);
    vAlpha = p.params.x;

    // Dust is lit by the live sun plus a sky hemisphere term so it catches
    // torchlight and daylight instead of rendering as a flat grey sprite.
    const int tintKind = int(p.params.y + 0.5);
    vec3 tint = vec3(0.68, 0.64, 0.58);
    if (tintKind == 1) tint = vec3(0.64, 0.52, 0.38);
    else if (tintKind == 2) tint = vec3(0.50, 0.44, 0.36);
    if (tintKind == 4) {
        // Flame sprite: yellow-white core cooling to orange-red as it rises.
        vColor = mix(vec3(9.5, 4.2, 1.4), vec3(5.2, 1.15, 0.24), ageNorm) * (1.05 - 0.35 * ageNorm);
    } else if (isSpark) {
        vColor = vec3(9.0, 4.8, 1.5) * (1.15 - 0.55 * ageNorm);
    } else {
        const float sunUp = clamp(frame.lightDir.y * 0.5 + 0.5, 0.0, 1.0);
        const vec3 sun = frame.lightColor.rgb * max(frame.lightDir.w, 0.0) * (0.06 + 0.08 * sunUp);
        const vec3 skyAmbient = vec3(0.30, 0.36, 0.46) *
            (0.65 + 0.35 * clamp(frame.weatherSky.x * 0.7 + 0.2, 0.0, 1.0));
        vColor = tint * (skyAmbient + sun);
    }
    vViewDepth = max(-(frame.view * vec4(world, 1.0)).z, 0.0);
}
