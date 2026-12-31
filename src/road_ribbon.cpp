#include "road_ribbon.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace road {
namespace {

constexpr float kStep = 0.30f;       // along the path, finer than the terrain voxels
constexpr float kLift = 0.045f;      // above the ground, clears meshing error
constexpr float kCrown = 0.035f;     // middle higher than the edges, like a worn road
constexpr float kSkirtOut = 0.22f;   // the side strip slopes down into the soil
constexpr float kSkirtDown = 0.22f;
constexpr int kAcross = 8;           // cells across the driving surface

glm::vec2 catmull(const glm::vec2& a, const glm::vec2& b, const glm::vec2& c, const glm::vec2& d,
                  float t) {
    const float t2 = t * t;
    const float t3 = t2 * t;
    return 0.5f * (2.0f * b + (c - a) * t + (2.0f * a - 5.0f * b + 4.0f * c - d) * t2 +
        (3.0f * b - a - 3.0f * c + d) * t3);
}

} // namespace

std::vector<glm::vec2> samplePath(const std::vector<glm::vec2>& control, float step) {
    std::vector<glm::vec2> pts;
    for (const glm::vec2& p : control) {
        if (pts.empty() || glm::distance(pts.back(), p) > 0.02f) pts.push_back(p);
    }
    if (pts.size() < 2u) return {};
    std::vector<glm::vec2> dense;
    for (size_t i = 0; i + 1u < pts.size(); ++i) {
        const glm::vec2 a = pts[i == 0 ? 0 : i - 1u];
        const glm::vec2 b = pts[i];
        const glm::vec2 c = pts[i + 1u];
        const glm::vec2 d = pts[std::min(i + 2u, pts.size() - 1u)];
        const int n = std::max(4, static_cast<int>(glm::distance(b, c) / 0.05f));
        for (int k = 0; k < n; ++k) {
            dense.push_back(catmull(a, b, c, d, static_cast<float>(k) / static_cast<float>(n)));
        }
    }
    dense.push_back(pts.back());
    float total = 0.0f;
    for (size_t i = 1; i < dense.size(); ++i) total += glm::distance(dense[i - 1u], dense[i]);
    const int count = std::max(1, static_cast<int>(std::lround(total / std::max(step, 0.05f))));
    std::vector<glm::vec2> out;
    out.reserve(static_cast<size_t>(count) + 1u);
    out.push_back(dense.front());
    float walked = 0.0f;
    size_t seg = 1;
    for (int k = 1; k < count; ++k) {
        const float target = total * static_cast<float>(k) / static_cast<float>(count);
        while (seg < dense.size() &&
               walked + glm::distance(dense[seg - 1u], dense[seg]) < target) {
            walked += glm::distance(dense[seg - 1u], dense[seg]);
            ++seg;
        }
        const size_t s = std::min(seg, dense.size() - 1u);
        const float len = std::max(glm::distance(dense[s - 1u], dense[s]), 1e-5f);
        out.push_back(glm::mix(dense[s - 1u], dense[s], std::clamp((target - walked) / len, 0.0f, 1.0f)));
    }
    out.push_back(dense.back());
    return out;
}

