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
#define SHARC_UPDATE 0
#define SHARC_QUERY 1

#include "SharcGlsl.h"
#include "SharcCommon.h"
#include "sharc_common.glsl"
#include "nrd_helpers.glsl"
#include "lighting_seams.glsl"
#include "hybrid_common.glsl"

layout(local_size_x = 16, local_size_y = 16) in;

const float NRD_INF = 1e6;

layout(set = 1, binding = 17) uniform sampler2D brdfLutTex;
layout(set = 1, binding = 37, rgba32f) uniform writeonly image2D giDiffuseOut;
layout(set = 1, binding = 38, rgba32f) uniform writeonly image2D giSpecOut;
layout(set = 1, binding = 39, rg32f) uniform writeonly image2D sunShadowOut;
layout(set = 1, binding = 44, rgba16f) uniform writeonly image2D nrdDiffOut;
layout(set = 1, binding = 45, rgba16f) uniform writeonly image2D nrdSpecOut;
layout(set = 1, binding = 46, r16f) uniform writeonly image2D nrdPenumbraOut;
// DLSS Ray Reconstruction guides: diffuse albedo, split-sum specular albedo,
// and world-space specular hit distance.
layout(set = 1, binding = 68, rgba16f) uniform writeonly image2D rrDiffuseAlbedoOut;
layout(set = 1, binding = 69, rgba16f) uniform writeonly image2D rrSpecularAlbedoOut;
layout(set = 1, binding = 70, r32f) uniform writeonly image2D rrSpecHitDistanceOut;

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

