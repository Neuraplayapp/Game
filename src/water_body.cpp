#include "water_body.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <initializer_list>
#include <sstream>

namespace water {

namespace {

std::string lowerCopy(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool hasAny(const std::string& name, std::initializer_list<const char*> keys) {
    for (const char* key : keys) {
        if (name.find(key) != std::string::npos) return true;
    }
    return false;
}

} // namespace

bool Surface::inside(float x, float z) const {
    if (halfX <= 0.0f || halfZ <= 0.0f) return true;
    return std::fabs(x) <= halfX && std::fabs(z) <= halfZ;
}

float Surface::heightAt(float x, float z, float time) const {
    if (!enabled) return level;
    if (waveAmplitude <= 0.0f || waveLength <= 1e-4f) return level;
    const float k = 6.2831853f / waveLength;
    const float w1 = k * (x * 0.8f + z * 0.6f) - waveSpeed * k * time;
    const float w2 = k * (x * -0.6f + z * 0.8f) - waveSpeed * 1.7f * k * time + 1.3f;
    return level + waveAmplitude * (0.6f * std::sin(w1) + 0.4f * std::sin(w2));
}

float densityForAsset(const std::string& assetName) {
    const std::string n = lowerCopy(assetName);
    if (n.empty()) return 2400.0f;
    if (hasAny(n, {"barrel", "cask"})) return 600.0f;
    if (hasAny(n, {"thatch", "straw"})) return 220.0f;
    if (hasAny(n, {"wood", "plank", "timber", "beam", "crate", "chest", "stool", "table",
                   "bench", "door", "shutter", "ladder", "log", "splinter", "bowl", "boat",
                   "shield"})) {
        return 580.0f;
    }
    if (hasAny(n, {"iron", "steel", "metal", "anvil", "sword", "gate"})) return 7800.0f;
    if (hasAny(n, {"stone", "boulder", "rock", "cobble", "brick", "plaster", "slate", "tile",
                   "wall", "pillar", "ashlar", "arch"})) {
        return 2400.0f;
    }
    if (hasAny(n, {"glass"})) return 2500.0f;
    return 1200.0f; // earth/plaster-like default: sinks
}

bool floatable(const std::string& assetName) {
    return densityForAsset(assetName) < 850.0f;
}

FloatTarget floatTarget(const Surface& surface, float bodyHeight, float density, float time,
                        float phase) {
    FloatTarget out;
    out.height = std::max(bodyHeight, 0.05f);
    out.fraction = density / kWaterDensity;
    out.floats = out.fraction < 1.0f;
    if (!out.floats) {
        // Too dense: it rests on the bottom (caller leaves physics in charge).
        out.centerY = surface.level - out.height;
        return out;
    }
    // Centre height where the submerged volume fraction equals density / water.
    const float base = surface.level + out.height * (0.5f - out.fraction);
    const float bob = 0.04f * std::min(1.0f, out.height) * std::sin(time * 3.8f + phase);
    out.centerY = base + bob;
    return out;
}

void Swimmer::reset() {
    *this = Swimmer{};
}

bool Swimmer::update(const Surface& surface, float dt, const glm::vec3& foot, float terrainY,
                     float verticalInput, const SwimmerConfig& cfg) {
    justEntered = justExited = justSubmerged = justSurfaced = justDrowned = false;
    const float dtc = std::clamp(dt, 0.0f, 0.1f);
    const float level = surface.level;
    const bool deepWater = surface.enabled && surface.inside(foot.x, foot.z) &&
        terrainY < level - 0.25f;
    if (!inWater) {
        if (!deepWater || foot.y >= level - 0.12f) return false;
        inWater = true;
        justEntered = true;
        footY = foot.y;
        breath = 1.0f;
        submerged = footY + cfg.eyeHeight < level - 0.02f;
    }
    if (!deepWater) {
        inWater = false;
        justExited = true;
        submerged = false;
        underwater = 0.0f;
        drowning = false;
        return false;
    }
    const float surfaceFootY = level - cfg.draft;
    const float floorFootY = terrainY + 0.05f;
    const float deepestFootY = std::max(floorFootY, level - cfg.maxDiveDepth);
    const float topFootY = std::max(surfaceFootY, deepestFootY);
    if (verticalInput < -0.01f) {
        footY -= cfg.verticalSpeed * dtc;
    } else if (verticalInput > 0.01f) {
        footY += cfg.verticalSpeed * dtc;
    } else {
        // Buoyancy carries the swimmer back up to the surface draft.
        footY += (topFootY - footY) * std::min(1.0f, 2.5f * dtc);
    }
    footY = std::clamp(footY, deepestFootY, topFootY);
    const float headY = footY + cfg.eyeHeight;
    const bool wasSub = submerged;
    submerged = headY < level - 0.02f;
    if (submerged) {
        if (breath > 0.0f) {
            breath = std::max(0.0f, breath - dtc / std::max(cfg.breathSeconds, 0.1f));
            if (breath <= 0.0f) {
                drowning = true;
                justDrowned = true;
            }
        } else {
            drowning = true;
        }
        underwater = std::clamp((level - headY) / 1.2f, 0.0f, 1.0f);
        if (drowning) {
            // Out of breath: the swimmer is pushed up to the surface.
            footY = std::min(footY + cfg.verticalSpeed * 1.4f * dtc, topFootY);
        }
    } else {
        breath = std::min(1.0f, breath + dtc / std::max(cfg.recoverSeconds, 0.1f));
        underwater = 0.0f;
        drowning = false;
    }
    if (submerged && !wasSub) justSubmerged = true;
    if (!submerged && wasSub) justSurfaced = true;
    return true;
}

bool selfTest(std::string& report) {
    std::ostringstream out;
    bool pass = true;
    auto check = [&](const char* name, bool ok) {
        out << name << "=" << (ok ? 1 : 0) << " ";
        pass = pass && ok;
    };
    Surface surf;
    surf.enabled = true;
    surf.level = 3.0f;
    surf.waveAmplitude = 0.0f;
    surf.halfX = 12.0f;
    surf.halfZ = 12.0f;
    const float level = surf.level;

    // 1. Wood floats at the right submergence; stone and iron sink.
    const FloatTarget wood = floatTarget(surf, 1.0f, densityForAsset("wine_barrel_01"), 0.0f);
    const FloatTarget stone = floatTarget(surf, 1.0f, densityForAsset("boulder_01"), 0.0f);
    check("wood_float", wood.floats && std::fabs(wood.fraction - 0.6f) < 1e-4f &&
        std::fabs(wood.centerY - (level - 0.1f)) < 1e-4f && floatable("wine_barrel_01") &&
        !floatable("boulder_01") && !stone.floats && densityForAsset("iron_gate") > 7000.0f &&
        densityForAsset("stone_wall") > 2000.0f);

    // Waves are bounded and move with time.
    Surface wavy = surf;
    wavy.waveAmplitude = 0.05f;
    const float h0 = wavy.heightAt(0.0f, 0.0f, 0.0f);
    const float h1 = wavy.heightAt(1.3f, 0.7f, 0.8f);
    const float h1b = wavy.heightAt(1.3f, 0.7f, 0.8f);
    check("waves", std::fabs(h0 - level) <= 0.05f && std::fabs(h1 - level) <= 0.05f &&
        h1 == h1b && std::fabs(h1 - h0) > 1e-4f);

    // 2. Enter the pool, settle at the surface draft with the head above water.
    Swimmer swimmer;
    SwimmerConfig cfg;
    cfg.breathSeconds = 2.0f;
    cfg.recoverSeconds = 1.0f;
    const glm::vec3 footStart(0.0f, level - 0.4f, 0.0f);
    bool entered = swimmer.update(surf, 1.0f / 60.0f, footStart, 0.0f, 0.0f, cfg);
    const bool enterOk = entered && swimmer.inWater && swimmer.justEntered;
    for (int i = 0; i < 120; ++i) {
        swimmer.update(surf, 1.0f / 60.0f, glm::vec3(0.0f, swimmer.footY, 0.0f), 0.0f, 0.0f, cfg);
    }
    const bool settled = std::fabs(swimmer.footY - (level - cfg.draft)) < 0.03f &&
        !swimmer.submerged && swimmer.underwater == 0.0f;
    check("enter", enterOk && settled);

    // 3. Dive: feet sink, head goes under, the view factor rises, breath drains.
    bool justSubmerged = false;
    for (int i = 0; i < 120; ++i) {
        swimmer.update(surf, 1.0f / 60.0f, glm::vec3(0.0f, swimmer.footY, 0.0f), 0.0f, -1.0f, cfg);
        justSubmerged = justSubmerged || swimmer.justSubmerged;
    }
    check("dive", justSubmerged && swimmer.submerged && swimmer.underwater > 0.3f &&
        swimmer.breath < 1.0f && swimmer.footY < level - 1.2f);

    // 4. Out of breath: pushed back to the surface; breath recovers there.
    bool justDrowned = false;
    bool justSurfaced = false;
    for (int i = 0; i < 600; ++i) {
        const float input = swimmer.submerged ? -1.0f : 0.0f;
        swimmer.update(surf, 1.0f / 60.0f, glm::vec3(0.0f, swimmer.footY, 0.0f), 0.0f, input,
                       cfg);
        justDrowned = justDrowned || swimmer.justDrowned;
        justSurfaced = justSurfaced || swimmer.justSurfaced;
        if (justSurfaced && !swimmer.submerged && swimmer.breath > 0.98f) break;
    }
    check("breath", justDrowned && justSurfaced && !swimmer.submerged && swimmer.breath > 0.98f &&
        !swimmer.drowning);

    // 5. Ascending with input and swimming out of the pool leaves the water state.
    const glm::vec3 shore(20.0f, swimmer.footY, 0.0f);
    const bool stillSwimming = swimmer.update(surf, 1.0f / 60.0f, shore, 0.0f, 0.0f, cfg);
    check("exit", !stillSwimming && !swimmer.inWater && swimmer.justExited &&
        swimmer.underwater == 0.0f);

    out << "-> " << (pass ? "PASS" : "FAIL");
    report = out.str();
    return pass;
}

} // namespace water
