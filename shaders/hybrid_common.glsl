// Shared geometry/material ray-query helpers for the SHaRC update and GI
// query passes. Requires SharcCommon/sharc_common and lighting_seams.glsl to
// be included first.

struct Vertex {
    float px, py, pz;
    float nx, ny, nz;
    float u, v;
};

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

layout(set = 0, binding = 0) uniform sampler2D textures[];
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
} frame;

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
layout(set = 1, binding = 11) uniform usampler2D visibilityTex;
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
layout(set = 1, binding = 23) readonly buffer TriangleMaterialBuffer { uint triangleMaterials[]; };
layout(set = 1, binding = 26) uniform sampler2D viewZTex;
layout(set = 1, binding = 27) uniform sampler2D normalRoughTex;
layout(set = 1, binding = 32) uniform sampler2D albedoMetalTex;
layout(set = 1, binding = 62) uniform sampler2D equirectSkyA;
layout(set = 1, binding = 66) uniform sampler2D equirectSkyB;
#include "local_damage.glsl"
#include "rt_alpha.glsl"
#include "point_lights.glsl"

struct HybridHit {
    float t;
    uint tri;
    vec3 pos;
    vec3 geoNormal;
    vec3 normal;
    vec3 albedo;
    vec3 emissive;
    float roughness;
    float metallic;
    vec2 uv;
};

HybridHit traceHybridHit(vec3 rayO, vec3 rayD, float tMin, float tMax) {
    HybridHit h;
    h.t = -1.0;
    h.tri = 0xFFFFFFFFu;
    rayQueryEXT rq;
    // Leaf cards and cracked pieces are resolved per texel, so light passes between
    // needles and through torn holes exactly like the primary visibility pass.
    rayQueryInitializeEXT(rq, tlas, gl_RayFlagsNoneEXT, RT_MASK_ALL, rayO, tMin, rayD, tMax);
    RT_TRAVERSE(rq, rayO, rayD);
    if (rayQueryGetIntersectionTypeEXT(rq, true) == gl_RayQueryCommittedIntersectionNoneEXT) {
        return h;
    }
    h.t = max(rayQueryGetIntersectionTEXT(rq, true), 0.0);
    const uint instanceIndex = rayQueryGetIntersectionInstanceCustomIndexEXT(rq, true);
    const uint localPrimitive = rayQueryGetIntersectionPrimitiveIndexEXT(rq, true);
    h.tri = instances[instanceIndex].triangleBase + localPrimitive;
    // Hit positions are world space (rayO + rayD * t), so normals must be
    // lifted out of instance local space by the model matrix; otherwise bounce
    // shading on rotated/scaled bodies uses the unrotated local normal.
    const mat3 instModel3 = normalMatrix(mat3(instances[instanceIndex].model));
    const vec2 bary = rayQueryGetIntersectionBarycentricsEXT(rq, true);
    const float b0 = 1.0 - bary.x - bary.y;
    const uint i0 = indices[h.tri * 3u + 0u];
    const uint i1 = indices[h.tri * 3u + 1u];
    const uint i2 = indices[h.tri * 3u + 2u];
    const Vertex v0 = vertices[i0];
    const Vertex v1 = vertices[i1];
    const Vertex v2 = vertices[i2];
    const vec3 p0 = vec3(v0.px, v0.py, v0.pz);
    const vec3 p1 = vec3(v1.px, v1.py, v1.pz);
    const vec3 p2 = vec3(v2.px, v2.py, v2.pz);
    h.pos = rayO + rayD * h.t;
    vec3 geoN = cross(p1 - p0, p2 - p0);
    if (dot(geoN, geoN) < 1e-12) {
        geoN = vec3(0.0, 1.0, 0.0);
    } else {
        geoN = normalize(instModel3 * normalize(geoN));
    }
    if (dot(geoN, rayD) > 0.0) {
        geoN = -geoN;
    }
    h.geoNormal = geoN;
    vec3 vN = vec3(v0.nx, v0.ny, v0.nz) * b0 +
              vec3(v1.nx, v1.ny, v1.nz) * bary.x +
              vec3(v2.nx, v2.ny, v2.nz) * bary.y;
    if (dot(vN, vN) < 1e-12) {
        vN = geoN;
    } else {
        vN = normalize(instModel3 * vN);
    }
    if (dot(vN, rayD) > 0.0) {
        vN = -vN;
    }
    h.normal = vN;
    const vec2 uv = vec2(v0.u, v0.v) * b0 + vec2(v1.u, v1.v) * bary.x + vec2(v2.u, v2.v) * bary.y;
    h.uv = uv;
    const uint mat = triangleMaterials[h.tri];
    const GpuMaterial m = materials[mat];
    const bool whiteBase = (m.pad2 & 8u) != 0u;
    const bool whiteMr = (m.pad2 & 16u) != 0u;
    const bool whiteEmissive = (m.pad2 & 64u) != 0u;
    // Terrain vertices store (cavity, unused) in the UV slot: the ground texture is
    // projected in world space, so bounce light must use the same projection.
    const bool terrainHit = (m.pad1 & 1u) != 0u;
    const vec2 baseUv = terrainHit ? h.pos.xz * max(frame.terrainParams0.x, 0.001) : uv;
    const float baseLod = terrainHit ? 4.0 : 0.0;
    const vec4 baseSample = whiteBase ? vec4(1.0)
        : textureLod(textures[nonuniformEXT(m.baseColorTexture)], baseUv, baseLod);
    h.albedo = m.baseColorFactor.rgb * baseSample.rgb;
    const vec4 mrSample = whiteMr ? vec4(1.0)
        : textureLod(textures[nonuniformEXT(m.metallicRoughnessTexture)], baseUv, baseLod);
    h.roughness = clamp((mrSample.g > 1e-4 ? mrSample.g : mrSample.r) * m.roughnessFactor, 0.045, 1.0);
    if ((m.pad1 & 8u) != 0u) {
        h.roughness = max(h.roughness, 0.78);
    }
    h.metallic = clamp(mrSample.b * m.metallicFactor, 0.0, 1.0);
    h.emissive = (m.emissiveFactor.r <= 0.0 && m.emissiveFactor.g <= 0.0 && m.emissiveFactor.b <= 0.0)
        ? vec3(0.0)
        : m.emissiveFactor.rgb * (whiteEmissive ? vec3(1.0)
            : textureLod(textures[nonuniformEXT(m.emissiveTexture)], uv, 0.0).rgb);
    return h;
}

