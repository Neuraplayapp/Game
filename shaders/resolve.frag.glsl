#version 460

#extension GL_EXT_nonuniform_qualifier : require
#extension GL_EXT_ray_query : enable

#include "nrd_helpers.glsl"
#include "lighting_seams.glsl"
#include "local_damage.glsl"
#include "cloth_sway.glsl"
#include "foliage_sway.glsl"
#include "waterfall.glsl"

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
// Terrain paint dabs: 2 vec4 per dab (center.xyz + radius, layer + strength).
layout(std430, set = 0, binding = 3) readonly buffer PaintDabBuffer { vec4 paintDabs[]; };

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

struct Vertex {
    float px, py, pz;
    float nx, ny, nz;
    float u, v;
};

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
layout(set = 1, binding = 24) readonly buffer PrevInstanceBuffer { mat4 prevInstanceModels[]; };
// Previous-frame skinned actor positions (rigged animation) for motion vectors.
layout(set = 1, binding = 7) readonly buffer PrevSkinnedPositionBuffer { vec4 prevSkinnedPositions[]; };
layout(set = 1, binding = 11) uniform usampler2D visibilityTex;
layout(set = 1, binding = 14) uniform samplerCube envCube;
layout(set = 1, binding = 15) uniform samplerCube irradianceCube;
layout(set = 1, binding = 16) uniform samplerCube prefilteredCube;
layout(set = 1, binding = 17) uniform sampler2D brdfLut;
layout(set = 1, binding = 62) uniform sampler2D equirectSky;
layout(set = 1, binding = 63) uniform samplerCube envCubeB;
layout(set = 1, binding = 64) uniform samplerCube irradianceCubeB;
layout(set = 1, binding = 65) uniform samplerCube prefilteredCubeB;
layout(set = 1, binding = 66) uniform sampler2D equirectSkyB;
layout(set = 1, binding = 18) uniform accelerationStructureEXT tlas;
layout(set = 1, binding = 48, r32f) uniform readonly image2D rainDepthImage;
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

// Ray-traced sun visibility. Leaf cards are tested per texel and local impact cracks are
// skipped, so sunlight passes between needles and through ripped holes.
bool resolveShadowBlocked(vec3 origin, vec3 dir, float maxDistance) {
    rayQueryEXT rq;
    rayQueryInitializeEXT(rq, tlas, gl_RayFlagsTerminateOnFirstHitEXT,
        RT_MASK_ALL, origin, 0.002, dir, maxDistance);
    RT_TRAVERSE(rq, origin, dir);
    return rayQueryGetIntersectionTypeEXT(rq, true) != gl_RayQueryCommittedIntersectionNoneEXT;
}

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;
layout(location = 1) out vec4 outMotion;
layout(location = 2) out float outViewZ;
layout(location = 3) out vec4 outNormalRough;
layout(location = 4) out vec4 outAlbedoMetal;
layout(location = 5) out vec4 outNrdNormalRough;

const float PI = 3.14159265359;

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

float distributionGGX(float NdotH, float roughness) {
    const float a = roughness * roughness;
    const float a2 = a * a;
    const float denom = NdotH * NdotH * (a2 - 1.0) + 1.0;
    return a2 / max(PI * denom * denom, 1e-7);
}

float geometrySchlickGGX(float NdotX, float roughness) {
    const float r = roughness + 1.0;
    const float k = (r * r) / 8.0;
    return NdotX / max(NdotX * (1.0 - k) + k, 1e-7);
}

vec3 fresnelSchlick(float cosTheta, vec3 F0) {
    return F0 + (1.0 - F0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

void buildTangentBasis(vec3 N, vec3 p0, vec3 p1, vec3 p2, vec2 t0, vec2 t1, vec2 t2,
                       out vec3 T, out vec3 B) {
    const vec3 e1 = p1 - p0;
    const vec3 e2 = p2 - p0;
    const vec2 d1 = t1 - t0;
    const vec2 d2 = t2 - t0;
    const float det = d1.x * d2.y - d2.x * d1.y;
    const bool degenerate = !(abs(det) > 1e-6) || isnan(det) || isinf(det);
    vec3 rawT;
    vec3 rawB;
    if (!degenerate) {
        const float inv = 1.0 / det;
        rawT = (e1 * d2.y - e2 * d1.y) * inv;
        rawB = (e2 * d1.x - e1 * d2.x) * inv;
    } else {
        const vec3 up = abs(N.y) < 0.99 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
        rawT = cross(up, N);
        rawB = cross(N, rawT);
    }
    vec3 Tortho = rawT - N * dot(N, rawT);
    if (!(dot(Tortho, Tortho) > 1e-12) || any(isnan(Tortho)) || any(isinf(Tortho))) {
        const vec3 up = abs(N.y) < 0.99 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
        Tortho = cross(up, N);
    }
    T = normalize(Tortho);
    vec3 Bortho = cross(N, T);
    // Verify bitangent handedness against the raw UV-derived tangent so bumps
    // never invert or skew away from the camera.
    if (!degenerate && dot(Bortho, rawB) < 0.0) {
        Bortho = -Bortho;
    }
    if (!(dot(Bortho, Bortho) > 1e-12) || any(isnan(Bortho)) || any(isinf(Bortho))) {
        Bortho = cross(N, T);
    }
    B = normalize(Bortho);
}

vec3 tangentSpaceNormalFromBasis(vec3 N, vec3 T, vec3 B, vec3 sampledNormal) {
    const vec3 n = T * sampledNormal.x + B * sampledNormal.y + N * sampledNormal.z;
    if (!(dot(n, n) > 1e-12) || any(isnan(n)) || any(isinf(n))) {
        return N;
    }
    return normalize(n);
}

// BC5 normal maps store only tangent-space XY; reconstruct Z in the shader.
vec3 decodeNormalTS(vec3 s) {
    const vec2 xy = s.xy * 2.0 - 1.0;
    return vec3(xy, sqrt(max(0.0, 1.0 - dot(xy, xy))));
}

// BC4 grayscale roughness maps hold the value in R; packed ORM keeps it in G.
float roughFromMR(vec4 mr) {
    return mr.g > 1e-4 ? mr.g : mr.r;
}

float pomHeightValue(vec2 uv, vec2 dx, vec2 dy, uint heightTex, uint baseTex, uint normalTex,
                     bool deriveFallback, bool invertHeight, bool whiteBase, bool flatNormalMap) {
    float h = 1.0;
    if (heightTex != 0xFFFFFFFFu) {
        h = textureGrad(textures[nonuniformEXT(heightTex)], uv, dx, dy).r;
    } else if (deriveFallback) {
        // Derived height is sampled at a slightly coarser mip so high-frequency
        // texture detail does not turn into stair-stepped self-shadow noise.
        const vec2 ddx = dx * 2.0;
        const vec2 ddy = dy * 2.0;
        const vec4 a = whiteBase ? vec4(1.0)
            : textureGrad(textures[nonuniformEXT(baseTex)], uv, ddx, ddy);
        const vec3 n = flatNormalMap
            ? decodeNormalTS(vec3(128.0 / 255.0, 128.0 / 255.0, 1.0))
            : decodeNormalTS(textureGrad(textures[nonuniformEXT(normalTex)], uv, ddx, ddy).xyz);
        const float lum = dot(a.rgb, vec3(0.299, 0.587, 0.114));
        const float bump = clamp(1.0 - n.z, 0.0, 1.0);
        h = clamp(lum * 0.85 + bump * 0.55 + 0.06 * length(n.xy), 0.0, 1.0);
    }
    return invertHeight ? (1.0 - h) : h;
}

// Stochastic dual-scale terrain sample: blends the base projection with a
// rotated 0.37x second octave to break up visible tiling grids.
vec4 triYStochastic(uint tex, vec2 uvA, vec2 uvB, vec2 dxA, vec2 dyA, vec2 dxB,
                    vec2 dyB, float mixB) {
    if (tex == 0xFFFFFFFFu) {
        return vec4(0.5, 0.5, 0.5, 1.0);
    }
    const vec4 a = textureGrad(textures[nonuniformEXT(tex)], uvA, dxA, dyA);
    if (mixB <= 0.001) {
        return a;
    }
    const vec4 b = textureGrad(textures[nonuniformEXT(tex)], uvB, dxB, dyB);
    return mix(a, b, mixB);
}

vec3 skyDirection(vec2 pixel) {
    const vec2 uv = pixel / frame.screen.xy;
    const vec2 ndc = uv * 2.0 - 1.0;
    const vec4 farPoint = frame.invViewProj * vec4(ndc, 1.0, 1.0);
    const vec3 world = farPoint.xyz / farPoint.w;
    return normalize(world - frame.cameraPos.xyz);
}

vec3 rotateSkyDirection(vec3 direction, float angle) {
    const float c = cos(angle);
    const float s = sin(angle);
    return vec3(c * direction.x + s * direction.z, direction.y,
                -s * direction.x + c * direction.z);
}

// Analytical camera-rotation motion vector for the infinitely distant sky /
// far plane: no parallax, only the rotation between the two unjittered views.
vec2 skyMotionVector(vec3 dir) {
    const vec3 farWorld = frame.cameraPos.xyz + dir * 20000.0;
    const vec4 currClip = frame.viewProjUnjittered * vec4(farWorld, 1.0);
    const vec4 prevClip = frame.prevViewProjUnjittered * vec4(farWorld, 1.0);
    if (currClip.w <= 1e-5 || prevClip.w <= 1e-5) return vec2(0.0);
    return (prevClip.xy / prevClip.w - currClip.xy / currClip.w) * 0.5;
}

vec3 physicalSky(vec3 dir, vec3 sunDir, float discIntensity) {
    const vec2 cloudOffset = weatherCloudWindOffset(frame.weatherWind, frame.weatherTime);
    return evalPhysicalSky(dir, sunDir, discIntensity, frame.weatherSky.z, frame.weatherSky.x,
        frame.weatherSky.y, cloudOffset, frame.weatherExtra.x, frame.weatherExtra2.w) *
        max(lighting.skyMultiScatter, 0.0);
}

float rainOpennessPCF(vec3 worldPos, vec3 cameraPos, vec2 windDir, float windSpeed,
                      float fallSpeed, float softness) {
    const float extent = WEATHER_RAIN_MAP_EXTENT;
    const float invExtent = 1.0 / extent;
    const ivec2 mapSize = imageSize(rainDepthImage);
    const vec2 baseUv = (worldPos.xz - cameraPos.xz) * invExtent + 0.5;
    vec2 centroidXz = worldPos.xz;
    if (baseUv.x >= 0.0 && baseUv.x <= 1.0 && baseUv.y >= 0.0 && baseUv.y <= 1.0) {
        const ivec2 px = clamp(ivec2(baseUv * vec2(mapSize)), ivec2(0), mapSize - 1);
        const float centerRoof = imageLoad(rainDepthImage, px).r;
        const float heightDiff = max(centerRoof - worldPos.y, 0.0);
        // Slant the overhead occlusion lookup along the wind-driven rain path.
        centroidXz += windDir * (windSpeed / max(fallSpeed, 0.1)) * heightDiff;
    }
    const float radius = max(softness, 0.0);
    float openSum = 0.0;
    float weightSum = 0.0;
    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            const float w = (dx == 0 && dy == 0) ? 4.0 : ((dx == 0 || dy == 0) ? 2.0 : 1.0);
            const vec2 xz = centroidXz + vec2(float(dx), float(dy)) * (radius / 3.0);
            const vec2 uv = (xz - cameraPos.xz) * invExtent + 0.5;
            float open = 1.0;
            if (uv.x >= 0.0 && uv.x <= 1.0 && uv.y >= 0.0 && uv.y <= 1.0) {
                const ivec2 px = clamp(ivec2(uv * vec2(mapSize)), ivec2(0), mapSize - 1);
                const float roofY = imageLoad(rainDepthImage, px).r;
                const float edgeScale = max(frame.weatherExtra5.w, 0.001);
                const float edgeNoise = (weatherValueNoise(xz * edgeScale +
                    vec2(float(dx) * 0.37, float(dy) * 0.53)) - 0.5) *
                    frame.weatherExtra4.w * 0.35;
                open = (roofY > worldPos.y + 0.2 + edgeNoise) ? 0.0 : 1.0;
            }
            openSum += open * w;
            weightSum += w;
        }
    }
    return openSum / max(weightSum, 1.0);
}

struct TerrainSurface {
    vec3 albedo;
    float roughness;
    float metallic;
    float ao;
    vec3 N;
};

// Terrain ground layers project from above (tangent axes +X / +Z). The detail normal has
// to be tilted onto the real slope (whiteout blend); writing it as if every surface were
// level lit whole hillsides like flat ground.
vec3 terrainNormalY(vec3 n, vec3 geoN) {
    return normalize(vec3(n.x + geoN.x, n.z * geoN.y, n.y + geoN.z));
}

// Normal-map variant of triYStochastic: the second octave is sampled in a rotated frame,
// so its tangent-space XY must be rotated back before blending.
vec3 triYStochasticNormal(uint tex, vec2 uvA, vec2 uvB, vec2 dxA, vec2 dyA, vec2 dxB,
                          vec2 dyB, float mixB, mat2 rotB) {
    if (tex == 0xFFFFFFFFu) {
        return vec3(0.0, 0.0, 1.0);
    }
    const vec3 a = decodeNormalTS(textureGrad(textures[nonuniformEXT(tex)], uvA, dxA, dyA).xyz);
    if (mixB <= 0.001) {
        return a;
    }
    vec3 b = decodeNormalTS(textureGrad(textures[nonuniformEXT(tex)], uvB, dxB, dyB).xyz);
    b.xy = b.xy * rotB; // v * M == transpose(M) * v
    return normalize(mix(a, b, mixB));
}

