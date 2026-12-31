#version 460

#extension GL_EXT_nonuniform_qualifier : require
#extension GL_EXT_ray_query : enable

layout(set = 0, binding = 0) uniform sampler2D textures[];

struct GpuMaterial {
    vec4 baseColorFactor;
    vec4 emissiveFactor;
    float metallicFactor;
    float roughnessFactor;
    uint baseColorTexture;
    uint metallicRoughnessTexture;
    uint normalTexture;
    uint occlusionTexture;
    uint emissiveTexture;
    uint reserved;
    uint heightTexture;
    uint pad1;
    uint pad2;
    uint pad3;
    uint altBaseColorTexture;
    uint altMetallicRoughnessTexture;
    uint altNormalTexture;
    uint altOcclusionTexture;
    uint altHeightTexture;
    uint alt2BaseColorTexture;
    uint alt2MetallicRoughnessTexture;
    uint alt2NormalTexture;
    uint alt2OcclusionTexture;
    uint alt2HeightTexture;
    uint alt3BaseColorTexture;
    uint alt3MetallicRoughnessTexture;
    uint alt3NormalTexture;
    uint alt3OcclusionTexture;
    uint alt3HeightTexture;
    uint pad4;
};
layout(std430, set = 0, binding = 1) readonly buffer MaterialBuffer { GpuMaterial materials[]; };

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
    vec4 foliageWindParams;
} frame;

struct Vertex { float px, py, pz; float nx, ny, nz; float u, v; };
struct Instance {
    mat4 model;
    uint materialIndex;
    uint meshletStart;
    uint meshletCount;
    uint triangleBase;
    vec4 lodParams;
    vec4 damageParams;
    vec4 crackA;
    vec4 crackB;
    vec4 crackC;
    vec4 crackD;
    vec4 crackE;
    vec4 crackF;
    vec4 windParams;
};
layout(set = 1, binding = 0) readonly buffer VertexBuffer { Vertex vertices[]; };
layout(set = 1, binding = 1) readonly buffer IndexBuffer { uint indices[]; };
layout(set = 1, binding = 3) readonly buffer InstanceBuffer { Instance instances[]; };
layout(set = 1, binding = 23) readonly buffer TriangleMaterialBuffer { uint triangleMaterials[]; };
#include "lighting_seams.glsl"
#include "local_damage.glsl"

layout(set = 1, binding = 15) uniform samplerCube irradianceCube;
layout(set = 1, binding = 16) uniform samplerCube prefilteredCube;
layout(set = 1, binding = 17) uniform sampler2D brdfLut;
layout(set = 1, binding = 18) uniform accelerationStructureEXT tlas;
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
#include "rt_alpha.glsl"
#include "point_lights.glsl"

layout(push_constant) uniform PushConstants {
    mat4 model;
    uint materialIndex;
    float swing;
    float skin; // 1 = bare skin: light bleeds through thin parts and softens the terminator
} pc;

layout(location = 0) in vec3 vWorldPos;
layout(location = 1) in vec3 vNormal;
layout(location = 2) in vec2 vUv;

layout(location = 0) out vec4 outColor;

const float PI = 3.14159265359;

// GGX distribution + Smith visibility + Schlick Fresnel. The visibility term
// already folds in 1/(4*NoV*NoL); the caller multiplies by NoL.
vec3 ggxLight(vec3 N, vec3 V, vec3 L, vec3 F0, float alpha, float alpha2,
              float NdotV) {
    const float NoL = max(dot(N, L), 0.0);
    if (NoL <= 0.0) return vec3(0.0);
    const vec3 H = normalize(V + L);
    const float NoH = max(dot(N, H), 0.0);
    const float VoH = max(dot(V, H), 0.0);
    const float dDen = NoH * NoH * (alpha2 - 1.0) + 1.0;
    const float D = alpha2 / (PI * dDen * dDen + 1e-7);
    const float k = alpha * 0.5;
    const float gv = NdotV / (NdotV * (1.0 - k) + k);
    const float gl = NoL / (NoL * (1.0 - k) + k);
    const float G = gv * gl / (4.0 * NdotV * NoL + 1e-5);
    const vec3 F = F0 + (vec3(1.0) - F0) * pow(1.0 - VoH, 5.0);
    return F * (D * G * NoL);
}

vec3 rotateSkyDirection(vec3 direction, float angle) {
    const float c = cos(angle);
    const float s = sin(angle);
    return vec3(c * direction.x + s * direction.z, direction.y,
                -s * direction.x + c * direction.z);
}

vec3 rotateSkyToLiveSun(vec3 dir) {
    if ((lighting.flags & 8u) != 0u) return dir;
    const vec3 bakedRaw = vec3(lighting.skySunDirX, lighting.skySunDirY, lighting.skySunDirZ);
    if (dot(bakedRaw, bakedRaw) < 1e-6) return dir;
    const vec3 baked = normalize(bakedRaw);
    const vec3 live = normalize(frame.lightDir.xyz);
    const vec3 axisRaw = cross(live, baked);
    const float sinA = length(axisRaw);
    const float cosA = clamp(dot(live, baked), -1.0, 1.0);
    if (sinA < 1e-5) return dir;
    const vec3 axis = axisRaw / sinA;
    return normalize(dir * cosA + cross(axis, dir) * sinA +
        axis * dot(axis, dir) * (1.0 - cosA));
}

