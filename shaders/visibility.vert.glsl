#version 450
#extension GL_GOOGLE_include_directive : enable

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec2 inUv;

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

struct Meshlet {
    vec4 centerRadius;
    uint triangleStart;
    uint triangleCount;
    uint pad0;
    uint pad1;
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

struct VisibleDraw {
    uint meshletIndex;
    uint instanceIndex;
};

#include "cloth_sway.glsl"
#include "foliage_sway.glsl"

layout(set = 1, binding = 2) readonly buffer MeshletBuffer { Meshlet meshlets[]; };
layout(set = 1, binding = 3) readonly buffer InstanceBuffer { Instance instances[]; };
layout(set = 1, binding = 4) readonly buffer VisibleDrawBuffer { VisibleDraw visibleDraws[]; };

layout(location = 0) flat out uint vTriangleBase;
layout(location = 1) flat out uint vInstanceIndex;
layout(location = 2) out vec2 vUv;
layout(location = 3) flat out int vLodLevel;
layout(location = 4) flat out vec2 vLodFade;
layout(location = 5) out vec3 vWorldPos;

void main() {
    const uint drawSlot = uint(gl_InstanceIndex);
    const VisibleDraw vd = visibleDraws[drawSlot];
    const Instance inst = instances[vd.instanceIndex];
    const Meshlet m = meshlets[vd.meshletIndex];
    vTriangleBase = m.triangleStart;
    vInstanceIndex = vd.instanceIndex;
    vUv = inUv;
    vLodLevel = 3;
    vLodFade = vec2(0.0);
    if (inst.lodParams.w < 2.5) {
        const float d1 = inst.lodParams.x;
        const float d2 = inst.lodParams.y;
        const float b1 = max(2.0, d1 * 0.08);
        // Shared LOD centre: the instance origin, identical for every LOD mesh, so
        // the three LODs cross-fade in lockstep (per-meshlet centres left gaps).
        const vec3 centerW = vec3(inst.model[3]);
        const float camDist = length(centerW - frame.cameraPos.xyz);
        const float w1 = clamp((camDist - (d1 - b1)) / b1, 0.0, 1.0);
        float w2 = 0.0;
        if (d2 > 0.0) {
            const float b2 = max(4.0, d2 * 0.08);
            w2 = clamp((camDist - (d2 - b2)) / b2, 0.0, 1.0);
        }
        vLodFade = vec2(w1, w2);
        vLodLevel = int(inst.lodParams.w + 0.5);
    }
    vec4 world = inst.model * vec4(inPosition, 1.0);
    if (inst.materialIndex == CLOTH_SWAY_MATERIAL) {
        world.xyz += clothSwayWorldOffset(inPosition, frame.weatherWind, frame.weatherTime.x);
    }
    if (inst.windParams.x > 0.5 && frame.foliageWindParams.z > 0.5) {
        world.xyz += foliageSwayWorldOffset(world.xyz, vec3(inst.model[3]),
            frame.weatherWind, frame.weatherTime.x);
    }
    vWorldPos = vec3(world);
    gl_Position = frame.viewProj * world;
}
