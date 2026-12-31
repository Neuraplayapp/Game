#version 460

#include "weather_common.glsl"

layout(local_size_x = 64) in;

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

layout(set = 1, binding = 48, r32f) uniform readonly image2D rainDepthImage;

struct RainParticle {
    vec4 posIntensity; // xyz = world position, w = visibility intensity
    vec4 velLength;    // xyz = velocity, w = streak length
};
layout(std430, set = 1, binding = 49) buffer RainParticles { RainParticle particles[]; };

uint hashU(uint x) {
    x ^= x >> 16u;
    x *= 0x7feb352du;
    x ^= x >> 15u;
    x *= 0x846ca68bu;
    x ^= x >> 16u;
    return x;
}

float nextRand(inout uint state) {
    state = hashU(state + 0x9e3779b9u);
    return float(state & 0x00FFFFFFu) / 16777216.0;
}

void main() {
    const uint i = gl_GlobalInvocationID.x;
    const uint count = uint(particles.length());
    if (i >= count) {
        return;
    }
    uint rng = hashU(i * 747796405u + 2891336453u);
    const vec3 boxSize = vec3(36.0, 22.0, 36.0);
    const vec3 base = vec3(nextRand(rng), nextRand(rng), nextRand(rng)) * boxSize;
    const vec3 wind = vec3(frame.weatherWind.x, 0.0, frame.weatherWind.y) * frame.weatherWind.z;
    const float fallSpeed = max(frame.weatherExtra3.z, 0.1) * (0.85 + nextRand(rng) * 0.30);
    const float windJitter = 0.85 + nextRand(rng) * 0.30;
    const vec3 vel = vec3(wind.x * windJitter, -fallSpeed, wind.y * windJitter);
    const vec3 boxMin = vec3(frame.cameraPos.x - boxSize.x * 0.5,
        frame.cameraPos.y - 3.0, frame.cameraPos.z - boxSize.z * 0.5);
    vec3 world = base + vel * frame.weatherTime.x;
    world = mod(world - boxMin, boxSize) + boxMin;

    float intensity = clamp(frame.weatherTime.y, 0.0, 1.0);
    const ivec2 sz = imageSize(rainDepthImage);
    const float softness = max(frame.weatherExtra3.x, 0.0);
    const vec2 tapOffsets[5] = vec2[5](
        vec2(0.0, 0.0), vec2(1.0, 0.0), vec2(-1.0, 0.0), vec2(0.0, 1.0), vec2(0.0, -1.0));
    float openSum = 0.0;
    float openWeight = 0.0;
    for (int t = 0; t < 5; ++t) {
        const float w = (t == 0) ? 2.0 : 1.0;
        const vec2 xz = world.xz + tapOffsets[t] * softness;
        const vec2 uv = (xz - frame.cameraPos.xz) / WEATHER_RAIN_MAP_EXTENT + 0.5;
        float open = 1.0;
        if (uv.x >= 0.0 && uv.x <= 1.0 && uv.y >= 0.0 && uv.y <= 1.0) {
            const ivec2 px = clamp(ivec2(uv * vec2(sz)), ivec2(0), sz - 1);
            const float roofY = imageLoad(rainDepthImage, px).r;
            open = (roofY > world.y + 0.15) ? 0.0 : 1.0;
        }
        openSum += open * w;
        openWeight += w;
    }
    const float openness = openSum / max(openWeight, 1.0);
    intensity *= smoothstep(0.15, 0.85, openness);
    const float camDist = length(world - frame.cameraPos.xyz);
    const float nearFade = max(frame.weatherExtra3.y, 0.01);
    intensity *= smoothstep(nearFade * 0.4, nearFade, camDist);
    const float len = max(frame.weatherExtra4.z, 0.01) * (0.8 + 0.4 * nextRand(rng));
    particles[i].posIntensity = vec4(world, intensity);
    particles[i].velLength = vec4(vel, len);
}
