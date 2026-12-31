#include "surface_blend.h"

#include <algorithm>
#include <cmath>

namespace blend {
namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kRadToDeg = 180.0f / kPi;

uint32_t mixHash(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

} // namespace

float smoothStep(float edge0, float edge1, float x) {
    if (std::fabs(edge1 - edge0) < 1e-6f) return x >= edge1 ? 1.0f : 0.0f;
    float t = (x - edge0) / (edge1 - edge0);
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

RockPondSeat seatRockInPond(const RockPondInput& in) {
    RockPondSeat out;
    const float h = std::max(in.height, 0.01f);
    const float r = std::max(in.radius, 0.01f);
    const float slopeRise = std::max(in.slopeRise, 0.0f);
    const float bed = in.bedHeight;
    const float water = in.waterLevel;
    // Downhill rim must stay below the lowest bed sample under the footprint.
    out.sinkMargin = std::min(0.45f * h,
        std::max(0.04f * h, 0.25f * slopeRise + 0.03f * r));
    const float groundFloor = bed - out.sinkMargin;
    out.wetBand = std::clamp(in.wetBand, 0.01f, 0.50f * h);
    out.inWater = water > bed;

    if (!out.inWater) {
        out.bottomY = groundFloor;
        out.topY = out.bottomY + h;
        out.emerge = std::max(0.0f, out.topY - water);
        out.emergeFraction = std::clamp(out.emerge / h, 0.0f, 1.0f);
        out.submergedFraction = 0.0f;
        // Keep the wetline above the rock so a dry rock gets no water band.
        out.wetlineLocalY = h + out.wetBand;
        out.foamRadius = 0.0f;
        out.mossBias = std::clamp(in.mossBias * 0.6f, 0.0f, 1.0f);
    } else {
        float lo = std::clamp(in.minEmerge, 0.0f, 1.0f);
        float hi = std::clamp(in.maxEmerge, 0.0f, 1.0f);
        if (lo > hi) std::swap(lo, hi);
        const float targetFrac = std::clamp(in.targetEmerge, lo, hi);
        // Bottom needed to put the top at water + targetFrac * height.
        const float requiredBottom = water + targetFrac * h - h;
        // Never float: the rock always reaches the bed (minus the sink margin).
        out.bottomY = std::min(requiredBottom, groundFloor);
        out.topY = out.bottomY + h;
        if (out.topY <= water + 1e-4f) {
            // Water deeper than the rock: fully submerged, no emergent cap.
            out.emerge = 0.0f;
            out.emergeFraction = 0.0f;
            out.submergedFraction = 1.0f;
            out.wetlineLocalY = h;
            out.foamRadius = r * 1.25f;
        } else {
            out.emerge = out.topY - water;
            out.emergeFraction = std::clamp(out.emerge / h, 0.0f, 1.0f);
            const float submergedHeight = std::clamp(water - out.bottomY, 0.0f, h);
            out.submergedFraction = submergedHeight / h;
            out.wetlineLocalY = submergedHeight;
            out.foamRadius = r * (1.0f + 0.35f * out.submergedFraction);
        }
        out.mossBias = std::clamp(in.mossBias + 0.30f * (1.0f - out.emergeFraction),
            0.0f, 1.0f);
    }

    out.colliderMin = glm::vec3(in.baseCenter.x - r, out.bottomY, in.baseCenter.z - r);
    out.colliderMax = glm::vec3(in.baseCenter.x + r, out.topY, in.baseCenter.z + r);
    return out;
}

std::vector<RootTransform> attachRootsToTree(const RootAttachInput& in) {
    std::vector<RootTransform> out;
    const int count = std::clamp(in.count, 0, 8);
    if (count == 0) return out;
    const float trunkRadius = std::max(in.trunkRadius, 0.01f);
    const float rootLength = std::max(in.rootLength, 0.05f);
    const float rootThickness = std::max(in.rootThickness, 0.005f);
    const float flareHeight = std::max(in.flareHeight, 0.0f);
    const float soilSink = std::max(in.soilSink, 0.0f);
    const float slopeDrop = std::max(in.slopeDrop, 0.0f);
    glm::vec3 n = in.groundNormal;
    if (glm::dot(n, n) < 1e-6f) n = glm::vec3(0.0f, 1.0f, 0.0f);
    n = glm::normalize(n);

    uint32_t state = mixHash(in.seed * 2654435761u + 0x9E3779B9u);
    auto nextUnit = [&state]() -> float {
        state = mixHash(state + 0x9E3779B9u);
        return static_cast<float>(state & 0xFFFFFFu) / 16777216.0f;
    };

    const float step = 2.0f * kPi / static_cast<float>(count);
    const float baseYaw = nextUnit() * 2.0f * kPi;
    out.reserve(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) {
        // Even ring with a small jitter so roots never look machine-spaced.
        const float jitter = (nextUnit() - 0.5f) * 0.30f * step;
        const float yaw = baseYaw + static_cast<float>(i) * step + jitter;
        const glm::vec3 dir(std::cos(yaw), 0.0f, std::sin(yaw));
        const float len = rootLength * (0.85f + 0.30f * nextUnit());
        const float thickness = rootThickness * (0.80f + 0.40f * nextUnit());
        // Terrain drop along this radial direction from the ground normal.
        const float terrainDrop = std::max(0.0f,
            glm::dot(n, dir) / std::max(n.y, 0.20f) * len);
        const float totalDrop = (soilSink + slopeDrop) * (len / rootLength) + terrainDrop;
        const float startY = in.treeBase.y + flareHeight * 0.55f;
        const glm::vec3 start = in.treeBase + dir * (trunkRadius * 0.92f) +
            glm::vec3(0.0f, flareHeight * 0.55f, 0.0f);
        const float run = trunkRadius * 0.08f + len;
        const glm::vec3 end = start + dir * run - glm::vec3(0.0f, startY - in.treeBase.y, 0.0f) -
            glm::vec3(0.0f, totalDrop, 0.0f);

        RootTransform rt;
        rt.position = start;
        rt.direction = dir;
        rt.blendStart = start;
        rt.blendEnd = end;
        rt.yawDeg = std::atan2(dir.x, dir.z) * kRadToDeg;
        rt.pitchDeg = std::atan2(end.y - start.y, run) * kRadToDeg;
        rt.length = len;
        rt.thickness = thickness;
        rt.embedDepth = soilSink + std::max(0.0f, in.treeBase.y - end.y);
        rt.blendBand = std::clamp(thickness * 0.9f, 0.06f, 0.40f);
        rt.flareAngleDeg = std::atan2(flareHeight,
            std::max(trunkRadius + len, 0.05f)) * kRadToDeg;
        out.push_back(rt);
    }
    return out;
}

ContactWeights contactWeights(float heightAboveWater, float wetBand,
                              float heightAboveGround, float contactBand, float noise) {
    ContactWeights out;
    const float band = std::max(wetBand, 1e-3f);
    const float contact = std::max(contactBand, 1e-3f);
    const float n = std::clamp(noise, 0.0f, 1.0f);
    out.wet = 1.0f - smoothStep(0.0f, band, heightAboveWater);
    out.silt = 1.0f - smoothStep(-0.35f * band, 0.65f * band, heightAboveWater);
    out.foam = smoothStep(-0.10f * band, 0.0f, heightAboveWater) *
        (1.0f - smoothStep(0.0f, 0.45f * band, heightAboveWater));
    const float groundMoss = 1.0f - smoothStep(0.0f, contact, heightAboveGround);
    out.moss = std::clamp(groundMoss * (0.75f + 0.25f * n) +
        0.25f * out.wet, 0.0f, 1.0f);
    return out;
}

} // namespace blend
