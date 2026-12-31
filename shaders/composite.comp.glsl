#version 460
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
#include "weather_common.glsl"
#include "lighting_seams.glsl"

layout(local_size_x = 16, local_size_y = 16) in;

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
} frame;

layout(set = 1, binding = 31) uniform sampler2D hdrInputTex;
layout(set = 1, binding = 32) uniform sampler2D albedoMetalTex;
layout(set = 1, binding = 27) uniform sampler2D normalRoughTex;
layout(set = 1, binding = 33) uniform sampler2D giDiffuseTex;
layout(set = 1, binding = 34) uniform sampler2D giSpecularTex;
layout(set = 1, binding = 40) uniform sampler2D nrdDiffOutTex;
layout(set = 1, binding = 41) uniform sampler2D nrdSpecOutTex;
layout(set = 1, binding = 26) uniform sampler2D viewZTex;
layout(set = 1, binding = 25) uniform sampler2D motionVectorsTex;
layout(set = 1, binding = 56) uniform sampler2D volHistTexA;
layout(set = 1, binding = 57) uniform sampler2D volHistTexB;

layout(push_constant) uniform CompositePush {
    float volParity;   // 0 = histA is current, 1 = histB is current
    float volBlend;    // reserved
    float pad0;
    float pad1;
} pc;
layout(set = 1, binding = 22) readonly buffer LightingBuffer {
    float sunDirectionX;
    float sunDirectionY;
    float sunDirectionZ;
    float sunIntensity;
    float sunColorR;
    float sunColorG;
    float sunColorB;
    float sunAngularRadius;
    float iblIntensity;
    float skyRotation;
    float giIntensity;
    float rtMaxDistance;
    int giSamplesPerPixel;
    uint flags;
    float temporalHistoryWeight;
    float debugView;
    float skyBlend;
    float skySunDirX;
    float skySunDirY;
    float skySunDirZ;
    float foliageTranslucency;
    float fabricSheen;
    float giShadowSampleCount;
    float skyMultiScatter;
    float skyDiscIntensity;
    float denoiserBlend;
} lighting;
layout(set = 1, binding = 36, rgba16f) uniform writeonly image2D compositeOut;

vec3 physicalSky(vec3 dir, vec3 sunDir) {
    const vec2 cloudOffset = weatherCloudWindOffset(frame.weatherWind, frame.weatherTime);
    return evalPhysicalSky(dir, sunDir, 0.0, frame.weatherSky.z, frame.weatherSky.x,
        frame.weatherSky.y, cloudOffset, frame.weatherExtra.x, frame.weatherExtra2.w) *
        max(lighting.skyMultiScatter, 0.0);
}

vec3 viewDirection(ivec2 p, ivec2 size) {
    const vec2 uv = (vec2(p) + 0.5) / vec2(size);
    const vec2 ndc = uv * 2.0 - 1.0;
    const vec4 farPoint = frame.invViewProj * vec4(ndc, 1.0, 1.0);
    const vec3 world = farPoint.xyz / farPoint.w;
    return normalize(world - frame.cameraPos.xyz);
}

vec3 worldPositionFromDepth(ivec2 p, ivec2 size, float viewZ) {
    const vec3 rayDir = viewDirection(p, size);
    const vec4 center = frame.invViewProj * vec4(0.0, 0.0, 1.0, 1.0);
    const vec3 forward = normalize(center.xyz / center.w - frame.cameraPos.xyz);
    const float cosF = max(dot(rayDir, forward), 1e-3);
    return frame.cameraPos.xyz + rayDir * (viewZ / cosF);
}

// Depth-aware bilateral upsample of the half-resolution volumetric buffer.
vec3 upsampleVolumetric(sampler2D volTex, ivec2 p, ivec2 size, float viewZ) {
    const ivec2 vs = textureSize(volTex, 0);
    const vec2 uv = (vec2(p) + 0.5) / vec2(size);
    const vec2 c = uv * vec2(vs) - 0.5;
    const ivec2 base = ivec2(floor(c));
    const vec2 f = c - vec2(base);
    const float zc = min(viewZ, 1e5);
    vec3 sum = vec3(0.0);
    float wsum = 0.0;
    for (int j = 0; j < 2; ++j) {
        for (int i = 0; i < 2; ++i) {
            const ivec2 t = clamp(base + ivec2(i, j), ivec2(0), vs - 1);
            const float bw = ((i == 0) ? (1.0 - f.x) : f.x) * ((j == 0) ? (1.0 - f.y) : f.y);
            const vec4 v = texelFetch(volTex, t, 0);
            const ivec2 fp = clamp(ivec2((vec2(t) + 0.5) * vec2(size) / vec2(vs)),
                ivec2(0), size - 1);
            const float zt = min(texelFetch(viewZTex, fp, 0).r, 1e5);
            // Strict scene-depth occlusion: reject any volumetric sample whose
            // scene depth lies behind this pixel (foreground characters keep a
            // clean silhouette; lantern fog behind them never bleeds in front).
            if (zt > zc + max(0.03 * zc, 0.08)) {
                continue;
            }
            const float wd = exp(-abs(zt - zc) / max(0.02 * zc, 0.25));
            const float w = bw * (wd + 1e-4);
            sum += v.rgb * w;
            wsum += w;
        }
    }
    return min(sum / max(wsum, 1e-5), vec3(2.0));
}

