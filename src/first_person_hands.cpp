#include "first_person_hands.h"

#include <algorithm>
#include <cmath>

namespace fph {
namespace {

float clamp01(float v) { return std::clamp(v, 0.0f, 1.0f); }

float smooth01(float t) {
    t = clamp01(t);
    return t * t * (3.0f - 2.0f * t);
}

float bell(float x, float sigma) {
    const float q = x / std::max(sigma, 1e-6f);
    return std::exp(-q * q);
}

glm::vec3 safeNorm(const glm::vec3& v, const glm::vec3& fallback) {
    const float l = glm::length(v);
    return l > 1e-7f ? v / l : fallback;
}

std::vector<ToolSpec> buildToolSpecs() {
    std::vector<ToolSpec> specs;

    ToolSpec pick;
    pick.key = "pickaxe";
    specs.push_back(pick);

    ToolSpec spade;
    spade.key = "spade";
    spade.viewScale = 0.62f;
    spade.anchor = glm::vec3(0.225f, 0.095f, -0.46f);
    spade.handleDir = glm::vec3(-0.03f, 0.63f, 0.78f);
    spade.rollDeg = 12.0f;
    spade.rightGripY = 0.520f;
    spade.leftGripY = 0.060f;
    spade.twoHanded = true;
    spade.windupFrac = 0.24f;
    spade.strikeFrac = 0.46f;
    spade.holdFrac = 0.60f;
    spade.windTilt = 36.0f;
    spade.windYaw = -8.0f;
    spade.windRoll = 5.0f;
    spade.windPush = -0.06f;
    spade.windDrop = -0.05f;
    spade.strikeTilt = -58.0f;
    spade.strikeYaw = 4.0f;
    spade.strikeRoll = -6.0f;
    spade.strikePush = 0.20f;
    spade.strikeDrop = 0.15f;
    spade.holdTilt = -58.0f;
    spade.holdYaw = 4.0f;
    spade.holdRoll = -6.0f;
    spade.holdPush = 0.19f;
    spade.holdDrop = 0.14f;
    spade.durationSec = 0.62f;
    spade.holdBobDeg = 4.0f;
    specs.push_back(spade);

    ToolSpec axe;
    axe.key = "axe";
    axe.viewScale = 0.84f;
    axe.anchor = glm::vec3(0.255f, -0.085f, -0.53f);
    axe.handleDir = glm::vec3(-0.44f, 0.72f, -0.53f);
    axe.rollDeg = 90.0f;
    axe.rightGripY = -0.123f;
    axe.leftGripY = 0.173f;
    axe.twoHanded = false;
    axe.windupFrac = 0.22f;
    axe.strikeFrac = 0.40f;
    axe.holdFrac = 0.54f;
    axe.windTilt = 42.0f;
    axe.windYaw = -10.0f;
    axe.windRoll = 8.0f;
    axe.windPush = -0.06f;
    axe.windDrop = -0.12f;
    axe.strikeTilt = -50.00f;
    axe.strikeYaw = 8.0f;
    axe.strikeRoll = -6.0f;
    axe.strikePush = 0.25f;
    axe.strikeDrop = -0.01f;
    axe.holdTilt = -52.00f;
    axe.holdYaw = 8.0f;
    axe.holdRoll = -6.0f;
    axe.holdPush = 0.23f;
    axe.holdDrop = 0.00f;
    axe.durationSec = 0.50f;
    axe.holdBobDeg = 5.0f;
    specs.push_back(axe);

    ToolSpec hammer;
    hammer.key = "hammer";
    hammer.viewScale = 0.78f;
    hammer.anchor = glm::vec3(0.255f, -0.085f, -0.53f);
    hammer.handleDir = glm::vec3(-0.44f, 0.72f, -0.53f);
    hammer.rollDeg = 0.0f;
    hammer.rightGripY = -0.050f;
    hammer.leftGripY = 0.173f;
    hammer.twoHanded = false;
    hammer.windupFrac = 0.24f;
    hammer.strikeFrac = 0.44f;
    hammer.holdFrac = 0.58f;
    hammer.windTilt = 38.0f;
    hammer.windYaw = -8.0f;
    hammer.windRoll = 6.0f;
    hammer.windPush = -0.05f;
    hammer.windDrop = -0.12f;
    hammer.strikeTilt = -48.00f;
    hammer.strikeYaw = 6.0f;
    hammer.strikeRoll = -4.0f;
    hammer.strikePush = 0.22f;
    hammer.strikeDrop = -0.02f;
    hammer.holdTilt = -50.00f;
    hammer.holdYaw = 6.0f;
    hammer.holdRoll = -4.0f;
    hammer.holdPush = 0.21f;
    hammer.holdDrop = -0.01f;
    hammer.durationSec = 0.60f;
    hammer.holdBobDeg = 6.0f;
    specs.push_back(hammer);

    ToolSpec sword;
    sword.key = "sword";
    sword.viewScale = 0.60f;
    sword.anchor = glm::vec3(0.285f, -0.135f, -0.60f);
    sword.handleDir = glm::vec3(-0.20f, 0.86f, -0.47f);
    sword.rollDeg = 34.0f; // the edge leads, the flat still catches the light
    sword.rightGripY = 0.146f;
    sword.leftGripY = 0.076f;
    sword.twoHanded = false; // the left hand has the shield, the door, the lamp
    sword.wristFrom = glm::vec3(0.62f, -0.10f, 0.78f);
    sword.windupFrac = 0.20f;
    sword.strikeFrac = 0.36f;
    sword.holdFrac = 0.50f;
    sword.windTilt = 26.0f;
    sword.windYaw = -14.0f;
    sword.windRoll = 8.0f;
    sword.windPush = -0.04f;
    sword.windDrop = -0.03f;
    sword.strikeTilt = -58.0f;
    sword.strikeYaw = 18.0f;
    sword.strikeRoll = -14.0f;
    sword.strikePush = 0.20f;
    sword.strikeDrop = 0.06f;
    sword.holdTilt = -58.0f;
    sword.holdYaw = 18.0f;
    sword.holdRoll = -14.0f;
    sword.holdPush = 0.18f;
    sword.holdDrop = 0.05f;
    sword.durationSec = 0.46f;
    sword.holdBobDeg = 3.0f;
    specs.push_back(sword);

    ToolSpec bucket;
    bucket.key = "bucket";
    bucket.viewScale = 0.70f;
    bucket.anchor = glm::vec3(0.30f, -0.20f, -0.55f);
    bucket.handleDir = glm::vec3(-0.05f, 0.99f, -0.08f);
    bucket.rightGripY = 0.0f;
    bucket.leftGripY = 0.30f;
    bucket.twoHanded = false;
    bucket.windTilt = -14.0f;
    bucket.windYaw = 0.0f;
    bucket.strikeTilt = 62.0f; // tips forward and pours
    bucket.strikeYaw = 0.0f;
    bucket.strikePush = 0.10f;
    bucket.holdTilt = 60.0f;
    bucket.holdYaw = 0.0f;
    bucket.holdPush = 0.10f;
    bucket.durationSec = 0.90f;
    bucket.holdBobDeg = 3.0f;
    specs.push_back(bucket);

    return specs;
}

} // namespace

const std::vector<ToolSpec>& allToolSpecs() {
    static const std::vector<ToolSpec> specs = buildToolSpecs();
    return specs;
}

const ToolSpec& toolSpec(const std::string& key) {
    const std::vector<ToolSpec>& specs = allToolSpecs();
    for (const ToolSpec& s : specs) {
        if (s.key == key) return s;
    }
    return specs.front();
}

glm::mat3 toolBasisFromSpec(const ToolSpec& spec) {
    const glm::vec3 hd = safeNorm(spec.handleDir, glm::vec3(0.0f, 1.0f, 0.0f));
    glm::vec3 tx = glm::vec3(1.0f, 0.0f, 0.0f) - hd * hd.x;
    if (glm::dot(tx, tx) < 1e-5f) tx = glm::vec3(0.0f, 0.0f, 1.0f) - hd * hd.z;
    tx = safeNorm(tx, glm::vec3(1.0f, 0.0f, 0.0f));
    const glm::vec3 tz = safeNorm(glm::cross(tx, hd), glm::vec3(0.0f, 0.0f, 1.0f));
    const glm::mat3 basis(tx, hd, tz);
    const glm::mat4 roll = glm::rotate(glm::mat4(1.0f), spec.rollDeg * kDegToRad,
        glm::vec3(0.0f, 1.0f, 0.0f));
    return basis * glm::mat3(roll);
}

glm::vec3 toToolLocal(const ToolSpec& spec, const glm::vec3& camera) {
    return glm::transpose(toolBasisFromSpec(spec)) * camera;
}

glm::mat4 restToolMatrix(const ToolSpec& spec) {
    return glm::translate(glm::mat4(1.0f), spec.anchor) *
        glm::mat4(toolBasisFromSpec(spec)) *
        glm::scale(glm::mat4(1.0f), glm::vec3(spec.viewScale));
}

SwingSample evaluateSwing(const ToolSpec& spec, float timeSeconds, float durationSeconds) {
    SwingSample out;
    const float dur = std::max(durationSeconds, 0.05f);
    if (!(timeSeconds >= 0.0f)) return out;
    const float t = clamp01(timeSeconds / dur);
    out.progress = t;
    const float wind = std::clamp(spec.windupFrac, 0.04f, 0.75f);
    const float hit = std::clamp(spec.strikeFrac, wind + 0.05f, 0.92f);
    const float hold = std::clamp(spec.holdFrac, hit + 0.02f, 0.98f);
    out.impact = clamp01(bell(timeSeconds - dur * hit, dur * 0.055f));

    if (t < wind) {
        const float u = t / wind;
        const float e = 1.0f - (1.0f - u) * (1.0f - u);
        out.tiltDeg = spec.windTilt * e;
        out.yawDeg = spec.windYaw * e;
        out.rollDeg = spec.windRoll * e;
        out.push = spec.windPush * e;
        out.drop = spec.windDrop * e;
    } else if (t < hit) {
        const float u = (t - wind) / (hit - wind);
        const float e = smooth01(u);
        out.tiltDeg = spec.windTilt + (spec.strikeTilt - spec.windTilt) * e;
        out.yawDeg = spec.windYaw + (spec.strikeYaw - spec.windYaw) * e;
        out.rollDeg = spec.windRoll + (spec.strikeRoll - spec.windRoll) * e;
        out.push = spec.windPush + (spec.strikePush - spec.windPush) * e;
        out.drop = spec.windDrop + (spec.strikeDrop - spec.windDrop) * e;
    } else if (t < hold) {
        const float u = (t - hit) / (hold - hit);
        const float e = smooth01(u);
        out.tiltDeg = spec.strikeTilt + (spec.holdTilt - spec.strikeTilt) * e +
            spec.holdBobDeg * std::sin(u * kPi);
        out.yawDeg = spec.strikeYaw + (spec.holdYaw - spec.strikeYaw) * e;
        out.rollDeg = spec.strikeRoll + (spec.holdRoll - spec.strikeRoll) * e;
        out.push = spec.strikePush + (spec.holdPush - spec.strikePush) * e;
        out.drop = spec.strikeDrop + (spec.holdDrop - spec.strikeDrop) * e;
    } else {
        const float u = clamp01((t - hold) / (1.0f - hold));
        const float e = 1.0f - (1.0f - u) * (1.0f - u);
        out.tiltDeg = spec.holdTilt * (1.0f - e);
        out.yawDeg = spec.holdYaw * (1.0f - e);
        out.rollDeg = spec.holdRoll * (1.0f - e);
        out.push = spec.holdPush * (1.0f - e);
        out.drop = spec.holdDrop * (1.0f - e);
    }
    return out;
}

ArmIK solveTwoBoneIK(const glm::vec3& shoulder, const glm::vec3& wristTarget,
                     const glm::vec3& poleHint, float upperLen, float lowerLen) {
    ArmIK out;
    out.upperLen = std::max(upperLen, 1e-4f);
    out.lowerLen = std::max(lowerLen, 1e-4f);
    const glm::vec3 delta = wristTarget - shoulder;
    const float distRaw = glm::length(delta);
    const glm::vec3 dir = safeNorm(delta, glm::vec3(0.0f, 0.0f, -1.0f));
    const float maxReach = out.upperLen + out.lowerLen;
    const float minReach = std::fabs(out.upperLen - out.lowerLen) + 1e-4f;
    const float d = std::clamp(distRaw, minReach, maxReach - 1e-4f);
    out.reached = distRaw <= maxReach + 1e-4f;
    out.reachError = std::max(0.0f, distRaw - maxReach);
    const float a = (out.upperLen * out.upperLen - out.lowerLen * out.lowerLen + d * d) /
        (2.0f * d);
    const float h = std::sqrt(std::max(0.0f, out.upperLen * out.upperLen - a * a));
    glm::vec3 pole = poleHint - dir * glm::dot(poleHint, dir);
    if (glm::dot(pole, pole) < 1e-6f) {
        pole = glm::vec3(0.0f, -1.0f, 0.0f) - dir * glm::dot(glm::vec3(0.0f, -1.0f, 0.0f), dir);
    }
    if (glm::dot(pole, pole) < 1e-6f) pole = glm::vec3(0.0f, 0.0f, 1.0f) - dir * dir.z;
    pole = safeNorm(pole, glm::vec3(0.0f, -1.0f, 0.0f));
    out.elbow = shoulder + dir * a + pole * h;
    out.wrist = shoulder + dir * d;
    return out;
}

void HandAnimator::reset() {
    bobPhase_ = 0.0f;
    swayX_ = 0.0f;
    swayY_ = 0.0f;
    landingOffset_ = 0.0f;
    landingVel_ = 0.0f;
    time_ = 0.0f;
    guard_ = 0.0f;
    crouch_ = 0.0f;
    walkEase_ = 0.0f;
    runEase_ = 0.0f;
}

HandFrame HandAnimator::update(const HandInput& in) {
    const float dt = std::clamp(in.dt, 0.0f, 0.1f);
    time_ += dt;
    const ToolSpec& spec = toolSpec(in.toolKey);
    // Eased, so breaking into a run does not snap from one rhythm to the other.
    const float ease = 1.0f - std::exp(-dt * 6.0f);
    walkEase_ += (clamp01(in.walk) - walkEase_) * ease;
    runEase_ += (clamp01(in.run) - runEase_) * ease;
    const float walk = walkEase_;
    const float run = runEase_;
    const float idle = 1.0f - std::min(1.0f, std::max(walk, run));

    bobPhase_ += dt * (2.0f * kPi) * (0.85f * walk + 1.10f * run);
    if (bobPhase_ > 2.0f * kPi * 4096.0f) bobPhase_ = std::fmod(bobPhase_, 2.0f * kPi);

    const float swayK = 1.0f - std::exp(-dt * 9.0f);
    const float targetSwayX = std::clamp(-in.lookYawRate * 0.018f, -0.035f, 0.035f);
    const float targetSwayY = std::clamp(in.lookPitchRate * 0.014f, -0.025f, 0.025f);
    swayX_ += (targetSwayX - swayX_) * swayK;
    swayY_ += (targetSwayY - swayY_) * swayK;

    if (in.landingImpulse > 0.0f) {
        landingVel_ -= std::clamp(in.landingImpulse, 0.0f, 1.5f) * 0.5f;
    }
    landingVel_ += (-140.0f * landingOffset_ - 20.0f * landingVel_) * dt;
    landingOffset_ = std::clamp(landingOffset_ + landingVel_ * dt, -0.09f, 0.04f);

    SwingSample swing;
    if (in.swingTime >= 0.0f) {
        swing = evaluateSwing(spec, in.swingTime, std::max(in.swingDuration, 0.05f));
        // Every second swing comes from the other side; tools vary a little, blades a lot.
        const float side = (in.swingVariant & 1) != 0 ? -1.0f : 1.0f;
        const float cut = spec.key == "sword" ? 1.0f : 0.25f;
        const float spread = 1.0f - std::fabs(swing.progress * 2.0f - 1.0f);
        swing.yawDeg = swing.yawDeg * side + side * 26.0f * cut * spread;
        swing.rollDeg = swing.rollDeg * side - side * 34.0f * cut * spread;
    }

    const float stepS = std::sin(bobPhase_);
    const float stepD = std::sin(bobPhase_ * 2.0f);
    const float bobX = stepS * (0.008f * walk + 0.010f * run) +
        std::sin(time_ * 0.9f) * 0.0012f * idle;
    const float bobY = 0.5f * (1.0f - std::cos(bobPhase_ * 2.0f)) * (0.008f * walk + 0.011f * run) -
        0.070f * run + std::sin(time_ * 1.3f) * 0.0015f * idle;
    const float swayTilt = -stepD * (0.45f * walk + 0.65f * run) - 18.0f * run;
    const float swayYaw = -stepS * (1.3f * walk + 2.0f * run);
    const float swayRoll = -stepS * (2.4f * walk + 4.2f * run) - 8.0f * run;
    const float swayPush = stepD * (0.004f * walk + 0.008f * run);
    const float dodgeTuck = clamp01(in.dodgeTuck);
    const float tiltDeg = swing.tiltDeg + swayTilt + 16.0f * dodgeTuck + swayY_ * 60.0f;
    const float yawDeg = swing.yawDeg + swayYaw + swayX_ * 90.0f;
    const float rollDeg = swing.rollDeg + swayRoll + 24.0f * dodgeTuck;
    guard_ += ((in.guard ? 1.0f : 0.0f) - guard_) * (1.0f - std::exp(-dt * 16.0f));
    crouch_ += (clamp01(in.crouch) - crouch_) * (1.0f - std::exp(-dt * 9.0f));
    const float bend = clamp01(in.bend);
    const float vert = std::clamp(-in.verticalVelocity * 0.004f, -0.025f, 0.025f);
    const glm::vec3 anchor = spec.anchor + glm::vec3(
        bobX + swayX_ * 0.05f,
        bobY - swing.drop - swayY_ * 0.05f + landingOffset_ + vert - dodgeTuck * 0.14f,
        -swing.push - swayPush) + glm::vec3(-0.17f, 0.05f, 0.04f) * guard_ +
        glm::vec3(0.01f, -0.028f, 0.035f) * crouch_ + glm::vec3(0.05f, -0.07f, 0.03f) * bend;

    const glm::mat3 basis = toolBasisFromSpec(spec);
    glm::mat4 toolLocal = glm::translate(glm::mat4(1.0f), anchor);
    toolLocal = glm::rotate(toolLocal, tiltDeg * kDegToRad, glm::vec3(1.0f, 0.0f, 0.0f));
    toolLocal = glm::rotate(toolLocal, yawDeg * kDegToRad, glm::vec3(0.0f, 1.0f, 0.0f));
    toolLocal = glm::rotate(toolLocal, (rollDeg + 52.0f * guard_) * kDegToRad,
        glm::vec3(0.0f, 0.0f, 1.0f));
    toolLocal = toolLocal * glm::mat4(basis) *
        glm::scale(glm::mat4(1.0f), glm::vec3(spec.viewScale));

    const glm::vec3 rightGrip(0.0f, 0.0f, 0.0f);
    const glm::vec3 leftGrip(0.0f, spec.leftGripY - spec.rightGripY, 0.0f);
    // Hand sockets are rigid tool-local transforms whose +Z aims along the
    // camera view (-Z) at rest; the tool rotation carries them during a swing.
    const glm::mat3 aimCam = glm::mat3(glm::rotate(glm::mat4(1.0f), kPi,
        glm::vec3(0.0f, 1.0f, 0.0f)));
    const glm::mat3 leftAimCam = aimCam * glm::mat3(glm::rotate(glm::mat4(1.0f), kPi,
        glm::vec3(0.0f, 0.0f, 1.0f)));
    const glm::mat3 rtT = glm::transpose(basis);
    const glm::mat4 rightHandLocal = glm::translate(glm::mat4(1.0f), rightGrip) *
        glm::mat4(rtT * aimCam);
    const glm::mat4 leftHandLocal = glm::translate(glm::mat4(1.0f), leftGrip) *
        glm::mat4(rtT * leftAimCam);

    const glm::vec3 rightWristCam = glm::vec3(toolLocal * glm::vec4(rightGrip, 1.0f));
    const glm::vec3 leftWristCam = glm::vec3(toolLocal * glm::vec4(leftGrip, 1.0f));
    // Shoulders sit below and behind the eye; the arms never move with the tool alone.
    const glm::vec3 rightShoulder(0.27f, -0.44f, 0.12f);
    const glm::vec3 leftShoulder(-0.21f, -0.46f, 0.12f);
    const ArmIK ikR = solveTwoBoneIK(rightShoulder, rightWristCam,
        glm::vec3(0.60f, -0.80f, 0.05f), 0.32f, 0.33f);
    const ArmIK ikL = solveTwoBoneIK(leftShoulder, leftWristCam,
        glm::vec3(-0.60f, -0.80f, 0.05f), 0.32f, 0.33f);

    const glm::mat3 toolRot = glm::mat3(toolLocal);
    const glm::mat3 toolRotInv = glm::transpose(toolRot);
    const float impact = clamp01(swing.impact);

    HandFrame out;
    out.toolLocal = toolLocal;
    out.rightHandLocal = rightHandLocal;
    out.leftHandLocal = leftHandLocal;
    out.rightGripLocal = rightGrip;
    out.leftGripLocal = leftGrip;
    out.rightArmDirLocal = safeNorm(toolRotInv * (ikR.elbow - ikR.wrist),
        glm::vec3(0.55f, -0.78f, 0.30f));
    out.leftArmDirLocal = safeNorm(toolRotInv * (ikL.elbow - ikL.wrist),
        glm::vec3(-0.55f, -0.78f, 0.30f));
    out.rightUpperDirLocal = safeNorm(toolRotInv * (rightShoulder - ikR.elbow),
        out.rightArmDirLocal);
    out.leftUpperDirLocal = safeNorm(toolRotInv * (leftShoulder - ikL.elbow),
        out.leftArmDirLocal);
    // The left hand lets go to open a door or pick something up. With a one-handed tool it
    // waits out of sight and comes up for it.
    const float reach = clamp01(in.reach);
    if (reach > 0.001f || !spec.twoHanded) {
        const float s = smooth01(reach);
        const glm::vec3 from = spec.twoHanded ? leftWristCam : glm::vec3(-0.30f, -0.72f, -0.12f);
        // As far as the arm goes, along a small arc.
        glm::vec3 to = in.reachAt;
        const glm::vec3 d = to - leftShoulder;
        if (glm::length(d) > 0.62f) to = leftShoulder + d * (0.62f / glm::length(d));
        const glm::vec3 at = glm::mix(from, to, s) + glm::vec3(-0.05f, 0.03f, 0.0f) * std::sin(s * kPi);
        // Upright around whatever it takes hold of; the hand was solved for a handle along +Y.
        const glm::mat3 upright = glm::mat3(glm::rotate(glm::mat4(1.0f), -0.35f, glm::vec3(0.0f, 0.0f, 1.0f))) *
            glm::mat3(glm::rotate(glm::mat4(1.0f), 0.25f, glm::vec3(0.0f, 1.0f, 0.0f)));
        const glm::quat q0 = glm::normalize(glm::quat_cast(basis));
        const glm::quat q1 = glm::normalize(glm::quat_cast(upright));
        const glm::mat3 r = glm::mat3_cast(glm::slerp(q0, q1, spec.twoHanded ? s : 1.0f));
        const glm::mat4 cam = glm::translate(glm::mat4(1.0f), at) * glm::mat4(r) *
            glm::scale(glm::mat4(1.0f), glm::vec3(spec.viewScale)) *
            glm::translate(glm::mat4(1.0f), -leftGrip);
        out.leftFree = spec.twoHanded ? s : 1.0f;
        out.leftFreeLocal = glm::inverse(toolLocal) * cam;
        const ArmIK ik = solveTwoBoneIK(leftShoulder, at, glm::vec3(-0.60f, -0.80f, 0.05f), 0.32f, 0.33f);
        out.leftArmDirLocal = safeNorm(glm::transpose(r) * (ik.elbow - ik.wrist), glm::vec3(-0.55f, -0.78f, 0.30f));
        out.leftUpperDirLocal = safeNorm(glm::transpose(r) * (leftShoulder - ik.elbow), out.leftArmDirLocal);
        out.leftWristCam = ik.wrist;
        out.leftElbowCam = ik.elbow;
    }
    out.rightShoulderCam = rightShoulder;
    out.leftShoulderCam = leftShoulder;
    out.rightWristCam = ikR.wrist;
    out.leftWristCam = ikL.wrist;
    out.rightElbowCam = ikR.elbow;
    out.leftElbowCam = ikL.elbow;
    out.rightCurl = clamp01(0.86f + 0.14f * impact);
    out.leftCurl = spec.twoHanded
        ? clamp01(0.86f + 0.14f * impact)
        : clamp01(0.08f + 0.05f * std::sin(time_ * 1.4f));
    const glm::vec3 aimAxis = glm::mat3(toolLocal) * glm::mat3(rightHandLocal) *
        glm::vec3(0.0f, 0.0f, 1.0f);
    out.aimDot = glm::clamp(glm::dot(safeNorm(aimAxis, glm::vec3(0.0f, 0.0f, -1.0f)),
        glm::vec3(0.0f, 0.0f, -1.0f)), -1.0f, 1.0f);
    out.swingProgress = swing.progress;
    out.twoHanded = spec.twoHanded;
    return out;
}

glm::mat4 viewmodelWorldMatrix(const glm::vec3& camPos, const glm::vec3& camRight,
                               const glm::vec3& camUp, const glm::vec3& camForward,
                               const glm::mat4& toolLocal) {
    glm::mat4 camBasis(1.0f);
    camBasis[0] = glm::vec4(safeNorm(camRight, glm::vec3(1.0f, 0.0f, 0.0f)), 0.0f);
    camBasis[1] = glm::vec4(safeNorm(camUp, glm::vec3(0.0f, 1.0f, 0.0f)), 0.0f);
    camBasis[2] = glm::vec4(-safeNorm(camForward, glm::vec3(0.0f, 0.0f, 1.0f)), 0.0f);
    return glm::translate(glm::mat4(1.0f), camPos) * camBasis * toolLocal;
}

} // namespace fph
