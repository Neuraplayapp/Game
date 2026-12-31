// What stands over a spot of ground: houses, wells, tables. Plants, trees and people are
// kept out of them, whatever model they turn out to be. Works on the real triangles, seen
// from above; one small picture per mesh, shared by all its copies.
#pragma once

#include "asset_contract.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <unordered_map>
#include <utility>
#include <vector>

class CoveredGround {
public:
    void add(const MeshAsset& mesh, const glm::mat4& xf) {
        const glm::vec3 up = glm::vec3(xf[1]);
        if (glm::length(up) < 1e-6f || std::fabs(glm::normalize(up).y) < 0.96f) return; // lying: not a building
        auto [it, fresh] = plans_.try_emplace(mesh.handle);
        if (fresh) draw(mesh, it->second);
        if (it->second.cells.empty()) return;
        Copy c;
        c.plan = mesh.handle;
        c.inverse = glm::inverse(xf);
        c.scale = std::max(glm::length(glm::vec3(xf[0])), 1e-5f);
        const glm::vec3 mid = glm::vec3(xf * glm::vec4(0.5f * (mesh.boundsMin + mesh.boundsMax), 1.0f));
        const glm::vec3 half = 0.5f * (mesh.boundsMax - mesh.boundsMin);
        glm::vec2 e(0.0f);
        for (int k = 0; k < 3; ++k) e += half[k] * glm::abs(glm::vec2(xf[k].x, xf[k].z));
        c.lo = glm::vec2(mid.x, mid.z) - e;
        c.hi = glm::vec2(mid.x, mid.z) + e;
        const int id = static_cast<int>(copies_.size());
        copies_.push_back(c);
        const glm::ivec2 a = tile(c.lo - 1.0f), b = tile(c.hi + 1.0f);
        for (int z = a.y; z <= b.y; ++z) {
            for (int x = a.x; x <= b.x; ++x) tiles_[key(x, z)].push_back(id);
        }
    }

    // Anything over or on this spot, within r metres of it?
    bool covers(const glm::vec2& p, float r) const {
        const glm::ivec2 t = tile(p);
        const auto it = tiles_.find(key(t.x, t.y));
        if (it == tiles_.end()) return false;
        for (int id : it->second) {
            const Copy& c = copies_[static_cast<size_t>(id)];
            if (p.x < c.lo.x - r || p.y < c.lo.y - r || p.x > c.hi.x + r || p.y > c.hi.y + r) continue;
            const Plan& plan = plans_.at(c.plan);
            const glm::vec3 local(c.inverse * glm::vec4(p.x, 0.0f, p.y, 1.0f));
            const float reach = r / c.scale;
            const int x0 = static_cast<int>(std::floor((local.x - reach - plan.lo.x) / plan.cell));
            const int x1 = static_cast<int>(std::floor((local.x + reach - plan.lo.x) / plan.cell));
            const int z0 = static_cast<int>(std::floor((local.z - reach - plan.lo.y) / plan.cell));
            const int z1 = static_cast<int>(std::floor((local.z + reach - plan.lo.y) / plan.cell));
            for (int z = std::max(z0, 0); z <= std::min(z1, plan.h - 1); ++z) {
                for (int x = std::max(x0, 0); x <= std::min(x1, plan.w - 1); ++x) {
                    if (plan.cells[static_cast<size_t>(z) * static_cast<size_t>(plan.w) + static_cast<size_t>(x)] != 0u) return true;
                }
            }
        }
        return false;
    }

    bool empty() const { return copies_.empty(); }

private:
    struct Plan {
        glm::vec2 lo{0.0f};
        float cell = 1.0f;
        int w = 0, h = 0;
        std::vector<uint8_t> cells;
    };
    struct Copy {
        MeshHandle plan = kInvalidMeshHandle;
        glm::mat4 inverse{1.0f};
        float scale = 1.0f;
        glm::vec2 lo{0.0f}, hi{0.0f};
    };
    static constexpr float kTile = 16.0f;
    static glm::ivec2 tile(const glm::vec2& p) { return glm::ivec2(glm::floor(p / kTile)); }
    static uint64_t key(int x, int z) {
        return (static_cast<uint64_t>(static_cast<uint32_t>(x)) << 32) | static_cast<uint32_t>(z);
    }

    static void draw(const MeshAsset& mesh, Plan& plan) {
        const glm::vec2 lo(mesh.boundsMin.x, mesh.boundsMin.z), hi(mesh.boundsMax.x, mesh.boundsMax.z);
        const float span = std::max(hi.x - lo.x, hi.y - lo.y);
        if (span < 1e-5f || mesh.indices.size() < 3u) return;
        plan.lo = lo;
        plan.cell = span / 160.0f;
        plan.w = std::max(1, static_cast<int>(std::ceil((hi.x - lo.x) / plan.cell)));
        plan.h = std::max(1, static_cast<int>(std::ceil((hi.y - lo.y) / plan.cell)));
        plan.cells.assign(static_cast<size_t>(plan.w) * static_cast<size_t>(plan.h), 0u);
        const auto mark = [&](const glm::vec2& p) {
            const int x = std::clamp(static_cast<int>(p.x), 0, plan.w - 1);
            const int z = std::clamp(static_cast<int>(p.y), 0, plan.h - 1);
            plan.cells[static_cast<size_t>(z) * static_cast<size_t>(plan.w) + static_cast<size_t>(x)] = 1u;
        };
        for (size_t t = 0; t + 2u < mesh.indices.size(); t += 3u) {
            glm::vec2 v[3];
            for (size_t k = 0; k < 3u; ++k) {
                const Vertex& s = mesh.vertices[mesh.indices[t + k]];
                v[k] = (glm::vec2(s.position[0], s.position[2]) - lo) / plan.cell;
            }
            for (int k = 0; k < 3; ++k) { // the outline, so that upright walls count
                const glm::vec2 a = v[k], b = v[(k + 1) % 3];
                const int n = std::min(static_cast<int>(glm::length(b - a) * 1.5f) + 1, 512);
                for (int i = 0; i <= n; ++i) mark(glm::mix(a, b, static_cast<float>(i) / static_cast<float>(n)));
            }
            const glm::vec2 mn = glm::min(v[0], glm::min(v[1], v[2])), mx = glm::max(v[0], glm::max(v[1], v[2]));
            const auto side = [](const glm::vec2& a, const glm::vec2& b, const glm::vec2& p) {
                return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
            };
            for (int z = static_cast<int>(mn.y); z <= static_cast<int>(mx.y); ++z) {
                for (int x = static_cast<int>(mn.x); x <= static_cast<int>(mx.x); ++x) {
                    const glm::vec2 p(static_cast<float>(x) + 0.5f, static_cast<float>(z) + 0.5f);
                    const float a = side(v[0], v[1], p), b = side(v[1], v[2], p), c = side(v[2], v[0], p);
                    if ((a >= 0.0f && b >= 0.0f && c >= 0.0f) || (a <= 0.0f && b <= 0.0f && c <= 0.0f)) mark(p);
                }
            }
        }
    }

    std::unordered_map<MeshHandle, Plan> plans_;
    std::vector<Copy> copies_;
    std::unordered_map<uint64_t, std::vector<int>> tiles_;
};