void main() {
    const ivec2 p = ivec2(gl_GlobalInvocationID.xy);
    const ivec2 size = imageSize(compositeOut);
    if (p.x >= size.x || p.y >= size.y) {
        return;
    }
    if ((lighting.flags & 128u) != 0u) {
        // Debug: reflections only (denoised specular GI contribution).
        vec3 refl = vec3(0.0);
        const float reflViewZ = texelFetch(viewZTex, p, 0).r;
        if ((lighting.flags & 2u) != 0u && reflViewZ < 1e5) {
            const vec4 am = texelFetch(albedoMetalTex, p, 0);
            const vec4 nr = texelFetch(normalRoughTex, p, 0);
            const vec3 N = normalize(nr.xyz);
            const float roughness = clamp(nr.w, 0.045, 1.0);
            const vec3 albedo = am.rgb;
            const float metallic = clamp(am.a, 0.0, 1.0);
            const vec3 V = normalize(frame.cameraPos.xyz - worldPositionFromDepth(p, size, reflViewZ));
            const vec3 F0 = mix(vec3(0.04), albedo, metallic);
            vec3 diffFactor;
            vec3 specFactor;
            nrdMaterialFactors(N, V, albedo, F0, roughness, diffFactor, specFactor);
            if ((lighting.flags & 4u) != 0u) {
                const vec3 specRad =
                    nrdReblurUnpackRadianceAndNormHitDist(texelFetch(nrdSpecOutTex, p, 0)).rgb;
                refl = specRad * specFactor * lighting.giIntensity;
            } else {
                const vec4 gs = texelFetch(giSpecularTex, p, 0);
                refl = gs.rgb * F0 * (1.0 - roughness) * 0.5 * lighting.giIntensity;
            }
        }
        imageStore(compositeOut, p, vec4(max(refl, vec3(0.0)), 1.0));
        return;
    }
    if (lighting.debugView > 8.5 && lighting.debugView < 9.5) {
        // E22 debug view: bounce light only (diffuse GI contribution, no direct
        // sun, sky IBL, local lights or emissive).
        vec3 bounce = vec3(0.0);
        const float bounceViewZ = texelFetch(viewZTex, p, 0).r;
        if ((lighting.flags & 2u) != 0u && bounceViewZ < 1e5) {
            const vec4 am = texelFetch(albedoMetalTex, p, 0);
            const vec4 nr = texelFetch(normalRoughTex, p, 0);
            const vec3 N = normalize(nr.xyz);
            const float roughness = clamp(nr.w, 0.045, 1.0);
            const vec3 albedo = am.rgb;
            const float metallic = clamp(am.a, 0.0, 1.0);
            const vec3 V = normalize(frame.cameraPos.xyz -
                worldPositionFromDepth(p, size, bounceViewZ));
            const vec3 F0 = mix(vec3(0.04), albedo, metallic);
            vec3 diffFactor;
            vec3 specFactor;
            nrdMaterialFactors(N, V, albedo, F0, roughness, diffFactor, specFactor);
            if ((lighting.flags & 4u) != 0u) {
                const vec3 diffRad =
                    nrdReblurUnpackRadianceAndNormHitDist(texelFetch(nrdDiffOutTex, p, 0)).rgb;
                const float ao = clamp(texelFetch(motionVectorsTex, p, 0).w, 0.0, 1.0);
                bounce = diffRad * diffFactor * ao * lighting.giIntensity;
            } else {
                const vec4 gd = texelFetch(giDiffuseTex, p, 0);
                const bool rrPath = (lighting.flags & 256u) != 0u;
                const float ao = clamp(texelFetch(motionVectorsTex, p, 0).w, 0.0, 1.0);
                bounce = (rrPath ? gd.rgb * diffFactor : albedo * gd.rgb) * ao *
                    lighting.giIntensity;
            }
        }
        imageStore(compositeOut, p, vec4(max(bounce, vec3(0.0)), 1.0));
        return;
    }
    if (lighting.debugView > 9.5) {
        // Texture density (E22): resolve already wrote the false-colour map; pass
        // it through without haze, GI, volumetrics or SHaRC debug output.
        imageStore(compositeOut, p, texelFetch(hdrInputTex, p, 0));
        return;
    }
    if (lighting.debugView > 3.5) {
        SharcParameters sp = sharcMakeParameters();
        if (lighting.debugView < 4.5) {
            const vec3 dbg = HashGridDebugOccupancy(uvec2(p), uvec2(size), sp.hashMapData);
            imageStore(compositeOut, p, vec4(dbg, 1.0));
            return;
        }
        const float z = texelFetch(viewZTex, p, 0).r;
        vec3 dbg = vec3(0.02, 0.02, 0.04);
        if (z < 1e5) {
            SharcHitData hitData;
            hitData.positionWorld = worldPositionFromDepth(p, size, z);
            hitData.normalWorld = normalize(texelFetch(normalRoughTex, p, 0).xyz);
            vec3 rad;
            if (SharcGetCachedRadiance(sp, hitData, rad, false)) {
                dbg = clamp(rad * 0.25, vec3(0.0), vec3(1.0));
            }
        }
        imageStore(compositeOut, p, vec4(dbg, 1.0));
        return;
    }
    vec3 col = texelFetch(hdrInputTex, p, 0).rgb;
    const float viewZ = texelFetch(viewZTex, p, 0).r;
    if ((lighting.flags & 2u) != 0u) {
        const vec4 am = texelFetch(albedoMetalTex, p, 0);
        const vec4 nr = texelFetch(normalRoughTex, p, 0);
        if ((lighting.flags & 256u) != 0u && viewZ < 1e5) {
            // DLSS Ray Reconstruction path: add the noisy ray-traced GI so the
            // RR denoiser receives raw diffuse + specular radiance.
            const vec3 N = normalize(nr.xyz);
            const float roughness = clamp(nr.w, 0.045, 1.0);
            const vec3 albedo = am.rgb;
            const float metallic = clamp(am.a, 0.0, 1.0);
            const vec3 V = normalize(frame.cameraPos.xyz - worldPositionFromDepth(p, size, viewZ));
            const vec3 F0 = mix(vec3(0.04), albedo, metallic);
            vec3 diffFactor;
            vec3 specFactor;
            nrdMaterialFactors(N, V, albedo, F0, roughness, diffFactor, specFactor);
            const float ao = clamp(texelFetch(motionVectorsTex, p, 0).w, 0.0, 1.0);
            const vec4 gd = texelFetch(giDiffuseTex, p, 0);
            const vec4 gs = texelFetch(giSpecularTex, p, 0);
            // Open water (very glossy, non-metal, low albedo): resolve already
            // shades its sky reflection and sun glints; the GI spec floor rays
            // smear bright sky across the whole stream, so mute them here.
            if (am.a < -0.5) {
                specFactor = vec3(0.0);
                diffFactor = vec3(0.0);
            }
            col += gd.rgb * diffFactor * ao * lighting.giIntensity;
            col += gs.rgb * specFactor * lighting.giIntensity;
        } else if ((lighting.flags & 4u) != 0u && viewZ < 1e5) {
            // NRD denoised path: unpack YCoCg radiance, then remodulate with
            // the same material factors used by the GI front-end.
            const vec3 N = normalize(nr.xyz);
            const float roughness = clamp(nr.w, 0.045, 1.0);
            const vec3 albedo = am.rgb;
            const float metallic = clamp(am.a, 0.0, 1.0);
            const vec3 V = normalize(frame.cameraPos.xyz - worldPositionFromDepth(p, size, viewZ));
            const vec3 F0 = mix(vec3(0.04), albedo, metallic);
            vec3 diffFactor;
            vec3 specFactor;
            nrdMaterialFactors(N, V, albedo, F0, roughness, diffFactor, specFactor);
            const float ao = clamp(texelFetch(motionVectorsTex, p, 0).w, 0.0, 1.0);
            const float denoiseW = clamp(lighting.denoiserBlend, 0.0, 1.0);
            const vec3 rawDiff = texelFetch(giDiffuseTex, p, 0).rgb;
            const vec3 rawSpec = texelFetch(giSpecularTex, p, 0).rgb;
            vec3 cleanDiff = nrdReblurUnpackRadianceAndNormHitDist(texelFetch(nrdDiffOutTex, p, 0)).rgb;
            vec3 cleanSpec = nrdReblurUnpackRadianceAndNormHitDist(texelFetch(nrdSpecOutTex, p, 0)).rgb;
            // Nothing came out of the denoiser (a frame it skipped, or a broken history): the noisy
            // light is still the right amount of light, black is not.
            const float clean = dot(cleanDiff, vec3(1.0));
            if (!(clean > 1e-6) || isinf(clean)) {
                cleanDiff = rawDiff;
                cleanSpec = rawSpec;
            }
            const vec3 diffRad = mix(rawDiff, cleanDiff, denoiseW);
            const vec3 specRad = mix(rawSpec, cleanSpec, denoiseW);
            if (am.a < -0.5) {
                specFactor = vec3(0.0);
                diffFactor = vec3(0.0);
            }
            col += diffRad * diffFactor * ao * lighting.giIntensity;
            col += specRad * specFactor * lighting.giIntensity;
        } else if ((lighting.flags & 4u) == 0u) {
            // 2B-1 fallback when --denoise off: raw noisy GI buffers.
            const vec4 gd = texelFetch(giDiffuseTex, p, 0);
            const vec4 gs = texelFetch(giSpecularTex, p, 0);
            const float ao = clamp(texelFetch(motionVectorsTex, p, 0).w, 0.0, 1.0);
            const float waterNoGi = (am.a < -0.5) ? 0.0 : 1.0;
            col += am.rgb * gd.rgb * ao * lighting.giIntensity * waterNoGi;
            const vec3 F0 = mix(vec3(0.04), am.rgb, am.a);
            const float gloss = 1.0 - nr.a;
            col += gs.rgb * F0 * gloss * 0.5 * lighting.giIntensity * waterNoGi;
        }
    }
    if (frame.slice5Params0.y > 0.5) {
        // Slice 5 volumetric god rays: depth-aware bilateral upsample.
        vec3 vol = vec3(0.0);
        if (pc.volParity < 0.5) {
            vol = upsampleVolumetric(volHistTexA, p, size, viewZ);
        } else {
            vol = upsampleVolumetric(volHistTexB, p, size, viewZ);
        }
        col += min(vol, vec3(1.5));
    }
    // Bit 4 = haze. (The old test also required bit 3 = physical sky, so haze never ran
    // with the default HDRI sky and the HDRI branch below was unreachable.)
    if ((lighting.flags & 16u) != 0u && viewZ < 1e5) {
        // Weather-driven aerial haze, distance-start ramp. Physical sky mode
        // evaluates the analytic sky; HDRI mode tints the haze toward the
        // active photographed sky's average horizon radiance.
        const vec3 L = normalize(frame.lightDir.xyz);
        const vec3 dir = viewDirection(p, size);
        vec3 hazeCol;
        if ((lighting.flags & 8u) != 0u) {
            hazeCol = physicalSky(dir, L) * 0.85;
        } else {
            const float tint = clamp(frame.skyTint.w, 0.0, 1.0);
            hazeCol = mix(vec3(0.62, 0.68, 0.78), frame.skyTint.rgb, tint) *
                (0.80 + 0.20 * clamp(dir.y * 2.0 + 0.5, 0.0, 1.0));
        }
        const float mu = max(dot(dir, L), 0.0);
        const float aniso = clamp(frame.weatherSky.w, 0.0, 0.95);
        const float forwardScatter = pow(mu, mix(2.0, 18.0, aniso));
        hazeCol += frame.lightColor.rgb * frame.lightDir.w * 0.02 * forwardScatter *
            (0.2 + 0.8 * clamp(frame.weatherSky.x, 0.0, 1.0));
        const float fogDensity = max(frame.weatherFog.x, 0.0);
        const float fogStart = max(frame.weatherFog.y, 0.0);
        const float fogMax = clamp(frame.weatherFog.z, 0.0, 1.0);
        const float fog = 1.0 - exp(-max(viewZ - fogStart, 0.0) * fogDensity);
        col = mix(col, hazeCol, clamp(fog, 0.0, fogMax));
    }
    if (any(isnan(col)) || any(isinf(col))) {
        col = vec3(0.0);
    }
    imageStore(compositeOut, p, vec4(max(col, vec3(0.0)), 1.0));
}
