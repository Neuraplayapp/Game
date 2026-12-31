#include "block_align.h"

#include <cmath>
#include <cstdio>
#include <limits>
#include <vector>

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

const float kPi = 3.14159265358979323846f;

bool near(float a, float b, float eps = 1e-4f) {
    return std::fabs(a - b) <= eps;
}

bool finite3(const glm::vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

} // namespace

int main() {
    using namespace blockalign;

    // ---- Yaw helpers -------------------------------------------------------
    check(near(quantizeYaw(89.0f * kPi / 180.0f) * 180.0f / kPi, 90.0f, 0.01f),
        "yaw 89 snaps to 90");
    check(near(quantizeYaw(44.0f * kPi / 180.0f), 0.0f, 1e-4f), "yaw 44 snaps to 0");
    check(near(quantizeYaw(-46.0f * kPi / 180.0f) * 180.0f / kPi, -90.0f, 0.01f),
        "yaw -46 snaps to -90");
    check(near(quantizeYaw(120.0f * kPi / 180.0f, 45.0f) * 180.0f / kPi, 135.0f, 0.01f),
        "yaw 45 step snaps to 135");
    check(std::fabs(wrapRad(3.0f * kPi)) <= kPi + 1e-5f, "wrap range");
    const glm::vec3 fwd0 = forwardFromYaw(0.0f);
    check(near(fwd0.x, 0.0f) && near(fwd0.y, 0.0f) && near(fwd0.z, 1.0f),
        "yaw 0 forward is +Z");
    const glm::vec3 fwd90 = forwardFromYaw(0.5f * kPi);
    check(near(fwd90.x, 1.0f) && near(fwd90.z, 0.0f), "yaw 90 forward is +X");
    check(near(yawFromForward(glm::vec3(0.0f, 0.0f, 1.0f)), 0.0f), "yaw from +Z");
    check(near(yawFromForward(glm::vec3(1.0f, 0.0f, 0.0f)), 0.5f * kPi), "yaw from +X");
    for (int i = 0; i < 16; ++i) {
        const float yaw = -3.0f + 0.4f * static_cast<float>(i);
        const float back = yawFromForward(forwardFromYaw(yaw));
        check(near(wrapRad(back - yaw), 0.0f, 1e-4f), "yaw forward round trip");
    }

    // ---- Projected half extents -------------------------------------------
    {
        BlockBox b;
        b.halfExtents = glm::vec3(1.0f, 2.0f, 0.5f);
        b.yawRad = 0.0f;
        check(near(halfExtentAlong(b, glm::vec3(1, 0, 0)), 1.0f), "half extent along X");
        check(near(halfExtentAlong(b, glm::vec3(0, 1, 0)), 2.0f), "half extent along Y");
        check(near(halfExtentAlong(b, glm::vec3(0, 0, 1)), 0.5f), "half extent along Z");
        b.yawRad = 0.5f * kPi;
        check(near(halfExtentAlong(b, glm::vec3(1, 0, 0)), 0.5f), "rotated half extent X");
        check(near(halfExtentAlong(b, glm::vec3(0, 0, 1)), 1.0f), "rotated half extent Z");
        const glm::vec3 n = faceNormalWorld(b, glm::vec3(0, 0, 1));
        check(near(n.x, 1.0f) && near(n.z, 0.0f), "rotated face normal");
    }

    // ---- Face-to-face snap -------------------------------------------------
    {
        BlockBox target;
        target.center = glm::vec3(0.0f, 0.0f, 0.0f);
        target.halfExtents = glm::vec3(1.0f, 1.0f, 1.0f);
        BlockBox moving;
        moving.center = glm::vec3(4.0f, -2.0f, 7.0f);
        moving.halfExtents = glm::vec3(0.5f, 0.5f, 0.5f);
        const float eps = 0.002f;
        const FaceSnap top = snapFaceToFace(moving, target, glm::vec3(0, 1, 0), eps);
        check(top.valid, "top snap valid");
        check(near(top.position.x, 0.0f) && near(top.position.y, 1.502f) &&
            near(top.position.z, 0.0f), "top snap position");
        check(near(top.gap, eps), "top snap gap equals epsilon");
        check(near(top.yawRad, target.yawRad), "top snap inherits target yaw");
        check(near(top.normal.y, 1.0f), "top snap normal");
        check(near(top.contactPoint.y, 1.001f), "top snap contact point");
        const FaceSnap side = snapFaceToFace(moving, target, glm::vec3(1, 0, 0), eps);
        check(near(side.position.x, 1.502f) && near(side.position.y, 0.0f),
            "side snap position");
        const FaceSnap neg = snapFaceToFace(moving, target, glm::vec3(-1, 0, 0), eps);
        check(near(neg.position.x, -1.502f), "negative side snap position");
        // Different starting position gives the same snapped placement.
        moving.center = glm::vec3(-9.0f, 5.0f, 2.0f);
        const FaceSnap again = snapFaceToFace(moving, target, glm::vec3(0, 1, 0), eps);
        check(near(again.position.x, top.position.x) && near(again.position.y, top.position.y) &&
            near(again.position.z, top.position.z), "snap independent of start position");
        // Rotated target: local +Z face points along world +X at yaw 90.
        target.yawRad = 0.5f * kPi;
        const FaceSnap rotated = snapFaceToFace(moving, target, glm::vec3(0, 0, 1), eps);
        check(near(rotated.normal.x, 1.0f), "rotated face normal +X");
        check(near(rotated.position.x, 1.502f) && near(rotated.position.z, 0.0f),
            "rotated face snap position");
        check(near(rotated.gap, eps), "rotated gap equals epsilon");
        // Negative epsilon clamps to zero (flush contact).
        const FaceSnap flush = snapFaceToFace(moving, target, glm::vec3(0, 1, 0), -1.0f);
        check(flush.gap >= -1e-6f && flush.gap <= 1e-6f, "negative epsilon clamps flush");
        // Zero normal falls back to +Y.
        const FaceSnap zeroN = snapFaceToFace(moving, target, glm::vec3(0.0f), eps);
        check(zeroN.valid && finite3(zeroN.position), "zero normal fallback valid");
    }

    // ---- Flush bay row -----------------------------------------------------
    {
        RowSpec row;
        row.count = 5;
        row.bayWidth = 2.0f;
        row.bayDepth = 0.4f;
        row.bayHeight = 3.0f;
        row.epsilon = 0.002f;
        row.lineStart = glm::vec3(10.0f, 5.0f, -3.0f);
        row.lineDir = glm::vec3(0.0f, 0.0f, 1.0f);
        row.baseBottomY = 1.25f;
        const std::vector<BlockBox> bays = alignBaysAlongLine(row);
        check(bays.size() == 5u, "row count");
        bool allFinite = true;
        for (size_t i = 0; i < bays.size(); ++i) {
            const BlockBox& b = bays[i];
            allFinite = allFinite && finite3(b.center);
            const glm::mat3 rot = rotationY(b.yawRad);
            const glm::vec3 localX = glm::normalize(glm::vec3(rot[0]));
            const glm::vec3 localZ = glm::normalize(glm::vec3(rot[2]));
            check(glm::dot(localX, row.lineDir) > 0.9999f, "bay local X follows line");
            check(std::fabs(glm::dot(localZ, row.lineDir)) < 1e-4f,
                "bay local Z perpendicular to line");
            check(std::fabs(localZ.y) < 1e-5f && std::fabs(localX.y) < 1e-5f,
                "bay stays upright");
            check(near(b.center.y, row.baseBottomY + 0.5f * row.bayHeight),
                "bay bottom on shared baseline");
            check(near(b.halfExtents.x, 1.0f) && near(b.halfExtents.y, 1.5f) &&
                near(b.halfExtents.z, 0.2f), "bay half extents");
            if (i > 0) {
                const BlockBox& prev = bays[i - 1u];
                const glm::vec3 d = b.center - prev.center;
                const float along = glm::dot(d, row.lineDir);
                check(near(along, row.bayWidth + row.epsilon), "bay spacing flush");
                const glm::vec3 perp = d - row.lineDir * along;
                check(glm::length(perp) < 1e-4f, "bay centres collinear");
                // Faces: prev +X face meets next -X face with epsilon gap.
                const float prevFace = glm::dot(prev.center, row.lineDir) + row.bayWidth * 0.5f;
                const float nextFace = glm::dot(b.center, row.lineDir) - row.bayWidth * 0.5f;
                check(near(nextFace - prevFace, row.epsilon), "bay face gap equals epsilon");
            }
        }
        check(allFinite, "row centres finite");
        // Diagonal row direction.
        row.lineDir = glm::vec3(1.0f, 0.0f, -1.0f);
        const std::vector<BlockBox> diagonal = alignBaysAlongLine(row);
        const glm::vec3 dir = glm::normalize(row.lineDir);
        check(diagonal.size() == 5u, "diagonal row count");
        for (size_t i = 0; i < diagonal.size(); ++i) {
            const glm::vec3 localX = glm::normalize(glm::vec3(rotationY(diagonal[i].yawRad)[0]));
            check(glm::dot(localX, dir) > 0.9999f, "diagonal bay local X follows line");
        }
        row.count = 0;
        check(alignBaysAlongLine(row).empty(), "empty row");
        row.count = 3;
        row.lineDir = glm::vec3(0.0f, 5.0f, 0.0f); // vertical input flattens
        const std::vector<BlockBox> flat = alignBaysAlongLine(row);
        check(flat.size() == 3u && finite3(flat[1].center), "vertical row direction fallback");
    }

    // ---- Ground snap -------------------------------------------------------
    {
        const float flat[4] = {1.0f, 1.0f, 1.0f, 1.0f};
        const GroundSnap g = snapBaseToGround(flat, 4, 0.5f, 0.02f);
        check(g.ok, "flat ground ok");
        check(near(g.lowestSample, 1.0f) && near(g.highestSample, 1.0f), "flat samples");
        check(near(g.slope, 0.0f), "flat slope zero");
        check(near(g.sinkMargin, 0.02f), "min sink honoured");
        check(near(g.baseY, 0.98f), "flat base Y sunk");

        const float slope[4] = {-0.2f, 0.0f, 0.3f, 0.7f};
        const GroundSnap s = snapBaseToGround(slope, 4, 1.0f, 0.02f);
        check(s.ok, "slope ground ok");
        check(near(s.lowestSample, -0.2f) && near(s.highestSample, 0.7f), "slope samples");
        check(near(s.slope, 0.45f), "slope rise ratio");
        check(near(s.sinkMargin, 0.45f * 0.65f + 0.01f), "slope sink margin formula");
        check(s.baseY <= s.lowestSample - s.sinkMargin + 1e-5f, "base under lowest sample");
        check(s.baseY < s.lowestSample, "sloped base sinks below lowest");

        const float nanValue = std::numeric_limits<float>::quiet_NaN();
        const float mixed[5] = {nanValue, 2.0f, 2.5f, nanValue, 1.5f};
        const GroundSnap m = snapBaseToGround(mixed, 5, 1.0f);
        check(m.ok && near(m.lowestSample, 1.5f) && near(m.highestSample, 2.5f),
            "non-finite samples skipped");
        const float allNan[2] = {nanValue, nanValue};
        check(!snapBaseToGround(allNan, 2, 1.0f).ok, "all non-finite rejected");
        check(!snapBaseToGround(nullptr, 4, 1.0f).ok, "null samples rejected");
        check(!snapBaseToGround(flat, 0, 1.0f).ok, "zero samples rejected");
        const GroundSnap tiny = snapBaseToGround(flat, 4, 0.0f, 0.05f);
        check(tiny.ok && near(tiny.sinkMargin, 0.05f) && std::isfinite(tiny.slope),
            "tiny footprint finite");
    }

    std::printf("[block-align-test] checks=%d failures=%d -> %s\n", gChecks, gFails,
        gFails == 0 ? "PASS" : "FAIL");
    return gFails == 0 ? 0 : 1;
}