// Same sky the bounced light of the world samples: the computed one when it is active,
// otherwise the photographed one.
vec3 sceneSky(vec3 dir, float lod) {
    if ((lighting.flags & 8u) != 0u) {
        const vec2 clouds = weatherCloudWindOffset(frame.weatherWind, frame.weatherTime);
        return evalSkyRadiance(normalize(vec3(dir.x, max(dir.y, 0.04), dir.z)),
            normalize(frame.lightDir.xyz), lighting.flags, frame.weatherSky.z, frame.weatherSky.x,
            frame.weatherSky.y, clouds, frame.weatherExtra.x, frame.weatherExtra2.w) *
            max(lighting.skyMultiScatter, 0.0);
    }
    return textureLod(prefilteredCube, rotateSkyToLiveSun(
        rotateSkyDirection(dir, lighting.skyRotation)), lod).rgb * lighting.iblIntensity;
}

void main() {
    const uint mi = pc.materialIndex;
    const vec4 baseCol = materials[mi].baseColorFactor *
        texture(textures[nonuniformEXT(materials[mi].baseColorTexture)], vUv);
    const vec4 mr = texture(textures[nonuniformEXT(materials[mi].metallicRoughnessTexture)], vUv);
    const float roughness = clamp((mr.g > 1e-4 ? mr.g : mr.r) *
        materials[mi].roughnessFactor, 0.05, 1.0);
    const float metallic = clamp(mr.b * materials[mi].metallicFactor, 0.0, 1.0);
    const vec2 normalTS = texture(
        textures[nonuniformEXT(materials[mi].normalTexture)], vUv).xy * 2.0 - 1.0;

    vec3 N = normalize(vNormal);
    const vec3 V = normalize(frame.cameraPos.xyz - vWorldPos);
    if (dot(N, V) < 0.0) N = -N;
    const vec3 dp1 = dFdx(vWorldPos);
    const vec3 dp2 = dFdy(vWorldPos);
    const vec2 duv1 = dFdx(vUv);
    const vec2 duv2 = dFdy(vUv);
    const vec3 dp2perp = cross(dp2, N);
    const vec3 dp1perp = cross(N, dp1);
    const vec3 T = dp2perp * duv1.x + dp1perp * duv2.x;
    const vec3 B = dp2perp * duv1.y + dp1perp * duv2.y;
    const float det = max(dot(T, T), dot(B, B));
    if (det > 1e-12) {
        const float invmax = inversesqrt(det);
        N = normalize((T * normalTS.x + B * normalTS.y) * invmax + N);
    }

    // The hands stand in the scene, so they are lit by it: the same sun, the same sky and
    // the same shadows as the ground under them. Fixed key and rim lights used to be added
    // here; in shade the camera exposure rises and those turned skin and wood pure white.
    const vec3 L = normalize(frame.lightDir.xyz);
    const float NdotV = max(dot(N, V), 1e-4);
    const vec3 radiance = frame.lightColor.rgb * frame.lightDir.w;
    const vec3 F0 = mix(vec3(pc.skin > 0.5 ? 0.028 : 0.04), baseCol.rgb, metallic);
    // Bumps smaller than a pixel widen the highlight instead of glittering; this pass has
    // no temporal filter to average them.
    const vec3 dNx = dFdx(N);
    const vec3 dNy = dFdy(N);
    const float bumpVariance = min(0.5 * (dot(dNx, dNx) + dot(dNy, dNy)), 0.35);
    const float alpha = clamp(sqrt(pow(roughness, 4.0) + bumpVariance), 0.045, 1.0);
    const float alpha2 = alpha * alpha;
    const vec3 origin = vWorldPos + N * 0.02;
    const float maxDistance = max(lighting.rtMaxDistance, 0.001);

    // This close to the eye the shadow of a leaf is a wide soft gradient. One ray per pixel cut
    // it into hard black patches on the skin, and this pass has no temporal filter to soften it:
    // sixteen rays from a disc the width of a hand towards the disc of the sun.
    float shadow = 1.0;
    if ((lighting.flags & 1u) != 0u) {
        const vec3 su = abs(L.y) < 0.99 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
        const vec3 st = normalize(cross(su, L));
        const vec3 sb = cross(L, st);
        float seenSun = 0.0;
        for (int i = 0; i < 16; ++i) {
            const float rad = sqrt((float(i) + 0.5) / 16.0);
            const float ang = 2.39996323 * float(i);
            const vec2 q = rad * vec2(cos(ang), sin(ang));
            const vec3 from = origin + (st * q.x + sb * q.y) * 0.085;
            const vec3 to = normalize(L + (st * q.x + sb * q.y) * 0.014);
            rayQueryEXT rq;
            rayQueryInitializeEXT(rq, tlas, gl_RayFlagsTerminateOnFirstHitEXT,
                RT_MASK_NO_WATER, from, 0.001, to, maxDistance);
            RT_TRAVERSE(rq, from, to);
            seenSun += rayQueryGetIntersectionTypeEXT(rq, true) ==
                gl_RayQueryCommittedIntersectionNoneEXT ? 1.0 : 0.0;
        }
        shadow = smoothstep(0.0, 1.0, seenSun / 16.0);
    }

    // Sky light through what is really open above and around the camera. Six fixed world
    // directions: no noise, although this pass runs after temporal accumulation.
    const vec3 skyDirs[6] = vec3[6](
        vec3(0.0, 1.0, 0.0), vec3(0.866, 0.5, 0.0), vec3(0.268, 0.5, 0.824),
        vec3(-0.701, 0.5, 0.509), vec3(-0.701, 0.5, -0.509), vec3(0.268, 0.5, -0.824));
    vec3 upSky = vec3(0.0);
    const vec3 eye = frame.cameraPos.xyz;
    const vec3 R = reflect(-V, N);
    vec3 skyLight = vec3(0.0);
    float weightSum = 0.0;
    float open = 0.0;
    float openSpec = 0.0;
    float specSum = 0.0;
    for (int i = 0; i < 6; ++i) {
        rayQueryEXT rq;
        rayQueryInitializeEXT(rq, tlas, gl_RayFlagsTerminateOnFirstHitEXT,
            RT_MASK_NO_WATER, eye, 0.05, skyDirs[i], min(maxDistance, 60.0));
        RT_TRAVERSE(rq, eye, skyDirs[i]);
        const float seen = rayQueryGetIntersectionTypeEXT(rq, true) ==
            gl_RayQueryCommittedIntersectionNoneEXT ? 1.0 : 0.0;
        const float w = 0.12 + max(dot(N, skyDirs[i]), 0.0);
        const vec3 c = sceneSky(skyDirs[i], 5.0);
        upSky += c / 6.0;
        // A blocked direction still returns some light from the lit surfaces around it.
        skyLight += w * c * mix(0.10, 1.0, seen);
        weightSum += w;
        open += seen / 6.0;
        const float ws = pow(max(dot(R, skyDirs[i]) * 0.5 + 0.5, 0.0), 6.0) + 0.01;
        openSpec += ws * seen;
        specSum += ws;
    }
    skyLight /= weightSum;
    openSpec /= specSum;
    const float hemi = 0.62 + 0.38 * N.y; // less from below, but the ground bounces back
    const vec3 bounce = vec3(0.115, 0.095, 0.070) * (radiance * max(L.y, 0.0) *
        mix(0.25, 1.0, shadow) / PI + upSky * open) * (0.5 - 0.5 * N.y);

    const vec3 diffColor = baseCol.rgb * (1.0 - metallic);
    const float ao = texture(textures[nonuniformEXT(materials[mi].occlusionTexture)], vUv).r;
    const float rawNoL = dot(N, L);
    vec3 sunDiffuse = vec3(max(rawNoL, 0.0));
    if (pc.skin > 0.5) {
        // Light travels furthest in red: the shadow edge on skin glows warm, not grey.
        sunDiffuse = clamp((vec3(rawNoL) + vec3(0.34, 0.12, 0.06)) / vec3(1.34, 1.12, 1.06), 0.0, 1.0);
        const float through = pow(clamp(dot(V, -L), 0.0, 1.0), 4.0) * pow(1.0 - NdotV, 1.5);
        sunDiffuse += vec3(0.55, 0.14, 0.05) * through;
    }
    vec3 outCol = diffColor * radiance * shadow * sunDiffuse / PI;
    outCol += ggxLight(N, V, L, F0, alpha, alpha2, NdotV) * radiance * shadow;
    outCol += diffColor * ao * (skyLight * hemi + bounce);
    // Candles, fires and lanterns light the hands too. Without them the hands were a black
    // cut-out in every lit room.
    const vec3 lamp = evalLocalLights(vWorldPos, N, V, baseCol.rgb, roughness, metallic, false);
    // The side turned away from the flame still gets what the walls give back.
    const vec3 lampBack = evalLocalLights(vWorldPos, V, V, baseCol.rgb, 1.0, 0.0, false);
    outCol += lamp + 0.30 * ao * lampBack;

    const float maxLod = max(float(textureQueryLevels(prefilteredCube) - 1), 0.0);
    const vec3 env = sceneSky(R, sqrt(alpha) * maxLod);
    const vec3 envLight = mix(upSky * 0.10 + bounce, env, openSpec * smoothstep(-0.25, 0.25, R.y));
    const vec2 brdf = texture(brdfLut, vec2(NdotV, roughness)).rg;
    const vec3 Fenv = F0 + (max(vec3(1.0 - roughness), F0) - F0) * pow(1.0 - NdotV, 5.0);
    outCol += envLight * (Fenv * brdf.x + brdf.y) * ao;
    // Edge separation relative to the light that is actually there.
    outCol += skyLight * diffColor * pow(1.0 - NdotV, 4.0) * 0.35;
    if (any(isnan(outCol)) || any(isinf(outCol))) outCol = vec3(0.0);
    outColor = vec4(max(outCol, vec3(0.0)), 1.0);
}