// Full terrain material at a world position. Used by terrain pixels and by road meshes,
// which fade into exactly the ground that surrounds them.
TerrainSurface evalTerrainSurface(uint materialIndex, vec3 worldPos, vec3 geoN,
                                  vec3 wpDx, vec3 wpDy) {
    TerrainSurface s;
    const float triScale = max(frame.terrainParams0.x, 0.001);
    const vec2 wpDxY = wpDx.xz * triScale;
    const vec2 wpDyY = wpDy.xz * triScale;
    const vec2 wpDxX = wpDx.zy * triScale;
    const vec2 wpDyX = wpDy.zy * triScale;
    const vec2 wpDxZ = wpDx.xy * triScale;
    const vec2 wpDyZ = wpDy.xy * triScale;
    // ---- 4-layer height-blended biome terrain with stochastic dual-scale UVs ----
    const uint l0Base = materials[materialIndex].baseColorTexture;
    const uint l0Mr = materials[materialIndex].metallicRoughnessTexture;
    const uint l0Nor = materials[materialIndex].normalTexture;
    const uint l0Ao = materials[materialIndex].occlusionTexture;
    const uint l0Height = materials[materialIndex].heightTexture;
    const uint l1Base = materials[materialIndex].altBaseColorTexture;
    const uint l1Mr = materials[materialIndex].altMetallicRoughnessTexture;
    const uint l1Nor = materials[materialIndex].altNormalTexture;
    const uint l1Ao = materials[materialIndex].altOcclusionTexture;
    const uint l1Height = materials[materialIndex].altHeightTexture;
    const bool hasL1 = l1Base != 0xFFFFFFFFu;
    const uint l2Base = materials[materialIndex].alt2BaseColorTexture;
    const uint l2Mr = materials[materialIndex].alt2MetallicRoughnessTexture;
    const uint l2Nor = materials[materialIndex].alt2NormalTexture;
    const uint l2Ao = materials[materialIndex].alt2OcclusionTexture;
    const uint l2Height = materials[materialIndex].alt2HeightTexture;
    const bool hasL2 = l2Base != 0xFFFFFFFFu;
    const uint l3Base = materials[materialIndex].alt3BaseColorTexture;
    const uint l3Mr = materials[materialIndex].alt3MetallicRoughnessTexture;
    const uint l3Nor = materials[materialIndex].alt3NormalTexture;
    const uint l3Ao = materials[materialIndex].alt3OcclusionTexture;
    const uint l3Height = materials[materialIndex].alt3HeightTexture;
    const bool hasL3 = l3Base != 0xFFFFFFFFu;
    const vec2 uvY = worldPos.xz * triScale;
    const mat2 kRot2 = mat2(0.8, -0.6, 0.6, 0.8);
    const vec2 uvY2 = (kRot2 * worldPos.xz) * (triScale * 0.37) + vec2(0.37, 0.19);
    const vec2 dxY2 = (kRot2 * wpDx.xz) * (triScale * 0.37);
    const vec2 dyY2 = (kRot2 * wpDy.xz) * (triScale * 0.37);
    // Step 7: distant terrain (> 100 m) uses simplified 1-layer shading: no
    // extra biome layers and no stochastic second-octave texture taps.
    const float terrainDist = length(worldPos - frame.cameraPos.xyz);
    const bool farTerrain = terrainDist > 100.0;
    // Fade the detail layers out before the cut so no ring is visible at 100 m.
    const float nearW = 1.0 - smoothstep(70.0, 100.0, terrainDist);
    const float stochNoise = weatherValueNoise(worldPos.xz * 0.055 + vec2(4.1, 9.7));
    const float stochMix = farTerrain ? 0.0 : smoothstep(0.25, 0.75, stochNoise) * 0.65 * nearW;

    // Biome splat weights are computed first from cheap scalar noise and the
    // paint dabs, so terrain layers whose final weight is negligible are not
    // texture-sampled at all (large fill-rate saving on the 4K native path).
    const float slope = 1.0 - clamp(abs(geoN.y), 0.0, 1.0);
    const float slopeThreshold = clamp(frame.terrainParams0.y, 0.01, 1.0);
    float cliffW = smoothstep(slopeThreshold * 0.55, slopeThreshold * 1.20, slope);
    const float earthDepth = max(frame.slice5Params2.x, 0.5);
    const float strataStrength = clamp(frame.slice5Params2.w, 0.0, 2.0);
    const float strataW = (1.0 - smoothstep(-max(1.0, earthDepth * 0.55), -0.30,
        worldPos.y)) * strataStrength;
    cliffW = clamp(max(cliffW, strataW), 0.0, 1.0);
    const float flatW = 1.0 - cliffW;
    const float fbmA = weatherValueNoise(worldPos.xz * 0.045 + vec2(5.3, 2.1));
    const float fbmB = weatherValueNoise(worldPos.xz * 0.120 + vec2(17.4, 9.8));
    const float fbmC = weatherValueNoise(worldPos.xz * 0.270 + vec2(31.2, 4.6));
    // Pale dry grass-rock only in scattered sunlit patches; the forest floor and
    // the castle hill read as rich dark soil and green ground (terrain_ground + mud).
    float w2 = smoothstep(0.62, 0.86, fbmA + fbmC * 0.12) * flatW;
    float w3 = smoothstep(0.56, 0.82, fbmB) * flatW;
    if (frame.paintParams.w > 0.5) w2 = 0.0; // this layer is sand here: only where it was painted
    w2 *= (1.0 - w3 * 0.45);
    w2 *= nearW;
    w3 *= nearW;
    float w0 = max(flatW - w2 - w3, 0.02);
    float w1 = cliffW;
    // Painted per-layer weights (terrain paint tool dabs). Only the radius
    // word is fetched for dabs that miss, halving the buffer traffic.
    const int dabCount = farTerrain ? 0 : int(clamp(frame.paintParams.x, 0.0, 2048.0));
    for (int di = 0; di < dabCount; ++di) {
        const vec4 pr = paintDabs[di * 2];
        const vec3 dd = worldPos - pr.xyz;
        const float d2 = dot(dd, dd);
        // Break the perfectly circular stamp outline with the biome noise so painted
        // roads and patches get an irregular, worn edge.
        const float dr = max(pr.w, 0.01) * (0.82 + 0.36 * fbmC);
        if (d2 >= dr * dr) continue;
        const vec4 pl = paintDabs[di * 2 + 1];
        const float dist = sqrt(d2);
        const float fall = 1.0 - smoothstep(0.35 * dr, dr, dist);
        const float bias = pl.y * fall * nearW;
        const int layer = int(pl.x + 0.5);
        if (layer <= 0) w0 += bias;
        else if (layer == 1) w1 += bias;
        else if (layer == 2) w2 += bias;
        else w3 += bias;
    }
    const bool wantCliff = w1 > 0.03 && hasL1;
    const bool wantL2 = w2 > 0.03 && hasL2 && !farTerrain;
    const bool wantL3 = w3 > 0.03 && hasL3 && !farTerrain;

    // Flat-ground layers (Y projection, dual-scale stochastic).
    const vec4 c0 = triYStochastic(l0Base, uvY, uvY2, wpDxY, wpDyY, dxY2, dyY2, stochMix);
    const vec4 m0 = triYStochastic(l0Mr, uvY, uvY2, wpDxY, wpDyY, dxY2, dyY2, stochMix);
    const vec3 n0L = triYStochasticNormal(l0Nor, uvY, uvY2, wpDxY, wpDyY, dxY2, dyY2, stochMix, kRot2);
    const float ao0 = triYStochastic(l0Ao, uvY, uvY2, wpDxY, wpDyY, dxY2, dyY2, stochMix).r;
    const float h0 = (l0Height != 0xFFFFFFFFu)
        ? triYStochastic(l0Height, uvY, uvY2, wpDxY, wpDyY, dxY2, dyY2, stochMix).r : 0.5;
    const vec3 n0World = terrainNormalY(n0L, geoN);

    vec4 c2 = c0; vec4 m2 = m0; vec3 n2World = n0World; float ao2 = ao0; float h2 = 0.5;
    if (wantL2) {
        c2 = triYStochastic(l2Base, uvY, uvY2, wpDxY, wpDyY, dxY2, dyY2, stochMix);
        m2 = triYStochastic(l2Mr, uvY, uvY2, wpDxY, wpDyY, dxY2, dyY2, stochMix);
        const vec3 n2L = triYStochasticNormal(l2Nor, uvY, uvY2, wpDxY, wpDyY, dxY2, dyY2, stochMix, kRot2);
        n2World = terrainNormalY(n2L, geoN);
        ao2 = triYStochastic(l2Ao, uvY, uvY2, wpDxY, wpDyY, dxY2, dyY2, stochMix).r;
        h2 = (l2Height != 0xFFFFFFFFu)
            ? triYStochastic(l2Height, uvY, uvY2, wpDxY, wpDyY, dxY2, dyY2, stochMix).r : 0.5;
    }
    vec4 c3 = c0; vec4 m3 = m0; vec3 n3World = n0World; float ao3 = ao0; float h3 = 0.5;
    if (wantL3) {
        c3 = triYStochastic(l3Base, uvY, uvY2, wpDxY, wpDyY, dxY2, dyY2, stochMix);
        m3 = triYStochastic(l3Mr, uvY, uvY2, wpDxY, wpDyY, dxY2, dyY2, stochMix);
        const vec3 n3L = triYStochasticNormal(l3Nor, uvY, uvY2, wpDxY, wpDyY, dxY2, dyY2, stochMix, kRot2);
        n3World = terrainNormalY(n3L, geoN);
        ao3 = triYStochastic(l3Ao, uvY, uvY2, wpDxY, wpDyY, dxY2, dyY2, stochMix).r;
        h3 = (l3Height != 0xFFFFFFFFu)
            ? triYStochastic(l3Height, uvY, uvY2, wpDxY, wpDyY, dxY2, dyY2, stochMix).r : 0.5;
    }

    // Cliff / carved cave-rock layer: full triplanar (X/Y/Z).
    const vec3 triW = max(pow(abs(geoN), vec3(6.0)), vec3(1e-4));
    const vec3 triWN = triW / (triW.x + triW.y + triW.z);
    const vec2 uvX = worldPos.zy * triScale;
    const vec2 uvZ = worldPos.xy * triScale;
    vec3 cliffBase = c0.rgb;
    float cliffRough = m0.r;
    float cliffMetal = m0.b;
    float cliffAo = ao0;
    float h1 = 0.5;
    vec3 cliffNormal = n0World;
    if (wantCliff) {
        const vec4 aY = textureGrad(textures[nonuniformEXT(l1Base)], uvY, wpDxY, wpDyY);
        const vec4 aX = textureGrad(textures[nonuniformEXT(l1Base)], uvX, wpDxX, wpDyX);
        const vec4 aZ = textureGrad(textures[nonuniformEXT(l1Base)], uvZ, wpDxZ, wpDyZ);
        cliffBase = aY.rgb * triWN.y + aX.rgb * triWN.x + aZ.rgb * triWN.z;
        const vec4 mrY = textureGrad(textures[nonuniformEXT(l1Mr)], uvY, wpDxY, wpDyY);
        const vec4 mrX = textureGrad(textures[nonuniformEXT(l1Mr)], uvX, wpDxX, wpDyX);
        const vec4 mrZ = textureGrad(textures[nonuniformEXT(l1Mr)], uvZ, wpDxZ, wpDyZ);
        cliffRough = mrY.r * triWN.y + mrX.r * triWN.x + mrZ.r * triWN.z;
        cliffMetal = mrY.b * triWN.y + mrX.b * triWN.x + mrZ.b * triWN.z;
        const float aoAltY = textureGrad(textures[nonuniformEXT(l1Ao)], uvY, wpDxY, wpDyY).r;
        const float aoAltX = textureGrad(textures[nonuniformEXT(l1Ao)], uvX, wpDxX, wpDyX).r;
        const float aoAltZ = textureGrad(textures[nonuniformEXT(l1Ao)], uvZ, wpDxZ, wpDyZ).r;
        cliffAo = aoAltY * triWN.y + aoAltX * triWN.x + aoAltZ * triWN.z;
        const vec3 anY = decodeNormalTS(
            textureGrad(textures[nonuniformEXT(l1Nor)], uvY, wpDxY, wpDyY).xyz);
        const vec3 anX = decodeNormalTS(
            textureGrad(textures[nonuniformEXT(l1Nor)], uvX, wpDxX, wpDyX).xyz);
        const vec3 anZ = decodeNormalTS(
            textureGrad(textures[nonuniformEXT(l1Nor)], uvZ, wpDxZ, wpDyZ).xyz);
        const vec3 anYW = terrainNormalY(anY, geoN);
        const vec3 anXW = normalize(vec3(anX.z * geoN.x, anX.y + geoN.y, anX.x + geoN.z));
        const vec3 anZW = normalize(vec3(anZ.x + geoN.x, anZ.y + geoN.y, anZ.z * geoN.z));
        cliffNormal = normalize(anYW * triWN.y + anXW * triWN.x + anZW * triWN.z);
        if (l1Height != 0xFFFFFFFFu) {
            const float hY = textureGrad(textures[nonuniformEXT(l1Height)], uvY, wpDxY, wpDyY).r;
            const float hX = textureGrad(textures[nonuniformEXT(l1Height)], uvX, wpDxX, wpDyX).r;
            const float hZ = textureGrad(textures[nonuniformEXT(l1Height)], uvZ, wpDxZ, wpDyZ).r;
            h1 = hY * triWN.y + hX * triWN.x + hZ * triWN.z;
        }
    }

    // Biome splat weights were computed above before the layer sampling.
    const float sharp = clamp(frame.slice5Params2.z, 0.0, 1.5);
    const float hw0 = max(w0 + (h0 - 0.5) * sharp, 0.0);
    const float hw1 = max(w1 + (h1 - 0.5) * sharp, 0.0);
    const float hw2 = max(w2 + (h2 - 0.5) * sharp, 0.0);
    const float hw3 = max(w3 + (h3 - 0.5) * sharp, 0.0);
    const float wsum = max(hw0 + hw1 + hw2 + hw3, 1e-4);
    const vec4 wgt = vec4(hw0, hw1, hw2, hw3) / wsum;
    s.albedo = materials[materialIndex].baseColorFactor.rgb *
        (c0.rgb * wgt.x + cliffBase * wgt.y + c2.rgb * wgt.z +
         c3.rgb * vec3(0.64, 0.61, 0.55) * wgt.w);
    s.roughness = clamp((m0.r * wgt.x + cliffRough * wgt.y + m2.r * wgt.z + m3.r * wgt.w) *
        materials[materialIndex].roughnessFactor, 0.045, 1.0);
    // Large world-space macro variation keeps the tighter tiling from looking
    // repetitive across the hills (broad albedo tint + roughness patches).
    const float macroLow = weatherValueNoise(worldPos.xz * 0.035 + vec2(11.3, 7.1));
    const float macroMid = weatherValueNoise(worldPos.xz * 0.11 + vec2(3.7, 19.4));
    const float macroHi = weatherValueNoise(worldPos.xz * 0.31 + vec2(23.9, 5.3));
    const float macro = clamp(macroLow * 0.55 + macroMid * 0.30 + macroHi * 0.15, 0.0, 1.0);
    s.albedo *= mix(vec3(0.88, 0.90, 0.84), vec3(1.12, 1.10, 1.04), macro);
    s.roughness = clamp(s.roughness * mix(0.88, 1.12, macro), 0.045, 1.0);
    s.metallic = clamp((m0.b * wgt.x + cliffMetal * wgt.y + m2.b * wgt.z + m3.b * wgt.w) *
        materials[materialIndex].metallicFactor, 0.0, 1.0);
    s.ao = ao0 * wgt.x + cliffAo * wgt.y + ao2 * wgt.z + ao3 * wgt.w;
    // Far hills and mountains: woods on the gentle ground, bare rock where it is steep, meadow
    // above the trees and snow on the heights. A ground texture is one flat colour from there.
    const float farAway = smoothstep(170.0, 420.0, terrainDist);
    if (farAway > 0.0) {
        const vec2 q = worldPos.xz;
        const float n1 = weatherValueNoise(q * 0.0052 + vec2(2.0, 8.0));
        const float n2 = weatherValueNoise(q * 0.021 + vec2(13.0, 1.0));
        const float n3 = weatherValueNoise(q * 0.085 + vec2(5.0, 27.0));
        const float grain = mix(n3, 0.5, smoothstep(900.0, 2200.0, terrainDist));
        const float height = worldPos.y + (n1 - 0.5) * 60.0 + (n2 - 0.5) * 26.0;
        const float steep = smoothstep(0.16, 0.34, slope + (n2 - 0.5) * 0.10 + (n3 - 0.5) * 0.05);
        const float strata = weatherValueNoise(vec2(worldPos.y * 0.13 + n2 * 2.0, dot(q, vec2(0.0043, 0.0031))));
        const vec3 rock = mix(vec3(0.115, 0.108, 0.100), vec3(0.245, 0.232, 0.212), 0.55 * strata + 0.45 * grain);
        const vec3 wood = mix(vec3(0.018, 0.030, 0.014), vec3(0.052, 0.070, 0.028), 0.6 * grain + 0.4 * n2);
        const vec3 meadow = mix(vec3(0.085, 0.092, 0.040), vec3(0.150, 0.140, 0.072), n2);
        const float woods = (1.0 - smoothstep(95.0, 135.0, height)) * smoothstep(0.24, 0.42, 0.65 * n1 + 0.45 * n2);
        const float snow = smoothstep(150.0, 205.0, height) * (1.0 - smoothstep(0.34, 0.58, slope));
        vec3 land = mix(mix(meadow, wood, woods), rock, steep);
        land = mix(land, vec3(0.70, 0.73, 0.78), snow);
        s.albedo = mix(s.albedo, land, farAway);
        s.roughness = mix(s.roughness, 0.92, farAway);
        s.ao = mix(s.ao, 1.0 - 0.35 * woods * (1.0 - steep) * (1.0 - grain), farAway);
    }
    s.N = normalize(n0World * wgt.x + cliffNormal * wgt.y + n2World * wgt.z + n3World * wgt.w);
    if (dot(s.N, geoN) < 0.0) {
        s.N = -s.N;
    }
    return s;
}