void main() {
    const ivec2 p = ivec2(gl_GlobalInvocationID.xy);
    const ivec2 size = imageSize(giDiffuseOut);
    if (p.x >= size.x || p.y >= size.y) {
        return;
    }
    const uvec2 vis = texelFetch(visibilityTex, p, 0).xy;
    if (vis.x == 0xFFFFFFFFu || vis.y == 0xFFFFFFFFu) {
        imageStore(giDiffuseOut, p, vec4(0.0));
        imageStore(giSpecOut, p, vec4(0.0));
        imageStore(sunShadowOut, p, vec4(1.0, NRD_INF, 0.0, 1.0));
        imageStore(nrdDiffOut, p, vec4(0.0));
        imageStore(nrdSpecOut, p, vec4(0.0));
        imageStore(nrdPenumbraOut, p, vec4(NRD_FP16_MAX, 0.0, 0.0, 1.0));
        if ((lighting.flags & 256u) != 0u) {
            imageStore(rrDiffuseAlbedoOut, p, vec4(0.0));
            imageStore(rrSpecularAlbedoOut, p, vec4(0.0));
            imageStore(rrSpecHitDistanceOut, p, vec4(0.0));
        }
        return;
    }

    const vec2 uv = (vec2(p) + 0.5) / vec2(size);
    const vec2 ndc = uv * 2.0 - 1.0;
    const float depth = texelFetch(viewZTex, p, 0).r;
    const vec4 pixWorld = frame.invViewProj * vec4(ndc, 1.0, 1.0);
    const vec3 rayDir = normalize(pixWorld.xyz / pixWorld.w - frame.cameraPos.xyz);
    const vec4 centerWorld = frame.invViewProj * vec4(0.0, 0.0, 1.0, 1.0);
    const vec3 forward = normalize(centerWorld.xyz / centerWorld.w - frame.cameraPos.xyz);
    const float forwardCos = max(dot(rayDir, forward), 1e-3);
    const vec3 worldPos = frame.cameraPos.xyz + rayDir * (depth / forwardCos);
    const vec4 nr = texelFetch(normalRoughTex, p, 0);
    vec3 N = normalize(nr.xyz);
    const float roughness = clamp(nr.w, 0.045, 1.0);
    const vec4 am = texelFetch(albedoMetalTex, p, 0);
    const vec3 albedo = am.rgb;
    const float metallic = clamp(am.a, 0.0, 1.0);
    // Open water (albedo alpha sentinel 2.0): resolve shades its reflection, sun
    // glints, depth tint and foam directly; tracing glossy GI rays here just
    // smeared bright sky across the stream and blew it out to a white sheet.
    if (am.a < -0.5) {
        imageStore(giDiffuseOut, p, vec4(0.0));
        imageStore(giSpecOut, p, vec4(0.0));
        imageStore(sunShadowOut, p, vec4(1.0, NRD_INF, 0.0, 1.0));
        imageStore(nrdDiffOut, p, vec4(0.0));
        imageStore(nrdSpecOut, p, vec4(0.0));
        imageStore(nrdPenumbraOut, p, vec4(NRD_FP16_MAX, 0.0, 0.0, 1.0));
        if ((lighting.flags & 256u) != 0u) {
            imageStore(rrDiffuseAlbedoOut, p, vec4(0.0));
            imageStore(rrSpecularAlbedoOut, p, vec4(0.0));
            imageStore(rrSpecHitDistanceOut, p, vec4(0.0));
        }
        return;
    }
    const vec3 V = normalize(frame.cameraPos.xyz - worldPos);
    const float maxDistance = max(lighting.rtMaxDistance, 0.001);
    // giSamplesPerPixel > 1 traces N independent full GI samples per pixel and
    // averages them; used as the high-spp reference for quality metrics. The
    // default 1 keeps the original single-sample result bit-for-bit.
    const int spp = clamp(lighting.giSamplesPerPixel, 1, 16);
    const uint pixelHash = uint(p.x) + uint(p.y) * 1973u + sharcBlock.frameIndex * 104729u;
    const vec3 origin = worldPos + N * 0.03;

    const float specGate = max(sharcBlock.specularRoughnessGate, 0.0);
    const float specReuse = 0.60;
    const float sharpWeight = 1.0 - smoothstep(specGate, max(specReuse, specGate + 1e-3), roughness);

    vec3 diffAcc = vec3(0.0);
    vec3 sharpAcc = vec3(0.0);
    float diffHitAcc = 0.0;
    float sharpHitAcc = 0.0;

    for (int s = 0; s < 16; ++s) {
        if (s >= spp) {
            break;
        }
        const uint seedBase = hashUint(pixelHash + uint(s) * 2654435761u);
        uint rng = seedBase;

        // ---- Bounce 1 sharp diffuse hemisphere ray ----
        vec3 diffRad = vec3(0.0);
        float diffHitT = NRD_INF;
        {
            const vec3 dir1 = sampleCosineHemisphere(N, nextRand(rng), nextRand(rng));
            const HybridHit h1 = traceHybridHit(origin, dir1, 0.02, maxDistance);
            if (h1.t < 0.0) {
                diffRad = evalSkyForDir(dir1);
            } else {
                diffHitT = h1.t;
                const vec3 rad1 = evalDirectSunBounce(h1, -dir1);
                // Single-bounce GI: the second bounce is approximated by sky
                // ambient on the hit normal (one fewer ray-query per pixel).
                const float b2u1 = nextRand(rng);
                const float b2u2 = nextRand(rng);
                const vec3 throughput = h1.albedo * (1.0 - h1.metallic);
                const vec3 b2dir = sampleCosineHemisphere(h1.normal, b2u1, b2u2);
                diffRad = rad1 + throughput * (evalSkyForDir(b2dir) * 0.30);
            }
        }

        // ---- Bounce 1 glossy reflection ray with roughness blend ----
        // Smooth surfaces trace one sharp reflection ray per pixel up to the
        // ~0.35 gate; rough surfaces (> ~0.6) reuse the diffuse bounce; the band
        // between blends smoothly so mid-roughness surfaces fade between the two.
        vec3 sharpSpecRad = vec3(0.0);
        float sharpSpecHitT = NRD_INF;
        if (sharpWeight > 0.001) {
            const vec3 dir1 = sampleSpecularDirection(N, V, roughness, nextRand(rng), nextRand(rng));
            const HybridHit s1 = traceHybridHit(origin, dir1, 0.02, maxDistance);
            if (s1.t < 0.0) {
                sharpSpecRad = evalSkyForDir(dir1);
            } else {
                sharpSpecHitT = s1.t;
                const vec3 V1 = -dir1;
                const vec3 rad1 = evalDirectSunBounce(s1, V1);
                const vec3 dir2 = sampleSpecularDirection(s1.normal, V1, s1.roughness,
                    nextRand(rng), nextRand(rng));
                const vec3 F0 = mix(vec3(0.04), s1.albedo, s1.metallic);
                // Single-bounce glossy: reflected environment without a second ray.
                sharpSpecRad = rad1 + F0 * evalSkyForDir(dir2);
            }
        }

        diffAcc += diffRad;
        diffHitAcc += diffHitT;
        sharpAcc += sharpSpecRad;
        sharpHitAcc += sharpSpecHitT;
    }

    const float invSpp = 1.0 / float(spp);
    const vec3 diffRad = diffAcc * invSpp;
    const vec3 sharpSpecRad = sharpAcc * invSpp;
    const float diffHitT = diffHitAcc * invSpp;
    const float sharpSpecHitT = sharpHitAcc * invSpp;

    // The NRD REBLUR_DIFFUSE_SPECULAR group does not consume penumbra or shadow
    // outputs and the sigma pass is skipped, so the former per-pixel sun shadow
    // ray here was traced into nothing. Keep the images neutral with one store.
    imageStore(sunShadowOut, p, vec4(1.0, NRD_INF, 0.0, 1.0));
    imageStore(nrdPenumbraOut, p, vec4(NRD_FP16_MAX, 0.0, 0.0, 1.0));

    const vec3 specRad = mix(diffRad, sharpSpecRad, sharpWeight);
    const float specHitT = mix(diffHitT, sharpSpecHitT, sharpWeight);

    imageStore(giDiffuseOut, p, vec4(diffRad, diffHitT));
    imageStore(giSpecOut, p, vec4(specRad, specHitT));

    // ---- DLSS Ray Reconstruction guide outputs ----
    if ((lighting.flags & 256u) != 0u) {
        const vec3 rrDiffAlbedo = albedo * (1.0 - metallic);
        const vec3 rrF0 = mix(vec3(0.04), albedo, metallic);
        const float rrNdotV = clamp(dot(N, V), 0.001, 1.0);
        const vec2 rrBrdf = textureLod(brdfLutTex, vec2(rrNdotV, roughness), 0.0).rg;
        const vec3 rrSpecAlbedo = clamp(rrF0 * rrBrdf.x + vec3(rrBrdf.y), vec3(0.0), vec3(1.0));
        const float rrHit = (specHitT >= NRD_INF * 0.5 || specHitT < 0.0)
            ? 100000.0 : min(specHitT, 100000.0);
        imageStore(rrDiffuseAlbedoOut, p, vec4(rrDiffAlbedo, 1.0));
        imageStore(rrSpecularAlbedoOut, p, vec4(rrSpecAlbedo, 1.0));
        imageStore(rrSpecHitDistanceOut, p, vec4(rrHit, 0.0, 0.0, 1.0));
    }

    // ---- NRD front-end packing ----
    const vec3 F0p = mix(vec3(0.04), albedo, metallic);
    vec3 diffFactor;
    vec3 specFactor;
    nrdMaterialFactors(N, V, albedo, F0p, roughness, diffFactor, specFactor);
    const vec3 demodDiff = (albedo * diffRad) / max(diffFactor, vec3(0.02));
    const float diffNormHit = nrdReblurGetNormHitDist(diffHitT, depth, roughness);
    const float specNormHit = nrdReblurGetNormHitDist(specHitT, depth, roughness);
    imageStore(nrdDiffOut, p, nrdReblurPackRadianceAndNormHitDist(demodDiff, diffNormHit, true));
    imageStore(nrdSpecOut, p, nrdReblurPackRadianceAndNormHitDist(specRad, specNormHit, true));
}
