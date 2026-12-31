#version 460
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_EXT_ray_query : enable
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_shader_explicit_arithmetic_types_int64 : require
#extension GL_EXT_shader_explicit_arithmetic_types_float16 : require
#extension GL_EXT_shader_atomic_int64 : require
#extension GL_KHR_shader_subgroup_ballot : require
#extension GL_EXT_shader_16bit_storage : require
#extension GL_EXT_control_flow_attributes : require

#define SHARC_ENABLE_GLSL 1
#define SHARC_ENABLE_64_BIT_ATOMICS 1
#define SHARC_UPDATE 1
#define SHARC_QUERY 0

#include "SharcGlsl.h"
#include "SharcCommon.h"
#include "sharc_common.glsl"
#include "lighting_seams.glsl"
#include "hybrid_common.glsl"

layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;

uint hashUint(uint x) {
    x ^= x >> 16u;
    x *= 0x7feb352du;
    x ^= x >> 15u;
    x *= 0x846ca68bu;
    x ^= x >> 16u;
    return x;
}

float nextRand(inout uint state) {
    state = hashUint(state + 0x9e3779b9u);
    return float(state & 0x00FFFFFFu) / 16777216.0;
}

vec3 evalCacheHitRadiance(const HybridHit h, vec3 V) {
    const vec3 skyAmbient = evalSkyForDir(normalize(h.normal + vec3(0.0, 0.5, 0.0))) * 0.5;
    return evalDirectSun(h, V) + h.albedo * (1.0 - h.metallic) * skyAmbient;
}

void main() {
    const ivec2 screenSize = ivec2(frame.screen.xy);
    const int tileSize = int(max(sharcBlock.updateTileSize, 1u));
    const ivec2 tiles = (screenSize + tileSize - 1) / tileSize;
    const ivec2 tileCoord = ivec2(gl_GlobalInvocationID.xy);
    if (tileCoord.x >= tiles.x || tileCoord.y >= tiles.y) {
        return;
    }
    const uint tileHash = hashUint(uint(tileCoord.x) + uint(tileCoord.y) * 1973u + 17u);
    const uint slot = (sharcBlock.frameIndex + tileHash) % uint(tileSize * tileSize);
    const ivec2 pixel = tileCoord * tileSize + ivec2(int(slot) % tileSize, int(slot) / tileSize);
    if (pixel.x >= screenSize.x || pixel.y >= screenSize.y) {
        return;
    }
    const uvec2 vis = texelFetch(visibilityTex, pixel, 0).xy;
    if (vis.x == 0xFFFFFFFFu || vis.y == 0xFFFFFFFFu) {
        return;
    }

    const vec2 uv = (vec2(pixel) + 0.5) / vec2(screenSize);
    const vec2 ndc = uv * 2.0 - 1.0;
    const float depth = texelFetch(viewZTex, pixel, 0).r;
    const vec4 pixWorld = frame.invViewProj * vec4(ndc, 1.0, 1.0);
    const vec3 rayDirCam = normalize(pixWorld.xyz / pixWorld.w - frame.cameraPos.xyz);
    const vec4 centerWorld = frame.invViewProj * vec4(0.0, 0.0, 1.0, 1.0);
    const vec3 forward = normalize(centerWorld.xyz / centerWorld.w - frame.cameraPos.xyz);
    const float forwardCos = max(dot(rayDirCam, forward), 1e-3);
    const vec3 worldPos = frame.cameraPos.xyz + rayDirCam * (depth / forwardCos);
    const vec3 N = normalize(texelFetch(normalRoughTex, pixel, 0).xyz);

    uint rng = hashUint(uint(pixel.x) * 1973u ^ uint(pixel.y) * 9277u ^
                        vis.x * 73856093u ^ vis.y * 19349663u ^
                        sharcBlock.frameIndex * 83492791u);
    const float maxDistance = max(lighting.rtMaxDistance, 0.001);

    SharcParameters params = sharcMakeParameters();
    SharcState state;
    SharcInit(state);

    vec3 rayO = worldPos + N * 0.03;
    vec3 rayD = sampleCosineHemisphere(N, nextRand(rng), nextRand(rng));

    for (int bounce = 0; bounce < 4; ++bounce) {
        const HybridHit h = traceHybridHit(rayO, rayD, 0.02, maxDistance);
        if (h.t < 0.0) {
            SharcUpdateMiss(params, state, evalSkyForDir(rayD));
            return;
        }
        const vec3 direct = evalCacheHitRadiance(h, -rayD);
        SharcHitData hitData;
        hitData.positionWorld = h.pos;
        hitData.normalWorld = h.geoNormal;
        const bool continueTracing = SharcUpdateHit(params, state, hitData, direct, nextRand(rng));
        if (!continueTracing) {
            return;
        }
        const vec3 throughput = h.albedo * (1.0 - h.metallic);
        const vec3 nextDir = sampleCosineHemisphere(h.normal, nextRand(rng), nextRand(rng));
        SharcSetThroughput(state, throughput);
        rayO = h.pos + h.geoNormal * 0.03 + h.normal * 0.01;
        rayD = nextDir;
    }

    // Final segment after the last cached hit (sky miss or one more sharp hit).
    const HybridHit finalHit = traceHybridHit(rayO, rayD, 0.02, maxDistance);
    if (finalHit.t < 0.0) {
        SharcUpdateMiss(params, state, evalSkyForDir(rayD));
    } else {
        const vec3 direct = evalCacheHitRadiance(finalHit, -rayD);
        SharcHitData hitData;
        hitData.positionWorld = finalHit.pos;
        hitData.normalWorld = finalHit.geoNormal;
        SharcUpdateHit(params, state, hitData, direct, nextRand(rng));
    }
}
