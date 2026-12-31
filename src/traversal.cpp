#include "traversal.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>

namespace traversal {

namespace {

float wrapAngle(float a) {
    while (a > kPi) a -= 2.0f * kPi;
    while (a < -kPi) a += 2.0f * kPi;
    return a;
}

float horizDist(const glm::vec3& a, const glm::vec3& b) {
    const float dx = a.x - b.x;
    const float dz = a.z - b.z;
    return std::sqrt(dx * dx + dz * dz);
}

} // namespace

// ------------------------------------------------------------------ interaction

const char* interactKindName(Interactable::Kind kind) {
    switch (kind) {
        case Interactable::Kind::Door: return "door";
        case Interactable::Kind::Ladder: return "ladder";
        case Interactable::Kind::Horse: return "horse";
        default: return "none";
    }
}

Interactable chooseInteraction(const glm::vec3& playerPos, const glm::vec3& forward,
                               const std::vector<Interactable>& candidates) {
    Interactable best;
    float bestScore = 1e9f;
    glm::vec3 fwd(forward.x, 0.0f, forward.z);
    const float fl = glm::length(fwd);
    fwd = fl > 1e-5f ? fwd / fl : glm::vec3(0.0f, 0.0f, 1.0f);
    for (const Interactable& c : candidates) {
        const glm::vec3 d = c.position - playerPos;
        const float dist = horizDist(playerPos, c.position);
        if (dist > c.range) continue;
        glm::vec3 flat(d.x, 0.0f, d.z);
        const float dl = glm::length(flat);
        flat = dl > 1e-5f ? flat / dl : fwd;
        const float dot = std::clamp(glm::dot(fwd, flat), -1.0f, 1.0f);
        const float angleDeg = std::acos(dot) * 180.0f / kPi;
        if (angleDeg > c.maxAngleDeg) continue;
        const float score = dist / std::max(c.range, 1e-3f) +
            (angleDeg / std::max(c.maxAngleDeg, 1.0f)) * 0.65f;
        if (score < bestScore) {
            bestScore = score;
            best = c;
        }
    }
    return best;
}

// ------------------------------------------------------------------ doors

bool toggleDoor(DoorState& door) {
    if (door.locked || door.falling) return false;
    if (std::fabs(door.targetAngle) > 1e-3f) {
        door.targetAngle = 0.0f;
    } else {
        door.targetAngle = door.openAngle * static_cast<float>(door.openSign);
    }
    ++door.toggleCount;
    return true;
}

void breakDoorSupport(DoorState& door) {
    if (door.falling) return;
    door.supported = false;
    door.falling = true;
    door.fallVel = 0.45f;
}

void updateDoor(DoorState& door, float dt) {
    const float step = std::clamp(dt, 0.0f, 0.1f);
    if (door.falling) {
        door.fallVel = std::min(door.fallVel + 9.81f * step * 0.55f, 7.5f);
        door.fallDrop = std::min(door.fallDrop + door.fallVel * step, 2.4f);
        door.fallAngle = std::min(door.fallAngle + door.fallVel * step * 0.45f, 1.45f);
        return;
    }
    const float diff = door.targetAngle - door.angle;
    // Weight: slow to start, slower again before it comes to rest.
    const float done = std::fabs(door.angle), left = std::fabs(diff);
    const float ease = std::clamp(0.28f + 1.7f * std::min(std::fabs(door.targetAngle) > 1e-3f ? done : left + 0.4f, left), 0.28f, 1.0f);
    const float maxStep = door.angularSpeed * ease * step;
    if (std::fabs(diff) <= maxStep) {
        door.angle = door.targetAngle;
    } else {
        door.angle += (diff > 0.0f ? 1.0f : -1.0f) * maxStep;
    }
}

glm::mat4 doorTransform(const DoorState& door) {
    const glm::vec3 hingeWorld = glm::vec3(door.closedTransform * glm::vec4(door.hingeLocal, 1.0f));
    glm::mat4 m = glm::translate(glm::mat4(1.0f), hingeWorld) *
        glm::rotate(glm::mat4(1.0f), door.angle, glm::vec3(0.0f, 1.0f, 0.0f)) *
        glm::translate(glm::mat4(1.0f), -hingeWorld) * door.closedTransform;
    if (door.falling) {
        m = glm::translate(glm::mat4(1.0f), hingeWorld + glm::vec3(0.0f, -door.fallDrop, 0.0f)) *
            glm::rotate(glm::mat4(1.0f), door.fallAngle, glm::vec3(0.0f, 0.0f, 1.0f)) *
            glm::translate(glm::mat4(1.0f), -hingeWorld) * m;
    }
    return m;
}

float doorOpenFraction(const DoorState& door) {
    return std::clamp(std::fabs(door.angle) / std::max(std::fabs(door.openAngle), 1e-3f),
        0.0f, 1.0f);
}

// ------------------------------------------------------------------ ladders

glm::vec3 LadderState::normal() const {
    return glm::vec3(std::sin(yaw), 0.0f, std::cos(yaw));
}

glm::vec3 LadderState::right() const {
    return glm::vec3(std::cos(yaw), 0.0f, -std::sin(yaw));
}

glm::vec3 LadderState::climbPoint(float h, float sideOffset) const {
    return base + right() * sideOffset + normal() * standOff +
        glm::vec3(0.0f, std::clamp(h, 0.0f, height), 0.0f);
}

glm::vec3 LadderState::topPoint() const {
    return base + glm::vec3(0.0f, height, 0.0f);
}

glm::mat4 ladderTransform(const LadderState& ladder, const glm::mat4& closed) {
    glm::mat4 m = closed;
    if (!ladder.falling) return m;
    m = glm::translate(glm::mat4(1.0f), ladder.base) *
        glm::rotate(glm::mat4(1.0f), ladder.fallAngle, ladder.right()) *
        glm::translate(glm::mat4(1.0f), -ladder.base) * m;
    return m;
}

void breakLadderSupport(LadderState& ladder) {
    if (ladder.falling) return;
    ladder.supported = false;
    ladder.falling = true;
    ladder.fallVel = 0.35f;
}

void updateLadder(LadderState& ladder, float dt) {
    if (!ladder.falling) return;
    const float step = std::clamp(dt, 0.0f, 0.1f);
    ladder.fallVel = std::min(ladder.fallVel + 9.81f * step * 0.5f, 8.0f);
    ladder.fallAngle = std::min(ladder.fallAngle + ladder.fallVel * step * 0.5f, 1.35f);
}

RopeState defaultRopeState() { return RopeState{}; }

glm::vec3 clothSwayOffset(const glm::vec2& windDir, float windSpeed, float time,
                          float localX, float localY) {
    // Mirrors shaders/visibility.vert.glsl (cloth material 24).
    const float along = std::clamp((kBannerTopY - localY) / kBannerClothHeight, 0.0f, 1.0f);
    const float ax = std::fabs(localX);
    const float across = std::clamp((ax - 0.035f) / (0.12f - 0.035f), 0.0f, 1.0f);
    const float weight = along * across * (3.0f - 2.0f * across);
    if (weight <= 1e-6f) {
        return glm::vec3(0.0f);
    }
    const float w = std::clamp(windSpeed, 0.0f, 12.0f);
    const float sway = std::sin(time * (2.2f + w * 0.25f) + localY * 2.6f + localX * 1.1f) * 0.5f +
        std::sin(time * 4.3f + localY * 5.0f) * 0.2f;
    const float amp = (0.06f + 0.035f * w) * weight * weight;
    return glm::vec3(windDir.x * sway * amp, -std::fabs(sway) * amp * 0.25f,
        windDir.y * sway * amp);
}

void startClimb(ClimbState& climb, const LadderState& ladder) {
    climb = ClimbState{};
    climb.active = true;
    climb.supported = ladder.supported;
    climb.height = 0.0f;
    climb.sideOffset = 0.0f;
    climb.yaw = std::atan2(-ladder.normal().x, -ladder.normal().z);
}

ClimbStep updateClimb(ClimbState& climb, const LadderState& ladder, float dt,
                      float verticalInput, float forwardInput, float sideInput,
                      const glm::vec3& mantleTarget) {
    ClimbStep out;
    if (!climb.active) {
        out.climbing = false;
        return out;
    }
    const float step = std::clamp(dt, 0.0f, 0.1f);
    if (climb.mantling) {
        climb.mantleTime += step;
        const float t = std::clamp(climb.mantleTime / std::max(climb.mantleDuration, 0.01f),
            0.0f, 1.0f);
        const float s = t * t * (3.0f - 2.0f * t);
        out.footPos = glm::mix(climb.mantleStart, climb.mantleTarget, s) +
            glm::vec3(0.0f, std::sin(t * kPi) * 0.28f, 0.0f);
        out.yaw = climb.yaw;
        out.height = climb.height;
        out.climbing = true;
        out.mantling = t < 1.0f;
        if (t >= 1.0f) {
            climb.mantling = false;
            climb.active = false;
            ++climb.mantleCount;
            out.mantling = false;
            out.mantled = true;
            out.footPos = climb.mantleTarget;
        }
        return out;
    }
    if (!ladder.supported || !climb.supported) {
        climb.active = false;
        climb.supported = false;
        out.supportBroken = true;
        out.climbing = false;
        out.footPos = ladder.climbPoint(climb.height, climb.sideOffset);
        out.yaw = climb.yaw;
        out.height = climb.height;
        return out;
    }
    climb.height = std::clamp(climb.height + verticalInput * climb.speed * step,
        0.0f, ladder.height);
    climb.sideOffset = std::clamp(climb.sideOffset + sideInput * 0.65f * step, -0.22f, 0.22f);
    if (climb.height >= ladder.height - 0.03f && forwardInput > 0.1f) {
        climb.mantling = true;
        climb.mantleTime = 0.0f;
        climb.mantleStart = ladder.climbPoint(climb.height, climb.sideOffset);
        climb.mantleTarget = mantleTarget;
    }
    out.climbing = true;
    out.mantling = climb.mantling;
    out.footPos = climb.mantling ? climb.mantleStart
        : ladder.climbPoint(climb.height, climb.sideOffset);
    out.yaw = climb.yaw;
    out.height = climb.height;
    return out;
}

// ------------------------------------------------------------------ horse

glm::vec3 HorseRideState::forward() const {
    // Horse meshes face local +Z (matching character forward), so yaw rotates
    // that axis into world space; movement must follow the head, not the
    // camera-style -Z convention.
    return glm::vec3(std::sin(yaw), 0.0f, std::cos(yaw));
}

void updateHorseRide(HorseRideState& horse, float dt, float throttle, float steer, bool gallop,
                     bool jumpPressed, float groundYAtPos, float groundYAhead,
                     float groundYBehind, float gravity, float jumpSpeed) {
    const float step = std::clamp(dt, 0.0f, 0.1f);
    horse.slope = std::atan2(groundYAhead - groundYBehind, 2.4f);
    const float slopeScale = std::clamp(1.0f - std::fabs(horse.slope) * 0.45f, 0.45f, 1.0f);
    const float maxSpeed = (gallop ? 7.5f : 3.2f) * slopeScale;
    const float targetSpeed = std::clamp(throttle, -1.0f, 1.0f) * maxSpeed;
    horse.speed += (targetSpeed - horse.speed) * std::min(1.0f, step * 3.0f);
    const float dir = horse.speed >= 0.0f ? 1.0f : -1.0f;
    horse.yaw += steer * step * 1.4f * dir;
    if (jumpPressed && horse.grounded) {
        horse.grounded = false;
        horse.verticalVel = jumpSpeed;
        horse.airHeight = 0.001f;
        ++horse.jumpCount;
    }
    if (!horse.grounded) {
        horse.verticalVel -= gravity * step;
        horse.airHeight += horse.verticalVel * step;
        if (horse.airHeight <= 0.0f) {
            horse.airHeight = 0.0f;
            horse.landImpact = std::fabs(horse.verticalVel);
            horse.verticalVel = 0.0f;
            horse.grounded = true;
            ++horse.landCount;
        }
    }
    horse.pitch = horse.slope;
    horse.pos += horse.forward() * (horse.speed * step);
    horse.pos.y = groundYAtPos + horse.airHeight;
}

DismountResult chooseDismountSpot(const std::vector<DismountCandidate>& candidates) {
    DismountResult out;
    out.spot = glm::vec3(0.0f);
    int idx = 0;
    for (const DismountCandidate& c : candidates) {
        ++out.tried;
        ++idx;
        if (!c.blocked) {
            out.ok = true;
            out.spot = c.pos;
            out.candidate = idx - 1;
            return out;
        }
    }
    return out;
}

// ------------------------------------------------------------------ hands lighting

HandLight computeHandLight(const glm::vec3& sunDir, const glm::vec3& sunColor, float sunIntensity,
                           const glm::vec3& skyAmbient, bool shadowed) {
    HandLight l;
    const float sl = glm::length(sunDir);
    l.sunDir = sl > 1e-5f ? sunDir / sl : glm::vec3(0.0f, 1.0f, 0.0f);
    l.sunColor = sunColor;
    l.sunIntensity = sunIntensity;
    l.skyAmbient = skyAmbient;
    l.shadowed = shadowed;
    return l;
}

glm::vec3 shadeHandSurface(const glm::vec3& albedo, const glm::vec3& normal,
                           const glm::vec3& viewDir, float roughness, float metallic,
                           const HandLight& light) {
    const glm::vec3 N = glm::normalize(normal);
    const glm::vec3 V = glm::normalize(viewDir);
    const glm::vec3 L = normalize(light.sunDir);
    const float ndl = std::max(glm::dot(N, L), 0.0f);
    const float ndv = std::max(glm::dot(N, V), 1e-4f);
    const glm::vec3 H = glm::normalize(V + L);
    const float ndh = std::max(glm::dot(N, H), 0.0f);
    const float gloss = 1.0f - std::clamp(roughness, 0.05f, 1.0f);
    const float spec = std::pow(ndh, glm::mix(4.0f, 160.0f, gloss)) *
        glm::mix(0.35f, 1.0f, gloss) * gloss;
    const glm::vec3 F0 = glm::mix(glm::vec3(0.04f), albedo, std::clamp(metallic, 0.0f, 1.0f));
    const float hemi = std::clamp(N.y * 0.5f + 0.5f, 0.0f, 1.0f);
    const glm::vec3 sky = light.skyAmbient * glm::mix(0.55f, 1.15f, hemi);
    const glm::vec3 direct = light.shadowed ? glm::vec3(0.0f)
        : light.sunColor * light.sunIntensity * ndl;
    const glm::vec3 diffuse = albedo * (direct / kPi + sky * 0.62f) * (1.0f - metallic * 0.9f);
    const glm::vec3 specular = F0 * spec * direct * 0.22f;
    (void)ndv;
    return diffuse + specular;
}

float luminance(const glm::vec3& c) {
    return 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b;
}

// ------------------------------------------------------------------ animation

FootPlacementResult computeFootPlacement(float footWorldYL, float footWorldYR,
                                         float groundYL, float groundYR,
                                         float maxRootAdjust, float maxFootAdjust) {
    FootPlacementResult out;
    const float errL = footWorldYL - groundYL;
    const float errR = footWorldYR - groundYR;
    out.rootDeltaY = std::clamp(-(errL + errR) * 0.5f, -maxRootAdjust, maxRootAdjust);
    out.leftDeltaY = std::clamp(-(errL + out.rootDeltaY), -maxFootAdjust, maxFootAdjust);
    out.rightDeltaY = std::clamp(-(errR + out.rootDeltaY), -maxFootAdjust, maxFootAdjust);
    out.leftResidual = errL + out.rootDeltaY + out.leftDeltaY;
    out.rightResidual = errR + out.rootDeltaY + out.rightDeltaY;
    return out;
}

float clipPlaybackRate(float speed, float clipDuration, float strideMeters,
                       float minRate, float maxRate) {
    if (speed <= 0.05f || strideMeters <= 0.05f || clipDuration <= 0.01f) return 1.0f;
    const float rate = speed * clipDuration / strideMeters;
    return std::clamp(rate, minRate, maxRate);
}

float FootSlideTracker::observe(const glm::vec3& footL, const glm::vec3& footR,
                                float groundYL, float groundYR, float plantTolerance) {
    const bool plantedNowL = (footL.y - groundYL) <= plantTolerance;
    const bool plantedNowR = (footR.y - groundYR) <= plantTolerance;
    float slide = 0.0f;
    if (hasPrev) {
        if (plantedNowL && plantedL) {
            slide = std::max(slide, std::sqrt((footL.x - prevL.x) * (footL.x - prevL.x) +
                (footL.z - prevL.z) * (footL.z - prevL.z)));
        }
        if (plantedNowR && plantedR) {
            slide = std::max(slide, std::sqrt((footR.x - prevR.x) * (footR.x - prevR.x) +
                (footR.z - prevR.z) * (footR.z - prevR.z)));
        }
        maxSlide = std::max(maxSlide, slide);
    }
    prevL = footL;
    prevR = footR;
    plantedL = plantedNowL;
    plantedR = plantedNowR;
    hasPrev = true;
    return slide;
}

void FootPlantLock::reset() {
    planted = false;
    plant = glm::vec3(0.0f);
}

FootPlantLock::Result FootPlantLock::update(const glm::vec3& foot, float groundY,
                                           float soleLift, float plantTolerance,
                                           float maxLock) {
    Result r;
    const bool nearGround = (foot.y - groundY - soleLift) <= plantTolerance;
    if (!nearGround) {
        planted = false;
        return r;
    }
    if (!planted) {
        planted = true;
        plant = foot;
        r.planted = true;
        return r;
    }
    const glm::vec3 delta(plant.x - foot.x, 0.0f, plant.z - foot.z);
    const float len = std::sqrt(delta.x * delta.x + delta.z * delta.z);
    r.rawSlide = len;
    r.planted = true;
    if (len > maxLock) {
        const float s = maxLock / std::max(len, 1e-5f);
        r.delta = glm::vec3(delta.x * s, 0.0f, delta.z * s);
        r.residual = len - maxLock;
        plant = foot + r.delta;
    } else {
        r.delta = delta;
        r.residual = 0.0f;
    }
    return r;
}

LookAtAngles computeLookAt(const glm::vec3& eye, const glm::vec3& target, float bodyYaw,
                           float maxYawDeg, float maxPitchDeg) {
    LookAtAngles out;
    const glm::vec3 d = target - eye;
    const float horiz = std::sqrt(d.x * d.x + d.z * d.z);
    if (horiz < 1e-5f && std::fabs(d.y) < 1e-5f) return out;
    out.valid = true;
    const float targetYaw = std::atan2(d.x, d.z);
    const float relYaw = wrapAngle(targetYaw - bodyYaw);
    const float maxYaw = maxYawDeg * kPi / 180.0f;
    const float maxPitch = maxPitchDeg * kPi / 180.0f;
    out.yaw = std::clamp(relYaw, -maxYaw, maxYaw);
    out.pitch = std::clamp(std::atan2(d.y, std::max(horiz, 1e-4f)), -maxPitch, maxPitch);
    return out;
}

const std::vector<const char*>& masterJointNames() {
    static const std::vector<const char*> kJoints = {
        "pelvis", "spine_01", "spine_02", "spine_03", "neck_01", "head",
        "clavicle_l", "upperarm_l", "lowerarm_l", "hand_l",
        "clavicle_r", "upperarm_r", "lowerarm_r", "hand_r",
        "thigh_l", "calf_l", "foot_l", "ball_l",
        "thigh_r", "calf_r", "foot_r", "ball_r",
    };
    return kJoints;
}

std::vector<std::string> missingMasterJoints(const std::vector<std::string>& names) {
    std::vector<std::string> missing;
    for (const char* req : masterJointNames()) {
        bool found = false;
        for (const std::string& n : names) {
            if (n == req) {
                found = true;
                break;
            }
        }
        if (!found) missing.emplace_back(req);
    }
    return missing;
}

bool matchesMasterSkeleton(const std::vector<std::string>& names) {
    return missingMasterJoints(names).empty();
}

BodyMask clothedBodyMask() {
    BodyMask m;
    m.hiddenRegions = static_cast<uint32_t>(BodyRegion::Torso) |
        static_cast<uint32_t>(BodyRegion::Arms) |
        static_cast<uint32_t>(BodyRegion::Legs) |
        static_cast<uint32_t>(BodyRegion::Feet);
    return m;
}

BodyRegion regionForJoint(const std::string& jointName) {
    if (jointName == "head" || jointName == "neck_01" || jointName.find("head") == 0 ||
        jointName.find("neck") == 0) {
        return BodyRegion::Head;
    }
    if (jointName == "pelvis" || jointName.rfind("spine", 0) == 0 ||
        jointName.rfind("clavicle", 0) == 0) {
        return BodyRegion::Torso;
    }
    if (jointName.rfind("upperarm", 0) == 0 || jointName.rfind("lowerarm", 0) == 0) {
        return BodyRegion::Arms;
    }
    if (jointName.rfind("hand_", 0) == 0 || jointName.rfind("thumb_", 0) == 0 ||
        jointName.rfind("index_", 0) == 0 || jointName.rfind("middle_", 0) == 0 ||
        jointName.rfind("ring_", 0) == 0 || jointName.rfind("pinky_", 0) == 0) {
        return BodyRegion::Hands;
    }
    if (jointName.rfind("thigh", 0) == 0 || jointName.rfind("calf", 0) == 0) {
        return BodyRegion::Legs;
    }
    if (jointName.rfind("foot", 0) == 0 || jointName.rfind("ball", 0) == 0 ||
        jointName.rfind("toe", 0) == 0) {
        return BodyRegion::Feet;
    }
    return BodyRegion::Other;
}

int applyBodyMask(const RiggedModel& rig, const std::vector<Vertex>& bindVertices,
                  const std::vector<glm::mat4>& skinMatrices, const BodyMask& mask,
                  std::vector<Vertex>& out) {
    out.resize(bindVertices.size());
    const size_t jointCount = skinMatrices.size();
    int hiddenCount = 0;
    for (size_t i = 0; i < bindVertices.size(); ++i) {
        const Vertex& v = bindVertices[i];
        Vertex& o = out[i];
        o = v;
        if (i >= rig.influences.size() || jointCount == 0) continue;
        const RigInfluence& inf = rig.influences[i];
        int domJoint = -1;
        float domWeight = -1.0f;
        for (int k = 0; k < 4; ++k) {
            if (inf.weight[k] > domWeight) {
                domWeight = inf.weight[k];
                domJoint = static_cast<int>(inf.joint[k]);
            }
        }
        if (domJoint >= 0 && static_cast<size_t>(domJoint) < rig.jointNames.size()) {
            const BodyRegion region = regionForJoint(rig.jointNames[static_cast<size_t>(domJoint)]);
            if (mask.hides(region)) {
                o.position[0] = 0.0f;
                o.position[1] = -1000.0f;
                o.position[2] = 0.0f;
                o.normal[0] = 0.0f;
                o.normal[1] = 1.0f;
                o.normal[2] = 0.0f;
                ++hiddenCount;
                continue;
            }
        }
        const glm::vec3 bp(v.position[0], v.position[1], v.position[2]);
        const glm::vec3 bn(v.normal[0], v.normal[1], v.normal[2]);
        glm::vec4 p(0.0f);
        glm::vec3 n(0.0f);
        float wsum = 0.0f;
        for (int k = 0; k < 4; ++k) {
            const float w = inf.weight[k];
            if (w <= 1e-5f) continue;
            const size_t j = static_cast<size_t>(inf.joint[k]) % jointCount;
            const glm::mat4& M = skinMatrices[j];
            p += w * (M * glm::vec4(bp, 1.0f));
            n += w * (glm::mat3(M) * bn);
            wsum += w;
        }
        if (wsum <= 1e-5f) continue;
        o.position[0] = p.x;
        o.position[1] = p.y;
        o.position[2] = p.z;
        const float len = glm::length(n);
        if (len > 1e-5f) {
            n /= len;
            o.normal[0] = n.x;
            o.normal[1] = n.y;
            o.normal[2] = n.z;
        }
    }
    return hiddenCount;
}

void applyJointModelDelta(const RiggedModel& rig, std::vector<glm::mat4>& skinMatrices,
                          int jointIndex, const glm::mat4& delta) {
    const int nj = static_cast<int>(skinMatrices.size());
    if (jointIndex < 0 || jointIndex >= nj) return;
    if (static_cast<int>(rig.parent.size()) < nj) {
        skinMatrices[static_cast<size_t>(jointIndex)] =
            delta * skinMatrices[static_cast<size_t>(jointIndex)];
        return;
    }
    for (int j = 0; j < nj; ++j) {
        int p = j;
        bool descendant = false;
        for (int guard = 0; guard < 64; ++guard) {
            if (p == jointIndex) {
                descendant = true;
                break;
            }
            if (p < 0 || p >= nj) break;
            p = rig.parent[static_cast<size_t>(p)];
        }
        if (descendant) skinMatrices[static_cast<size_t>(j)] =
            delta * skinMatrices[static_cast<size_t>(j)];
    }
}

namespace {

glm::mat4 rotateAbout(const glm::vec3& pivot, const glm::vec3& from, const glm::vec3& to) {
    const float lf = glm::length(from);
    const float lt = glm::length(to);
    if (lf < 1e-6f || lt < 1e-6f) return glm::mat4(1.0f);
    const glm::vec3 f = from / lf;
    const glm::vec3 t = to / lt;
    const float d = glm::clamp(glm::dot(f, t), -1.0f, 1.0f);
    const glm::vec3 axis = glm::cross(f, t);
    const float s = glm::length(axis);
    if (s < 1e-6f) return glm::mat4(1.0f); // already aligned (IK never needs a half turn)
    return glm::translate(glm::mat4(1.0f), pivot) *
        glm::rotate(glm::mat4(1.0f), std::atan2(s, d), axis / s) *
        glm::translate(glm::mat4(1.0f), -pivot);
}

} // namespace

void applyFootIk(const RiggedModel& rig, std::vector<glm::mat4>& skinMatrices,
                 int footJoint, const glm::vec3& delta) {
    if (footJoint < 0 || static_cast<size_t>(footJoint) >= skinMatrices.size() ||
        glm::length(delta) < 1e-5f) {
        return;
    }
    auto parentOf = [&](int j) -> int {
        return (j >= 0 && static_cast<size_t>(j) < rig.parent.size())
            ? rig.parent[static_cast<size_t>(j)] : -1;
    };
    // Walk up to calf and thigh (twist joints may sit in between).
    int calf = -1;
    int thigh = -1;
    for (int j = parentOf(footJoint), guard = 0; j >= 0 && guard < 8; j = parentOf(j), ++guard) {
        const std::string& n = rig.jointNames[static_cast<size_t>(j)];
        if (calf < 0 && n.rfind("calf", 0) == 0 && n.find("twist") == std::string::npos) calf = j;
        else if (n.rfind("thigh", 0) == 0 && n.find("twist") == std::string::npos) { thigh = j; break; }
    }
    if (calf < 0 || thigh < 0) {
        applyJointModelDelta(rig, skinMatrices, footJoint, glm::translate(glm::mat4(1.0f), delta));
        return;
    }
    const glm::vec3 hip = rigJointModelPosition(rig, skinMatrices, thigh);
    const glm::vec3 knee = rigJointModelPosition(rig, skinMatrices, calf);
    const glm::vec3 foot = rigJointModelPosition(rig, skinMatrices, footJoint);
    const float upper = glm::length(knee - hip);
    const float lower = glm::length(foot - knee);
    if (upper < 1e-4f || lower < 1e-4f) return;
    // Clamp to the reachable range; 0.999 keeps the knee from popping at full stretch.
    glm::vec3 toTarget = foot + delta - hip;
    float dist = glm::length(toTarget);
    if (dist < 1e-4f) return;
    const glm::vec3 dir = toTarget / dist;
    dist = glm::clamp(dist, std::fabs(upper - lower) + 1e-3f, (upper + lower) * 0.999f);
    // Bend direction: where the knee points now, or forward (+Z) for a straight leg.
    glm::vec3 bend = (knee - hip) - dir * glm::dot(knee - hip, dir);
    if (glm::length(bend) < 0.01f * upper) {
        const glm::vec3 fwd(0.0f, 0.0f, 1.0f);
        bend = fwd - dir * glm::dot(fwd, dir);
        if (glm::length(bend) < 1e-4f) return;
    }
    bend = glm::normalize(bend);
    const float cosHip = glm::clamp((upper * upper + dist * dist - lower * lower) /
        (2.0f * upper * dist), -1.0f, 1.0f);
    const float sinHip = std::sqrt(std::max(0.0f, 1.0f - cosHip * cosHip));
    const glm::vec3 newKnee = hip + (dir * cosHip + bend * sinHip) * upper;
    const glm::vec3 newFoot = hip + dir * dist;

    const glm::mat4 rotHip = rotateAbout(hip, knee - hip, newKnee - hip);
    applyJointModelDelta(rig, skinMatrices, thigh, rotHip);
    const glm::vec3 foot1 = rigJointModelPosition(rig, skinMatrices, footJoint);
    const glm::mat4 rotKnee = rotateAbout(newKnee, foot1 - newKnee, newFoot - newKnee);
    applyJointModelDelta(rig, skinMatrices, calf, rotKnee);
    // Undo the accumulated rotation on the foot so the sole keeps its angle.
    const glm::mat3 r = glm::mat3(rotKnee) * glm::mat3(rotHip);
    applyJointModelDelta(rig, skinMatrices, footJoint,
        glm::translate(glm::mat4(1.0f), newFoot) * glm::mat4(glm::transpose(r)) *
        glm::translate(glm::mat4(1.0f), -newFoot));
}

glm::vec3 rigJointModelPosition(const RiggedModel& rig,
                                const std::vector<glm::mat4>& skinMatrices, int jointIndex) {
    if (jointIndex < 0 || static_cast<size_t>(jointIndex) >= skinMatrices.size() ||
        static_cast<size_t>(jointIndex) >= rig.inverseBind.size()) {
        return glm::vec3(0.0f);
    }
    const glm::mat4 bindGlobal = glm::inverse(rig.inverseBind[static_cast<size_t>(jointIndex)]);
    // Skin matrices act on the recentred bind mesh (vertices minus centerOffset), so the
    // joint has to be recentred too; otherwise every foot / hand query is off by it.
    const glm::vec3 bindPos = glm::vec3(bindGlobal[3]) - rig.centerOffset;
    return glm::vec3(skinMatrices[static_cast<size_t>(jointIndex)] * glm::vec4(bindPos, 1.0f));
}

} // namespace traversal
