// Model-agnostic hands.
//
// Any open five-finger hand or arm mesh becomes a posable hand: the rig is either found on
// the mesh itself (fingertips, webbing, knuckles, wrist, elbow) or taken from the skeleton
// of a character. solveGrip() then closes that hand around any handle whose axis and radius
// are known, so hands, characters and tools can be swapped without per-asset numbers.
//
// Nothing here depends on the renderer or on the orientation the mesh was authored in.
#pragma once

#include "scene.h"

#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace handrig {

// Joint 0 is the palm and the root; the arm hangs off it, so placing the grip places
// everything. Fingers are thumb, index, middle, ring, little.
enum Joint : int {
    kPalm = 0,
    kForearm = 1, // rotates about the wrist
    kUpperArm = 2, // rotates about the elbow
    kFingerBase = 3,
    kJointCount = kFingerBase + 15,
};
constexpr int kFingers = 5;
inline int fingerJoint(int finger, int segment) { return kFingerBase + finger * 3 + segment; }

struct Influence {
    std::array<uint8_t, 4> joint{0, 0, 0, 0};
    std::array<float, 4> weight{1.0f, 0.0f, 0.0f, 0.0f};
};

struct Finger {
    std::array<glm::vec3, 4> points{}; // three joints and the tip
    float radius = 0.008f;
};

struct HandRig {
    bool valid = false;
    std::string source; // "mesh" or "skeleton"
    std::array<Finger, kFingers> fingers{};
    glm::vec3 wrist{0.0f};
    glm::vec3 elbow{0.0f};
    glm::vec3 shoulderEnd{0.0f}; // where the mesh stops (or the shoulder joint)
    bool hasElbow = false;
    glm::vec3 forward{0.0f, 0.0f, 1.0f}; // wrist -> knuckles
    glm::vec3 across{1.0f, 0.0f, 0.0f};  // little finger -> index
    glm::vec3 palmNormal{0.0f, 1.0f, 0.0f}; // out of the palm
    float knuckleWidth = 0.08f;
    std::vector<Influence> influences; // parallel to the vertex array
};

// Finds the rig on a bare mesh. Fails (valid = false, reason set) for closed fists and
// anything without five separate fingers; such meshes are used rigidly.
HandRig rigFromMesh(const std::vector<Vertex>& vertices, const std::vector<uint32_t>& indices,
                    std::string& reason);

// The arm of a character, cut out of its body by bone roles. Works with any skeleton whose
// joint names say what they are (MakeHuman, Mixamo, Unreal, Rigify, VRM style names).
struct SkeletonSource {
    const std::vector<std::string>* jointNames = nullptr;
    const std::vector<int>* parents = nullptr;
    std::vector<glm::vec3> jointPositions; // in the space of the vertices
};
struct SkinnedPart {
    const std::vector<Vertex>* vertices = nullptr;
    const std::vector<uint32_t>* indices = nullptr;
    const std::vector<uint32_t>* triangleMaterials = nullptr; // may be empty
    uint32_t materialIndex = 0;
    // joint/weight per vertex, four each
    std::vector<std::array<uint16_t, 4>> joints;
    std::vector<std::array<float, 4>> weights;
};
struct ArmMesh {
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    std::vector<uint32_t> triangleMaterials;
    HandRig rig;
};
// parts[0] is the body; further parts are clothing or armour on the same skeleton.
bool armFromSkeleton(const SkeletonSource& skeleton, const std::vector<SkinnedPart>& parts,
                     bool rightSide, ArmMesh& out, std::string& reason);
// Role of a joint name: a Joint value, or -1. Exposed for tests.
int jointRole(const std::string& name, bool& outRight, bool& outHasSide);

struct Handle {
    glm::vec3 center{0.0f};
    glm::vec3 axis{0.0f, 1.0f, 0.0f}; // toward the tool head: the thumb side of the hand
    float radius = 0.018f;
};

struct Pose {
    glm::mat4 root{1.0f}; // hand rest space -> handle space
    std::array<glm::mat4, kJointCount> joints{}; // rest space, relative to the palm
    std::array<float, 15> flexDeg{};
    float worstGap = 0.0f;         // metres between a finger pad and the handle
    float worstPenetration = 0.0f; // metres a finger reaches into the handle
};

// Closes the hand around the handle. armDir points from the wrist toward the elbow, in
// handle space. scale converts mesh units to metres.
Pose solveGrip(const HandRig& rig, const std::vector<Vertex>& vertices, const Handle& handle,
               const glm::vec3& armDir, float scale);

// Re-aims forearm and upper arm of a solved pose; cheap enough for every frame.
void aimArm(const HandRig& rig, Pose& pose, const glm::vec3& armDir, const glm::vec3& upperArmDir);

void skin(const HandRig& rig, const Pose& pose, const std::vector<Vertex>& rest,
          std::vector<Vertex>& out, size_t outOffset);

// Handle geometry measured on a tool whose handle runs along +Y. Uses wantedY when there is
// something to hold there, otherwise the nearest spot a hand fits around.
bool measureHandle(const std::vector<Vertex>& vertices, float wantedY, Handle& out);

} // namespace handrig
