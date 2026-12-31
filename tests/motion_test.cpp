// The body layer shared by first and third person: no assets, no device.
#include "../src/motion.h"
#include "../src/rigged_model.h"
#include "../src/traversal.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace {
int failures = 0;
void check(bool ok, const char* what, double value) {
    std::printf("%s  %-58s %.4f\n", ok ? "PASS" : "FAIL", what, value);
    if (!ok) ++failures;
}

RiggedModel makeHumanoid() {
    struct J { const char* n; int p; glm::vec3 t; };
    const J js[] = {
        {"Root", -1, {0, 0, 0}}, {"pelvis", 0, {0, 0.95f, 0}}, {"spine_01", 1, {0, 0.12f, 0}},
        {"spine_02", 2, {0, 0.15f, 0}}, {"head", 3, {0, 0.4f, 0}},
        {"upperarm_l", 3, {0.2f, 0.2f, 0}}, {"lowerarm_l", 5, {0.28f, 0, 0}},
        {"hand_l", 6, {0.26f, 0, 0}},
        {"upperarm_r", 3, {-0.2f, 0.2f, 0}}, {"lowerarm_r", 8, {-0.28f, 0, 0}}, {"hand_r", 9, {-0.26f, 0, 0}},
        {"thigh_l", 1, {0.1f, -0.03f, 0}}, {"calf_l", 11, {0, -0.43f, 0.01f}}, {"foot_l", 12, {0, -0.41f, -0.01f}},
        {"thigh_r", 1, {-0.1f, -0.03f, 0}}, {"calf_r", 14, {0, -0.43f, 0.01f}}, {"foot_r", 15, {0, -0.41f, -0.01f}},
    };
    RiggedModel m;
    std::vector<glm::mat4> g;
    for (const J& j : js) {
        m.jointNames.push_back(j.n);
        m.parent.push_back(j.p);
        m.restLocal.push_back(glm::translate(glm::mat4(1.0f), j.t));
        g.push_back((j.p >= 0 ? g[static_cast<size_t>(j.p)] : glm::mat4(1.0f)) * m.restLocal.back());
        m.inverseBind.push_back(glm::inverse(g.back()));
    }
    m.hasRig = true;
    m.centerOffset = glm::vec3(0.03f, 0.0f, -0.02f);
    m.finalize();
    return m;
}

// Largest relative change of any parent-child joint distance against the rest pose.
double boneStretch(const RiggedModel& m, const std::vector<glm::mat4>& pose) {
    double worst = 0.0;
    for (size_t j = 0; j < m.parent.size(); ++j) {
        const int p = m.parent[j];
        if (p < 1) continue; // Root -> pelvis carries the intended bob
        const float rest = glm::length(glm::vec3(m.restLocal[j][3]));
        const float now = glm::distance(traversal::rigJointModelPosition(m, pose, static_cast<int>(j)),
            traversal::rigJointModelPosition(m, pose, p));
        worst = std::max(worst, std::fabs(now / rest - 1.0));
    }
    return worst;
}
int joint(const RiggedModel& m, const char* n) {
    return static_cast<int>(std::find(m.jointNames.begin(), m.jointNames.end(), n) - m.jointNames.begin());
}
} // namespace

