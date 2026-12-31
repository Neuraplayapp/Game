#include "motion.h"

#include "rigged_model.h"
#include "traversal.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <initializer_list>
#include <string>
#include <utility>

namespace motion {

namespace {

constexpr float kPi = 3.14159265f;

float smooth(float x) {
    const float u = std::clamp(x, 0.0f, 1.0f);
    return u * u * (3.0f - 2.0f * u);
}

glm::vec3 unit(const glm::vec3& v, const glm::vec3& fallback) {
    const float l = glm::length(v);
    return l > 1e-5f ? v / l : fallback;
}

struct Timing {
    float duration;
    float contact;
    float bend;
};

Timing timingOf(Act a) {
    switch (a) {
        case Act::Door: return {0.80f, 0.34f, 0.0f};
        case Act::PickUp: return {0.72f, 0.33f, 1.0f};
        case Act::Harvest: return {0.90f, 0.42f, 0.7f};
        case Act::Drink: return {0.90f, 0.42f, 0.9f};
        default: return {0.0f, 0.0f, 0.0f};
    }
}

} // namespace

void Player::start(Act act, const glm::vec3& target, std::function<void()> effect) {
    cancel();
    const Timing t = timingOf(act);
    act_ = act;
    time_ = 0.0f;
    duration_ = t.duration;
    contact_ = t.contact;
    target_ = target;
    effect_ = std::move(effect);
    done_ = false;
}

void Player::cancel() {
    if (!done_) {
        done_ = true;
        const std::function<void()> f = std::move(effect_);
        effect_ = nullptr;
        if (f) f();
    }
    act_ = Act::None;
}

void Player::reset() {
    act_ = Act::None;
    done_ = true;
    effect_ = nullptr;
    crouch_ = knees_ = kneeVel_ = 0.0f;
}

void Player::jumped() { kneeVel_ -= 2.2f; }

void Player::landed(float fallSpeed) { kneeVel_ += std::clamp(fallSpeed * 0.95f, 1.0f, 11.0f); }

void Player::update(float dt, bool crouching) {
    dt = std::clamp(dt, 0.0f, 0.1f);
    crouch_ += ((crouching ? 1.0f : 0.0f) - crouch_) * (1.0f - std::exp(-dt * 9.0f));
    // A damped spring: the knees give way and push back up without bouncing. Small steps keep
    // it stable at low frame rates.
    for (float left = dt; left > 0.0f; left -= 0.008f) {
        const float h = std::min(left, 0.008f);
        kneeVel_ += (-90.0f * knees_ - 17.0f * kneeVel_) * h;
        knees_ = std::clamp(knees_ + kneeVel_ * h, -0.12f, 1.0f);
    }
    if (act_ == Act::None) return;
    time_ += dt;
    if (!done_ && time_ >= contact_) {
        done_ = true;
        const std::function<void()> f = std::move(effect_);
        effect_ = nullptr;
        if (f) f();
    }
    if (time_ >= duration_) act_ = Act::None;
}

float Player::reach() const {
    if (act_ == Act::None) return 0.0f;
    if (time_ < contact_) return smooth(time_ / std::max(contact_, 1e-3f));
    const float held = 0.10f; // stays on the handle for a moment
    return 1.0f - smooth((time_ - contact_ - held) / std::max(duration_ - contact_ - held, 1e-3f));
}

float Player::bend() const { return act_ == Act::None ? 0.0f : reach() * timingOf(act_).bend; }

float Player::eyeDrop() const {
    return 0.31f * crouch_ + 0.20f * std::max(knees_, -0.1f) + 0.24f * bend() * (1.0f - 0.6f * crouch_);
}

namespace {

int find(const RiggedModel& rig, std::initializer_list<const char*> names) {
    for (const char* n : names) {
        for (size_t j = 0; j < rig.jointNames.size(); ++j) {
            const std::string& have = rig.jointNames[j];
            const size_t colon = have.rfind(':'); // "mixamorig:LeftArm"
            const size_t from = colon == std::string::npos ? 0u : colon + 1u;
            size_t i = 0;
            while (n[i] != '\0' && from + i < have.size() &&
                std::tolower(static_cast<unsigned char>(have[from + i])) == std::tolower(static_cast<unsigned char>(n[i]))) ++i;
            if (n[i] == '\0' && from + i == have.size()) return static_cast<int>(j);
        }
    }
    return -1;
}

struct Poser {
    const RiggedModel& rig;
    std::vector<glm::mat4>& skin;

