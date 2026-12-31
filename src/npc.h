// Step 4 — Procedural rigged humanoid + clip blending + CPU matrix-palette
// skinning (used by the fallback NPC / selectable player avatar).
#pragma once

#include "scene.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <vector>

struct NpcClipWeights {
    float idle = 1.0f;
    float walk = 0.0f;
    float run = 0.0f;
    float talk = 0.0f;
    float react = 0.0f;
};

class NpcRig {
public:
    static constexpr int kBoneCount = 12;
    NpcRig();

    void build();
    void createMesh(std::vector<Vertex>& outVertices, std::vector<uint32_t>& outIndices) const;
    uint32_t vertexCount() const { return static_cast<uint32_t>(bind_.size()); }
    glm::vec3 boundsMin() const { return boundsMin_; }
    glm::vec3 boundsMax() const { return boundsMax_; }

    // Evaluate the blended skeleton (Idle/Walk/Run/Talk/React) and skin every
    // vertex in model space (root at origin, +Y up, facing +Z).
    void skin(float time, const NpcClipWeights& clips, std::vector<Vertex>& outVertices) const;
    // Same pose as model-space bone matrices (palette layout for GPU skinning).
    void bonePalette(float time, const NpcClipWeights& clips,
                     glm::mat4 outModel[kBoneCount]) const;

private:
    struct BindVertex {
        glm::vec3 pos;
        glm::vec3 normal;
        glm::vec2 uv;
        uint8_t bone = 0;
    };
    void addLimb(int bone, const glm::vec3& a, const glm::vec3& b, float ra, float rb, int sides);
    void addSphere(int bone, const glm::vec3& center, float radius, int slices, int stacks);
    void addBox(int bone, const glm::vec3& center, const glm::vec3& halfExtents);

    std::vector<BindVertex> bind_;
    std::vector<uint32_t> indices_;
    int parent_[kBoneCount] = {};
    glm::vec3 restWorld_[kBoneCount] = {};
    glm::mat4 restInverse_[kBoneCount] = {};
    glm::vec3 boundsMin_{0.0f};
    glm::vec3 boundsMax_{0.0f};
};
