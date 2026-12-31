#include "surface_blend.h"

#include <cmath>
#include <cstdio>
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

bool finite3(const glm::vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

bool inRange(float v, float lo, float hi) {
    return std::isfinite(v) && v >= lo && v <= hi;
}

} // namespace

int main() {
    using namespace blend;

    // ---- Pond rock: emergent, grounded, blended ---------------------------
    {
        RockPondInput in;
        in.baseCenter = glm::vec3(4.0f, 0.0f, -2.0f);
        in.height = 1.0f;
        in.radius = 0.6f;
        in.waterLevel = 0.0f;
        in.bedHeight = -0.8f;
        in.slopeRise = 0.25f;
        in.targetEmerge = 0.25f;
        const RockPondSeat seat = seatRockInPond(in);
        check(seat.inWater, "pond rock in water");
        check(seat.bottomY <= in.bedHeight - 0.039f, "pond rock grounded below bed");
        check(seat.topY > in.waterLevel, "pond rock emerges");
        check(std::fabs(seat.emerge - (seat.topY - in.waterLevel)) < 1e-5f,
            "emerge matches top-water");
        check(std::fabs(seat.emergeFraction - seat.emerge / in.height) < 1e-4f,
            "emerge fraction consistent");
        check(inRange(seat.emergeFraction, 0.0f, 1.0f), "emerge fraction range");
        check(inRange(seat.submergedFraction, 0.0f, 1.0f), "submerged fraction range");
        check(std::fabs(seat.wetlineLocalY - (in.waterLevel - seat.bottomY)) < 1e-4f,
            "wetline local height from water");
        check(seat.wetBand > 0.0f && seat.wetBand <= 0.5f * in.height, "wet band range");
        check(seat.foamRadius > in.radius, "foam ring wider than rock");
        check(inRange(seat.mossBias, 0.0f, 1.0f) && seat.mossBias >= 0.3f - 1e-4f,
            "pond moss bias range");
        check(seat.sinkMargin > 0.0f, "slope sink margin");
        check(std::fabs(seat.colliderMin.x - (in.baseCenter.x - in.radius)) < 1e-5f &&
            std::fabs(seat.colliderMax.x - (in.baseCenter.x + in.radius)) < 1e-5f &&
            std::fabs(seat.colliderMin.z - (in.baseCenter.z - in.radius)) < 1e-5f,
            "collider matches footprint");
        check(std::fabs(seat.colliderMin.y - seat.bottomY) < 1e-5f &&
            std::fabs(seat.colliderMax.y - seat.topY) < 1e-5f,
            "collider vertical extent matches visible rock");
    }

    // ---- Shallow water: target emergence honoured within bounds -----------
    {
        RockPondInput in;
        in.height = 1.2f;
        in.radius = 0.5f;
        in.waterLevel = 0.0f;
        in.bedHeight = -0.55f; // rock can reach the surface
        in.slopeRise = 0.10f;
        in.targetEmerge = 0.30f;
        const RockPondSeat seat = seatRockInPond(in);
        check(seat.inWater, "shallow water rock in water");
        // target 30% of 1.2 = 0.36 m; bottom = -0.84; ground floor = -0.55 - margin,
        // so the rock reaches its required depth only if the bed is deep enough.
        check(seat.topY >= in.bedHeight, "rock top above bed");
        check(seat.emergeFraction <= 0.65f + 1e-4f, "emerge clamped to max");
        check(seat.bottomY <= in.bedHeight - seat.sinkMargin + 1e-5f,
            "bottom respects sink margin");
    }

    // ---- Deep water: rock cannot emerge, still grounded -------------------
    {
        RockPondInput in;
        in.height = 0.6f;
        in.radius = 0.4f;
        in.waterLevel = 0.0f;
        in.bedHeight = -2.0f;
        in.targetEmerge = 0.30f;
        const RockPondSeat seat = seatRockInPond(in);
        check(seat.inWater, "deep water flagged");
        check(seat.emerge == 0.0f && seat.emergeFraction == 0.0f,
            "deep water rock fully submerged");
        check(std::fabs(seat.submergedFraction - 1.0f) < 1e-5f,
            "deep water submerged fraction one");
        check(seat.wetlineLocalY == in.height, "deep water wetline at top");
        check(seat.bottomY <= in.bedHeight, "deep water rock still grounded");
        check(seat.foamRadius > 0.0f, "deep water foam radius positive");
    }

    // ---- Dry rock: no wet band, grounded on the lowest sample --------------
    {
        RockPondInput in;
        in.height = 1.0f;
        in.radius = 0.5f;
        in.waterLevel = -3.0f;
        in.bedHeight = 0.20f;
        in.slopeRise = 0.30f;
        const RockPondSeat seat = seatRockInPond(in);
        check(!seat.inWater, "dry rock flagged");
        check(seat.bottomY <= in.bedHeight - 0.039f, "dry rock grounded");
        check(seat.wetlineLocalY > in.height, "dry rock wetline hidden above top");
        check(seat.foamRadius == 0.0f && seat.submergedFraction == 0.0f,
            "dry rock has no foam");
        check(seat.topY - seat.bottomY == in.height, "dry rock height preserved");
        check(seat.sinkMargin > 0.25f * in.slopeRise, "dry rock slope margin");
    }

    // ---- Degenerate inputs stay finite -------------------------------------
    {
        RockPondInput in;
        in.height = 0.0f;
        in.radius = 0.0f;
        in.bedHeight = 0.0f;
        in.waterLevel = 0.0f;
        in.slopeRise = -5.0f;
        const RockPondSeat seat = seatRockInPond(in);
        check(std::isfinite(seat.bottomY) && std::isfinite(seat.topY) &&
            std::isfinite(seat.foamRadius), "degenerate rock finite");
        check(seat.topY > seat.bottomY, "degenerate rock has positive height");
    }

    // ---- Root ring: outward, buried, blended, deterministic ---------------
    {
        RootAttachInput in;
        in.treeBase = glm::vec3(2.0f, 3.0f, -4.0f);
        in.trunkRadius = 0.45f;
        in.count = 5;
        in.seed = 7u;
        in.rootLength = 1.4f;
        in.rootThickness = 0.16f;
        in.flareHeight = 0.40f;
        in.soilSink = 0.07f;
        in.slopeDrop = 0.10f;
        const std::vector<RootTransform> roots = attachRootsToTree(in);
        check(roots.size() == 5u, "root count matches");
        const std::vector<RootTransform> roots2 = attachRootsToTree(in);
        bool deterministic = roots2.size() == roots.size();
        for (size_t i = 0; i < roots.size() && deterministic; ++i) {
            deterministic = roots[i].position == roots2[i].position &&
                roots[i].blendEnd == roots2[i].blendEnd &&
                roots[i].direction == roots2[i].direction;
        }
        check(deterministic, "root ring deterministic");
        for (size_t i = 0; i < roots.size(); ++i) {
            const RootTransform& r = roots[i];
            const glm::vec3 flatBase(in.treeBase.x, 0.0f, in.treeBase.z);
            const glm::vec3 flatPos(r.position.x, 0.0f, r.position.z);
            const glm::vec3 radial = flatPos - flatBase;
            check(finite3(r.position) && finite3(r.blendEnd) && finite3(r.direction),
                "root transform finite");
            check(std::fabs(glm::length(r.direction) - 1.0f) < 1e-5f,
                "root direction unit");
            check(std::fabs(r.direction.y) < 1e-5f, "root direction horizontal");
            check(glm::dot(r.direction, radial) > 0.0f, "root points outward");
            check(std::fabs(glm::length(radial) - in.trunkRadius * 0.92f) < 1e-4f,
                "root starts at trunk surface");
            check(r.blendEnd.y < r.position.y, "root dives into soil");
            check(glm::dot(glm::vec3(r.blendEnd.x - r.position.x, 0.0f,
                r.blendEnd.z - r.position.z), r.direction) > r.length * 0.5f,
                "root runs outward to soil");
            check(std::fabs(r.pitchDeg - std::atan2(r.blendEnd.y - r.position.y,
                glm::length(glm::vec2(r.blendEnd.x - r.position.x,
                    r.blendEnd.z - r.position.z))) * 57.29578f) < 0.05f,
                "root pitch matches end drop");
            check(r.pitchDeg < 0.0f, "root pitch negative");
            check(r.embedDepth >= in.soilSink - 1e-5f, "root embed depth >= soil sink");
            check(inRange(r.blendBand, 0.06f, 0.40f), "root blend band range");
            check(r.thickness > 0.0f && r.length > 0.0f, "root dimensions positive");
            check(r.flareAngleDeg > 0.0f && r.flareAngleDeg < 90.0f, "root flare angle range");
        }
        // Adjacent roots evenly spaced around the ring.
        if (roots.size() >= 2u) {
            for (size_t i = 0; i < roots.size(); ++i) {
                const RootTransform& a = roots[i];
                const RootTransform& b = roots[(i + 1u) % roots.size()];
                const float dot = glm::clamp(glm::dot(a.direction, b.direction), -1.0f, 1.0f);
                const float ang = std::acos(dot);
                const float ideal = 2.0f * 3.14159265f / static_cast<float>(roots.size());
                check(ang > ideal * 0.6f && ang < ideal * 1.4f, "root spacing even");
            }
        }
    }

    // ---- Root edge cases ---------------------------------------------------
    {
        RootAttachInput in;
        in.count = 0;
        check(attachRootsToTree(in).empty(), "zero roots returns empty");
        in.count = 99;
        check(attachRootsToTree(in).size() == 8u, "root count clamped to eight");
        in.count = 3;
        in.trunkRadius = 0.0f;
        in.rootLength = 0.0f;
        in.groundNormal = glm::vec3(0.0f);
        const std::vector<RootTransform> roots = attachRootsToTree(in);
        bool finite = roots.size() == 3u;
        for (const RootTransform& r : roots) {
            finite = finite && finite3(r.position) && finite3(r.blendEnd);
        }
        check(finite, "degenerate roots finite");
    }

    // ---- Contact weights ---------------------------------------------------
    {
        const ContactWeights dry = contactWeights(1.0f, 0.12f, 1.0f, 0.25f, 0.5f);
        check(dry.wet < 0.01f && dry.silt < 0.01f && dry.foam < 0.01f,
            "dry surface has no water blend");
        const ContactWeights atWater = contactWeights(0.0f, 0.12f, 0.0f, 0.25f, 0.5f);
        check(atWater.wet > 0.99f, "wet at waterline");
        check(atWater.moss > 0.5f, "moss at ground contact");
        check(atWater.foam > 0.3f, "foam near waterline");
        const ContactWeights under = contactWeights(-0.5f, 0.12f, -0.1f, 0.25f, 0.2f);
        check(under.wet > 0.99f && under.silt > 0.99f, "submerged rock wet and silty");
        const ContactWeights above = contactWeights(0.5f, 0.12f, 0.5f, 0.25f, 0.8f);
        check(above.wet < 0.01f && above.moss < 0.01f, "above bands no blend");
        bool ranges = true;
        for (int i = 0; i < 32; ++i) {
            const float h = -1.0f + 2.0f * static_cast<float>(i) / 31.0f;
            const ContactWeights c = contactWeights(h * 0.4f, 0.12f, h * 0.3f, 0.2f,
                static_cast<float>(i) / 31.0f);
            ranges = ranges && inRange(c.wet, 0.0f, 1.0f) && inRange(c.moss, 0.0f, 1.0f) &&
                inRange(c.silt, 0.0f, 1.0f) && inRange(c.foam, 0.0f, 1.0f);
        }
        check(ranges, "contact weights bounded");
    }

    std::printf("[surface-blend-test] checks=%d failures=%d -> %s\n", gChecks, gFails,
        gFails == 0 ? "PASS" : "FAIL");
    return gFails == 0 ? 0 : 1;
}
