// First-person arms and hands: camera-space procedural viewmodel animation.
//
// Axis contract (see .rules DIRECTIONALITY AND GROUNDING):
//   World:  right-handed, +Y up, +Z character forward.
//   Camera: viewmodel local space, +X right, +Y up, +Z toward the viewer
//           (so the view direction is -Z, matching the existing camBasis in
//           src/main.cpp: columns right, up, -forward).
//   Tool:   local +Y runs along the handle toward the head, +X spans the head,
//           +Z is the blade/strike face; right-hand grip at the origin.
//   Hands:  each hand socket aims its local +Z along the camera view direction
//           at rest; the test asserts dot(aim, view) >= cos(1 degree).
#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <string>
#include <vector>

namespace fph {

inline constexpr float kPi = 3.14159265358979323846f;
inline constexpr float kDegToRad = kPi / 180.0f;
inline constexpr float kRadToDeg = 180.0f / kPi;

// One tool framing + swing profile. Values mirror the inline table in
// src/main.cpp (viewmodel matrix block) and the grip Y positions in
// src/meshlet.cpp setupViewmodelMesh so integration is a straight swap.
struct ToolSpec {
    std::string key = "pickaxe";
    float viewScale = 0.75f;
    glm::vec3 anchor{0.24f, -0.15f, -0.56f};
    glm::vec3 handleDir{-0.40f, 0.70f, -0.56f};
    float rollDeg = 0.0f;
    float rightGripY = -0.187f;
    float leftGripY = 0.173f;
    bool twoHanded = true;
    // From the handle towards the right wrist, seen from the camera; zero = where the arm comes
    // from. A handle that points along the arm needs it: the arm alone does not say which way
    // round the hand goes.
    glm::vec3 wristFrom{0.0f};

    // Swing phase fractions of the swing duration.
    float windupFrac = 0.22f;
    float strikeFrac = 0.42f;
    float holdFrac = 0.56f;

    // Key poses: wind-up, strike impact, settle hold.
    float windTilt = 40.0f;
    float windYaw = -6.0f;
    float windRoll = 6.0f;
    float windPush = -0.05f;
    float windDrop = -0.11f;

    float strikeTilt = -44.0f;
    float strikeYaw = 6.0f;
    float strikeRoll = -4.0f;
    float strikePush = 0.16f;
    float strikeDrop = -0.02f;

    float holdTilt = -46.0f;
    float holdYaw = 6.0f;
    float holdRoll = -4.0f;
    float holdPush = 0.15f;
    float holdDrop = -0.01f;

