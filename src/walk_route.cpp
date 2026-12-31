#include "walk_route.h"

#include <algorithm>
#include <cmath>
#include <queue>

namespace route {

namespace {
glm::vec3 middle(int x, int z, float y) { return {(static_cast<float>(x) + 0.5f) * kCell, y, (static_cast<float>(z) + 0.5f) * kCell}; }
int cellOf(float v) { return static_cast<int>(std::floor(v / kCell)); }
} // namespace

uint64_t Map::key(int x, int z, float y) {
    const auto part = [](int v) { return static_cast<uint64_t>(static_cast<uint32_t>(v + (1 << 23)) & 0xFFFFFFu); };
    const int layer = static_cast<int>(std::floor(y / 1.5f)) + 2048;
    return (part(x) << 40) | (part(z) << 16) | static_cast<uint64_t>(static_cast<uint32_t>(layer) & 0xFFFFu);
}

void Map::forget(const glm::vec3& at, float radius) {
    const float r2 = radius * radius;
    for (auto it = cells_.begin(); it != cells_.end();) {
        const int x = static_cast<int>((it->first >> 40) & 0xFFFFFFu) - (1 << 23);
        const int z = static_cast<int>((it->first >> 16) & 0xFFFFFFu) - (1 << 23);
        const glm::vec3 d = middle(x, z, at.y) - at;
        it = d.x * d.x + d.z * d.z < r2 ? cells_.erase(it) : std::next(it);
    }
}

const Map::Cell* Map::look(int x, int z, float y, const Probe& probe) {
    const uint64_t k = key(x, z, y);
    if (const auto it = cells_.find(k); it != cells_.end()) return &it->second;
    if (looks_ <= 0) return nullptr;
    --looks_;
    Cell c;
    const glm::vec3 p = middle(x, z, y);
    float g = y;
    if (!probe.ground || probe.ground(p.x, p.z, y, g)) {
        c.y = probe.ground ? g : y;
        c.open = true;
        if (probe.clear) {
            // Shoulder room: two lines across the cell, a little wider than a body.
            for (float h : {0.55f, 1.25f}) {
                const glm::vec3 m(p.x, c.y + h, p.z);
                for (const glm::vec3& d : {glm::vec3(1, 0, 0), glm::vec3(0, 0, 1)}) {
                    if (!probe.clear(m - d * 0.26f, m + d * 0.26f) || !probe.clear(m + d * 0.26f, m - d * 0.26f)) c.open = false;
                }
                if (!c.open) break;
            }
            if (c.open) {
                const glm::vec3 m(p.x, c.y + 0.8f, p.z);
                for (const glm::vec3& d : {glm::vec3(1, 0, 0), glm::vec3(-1, 0, 0), glm::vec3(0, 0, 1), glm::vec3(0, 0, -1)}) {
                    if (!probe.clear(m, m + d * 0.62f)) c.tight = true;
                }
            }
        }
    }
    return &cells_.emplace(k, c).first->second;
}

bool Map::straight(const glm::vec3& a, const glm::vec3& b, const Probe& probe) {
    const glm::vec3 d(b.x - a.x, 0.0f, b.z - a.z);
    const float l = glm::length(d);
    if (l < 0.05f) return true;
    const glm::vec3 way = d / l, side(way.z * 0.24f, 0.0f, -way.x * 0.24f);
    float y = a.y;
    const int n = std::max(1, static_cast<int>(std::ceil(l / 0.4f)));
    glm::vec3 last(a);
    for (int i = 1; i <= n; ++i) {
        glm::vec3 p = a + d * (static_cast<float>(i) / static_cast<float>(n));
        float g = y;
        if (probe.ground && (!probe.ground(p.x, p.z, y, g) || std::fabs(g - y) > kStep)) return false;
        p.y = y = g;
        if (probe.clear) {
            for (float h : {0.55f, 1.25f}) {
                const glm::vec3 up(0.0f, h, 0.0f);
                if (!probe.clear(last + up + side, p + up + side) || !probe.clear(last + up - side, p + up - side)) return false;
            }
        }
        last = p;
    }
    return std::fabs(y - b.y) < 1.2f;
}

bool Map::find(const glm::vec3& a, const glm::vec3& b, const Probe& probe, std::vector<glm::vec3>& out, int maxCells) {
    out.clear();
    struct Node {
        int x, z;
        float y, cost;
        int from;
        uint64_t key;
    };
    std::vector<Node> nodes;
    std::unordered_map<uint64_t, int> best; // cell -> node
    using Entry = std::pair<float, int>;
    std::priority_queue<Entry, std::vector<Entry>, std::greater<Entry>> open;
    const int gx = cellOf(b.x), gz = cellOf(b.z);
    const auto rest = [&](int x, int z) {
        const float dx = static_cast<float>(std::abs(x - gx)), dz = static_cast<float>(std::abs(z - gz));
        return kCell * (std::max(dx, dz) + 0.4142f * std::min(dx, dz));
    };
    const int sx = cellOf(a.x), sz = cellOf(a.z);
    nodes.push_back({sx, sz, a.y, 0.0f, -1, key(sx, sz, a.y)});
    best[nodes[0].key] = 0;
    open.push({rest(sx, sz), 0});
    int nearest = 0;
    float nearestRest = rest(sx, sz);
    int goal = -1;
    std::unordered_map<uint64_t, bool> done;
    while (!open.empty() && static_cast<int>(nodes.size()) < maxCells) {
        const int at = open.top().second;
        open.pop();
        const Node n = nodes[static_cast<size_t>(at)];
        if (!done.emplace(n.key, true).second) continue;
        const float left = rest(n.x, n.z);
        if (left < nearestRest) {
            nearestRest = left;
            nearest = at;
        }
        // Right beside the goal is there: the goal itself may be a chair, a bed or a person.
        if (left < kCell * 1.5f && std::fabs(n.y - b.y) < 1.5f) {
            goal = at;
            break;
        }
        bool side[4] = {false, false, false, false};
        static const int dx[8] = {1, -1, 0, 0, 1, 1, -1, -1}, dz[8] = {0, 0, 1, -1, 1, -1, 1, -1};
        for (int k = 0; k < 8; ++k) {
            if (k >= 4 && !(side[dx[k] > 0 ? 0 : 1] && side[dz[k] > 0 ? 2 : 3])) continue; // no cutting of corners
            const Cell* c = look(n.x + dx[k], n.z + dz[k], n.y, probe);
            if (c == nullptr || !c->open || std::fabs(c->y - n.y) > kStep) continue;
            if (k < 4) side[k] = true;
            const float cost = n.cost + kCell * (k < 4 ? 1.0f : 1.4142f) * (c->tight ? 1.7f : 1.0f) + std::fabs(c->y - n.y) * 0.6f;
            const uint64_t id = key(n.x + dx[k], n.z + dz[k], c->y);
            const auto known = best.find(id);
            if (known != best.end() && nodes[static_cast<size_t>(known->second)].cost <= cost) continue;
            nodes.push_back({n.x + dx[k], n.z + dz[k], c->y, cost, at, id});
            best[id] = static_cast<int>(nodes.size()) - 1;
            open.push({cost + rest(n.x + dx[k], n.z + dz[k]), static_cast<int>(nodes.size()) - 1});
        }
    }
    std::vector<glm::vec3> raw;
    for (int i = goal >= 0 ? goal : nearest; i > 0; i = nodes[static_cast<size_t>(i)].from) {
        raw.push_back(middle(nodes[static_cast<size_t>(i)].x, nodes[static_cast<size_t>(i)].z, nodes[static_cast<size_t>(i)].y));
    }
    std::reverse(raw.begin(), raw.end());
    // Straighten: skip ahead as far as the line is free.
    glm::vec3 from = a;
    for (size_t i = 0; i < raw.size();) {
        size_t far = i;
        for (size_t j = std::min(raw.size() - 1u, i + 12u); j > i; --j) {
            if (straight(from, raw[j], probe)) {
                far = j;
                break;
            }
        }
        out.push_back(raw[far]);
        from = raw[far];
        i = far + 1u;
    }
    return goal >= 0;
}

} // namespace route