float traceShadowRay(vec3 origin, vec3 dir, float maxDistance) {
    rayQueryEXT rq;
    rayQueryInitializeEXT(rq, tlas, gl_RayFlagsTerminateOnFirstHitEXT,
        RT_MASK_ALL, origin, 0.02, dir, maxDistance);
    RT_TRAVERSE(rq, origin, dir);
    return (rayQueryGetIntersectionTypeEXT(rq, true) == gl_RayQueryCommittedIntersectionNoneEXT) ? 1.0 : 0.0;
}

vec3 evalDirectSun(const HybridHit h, vec3 V) {
    const vec3 L = normalize(frame.lightDir.xyz);
    const float maxDistance = max(lighting.rtMaxDistance, 0.001);
    const float ndl = max(dot(h.normal, L), 0.0);
    float vis = 0.0;
    float cloudSun = 1.0;
    if (ndl > 0.0) {
        const vec3 shadowOrigin = h.pos + h.geoNormal * 0.03 + h.normal * 0.01;
        vis = traceShadowRay(shadowOrigin, L, maxDistance);
        const vec2 cloudOffset = weatherCloudWindOffset(frame.weatherWind, frame.weatherTime);
        cloudSun = weatherSunCloudTransmission(h.pos, L, frame.weatherSky.x,
            frame.weatherSky.y, cloudOffset, frame.weatherExtra.x, frame.weatherExtra2.w);
    }
    const vec3 sunRadiance = frame.lightColor.rgb * frame.lightDir.w * ndl * vis * cloudSun /
        3.14159265;
    const vec3 direct = h.albedo * (1.0 - h.metallic) * sunRadiance;
    // Bounce hits keep local-light diffuse/specular but skip per-light RT shadow rays:
    // primary pixels already trace them in resolve, and a shadow ray per light per
    // bounce hit in the GI and SHaRC update passes multiplies gi_query cost.
    return direct + h.emissive +
        evalLocalLights(h.pos, h.normal, V, h.albedo, h.roughness, h.metallic, false);
}

// Bounce-hit sun lighting. The sun visibility ray is required: with a constant
// "mostly lit" factor every short GI ray that landed on nearby skin, wood or stone in
// shadow returned full sun colour, which painted orange glows into armpits, corners and
// under eaves (exactly the places that must be darkest).
// Set GI_BOUNCE_SUN_SHADOW to 0 only as a low-end quality tier.
#ifndef GI_BOUNCE_SUN_SHADOW
#define GI_BOUNCE_SUN_SHADOW 1
#endif
vec3 evalDirectSunBounce(const HybridHit h, vec3 V) {
#if GI_BOUNCE_SUN_SHADOW
    return evalDirectSun(h, V);
#else
    const vec3 L = normalize(frame.lightDir.xyz);
    const float ndl = max(dot(h.normal, L), 0.0);
    const vec2 cloudOffset = weatherCloudWindOffset(frame.weatherWind, frame.weatherTime);
    const float cloudSun = weatherSunCloudTransmission(h.pos, L, frame.weatherSky.x,
        frame.weatherSky.y, cloudOffset, frame.weatherExtra.x, frame.weatherExtra2.w);
    const vec3 sunRadiance = frame.lightColor.rgb * frame.lightDir.w * ndl * 0.35 * cloudSun /
        3.14159265;
    return h.albedo * (1.0 - h.metallic) * sunRadiance + h.emissive +
        evalLocalLights(h.pos, h.normal, V, h.albedo, h.roughness, h.metallic, false);
#endif
}

vec3 hybridTangent(vec3 N) {
    const vec3 up = abs(N.y) < 0.99 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
    return normalize(cross(up, N));
}

