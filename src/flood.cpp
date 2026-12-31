// L16c flooding: rising level, fast-water damage, current push and foam.
#include "flood.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace flood {
namespace {

float normalizedDirX(float dirX, float dirZ, float& outZ) {
    const float len = std::sqrt(dirX * dirX + dirZ * dirZ);
    if (len < 1e-5f) {
        outZ = 0.0f;
        return 1.0f;
    }
    outZ = dirZ / len;
    return dirX / len;
}

} // namespace

void start(State& s, float startLevel, float targetLevel, float riseRate, float flowSpeed,
           float dirX, float dirZ) {
    s.enabled = true;
    s.level = startLevel;
    s.targetLevel = targetLevel;
    s.riseRate = std::max(riseRate, 0.001f);
    s.drainRate = std::max(riseRate, 0.001f);
    s.flowSpeed = std::max(flowSpeed, 0.0f);
    s.flowDirX = normalizedDirX(dirX, dirZ, s.flowDirZ);
    s.elapsed = 0.0f;
    s.reached = std::fabs(targetLevel - startLevel) < 1e-4f;
}

void stop(State& s) {
    s.enabled = false;
    s.flowSpeed = 0.0f;
    s.reached = false;
}

void setTarget(State& s, float targetLevel, float riseRate) {
    s.targetLevel = targetLevel;
    if (riseRate > 0.0f) {
        s.riseRate = riseRate;
        s.drainRate = riseRate;
    }
    s.reached = std::fabs(s.targetLevel - s.level) < 1e-4f;
}

bool advance(State& s, float dt) {
    if (!s.enabled || !(dt > 0.0f)) return false;
    s.elapsed += dt;
    constexpr float kSnap = 1e-4f; // snap/settle tolerance against float drift
    const float delta = s.targetLevel - s.level;
    if (std::fabs(delta) <= kSnap) {
        s.level = s.targetLevel;
        s.reached = true;
        return false;
    }
    const float rate = delta > 0.0f ? s.riseRate : s.drainRate;
    const float step = rate * dt;
    // Floating-point rounding can carry the level a hair past the target.
    if (std::fabs(delta) <= step + kSnap) {
        s.level = s.targetLevel;
        s.reached = true;
    } else {
        s.level += delta > 0.0f ? step : -step;
        s.reached = false;
    }
    return true;
}

float depthAt(const State& s, float groundY) {
    if (!s.enabled) return 0.0f;
    return std::max(0.0f, s.level - groundY);
}

float damagePerSecond(float flowSpeed) {
    if (!(flowSpeed > kDamageSpeed)) return 0.0f;
    return (flowSpeed - kDamageSpeed) * kDamagePerExcess;
}

glm::vec3 pushVelocity(const State& s, float depth) {
    if (!s.enabled || depth <= kMinPushDepth || !(s.flowSpeed > 0.0f)) {
        return glm::vec3(0.0f);
    }
    // Deeper water carries a body faster, up to the full flow fraction.
    const float depthScale = std::clamp((depth - kMinPushDepth) / 1.0f, 0.25f, 1.0f);
    const float speed = s.flowSpeed * kPushScale * depthScale;
    return glm::vec3(s.flowDirX * speed, 0.0f, s.flowDirZ * speed);
}

float foam(const State& s, float x, float z, float groundY) {
    if (!s.enabled) return 0.0f;
    const float depth = depthAt(s, groundY);
    if (depth <= 0.0f) return 0.0f;
    const float edge = 1.0f - std::clamp(depth / 0.6f, 0.0f, 1.0f); // shallow rushing edge
    const float fast = std::clamp((s.flowSpeed - 0.4f) / 3.0f, 0.0f, 1.0f);
    // Diagonal flow bands so the foam is not uniform across the pool.
    const float band = 0.5f + 0.5f * std::sin((x * s.flowDirX + z * s.flowDirZ) * 2.1f +
        s.elapsed * (2.0f + s.flowSpeed));
    const float factor = std::clamp((fast * 0.7f + edge * 0.5f) * (0.65f + 0.35f * band), 0.0f, 1.0f);
    return factor;
}

int levelStep(float level) {
    return static_cast<int>(std::floor(level / kLogStep + 1e-3f));
}

