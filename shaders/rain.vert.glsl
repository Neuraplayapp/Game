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

struct RainParticle {
    vec4 posIntensity;
    vec4 velLength;
};
layout(std430, set = 1, binding = 49) readonly buffer RainParticles { RainParticle particles[]; };

layout(location = 0) out float vAlpha;
layout(location = 1) out float vAlong;
layout(location = 2) out float vSide;
layout(location = 3) out vec3 vColor;
layout(location = 4) out float vViewDepth;

void main() {
    const RainParticle p = particles[gl_InstanceIndex];
    const float intensity = p.posIntensity.w;
    if (intensity <= 0.0001) {
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
        vAlpha = 0.0;
        vAlong = 0.0;
        vSide = 0.0;
        vColor = vec3(0.0);
        vViewDepth = 0.0;
        return;
    }
    const vec3 pos = p.posIntensity.xyz;
    const vec3 vel = p.velLength.xyz;
    const float len = p.velLength.w;
    const vec3 axis = normalize(vel);
    const vec3 toCam = normalize(frame.cameraPos.xyz - pos);
    vec3 side = cross(axis, toCam);
    const float sideLen = length(side);
    side = sideLen > 1e-4 ? side / sideLen : vec3(1.0, 0.0, 0.0);
    const float viewDepth = max(-(frame.view * vec4(pos, 1.0)).z, 0.05);
    const float projY = abs(frame.viewProjUnjittered[1][1]);
    const float worldPerPixel = (projY > 1e-4)
        ? (2.0 * viewDepth / (projY * max(frame.screen.y, 1.0))) : 0.0;
    const float maxHalfWidth = 0.5 * max(frame.weatherExtra3.w, 0.5) * worldPerPixel;
    const float baseHalfWidth = max(frame.weatherExtra4.x, 0.0) *
        (0.85 + 0.30 * float(gl_InstanceIndex & 3u) / 3.0);
    const float halfWidth = min(baseHalfWidth, maxHalfWidth);
    const float sideSign = (gl_VertexIndex == 0 || gl_VertexIndex == 3 || gl_VertexIndex == 5)
        ? -1.0 : 1.0;
    const float along = (gl_VertexIndex == 2 || gl_VertexIndex == 4 || gl_VertexIndex == 5)
        ? 1.0 : 0.0;
    const float taper = mix(1.0, 0.35, along);
    const vec3 world = pos + side * (sideSign * halfWidth * taper) + axis * (along * len);
    const vec4 clip = frame.viewProjUnjittered * vec4(world, 1.0);
    if (clip.w <= 0.01) {
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
        vAlpha = 0.0;
        vAlong = 0.0;
        vSide = 0.0;
        vColor = vec3(0.0);
        vViewDepth = 0.0;
        return;
    }
    gl_Position = clip;
    vAlpha = intensity * max(frame.weatherExtra4.y, 0.0);
    vAlong = along;
    vSide = sideSign;
    vViewDepth = max(-(frame.view * vec4(world, 1.0)).z, 0.0);
    const float skyLight = 0.65 + 0.35 * clamp(frame.weatherSky.x * 0.7 + frame.weatherSky.z * 0.15, 0.0, 1.0);
    vColor = frame.weatherExtra5.rgb * skyLight;
}