vec3 sampleCosineHemisphere(vec3 N, float u1, float u2) {
    const vec3 T = hybridTangent(N);
    const vec3 B = cross(N, T);
    const float phi = 6.28318530718 * u1;
    const float cosT = sqrt(clamp(u2, 0.0, 1.0));
    const float sinT = sqrt(max(1.0 - u2, 0.0));
    return normalize(T * (cos(phi) * sinT) + B * (sin(phi) * sinT) + N * cosT);
}

vec3 sampleSpecularDirection(vec3 N, vec3 V, float roughness, float u1, float u2) {
    const float a = max(roughness * roughness, 0.002);
    const float a2 = a * a;
    const float phi = 6.28318530718 * u1;
    const float cosTheta = sqrt((1.0 - u2) / max(1.0 + (a2 - 1.0) * u2, 1e-4));
    const float sinTheta = sqrt(max(1.0 - cosTheta * cosTheta, 0.0));
    const vec3 T = hybridTangent(N);
    const vec3 B = cross(N, T);
    const vec3 H = normalize(T * (cos(phi) * sinTheta) + B * (sin(phi) * sinTheta) + N * cosTheta);
    vec3 L = reflect(-V, H);
    if (dot(L, N) <= 0.0) {
        L = reflect(-V, N);
    }
    return normalize(L);
}

// Rotates a world-space sky lookup direction so the baked sun in an HDRI sky
// slot lands on the live sun direction. With physical sky the analytic sky
// already follows the live sun, so the direction is returned unchanged.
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

vec3 evalSkyForDir(vec3 dir) {
    if ((lighting.flags & 8u) == 0u) {
        // HDRI backdrop: sample the active photographed equirect (dual-slot
        // crossfade with the second slot) so GI sky misses carry the real sky.
        // Rotate the lookup so the baked sun follows the live sun direction.
        const vec3 sunDir = rotateSkyToLiveSun(dir);
        const vec3 sampleDir = normalize(vec3(sunDir.x, max(sunDir.y, 0.04), sunDir.z));
        const vec2 uv = vec2(atan(sampleDir.z, sampleDir.x) / 6.28318530718 + 0.5,
            0.5 - asin(clamp(sampleDir.y, -1.0, 1.0)) / 3.14159265359);
        const float blend = clamp(lighting.skyBlend, 0.0, 1.0);
        vec3 sky = textureLod(equirectSkyA, uv, 0.0).rgb;
        if (blend > 0.001) {
            sky = mix(sky, textureLod(equirectSkyB, uv, 0.0).rgb, blend);
        }
        // The analytic sun is added separately at every hit. Cap the photographed sun
        // disc so it is neither counted twice nor turned into GI fireflies.
        const float skyLum = dot(sky, vec3(0.2126, 0.7152, 0.0722));
        sky *= min(1.0, SKY_GI_LUMINANCE_CAP / max(skyLum, 1e-4));
        return sky * (lighting.iblIntensity * SKY_AMBIENT_SCALE *
            max(lighting.skyMultiScatter, 0.0));
    }
    const vec3 L = normalize(frame.lightDir.xyz);
    const vec2 cloudOffset = weatherCloudWindOffset(frame.weatherWind, frame.weatherTime);
    return evalSkyRadiance(dir, L, lighting.flags, frame.weatherSky.z, frame.weatherSky.x,
        frame.weatherSky.y, cloudOffset, frame.weatherExtra.x, frame.weatherExtra2.w) *
        max(lighting.skyMultiScatter, 0.0);
}

// Bounce 2+ indirect radiance via the SHaRC hash cache. Only used when the
// segment is longer than one voxel (and, for glossy lobes, when the GGX cone
// spread exceeds the voxel size). Falls back to the analytic sky term.
vec3 evalSecondaryIndirect(vec3 hitPos, vec3 hitNormal, float rayLen, float roughness, vec3 throughput) {
    const vec3 skyDir = normalize(hitNormal + vec3(0.0, 0.35, 0.0));
    // Conservative analytic diffuse sky fallback for cache misses (~0.08 of raw sky radiance).
    if ((lighting.flags & 64u) == 0u || sharcBlock.sharcEnabled == 0u) {
        return throughput * (evalSkyForDir(skyDir) * 0.08);
    }
    SharcParameters p = sharcMakeParameters();
    const uint level = HashGridGetLevel(hitPos, p.gridParameters);
    const float voxelSize = HashGridGetVoxelSize(level, p.gridParameters);
    bool canUseCache = rayLen > voxelSize;
    if (canUseCache && roughness < 0.999) {
        const float a = roughness * roughness;
        const float a2 = a * a;
        const float coneSpread = 2.0 * rayLen * sqrt(0.5 * a2 / max(1.0 - a2, 1e-4));
        canUseCache = coneSpread > voxelSize;
    }
    if (canUseCache) {
        SharcHitData hitData;
        hitData.positionWorld = hitPos;
        hitData.normalWorld = hitNormal;
        vec3 cachedRadiance;
        if (SharcGetCachedRadiance(p, hitData, cachedRadiance, false)) {
            return throughput * cachedRadiance;
        }
    }
    return throughput * (evalSkyForDir(skyDir) * 0.08);
}
