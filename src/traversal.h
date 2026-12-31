// L8 — hands lighting, animation grounding, doors, ladders and horse traversal.
// Headless state machines plus small helpers used by main.cpp and meshlet.cpp.
#pragma once

#include "rigged_model.h"
#include "scene.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace traversal {

inline constexpr float kPi = 3.14159265358979323846f;

// ------------------------------------------------------------------ interaction
struct Interactable {
    enum class Kind { None, Door, Ladder, Horse };
    Kind kind = Kind::None;
    int body = -1;
    glm::vec3 position{0.0f};
    float range = 2.6f;
    float maxAngleDeg = 55.0f;
};

Interactable chooseInteraction(const glm::vec3& playerPos, const glm::vec3& forward,
                               const std::vector<Interactable>& candidates);
const char* interactKindName(Interactable::Kind kind);

// ------------------------------------------------------------------ doors
struct DoorState {
    glm::mat4 closedTransform{1.0f};
    glm::vec3 hingeLocal{-0.5f, 0.0f, 0.0f};
    float openAngle = 1.65f; // about 95 degrees
    int openSign = 1;
    float angle = 0.0f;
    float targetAngle = 0.0f;
    float angularSpeed = 2.8f;
    bool locked = false;
    bool supported = true;
    bool falling = false;
    float fallAngle = 0.0f;
    float fallVel = 0.0f;
    float fallDrop = 0.0f;
    int toggleCount = 0;
};

bool toggleDoor(DoorState& door);
void updateDoor(DoorState& door, float dt);
void breakDoorSupport(DoorState& door);
glm::mat4 doorTransform(const DoorState& door);
float doorOpenFraction(const DoorState& door);

// ------------------------------------------------------------------ ladders
struct LadderState {
    glm::vec3 base{0.0f}; // bottom centre in world space
    float yaw = 0.0f;     // wall-facing yaw; normal points out toward the player
    float height = 3.2f;
    float width = 0.55f;
    float standOff = 0.28f;
    bool supported = true;
    bool falling = false;
    float fallAngle = 0.0f;
    float fallVel = 0.0f;

    glm::vec3 normal() const;
    glm::vec3 right() const;
    glm::vec3 climbPoint(float h, float sideOffset = 0.0f) const;
    glm::vec3 topPoint() const;
};

glm::mat4 ladderTransform(const LadderState& ladder, const glm::mat4& closed);
void breakLadderSupport(LadderState& ladder);
void updateLadder(LadderState& ladder, float dt);

// L6b climbing rope: same climb state machine as a ladder, narrower and taller.
struct RopeState {
    float height = 4.5f;
    float width = 0.12f;
    float standOff = 0.18f;
    float climbReach = 0.10f;
};
RopeState defaultRopeState();

// L6b banner cloth wind sway: CPU mirror of the cloth displacement applied in
// shaders/visibility.vert.glsl for the cloth material (local-space vertex
// position relative to the banner mesh origin, live wind direction/speed and
// time). The banner mesh is authored centred: cloth hangs from y = 1.17 down
// 1.55 m to y = -0.38.
constexpr float kBannerTopY = 1.17f;
constexpr float kBannerClothHeight = 1.55f;
glm::vec3 clothSwayOffset(const glm::vec2& windDir, float windSpeed, float time,
                          float localX, float localY);

struct ClimbState {
    bool active = false;
    bool mantling = false;
    bool supported = true;
    float height = 0.0f;
    float sideOffset = 0.0f;
    float speed = 2.1f;
    float mantleTime = 0.0f;
    float mantleDuration = 0.35f;
    glm::vec3 mantleStart{0.0f};
    glm::vec3 mantleTarget{0.0f};
    float yaw = 0.0f;
    int mantleCount = 0;
};

struct ClimbStep {
    bool climbing = false;
    bool mantling = false;
    bool mantled = false;
    bool supportBroken = false;
    glm::vec3 footPos{0.0f};
    float yaw = 0.0f;
    float height = 0.0f;
};

void startClimb(ClimbState& climb, const LadderState& ladder);
ClimbStep updateClimb(ClimbState& climb, const LadderState& ladder, float dt,
                      float verticalInput, float forwardInput, float sideInput,
                      const glm::vec3& mantleTarget);

// ------------------------------------------------------------------ horse
struct HorseRideState {
    glm::vec3 pos{0.0f};
    float yaw = 0.0f;
    float speed = 0.0f;
    float verticalVel = 0.0f;
    float airHeight = 0.0f;
    bool grounded = true;
    float pitch = 0.0f;
    float slope = 0.0f;
    int jumpCount = 0;
    int landCount = 0;
    float landImpact = 0.0f;

    glm::vec3 forward() const;
};

void updateHorseRide(HorseRideState& horse, float dt, float throttle, float steer, bool gallop,
                     bool jumpPressed, float groundYAtPos, float groundYAhead,
                     float groundYBehind, float gravity = 9.81f, float jumpSpeed = 5.4f);

