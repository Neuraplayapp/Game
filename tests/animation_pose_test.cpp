// Pure CPU regression test for pose evaluation, pose blending and foot IK.
// Needs glm + fastgltf (rigged_model.cpp includes it); no Vulkan device, no assets.
#include "../src/rigged_model.h"
#include "../src/traversal.h"

#include <glm/gtc/matrix_transform.hpp>

#include <cmath>
#include <cstdio>

namespace {
int failures = 0;
void check(bool ok, const char* what, double value) {
    std::printf("%s  %-58s %.6f\n", ok ? "PASS" : "FAIL", what, value);
    if (!ok) ++failures;
}

RiggedModel makeHumanoid() {
    struct J { const char* n; int p; glm::vec3 t; };
    const J js[] = {
        {"Root", -1, {0, 0, 0}}, {"pelvis", 0, {0, 0.95f, 0}}, {"spine_01", 1, {0, 0.12f, 0}},
        {"spine_02", 2, {0, 0.15f, 0}}, {"head", 3, {0, 0.4f, 0}},
        {"upperarm_l", 3, {0.2f, 0.2f, 0}}, {"lowerarm_l", 5, {0.28f, 0, 0}},
        {"upperarm_r", 3, {-0.2f, 0.2f, 0}}, {"lowerarm_r", 7, {-0.28f, 0, 0}},
        {"thigh_l", 1, {0.1f, -0.03f, 0}}, {"calf_l", 9, {0, -0.43f, 0.01f}}, {"foot_l", 10, {0, -0.41f, -0.01f}},
        {"thigh_r", 1, {-0.1f, -0.03f, 0}}, {"calf_r", 12, {0, -0.43f, 0.01f}}, {"foot_r", 13, {0, -0.41f, -0.01f}},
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
} // namespace

int main() {
    const RiggedModel m = makeHumanoid();
    std::vector<glm::mat4> pose;
    double walk = 0.0, run = 0.0, ride = 0.0, blend = 0.0;
    for (int i = 0; i < 64; ++i) {
        const float ph = 6.2831853f * static_cast<float>(i) / 64.0f;
        rigEvaluatePose(m, -1, 0.1f * i, RigPoseWeights{0.35f, 1, 0, 0, 0, 0}, ph, pose);
        walk = std::max(walk, boneStretch(m, pose));
        rigEvaluatePose(m, -1, 0.1f * i, RigPoseWeights{0.15f, 0, 1, 0, 0, 0}, ph, pose);
        run = std::max(run, boneStretch(m, pose));
    }
    rigEvaluatePose(m, -1, 0.0f, RigPoseWeights{0, 0, 0, 0, 0, 1}, 0.0f, pose);
    ride = boneStretch(m, pose);
    check(walk < 1e-3, "walk: max bone length change", walk);
    check(run < 1e-3, "run: max bone length change", run);
    check(ride < 1e-3, "ride: max bone length change", ride);

#ifndef ANIM_TEST_BASELINE
    std::vector<glm::mat4> a, b, o;
    rigEvaluatePose(m, -1, 0.0f, RigPoseWeights{1, 0, 0, 0, 0, 0}, 0.0f, a);
    b = pose;
    for (int i = 0; i <= 10; ++i) {
        rigBlendPoses(m, a, b, 0.1f * i, o);
        blend = std::max(blend, boneStretch(m, o));
    }
    check(blend < 1e-3, "idle -> ride cross-fade: max bone length change", blend);

    const int foot = rigFindJoint(m, "foot_l");
    double ikErr = 0.0, ikStretch = 0.0, ikTilt = 0.0;
    for (int i = 0; i < 64; ++i) {
        const float ph = 6.2831853f * static_cast<float>(i) / 64.0f;
        rigEvaluatePose(m, -1, 0.0f, RigPoseWeights{0.35f, 1, 0, 0, 0, 0}, ph, pose);
        const glm::vec3 want = traversal::rigJointModelPosition(m, pose, foot) +
            glm::vec3(0.03f, 0.06f, 0.05f * std::sin(ph));
        const glm::mat3 r0(pose[static_cast<size_t>(foot)]);
        traversal::applyFootIk(m, pose, foot, want - traversal::rigJointModelPosition(m, pose, foot));
        const glm::mat3 r1(pose[static_cast<size_t>(foot)]);
        ikErr = std::max(ikErr, static_cast<double>(
            glm::distance(want, traversal::rigJointModelPosition(m, pose, foot))));
        ikStretch = std::max(ikStretch, boneStretch(m, pose));
        for (int c = 0; c < 3; ++c) ikTilt = std::max(ikTilt, static_cast<double>(glm::length(r1[c] - r0[c])));
    }
    check(ikErr < 0.004, "foot IK: worst target error (m)", ikErr);
    check(ikStretch < 1e-3, "foot IK: max bone length change", ikStretch);
    check(ikTilt < 1e-3, "foot IK: foot orientation change", ikTilt);
#endif
    std::printf("%s\n", failures == 0 ? "ALL PASS" : "FAILURES");
    return failures == 0 ? 0 : 1;
}