// Distance (metres, 0..maxDist) from a road-surface point to the nearest road edge,
// measured against the road meshes only (TLAS mask bit). Adjacent and overlapping road
// pieces count as covered, so joints between tiles never fade.
bool roadCovers(vec3 p, vec3 up) {
    rayQueryEXT rq;
    rayQueryInitializeEXT(rq, tlas, gl_RayFlagsOpaqueEXT | gl_RayFlagsTerminateOnFirstHitEXT,
        RT_MASK_ROAD, p + up * 0.30, 0.0, -up, 0.60);
    rayQueryProceedEXT(rq);
    return rayQueryGetIntersectionTypeEXT(rq, true) != gl_RayQueryCommittedIntersectionNoneEXT;
}

float roadEdgeDistance(vec3 p, vec3 up, float maxDist) {
    const vec3 axis = abs(up.x) < 0.9 ? vec3(1.0, 0.0, 0.0) : vec3(0.0, 0.0, 1.0);
    const vec3 t = normalize(cross(up, axis));
    const vec3 b = cross(up, t);
    float best = maxDist;
    if (!roadCovers(p, up)) {
        return maxDist; // piece is distance-culled from the TLAS: leave it untouched
    }
    for (int i = 0; i < 8; ++i) {
        const float a = 0.78539816 * float(i);
        const vec3 dir = t * cos(a) + b * sin(a);
        if (roadCovers(p + dir * best, up)) {
            continue;
        }
        float lo = 0.0;
        float hi = best;
        for (int k = 0; k < 4; ++k) {
            const float mid = 0.5 * (lo + hi);
            if (roadCovers(p + dir * mid, up)) lo = mid; else hi = mid;
        }
        best = 0.5 * (lo + hi);
    }
    return best;
}

float jitterValue(uint seed) {
    seed = seed * 747796405u + 2891336453u;
    const uint word = ((seed >> ((seed >> 28u) + 4u)) ^ seed) * 277803737u;
    return float((word >> 22u) ^ word) * 2.3283064365386963e-10;
}

