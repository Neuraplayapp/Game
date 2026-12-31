// Step 11 — Rigged glTF models (animals + MakeHuman characters): skeleton,
// animation clip evaluation, procedural humanoid cycles and CPU skinning.
#pragma once

#include "scene.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cstdint>
#include <string>
#include <vector>

struct RigInfluence {
    uint16_t joint[4] = {0, 0, 0, 0};
    float weight[4] = {0.0f, 0.0f, 0.0f, 0.0f};
};

struct RigClipChannel {
    int joint = 0;
    int path = 0;          // 0 = translation, 1 = rotation (quat xyzw), 2 = scale
    int interpolation = 0; // 0 = linear, 1 = step
    std::vector<float> times;
    std::vector<glm::vec4> values; // translation xyz, rotation xyzw, scale xyz
};

struct RigClip {
    std::string name;
    float duration = 0.0f;
    std::vector<RigClipChannel> channels;
};

struct RigPoseWeights {
    float idle = 1.0f;
    float walk = 0.0f;
    float run = 0.0f;
    float talk = 0.0f;
    float climb = 0.0f;
    float ride = 0.0f; // seated astride a mount: hips flexed/abducted, knees bent
};

struct RiggedModel {
    std::vector<std::string> jointNames;
    std::vector<int> parent;         // joint index, -1 for root
    std::vector<glm::mat4> restLocal;
    std::vector<glm::mat4> inverseBind;
    std::vector<glm::mat4> restGlobal; // bind-space global transforms (model space)
    std::vector<glm::vec3> restT;
    std::vector<glm::quat> restR;
    std::vector<glm::vec3> restS;
    std::vector<int> evalOrder;      // parents before children
    std::vector<RigInfluence> influences; // parallel to the bind mesh vertices
    std::vector<RigClip> clips;
    bool hasRig = false;
    bool proceduralHumanoid = false;
    glm::vec3 centerOffset{0.0f}; // recentering shift applied to the bind mesh
    int idleClip = -1;
    int walkClip = -1;
    int runClip = -1;
    int eatClip = -1;

    int findClip(const std::string& name) const;
    void finalize();
};

// Evaluate the blended skeleton into skinning matrices in the recentred model
// space (bind vertices are already shifted by -centerOffset).
void rigEvaluatePose(const RiggedModel& model, int clipIndex, float clipTime,
                     const RigPoseWeights& weights, float walkPhase,
                     std::vector<glm::mat4>& outSkinMatrices);

// Crossfade two poses (component lerp of skinning matrices).
void rigBlendSkinMatrices(const std::vector<glm::mat4>& a,
                          const std::vector<glm::mat4>& b, float t,
                          std::vector<glm::mat4>& out);

// Crossfade two poses in joint-LOCAL space. Bone lengths stay constant; blending skinning
// matrices per joint (above) moves every joint independently and shrinks bent limbs.
void rigBlendPoses(const RiggedModel& model, const std::vector<glm::mat4>& a,
                   const std::vector<glm::mat4>& b, float t, std::vector<glm::mat4>& out);

// CPU skinning of the bind mesh through blended joint matrices.
void rigSkinVertices(const RiggedModel& model, const std::vector<Vertex>& bindVertices,
                     const std::vector<glm::mat4>& skinMatrices,
                     std::vector<Vertex>& out);

// External animation clip library (retargeted Mixamo/pack clips on the
// MakeHuman game_engine skeleton, stored in anim_library.glb).
struct RigClipLibrary {
    std::vector<std::string> jointNames;
    std::vector<glm::quat> restRot; // rest local rotation per joint (xyzw in glTF, glm quat here)
    std::vector<uint8_t> restRotValid;
    std::vector<RigClip> clips;
};
bool loadRigClipLibrary(const std::string& path, RigClipLibrary& out, std::string& error);
// Appends clips mapped by joint name into the rig and re-finalizes it.
void rigAppendClipLibrary(RiggedModel& rig, const RigClipLibrary& lib);
// Scales one joint's rotation swing (angle from the rest local rotation) across
// every key of a clip, so a retargeted walk can take longer strides without
// touching other clips or other joints. factor > 1 amplifies the swing.
void rigScaleClipJointSwing(RiggedModel& rig, int clipIndex, const char* jointName, float factor);
// Visual model-space transform of a joint derived from skinning matrices
// (T(-c) * world_j * T(c)); used to attach weapons to hands.
glm::mat4 rigBoneModelMatrix(const RiggedModel& model, const std::vector<glm::mat4>& skinMatrices,
                             int jointIndex);
int rigFindJoint(const RiggedModel& model, const char* name);

// Named attachment sockets (bone + local frame + default grip offset). Every
// tool, weapon, shield and seat attaches through this single transform so no
// caller builds its own hold matrix or reuses a rest-pose frame.
struct RigSocket {
    int joint = -1;
    glm::mat4 local{1.0f};
    glm::vec3 gripOffset{0.0f};
    bool valid() const { return joint >= 0; }
};
bool rigFindSocket(const RiggedModel& model, const std::string& name, RigSocket& out);
glm::mat4 rigSocketWorld(const RiggedModel& model,
                         const std::vector<glm::mat4>& skinMatrices,
                         const glm::mat4& bodyTransform, const RigSocket& socket,
                         const glm::vec3& extraGrip = glm::vec3(0.0f));
