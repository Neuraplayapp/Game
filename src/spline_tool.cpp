#include "spline_tool.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace spline_tool {

namespace {

constexpr int kDensePerSegment = 24;
constexpr float kCos1Deg = 0.9998477f; // dot product limit for a 1 degree heading tolerance

glm::vec2 catmullRom(const glm::vec2& p0, const glm::vec2& p1, const glm::vec2& p2,
                     const glm::vec2& p3, float t) {
    const float t2 = t * t;
    const float t3 = t2 * t;
    return 0.5f * ((2.0f * p1) + (p2 - p0) * t +
        (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * t2 +
        (3.0f * p1 - p0 - 3.0f * p2 + p3) * t3);
}

struct DenseCurve {
    std::vector<glm::vec2> pos;
    std::vector<float> dist;
};

DenseCurve buildDense(const std::vector<glm::vec2>& points) {
    DenseCurve d;
    if (points.size() < 2u) return d;
    const int n = static_cast<int>(points.size());
    for (int i = 0; i + 1 < n; ++i) {
        const glm::vec2& p0 = points[static_cast<size_t>(std::max(i - 1, 0))];
        const glm::vec2& p1 = points[static_cast<size_t>(i)];
        const glm::vec2& p2 = points[static_cast<size_t>(i + 1)];
        const glm::vec2& p3 = points[static_cast<size_t>(std::min(i + 2, n - 1))];
        for (int s = 0; s <= kDensePerSegment; ++s) {
            if (i > 0 && s == 0) continue; // shared joint between segments
            const float t = static_cast<float>(s) / static_cast<float>(kDensePerSegment);
            const glm::vec2 p = catmullRom(p0, p1, p2, p3, t);
            float dist = 0.0f;
            if (!d.pos.empty()) dist = d.dist.back() + glm::distance(d.pos.back(), p);
            d.pos.push_back(p);
            d.dist.push_back(dist);
        }
    }
    return d;
}

glm::vec2 tangentAtDense(const DenseCurve& d, size_t i) {
    const size_t a = i > 0 ? i - 1 : i;
    const size_t b = i + 1 < d.pos.size() ? i + 1 : i;
    glm::vec2 t = d.pos[b] - d.pos[a];
    const float len = glm::length(t);
    if (len < 1e-6f) return glm::vec2(1.0f, 0.0f);
    return t / len;
}

Sample sampleAtDense(const DenseCurve& d, float distance) {
    Sample s;
    s.distance = distance;
    if (d.pos.empty()) return s;
    const float total = d.dist.back();
    const float clamped = std::clamp(distance, 0.0f, total);
    size_t hi = static_cast<size_t>(
        std::upper_bound(d.dist.begin(), d.dist.end(), clamped) - d.dist.begin());
    if (hi == 0) hi = 1;
    if (hi >= d.pos.size()) hi = d.pos.size() - 1;
    const size_t lo = hi - 1;
    const float segLen = d.dist[hi] - d.dist[lo];
    const float f = segLen > 1e-6f ? (clamped - d.dist[lo]) / segLen : 0.0f;
    s.pos = glm::mix(d.pos[lo], d.pos[hi], std::clamp(f, 0.0f, 1.0f));
    if (segLen > 1e-6f) {
        s.tangent = (d.pos[hi] - d.pos[lo]) / segLen;
    } else {
        s.tangent = tangentAtDense(d, hi);
    }
    s.distance = clamped;
    return s;
}

} // namespace

std::vector<Sample> sampleSpline(const std::vector<glm::vec2>& points, float spacing,
                                 float startOffset) {
    std::vector<Sample> out;
    if (points.size() < 2u || spacing <= 1e-4f) return out;
    const DenseCurve dense = buildDense(points);
    if (dense.pos.empty()) return out;
    const float total = dense.dist.back();
    if (total <= 1e-4f) return out;
    const float start = std::max(startOffset, 0.0f);
    for (int i = 0; i < 8192; ++i) {
        const float distance = start + spacing * static_cast<float>(i);
        if (distance > total + 1e-4f) break;
        out.push_back(sampleAtDense(dense, std::min(distance, total)));
    }
    return out;
}

std::vector<PiecePlacement> fencePlacements(const std::vector<glm::vec2>& points,
    float pieceLength, float spacing,
    const std::function<float(float, float)>& heightAt) {
    std::vector<PiecePlacement> out;
    if (points.size() < 2u || pieceLength <= 1e-4f || spacing <= 1e-4f || !heightAt) return out;
    const float half = pieceLength * 0.5f;
    const float probe = pieceLength * 0.45f;
    const std::vector<Sample> stations = sampleSpline(points, spacing, half);
    out.reserve(stations.size());
    for (const Sample& s : stations) {
        PiecePlacement p;
        p.pos = s.pos;
        p.baseY = heightAt(s.pos.x, s.pos.y);
        // Engine yaw convention: R_y(yaw) maps local +X to (cos(yaw), -sin(yaw)) in XZ.
        p.yawDeg = glm::degrees(std::atan2(-s.tangent.y, s.tangent.x));
        const float ahead = heightAt(s.pos.x + s.tangent.x * probe, s.pos.y + s.tangent.y * probe);
        const float behind = heightAt(s.pos.x - s.tangent.x * probe, s.pos.y - s.tangent.y * probe);
        // Engine roll: R_z(roll) lifts local +X, so positive roll raises the tangent end.
        p.rollDeg = glm::degrees(std::atan2(ahead - behind, 2.0f * probe));
        p.distance = s.distance;
        out.push_back(p);
    }
    return out;
}

std::vector<RoadDab> roadDabs(const std::vector<glm::vec2>& points, float width,
    float spacing, const std::function<float(float, float)>& heightAt) {
    std::vector<RoadDab> out;
    if (points.size() < 2u || width <= 1e-4f || spacing <= 1e-4f || !heightAt) return out;
    const float radius = width * 0.5f + 0.40f; // feathered edge overlap
    const std::vector<Sample> stations = sampleSpline(points, spacing, spacing * 0.5f);
    out.reserve(stations.size());
    for (const Sample& s : stations) {
        RoadDab d;
        d.center = glm::vec3(s.pos.x, heightAt(s.pos.x, s.pos.y), s.pos.y);
        d.radius = radius;
        d.distance = s.distance;
        out.push_back(d);
    }
    return out;
}

glm::vec2 nearestTangent(const std::vector<glm::vec2>& points, glm::vec2 pos) {
    const DenseCurve dense = buildDense(points);
    glm::vec2 best(1.0f, 0.0f);
    if (dense.pos.size() < 2u) return best;
    float bestD = 1e30f;
    for (size_t i = 0; i + 1u < dense.pos.size(); ++i) {
        const glm::vec2 a = dense.pos[i];
        const glm::vec2 ab = dense.pos[i + 1u] - a;
        const float len2 = glm::dot(ab, ab);
        if (len2 < 1e-10f) continue;
        const float t = std::clamp(glm::dot(pos - a, ab) / len2, 0.0f, 1.0f);
        const glm::vec2 proj = a + ab * t;
        const float d = glm::distance(proj, pos);
        if (d < bestD) {
            bestD = d;
            best = ab / std::sqrt(len2);
        }
    }
    return best;
}

bool selfTest(std::string& report) {
    // Synthetic terrain that rises along +X and undulates along Z so both the
    // straight and curved spline cases have real slope to follow.
    auto heightAt = [](float x, float z) {
        return 0.25f * x + 0.08f * z + 0.60f * std::sin(z * 0.35f);
    };

    bool ok = true;
    auto fail = [&](const char* why) {
        ok = false;
        std::printf("[spline-pure] FAIL %s\n", why);
    };

    // Straight road/fence: (0,0) -> (10,0), pieces are 1 m long.
    const std::vector<glm::vec2> line = {{0.0f, 0.0f}, {10.0f, 0.0f}};
    const std::vector<Sample> samples = sampleSpline(line, 1.0f, 0.5f);
    if (samples.size() != 10u) fail("straight sample count");
    float maxPosErr = 0.0f;
    float maxSpacingErr = 0.0f;
    float minTangentDot = 1.0f;
    for (size_t i = 0; i < samples.size(); ++i) {
        maxPosErr = std::max(maxPosErr, std::fabs(samples[i].pos.x - (0.5f + static_cast<float>(i))));
        maxPosErr = std::max(maxPosErr, std::fabs(samples[i].pos.y));
        minTangentDot = std::min(minTangentDot, glm::dot(samples[i].tangent, glm::vec2(1.0f, 0.0f)));
        if (i > 0) {
            const float step = glm::distance(samples[i].pos, samples[i - 1].pos);
            maxSpacingErr = std::max(maxSpacingErr, std::fabs(step - 1.0f));
        }
    }
    if (maxPosErr > 0.02f) fail("straight station position");
    if (maxSpacingErr > 0.02f) fail("straight station spacing");
    if (minTangentDot < kCos1Deg) fail("straight tangent");

    const std::vector<PiecePlacement> fence = fencePlacements(line, 1.0f, 1.0f, heightAt);
    if (fence.size() != 10u) fail("fence piece count");
    float minHeadingDot = 1.0f;
    float maxBaseErr = 0.0f;
    float expectedRoll = glm::degrees(std::atan(0.25f));
    float maxRollErr = 0.0f;
    for (size_t i = 0; i < fence.size(); ++i) {
        const PiecePlacement& p = fence[i];
        const glm::vec2 axis(std::cos(glm::radians(p.yawDeg)), -std::sin(glm::radians(p.yawDeg)));
        minHeadingDot = std::min(minHeadingDot, glm::dot(axis, glm::vec2(1.0f, 0.0f)));
        maxBaseErr = std::max(maxBaseErr, std::fabs(p.baseY - heightAt(p.pos.x, p.pos.y)));
        maxRollErr = std::max(maxRollErr, std::fabs(p.rollDeg - expectedRoll));
        if (i > 0 && p.baseY <= fence[i - 1].baseY) fail("fence follows rising ground");
    }
    if (minHeadingDot < kCos1Deg) fail("fence heading");
    if (maxBaseErr > 1e-4f) fail("fence base height");
    if (maxRollErr > 0.5f) fail("fence slope tilt");

    // Curved spline (0,0) -> (4,3) -> (8,0): station spacing stays even and the
    // heading turns with the curve.
    const std::vector<glm::vec2> curve = {{0.0f, 0.0f}, {4.0f, 3.0f}, {8.0f, 0.0f}};
    const std::vector<Sample> curved = sampleSpline(curve, 1.0f, 0.5f);
    if (curved.size() < 8u) fail("curved sample count");
    float maxCurveSpacingErr = 0.0f;
    float curveTurn = 1.0f;
    for (size_t i = 1; i < curved.size(); ++i) {
        const float step = glm::distance(curved[i].pos, curved[i - 1].pos);
        maxCurveSpacingErr = std::max(maxCurveSpacingErr, std::fabs(step - 1.0f));
    }
    if (curved.size() >= 2u) {
        curveTurn = glm::dot(curved.front().tangent, curved.back().tangent);
    }
    if (maxCurveSpacingErr > 0.08f) fail("curved station spacing");
    if (curveTurn > 0.90f) fail("curved heading turns");
    const std::vector<PiecePlacement> curvedFence = fencePlacements(curve, 1.0f, 1.0f, heightAt);
    float minCurveHeadingDot = 1.0f;
    for (const PiecePlacement& p : curvedFence) {
        const glm::vec2 axis(std::cos(glm::radians(p.yawDeg)), -std::sin(glm::radians(p.yawDeg)));
        const glm::vec2 tangent = nearestTangent(curve, p.pos);
        minCurveHeadingDot = std::min(minCurveHeadingDot, glm::dot(axis, tangent));
    }
    if (curvedFence.empty() || minCurveHeadingDot < kCos1Deg) fail("curved fence heading");

    // Road stroke: dabs sit on the terrain and overlap so the strip has no gaps.
    const float width = 2.4f;
    const std::vector<RoadDab> dabs = roadDabs(line, width, 0.9f, heightAt);
    if (dabs.size() < 10u) fail("road dab count");
    float maxRoadBaseErr = 0.0f;
    float maxGap = 0.0f;
    for (size_t i = 0; i < dabs.size(); ++i) {
        maxRoadBaseErr = std::max(maxRoadBaseErr,
            std::fabs(dabs[i].center.y - heightAt(dabs[i].center.x, dabs[i].center.z)));
        if (i > 0) {
            const float gap = glm::distance(dabs[i].center, dabs[i - 1].center);
            maxGap = std::max(maxGap, gap);
        }
    }
    if (maxRoadBaseErr > 1e-4f) fail("road dab on terrain");
    if (!dabs.empty() && dabs.front().radius < width * 0.5f) fail("road dab radius");
    if (!dabs.empty() && maxGap > dabs.front().radius) fail("road dab overlap");

    report = "samples=" + std::to_string(samples.size()) + " fence=" + std::to_string(fence.size()) +
        " curved=" + std::to_string(curvedFence.size()) + " road=" + std::to_string(dabs.size()) +
        " spacingErr=" + std::to_string(maxSpacingErr).substr(0, 5) +
        " headingDot=" + std::to_string(minHeadingDot).substr(0, 7) +
        " curveHeadingDot=" + std::to_string(minCurveHeadingDot).substr(0, 7) +
        " baseErr=" + std::to_string(maxBaseErr).substr(0, 4) +
        " tiltErr=" + std::to_string(maxRollErr).substr(0, 4) +
        " overlap=" + std::to_string(maxGap).substr(0, 5);
    return ok;
}

} // namespace spline_tool
