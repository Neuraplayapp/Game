#version 450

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

struct DrawCandidate {
    uint instanceIndex;
    uint meshletIndex;
};

struct VisibleDraw {
    uint meshletIndex;
    uint instanceIndex;
};

struct DrawCommand {
    uint indexCount;
    uint instanceCount;
    uint firstIndex;
    int vertexOffset;
    uint firstInstance;
};

layout(set = 1, binding = 2) readonly buffer MeshletBuffer { Meshlet meshlets[]; };
layout(set = 1, binding = 3) readonly buffer InstanceBuffer { Instance instances[]; };
layout(set = 1, binding = 4) writeonly buffer VisibleDrawBuffer { VisibleDraw visibleDraws[]; };
layout(set = 1, binding = 5) writeonly buffer DrawCommandBuffer { DrawCommand drawCommands[]; };
layout(set = 1, binding = 6) buffer DrawCountBuffer { uint drawCount; };
layout(set = 1, binding = 8) uniform sampler2D hiZTex;
layout(set = 1, binding = 53) readonly buffer CandidateBuffer { DrawCandidate candidates[]; };

layout(push_constant) uniform Push {
    uint candidateCount;
    uint reserved;
    uint maxMip;
    uint flags;
} pc;

void main() {
    const uint index = gl_GlobalInvocationID.x;
    const uint totalCandidates = pc.candidateCount;
    if (index >= totalCandidates) {
        return;
    }
    const DrawCandidate candidate = candidates[index];
    const uint instanceIndex = candidate.instanceIndex;
    const uint meshletIndex = candidate.meshletIndex;

    const Meshlet m = meshlets[meshletIndex];
    const Instance inst = instances[instanceIndex];

    const vec3 center = vec3(inst.model * vec4(m.centerRadius.xyz, 1.0));
    const float scale = max(length(inst.model[0].xyz),
        max(length(inst.model[1].xyz), length(inst.model[2].xyz)));
    const float radius = m.centerRadius.w * scale;

    // Distance LOD windows + per-layer draw culling. lodParams:
    // x = LOD0 end, y = LOD1 end (0 = no LOD2), z = cull distance (0 = none),
    // w = LOD level (0/1/2) or 3 for non-LOD geometry.
    // LOD windows use the instance origin (shared by every LOD mesh) so all LOD
    // levels switch at the same distance; per-meshlet centres produced gaps.
    const float camDist = length(vec3(inst.model[3]) - frame.cameraPos.xyz);
    if (inst.lodParams.w < 2.5) {
        const float d1 = inst.lodParams.x;
        const float d2 = inst.lodParams.y;
        const float cullDist = inst.lodParams.z;
        const int level = int(inst.lodParams.w + 0.5);
        if (level == 0) {
            if (camDist > d1) return;
        } else if (level == 1) {
            const float b1 = max(2.0, d1 * 0.08);
            if (camDist < d1 - b1) return;
            if (d2 > 0.0) {
                if (camDist > d2) return;
            } else if (cullDist > 0.0 && camDist > cullDist) {
                return;
            }
        } else {
            if (d2 <= 0.0) return;
            const float b2 = max(4.0, d2 * 0.08);
            if (camDist < d2 - b2) return;
            if (cullDist > 0.0 && camDist > cullDist) return;
        }
    } else if (inst.lodParams.z > 0.0 && camDist > inst.lodParams.z) {
        return;
    }

    for (int i = 0; i < 6; ++i) {
        if (dot(frame.frustumPlanes[i].xyz, center) + frame.frustumPlanes[i].w < -radius) {
            return;
        }
    }

    if ((pc.flags & 1u) != 0u) {
        const vec3 mn = center - vec3(radius);
        const vec3 mx = center + vec3(radius);
        vec2 minUV = vec2(1e9);
        vec2 maxUV = vec2(-1e9);
        float minZ = 1e9;
        bool valid = true;
        for (int c = 0; c < 8; ++c) {
            const vec3 corner = vec3(
                ((c & 1) != 0) ? mx.x : mn.x,
                ((c & 2) != 0) ? mx.y : mn.y,
                ((c & 4) != 0) ? mx.z : mn.z);
            const vec4 clip = frame.viewProj * vec4(corner, 1.0);
            if (clip.w <= 1e-4) {
                valid = false;
                break;
            }
            const vec3 ndc = clip.xyz / clip.w;
            const vec2 uv = ndc.xy * 0.5 + 0.5;
            minUV = min(minUV, uv);
            maxUV = max(maxUV, uv);
            minZ = min(minZ, ndc.z);
        }
        if (valid) {
            const vec2 screenSize = frame.screen.xy;
            const vec2 pxMin = max(minUV, vec2(0.0)) * screenSize;
            const vec2 pxMax = min(maxUV, vec2(1.0)) * screenSize;
            if (pxMin.x >= pxMax.x || pxMin.y >= pxMax.y) {
                return;
            }
            if (minZ >= 1.0) {
                return;
            }
            const vec2 rectSize = max(pxMax - pxMin, vec2(1.0));
            const float mipF = ceil(log2(max(rectSize.x, rectSize.y)));
            const int mip = clamp(int(mipF), 0, int(pc.maxMip));
            const float mipScale = exp2(float(mip));
            ivec2 tMin = ivec2(floor(pxMin / mipScale));
            ivec2 tMax = ivec2(floor(max(pxMax - vec2(1.0), pxMin) / mipScale));
            const ivec2 mipSize = ivec2(
                max(1, int(screenSize.x) >> mip),
                max(1, int(screenSize.y) >> mip));
            tMin = clamp(tMin, ivec2(0), mipSize - ivec2(1));
            tMax = clamp(tMax, ivec2(0), mipSize - ivec2(1));
            float maxDepth = 0.0;
            for (int y = tMin.y; y <= tMax.y; ++y) {
                for (int x = tMin.x; x <= tMax.x; ++x) {
                    maxDepth = max(maxDepth, texelFetch(hiZTex, ivec2(x, y), mip).x);
                }
            }
            if (minZ > maxDepth) {
                return;
            }
        }
    }

    const uint slot = atomicAdd(drawCount, 1u);
    if (slot >= totalCandidates) {
        return;
    }
    visibleDraws[slot].meshletIndex = meshletIndex;
    visibleDraws[slot].instanceIndex = instanceIndex;
    drawCommands[slot].indexCount = m.triangleCount * 3u;
    drawCommands[slot].instanceCount = 1u;
    drawCommands[slot].firstIndex = m.triangleStart * 3u;
    drawCommands[slot].vertexOffset = 0;
    drawCommands[slot].firstInstance = slot;
}