Ribbon buildRibbon(const RoadDecl& decl, const HeightFn& height) {
    Ribbon out;
    const std::vector<glm::vec2> path = samplePath(decl.points, kStep);
    if (path.size() < 2u || !height) return out;
    const float half = std::max(decl.width * 0.5f, 0.2f);
    const float repeat = std::max(decl.uvMeters, 0.1f);
    const int cols = kAcross + 3; // surface columns plus a skirt column on each side
    const size_t rows = path.size();
    std::vector<glm::vec3> pos(rows * static_cast<size_t>(cols));
    std::vector<glm::vec2> uv(pos.size());
    glm::vec2 side(1.0f, 0.0f);
    for (size_t r = 0; r < rows; ++r) {
        const glm::vec2 a = path[r == 0 ? 0 : r - 1u];
        const glm::vec2 b = path[std::min(r + 1u, rows - 1u)];
        const glm::vec2 dir = b - a;
        const float len = glm::length(dir);
        if (len > 1e-5f) side = glm::vec2(-dir.y, dir.x) / len;
        if (r > 0) out.length += glm::distance(path[r - 1u], path[r]);
        for (int c = 0; c < cols; ++c) {
            const bool skirt = c == 0 || c == cols - 1;
            float u = static_cast<float>(c - 1) / static_cast<float>(kAcross) * 2.0f - 1.0f;
            float across = std::clamp(u, -1.0f, 1.0f) * half;
            if (c == 0) across = -half - kSkirtOut;
            if (c == cols - 1) across = half + kSkirtOut;
            const glm::vec2 p = path[r] + side * across;
            u = std::clamp(u, -1.0f, 1.0f);
            const float y = height(p.x, p.y) +
                (skirt ? -kSkirtDown : kLift + kCrown * (1.0f - u * u));
            const size_t i = r * static_cast<size_t>(cols) + static_cast<size_t>(c);
            pos[i] = glm::vec3(p.x, y, p.y);
            uv[i] = glm::vec2(across, out.length) / repeat;
        }
    }
    // The ends dip under the ground as well, so the road never stops on a step.
    for (int c = 0; c < cols; ++c) {
        pos[static_cast<size_t>(c)].y -= kSkirtDown;
        pos[(rows - 1u) * static_cast<size_t>(cols) + static_cast<size_t>(c)].y -= kSkirtDown;
    }
    auto at = [&](size_t r, int c) -> const glm::vec3& {
        return pos[r * static_cast<size_t>(cols) + static_cast<size_t>(std::clamp(c, 0, cols - 1))];
    };
    out.vertices.resize(pos.size());
    out.boundsMin = out.boundsMax = pos.front();
    for (size_t r = 0; r < rows; ++r) {
        for (int c = 0; c < cols; ++c) {
            const size_t i = r * static_cast<size_t>(cols) + static_cast<size_t>(c);
            // Shade the driving surface as one plane; the skirt must not darken its rim.
            const int cl = std::clamp(c, 1, cols - 2);
            const size_t r0 = r <= 1u ? std::min<size_t>(1u, rows - 1u) : r - 1u;
            const size_t r1 = r + 2u >= rows ? (rows >= 2u ? rows - 2u : 0u) : r + 1u;
            const glm::vec3 along = r1 > r0 ? at(r1, cl) - at(r0, cl) : at(rows - 1u, cl) - at(0u, cl);
            const glm::vec3 acrossDir = at(r, std::min(cl + 1, cols - 2)) - at(r, std::max(cl - 1, 1));
            glm::vec3 n = glm::cross(along, acrossDir);
            const float nl = glm::length(n);
            n = nl > 1e-8f ? n / nl : glm::vec3(0.0f, 1.0f, 0.0f);
            if (n.y < 0.0f) n = -n;
            Vertex& v = out.vertices[i];
            v = Vertex{};
            for (int k = 0; k < 3; ++k) {
                v.position[k] = pos[i][k];
                v.normal[k] = n[k];
            }
            v.uv[0] = uv[i].x;
            v.uv[1] = uv[i].y;
            out.boundsMin = glm::min(out.boundsMin, pos[i]);
            out.boundsMax = glm::max(out.boundsMax, pos[i]);
        }
    }
    out.indices.reserve((rows - 1u) * static_cast<size_t>(cols - 1) * 6u);
    for (size_t r = 0; r + 1u < rows; ++r) {
        for (int c = 0; c + 1 < cols; ++c) {
            const uint32_t a = static_cast<uint32_t>(r * static_cast<size_t>(cols) + static_cast<size_t>(c));
            const uint32_t b = a + 1u;
            const uint32_t d = a + static_cast<uint32_t>(cols);
            const uint32_t e = d + 1u;
            // Upward winding for either travel direction.
            const glm::vec3 n = glm::cross(pos[b] - pos[a], pos[d] - pos[a]);
            const bool up = n.y >= 0.0f;
            const uint32_t quad[6] = {a, up ? b : d, up ? d : b, b, up ? e : d, up ? d : e};
            out.indices.insert(out.indices.end(), quad, quad + 6);
        }
    }
    return out;
}

} // namespace road
