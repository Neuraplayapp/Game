#include "block_align.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>

namespace blockalign {
namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 2.0f * kPi;

glm::vec3 safeNorm(const glm::vec3& v, const glm::vec3& fallback) {
    const float l = glm::length(v);
    return l > 1e-7f ? v / l : fallback;
}

} // namespace

glm::mat3 rotationY(float yawRad) {
    return glm::mat3(glm::rotate(glm::mat4(1.0f), yawRad, glm::vec3(0.0f, 1.0f, 0.0f)));
}

float wrapRad(float a) {
    a = std::fmod(a + kPi, kTwoPi);
    if (a < 0.0f) a += kTwoPi;
    return a - kPi;
}

float quantizeYaw(float yawRad, float stepDeg) {
    const float step = std::max(stepDeg, 0.001f) * kPi / 180.0f;
    return wrapRad(std::round(yawRad / step) * step);
}

glm::vec3 forwardFromYaw(float yawRad) {
    return glm::vec3(std::sin(yawRad), 0.0f, std::cos(yawRad));
}

float yawFromForward(const glm::vec3& forward) {
    if (forward.x * forward.x + forward.z * forward.z < 1e-8f) return 0.0f;
    return std::atan2(forward.x, forward.z);
}

float halfExtentAlong(const BlockBox& box, const glm::vec3& worldDir) {
    const glm::vec3 dir = safeNorm(worldDir, glm::vec3(0.0f, 1.0f, 0.0f));
    const glm::mat3 rot = rotationY(box.yawRad);
    const glm::vec3 h(std::fabs(box.halfExtents.x), std::fabs(box.halfExtents.y),
        std::fabs(box.halfExtents.z));
    return std::fabs(glm::dot(dir, glm::vec3(rot[0]))) * h.x +
        std::fabs(glm::dot(dir, glm::vec3(rot[1]))) * h.y +
        std::fabs(glm::dot(dir, glm::vec3(rot[2]))) * h.z;
}

glm::vec3 faceNormalWorld(const BlockBox& box, const glm::vec3& localFaceNormal) {
    const glm::vec3 n = safeNorm(localFaceNormal, glm::vec3(0.0f, 1.0f, 0.0f));
    return safeNorm(rotationY(box.yawRad) * n, glm::vec3(0.0f, 1.0f, 0.0f));
}

FaceSnap snapFaceToFace(const BlockBox& moving, const BlockBox& target,
                        const glm::vec3& targetLocalFaceNormal, float epsilon) {
    FaceSnap out;
    const float eps = std::max(epsilon, 0.0f);
    const glm::vec3 localN = glm::length(targetLocalFaceNormal) > 1e-6f
        ? targetLocalFaceNormal : glm::vec3(0.0f, 1.0f, 0.0f);
    const glm::vec3 n = faceNormalWorld(target, localN);
    out.yawRad = target.yawRad;
    out.normal = n;
    BlockBox placed = moving;
    placed.yawRad = target.yawRad;
    const float targetHalf = halfExtentAlong(target, n);
    const float movingHalf = halfExtentAlong(placed, n);
    const glm::vec3 targetFace = target.center + n * targetHalf;
    out.contactPoint = targetFace + n * (0.5f * eps);
    out.position = target.center + n * (targetHalf + movingHalf + eps);
    out.gap = glm::dot(out.position - target.center, n) - (targetHalf + movingHalf);
    out.valid = std::isfinite(out.position.x) && std::isfinite(out.position.y) &&
        std::isfinite(out.position.z) && std::isfinite(out.gap);
    return out;
}

std::vector<BlockBox> alignBaysAlongLine(const RowSpec& spec) {
    std::vector<BlockBox> out;
    const int count = std::clamp(spec.count, 0, 4096);
    if (count == 0) return out;
    const glm::vec3 dir = safeNorm(glm::vec3(spec.lineDir.x, 0.0f, spec.lineDir.z),
        glm::vec3(1.0f, 0.0f, 0.0f));
    const float width = std::max(spec.bayWidth, 0.01f);
    const float depth = std::max(spec.bayDepth, 0.01f);
    const float height = std::max(spec.bayHeight, 0.01f);
    const float eps = std::max(spec.epsilon, 0.0f);
    // Local +X (cos yaw, 0, -sin yaw) must equal dir.
    const float yaw = std::atan2(-dir.z, dir.x);
    const float step = width + eps;
    out.reserve(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) {
        const float offset = static_cast<float>(i) * step;
        BlockBox b;
        b.center = glm::vec3(spec.lineStart.x, spec.baseBottomY + 0.5f * height,
            spec.lineStart.z) + dir * offset;
        b.halfExtents = glm::vec3(0.5f * width, 0.5f * height, 0.5f * depth);
        b.yawRad = yaw;
        out.push_back(b);
    }
    return out;
}

GroundSnap snapBaseToGround(const float* samples, int count, float footprintRadius,
                            float minSink) {
    GroundSnap out;
    if (samples == nullptr || count <= 0) return out;
    float lo = 0.0f;
    float hi = 0.0f;
    int finite = 0;
    for (int i = 0; i < count; ++i) {
        const float v = samples[i];
        if (!std::isfinite(v)) continue;
        if (finite == 0) {
            lo = v;
            hi = v;
        } else {
            lo = std::min(lo, v);
            hi = std::max(hi, v);
        }
        ++finite;
    }
    if (finite == 0) return out;
    const float r = std::max(footprintRadius, 0.01f);
    out.lowestSample = lo;
    out.highestSample = hi;
    out.slope = (hi - lo) / (2.0f * r);
    out.sinkMargin = std::clamp(std::max(minSink, out.slope * r * 0.65f + 0.01f),
        0.0f, 0.60f);
    out.baseY = lo - out.sinkMargin;
    out.ok = true;
    return out;
}

} // namespace blockalign