    glm::vec3 at(int j) const { return traversal::rigJointModelPosition(rig, skin, j); }

    bool under(int j, int root) const {
        for (int guard = 0; j >= 0 && guard < 128; ++guard) {
            if (j == root) return true;
            j = static_cast<size_t>(j) < rig.parent.size() ? rig.parent[static_cast<size_t>(j)] : -1;
        }
        return false;
    }

    void move(int root, const glm::mat4& m) {
        for (size_t j = 0; j < skin.size(); ++j) {
            if (under(static_cast<int>(j), root)) skin[j] = m * skin[j];
        }
    }

    void turn(int root, const glm::vec3& axis, float angle) {
        if (root < 0 || std::fabs(angle) < 1e-4f) return;
        const glm::vec3 p = at(root);
        move(root, glm::translate(glm::mat4(1.0f), p) * glm::rotate(glm::mat4(1.0f), angle, axis) *
            glm::translate(glm::mat4(1.0f), -p));
    }

    void swing(int root, const glm::vec3& from, const glm::vec3& to) {
        const glm::vec3 a = unit(from, glm::vec3(0, 1, 0));
        const glm::vec3 b = unit(to, glm::vec3(0, 1, 0));
        const glm::vec3 axis = glm::cross(a, b);
        const float s = glm::length(axis);
        const float c = glm::dot(a, b);
        if (s < 1e-5f) return;
        turn(root, axis / s, std::atan2(s, c));
    }