int main() {
    const RiggedModel m = makeHumanoid();
    const glm::mat4 world = glm::translate(glm::mat4(1.0f), glm::vec3(4.0f, 0.0f, 7.0f));
    const auto stand = [&](float walk, float phase) {
        std::vector<glm::mat4> p;
        rigEvaluatePose(m, -1, 0.0f, RigPoseWeights{1.0f - 0.65f * walk, walk, 0, 0, 0, 0}, phase, p);
        return p;
    };
    const auto at = [&](const std::vector<glm::mat4>& p, const char* n) {
        return traversal::rigJointModelPosition(m, p, joint(m, n));
    };

    { // crouched walk: hips down, feet where they were, nothing stretched
        double worst = 0.0, slip = 0.0, drop = 1e9;
        for (int i = 0; i < 24; ++i) {
            auto p = stand(0.6f, 0.26f * static_cast<float>(i));
            const glm::vec3 l = at(p, "foot_l"), r = at(p, "foot_r"), h = at(p, "pelvis");
            motion::Body b;
            b.crouch = 1.0f;
            motion::pose(m, p, world, b);
            worst = std::max(worst, boneStretch(m, p));
            slip = std::max<double>(slip, std::max(glm::distance(l, at(p, "foot_l")), glm::distance(r, at(p, "foot_r"))));
            drop = std::min<double>(drop, h.y - at(p, "pelvis").y);
        }
        check(worst < 0.01, "crouched walk keeps bone lengths", worst);
        check(slip < 0.02, "crouched walk leaves the feet where they stand", slip);
        check(drop > 0.2, "crouched walk lowers the hips", drop);
    }
    { // a tool stays in both hands through the whole swing
        double worst = 0.0, off = 0.0, offL = 0.0;
        float highest = -9.0f, forward = -9.0f;
        for (int i = -1; i <= 40; ++i) {
            auto p = stand(0.0f, 0.0f);
            motion::Body b;
            b.held.hold = motion::Hold::TwoHanded;
            b.held.rightGrip = -0.187f;
            b.held.leftGrip = 0.173f;
            b.swing = i < 0 ? -1.0f : static_cast<float>(i) / 40.0f;
            const motion::Placed out = motion::pose(m, p, world, b);
            if (!out.tool) { check(false, "tool placed", i); break; }
            worst = std::max(worst, boneStretch(m, p));
            off = std::max<double>(off, glm::distance(at(p, "hand_r"), glm::vec3(out.toolModel * glm::vec4(0, -0.187f, 0, 1))));
            const glm::vec3 a(out.toolModel * glm::vec4(0, -0.187f, 0, 1)), c(out.toolModel * glm::vec4(0, 0.173f, 0, 1));
            const glm::vec3 hl = at(p, "hand_l");
            const float u = std::clamp(glm::dot(hl - a, c - a) / glm::dot(c - a, c - a), 0.0f, 1.0f);
            offL = std::max<double>(offL, glm::distance(hl, glm::mix(a, c, u)));
            const glm::vec3 headAt(out.toolModel * glm::vec4(0, 0.4f, 0, 1));
            highest = std::max(highest, headAt.y);
            forward = std::max(forward, headAt.z);
        }
        check(worst < 0.01, "swing keeps bone lengths", worst);
        check(off < 0.13, "right hand stays on the handle", off);
        check(offL < 0.14, "left hand stays on the handle", offL);
        check(highest > 1.6f, "the head goes up over the shoulder", highest);
        check(forward > 0.7f, "and comes down in front", forward);
    }
    { // the working end faces the way it strikes
        auto p = stand(0.0f, 0.0f);
        motion::Body b;
        b.held.hold = motion::Hold::TwoHanded;
        b.held.faceAxis = 0;
        b.held.faceSign = -1.0f;
        b.swing = b.strike;
        const motion::Placed out = motion::pose(m, p, world, b);
        const glm::vec3 face = glm::normalize(glm::vec3(out.toolModel * glm::vec4(-1, 0, 0, 0)));
        check(face.y < -0.9f, "at the strike the point is down", face.y);
        check(glm::determinant(glm::mat3(out.toolModel)) > 0.99f, "the tool is not mirrored", glm::determinant(glm::mat3(out.toolModel)));
    }
    { // a hand on the door
        auto p = stand(0.0f, 0.0f);
        motion::Body b;
        b.reach = 1.0f;
        b.reachAt = glm::vec3(world * glm::vec4(-0.1f, 1.05f, 0.45f, 1.0f));
        motion::pose(m, p, world, b);
        const double d = glm::distance(at(p, "hand_r"), glm::vec3(-0.1f, 1.05f, 0.45f));
        check(d < 0.03, "the free hand gets to the door", d);
    }
    { // picking something up from the ground
        auto p = stand(0.0f, 0.0f);
        motion::Body b;
        b.reach = b.bend = 1.0f;
        b.reachAt = glm::vec3(world * glm::vec4(-0.15f, 0.15f, 0.45f, 1.0f));
        motion::pose(m, p, world, b);
        const double d = glm::distance(at(p, "hand_r"), glm::vec3(-0.15f, 0.15f, 0.45f));
        check(d < 0.25, "the hand gets down to the ground", d);
        check(boneStretch(m, p) < 0.01, "bending down keeps bone lengths", boneStretch(m, p));
    }
    { // a roll goes round once, stays above the ground and ends standing
        double worst = 0.0, lowest = 9.0;
        for (int i = 0; i <= 40; ++i) {
            auto p = stand(0.0f, 0.0f);
            motion::Body b;
            b.roll = static_cast<float>(i) / 40.0f;
            motion::pose(m, p, world, b);
            worst = std::max(worst, boneStretch(m, p));
            for (const char* n : {"head", "pelvis", "calf_l", "calf_r", "foot_l", "foot_r"}) lowest = std::min<double>(lowest, at(p, n).y);
            if (i == 40) check(at(p, "head").y > 1.4f, "the roll ends on its feet", at(p, "head").y);
        }
        check(worst < 0.01, "the roll keeps bone lengths", worst);
        check(lowest > -0.12, "the roll stays above the ground", lowest);
    }
    { // timing: the effect comes with the hand, once, and is never lost
        motion::Player a;
        int hits = 0;
        a.start(motion::Act::Door, glm::vec3(0), [&]() { ++hits; });
        check(hits == 0, "nothing happens on the key press", hits);
        for (int i = 0; i < 24; ++i) a.update(1.0f / 60.0f, false);
        check(hits == 1 && a.reach() > 0.9f, "the door moves when the hand is there", a.reach());
        for (int i = 0; i < 60; ++i) a.update(1.0f / 60.0f, false);
        check(hits == 1 && !a.busy(), "once", hits);
        a.start(motion::Act::PickUp, glm::vec3(0), [&]() { ++hits; });
        a.start(motion::Act::PickUp, glm::vec3(0), [&]() { ++hits; });
        a.cancel();
        check(hits == 3, "a quick second press loses nothing", hits);
        a.landed(9.0f);
        float deep = 0.0f;
        for (int i = 0; i < 90; ++i) { a.update(1.0f / 60.0f, false); deep = std::max(deep, a.knees()); }
        check(deep > 0.25f && std::fabs(a.knees()) < 0.03f, "knees give on landing and straighten", deep);
        motion::Player soft;
        soft.landed(2.0f);
        float shallow = 0.0f;
        for (int i = 0; i < 90; ++i) { soft.update(1.0f / 20.0f, false); shallow = std::max(shallow, soft.knees()); }
        check(shallow < deep * 0.6f, "less after a small hop", shallow);
    }
    std::printf("%s\n", failures == 0 ? "ALL PASS" : "FAILED");
    return failures == 0 ? 0 : 1;
}