void main() {
    const ivec2 pixel = ivec2(gl_FragCoord.xy);
    const uvec4 visSample = texelFetch(visibilityTex, pixel, 0);
    const uvec2 vis = visSample.xy;
    if (vis.x == 0xFFFFFFFFu || vis.y == 0xFFFFFFFFu) {
        const vec3 dir = rotateSkyDirection(skyDirection(gl_FragCoord.xy), lighting.skyRotation);
        vec3 skyCol;
        if ((lighting.flags & 8u) != 0u) {
            skyCol = physicalSky(dir, normalize(frame.lightDir.xyz), lighting.skyDiscIntensity);
        } else {
            // HDRI backdrop: sample the full-resolution equirect directly so
            // photographed clouds stay crisp behind the procedural terrain.
            // Pure-sky HDRIs: clamp just above the horizon so the lower
            // hemisphere never wraps up behind the terrain.
            const vec3 sunDir = rotateSkyToLiveSun(dir);
            const vec3 skySampleDir = normalize(vec3(sunDir.x, max(sunDir.y, 0.04), sunDir.z));
            const vec2 skyUv = vec2(atan(skySampleDir.z, skySampleDir.x) / 6.28318530718 + 0.5,
                0.5 - asin(clamp(skySampleDir.y, -1.0, 1.0)) / 3.14159265359);
            const float skyMix = clamp(lighting.skyBlend, 0.0, 1.0);
            vec3 skyHdr = texture(equirectSky, skyUv).rgb;
            if (skyMix > 0.001) {
                skyHdr = mix(skyHdr, texture(equirectSkyB, skyUv).rgb, skyMix);
            }
            skyCol = skyHdr * lighting.iblIntensity;
            skyCol *= mix(vec3(1.0), vec3(0.55, 0.58, 0.66),
                clamp(frame.weatherSky.x * 0.8, 0.0, 1.0));
        }
        outColor = vec4(skyCol, 1.0);
        outMotion = vec4(skyMotionVector(dir), 1.0, 1.0);
        outViewZ = 1e6; // far/background sentinel for the denoiser
        outNormalRough = vec4(0.0, 0.0, 0.0, 1.0);
        outAlbedoMetal = vec4(0.0);
        outNrdNormalRough = nrdPackNormalAndRoughness(vec3(0.0, 0.0, 1.0), 1.0, 0.0);
        return;
    }

    const uint triIndex = vis.x;
    const uint instanceIndex = vis.y;
    const Instance inst = instances[instanceIndex];

    const uint i0 = indices[triIndex * 3u + 0u];
    const uint i1 = indices[triIndex * 3u + 1u];
    const uint i2 = indices[triIndex * 3u + 2u];
    const Vertex v0 = vertices[i0];
    const Vertex v1 = vertices[i1];
    const Vertex v2 = vertices[i2];

    const vec3 p0 = vec3(v0.px, v0.py, v0.pz);
    const vec3 p1 = vec3(v1.px, v1.py, v1.pz);
    const vec3 p2 = vec3(v2.px, v2.py, v2.pz);

    // World-space triangle, including the banner sway applied by visibility.vert.glsl:
    // rebuilding the rest triangle under a swaying one gives wrong barycentrics.
    vec3 wp0 = vec3(inst.model * vec4(p0, 1.0));
    vec3 wp1 = vec3(inst.model * vec4(p1, 1.0));
    vec3 wp2 = vec3(inst.model * vec4(p2, 1.0));
    const bool clothSway = inst.materialIndex == CLOTH_SWAY_MATERIAL;
    if (clothSway) {
        wp0 += clothSwayWorldOffset(p0, frame.weatherWind, frame.weatherTime.x);
        wp1 += clothSwayWorldOffset(p1, frame.weatherWind, frame.weatherTime.x);
        wp2 += clothSwayWorldOffset(p2, frame.weatherWind, frame.weatherTime.x);
    }
    const bool foliageSway = inst.windParams.x > 0.5 && frame.foliageWindParams.z > 0.5;
    if (foliageSway) {
        const vec3 swayOrigin = vec3(inst.model[3]);
        wp0 += foliageSwayWorldOffset(wp0, swayOrigin, frame.weatherWind, frame.weatherTime.x);
        wp1 += foliageSwayWorldOffset(wp1, swayOrigin, frame.weatherWind, frame.weatherTime.x);
        wp2 += foliageSwayWorldOffset(wp2, swayOrigin, frame.weatherWind, frame.weatherTime.x);
    }
    const vec4 c0 = frame.viewProj * vec4(wp0, 1.0);
    const vec4 c1 = frame.viewProj * vec4(wp1, 1.0);
    const vec4 c2 = frame.viewProj * vec4(wp2, 1.0);

    vec3 bary = vec3(1.0, 0.0, 0.0);
    vec2 uvDx = vec2(0.0);
    vec2 uvDy = vec2(0.0);
    vec3 wpDxAnalytic = vec3(0.0);
    vec3 wpDyAnalytic = vec3(0.0);
    // Allow vertices with negative clip w (behind the camera): large floor
    // triangles span the near plane, and clamping the guard to w > 0 left
    // those pixels stuck at bary (1,0,0) (constant UV / flat shading).
    if (abs(c0.w) > 1e-6 && abs(c1.w) > 1e-6 && abs(c2.w) > 1e-6) {
        const vec2 ndc0 = c0.xy / c0.w;
        const vec2 ndc1 = c1.xy / c1.w;
        const vec2 ndc2 = c2.xy / c2.w;
        const vec2 s0 = (ndc0 * 0.5 + 0.5) * frame.screen.xy;
        const vec2 s1 = (ndc1 * 0.5 + 0.5) * frame.screen.xy;
        const vec2 s2 = (ndc2 * 0.5 + 0.5) * frame.screen.xy;
        const vec2 p = gl_FragCoord.xy;
        const float area = (s1.x - s0.x) * (s2.y - s0.y) - (s1.y - s0.y) * (s2.x - s0.x);
        if (abs(area) > 1e-6) {
            const float invArea = 1.0 / area;
            const float w0 = ((s1.x - p.x) * (s2.y - p.y) - (s1.y - p.y) * (s2.x - p.x)) * invArea;
            const float w1 = ((s2.x - p.x) * (s0.y - p.y) - (s2.y - p.y) * (s0.x - p.x)) * invArea;
            const float w2 = 1.0 - w0 - w1;
            const vec3 q = vec3(1.0 / c0.w, 1.0 / c1.w, 1.0 / c2.w);
            const vec3 qw = vec3(w0, w1, w2) * q;
            const float invW = qw.x + qw.y + qw.z;
            if (abs(invW) > 1e-6) {
                bary = qw / invW;
                const float dw0dx = (s1.y - s2.y) * invArea;
                const float dw0dy = (s2.x - s1.x) * invArea;
                const float dw1dx = (s2.y - s0.y) * invArea;
                const float dw1dy = (s0.x - s2.x) * invArea;
                const float dw2dx = -(dw0dx + dw1dx);
                const float dw2dy = -(dw0dy + dw1dy);
                const vec2 t0 = vec2(v0.u, v0.v);
                const vec2 t1 = vec2(v1.u, v1.v);
                const vec2 t2 = vec2(v2.u, v2.v);
                const vec2 num = t0 * qw.x + t1 * qw.y + t2 * qw.z;
                const vec2 uvP = num / invW;
                const vec2 dnumdx = (t0 * q.x * dw0dx + t1 * q.y * dw1dx + t2 * q.z * dw2dx);
                const vec2 dnumdy = (t0 * q.x * dw0dy + t1 * q.y * dw1dy + t2 * q.z * dw2dy);
                const float dWdx = q.x * dw0dx + q.y * dw1dx + q.z * dw2dx;
                const float dWdy = q.x * dw0dy + q.y * dw1dy + q.z * dw2dy;
                uvDx = (dnumdx - uvP * dWdx) / invW;
                uvDy = (dnumdy - uvP * dWdy) / invW;
                const vec3 wpNum = wp0 * qw.x + wp1 * qw.y + wp2 * qw.z;
                const vec3 wpP = wpNum / invW;
                wpDxAnalytic = (wp0 * (q.x * dw0dx) + wp1 * (q.y * dw1dx) +
                    wp2 * (q.z * dw2dx) - wpP * dWdx) / invW;
                wpDyAnalytic = (wp0 * (q.x * dw0dy) + wp1 * (q.y * dw1dy) +
                    wp2 * (q.z * dw2dy) - wpP * dWdy) / invW;
            } else {
                bary = vec3(w0, w1, w2);
            }
        }
    }

    const vec3 localPos = p0 * bary.x + p1 * bary.y + p2 * bary.z;
    const vec3 worldPos = wp0 * bary.x + wp1 * bary.y + wp2 * bary.z;
    vec3 N = normalize(normalMatrix(mat3(inst.model)) *
        (vec3(v0.nx, v0.ny, v0.nz) * bary.x +
         vec3(v1.nx, v1.ny, v1.nz) * bary.y +
         vec3(v2.nx, v2.ny, v2.nz) * bary.z));
    vec2 uv = vec2(v0.u, v0.v) * bary.x +
                    vec2(v1.u, v1.v) * bary.y +
                    vec2(v2.u, v2.v) * bary.z;

    const uint materialIndex = triangleMaterials[triIndex];
    // Kit pieces (flag bit 1 in pad2) get a deterministic per-instance UV origin
    // offset so mirrored 90-degree walls do not repeat identical stone patterns.
    if ((materials[materialIndex].pad2 & 2u) != 0u) {
        const uint ih = instanceIndex * 747796405u + 2891336453u;
        uv += vec2(jitterValue(ih), jitterValue(ih ^ 0x9e3779b9u));
    }
    const vec4 baseColorFactor = materials[materialIndex].baseColorFactor;
    const vec4 emissiveFactor = materials[materialIndex].emissiveFactor;
    const float metallicFactor = materials[materialIndex].metallicFactor;
    const float roughnessFactor = materials[materialIndex].roughnessFactor;
    const uint baseTex = materials[materialIndex].baseColorTexture;
    const uint mrTex = materials[materialIndex].metallicRoughnessTexture;
    const uint normalTex = materials[materialIndex].normalTexture;
    const uint aoTex = materials[materialIndex].occlusionTexture;
    const uint emissiveTex = materials[materialIndex].emissiveTexture;
    const uint heightTex = materials[materialIndex].heightTexture;
    // Texture-role flags set at material upload: when a slot holds the shared
    // 1x1 white / flat-normal default texture the fetch is skipped and the
    // exact same constant is used instead.
    const uint matPad2 = materials[materialIndex].pad2;
    const bool whiteBase = (matPad2 & 8u) != 0u;
    const bool whiteMr = (matPad2 & 16u) != 0u;
    const bool whiteAo = (matPad2 & 32u) != 0u;
    const bool whiteEmissive = (matPad2 & 64u) != 0u;
    const bool flatNormalMap = (matPad2 & 128u) != 0u;
    const vec3 kFlatNormalSample = vec3(128.0 / 255.0, 128.0 / 255.0, 1.0);

    const vec3 V = normalize(frame.cameraPos.xyz - worldPos);
    if (dot(N, V) < 0.0) {
        N = -N;
    }
    const vec3 geoN = N;

    // Derivatives are computed unconditionally before any parallax branch/loop.
    const vec2 screenGradDx = dFdx(uv);
    const vec2 screenGradDy = dFdy(uv);
    const vec2 texGradDx = (abs(uvDx.x) + abs(uvDx.y) > 1e-10) ? uvDx : screenGradDx;
    const vec2 texGradDy = (abs(uvDy.x) + abs(uvDy.y) > 1e-10) ? uvDy : screenGradDy;
    // world-space XZ derivatives for the water bed pebble lookup (computed unconditionally)
    const vec2 worldGradX = dot(wpDxAnalytic, wpDxAnalytic) > 1e-20
        ? wpDxAnalytic.xz : dFdx(worldPos.xz);
    const vec2 worldGradY = dot(wpDyAnalytic, wpDyAnalytic) > 1e-20
        ? wpDyAnalytic.xz : dFdy(worldPos.xz);

    vec3 T;
    vec3 B;
    buildTangentBasis(geoN, wp0, wp1, wp2,
        vec2(v0.u, v0.v), vec2(v1.u, v1.v), vec2(v2.u, v2.v), T, B);

    // UV gradients over the triangle plane (UV units per world metre). Multiplying a
    // world-space offset by these gives the exact UV offset for any UV density, stretch
    // or instance scale. The orthonormal T/B frame cannot do this: with it the relief
    // depth was measured in texture widths, so a texture covering 4 m got 19 cm deep
    // relief that smeared into melted shapes.
    vec3 gradU = vec3(0.0);
    vec3 gradV = vec3(0.0);
    {
        const vec3 e1 = wp1 - wp0;
        const vec3 e2 = wp2 - wp0;
        const vec3 fn = cross(e1, e2);
        const float a2 = dot(fn, fn);
        if (a2 > 1e-16) {
            const vec2 d1 = vec2(v1.u - v0.u, v1.v - v0.v);
            const vec2 d2 = vec2(v2.u - v0.u, v2.v - v0.v);
            const vec3 c1x = cross(e2, fn) / a2;
            const vec3 c2x = cross(fn, e1) / a2;
            gradU = c1x * d1.x + c2x * d2.x;
            gradV = c1x * d1.y + c2x * d2.y;
        }
    }

    // ---- Parallax occlusion mapping (heightfield self-shadowing, optional derived height) ----
    const bool pomDeriveFallback = frame.pomParams2.w > 0.5;
    const bool pomInvertH = frame.pomParams2.y > 0.5;
    const bool isTriplanar = (materials[materialIndex].pad1 & 1u) != 0u;
    const bool noPomMaterial = isTriplanar || ((materials[materialIndex].pad2 & 1u) != 0u);
    // Per-material POM depth multiplier (pad1 bits 16..31, 4096 = 1.0x). Timber
    // materials use a fraction of the masonry depth so dense plank UVs are not
    // sheared into wavy board edges.
    const uint pomDepthBits = (materials[materialIndex].pad1 >> 16) & 0xFFFFu;
    const float pomDepthMul = pomDepthBits > 0u ? float(pomDepthBits) / 4096.0 : 1.0;
    vec2 pomUv = uv;
    float pomFade = 0.0;
    float pomGrazing = 0.0;
    float pomHeightAtUv = 0.5;
    bool pomHeightAvailable = false;
    if (frame.pomParams0.x > 0.5 && !noPomMaterial &&
        (heightTex != 0xFFFFFFFFu || pomDeriveFallback)) {
        const float dist = length(frame.cameraPos.xyz - worldPos);
        pomFade = 1.0 - smoothstep(frame.pomParams1.x, frame.pomParams1.y, dist);
        const float ndotv = clamp(abs(dot(geoN, V)), 0.0, 1.0);
        // Grazing-angle fade: only taper right at extreme grazing; the low-angle
        // close-up views are where stonework relief matters most.
        pomGrazing = smoothstep(0.02, 0.10, ndotv);
        const float pomStrength = pomFade * pomGrazing;
        if (pomFade > 0.001 && pomStrength > 0.01) {
            const int minLayers = max(int(frame.pomParams0.z + 0.5), 1);
            const int maxLayers = min(max(int(frame.pomParams0.w + 0.5), minLayers), 48);
            const int layers = clamp(int(mix(float(maxLayers), float(minLayers), ndotv) + 0.5),
                1, 48);
            // pomParams0.y = relief depth in world metres at height 0.
            const float depthMetres = frame.pomParams0.y * pomDepthMul * pomStrength;
            const float layerDepth = 1.0 / float(layers);
            const vec3 viewLateral = (V - geoN * dot(V, geoN)) / max(ndotv, 0.16);
            const vec2 lateral = vec2(dot(gradU, viewLateral), dot(gradV, viewLateral)) *
                depthMetres;
            float prevD = 0.0;
            float prevH = pomHeightValue(uv, texGradDx, texGradDy, heightTex, baseTex, normalTex,
                pomDeriveFallback, pomInvertH, whiteBase, flatNormalMap);
            float hitD = -1.0;
            float hitH = prevH;
            for (int i = 1; i <= 48; ++i) {
                if (i > layers) {
                    break;
                }
                const float d = float(i) * layerDepth;
                const vec2 testUv = uv - lateral * d;
                const float h = pomHeightValue(testUv, texGradDx, texGradDy, heightTex, baseTex,
                    normalTex, pomDeriveFallback, pomInvertH, whiteBase, flatNormalMap);
                const float prevDiff = prevH - (1.0 - prevD);
                const float curDiff = h - (1.0 - d);
                if (curDiff >= 0.0) {
                    const float denom = prevDiff - curDiff;
                    const float t = abs(denom) > 1e-6 ? clamp(prevDiff / denom, 0.0, 1.0) : 0.0;
                    hitD = mix(prevD, d, t);
                    hitH = mix(prevH, h, t);
                    // 5-step binary refinement of the crossing point removes
                    // terraced "cardboard slice" contours on steep surfaces.
                    float loD = prevD;
                    float hiD = d;
                    for (int r = 0; r < 5; ++r) {
                        const float midD = 0.5 * (loD + hiD);
                        const float midH = pomHeightValue(uv - lateral * midD, texGradDx,
                            texGradDy, heightTex, baseTex, normalTex, pomDeriveFallback,
                            pomInvertH, whiteBase, flatNormalMap);
                        if (midH - (1.0 - midD) >= 0.0) {
                            hiD = midD;
                            hitH = midH;
                        } else {
                            loD = midD;
                        }
                    }
                    hitD = 0.5 * (loD + hiD);
                    break;
                }
                prevD = d;
                prevH = h;
            }
            if (hitD < 0.0) {
                hitD = 1.0;
                hitH = prevH;
            }
            pomUv = uv - lateral * hitD;
            // Reuse the refined intersection height instead of re-sampling the
            // height map at the final UV (saves one tap per POM pixel).
            pomHeightAtUv = clamp(hitH, 0.0, 1.0);
            pomHeightAvailable = true;
        } else if (heightTex != 0xFFFFFFFFu) {
            // Grazing / far: keep the height lookup for puddle waterlines but
            // do not displace the UV.
            pomHeightAtUv = pomHeightValue(uv, texGradDx, texGradDy, heightTex, baseTex,
                normalTex, pomDeriveFallback, pomInvertH, whiteBase, flatNormalMap);
            pomHeightAvailable = true;
        }
    }

    // World derivatives are taken unconditionally for triplanar textureGrad.
    // UVs are worldPos.<plane> * triScale, so evalTerrainSurface scales them by
    // triScale too: passing raw world derivatives overstates the texel footprint
    // by 1/triScale and selects mips ~log2(1/triScale) levels too blurry.
    const float triScale = max(frame.terrainParams0.x, 0.001);
    // Analytic triangle-plane world derivatives (same derivation as uvDx/uvDy).
    // dFdx(worldPos) breaks across silhouette/quad edges and selects wrong mips.
    const vec3 wpDx = dot(wpDxAnalytic, wpDxAnalytic) > 1e-20 ? wpDxAnalytic : dFdx(worldPos);
    const vec3 wpDy = dot(wpDyAnalytic, wpDyAnalytic) > 1e-20 ? wpDyAnalytic : dFdy(worldPos);

    // E22 texture density debug view (debug view 10): false-colour texels per metre
    // of the base-colour map. Computed here where the UV and world derivatives are
    // unconditional, then written over outColor at the end of main().
    vec3 e22DensityColor = vec3(0.0);
    if (lighting.debugView > 9.5) {
        float texWidth = float(materials[materialIndex].pad4);
        if (texWidth < 1.0) texWidth = 1024.0;
        float texelsPerMetre = texWidth * triScale;
        if (!isTriplanar) {
            const float worldPerPx = 0.5 * (length(vec3(wpDx)) +
                length(vec3(wpDy)));
            const float uvPerPx = 0.5 * (length(screenGradDx) + length(screenGradDy));
            texelsPerMetre = texWidth * uvPerPx / max(worldPerPx, 1e-6);
        }
        // 64..4096 texels/m mapped through log2: red/yellow = stretched,
        // green = on target (about 256..1400 texels/m), blue = too dense.
        const float t = clamp((log2(max(texelsPerMetre, 1.0)) - 6.0) / 6.0, 0.0, 1.0);
        if (t < 0.33) {
            e22DensityColor = mix(vec3(0.70, 0.08, 0.04), vec3(0.95, 0.75, 0.08), t / 0.33);
        } else if (t < 0.72) {
            e22DensityColor = mix(vec3(0.95, 0.75, 0.08), vec3(0.10, 0.80, 0.25),
                (t - 0.33) / 0.39);
        } else {
            e22DensityColor = mix(vec3(0.10, 0.80, 0.25), vec3(0.20, 0.45, 0.95),
                (t - 0.72) / 0.28);
        }
    }

    vec3 albedo;
    float rawRoughness;
    float roughness;
    float metallic;
    float ao;
    vec3 emissive;
    if (isTriplanar) {
        const TerrainSurface ts = evalTerrainSurface(materialIndex, worldPos, geoN, wpDx, wpDy);
        albedo = ts.albedo;
        rawRoughness = ts.roughness;
        roughness = rawRoughness;
        metallic = ts.metallic;
        ao = ts.ao;
        N = ts.N;
        emissive = emissiveFactor.rgb;
        const float vertexCavity = clamp(uv.x, 0.0, 1.0);
        const float cavityAmt = clamp(frame.terrainParams0.z, 0.0, 1.0);
        ao *= mix(1.0, vertexCavity, cavityAmt);
        albedo *= mix(1.0, mix(0.72, 1.0, vertexCavity), cavityAmt);
    } else {
        const bool stonework = ((materials[materialIndex].pad1 & 2u) != 0u);
        vec4 baseColorSample = whiteBase ? vec4(1.0) : textureGrad(
            textures[nonuniformEXT(baseTex)], pomUv, texGradDx, texGradDy);
        vec4 mrSample = whiteMr ? vec4(1.0) : textureGrad(
            textures[nonuniformEXT(mrTex)], pomUv, texGradDx, texGradDy);
        vec3 normalSample = decodeNormalTS(flatNormalMap ? kFlatNormalSample : textureGrad(
            textures[nonuniformEXT(normalTex)], pomUv, texGradDx, texGradDy).xyz);
        float aoSample = whiteAo ? 1.0 : textureGrad(
            textures[nonuniformEXT(aoTex)], pomUv, texGradDx, texGradDy).r;
        if (stonework) {
            // Break up tiling with large-scale tone and roughness variation. Blending in a
            // rotated copy of the same masonry (the old approach) double-exposed the
            // courses: ghost joints crossing the stones, with relief from only one layer.
            const vec2 mp = worldPos.xz * 0.21 + vec2(worldPos.y * 0.13, worldPos.y * 0.31);
            const float tone = weatherValueNoise(mp + vec2(3.1, 7.3)) * 0.65 +
                weatherValueNoise(mp * 3.7 + vec2(11.9, 2.4)) * 0.35;
            baseColorSample.rgb *= mix(vec3(0.84, 0.85, 0.88), vec3(1.14, 1.12, 1.08), tone);
            mrSample.rg *= mix(0.92, 1.08, tone);
        }
        albedo = baseColorFactor.rgb * baseColorSample.rgb;
        rawRoughness = clamp(roughFromMR(mrSample) * roughnessFactor, 0.045, 1.0);
        // Foliage card roughness maps carry engine gloss values (0.12-0.25 on the
        // fern/grass atlases); leaves are matte diffusers, and leaving them glossy
        // washed sunlit fronds to a pale grey sheen. Clamp cards to matte.
        if ((materials[materialIndex].pad1 & 8u) != 0u) {
            rawRoughness = max(rawRoughness, 0.78);
        }
        roughness = rawRoughness;
        metallic = clamp(mrSample.b * metallicFactor, 0.0, 1.0);
        ao = aoSample;
        emissive = all(equal(emissiveFactor.rgb, vec3(0.0))) ? vec3(0.0)
            : emissiveFactor.rgb * (whiteEmissive ? vec3(1.0) : textureGrad(
                textures[nonuniformEXT(emissiveTex)], pomUv, texGradDx, texGradDy).rgb);
        N = tangentSpaceNormalFromBasis(geoN, T, B, normalSample);

        if (stonework) {
            // Height-based crevice blending: dirt/moss packed into low mortar
            // (height < 0.35); worn stone crowns keep crisp normal + low roughness.
            const float relief = pomHeightAvailable ? pomHeightAtUv : 0.5;
            const float crown = smoothstep(0.35, 0.70, relief);
            const float crev = 1.0 - smoothstep(0.24, 0.42, relief);
            const float stoneRough = clamp(rawRoughness, 0.42, 0.55);
            const float mortarRough = clamp(rawRoughness * 0.35 + 0.62, 0.88, 0.95);
            float stoneRoughOut = mix(mortarRough, stoneRough, crown);
            if (crev > 0.001) {
                const uint altBase = materials[materialIndex].altBaseColorTexture;
                const uint altMr = materials[materialIndex].altMetallicRoughnessTexture;
                const uint alt2Base = materials[materialIndex].alt2BaseColorTexture;
                const uint alt2Mr = materials[materialIndex].alt2MetallicRoughnessTexture;
                const float mossNoise = weatherValueNoise(worldPos.xz * 0.31 + vec2(9.2, 1.7));
                const float mossSel = smoothstep(0.45, 0.80, mossNoise);
                vec3 crevColor = albedo;
                float crevRoughness = mortarRough;
                if (altBase != 0xFFFFFFFFu) {
                    crevColor = textureGrad(textures[nonuniformEXT(altBase)], pomUv, texGradDx,
                        texGradDy).rgb * baseColorFactor.rgb;
                    crevRoughness = clamp(roughFromMR(textureGrad(
                        textures[nonuniformEXT(altMr)], pomUv, texGradDx, texGradDy)) *
                        roughnessFactor, 0.55, 1.0);
                }
                if (alt2Base != 0xFFFFFFFFu && mossSel > 0.001) {
                    const vec3 mossColor = textureGrad(textures[nonuniformEXT(alt2Base)], pomUv,
                        texGradDx, texGradDy).rgb * baseColorFactor.rgb;
                    const float mossRough = clamp(roughFromMR(textureGrad(
                        textures[nonuniformEXT(alt2Mr)], pomUv, texGradDx, texGradDy)) *
                        roughnessFactor, 0.55, 1.0);
                    crevColor = mix(crevColor, mossColor, mossSel);
                    crevRoughness = mix(crevRoughness, mossRough, mossSel);
                }
                const float crevAmt = crev * 0.85;
                albedo = mix(albedo, crevColor * 0.78, crevAmt);
                stoneRoughOut = mix(stoneRoughOut, crevRoughness, crevAmt);
                N = normalize(mix(N, geoN, crev * 0.45));
            }
            roughness = clamp(stoneRoughOut, 0.42, 0.96);
            rawRoughness = roughness;
        }

        // ---- Road meshes (pad2 bit 9) fade into the surrounding ground ----
        // The outer strip and the slab sides take the exact terrain material; a noise and
        // stone-height threshold makes soil fill the joints first, so the edge is ragged.
        if ((matPad2 & 512u) != 0u && (materials[0].pad1 & 1u) != 0u) {
            const float kRoadFade = 0.70; // metres
            float ground = 0.0;
            if (geoN.y < 0.55) {
                ground = 1.0;
            } else if (length(frame.cameraPos.xyz - worldPos) < 120.0) {
                const float edge = roadEdgeDistance(worldPos, geoN, kRoadFade);
                if (edge < kRoadFade * 0.97) {
                    const float n = weatherValueNoise(worldPos.xz * 2.3 + vec2(5.1, 1.9)) * 0.60 +
                        weatherValueNoise(worldPos.xz * 8.7 + vec2(2.7, 13.3)) * 0.40;
                    const float stoneH = pomHeightAvailable ? pomHeightAtUv
                        : dot(baseColorSample.rgb, vec3(0.299, 0.587, 0.114));
                    const float x = edge / kRoadFade + (n - 0.5) * 0.55 + (stoneH - 0.5) * 0.45;
                    ground = 1.0 - smoothstep(0.30, 0.62, x);
                    // Always solid ground at the very edge, always road at full distance.
                    ground = max(ground, 1.0 - smoothstep(0.0, 0.12, edge / kRoadFade));
                    ground *= 1.0 - smoothstep(0.85, 0.97, edge / kRoadFade);
                }
            }
            if (ground > 0.002) {
                const TerrainSurface gs = evalTerrainSurface(0u, worldPos,
                    normalize(vec3(geoN.x, max(geoN.y, 0.55), geoN.z)), wpDx, wpDy);
                albedo = mix(albedo, gs.albedo, ground);
                rawRoughness = mix(rawRoughness, gs.roughness, ground);
                roughness = mix(roughness, gs.roughness, ground);
                metallic = mix(metallic, gs.metallic, ground);
                ao = mix(ao, gs.ao, ground);
                N = normalize(mix(N, gs.N, ground));
            }
        }
    }

    // ---- Falling water ----
    if ((materials[materialIndex].pad2 & MAT_WATERFALL) != 0u) {
        const vec2 size = vec2(length(inst.model[0].xyz) * 0.34, length(inst.model[1].xyz));
        const float seed = fract(dot(vec2(inst.model[3].x, inst.model[3].z), vec2(0.37, 0.73)));
        const vec2 fuv = fract(uv);
        const float d = waterfallDensity(fuv, size, frame.weatherTime.x, seed);
        const float dx = waterfallDensity(fuv + vec2(0.012, 0.0), size, frame.weatherTime.x, seed) - d;
        // Aerated water is white and matte; the thin glassy parts take the colour behind them.
        const float white = smoothstep(0.34, 0.78, d);
        albedo = mix(vec3(0.20, 0.29, 0.32), vec3(0.86, 0.90, 0.92), white);
        roughness = mix(0.16, 0.72, white);
        rawRoughness = roughness;
        metallic = 0.0;
        ao = 1.0;
        const vec3 side = normalize(vec3(inst.model[0]));
        N = normalize((dot(geoN, V) < 0.0 ? -geoN : geoN) - side * clamp(dx * 5.0, -0.8, 0.8));
        emissive = vec3(0.0);
    }

    // ---- Plants as volumes ----
    // A crown is lit as one rounded body with a dark core, and no two copies of a model have
    // quite the same colour. Loose cards with their own flat normals are what gives a
    // game forest away.
    float crownShade = 1.0;
    if (inst.windParams.z > 0.01 && inst.windParams.w > 0.01) {
        const vec3 centre = vec3(inst.model[3]);
        const vec3 seat = floor(centre * 8.0);
        const float r0 = ldHash31(seat);
        const float r1 = ldHash31(seat + 17.0);
        const float patchy = weatherValueNoise(centre.xz * 0.045);
        const bool leaf = (materials[materialIndex].pad1 & 8u) != 0u;
        // Whole-plant variation, plus slow drift across the forest.
        const float bright = (leaf ? 0.80 : 0.86) + 0.30 * r0 + 0.16 * (patchy - 0.5);
        const vec3 hue = mix(vec3(1.06, 1.00, 0.86), vec3(0.90, 1.01, 0.98), r1 * 0.6 + patchy * 0.4);
        albedo *= bright * (leaf ? hue : vec3(1.0));
        if (leaf) {
            const float radius = inst.windParams.z;
            const float height = inst.windParams.w;
            const vec3 fromAxis = vec3(worldPos.x - centre.x, 0.0, worldPos.z - centre.z);
            const float up = clamp((worldPos.y - centre.y) / height + 0.5, 0.0, 1.0);
            // Conifers narrow toward the top; low plants are domes.
            const float tall = smoothstep(1.5, 4.0, height);
            const float shell = max(radius * mix(1.0, 1.04 - 0.86 * up, tall), 0.05);
            const float depth = clamp(length(fromAxis) / shell, 0.0, 1.0);
            const vec3 dome = normalize(fromAxis / shell + vec3(0.0, mix(0.35 + up, 0.45, tall), 0.0) + vec3(1e-4));
            const vec3 facing = dot(N, V) < 0.0 ? -N : N;
            N = normalize(mix(facing, dome, mix(0.35, 0.58, tall)));
            // Little sky reaches the inside of a crown or the foot of a fern.
            crownShade = mix(mix(0.42, 0.55, r1), 1.0, smoothstep(0.15, 0.95, depth));
            crownShade *= mix(mix(0.62, 1.0, smoothstep(0.0, 0.45, up)), 1.0, tall);
            ao *= crownShade;
            // Tips are this year's growth: lighter and yellower.
            const float tip = smoothstep(0.78, 1.0, depth) * (0.4 + 0.6 * up);
            albedo *= mix(vec3(1.0), vec3(1.20, 1.22, 0.96), tip * 0.55);
        }
    }

    // ---- Ground contact ----
    // Stones, logs, roots, trunks and walls do not end in a hard line where they meet the
    // ground: soil and moss climb them, thicker on ledges and in hollows, and the foot is damp.
    // The ground right below the pixel is found with one short ray against the terrain only.
    if (!isTriplanar && inst.windParams.y > 0.01 && (materials[materialIndex].reserved & 1u) == 0u &&
        (materials[materialIndex].pad2 & (256u | 512u)) == 0u && (materials[materialIndex].pad1 & 8u) == 0u &&
        geoN.y > -0.45) {
        const float camDist = length(frame.cameraPos.xyz - worldPos);
        const float fade = 1.0 - smoothstep(45.0, 60.0, camDist);
        if (fade > 0.01) {
            const float band = inst.windParams.y;
            const vec3 from = worldPos + geoN * 0.015 + vec3(0.0, 0.03, 0.0);
            rayQueryEXT rqC;
            rayQueryInitializeEXT(rqC, tlas, gl_RayFlagsOpaqueEXT | gl_RayFlagsTerminateOnFirstHitEXT,
                RT_MASK_TERRAIN, from, 0.0, vec3(0.0, -1.0, 0.0), band * 1.7 + 0.03);
            while (rayQueryProceedEXT(rqC)) {}
            if (rayQueryGetIntersectionTypeEXT(rqC, true) != gl_RayQueryCommittedIntersectionNoneEXT) {
                const float h = max(rayQueryGetIntersectionTEXT(rqC, true) - 0.03, 0.0);
                const float n = weatherValueNoise(worldPos.xz * 3.1 + worldPos.yy * 2.3) * 0.62 +
                    weatherValueNoise(worldPos.zx * 13.7 + worldPos.yy * 9.1) * 0.38;
                const float ledge = clamp(geoN.y, 0.0, 1.0);
                const float reach = band * (0.35 + 0.75 * n + 0.55 * ledge);
                const float cover = (1.0 - smoothstep(reach * 0.45, reach, h)) * fade;
                // Damp foot: darker and a little smoother just above the soil line.
                const float damp = (1.0 - smoothstep(0.0, band * 1.6, h)) * fade;
                albedo *= 1.0 - 0.34 * damp;
                roughness = clamp(mix(roughness, roughness * 0.86, damp), 0.045, 1.0);
                ao *= 1.0 - 0.38 * damp;
                if (cover > 0.004) {
                    // Fold the side out flat, so ground texture keeps its scale on a vertical face.
                    const vec3 outward = vec3(geoN.x, 0.0, geoN.z);
                    const vec3 groundPos = worldPos + outward * h;
                    const TerrainSurface gs = evalTerrainSurface(0u, groundPos,
                        normalize(vec3(geoN.x * 0.12, 1.0, geoN.z * 0.12)), // the soil below, not its cliff layer
                        wpDx + outward * wpDx.y, wpDy + outward * wpDy.y);
                    albedo = mix(albedo, gs.albedo * 0.88, cover);
                    rawRoughness = mix(rawRoughness, gs.roughness, cover);
                    roughness = mix(roughness, gs.roughness, cover);
                    metallic = mix(metallic, gs.metallic, cover);
                    N = normalize(mix(N, normalize(gs.N + geoN * 0.6), cover * 0.75));
                }
            }
        }
    }

    // Water plane (pad2 bit 8, distinct from the terrain layer flag in bit 2):
    // depth-tinted clear shallow stream over a fake pebble bed, flow-advected
    // ripples, shore/rock foam from a downward ray to the bed, and a fresnel
    // sky reflection. The sun glints come from the direct GGX term with the
    // low roughness and the perturbed normal.
    vec3 waterExtra = vec3(0.0);
    vec3 waterSkyRefl = vec3(0.0);
    float waterFres = 0.0;
    vec3 waterScatter = vec3(0.0032, 0.0070, 0.0056);
    float waterCrest = 0.0;
    float waterRimN = 0.0;
    float waterRapidN = 0.0;
    float waterStreakN = 0.0;
    vec3 waterV = vec3(0.0, 1.0, 0.0);
    const bool isWaterMaterial = (materials[materialIndex].pad2 & 256u) != 0u;
    if (isWaterMaterial) {
        const float wt = frame.weatherTime.x;
        const vec2 wp = worldPos.xz;
        // The river drains from the castle hill (north, -Z) toward the clearing (+Z).
        const vec2 flow = normalize(vec2(-0.10 - 0.06 * sin(wp.y * 0.13), 1.0));
        const vec2 flowPerp = vec2(-flow.y, flow.x);
        const vec2 fp = wp - flow * wt * 0.85;
        const float along = dot(fp, flow);
        const float across = dot(fp, flowPerp);
        // Bed depth for the foam rings comes from the refraction trace in the final
        // water composite below (no separate downward ray per water pixel).
        vec2 slope = vec2(0.0);
        // gentle breeze swell (irregular: phases warped by low-frequency noise)
        const float warp0 = weatherValueNoise(wp * 0.33);
        slope += vec2(0.80, 0.60) * cos(dot(wp, vec2(0.85, 0.55)) * 0.9 + wt * 0.9 + warp0 * 2.6) * 0.012;
        slope += vec2(-0.60, 0.80) * cos(dot(wp, vec2(-0.55, 0.85)) * 1.4 + wt * 1.3 + warp0 * 4.1) * 0.007;
        // flow-advected chop from advected value-noise gradients (two layers drifting
        // at different speeds). Irregular slopes replace the former phase-warped sine
        // ridges, whose crests lit up as straight rows of white glint dashes.
        {
            const float e = 0.22;
            const vec2 q1 = vec2(across * 1.30 + 3.1, along * 0.52 - wt * 0.62);
            const float n1 = weatherValueNoise(q1);
            const vec2 g1 = vec2(weatherValueNoise(q1 + vec2(e * 1.30, 0.0)) - n1,
                                 weatherValueNoise(q1 + vec2(0.0, e * 0.52)) - n1);
            const vec2 q2 = vec2(across * 2.90 - 7.7, along * 1.20 - wt * 1.15) + vec2(11.3, 4.2);
            const float n2 = weatherValueNoise(q2);
            const vec2 g2 = vec2(weatherValueNoise(q2 + vec2(e * 2.90, 0.0)) - n2,
                                 weatherValueNoise(q2 + vec2(0.0, e * 1.20)) - n2);
            slope += flowPerp * (g1.x * 0.012 + g2.x * 0.0045) + flow * (g1.y * 0.007 + g2.y * 0.003);
        }
        // fine wind chop: small sharp ripples that catch the sun as moving sparkle
        const float micro1 = sin(dot(wp, vec2(9.7, 4.3)) + wt * 5.3) * sin(dot(wp, vec2(-5.1, 8.6)) - wt * 4.1);
        const float micro2 = sin(dot(wp, vec2(-7.9, 6.2)) + wt * 6.7) * sin(dot(wp, vec2(8.3, 3.1)) + wt * 3.9);
        slope += vec2(0.70, 0.70) * micro1 * 0.009 + vec2(-0.60, 0.80) * micro2 * 0.007;
        const float crest = clamp(length(slope) * 10.0, 0.0, 1.0);
        // The tiled ripple normal map reads as regular scale-like glints across the
        // stream, so rebuild the water normal from the flat surface plus the
        // noise-warped analytic slopes above.
        N = normalize(geoN + vec3(slope.x, 0.0, slope.y) * 2.3);
        waterCrest = crest;
        // Foam noise factors are evaluated once here; the depth-dependent foam is
        // assembled in the composite below once the refracted bed path is known.
        waterRimN = weatherValueNoise(vec2(across * 1.7, along * 0.55 + wt * 0.9));
        waterRapidN = weatherValueNoise(vec2(across * 0.55 + along * 0.21, along * 0.15 + wt * 0.72));
        waterStreakN = weatherValueNoise(vec2(across * 2.2 + along * 0.17, along * 0.30 + wt * 1.25));
        // Surface base for the GI/composite passes; the real underwater scene is
        // refracted in the final water composite below.
        albedo = waterScatter;
        roughness = 0.09;
        rawRoughness = roughness;
        // Fresnel sky reflection of the rippled surface. The GI spec pass is muted for
        // water, so this is the water's reflection: bright sky sheen at grazing angles,
        // nearly clear straight down (Fresnel 2 %), broken up by the ripple normals.
        const vec3 Vw = normalize(frame.cameraPos.xyz - worldPos);
        waterV = Vw;
        const float NoVw = clamp(dot(N, Vw), 0.0, 1.0);
        const vec3 Rw = reflect(-Vw, N);
        const vec3 preDirW = rotateSkyToLiveSun(rotateSkyDirection(Rw, lighting.skyRotation));
        const vec3 skyRefl = min(textureLod(prefilteredCube, preDirW, 0.12).rgb, vec3(1.6));
        const float fresW = 0.02 + 0.58 * pow(1.0 - NoVw, 5.0);
        waterSkyRefl = skyRefl;
        waterFres = fresW * lighting.iblIntensity;
        waterExtra = waterSkyRefl * waterFres * 0.17;
    }

    // ---- Dynamic weather: sky-occluded wetness, puddles and ripples ----
    const float wetnessLive = clamp(frame.weatherTime.z, 0.0, 1.0);
    const float rainLive = clamp(frame.weatherTime.y, 0.0, 1.0);
    const float puddleAmountLive = clamp(frame.weatherTime.w, 0.0, 1.0);
    float openSky = 1.0;
    const float snowLive = clamp(frame.paintParams.y, 0.0, 1.0);
    if (wetnessLive > 0.001 || rainLive > 0.001 || snowLive > 0.001) {
        openSky = rainOpennessPCF(worldPos, frame.cameraPos.xyz, frame.weatherWind.xy,
            frame.weatherWind.z, frame.weatherExtra3.z, frame.weatherExtra3.x);
    }
    const float upwardness = smoothstep(0.35, 0.65, geoN.y);
    const float wetSurface = clamp(wetnessLive * openSky * upwardness, 0.0, 1.0);
    // Per-material porosity (material.pad3 & 255, 0 = auto from roughness):
    // porous soil/wood darken strongly, dense paving/masonry only slightly.
    const float porosityParam = float(materials[materialIndex].pad3 & 255u) / 255.0;
    const float porous = (porosityParam > 0.01)
        ? clamp(porosityParam * (1.0 - metallic), 0.0, 1.0)
        : smoothstep(0.30, 0.85, rawRoughness) * (1.0 - metallic);
    const float wetDarken = clamp(frame.weatherExtra.y, 0.0, 0.95);
    const float wetRoughMin = max(frame.weatherExtra.z, 0.01);
    const float wetRoughMax = max(frame.weatherExtra.w, wetRoughMin);
    const float puddleUpMask = smoothstep(0.84, 0.96, geoN.y);
    float puddle = 0.0;
    if (pomHeightAvailable && pomFade > 0.001) {
        // POM heightfield waterline: low mortar/cracks/ruts flood first.
        const float exposure = openSky * wetnessLive * puddleUpMask;
        const float waterline = clamp(
            puddleAmountLive * exposure * 0.45 + frame.pomParams2.z * exposure, 0.0, 0.95);
        const float edgeSoft = max(frame.terrainParams0.w, 0.005);
        const float heightMask = 1.0 - smoothstep(waterline - edgeSoft, waterline + edgeSoft,
            pomHeightAtUv);
        puddle = clamp(heightMask * exposure * clamp(puddleAmountLive * 1.6, 0.0, 1.0), 0.0, 1.0);
    } else {
        const float poolNoise = weatherValueNoise(worldPos.xz * 0.85) * 0.55 +
            weatherValueNoise(worldPos.xz * 2.6 + vec2(13.7, 4.1)) * 0.25 +
            weatherValueNoise(worldPos.xz * 7.1 + vec2(3.3, 9.9)) * 0.20;
        const float puddleThreshold = 0.78 - 0.30 * puddleAmountLive;
        puddle = smoothstep(puddleThreshold, min(puddleThreshold + 0.16, 1.0), poolNoise) *
            puddleUpMask * openSky * wetnessLive * puddleAmountLive;
        puddle = clamp(puddle * 1.4, 0.0, 1.0);
    }
    albedo *= mix(1.0, 1.0 - wetDarken, wetSurface * porous);
    albedo *= mix(1.0, 1.0 - wetDarken, puddle);
    const float wetRoughness = mix(roughness, min(roughness, mix(wetRoughMax, wetRoughMin, upwardness)),
        clamp(wetSurface * 1.25, 0.0, 1.0));
    roughness = mix(wetRoughness, frame.weatherExtra2.z, puddle);
    N = normalize(mix(N, vec3(0.0, 1.0, 0.0), clamp(puddle * 0.94, 0.0, 1.0)));
    if (puddle > 0.01 && rainLive > 0.001) {
        const float rippleTime = frame.weatherTime.x * frame.weatherExtra2.y;
        const vec2 slope = weatherRippleSlope(worldPos.xz, rippleTime);
        N = normalize(N + vec3(slope.x, 0.0, slope.y) *
            (frame.weatherExtra2.x * rainLive * puddle));
    }
    // Rain splashes: expanding impact rings and brief crown flecks on every
    // wet upward surface, with a stronger crown on standing water.
    if (rainLive > 0.001 && wetSurface > 0.01) {
        const float splashTime = frame.weatherTime.x * (0.85 + 0.30 * frame.weatherExtra2.y);
        const vec4 sp = weatherSplash(worldPos.xz, splashTime);
        const float splashGain = rainLive * wetSurface * (0.65 + 0.35 * upwardness);
        N = normalize(N + vec3(sp.x, 0.0, sp.y) * (frame.weatherExtra2.x * 2.4 * splashGain) *
            (1.0 - 0.6 * puddle));
        const float splashMask = clamp(sp.z * splashGain, 0.0, 1.0);
        albedo = mix(albedo, vec3(0.72, 0.78, 0.86), splashMask * 0.38);
        roughness = clamp(mix(roughness, 0.12, splashMask * 0.5), 0.045, 1.0);
        if (puddle > 0.01) {
            N = normalize(N + vec3(sp.x, 0.0, sp.y) *
                (frame.weatherExtra2.x * 1.2 * rainLive * puddle));
        }
    }

    // ---- Step 2: procedural crack overlay on damaged/destroyed pieces ----
    // damageParams.x = damage 0..1 (rising as the piece loses health). Cracks
    // follow folded 3D noise in local space so every piece gets a unique
    // fracture web without extra textures.
    if (inst.damageParams.x > 0.01) {
        const float dmg = clamp(inst.damageParams.x, 0.0, 1.0);
        const vec3 q = localPos * 7.5 + vec3(1.37, 0.73, 2.19);
        const float f1 = sin(q.x * 2.9 + sin(q.y * 2.3 + q.z * 1.7));
        const float f2 = sin(q.y * 4.3 + sin(q.z * 3.1 + q.x * 2.7));
        const float f3 = sin(q.z * 3.7 + sin(q.x * 2.1 + q.y * 3.3));
        const float ridges = abs(f1 * f2) * 0.65 + abs(f2 * f3) * 0.35;
        const float crack = (1.0 - smoothstep(0.015, 0.16, ridges)) * dmg;
        albedo = mix(albedo, vec3(0.02, 0.02, 0.022), crack * 0.85);
        roughness = clamp(mix(roughness, 0.92, crack * 0.8), 0.045, 1.0);
        // Fire charring: broad burnt darkening with a noisy break-up once damage
        // passes the first singe, so burned pieces read different from cracked ones.
        const float charMask = clamp((dmg - 0.12) * 1.15, 0.0, 1.0);
        const float charNoise = 0.70 + 0.30 * abs(f2);
        albedo = mix(albedo, vec3(0.018, 0.015, 0.012), charMask * charNoise * 0.62);
        roughness = clamp(mix(roughness, 0.96, charMask * 0.5), 0.045, 1.0);
    }

    // ---- Snow that has settled, and footprints in snow and soft soil ----
    float snowHere = 0.0;
    if (snowLive > 0.001 && inst.windParams.y < 0.01) {
        const float broken = weatherValueNoise(worldPos.xz * 1.7 + vec2(3.1, 8.7)) * 0.6 +
            weatherValueNoise(worldPos.xz * 7.3 + vec2(9.4, 1.9)) * 0.4;
        const float lies = smoothstep(0.50, 0.86, mix(geoN.y, N.y, 0.35));
        snowHere = lies * openSky * smoothstep(1.02 - snowLive * 1.15, 1.22 - snowLive * 1.0, broken + 0.18);
        const float glint = weatherValueNoise(worldPos.xz * 61.0);
        albedo = mix(albedo, vec3(0.80, 0.83, 0.88) * (0.94 + 0.06 * glint), snowHere);
        roughness = mix(roughness, 0.62, snowHere);
        metallic *= 1.0 - snowHere;
        ao = mix(ao, 1.0, snowHere * 0.7);
        const vec3 soft = normalize(geoN + vec3(broken - 0.5, 0.0, glint - 0.5) * 0.10);
        N = normalize(mix(N, soft, snowHere * 0.85));
    }
    const int printCount = int(clamp(frame.paintParams.z, 0.0, 96.0));
    if (printCount > 0 && geoN.y > 0.55 && (isTriplanar || snowHere > 0.15) &&
        distance(worldPos, frame.cameraPos.xyz) < 40.0) {
        const int first = int(frame.paintParams.x);
        float pressed = 0.0;
        vec2 slope = vec2(0.0);
        for (int i = 0; i < printCount; ++i) {
            const vec4 p = paintDabs[(first + i) * 2];
            const vec2 d = worldPos.xz - p.xz;
            if (dot(d, d) > p.w * p.w * 1.7 || abs(worldPos.y - p.y) > 0.35) continue;
            const vec4 q = paintDabs[(first + i) * 2 + 1]; // heading, side, depth, 1 = hoof
            const vec2 along = vec2(sin(q.x), cos(q.x));
            const vec2 across = vec2(along.y, -along.x);
            const vec2 l = vec2(dot(d, across) * q.y, dot(d, along)) / p.w;
            // Ball of the foot and heel; a hoof is one ring.
            const vec2 ballV = (l - vec2(0.05, 0.36)) / vec2(0.40, 0.58);
            const vec2 heelV = (l - vec2(-0.03, -0.55)) / vec2(0.30, 0.36);
            const float ball = q.w > 0.5 ? length(l / vec2(0.78, 0.92)) : length(ballV);
            const float heel = q.w > 0.5 ? 9.0 : length(heelV);
            const float r = min(ball, heel);
            const float in_ = (1.0 - smoothstep(0.80, 1.08, r)) * q.z;
            const float edge = smoothstep(0.62, 0.98, r) * (1.0 - smoothstep(1.02, 1.42, r)) * q.z;
            const vec2 outward = normalize(d + vec2(1e-5));
            slope += outward * edge * (r < 1.0 ? -1.0 : 0.6);
            pressed = max(pressed, in_);
        }
        if (pressed > 0.001 || dot(slope, slope) > 1e-6) {
            N = normalize(N + vec3(slope.x, 0.0, slope.y) * 0.75);
            albedo *= mix(1.0, snowHere > 0.15 ? 0.74 : 0.62, pressed);
            ao *= 1.0 - 0.35 * pressed;
            roughness = clamp(mix(roughness, roughness * 0.86, pressed), 0.045, 1.0);
        }
    }

    // ---- Local impact fractures: dark jagged fissures, chipped rims, torn edge ----
    {
        float fissure = 0.0;
        float rim = 0.0;
        if (inst.crackB.w > 0.5) {
            const LocalCrack a = localCrackField(worldPos, inst.crackA.xyz, inst.crackE.xyz,
                inst.crackA.w, inst.crackB.x, inst.crackB.y);
            fissure = max(fissure, a.shade);
            rim = max(rim, a.rim);
        }
        if (inst.crackD.w > 0.5) {
            const LocalCrack b = localCrackField(worldPos, inst.crackC.xyz, inst.crackF.xyz,
                inst.crackC.w, inst.crackD.x, inst.crackD.y);
            fissure = max(fissure, b.shade);
            rim = max(rim, b.rim);
        }
        if (fissure > 0.001) {
            albedo = mix(albedo, vec3(0.010, 0.009, 0.008), fissure * 0.92);
            roughness = clamp(mix(roughness, 0.96, fissure * 0.85), 0.045, 1.0);
        }
        if (rim > 0.001) {
            const vec3 q = worldPos * 27.0 + vec3(inst.crackB.y * 41.0);
            const vec3 bump = vec3(ldNoise(q), ldNoise(q + vec3(17.3, 5.1, 9.7)),
                ldNoise(q + vec3(3.1, 41.7, 13.9))) * 2.0 - 1.0;
            N = normalize(N + bump * 0.6 * rim);
            albedo = mix(albedo, albedo * 0.45 + vec3(0.038, 0.032, 0.025), rim * 0.68);
            roughness = clamp(mix(roughness, 0.97, rim * 0.85), 0.045, 1.0);
        }
    }

    const vec3 L = normalize(frame.lightDir.xyz);
    const vec2 cloudOffset = weatherCloudWindOffset(frame.weatherWind, frame.weatherTime);
    const float cloudSun = weatherSunCloudTransmission(worldPos, L, frame.weatherSky.x,
        frame.weatherSky.y, cloudOffset, frame.weatherExtra.x, frame.weatherExtra2.w);

    // ---- POM heightfield self-shadowing toward the sun ----
    float pomShadow = 1.0;
    if (pomHeightAvailable && pomFade > 0.001 && pomGrazing > 0.05 && frame.pomParams1.z > 0.5) {
        // The self-shadow contribution is already faded by pomFade; scale the
        // step count with the same fade so distance-attenuated surfaces do not
        // pay for full-resolution light marching.
        const int shadowSteps = clamp(
            int(float(clamp(int(frame.pomParams1.w + 0.5), 1, 32)) * pomFade + 0.5), 1, 32);
        const float sunNdotL = dot(L, geoN);
        if (shadowSteps > 1 && sunNdotL > 0.01) {
            const float h0 = clamp(pomHeightAtUv, 0.0, 1.0);
            const float rise = max(1.0 - h0, 0.05);
            const vec3 sunLateral = (L - geoN * sunNdotL) / max(sunNdotL, 0.30);
            const vec2 sunDirUv = vec2(dot(gradU, sunLateral), dot(gradV, sunLateral)) *
                (frame.pomParams0.y * pomDepthMul * pomFade * pomGrazing);
            float occl = 0.0;
            for (int i = 1; i <= 32; ++i) {
                if (i > shadowSteps) {
                    break;
                }
                const float t = float(i) / float(shadowSteps);
                const vec2 sUv = pomUv + sunDirUv * (rise * t);
                const float sh = pomHeightValue(sUv, texGradDx, texGradDy, heightTex, baseTex,
                    normalTex, pomDeriveFallback, pomInvertH, whiteBase, flatNormalMap);
                // Small bias keeps slight height differences from turning into
                // black slatted comb bands at grazing angles.
                const float rayH = h0 + rise * t + 0.02;
                const float pen = sh - rayH;
                if (pen > 0.0) {
                    occl = max(occl, clamp((pen - 0.01) * 5.0, 0.0, 1.0));
                    if (occl >= 0.999) break;
                }
            }
            pomShadow = 1.0 - clamp(frame.pomParams2.x, 0.0, 1.0) * occl * pomFade * pomGrazing;
        }
    }

    const vec3 H = normalize(V + L);
    const float NdotL = max(dot(N, L), 0.0);
    const float NdotV = max(dot(N, V), 1e-4);
    const float NdotH = max(dot(N, H), 0.0);
    const float VdotH = max(dot(V, H), 0.0);

    float shadow = 1.0;
    // Leaf cards need the shadow ray on their unlit side too: transmission used an untraced
    // shadow of 1.0 there, so every back-lit card deep inside a tree glowed flat yellow.
    const bool foliageCard = (materials[materialIndex].pad1 & 8u) != 0u;
    if ((lighting.flags & 1u) != 0u && (NdotL > 0.0 || foliageCard)) {
        // Slope-scaled normal offset instead of a deep constant lift: grazing
        // surfaces get a larger offset to avoid self-shadow acne while faces
        // like hooves keep their contact shadow (no peter-panning).
        const float slope = sqrt(max(1.0 - NdotL * NdotL, 0.0));
        // Offset along the geometric normal: the normal-mapped N can tilt below the
        // real surface and start the shadow ray inside the same triangle, which
        // produced grain over every lit surface and black hole shadows.
        const float normalOffset = 0.030 + 0.045 * slope;
        // Start on the side the light arrives from (cards are lit through from behind).
        const vec3 offsetN = (foliageCard && dot(geoN, L) < 0.0) ? -geoN : geoN;
        const vec3 origin = worldPos + offsetN * normalOffset;
        const float maxDistance = max(lighting.rtMaxDistance, 0.001);
        const float angularRadius = max(lighting.sunAngularRadius, 0.0);
        if (angularRadius < 0.0005) {
            if (resolveShadowBlocked(origin, L, maxDistance)) {
                shadow = 0.0;
            }
        } else {
            const vec3 up = abs(L.y) < 0.99 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
            const vec3 tangent = normalize(cross(up, L));
            const vec3 bitangent = cross(L, tangent);
            // Advance the 4-ray penumbra rotation every frame so TAA (and the
            // volumetric/history chain) can average the disc samples into a
            // smooth penumbra; a screen-fixed seed never converges.
            // Seed from the sub-pixel jitter (changes every frame, also while weather time is
            // paused) and hash each dimension: the old linear seed made sample i of this
            // frame equal sample 0 of frame + i, so 4 samples carried the noise of ~1.
            const uint frameSeed = floatBitsToUint(frame.jitterPixels.x) ^
                (floatBitsToUint(frame.jitterPixels.y) * 2654435761u) ^
                floatBitsToUint(frame.weatherTime.x);
            const uint pixelSeed = (uint(gl_FragCoord.x) * 73856093u) ^
                (uint(gl_FragCoord.y) * 19349663u) ^ (frameSeed * 83492791u);
            const int samples = int(clamp(lighting.giShadowSampleCount + 0.5, 1.0, 8.0));
            float visible = 0.0;
            for (int i = 0; i < samples; ++i) {
                const float u1 = jitterValue(pixelSeed ^ (uint(i) * 2246822519u));
                const float u2 = jitterValue(pixelSeed ^ (uint(i) * 3266489917u + 374761393u));
                const float diskRadius = sqrt(u1) * angularRadius;
                const float angle = 6.28318530718 * u2;
                const vec3 dir = normalize(L + tangent * (cos(angle) * diskRadius) +
                                           bitangent * (sin(angle) * diskRadius));
                if (!resolveShadowBlocked(origin, dir, maxDistance)) {
                    visible += 1.0;
                }
            }
            shadow = visible / float(samples);
        }
    }

    shadow *= pomShadow;
    ao *= mix(1.0, pomShadow, 0.65);

    const vec3 F0 = mix(vec3(0.04), albedo, metallic);
    const float D = distributionGGX(NdotH, roughness);
    const float G = geometrySchlickGGX(NdotV, roughness) * geometrySchlickGGX(NdotL, roughness);
    const vec3 F = fresnelSchlick(VdotH, F0);

    const vec3 specular = (D * G * F) / max(4.0 * NdotV * NdotL, 1e-4);
    const vec3 kD = (vec3(1.0) - F) * (1.0 - metallic);
    const vec3 radiance = frame.lightColor.rgb * frame.lightDir.w * cloudSun;
    const vec3 Lo = (kD * albedo / PI + specular) * radiance * NdotL * shadow;

    const float maxPrefilterLod = max(float(textureQueryLevels(prefilteredCube) - 1), 0.0);
    const float skyMix = clamp(lighting.skyBlend, 0.0, 1.0);
    const float cloudCover = clamp(frame.weatherSky.x, 0.0, 1.0);
    // One source of ambient light: when RT GI is active it supplies both bounce
    // light and sky light (sky is evaluated only on bounce ray misses), so the
    // sky IBL cube and the hemisphere floor must not be added on top of it.
    // Without GI, fall back to IBL ambient but gate it with a short visibility
    // ray so sealed rooms do not glow from sky light leaking through walls.
    const bool giActive = (lighting.flags & 2u) != 0u;
    vec3 ambient = vec3(0.0);
    if (!giActive) {
        const vec3 R = reflect(-V, N);
        const vec3 irrDir = rotateSkyToLiveSun(rotateSkyDirection(N, lighting.skyRotation));
        vec3 irradiance = texture(irradianceCube, irrDir).rgb;
        if (skyMix > 0.001) {
            irradiance = mix(irradiance, texture(irradianceCubeB, irrDir).rgb, skyMix);
        }
        const vec3 preDir = rotateSkyToLiveSun(rotateSkyDirection(R, lighting.skyRotation));
        vec3 prefiltered = textureLod(prefilteredCube, preDir, roughness * maxPrefilterLod).rgb;
        if (skyMix > 0.001) {
            prefiltered = mix(prefiltered,
                textureLod(prefilteredCubeB, preDir, roughness * maxPrefilterLod).rgb, skyMix);
        }
        const vec2 brdf = texture(brdfLut, vec2(NdotV, roughness)).rg;
        const vec3 Fibl = F0 + (max(vec3(1.0 - roughness), F0) - F0) * pow(1.0 - NdotV, 5.0);
        const vec3 kDibl = (vec3(1.0) - Fibl) * (1.0 - metallic);
        const vec3 diffuseIbl = irradiance * albedo * kDibl;
        const vec3 specularIbl = prefiltered * (Fibl * brdf.x + brdf.y);
        const vec3 ambientTint = mix(vec3(1.0), vec3(0.55, 0.58, 0.66), cloudCover * 0.85) *
            (1.0 - 0.25 * cloudCover * clamp(frame.weatherSky.y, 0.0, 1.0));
        const vec3 specTint = mix(vec3(1.0), ambientTint, 0.30);
        // Temporary hemisphere ambient floor (Slice 4.5 catch) kept conservative now
        // that Slice 5 RT GI supplies real bounce light; 0 disables the floor.
        const float hemiFloor = max(frame.slice5Params0.x, 0.0);
        const vec3 hemiAmbient = albedo * (1.0 - metallic) * hemiFloor *
            (0.5 + 0.5 * clamp(N.y, -1.0, 1.0)) * ao;
        const float skyTmax = min(max(lighting.rtMaxDistance, 0.001), 40.0);
        rayQueryEXT skyRqDiffuse;
        rayQueryInitializeEXT(skyRqDiffuse, tlas,
            gl_RayFlagsTerminateOnFirstHitEXT,
            RT_MASK_ALL, worldPos + geoN * 0.02, 0.02, N, skyTmax);
        RT_TRAVERSE(skyRqDiffuse, worldPos + geoN * 0.02, N);
        const float diffuseSkyVis =
            rayQueryGetIntersectionTypeEXT(skyRqDiffuse, true) == gl_RayQueryCommittedIntersectionNoneEXT
            ? 1.0 : 0.0;
        rayQueryEXT skyRqSpecular;
        rayQueryInitializeEXT(skyRqSpecular, tlas,
            gl_RayFlagsTerminateOnFirstHitEXT,
            RT_MASK_ALL, worldPos + geoN * 0.02, 0.02, R, skyTmax);
        RT_TRAVERSE(skyRqSpecular, worldPos + geoN * 0.02, R);
        const float specularSkyVis =
            rayQueryGetIntersectionTypeEXT(skyRqSpecular, true) == gl_RayQueryCommittedIntersectionNoneEXT
            ? 1.0 : 0.0;
        ambient = (diffuseIbl * ambientTint * diffuseSkyVis +
            specularIbl * specTint * specularSkyVis) * ao * lighting.iblIntensity +
            hemiAmbient * diffuseSkyVis;
    }

    vec3 extra = evalLocalLights(worldPos, N, V, albedo, roughness, metallic, true);
    if (foliageCard) {
        // Foliage cards are thin two-sided leaves: sun wraps through the card,
        // the far side glows when backlit, and a soft sky-dome fill reaches the
        // clump from every direction so shaded ferns, grass and needles keep their
        // green instead of collapsing into black silhouettes. All sun terms use the
        // traced shadow. With RT GI on, sky light already arrives through alpha-tested
        // rays, so only a small unoccluded fill remains; the full fill erased all depth
        // inside the crown. The albedo factor was lifted in SceneLoader.
        const float back = max(dot(-N, L), 0.0);
        const float wrap = clamp(dot(N, L) * 0.5 + 0.5, 0.0, 1.0);
        const vec3 sunRadiance = frame.lightColor.rgb * frame.lightDir.w * cloudSun;
        extra += albedo * sunRadiance *
            ((back * 0.34 + wrap * wrap * 0.11) * shadow * lighting.foliageTranslucency * mix(0.55, 1.0, crownShade));
        const vec3 fillDir = rotateSkyToLiveSun(
            rotateSkyDirection(vec3(0.0, 1.0, 0.0), lighting.skyRotation));
        vec3 skyFill = texture(irradianceCube, fillDir).rgb;
        if (skyMix > 0.001) {
            skyFill = mix(skyFill, texture(irradianceCubeB, fillDir).rgb, skyMix);
        }
        const float leafAo = mix(1.0, ao, 0.5);
        extra += albedo * skyFill * lighting.iblIntensity * leafAo *
            (giActive ? 0.08 : 0.30);
    }
    // Subtle grazing sheen for fabric/cloth materials only (flag set in SceneLoader).
    if ((materials[materialIndex].pad1 & 16u) != 0u) {
        const float grazing = pow(1.0 - NdotV, 3.0);
        extra += albedo * frame.lightColor.rgb * frame.lightDir.w * cloudSun *
            (grazing * lighting.fabricSheen * max(NdotL, 0.0) * shadow * 0.5);
    }
    // Character contact AO: darken ambient/indirect light near the ground so
    // boots and lower legs visually plant onto the cobbles (flag set on rigged
    // character materials in SceneLoader::materialSlot).
    float contactAo = 1.0;
    if ((materials[materialIndex].pad1 & 4u) != 0u && inst.damageParams.w >= 0.0) {
        // Height above the character's own feet (skinned bodies have their origin on the
        // ground). World Y darkened whole bodies below y = 0 and did nothing on hills.
        contactAo = mix(0.35, 1.0, smoothstep(0.0, 0.55, worldPos.y - inst.model[3].y));
    }
    vec3 finalColor = Lo + (ambient + extra) * contactAo + emissive + waterExtra;
    if (isWaterMaterial) {
        // Fluid surface: refract the view ray through the rippled surface and shade the
        // REAL underwater scene hit (streambed terrain, submerged stones, log) so the
        // water shows genuine geometry through it (no baked/pasted bed pattern), then
        // absorb along the water path (Beer-Lambert: red first -> moss green depths).
        vec3 refrBody = vec3(0.0);
        float bedPath = 2.4;
        bool hitBed = false;
        // Downwelling skylight that reaches the submerged bed through the surface.
        const vec3 upW = rotateSkyToLiveSun(
            rotateSkyDirection(vec3(0.0, 1.0, 0.0), lighting.skyRotation));
        const vec3 bedSky = min(textureLod(prefilteredCube, upW, 5.0).rgb, vec3(1.2)) * 0.21;
        const vec3 refrD = refract(-waterV, N, 1.0 / 1.333);
        if (dot(refrD, refrD) > 0.25) {
            rayQueryEXT rqR;
            // Start right at the surface (water itself is masked out). The old start point
            // 7.5 cm down lay inside the bank wherever the water was shallower than that:
            // the ray then missed the bed and drew a dark line along the whole shore.
            const vec3 roR = worldPos - vec3(0.0, 0.001, 0.0);
            rayQueryInitializeEXT(rqR, tlas,
                gl_RayFlagsNoneEXT, // closest hit: any-hit returned random stones / bed
                RT_MASK_NO_WATER, roR, 0.0, refrD, 7.0);
            RT_TRAVERSE(rqR, roR, refrD);
            if (rayQueryGetIntersectionTypeEXT(rqR, true) != gl_RayQueryCommittedIntersectionNoneEXT) {
                hitBed = true;
                const float tR = max(rayQueryGetIntersectionTEXT(rqR, true), 0.0);
                bedPath = clamp(tR, 0.0, 2.8);
                const vec3 hpR = roR + refrD * tR;
                const uint instR = rayQueryGetIntersectionInstanceCustomIndexEXT(rqR, true);
                const uint primR = rayQueryGetIntersectionPrimitiveIndexEXT(rqR, true);
                const uint triR = instances[instR].triangleBase + primR;
                const uint matR = triangleMaterials[triR];
                const GpuMaterial bmR = materials[matR];
                const vec2 baryR = rayQueryGetIntersectionBarycentricsEXT(rqR, true);
                const float rb0 = 1.0 - baryR.x - baryR.y;
                const uint ri0 = indices[triR * 3u + 0u];
                const uint ri1 = indices[triR * 3u + 1u];
                const uint ri2 = indices[triR * 3u + 2u];
                const Vertex rv0 = vertices[ri0];
                const Vertex rv1 = vertices[ri1];
                const Vertex rv2 = vertices[ri2];
                const vec2 ruv = vec2(rv0.u, rv0.v) * rb0 + vec2(rv1.u, rv1.v) * baryR.x +
                    vec2(rv2.u, rv2.v) * baryR.y;
                const vec3 rp0 = vec3(rv0.px, rv0.py, rv0.pz);
                const vec3 rp1 = vec3(rv1.px, rv1.py, rv1.pz);
                const vec3 rp2 = vec3(rv2.px, rv2.py, rv2.pz);
                vec3 rn = cross(rp1 - rp0, rp2 - rp0);
                rn = dot(rn, rn) > 1e-12 ? normalize(normalMatrix(mat3(instances[instR].model)) * rn)
                                         : vec3(0.0, 1.0, 0.0);
                if (dot(rn, refrD) > 0.0) rn = -rn;
                const bool rWhiteBase = (bmR.pad2 & 8u) != 0u;
                vec3 rAlb;
                if ((bmR.pad1 & 1u) != 0u) {
                    // Terrain hit: the streambed shows the real ground layer blended with the
                    // mud/soil layer. Two texture fetches and one noise only - water pixels
                    // fill half the screen in river views, so this path must stay cheap (the
                    // 4-layer biome splat + paint-dab loop stays on the terrain pixels).
                    const float rTri = max(frame.terrainParams0.x, 0.001);
                    const vec2 rUvY = hpR.xz * rTri;
                    const float rMix = clamp(
                        weatherValueNoise(hpR.xz * 0.085 + vec2(3.7, 8.1)) * 1.5 - 0.25, 0.0, 1.0);
                    vec3 rBed = bmR.baseColorTexture != 0xFFFFFFFFu
                        ? textureLod(textures[nonuniformEXT(bmR.baseColorTexture)], rUvY, 0.0).rgb
                        : vec3(0.14, 0.12, 0.09);
                    if (bmR.alt3BaseColorTexture != 0xFFFFFFFFu) {
                        rBed = mix(rBed,
                            textureLod(textures[nonuniformEXT(bmR.alt3BaseColorTexture)], rUvY, 0.0).rgb,
                            0.35 + 0.50 * rMix);
                    }
                    rAlb = bmR.baseColorFactor.rgb * rBed;
                    // Submerged silt is damp and low-contrast: desaturate toward a dark
                    // brown-grey bed tone so the layer texture tiling never reads as
                    // bright repeating tiles through the ripples.
                    const float rLum = dot(rAlb, vec3(0.299, 0.587, 0.114));
                    rAlb = mix(rAlb, vec3(rLum) * vec3(0.96, 0.88, 0.74), 0.22) * 0.72;
                } else {
                    rAlb = bmR.baseColorFactor.rgb * (rWhiteBase ? vec3(1.0)
                        : textureLod(textures[nonuniformEXT(bmR.baseColorTexture)], ruv, 0.0).rgb);
                    // wet submerged stone (river rocks, the log) reads darker than dry stone
                    rAlb *= 0.60;
                }
                const vec3 rL = normalize(frame.lightDir.xyz);
                const float rNdotL = max(dot(rn, rL), 0.0);
                // caustic shimmer: two interfering ripple-focused light webs drifting over
                // the bed so the submerged floor visibly moves like water
                const float cT = frame.weatherTime.x;
                const float caustA = sin(dot(worldPos.xz, vec2(3.1, 2.3)) + cT * 2.2) *
                    sin(dot(worldPos.xz, vec2(-2.2, 3.4)) - cT * 1.4);
                const float caustB = sin(dot(worldPos.xz, vec2(7.1, -4.6)) - cT * 3.1) *
                    sin(dot(worldPos.xz, vec2(4.9, 6.3)) + cT * 2.4);
                const float caustR = clamp(1.0 + (0.30 * waterCrest + 0.10) * caustA +
                    0.14 * (0.4 + waterCrest) * caustB, 0.45, 1.6);
                // Underwater light: the low sun mostly reflects off the surface, so the
                // bed is lit by refracted sky (downwelling hemisphere) plus a weak,
                // ripple-focused sun contribution.
                // At the waterline the film is too thin to change the light, so the bed keeps
                // the brightness of the wet bank next to it and no edge can form.
                const float submerged = smoothstep(0.0, 0.30, bedPath * max(-refrD.y, 0.2));
                refrBody = rAlb * mix(1.25, 1.0, submerged) *
                    (bedSky * (0.74 + 0.26 * caustR) * mix(2.0, 1.0, submerged) +
                     radiance * rNdotL * shadow * mix(1.0, caustR * 0.14, submerged) / PI) +
                    ambient * 0.35;
            }
        }
        // Reflection: trace the mirror ray through the rippled surface. Sky if it
        // escapes, otherwise the real bank / tree / wall hit, so the stream mirrors the
        // scene and ripple normals break the reflection into moving bands.
        vec3 reflCol = waterSkyRefl;
        float reflGain = 0.14;
        {
            const vec3 reflD = reflect(-waterV, N);
            if (reflD.y > 0.01) {
                rayQueryEXT rqF;
                const vec3 roF = worldPos + reflD * 0.08;
                rayQueryInitializeEXT(rqF, tlas,
                    gl_RayFlagsNoneEXT, // closest hit, leaf cards cut out
                    RT_MASK_ALL, roF, 0.02, reflD, 45.0);
                RT_TRAVERSE(rqF, roF, reflD);
                if (rayQueryGetIntersectionTypeEXT(rqF, true) != gl_RayQueryCommittedIntersectionNoneEXT) {
                    const float tF = max(rayQueryGetIntersectionTEXT(rqF, true), 0.0);
                    const vec3 hpF = roF + reflD * tF;
                    const uint instF = rayQueryGetIntersectionInstanceCustomIndexEXT(rqF, true);
                    const uint primF = rayQueryGetIntersectionPrimitiveIndexEXT(rqF, true);
                    const uint triF = instances[instF].triangleBase + primF;
                    const uint matF = triangleMaterials[triF];
                    const GpuMaterial bmF = materials[matF];
                    const vec2 baryF = rayQueryGetIntersectionBarycentricsEXT(rqF, true);
                    const float fb0 = 1.0 - baryF.x - baryF.y;
                    const uint fi0 = indices[triF * 3u + 0u];
                    const uint fi1 = indices[triF * 3u + 1u];
                    const uint fi2 = indices[triF * 3u + 2u];
                    const Vertex fv0 = vertices[fi0];
                    const Vertex fv1 = vertices[fi1];
                    const Vertex fv2 = vertices[fi2];
                    const vec2 fuv = vec2(fv0.u, fv0.v) * fb0 + vec2(fv1.u, fv1.v) * baryF.x +
                        vec2(fv2.u, fv2.v) * baryF.y;
                    const bool fWhite = (bmF.pad2 & 8u) != 0u;
                    vec3 fAlb;
                    if ((bmF.pad1 & 1u) != 0u) {
                        const float fTri = max(frame.terrainParams0.x, 0.001);
                        fAlb = bmF.baseColorFactor.rgb * textureLod(
                            textures[nonuniformEXT(bmF.baseColorTexture)], hpF.xz * fTri, 2.0).rgb * 0.55;
                    } else {
                        fAlb = bmF.baseColorFactor.rgb * (fWhite ? vec3(1.0) : textureLod(
                            textures[nonuniformEXT(bmF.baseColorTexture)], fuv, 1.0).rgb);
                    }
                    const vec3 fP0 = vec3(fv0.px, fv0.py, fv0.pz);
                    const vec3 fP1 = vec3(fv1.px, fv1.py, fv1.pz);
                    const vec3 fP2 = vec3(fv2.px, fv2.py, fv2.pz);
                    vec3 fn = cross(fP1 - fP0, fP2 - fP0);
                    fn = dot(fn, fn) > 1e-12 ? normalize(normalMatrix(mat3(instances[instF].model)) * fn)
                                             : vec3(0.0, 1.0, 0.0);
                    if (dot(fn, reflD) > 0.0) fn = -fn;
                    const float fSun = max(dot(fn, normalize(frame.lightDir.xyz)), 0.0);
                    reflCol = fAlb * (bedSky * 1.4 + radiance * fSun * 0.45 / PI);
                    reflGain = 0.22;
                }
            }
        }
        // Foam from the traced bed path: loose patches that wash in and out over the
        // shallows. A band of constant depth reads as an outline drawn around the pool.
        const float waterDepthW = hitBed ? clamp(bedPath * max(-refrD.y, 0.2), 0.0, 2.6) : 2.6;
        const float wash = 0.5 + 0.5 * sin(frame.weatherTime.x * 0.7 + waterRimN * 9.0 +
            weatherValueNoise(worldPos.xz * 0.8) * 6.0);
        const float shoreBand = 1.0 - smoothstep(0.0, 0.05 + 0.13 * waterRimN + 0.05 * wash, waterDepthW);
        const float shoreFoam = shoreBand * smoothstep(0.52, 0.82, waterRimN * 0.45 +
            weatherValueNoise(worldPos.xz * 6.5 + vec2(waterRapidN * 2.0, frame.weatherTime.x * 0.12)) * 0.55);
        const float foamNoise = smoothstep(0.16, 0.84,
            waterRimN * 0.55 + waterRapidN * 0.25 + waterStreakN * 0.20);
        const float riffle = smoothstep(0.52, 0.96, waterRapidN) *
            (1.0 - smoothstep(0.20, 0.70, waterDepthW));
        const float foam = clamp(shoreFoam * (0.26 + 0.34 * foamNoise) + riffle * 0.06 +
            waterCrest * 0.035 * riffle, 0.0, 0.42) * smoothstep(0.0, 0.02, waterDepthW);
        // The reflection fades with the film as well: the surface ends in the bank, not on it.
        reflGain *= smoothstep(0.0, 0.05 + 0.04 * waterRimN, waterDepthW);
        waterExtra = reflCol * waterFres * (1.0 - 0.75 * foam) * reflGain;
        // Beer-Lambert absorption so shallow water shows the real bed, stones and
        // log clearly, mid depths read moss green and only the deepest pools go dark.
        const vec3 transR = exp(-vec3(1.35, 0.40, 0.55) * bedPath);
        const vec3 bodyLit = hitBed ? refrBody * transR + waterScatter * (1.0 - transR)
                                    : waterScatter;
        const vec3 Lw = normalize(frame.lightDir.xyz);
        const vec3 foamLit = vec3(0.36, 0.38, 0.37) *
            (radiance * max(dot(N, Lw), 0.0) * shadow / PI * 1.05 + bedSky);
        // Sun glitter: isolated tiny sparkles on the ripple crests driven by a fine
        // high-frequency noise gate. The wide streak gate before produced long white
        // dash rows across the pool; a sparse point sparkle reads as sun on water.
        const float sparkN = weatherValueNoise(worldPos.xz * 8.5 +
            vec2(waterRapidN, waterStreakN) * 1.3 + frame.weatherTime.x * 0.55);
        const float sparkle = smoothstep(0.80, 0.95, sparkN) * (0.30 + 0.70 * waterCrest);
        const vec3 waterGlint = min(specular * radiance * max(NdotL, 0.0) * shadow, vec3(0.30)) *
            0.16 * sparkle;
        const float fcover = clamp(foam * 0.85, 0.0, 0.5);
        finalColor = mix(bodyLit, foamLit, fcover) + waterGlint + waterExtra;
    }
    // Aerial haze moved to composite.comp.glsl (applied after GI composite).
    if (any(isnan(finalColor)) || any(isinf(finalColor))) {
        outColor = vec4(0.0, 0.0, 0.0, 1.0);
    } else {
        outColor = vec4(max(finalColor, vec3(0.0)), 1.0);
    }

    // Exact triangle-space motion vectors from the unjittered view-projection
    // matrices (so sub-pixel jitter can never leak into them).
    // Convention for NRD/DLSS adapters: mvUv = (prevNDC.xy - currNDC.xy) * 0.5
    // in texture UV units; +y points down the image (Vulkan framebuffer
    // coordinates; the projection has proj[1][1] pre-negated for the Y flip).
    // A static camera and static scene produce exactly (0, 0).
    const mat4 prevModel = prevInstanceModels[instanceIndex];
    vec3 prevLocalPos = localPos;
    if (inst.damageParams.w >= 0.0) {
        const uint prevBase = uint(inst.damageParams.w + 0.5);
        const uint skinnedVoff = uint(inst.damageParams.z + 0.5);
        if (i0 >= skinnedVoff && i1 >= skinnedVoff && i2 >= skinnedVoff) {
            const vec3 q0 = prevSkinnedPositions[prevBase + (i0 - skinnedVoff)].xyz;
            const vec3 q1 = prevSkinnedPositions[prevBase + (i1 - skinnedVoff)].xyz;
            const vec3 q2 = prevSkinnedPositions[prevBase + (i2 - skinnedVoff)].xyz;
            prevLocalPos = q0 * bary.x + q1 * bary.y + q2 * bary.z;
        }
    }
    vec3 prevWorldPos = vec3(prevModel * vec4(prevLocalPos, 1.0));
    if (clothSway) {
        prevWorldPos += worldPos - vec3(inst.model * vec4(localPos, 1.0));
    }
    if (foliageSway) {
        prevWorldPos += foliageSwayWorldOffset(prevWorldPos, vec3(prevModel[3]),
            frame.weatherWind, frame.foliageWindParams.x);
    }
    const vec4 currClip = frame.viewProjUnjittered * vec4(worldPos, 1.0);
    const vec4 prevClip = frame.prevViewProjUnjittered * vec4(prevWorldPos, 1.0);
    vec2 mvUv = vec2(0.0);
    if (currClip.w > 1e-5 && prevClip.w > 1e-5) {
        const vec2 currNdc = currClip.xy / currClip.w;
        const vec2 prevNdc = prevClip.xy / prevClip.w;
        mvUv = (prevNdc - currNdc) * 0.5;
    }
    // Linear view-space depth (positive in front of the camera).
    const float currViewZ = abs((frame.view * vec4(worldPos, 1.0)).z);
    const float prevViewZ = abs((frame.prevView * vec4(prevWorldPos, 1.0)).z);
    // motionVectors: .xy = UV delta to previous frame, .z = prevViewZ - currViewZ,
    // .w = texture/contact AO kept for the GI composite (motion.w was unused).
    outMotion = vec4(mvUv, prevViewZ - currViewZ, clamp(ao, 0.0, 1.0));
    // Depth stays on the real triangle. Pushing it into the wall by the relief height
    // started GI rays inside the wall (black mortar) and disagreed with the motion vector.
    outViewZ = currViewZ;
    // Full shading normal + clamped linear roughness (swap to
    // NRD_FrontEnd_PackNormalAndRoughness in a single helper when wiring NRD).
    outNormalRough = vec4(N, roughness);
    // Alpha 2.0 marks water (material pad2 bit 8) for the GI/composite passes.
    const float waterOutFlag = isWaterMaterial ? -1.0 : metallic;
    outAlbedoMetal = vec4(albedo, waterOutFlag);
    outNrdNormalRough = nrdPackNormalAndRoughness(N, roughness, 0.0);
    // E22 texture density view: overwrite the colour output late so every other
    // render target (motion vectors, depth, normals) stays valid for temporal passes.
    if (lighting.debugView > 9.5) {
        outColor = vec4(e22DensityColor, 1.0);
    }
}