bool selfTest(std::string& report) {
    bool ok = true;

    // 1. Rise: monotonic, clamped at target, reports change, reached flag set.
    int riseOk = 1;
    {
        State s;
        start(s, 0.5f, 3.0f, 2.0f, 3.6f);
        if (!s.enabled || std::fabs(s.level - 0.5f) > 1e-6f || s.reached) riseOk = 0;
        float prev = s.level;
        int changed = 0;
        for (int i = 0; i < 20; ++i) {
            const bool moved = advance(s, 0.1f);
            if (moved) {
                ++changed;
                if (s.level < prev - 1e-6f) riseOk = 0;
                prev = s.level;
            }
            if (s.level > 3.0f + 1e-6f) riseOk = 0;
        }
        if (!s.reached || std::fabs(s.level - 3.0f) > 1e-4f || changed < 10) riseOk = 0;
        if (advance(s, 0.1f)) riseOk = 0; // steady at target
    }
    if (!riseOk) ok = false;

    // 2. Drain back and stop: lower target drains at rate, stop disables flow.
    int drainOk = 1;
    {
        State s;
        start(s, 2.0f, 0.5f, 1.0f, 2.0f);
        for (int i = 0; i < 30; ++i) advance(s, 0.1f);
        if (!s.reached || std::fabs(s.level - 0.5f) > 1e-4f) drainOk = 0;
        setTarget(s, 4.0f, 0.5f);
        for (int i = 0; i < 4; ++i) advance(s, 0.5f); // 0.5 -> 1.5
        if (std::fabs(s.level - 1.5f) > 1e-4f) drainOk = 0;
        stop(s);
        if (s.enabled || s.flowSpeed != 0.0f || advance(s, 1.0f)) drainOk = 0;
        if (depthAt(s, 0.0f) != 0.0f) drainOk = 0;
    }
    if (!drainOk) ok = false;

    // 3. Depth, fast-water damage threshold and current push.
    int waterOk = 1;
    {
        State s;
        start(s, 1.2f, 1.2f, 1.0f, 3.2f, 0.0f, 2.0f); // dir normalised to +Z
        if (std::fabs(depthAt(s, 0.2f) - 1.0f) > 1e-5f) waterOk = 0;
        if (depthAt(s, 2.0f) != 0.0f) waterOk = 0;
        if (damagePerSecond(0.0f) != 0.0f || damagePerSecond(kDamageSpeed) != 0.0f) waterOk = 0;
        if (std::fabs(damagePerSecond(3.2f) - 26.0f) > 1e-4f) waterOk = 0;
        const glm::vec3 shallow = pushVelocity(s, 0.2f);
        if (shallow.x != 0.0f || shallow.z != 0.0f) waterOk = 0;
        const glm::vec3 deep = pushVelocity(s, 2.0f);
        if (std::fabs(deep.z - 3.2f * kPushScale) > 1e-4f || std::fabs(deep.x) > 1e-6f) waterOk = 0;
        if (std::fabs(s.flowDirZ - 1.0f) > 1e-6f || std::fabs(s.flowDirX) > 1e-6f) waterOk = 0;
        // Foam: dry ground 0, fast water on a shallow edge above deep centre.
        if (foam(s, 0.0f, 0.0f, 2.0f) != 0.0f) waterOk = 0;
        const float edgeFoam = foam(s, 0.0f, 0.0f, 1.0f);
        const float deepFoam = foam(s, 0.0f, 0.0f, -2.0f);
        if (!(edgeFoam > 0.15f && edgeFoam > deepFoam)) waterOk = 0;
    }
    if (!waterOk) ok = false;

    // 4. Level step helper for change logging / Lua flood events.
    int stepOk = 1;
    {
        if (levelStep(0.0f) != 0 || levelStep(0.24f) != 0 || levelStep(0.25f) != 1 ||
            levelStep(-0.3f) != -2) {
            stepOk = 0;
        }
    }
    if (!stepOk) ok = false;

    char buf[160];
    std::snprintf(buf, sizeof(buf), "rise=%d drain=%d water=%d step=%d",
        riseOk, drainOk, waterOk, stepOk);
    report = buf;
    return ok && riseOk && drainOk && waterOk && stepOk;
}

} // namespace flood