    // Two-bone reach; w fades between where the hand is and the target.
    void reach(int upper, int lower, int hand, const glm::vec3& target, const glm::vec3& pole, float w) {
        if (upper < 0 || lower < 0 || hand < 0 || w <= 0.001f) return;
        const glm::vec3 s = at(upper);
        const glm::vec3 e = at(lower);
        const glm::vec3 h = at(hand);
        const float a = glm::length(e - s);
        const float b = glm::length(h - e);
        if (a < 1e-4f || b < 1e-4f) return;
        const glm::vec3 to = glm::mix(h, target, w) - s;
        const float d = std::clamp(glm::length(to), std::fabs(a - b) + 1e-3f, (a + b) * 0.995f);
        const glm::vec3 dir = unit(to, glm::vec3(0, 0, 1));
        const glm::vec3 bendWas = (e - s) - dir * glm::dot(e - s, dir);
        glm::vec3 bendTo = pole - dir * glm::dot(pole, dir);
        bendTo = unit(glm::mix(unit(bendWas, unit(bendTo, glm::vec3(0, -1, 0))), unit(bendTo, glm::vec3(0, -1, 0)), w),
            glm::vec3(0, -1, 0));
        const float c = std::clamp((a * a + d * d - b * b) / (2.0f * a * d), -1.0f, 1.0f);
        const glm::vec3 elbow = s + (dir * c + bendTo * std::sqrt(std::max(0.0f, 1.0f - c * c))) * a;
        swing(upper, e - s, elbow - s);
        swing(lower, at(hand) - at(lower), s + dir * d - at(lower));
    }
};

// A hand as its skeleton describes it. Needs the four knuckles; without them nothing is closed.
struct HandJoints {
    int hand = -1;
    std::array<std::array<int, 3>, 5> finger{}; // thumb, index, middle, ring, little
    bool ok = false;
};

HandJoints handJoints(const RiggedModel& rig, bool right) {
    static const char* const kOurs[5] = {"thumb", "index", "middle", "ring", "pinky"};
    static const char* const kMixamo[5] = {"thumb", "index", "middle", "ring", "pinky"};
    HandJoints h;
    h.hand = right ? find(rig, {"hand_r", "righthand"}) : find(rig, {"hand_l", "lefthand"});
    h.ok = h.hand >= 0;
    for (int f = 0; f < 5; ++f) {
        for (int k = 0; k < 3; ++k) {
            const std::string a = std::string(kOurs[f]) + "_0" + std::to_string(k + 1) + (right ? "_r" : "_l");
            const std::string b = std::string(right ? "righthand" : "lefthand") + kMixamo[f] + std::to_string(k + 1);
            h.finger[static_cast<size_t>(f)][static_cast<size_t>(k)] = find(rig, {a.c_str(), b.c_str()});
        }
        if (f > 0 && h.finger[static_cast<size_t>(f)][0] < 0) h.ok = false;
    }
    return h;
}

struct HandFrame {
    glm::vec3 fingers{0.0f}; // wrist -> knuckles
    glm::vec3 thumb{0.0f};   // little finger -> index
    glm::vec3 palm{0.0f};    // out of the palm
    float length = 0.0f;
};

HandFrame handFrame(const Poser& p, const HandJoints& h) {
    HandFrame f;
    const glm::vec3 wrist = p.at(h.hand);
    const glm::vec3 across = p.at(h.finger[1][0]) - p.at(h.finger[4][0]);
    const glm::vec3 knuckles = 0.5f * (p.at(h.finger[2][0]) + p.at(h.finger[3][0]));
    f.length = glm::length(knuckles - wrist);
    f.fingers = unit(knuckles - wrist, glm::vec3(0, 0, 1));
    f.thumb = unit(across - f.fingers * glm::dot(across, f.fingers), glm::vec3(1, 0, 0));
    f.palm = glm::cross(f.fingers, f.thumb);
    // Which side is the inside: relaxed fingers and the thumb lean that way in every rig.
    float lean = 0.0f;
    for (int k = 1; k < 5; ++k) {
        const auto& j = h.finger[static_cast<size_t>(k)];
        if (j[2] >= 0) lean += glm::dot(unit(p.at(j[2]) - p.at(j[0]), f.fingers), f.palm);
    }
    if (h.finger[0][2] >= 0) lean += 2.0f * glm::dot(unit(p.at(h.finger[0][2]) - wrist, f.fingers), f.palm);
    if (lean < 0.0f) f.palm = -f.palm;
    return f;
}

void closeFist(Poser& p, const HandJoints& h, float w) {
    if (!h.ok || w <= 0.01f) return;
    static const float kBend[3] = {68.0f, 82.0f, 46.0f};
    const HandFrame f = handFrame(p, h);
    const glm::vec3 hinge = glm::cross(f.fingers, f.palm);
    for (int k = 1; k < 5; ++k) {
        for (int s = 0; s < 3; ++s) {
            p.turn(h.finger[static_cast<size_t>(k)][static_cast<size_t>(s)], hinge, glm::radians(kBend[s]) * w);
        }
    }
    const int t0 = h.finger[0][0], t2 = h.finger[0][2];
    if (t0 < 0 || t2 < 0) return;
    // The thumb goes over to the other side of the handle and lies on the fingers.
    const glm::vec3 now = unit(p.at(t2) - p.at(t0), f.fingers);
    const glm::vec3 want = unit(f.palm * 0.80f + f.fingers * 0.45f - f.thumb * 0.10f, f.palm);
    const glm::vec3 axis = glm::cross(now, want);
    if (glm::length(axis) > 1e-3f) p.turn(t0, glm::normalize(axis), std::acos(std::clamp(glm::dot(now, want), -1.0f, 1.0f)) * 0.8f * w);
    for (int s = 1; s < 3; ++s) p.turn(h.finger[0][static_cast<size_t>(s)], hinge, glm::radians(26.0f) * w);
}

// Puts the hand round a handle: knuckles along it, the palm on it, then closes it.
// axis: toward the thumb. Returns false when the skeleton has no fingers to do it with.
bool gripHandle(Poser& p, const HandJoints& h, int upper, int lower, const glm::vec3& on, const glm::vec3& axis,
                float radius, const glm::vec3& pole, float w) {
    if (!h.ok || upper < 0 || lower < 0 || w <= 0.01f) return false;
    const glm::vec3 y = unit(axis, glm::vec3(0, 1, 0));
    // The fingers point away from the elbow, square to the handle.
    const glm::vec3 from = on - p.at(upper);
    const glm::vec3 ahead = unit(from - y * glm::dot(from, y), glm::vec3(0, 0, 1));
    const HandFrame rest = handFrame(p, h);
    const float handed = glm::dot(glm::cross(rest.fingers, rest.thumb), rest.palm) > 0.0f ? 1.0f : -1.0f;
    const glm::vec3 palm = glm::cross(ahead, y) * handed;
    const glm::vec3 wrist = on - ahead * rest.length * 0.80f - palm * (radius + rest.length * 0.14f);
    p.reach(upper, lower, h.hand, wrist, pole, w);
    const HandFrame now = handFrame(p, h);
    const glm::mat3 a(now.fingers, now.thumb, glm::cross(now.fingers, now.thumb));
    const glm::mat3 b(ahead, y, glm::cross(ahead, y));
    const glm::quat q = glm::slerp(glm::quat(1, 0, 0, 0), glm::normalize(glm::quat_cast(b * glm::transpose(a))), w);
    const glm::vec3 at = p.at(h.hand);
    p.move(h.hand, glm::translate(glm::mat4(1.0f), at) * glm::mat4_cast(q) * glm::translate(glm::mat4(1.0f), -at));
    closeFist(p, h, w);
    return true;
}

struct ToolKey {
    glm::vec3 grip; // shares of the character's height
    glm::vec3 dir;  // along the handle toward the head
    float pitch;    // of the upper body, forward positive
    float twist;    // toward the right shoulder positive
};

ToolKey blend(const ToolKey& a, const ToolKey& b, float t) {
    const float u = smooth(t);
    ToolKey r;
    r.grip = glm::mix(a.grip, b.grip, u);
    // Around the arc, not through the body.
    const glm::vec3 x = unit(a.dir, glm::vec3(0, 1, 0));
    const glm::vec3 y = unit(b.dir, glm::vec3(0, 1, 0));
    const float ang = std::acos(std::clamp(glm::dot(x, y), -1.0f, 1.0f));
    r.dir = ang < 1e-3f ? y : unit((std::sin((1.0f - u) * ang) * x + std::sin(u * ang) * y) / std::sin(ang), y);
    r.pitch = glm::mix(a.pitch, b.pitch, u);
    r.twist = glm::mix(a.twist, b.twist, u);
    return r;
}

} // namespace

Placed pose(const RiggedModel& rig, std::vector<glm::mat4>& skin, const glm::mat4& bodyXf, const Body& body) {
    Placed out;
    if (skin.empty() || skin.size() != rig.jointNames.size() || rig.inverseBind.size() != skin.size()) return out;
    Poser p{rig, skin};
    const int pelvis = find(rig, {"pelvis", "hips"});
    const int spine = find(rig, {"spine_01", "spine", "spine_02"});
    const int chest = find(rig, {"spine_03", "spine2", "spine_02", "spine1"});
    const int head = find(rig, {"head"});
    const int footL = find(rig, {"foot_l", "leftfoot"});
    const int footR = find(rig, {"foot_r", "rightfoot"});
    const int thighL = find(rig, {"thigh_l", "leftupleg"});
    const int thighR = find(rig, {"thigh_r", "rightupleg"});
    const int calfL = find(rig, {"calf_l", "leftleg"});
    const int calfR = find(rig, {"calf_r", "rightleg"});
    const int armR = find(rig, {"upperarm_r", "rightarm"});
    const int foreR = find(rig, {"lowerarm_r", "rightforearm"});
    const int handR = find(rig, {"hand_r", "righthand"});
    const int armL = find(rig, {"upperarm_l", "leftarm"});
    const int foreL = find(rig, {"lowerarm_l", "leftforearm"});
    const int handL = find(rig, {"hand_l", "lefthand"});
    if (pelvis < 0 || head < 0 || footL < 0 || footR < 0 || spine < 0) return out;
    // Sizes come from the bind pose, so they do not breathe with the animation.
    const auto bind = [&](int j) {
        return glm::vec3(glm::inverse(rig.inverseBind[static_cast<size_t>(j)])[3]) - rig.centerOffset;
    };
    const float ground = std::min(bind(footL).y, bind(footR).y);
    const float height = std::max(bind(head).y - ground, 0.3f);
    const glm::vec3 X(1, 0, 0);
    const glm::vec3 Y(0, 1, 0);
    const bool rolling = body.roll >= 0.0f && body.roll <= 1.0f;

    // Legs: the hips go down, the feet stay where the walk cycle put them.
    const glm::vec3 target = glm::vec3(glm::inverse(bodyXf) * glm::vec4(body.reachAt, 1.0f));
    const float low = body.reach > 0.0f
        ? std::clamp((ground + 0.52f * height - target.y) / (0.52f * height), 0.0f, 1.0f) * body.reach : 0.0f;
    const float bend = std::max(body.bend * 0.55f, low);
    if (!rolling) {
        const float drop = height * std::clamp(0.19f * body.crouch + 0.17f * std::max(body.knees, 0.0f) +
            0.24f * bend * (1.0f - 0.7f * body.crouch), 0.0f, 0.36f);
        const float tuck = height * 0.10f * body.air; // legs drawn up a little in the air
        if (drop > 1e-4f || tuck > 1e-4f) {
            for (glm::mat4& m : skin) m[3].y -= drop;
            traversal::applyFootIk(rig, skin, footL, glm::vec3(0.0f, drop + tuck * 0.7f, 0.0f));
            traversal::applyFootIk(rig, skin, footR, glm::vec3(0.0f, drop + tuck, 0.0f));
        }
        const float lean = 0.42f * body.crouch + 0.30f * std::max(body.knees, 0.0f) + 0.85f * bend * (1.0f - 0.4f * body.crouch);
        p.turn(spine, X, lean);
        p.turn(head, X, -0.65f * lean);
    }

    // What is in the hands. The tool moves along its path and both hands are put on it, so the
    // grip holds for any arm length.
    const Held& h = body.held;
    if (h.hold != Hold::None && armR >= 0 && handR >= 0 && !rolling) {
        const bool two = h.hold == Hold::TwoHanded && !body.shield;
        const float hips = (p.at(pelvis).y - ground) / height;
        const float top = (p.at(armR).y - ground) / height;
        const float sway = std::sin(body.phase) * 0.012f;
        ToolKey rest{{-0.10f, hips + 0.05f + 0.5f * std::fabs(sway), 0.17f}, {0.52f, 0.78f, 0.30f}, 0.0f, 0.0f};
        ToolKey back{{-0.07f, top + 0.02f, 0.13f}, {-0.20f, 0.72f, -0.66f}, -0.16f, 0.28f};
        ToolKey hit{{-0.01f, hips + 0.14f, 0.30f}, {0.05f, -0.18f, 0.98f}, 0.42f, -0.12f};
        if (h.hold == Hold::OneHanded) {
            rest = {{-0.19f, hips - 0.06f, 0.05f + sway}, {0.0f, 1.0f, 0.05f}, 0.0f, 0.0f};
            back = {{-0.16f, top + 0.10f, 0.02f}, {-0.05f, 0.80f, -0.60f}, -0.08f, 0.25f};
            hit = {{-0.06f, hips + 0.20f, 0.36f}, {0.05f, 0.05f, 1.0f}, 0.28f, -0.15f};
        } else if (h.headSign < 0.0f) { // a spade is held blade down and pushed
            rest = {{-0.13f, hips + 0.10f, 0.12f}, {-0.45f, 0.86f, -0.24f}, 0.0f, 0.0f};
            back = {{-0.12f, hips + 0.22f, 0.02f}, {-0.20f, 0.75f, -0.62f}, 0.05f, 0.10f};
            hit = {{-0.05f, hips + 0.02f, 0.26f}, {-0.10f, 0.80f, -0.58f}, 0.45f, -0.05f};
        } else if (h.hold == Hold::Blade) {
            // At the side, point up and forward: ready, not in the way of the legs.
            rest = {{-0.21f, hips + 0.03f + sway, 0.15f + 1.6f * sway}, {0.10f, 0.62f, 0.78f}, 0.0f, 0.04f};
            back = {{-0.20f, top + 0.10f, -0.02f}, {-0.10f, 0.70f, -0.70f}, -0.12f, 0.42f};
            hit = {{0.03f, hips + 0.17f, 0.33f}, {0.42f, -0.12f, 0.90f}, 0.30f, -0.40f};
        }
        if (body.guard) rest = {{-0.12f, top - 0.10f, 0.26f}, {0.88f, 0.45f, 0.12f}, 0.0f, 0.0f};
        ToolKey k = rest;
        const float t = body.swing;
        if (t >= 0.0f && t <= 1.0f) {
            if (t < body.windup) k = blend(rest, back, t / body.windup);
            else if (t < body.strike) k = blend(back, hit, (t - body.windup) / (body.strike - body.windup));
            else if (t < body.settle) k = hit;
            else k = blend(hit, rest, (t - body.settle) / std::max(1.0f - body.settle, 0.01f));
        }
        const float stance = 1.0f - 0.5f * body.reach;
        p.turn(chest >= 0 ? chest : spine, X, k.pitch * stance);
        p.turn(chest >= 0 ? chest : spine, Y, k.twist * -stance);
        p.turn(head, X, -0.5f * k.pitch * stance);
        glm::vec3 grip = glm::vec3(k.grip.x, k.grip.y, k.grip.z) * height + glm::vec3(0.0f, ground, 0.0f);
        // Never further away than the arm is long.
        const glm::vec3 shoulder = p.at(armR);
        const float arm = glm::length(p.at(foreR) - shoulder) + glm::length(p.at(handR) - p.at(foreR));
        if (glm::length(grip - shoulder) > arm * 0.94f) grip = shoulder + unit(grip - shoulder, -Y) * arm * 0.94f;
        const glm::vec3 y = unit(k.dir, Y);
        glm::vec3 face = glm::cross(X, y) * (h.headSign < 0.0f ? -1.0f : 1.0f);
        face = unit(face - y * glm::dot(face, y), glm::vec3(0, 0, 1));
        const glm::vec3 along = face * h.faceSign;
        glm::mat3 r;
        if (h.faceAxis == 0) r = glm::mat3(along, y, glm::cross(along, y));
        else r = glm::mat3(glm::cross(y, along), y, along);
        const glm::mat4 tool = glm::translate(glm::mat4(1.0f), grip) * glm::mat4(r) *
            glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, -h.rightGrip, 0.0f));
        // The hand joint is at the wrist: it sits a palm's length back from the handle.
        const auto wrist = [&](const glm::vec3& on, int upper) {
            return on - unit(on - p.at(upper), glm::vec3(0, 0, 1)) * 0.055f * height;
        };
        const float thick = 0.011f * height;
        if (!gripHandle(p, handJoints(rig, true), armR, foreR, grip, y, thick, glm::vec3(-0.7f, -0.7f, -0.25f), 1.0f)) {
            p.reach(armR, foreR, handR, wrist(grip, armR), glm::vec3(-0.7f, -0.7f, -0.25f), 1.0f);
        }
        if (two && armL >= 0 && handL >= 0) {
            glm::vec3 left(tool * glm::vec4(0.0f, h.leftGrip, 0.0f, 1.0f));
            const glm::vec3 sl = p.at(armL);
            const float reachL = (glm::length(p.at(foreL) - sl) + glm::length(p.at(handL) - p.at(foreL))) * 0.97f;
            if (glm::length(left - sl) > reachL) { // slide down the handle to where the arm gets to
                for (int i = 1; i <= 8 && glm::length(left - sl) > reachL; ++i) {
                    left = glm::vec3(tool * glm::vec4(0.0f, glm::mix(h.leftGrip, h.rightGrip + 0.10f, static_cast<float>(i) / 8.0f), 0.0f, 1.0f));
                }
            }
            // Thumbs towards one another, as in first person.
            if (!gripHandle(p, handJoints(rig, false), armL, foreL, left, -y, thick, glm::vec3(0.7f, -0.7f, -0.25f), 1.0f - body.reach)) {
                p.reach(armL, foreL, handL, wrist(left, armL), glm::vec3(0.7f, -0.7f, -0.25f), 1.0f - body.reach);
            }
        }
        out.tool = true;
        out.toolModel = tool;
    }
    if (body.shield && armL >= 0 && handL >= 0 && !rolling) {
        const float up = body.guard ? 0.20f : 0.0f;
        const glm::vec3 at = glm::vec3(0.13f, (p.at(pelvis).y - ground) / height + 0.10f + up, 0.22f) * height +
            glm::vec3(0.0f, ground, 0.0f);
        p.reach(armL, foreL, handL, at, glm::vec3(0.8f, -0.6f, -0.1f), 1.0f - body.reach);
        closeFist(p, handJoints(rig, false), 1.0f - body.reach);
        out.shield = true;
        out.shieldModel = glm::translate(glm::mat4(1.0f), p.at(handL) + glm::vec3(0.0f, 0.0f, 0.05f * height)) *
            glm::rotate(glm::mat4(1.0f), body.guard ? 0.10f : 0.45f, Y);
    }

    if (body.fistRight) closeFist(p, handJoints(rig, true), 1.0f);
    if (body.fistLeft) closeFist(p, handJoints(rig, false), 1.0f - body.reach);

    // A free hand goes out to the door, the stone, the wheat. With a tool it is the left one.
    if (body.reach > 0.001f && !rolling) {
        const bool left = h.hold != Hold::None || body.shield;
        const int a = left ? armL : armR;
        const int f = left ? foreL : foreR;
        const int hd = left ? handL : handR;
        if (a >= 0 && f >= 0 && hd >= 0) {
            glm::vec3 to = target;
            to.z = std::max(to.z, 0.10f * height); // not through its own back
            const float arm = (glm::length(p.at(f) - p.at(a)) + glm::length(p.at(hd) - p.at(f))) * 0.99f;
            for (int i = 0; i < 6 && glm::length(to - p.at(a)) > arm; ++i) { // lean in for the rest
                p.turn(spine, X, 0.11f * body.reach);
                p.turn(head, X, -0.07f * body.reach);
            }
            p.reach(a, f, hd, to, glm::vec3(left ? 0.6f : -0.6f, -0.8f, -0.2f), body.reach);
        }
    }

    if (rolling) {
        // Over the shoulder: curl up, go round once, stand up.
        const float u = body.roll;
        const float tuck = smooth(u / 0.22f) * (1.0f - smooth((u - 0.72f) / 0.28f));
        const float turn = 2.0f * kPi * smooth((u - 0.06f) / 0.76f);
        for (int t : {thighL, thighR}) p.turn(t, X, -1.75f * tuck);
        for (int c : {calfL, calfR}) p.turn(c, X, 2.05f * tuck);
        p.turn(spine, X, 0.55f * tuck);
        if (chest >= 0 && chest != spine) p.turn(chest, X, 0.45f * tuck);
        p.turn(head, X, 0.55f * tuck);
        const glm::vec3 knees = 0.5f * (p.at(calfL) + p.at(calfR));
        p.reach(armR, foreR, handR, knees + glm::vec3(-0.06f, 0.02f, 0.06f) * height, glm::vec3(-0.8f, 0.1f, -0.5f), tuck);
        p.reach(armL, foreL, handL, knees + glm::vec3(0.06f, 0.02f, 0.06f) * height, glm::vec3(0.8f, 0.1f, -0.5f), tuck);
        const glm::vec3 middle = glm::mix(p.at(pelvis), 0.5f * (p.at(pelvis) + p.at(chest >= 0 ? chest : spine)), 0.6f);
        const float radius = 0.24f * height;
        const glm::vec3 onto(middle.x, glm::mix(middle.y, ground + radius, tuck), middle.z);
        const glm::mat4 m = glm::translate(glm::mat4(1.0f), onto) * glm::rotate(glm::mat4(1.0f), turn, X) *
            glm::translate(glm::mat4(1.0f), -middle);
        for (glm::mat4& s : skin) s = m * s;
    }
    return out;
}

} // namespace motion