    float durationSec = 0.55f;
    float holdBobDeg = 6.0f;
};

// Unknown keys fall back to the pickaxe framing.
const ToolSpec& toolSpec(const std::string& key);
const std::vector<ToolSpec>& allToolSpecs();
// A direction seen from the camera in the resting tool's own frame.
glm::vec3 toToolLocal(const ToolSpec& spec, const glm::vec3& camera);

struct SwingSample {
    float tiltDeg = 0.0f;
    float yawDeg = 0.0f;
    float rollDeg = 0.0f;
    float push = 0.0f;      // camera -Z shift, positive = away from viewer
    float drop = 0.0f;      // downward shift
    float progress = 0.0f;  // 0..1 (clamped)
    float impact = 0.0f;    // 0..1 bell around the strike instant
};

// timeSeconds < 0 or >= duration returns the rest pose (all zeros).
SwingSample evaluateSwing(const ToolSpec& spec, float timeSeconds, float durationSeconds);

// Tool basis columns: +X spans the head, +Y along the handle, +Z strike face,
// with the per-tool roll applied about local +Y.
glm::mat3 toolBasisFromSpec(const ToolSpec& spec);

// Rest tool-local -> camera transform (no bob/sway/swing).
glm::mat4 restToolMatrix(const ToolSpec& spec);

struct ArmIK {
    glm::vec3 elbow{0.0f};
    glm::vec3 wrist{0.0f};
    float upperLen = 0.0f;
    float lowerLen = 0.0f;
    float reachError = 0.0f; // >0 when the target was outside reach
    bool reached = false;
};

// Analytic two-bone IK. Bone lengths are always preserved exactly; when the
// target is beyond upperLen + lowerLen the wrist clamps to full extension.
ArmIK solveTwoBoneIK(const glm::vec3& shoulder, const glm::vec3& wristTarget,
                     const glm::vec3& poleHint, float upperLen, float lowerLen);

struct HandInput {
    float dt = 0.016f;
    std::string toolKey = "pickaxe";
    float walk = 0.0f;          // 0..1 walk blend
    float run = 0.0f;           // 0..1 run blend
    float lookYawRate = 0.0f;   // rad/s, positive = view turning right
    float lookPitchRate = 0.0f; // rad/s, positive = view pitching up
    float verticalVelocity = 0.0f;
    float dodgeTuck = 0.0f;     // 0..1 dodge tuck
    float swingTime = -1.0f;    // seconds since swing start, <0 = no swing
    float swingDuration = 0.55f;
    int swingVariant = 0;       // alternates direction so repeated swings differ
    bool guard = false;         // blocking: weapon across the body
    float landingImpulse = 0.0f; // 0..1 impulse on the land frame
    float reach = 0.0f;          // 0..1 the left hand goes out to something
    glm::vec3 reachAt{0.0f, -0.10f, -0.55f}; // camera space
    float crouch = 0.0f;         // 0..1, the hands come closer and lower
    float bend = 0.0f;           // 0..1 picking something up
};

struct HandFrame {
    glm::mat4 toolLocal{1.0f};      // camera-space tool matrix
    glm::mat4 rightHandLocal{1.0f}; // tool-local hand sockets
    glm::mat4 leftHandLocal{1.0f};
    glm::vec3 rightGripLocal{0.0f};
    glm::vec3 leftGripLocal{0.0f};
    glm::vec3 rightArmDirLocal{0.0f, -1.0f, 0.0f}; // wrist -> elbow, tool local
    glm::vec3 leftArmDirLocal{0.0f, -1.0f, 0.0f};
    glm::vec3 rightUpperDirLocal{0.0f, -1.0f, 0.0f}; // elbow -> shoulder, tool local
    glm::vec3 leftUpperDirLocal{0.0f, -1.0f, 0.0f};
    glm::vec3 rightShoulderCam{0.0f};
    glm::vec3 leftShoulderCam{0.0f};
    glm::vec3 rightWristCam{0.0f};
    glm::vec3 leftWristCam{0.0f};
    glm::vec3 rightElbowCam{0.0f};
    glm::vec3 leftElbowCam{0.0f};
    float rightCurl = 1.0f; // 0 open .. 1 closed grip
    float leftCurl = 0.0f;
    // The left hand away from the handle: tool-local matrix to lay over it, and how open it is.
    float leftFree = 0.0f;
    glm::mat4 leftFreeLocal{1.0f};
    float aimDot = 1.0f;    // dot(right hand aim axis, camera view direction)
    float swingProgress = 0.0f;
    bool twoHanded = true;
};

// Stateful animator: bob phase, look sway smoothing and landing spring.
class HandAnimator {
public:
    void reset();
    HandFrame update(const HandInput& in);

private:
    float walkEase_ = 0.0f;
    float runEase_ = 0.0f;
    float bobPhase_ = 0.0f;
    float swayX_ = 0.0f;
    float swayY_ = 0.0f;
    float landingOffset_ = 0.0f;
    float landingVel_ = 0.0f;
    float time_ = 0.0f;
    float guard_ = 0.0f;
    float crouch_ = 0.0f;
};

// Camera world matrix: translate(camera position) * [right up -forward] * toolLocal.
glm::mat4 viewmodelWorldMatrix(const glm::vec3& camPos, const glm::vec3& camRight,
                               const glm::vec3& camUp, const glm::vec3& camForward,
                               const glm::mat4& toolLocal);

} // namespace fph