struct DismountCandidate {
    glm::vec3 pos{0.0f};
    bool blocked = false;
};

struct DismountResult {
    bool ok = false;
    glm::vec3 spot{0.0f};
    int candidate = -1;
    int tried = 0;
};

DismountResult chooseDismountSpot(const std::vector<DismountCandidate>& candidates);

// ------------------------------------------------------------------ hands lighting
struct HandLight {
    glm::vec3 sunDir{0.0f, 1.0f, 0.0f};
    glm::vec3 sunColor{1.0f, 1.0f, 1.0f};
    float sunIntensity = 1.0f;
    glm::vec3 skyAmbient{0.24f, 0.26f, 0.30f};
    bool shadowed = false;
};

HandLight computeHandLight(const glm::vec3& sunDir, const glm::vec3& sunColor, float sunIntensity,
                           const glm::vec3& skyAmbient, bool shadowed);
glm::vec3 shadeHandSurface(const glm::vec3& albedo, const glm::vec3& normal,
                           const glm::vec3& viewDir, float roughness, float metallic,
                           const HandLight& light);
float luminance(const glm::vec3& c);

// ------------------------------------------------------------------ animation
struct FootPlacementResult {
    float rootDeltaY = 0.0f;
    float leftDeltaY = 0.0f;
    float rightDeltaY = 0.0f;
    float leftResidual = 0.0f;
    float rightResidual = 0.0f;
};

FootPlacementResult computeFootPlacement(float footWorldYL, float footWorldYR,
                                         float groundYL, float groundYR,
                                         float maxRootAdjust = 0.30f,
                                         float maxFootAdjust = 0.35f);

float clipPlaybackRate(float speed, float clipDuration, float strideMeters,
                       float minRate = 0.25f, float maxRate = 2.5f);

struct FootSlideTracker {
    bool hasPrev = false;
    glm::vec3 prevL{0.0f};
    glm::vec3 prevR{0.0f};
    bool plantedL = false;
    bool plantedR = false;
    float maxSlide = 0.0f;
    float observe(const glm::vec3& footL, const glm::vec3& footR,
                  float groundYL, float groundYR, float plantTolerance = 0.08f);
};

// Foot-lock IK: while a foot is near its ground plane, keep its world XZ
// anchored at the contact point so stance feet do not slide.
struct FootPlantLock {
    bool planted = false;
    glm::vec3 plant{0.0f};
    struct Result {
        glm::vec3 delta{0.0f};
        float rawSlide = 0.0f;
        float residual = 0.0f;
        bool planted = false;
    };
    void reset();
    Result update(const glm::vec3& foot, float groundY, float soleLift,
                  float plantTolerance = 0.12f, float maxLock = 0.22f);
};

struct LookAtAngles {
    float yaw = 0.0f;
    float pitch = 0.0f;
    bool valid = false;
};

LookAtAngles computeLookAt(const glm::vec3& eye, const glm::vec3& target, float bodyYaw,
                           float maxYawDeg = 60.0f, float maxPitchDeg = 35.0f);

const std::vector<const char*>& masterJointNames();
std::vector<std::string> missingMasterJoints(const std::vector<std::string>& names);
bool matchesMasterSkeleton(const std::vector<std::string>& names);

enum class BodyRegion : uint32_t {
    Other = 0,
    Head = 1u << 0,
    Torso = 1u << 1,
    Arms = 1u << 2,
    Hands = 1u << 3,
    Legs = 1u << 4,
    Feet = 1u << 5,
};

struct BodyMask {
    uint32_t hiddenRegions = 0;
    bool hides(BodyRegion region) const {
        return (hiddenRegions & static_cast<uint32_t>(region)) != 0u;
    }
};

BodyMask clothedBodyMask();
BodyRegion regionForJoint(const std::string& jointName);

// Skins bind vertices through skinMatrices and crushes vertices whose dominant
// bone is in a hidden region. Returns the number of hidden vertices.
int applyBodyMask(const RiggedModel& rig, const std::vector<Vertex>& bindVertices,
                  const std::vector<glm::mat4>& skinMatrices, const BodyMask& mask,
                  std::vector<Vertex>& out);

// Left-multiplies a model-space transform onto a joint and its descendants.
void applyJointModelDelta(const RiggedModel& rig, std::vector<glm::mat4>& skinMatrices,
                          int jointIndex, const glm::mat4& delta);

// Moves a foot by `delta` (model space) by bending hip and knee (two-bone IK), keeping
// thigh and shin length and the foot's own orientation. Falls back to a plain joint offset
// when the rig has no thigh_*/calf_* chain above the foot.
void applyFootIk(const RiggedModel& rig, std::vector<glm::mat4>& skinMatrices,
                 int footJoint, const glm::vec3& delta);

// Model-space position of a joint origin from the current skinning matrices.
glm::vec3 rigJointModelPosition(const RiggedModel& rig,
                                const std::vector<glm::mat4>& skinMatrices, int jointIndex);

} // namespace traversal
