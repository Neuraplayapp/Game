#include "first_person_hands.h"

#include <cmath>
#include <cstdio>
#include <string>

namespace {

int gChecks = 0;
int gFails = 0;

void check(bool ok, const char* name) {
    ++gChecks;
    if (!ok) {
        ++gFails;
        std::printf("  FAIL %s\n", name);
    }
}

bool finite3(const glm::vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

bool finite4(const glm::mat4& m) {
    for (int c = 0; c < 4; ++c) {
        for (int r = 0; r < 4; ++r) {
            if (!std::isfinite(m[c][r])) return false;
        }
    }
    return true;
}

bool finite3m(const glm::mat3& m) {
    for (int c = 0; c < 3; ++c) {
        for (int r = 0; r < 3; ++r) {
            if (!std::isfinite(m[c][r])) return false;
        }
    }
    return true;
}

} // namespace

int main() {
    using namespace fph;

    // ---- Tool specs -------------------------------------------------------
    const std::vector<ToolSpec>& specs = allToolSpecs();
    check(specs.size() >= 5, "tool spec count");
    for (const ToolSpec& s : specs) {
        check(glm::length(s.handleDir) > 0.5f, "tool handle dir length");
        check(s.viewScale > 0.1f && s.viewScale < 3.0f, "tool view scale range");
        check(s.durationSec > 0.1f, "tool duration positive");
        const glm::mat3 basis = toolBasisFromSpec(s);
        check(finite3m(basis), "tool basis finite");
        const float det = glm::determinant(basis);
        check(std::fabs(det - 1.0f) < 1e-3f, "tool basis orthonormal right-handed");
        const glm::vec3 yAxis(basis[1]);
        check(std::fabs(glm::dot(yAxis, glm::normalize(s.handleDir)) - 1.0f) < 1e-4f,
            "tool basis +Y follows handle");
    }
    check(toolSpec("pickaxe").key == "pickaxe", "pickaxe spec lookup");
    check(toolSpec("axe").key == "axe", "axe spec lookup");
    check(toolSpec("spade").key == "spade", "spade spec lookup");
    check(toolSpec("hammer").key == "hammer", "hammer spec lookup");
    check(toolSpec("sword").key == "sword", "sword spec lookup");
    check(toolSpec("does_not_exist").key == "pickaxe", "unknown tool falls back");

    // ---- Swing curve ------------------------------------------------------
    for (const ToolSpec& s : specs) {
        const float dur = s.durationSec;
        const SwingSample rest = evaluateSwing(s, -1.0f, dur);
        check(rest.tiltDeg == 0.0f && rest.push == 0.0f && rest.impact == 0.0f,
            "swing rest at negative time");
        const SwingSample start = evaluateSwing(s, 0.0f, dur);
        check(std::fabs(start.tiltDeg) < 1e-4f && std::fabs(start.push) < 1e-5f,
            "swing starts at rest");
        const float hitTime = dur * s.strikeFrac;
        const SwingSample hit = evaluateSwing(s, hitTime, dur);
        check(std::fabs(hit.tiltDeg - s.strikeTilt) < 3.0f, "swing strike tilt");
        check(std::fabs(hit.push - s.strikePush) < 1e-3f, "swing strike push");
        check(hit.impact > 0.9f, "swing impact bell peaks at strike");
        const SwingSample end = evaluateSwing(s, dur, dur);
        check(std::fabs(end.tiltDeg) < 1e-3f && std::fabs(end.yawDeg) < 1e-3f &&
            std::fabs(end.rollDeg) < 1e-3f && std::fabs(end.push) < 1e-4f &&
            std::fabs(end.drop) < 1e-4f, "swing returns to rest at end");
        float maxJump = 0.0f;
        SwingSample prev = evaluateSwing(s, 0.0f, dur);
        for (int i = 1; i <= 1000; ++i) {
            const float t = dur * static_cast<float>(i) / 1000.0f;
            const SwingSample cur = evaluateSwing(s, t, dur);
            maxJump = std::max(maxJump,
                std::fabs(cur.tiltDeg - prev.tiltDeg) + std::fabs(cur.yawDeg - prev.yawDeg) +
                std::fabs(cur.rollDeg - prev.rollDeg));
            check(cur.impact >= 0.0f && cur.impact <= 1.0f, "swing impact range");
            prev = cur;
        }
        check(maxJump < 3.0f, "swing curve continuous");
    }

    // ---- Two-bone IK ------------------------------------------------------
    {
        const glm::vec3 shoulder(0.0f, 0.0f, 0.0f);
        const glm::vec3 target(0.2f, -0.2f, -0.5f);
        const ArmIK ik = solveTwoBoneIK(shoulder, target, glm::vec3(0.5f, -0.8f, 0.2f),
            0.40f, 0.40f);
        check(ik.reached, "IK reachable flag");
        check(ik.reachError < 1e-4f, "IK reachable error zero");
        check(std::fabs(glm::distance(ik.elbow, shoulder) - 0.40f) < 1e-4f,
            "IK upper bone length");
        check(std::fabs(glm::distance(ik.wrist, ik.elbow) - 0.40f) < 1e-4f,
            "IK lower bone length");
        check(glm::distance(ik.wrist, target) < 1e-4f, "IK reaches target");
        const ArmIK farIK = solveTwoBoneIK(shoulder, glm::vec3(0.0f, 0.0f, -2.0f),
            glm::vec3(0.5f, -0.8f, 0.2f), 0.40f, 0.40f);
        check(!farIK.reached, "IK far target reports unreachable");
        check(farIK.reachError > 1.0f, "IK reach error magnitude");
        check(std::fabs(glm::distance(farIK.wrist, shoulder) - 0.80f) < 1e-3f,
            "IK fully extends on unreachable target");
        check(std::fabs(glm::distance(farIK.elbow, shoulder) - 0.40f) < 1e-3f &&
            std::fabs(glm::distance(farIK.wrist, farIK.elbow) - 0.40f) < 1e-3f,
            "IK preserves bone lengths when clamped");
    }

    // ---- Idle pose: aim agreement, sockets, curls -------------------------
    {
        HandAnimator anim;
        anim.reset();
        HandInput in;
        in.toolKey = "pickaxe";
        in.dt = 1.0f / 60.0f;
        HandFrame frame;
        for (int i = 0; i < 180; ++i) frame = anim.update(in);
        check(finite4(frame.toolLocal) && finite4(frame.rightHandLocal) &&
            finite4(frame.leftHandLocal), "idle matrices finite");
        check(frame.aimDot >= std::cos(1.0f * kDegToRad), "hand aim within 1 degree of view");
        check(frame.aimDot > 0.9998f, "hand aim dot near one");
        check(frame.twoHanded, "pickaxe two-handed");
        check(frame.rightCurl > 0.8f && frame.leftCurl > 0.8f, "two-handed grip curl");
        check(std::fabs(glm::determinant(glm::mat3(frame.rightHandLocal)) - 1.0f) < 1e-3f,
            "right hand socket rigid");
        check(std::fabs(glm::determinant(glm::mat3(frame.leftHandLocal)) - 1.0f) < 1e-3f,
            "left hand socket rigid");
        check(frame.rightGripLocal == glm::vec3(0.0f), "right grip at tool origin");
        check(std::fabs(frame.leftGripLocal.y -
            (toolSpec("pickaxe").leftGripY - toolSpec("pickaxe").rightGripY)) < 1e-5f,
            "left grip offset matches mesh grip spacing");
        check(glm::distance(frame.leftGripLocal, frame.rightGripLocal) > 0.1f,
            "hands separated on the handle");
        const float upperR = glm::distance(frame.rightElbowCam, frame.rightShoulderCam);
        const float lowerR = glm::distance(frame.rightWristCam, frame.rightElbowCam);
        check(std::fabs(upperR - 0.32f) < 1e-3f && std::fabs(lowerR - 0.33f) < 1e-3f,
            "right arm IK bone lengths preserved");
        const float upperL = glm::distance(frame.leftElbowCam, frame.leftShoulderCam);
        const float lowerL = glm::distance(frame.leftWristCam, frame.leftElbowCam);
        check(std::fabs(upperL - 0.32f) < 1e-3f && std::fabs(lowerL - 0.33f) < 1e-3f,
            "left arm IK bone lengths preserved");
        check(finite3(frame.rightWristCam) && finite3(frame.leftWristCam),
            "wrists finite");

        // One-handed tool: left hand relaxes open (no left grip).
        HandInput axeIn;
        axeIn.toolKey = "axe";
        axeIn.dt = 1.0f / 60.0f;
        HandAnimator axeAnim;
        HandFrame axeFrame;
        for (int i = 0; i < 60; ++i) axeFrame = axeAnim.update(axeIn);
        check(!axeFrame.twoHanded, "axe one-handed");
        check(axeFrame.leftCurl < 0.25f && axeFrame.rightCurl > 0.8f, "one-handed curls");
        check(axeFrame.leftGripLocal.y == 0.0f ||
            std::fabs(axeFrame.leftGripLocal.y - (toolSpec("axe").leftGripY -
                toolSpec("axe").rightGripY)) < 1e-5f, "one-handed grip spacing finite");
    }

    // ---- Locomotion / look / landing stay bounded and recover -------------
    {
        HandAnimator anim;
        HandInput in;
        in.toolKey = "spade";
        in.dt = 1.0f / 60.0f;
        in.walk = 1.0f;
        HandFrame f;
        for (int i = 0; i < 300; ++i) f = anim.update(in);
        check(finite4(f.toolLocal) && finite3(f.rightWristCam), "walk pose finite");
        check(std::fabs(f.toolLocal[3].x - toolSpec("spade").anchor.x) < 0.08f &&
            std::fabs(f.toolLocal[3].y - toolSpec("spade").anchor.y) < 0.20f &&
            std::fabs(f.toolLocal[3].z - toolSpec("spade").anchor.z) < 0.12f,
            "walk bob bounded around anchor");

        in.walk = 0.0f;
        in.run = 1.0f;
        for (int i = 0; i < 300; ++i) f = anim.update(in);
        check(finite4(f.toolLocal), "run pose finite");
        check(std::fabs(f.toolLocal[3].x - toolSpec("spade").anchor.x) < 0.10f &&
            std::fabs(f.toolLocal[3].y - (toolSpec("spade").anchor.y - 0.070f)) < 0.20f,
            "run bob bounded");

        in.run = 0.0f;
        in.lookYawRate = 2.5f;
        in.lookPitchRate = -1.5f;
        for (int i = 0; i < 120; ++i) f = anim.update(in);
        check(finite4(f.toolLocal), "look sway finite");
        in.lookYawRate = 0.0f;
        in.lookPitchRate = 0.0f;
        HandFrame settled;
        for (int i = 0; i < 240; ++i) settled = anim.update(in);
        HandFrame ref;
        HandAnimator refAnim;
        for (int i = 0; i < 240; ++i) ref = refAnim.update(in);
        check(glm::distance(glm::vec3(settled.toolLocal[3]), glm::vec3(ref.toolLocal[3])) < 0.004f,
            "look sway settles back to rest");

        HandInput landIn;
        landIn.toolKey = "spade";
        landIn.dt = 1.0f / 60.0f;
        landIn.landingImpulse = 1.0f;
        HandAnimator landAnim;
        HandFrame land = landAnim.update(landIn);
        const float restY = toolSpec("spade").anchor.y;
        bool dipped = false;
        for (int i = 0; i < 180; ++i) {
            landIn.landingImpulse = 0.0f;
            land = landAnim.update(landIn);
            if (land.toolLocal[3].y < restY - 0.004f) dipped = true;
        }
        check(dipped, "landing dips hands");
        check(std::fabs(land.toolLocal[3].y - restY) < 0.006f, "landing spring settles");
        check(glm::distance(glm::vec3(land.toolLocal[3]), toolSpec("spade").anchor) < 0.05f,
            "landing bounded near rest");
    }

    // ---- Swing through the animator returns to rest -----------------------
    {
        HandAnimator swingAnim;
        HandInput in;
        in.toolKey = "pickaxe";
        in.dt = 1.0f / 120.0f;
        HandFrame before;
        for (int i = 0; i < 30; ++i) before = swingAnim.update(in);
        const float dur = toolSpec("pickaxe").durationSec;
        HandFrame mid;
        float lastProgress = -1.0f;
        bool progressMonotonic = true;
        bool finiteAll = true;
        for (int i = 0; i <= 160; ++i) {
            in.swingTime = dur * static_cast<float>(i) / 160.0f;
            in.swingDuration = dur;
            mid = swingAnim.update(in);
            finiteAll = finiteAll && finite4(mid.toolLocal);
            if (mid.swingProgress < lastProgress - 1e-6f) progressMonotonic = false;
            lastProgress = mid.swingProgress;
        }
        check(finiteAll, "swing frames finite");
        check(progressMonotonic, "swing progress monotonic");
        check(lastProgress > 0.99f, "swing progress completed");
        in.swingTime = -1.0f;
        HandFrame after;
        for (int i = 0; i < 30; ++i) after = swingAnim.update(in);
        const float rotDot = glm::dot(glm::normalize(glm::vec3(before.toolLocal[0])),
            glm::normalize(glm::vec3(after.toolLocal[0])));
        check(rotDot > 0.9999f, "swing returns tool rotation to rest");
        check(glm::distance(glm::vec3(before.toolLocal[3]), glm::vec3(after.toolLocal[3])) < 0.004f,
            "swing returns tool position to rest");
        check(after.aimDot >= std::cos(1.0f * kDegToRad), "aim restored after swing");
    }

    // ---- Camera/world composition -----------------------------------------
    {
        const glm::vec3 camPos(10.0f, 2.0f, -5.0f);
        const glm::vec3 right(1.0f, 0.0f, 0.0f);
        const glm::vec3 up(0.0f, 1.0f, 0.0f);
        const glm::vec3 fwd(0.0f, 0.0f, 1.0f);
        const glm::mat4 ident = viewmodelWorldMatrix(camPos, right, up, fwd, glm::mat4(1.0f));
        const glm::vec3 viewDir = glm::normalize(glm::vec3(ident * glm::vec4(0.0f, 0.0f, -1.0f, 0.0f)));
        check(glm::dot(viewDir, fwd) > 0.9999f, "camera basis maps local -Z to forward");
        const ToolSpec& s = toolSpec("pickaxe");
        const glm::mat4 world = viewmodelWorldMatrix(camPos, right, up, fwd,
            restToolMatrix(s));
        const glm::vec3 origin(world[3]);
        const glm::vec3 expect = camPos + glm::vec3(s.anchor.x, s.anchor.y, -s.anchor.z);
        check(glm::distance(origin, expect) < 1e-4f, "world matrix places anchor in front");
    }

    std::printf("[hands-test] checks=%d failures=%d -> %s\n", gChecks, gFails,
        gFails == 0 ? "PASS" : "FAIL");
    return gFails == 0 ? 0 : 1;
}
