#include "hand_rig.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <functional>
#include <limits>
#include <numeric>
#include <queue>
#include <unordered_map>

namespace handrig {
namespace {

constexpr float kPi = 3.14159265f;

glm::vec3 posOf(const Vertex& v) { return {v.position[0], v.position[1], v.position[2]}; }

glm::vec3 norm(const glm::vec3& v, const glm::vec3& fallback) {
    const float l = glm::length(v);
    return l > 1e-9f ? v / l : fallback;
}

glm::vec3 reject(const glm::vec3& v, const glm::vec3& axis) { return v - axis * glm::dot(v, axis); }

float smooth(float a, float b, float x) {
    if (b <= a) return x >= b ? 1.0f : 0.0f;
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

glm::mat4 rotateAbout(const glm::vec3& pivot, const glm::quat& q) {
    return glm::translate(glm::mat4(1.0f), pivot) * glm::mat4_cast(q) *
        glm::translate(glm::mat4(1.0f), -pivot);
}

glm::vec3 xform(const glm::mat4& m, const glm::vec3& p) { return glm::vec3(m * glm::vec4(p, 1.0f)); }

// Shortest rotation from a to b, limited to maxDeg.
glm::quat turn(const glm::vec3& a, const glm::vec3& b, float maxDeg) {
    const float c = std::clamp(glm::dot(a, b), -1.0f, 1.0f);
    glm::vec3 axis = glm::cross(a, b);
    if (glm::dot(axis, axis) < 1e-12f) {
        if (c > 0.0f) return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        axis = std::fabs(a.x) < 0.9f ? glm::cross(a, glm::vec3(1, 0, 0)) : glm::cross(a, glm::vec3(0, 1, 0));
    }
    return glm::angleAxis(std::min(std::acos(c), glm::radians(maxDeg)), glm::normalize(axis));
}

// Distance from a segment to an infinite line, sampled (the solver only needs ~0.1 mm).
float segmentToLine(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const glm::vec3& axis) {
    float best = std::numeric_limits<float>::max();
    for (int i = 0; i <= 8; ++i) {
        const glm::vec3 p = glm::mix(a, b, static_cast<float>(i) / 8.0f);
        best = std::min(best, glm::length(reject(p - c, axis)));
    }
    return best;
}

float segmentToSegment(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const glm::vec3& d) {
    float best = std::numeric_limits<float>::max();
    for (int i = 0; i <= 5; ++i) {
        const glm::vec3 p = glm::mix(a, b, static_cast<float>(i) / 5.0f);
        const glm::vec3 cd = d - c;
        const float t = std::clamp(glm::dot(p - c, cd) / std::max(glm::dot(cd, cd), 1e-12f), 0.0f, 1.0f);
        best = std::min(best, glm::distance(p, c + cd * t));
    }
    return best;
}

struct Graph {
    std::vector<uint32_t> weld; // vertex -> node
    std::vector<glm::vec3> pos; // node positions
    std::vector<std::vector<uint32_t>> next;
    std::vector<uint32_t> cut; // nodes on the largest open border
};

Graph buildGraph(const std::vector<Vertex>& verts, const std::vector<uint32_t>& idx) {
    Graph g;
    glm::vec3 lo = posOf(verts[0]);
    glm::vec3 hi = lo;
    for (const Vertex& v : verts) {
        lo = glm::min(lo, posOf(v));
        hi = glm::max(hi, posOf(v));
    }
    const float cell = std::max(glm::length(hi - lo) * 1e-5f, 1e-9f);
    std::unordered_map<uint64_t, uint32_t> seen;
    g.weld.resize(verts.size());
    for (size_t i = 0; i < verts.size(); ++i) {
        const glm::vec3 q = (posOf(verts[i]) - lo) / cell;
        const uint64_t key = (static_cast<uint64_t>(std::llround(q.x)) << 42) ^
            (static_cast<uint64_t>(std::llround(q.y)) << 21) ^ static_cast<uint64_t>(std::llround(q.z));
        const auto [it, fresh] = seen.emplace(key, static_cast<uint32_t>(g.pos.size()));
        if (fresh) g.pos.push_back(posOf(verts[i]));
        g.weld[i] = it->second;
    }
    g.next.resize(g.pos.size());
    std::unordered_map<uint64_t, int> edges;
    auto edgeKey = [](uint32_t a, uint32_t b) {
        return (static_cast<uint64_t>(std::min(a, b)) << 32) | std::max(a, b);
    };
    for (size_t t = 0; t + 2 < idx.size(); t += 3) {
        const uint32_t n[3] = {g.weld[idx[t]], g.weld[idx[t + 1]], g.weld[idx[t + 2]]};
        for (int k = 0; k < 3; ++k) {
            const uint32_t a = n[k];
            const uint32_t b = n[(k + 1) % 3];
            if (a == b) continue;
            if (++edges[edgeKey(a, b)] == 1) {
                g.next[a].push_back(b);
                g.next[b].push_back(a);
            }
        }
    }
    // Largest connected run of border edges = where the arm was cut off.
    std::unordered_map<uint32_t, std::vector<uint32_t>> border;
    for (const auto& [key, count] : edges) {
        if (count != 1) continue;
        const uint32_t a = static_cast<uint32_t>(key >> 32);
        const uint32_t b = static_cast<uint32_t>(key & 0xFFFFFFFFu);
        border[a].push_back(b);
        border[b].push_back(a);
    }
    std::unordered_map<uint32_t, bool> done;
    for (const auto& [start, unused] : border) {
        (void)unused;
        if (done[start]) continue;
        std::vector<uint32_t> loop{start};
        done[start] = true;
        for (size_t i = 0; i < loop.size(); ++i) {
            for (uint32_t n : border[loop[i]]) {
                if (!done[n]) {
                    done[n] = true;
                    loop.push_back(n);
                }
            }
        }
        if (loop.size() > g.cut.size()) g.cut = std::move(loop);
    }
    return g;
}

std::vector<float> geodesic(const Graph& g, const std::vector<uint32_t>& sources) {
    std::vector<float> dist(g.pos.size(), std::numeric_limits<float>::infinity());
    using Item = std::pair<float, uint32_t>;
    std::priority_queue<Item, std::vector<Item>, std::greater<Item>> open;
    for (uint32_t s : sources) {
        dist[s] = 0.0f;
        open.emplace(0.0f, s);
    }
    while (!open.empty()) {
        const auto [d, n] = open.top();
        open.pop();
        if (d > dist[n]) continue;
        for (uint32_t m : g.next[n]) {
            const float nd = d + glm::distance(g.pos[n], g.pos[m]);
            if (nd < dist[m]) {
                dist[m] = nd;
                open.emplace(nd, m);
            }
        }
    }
    return dist;
}

struct Branch {
    uint32_t tip = 0;
    float tipDist = 0.0f;
    float baseDist = 0.0f; // where it joins the rest of the hand (the webbing)
    std::vector<uint32_t> nodes;
};

// Sweeps the geodesic distance from the far end down. Every finger starts its own island
// and two islands meet at the webbing between them.
std::vector<Branch> findBranches(const Graph& g, const std::vector<float>& dist) {
    std::vector<uint32_t> order;
    for (uint32_t i = 0; i < g.pos.size(); ++i) {
        if (std::isfinite(dist[i])) order.push_back(i);
    }
    std::sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) { return dist[a] > dist[b]; });
    std::vector<int> owner(g.pos.size(), -1);
    std::vector<int> parent;
    std::vector<Branch> live;
    std::vector<Branch> done;
    std::function<int(int)> find = [&](int c) {
        while (parent[static_cast<size_t>(c)] != c) c = parent[static_cast<size_t>(c)] = parent[static_cast<size_t>(parent[static_cast<size_t>(c)])];
        return c;
    };
    const float minProminence = 0.004f * (order.empty() ? 1.0f : dist[order.front()]);
    for (uint32_t n : order) {
        std::vector<int> touching;
        for (uint32_t m : g.next[n]) {
            if (owner[m] < 0) continue;
            const int c = find(owner[m]);
            if (std::find(touching.begin(), touching.end(), c) == touching.end()) touching.push_back(c);
        }
        if (touching.empty()) {
            Branch b;
            b.tip = n;
            b.tipDist = dist[n];
            b.nodes.push_back(n);
            owner[n] = static_cast<int>(live.size());
            parent.push_back(owner[n]);
            live.push_back(std::move(b));
            continue;
        }
        std::sort(touching.begin(), touching.end(), [&](int a, int b) {
            return live[static_cast<size_t>(a)].tipDist > live[static_cast<size_t>(b)].tipDist;
        });
        const int keep = touching.front();
        for (size_t k = 1; k < touching.size(); ++k) {
            Branch& lost = live[static_cast<size_t>(touching[k])];
            const float prominence = lost.tipDist - dist[n];
            if (prominence > minProminence) {
                if (lost.baseDist <= 0.0f) { // a finger ends at the first webbing it meets
                    Branch finished = lost;
                    finished.baseDist = dist[n];
                    done.push_back(std::move(finished));
                }
                // The same holds for the longer finger the other one joins.
                Branch& main = live[static_cast<size_t>(keep)];
                if (main.baseDist <= 0.0f && prominence > 0.02f * main.tipDist) {
                    main.baseDist = dist[n];
                    Branch own = main;
                    done.push_back(std::move(own));
                }
            }
            parent[static_cast<size_t>(touching[k])] = keep;
            Branch& main = live[static_cast<size_t>(keep)];
            main.nodes.insert(main.nodes.end(), lost.nodes.begin(), lost.nodes.end());
            lost.nodes.clear();
        }
        owner[n] = keep;
        live[static_cast<size_t>(keep)].nodes.push_back(n);
    }
    std::sort(done.begin(), done.end(), [](const Branch& a, const Branch& b) {
        return a.tipDist - a.baseDist > b.tipDist - b.baseDist;
    });
    return done;
}

struct Slice {
    glm::vec3 center{0.0f};
    float radius = 0.0f;
    int count = 0;
};

Slice sliceOf(const Graph& g, const std::vector<float>& dist, const std::vector<uint32_t>& nodes,
              float at, float halfWidth) {
    Slice s;
    for (uint32_t n : nodes) {
        if (std::fabs(dist[n] - at) > halfWidth) continue;
        s.center += g.pos[n];
        ++s.count;
    }
    if (s.count == 0) return s;
    s.center /= static_cast<float>(s.count);
    for (uint32_t n : nodes) {
        if (std::fabs(dist[n] - at) > halfWidth) continue;
        s.radius += glm::distance(g.pos[n], s.center);
    }
    s.radius /= static_cast<float>(s.count);
    return s;
}

} // namespace

HandRig rigFromMesh(const std::vector<Vertex>& vertices, const std::vector<uint32_t>& indices,
                    std::string& reason) {
    HandRig rig;
    if (vertices.size() < 200u || indices.size() < 600u) {
        reason = "too few vertices for a hand";
        return rig;
    }
    const Graph g = buildGraph(vertices, indices);
    if (g.cut.size() < 6u) {
        reason = "no open wrist or arm end";
        return rig;
    }
    const std::vector<float> dist = geodesic(g, g.cut);
    std::vector<Branch> branches = findBranches(g, dist);
    if (branches.size() < 5u) {
        reason = "found " + std::to_string(branches.size()) + " separate fingers, need 5";
        return rig;
    }
    branches.resize(5u);
    const float longest = branches[0].tipDist - branches[0].baseDist;
    if (branches[4].tipDist - branches[4].baseDist < 0.3f * longest) {
        reason = "fingers are not separated far enough";
        return rig;
    }
    // The thumb leaves the hand closest to the wrist.
    std::sort(branches.begin(), branches.end(),
        [](const Branch& a, const Branch& b) { return a.baseDist < b.baseDist; });

    struct Line {
        glm::vec3 base, mid, tip, dir;
        float length, radius;
    };
    std::array<Line, 5> lines{};
    for (int f = 0; f < 5; ++f) {
        const Branch& b = branches[static_cast<size_t>(f)];
        const float len = b.tipDist - b.baseDist;
        const float hw = len * 0.09f;
        const Slice s0 = sliceOf(g, dist, b.nodes, b.baseDist + len * 0.14f, hw);
        const Slice s1 = sliceOf(g, dist, b.nodes, b.baseDist + len * 0.55f, hw);
        const Slice s2 = sliceOf(g, dist, b.nodes, b.baseDist + len * 0.82f, hw);
        if (s0.count == 0 || s1.count == 0 || s2.count == 0) {
            reason = "finger too coarse to measure";
            return rig;
        }
        Line& l = lines[static_cast<size_t>(f)];
        l.dir = norm(s1.center - s0.center, glm::vec3(1, 0, 0));
        l.base = s0.center - l.dir * (glm::distance(s0.center, s1.center) * (0.14f / 0.41f));
        l.mid = s1.center;
        l.tip = g.pos[b.tip];
        l.length = glm::distance(l.base, l.mid) + glm::distance(l.mid, l.tip);
        l.radius = 0.5f * (s1.radius + s2.radius);
    }
    // Order the four fingers across the hand, index next to the thumb.
    glm::vec3 far0 = lines[1].base;
    glm::vec3 far1 = lines[2].base;
    for (int a = 1; a < 5; ++a) {
        for (int b = a + 1; b < 5; ++b) {
            if (glm::distance(lines[static_cast<size_t>(a)].base, lines[static_cast<size_t>(b)].base) >
                glm::distance(far0, far1)) {
                far0 = lines[static_cast<size_t>(a)].base;
                far1 = lines[static_cast<size_t>(b)].base;
            }
        }
    }
    if (glm::distance(far1, lines[0].base) < glm::distance(far0, lines[0].base)) std::swap(far0, far1);
    std::sort(lines.begin() + 1, lines.end(), [&](const Line& a, const Line& b) {
        return glm::dot(a.base - far0, far1 - far0) < glm::dot(b.base - far0, far1 - far0);
    });

    // Knuckles sit behind the webbing, about a third of the visible finger.
    for (int f = 1; f < 5; ++f) {
        const Line& l = lines[static_cast<size_t>(f)];
        Finger& out = rig.fingers[static_cast<size_t>(f)];
        auto along = [&](float s) { // metres from the webbing toward the tip
            const float a = glm::distance(l.base, l.mid);
            if (s <= a) return l.base + l.dir * s;
            return l.mid + norm(l.tip - l.mid, l.dir) * (s - a);
        };
        out.points = {along(-0.34f * l.length), along(0.27f * l.length), along(0.62f * l.length), l.tip};
        out.radius = l.radius;
    }
    {
        const Line& l = lines[0];
        Finger& out = rig.fingers[0];
        out.points[0] = l.base - l.dir * (0.55f * l.length);
        out.points[1] = l.base + l.dir * (0.05f * l.length);
        out.points[2] = l.base + l.dir * (0.50f * l.length);
        out.points[3] = l.tip;
        out.radius = l.radius;
    }
    const glm::vec3 index = rig.fingers[1].points[0];
    const glm::vec3 little = rig.fingers[4].points[0];
    glm::vec3 knuckles(0.0f);
    for (int f = 1; f < 5; ++f) knuckles += rig.fingers[static_cast<size_t>(f)].points[0] * 0.25f;
    rig.knuckleWidth = glm::distance(index, little);
    // Total span including half a finger on each side; the usual palm proportions refer to it.
    const float palm = rig.knuckleWidth + 2.0f * rig.fingers[1].radius;

    // Wrist: the narrowest place behind the knuckles.
    float knuckleDist = 0.0f;
    for (int f = 1; f < 5; ++f) {
        knuckleDist += 0.25f * (branches[static_cast<size_t>(f)].baseDist -
            0.34f * lines[static_cast<size_t>(f)].length);
    }
    std::vector<uint32_t> all(g.pos.size());
    std::iota(all.begin(), all.end(), 0u);
    float bestR = std::numeric_limits<float>::max();
    float wristDist = std::max(knuckleDist - 1.15f * palm, 0.0f);
    for (float s = 0.85f; s <= 1.55f; s += 0.05f) {
        const float at = knuckleDist - s * palm;
        if (at < 0.0f) break;
        const Slice sl = sliceOf(g, dist, all, at, palm * 0.08f);
        if (sl.count >= 6 && sl.radius < bestR) {
            bestR = sl.radius;
            wristDist = at;
        }
    }
    rig.wrist = sliceOf(g, dist, all, wristDist, palm * 0.10f).center;
    glm::vec3 cutCenter(0.0f);
    for (uint32_t n : g.cut) cutCenter += g.pos[n] / static_cast<float>(g.cut.size());
    rig.shoulderEnd = cutCenter;
    // Elbow: sharpest bend of the centre line between 2.4 and 4.2 palms up the arm.
    rig.elbow = cutCenter;
    if (wristDist > 2.6f * palm) {
        float sharpest = 0.0f;
        for (float s = 2.4f; s <= 4.2f; s += 0.1f) {
            const float at = wristDist - s * palm;
            if (at < 0.4f * palm) break;
            const Slice here = sliceOf(g, dist, all, at, palm * 0.15f);
            const Slice up = sliceOf(g, dist, all, std::max(at - palm * 0.8f, 0.05f * palm), palm * 0.15f);
            const Slice down = sliceOf(g, dist, all, at + palm * 0.8f, palm * 0.15f);
            if (here.count < 6 || up.count < 6 || down.count < 6) continue;
            const float bend = 1.0f - glm::dot(norm(here.center - down.center, glm::vec3(1, 0, 0)),
                norm(up.center - here.center, glm::vec3(1, 0, 0)));
            if (bend > sharpest) {
                sharpest = bend;
                rig.elbow = here.center;
                rig.hasElbow = true;
            }
        }
    }
    rig.forward = norm(knuckles - rig.wrist, glm::vec3(0, 0, 1));
    rig.across = norm(reject(index - little, rig.forward), glm::vec3(1, 0, 0));
    rig.palmNormal = glm::cross(rig.across, rig.forward);
    // Relaxed fingers and the thumb both lean toward the palm.
    float lean = glm::dot(rig.fingers[0].points[3] - knuckles, rig.palmNormal);
    for (int f = 1; f < 5; ++f) {
        const Finger& fg = rig.fingers[static_cast<size_t>(f)];
        lean += glm::dot(norm(fg.points[3] - fg.points[1], rig.forward) -
            norm(fg.points[1] - rig.wrist, rig.forward), rig.palmNormal) * rig.knuckleWidth;
    }
    if (lean < 0.0f) rig.palmNormal = -rig.palmNormal;

    // ---- weights, solved on the welded mesh and smoothed over it ----
    std::vector<int> fingerOf(g.pos.size(), -1);
    for (int f = 0; f < 5; ++f) {
        // branches is sorted by base distance; match it to the ordered fingers by tip.
        for (int o = 0; o < 5; ++o) {
            if (glm::distance(rig.fingers[static_cast<size_t>(o)].points[3],
                    g.pos[branches[static_cast<size_t>(f)].tip]) > 1e-6f) continue;
            for (uint32_t n : branches[static_cast<size_t>(f)].nodes) {
                if (dist[n] >= branches[static_cast<size_t>(f)].baseDist) fingerOf[n] = o;
            }
        }
    }
    using Weights = std::array<float, kJointCount>;
    std::vector<Weights> w(g.pos.size());
    const glm::vec3 armDir = norm(rig.elbow - rig.wrist, -rig.forward);
    const glm::vec3 upperDir = norm(rig.shoulderEnd - rig.elbow, armDir);
    for (size_t i = 0; i < g.pos.size(); ++i) {
        const glm::vec3 p = g.pos[i];
        Weights& ww = w[i];
        ww.fill(0.0f);
        float fingerTotal = 0.0f;
        for (int f = 0; f < 5; ++f) {
            if (fingerOf[i] >= 0 && fingerOf[i] != f) continue;
            const Finger& fg = rig.fingers[static_cast<size_t>(f)];
            // Arc length along the finger and distance to it.
            float bestD = std::numeric_limits<float>::max();
            float s = 0.0f;
            float run = 0.0f;
            std::array<float, 4> at{};
            for (int k = 0; k < 3; ++k) {
                const glm::vec3 a = fg.points[static_cast<size_t>(k)];
                const glm::vec3 d = fg.points[static_cast<size_t>(k) + 1u] - a;
                const float len = std::max(glm::length(d), 1e-6f);
                float t = glm::dot(p - a, d) / (len * len);
                if (k > 0) t = std::max(t, 0.0f);
                if (k < 2) t = std::min(t, 1.0f);
                const float dd = glm::distance(p, a + d * std::clamp(t, 0.0f, 1.0f));
                if (dd < bestD) {
                    bestD = dd;
                    s = run + t * len;
                }
                at[static_cast<size_t>(k)] = run;
                run += len;
            }
            const float half = fg.radius * (f == 0 ? 1.3f : 0.95f);
            float in = smooth(at[0] - half, at[0] + half * 1.6f, s);
            if (fingerOf[i] != f) {
                const float reach = fg.radius * (f == 0 ? 2.6f : 1.55f);
                in *= 1.0f - smooth(reach * 0.55f, reach * 1.35f, bestD);
            }
            if (in <= 0.0f) continue;
            const float mid = smooth(at[1] - half, at[1] + half, s);
            const float end = smooth(at[2] - half, at[2] + half, s);
            ww[static_cast<size_t>(fingerJoint(f, 0))] = in * (1.0f - mid);
            ww[static_cast<size_t>(fingerJoint(f, 1))] = in * mid * (1.0f - end);
            ww[static_cast<size_t>(fingerJoint(f, 2))] = in * mid * end;
            fingerTotal += in;
        }
        if (fingerTotal > 1.0f) {
            for (float& x : ww) x /= fingerTotal;
            fingerTotal = 1.0f;
        }
        const float arm = fingerOf[i] >= 0 ? 0.0f
            : smooth(-0.32f * palm, 0.42f * palm, glm::dot(p - rig.wrist, armDir));
        const float upper = rig.hasElbow && fingerOf[i] < 0
            ? smooth(-0.55f * palm, 0.55f * palm, glm::dot(p - rig.elbow, norm(armDir + upperDir, armDir)))
            : 0.0f;
        const float rest = 1.0f - fingerTotal;
        ww[kPalm] = rest * (1.0f - arm);
        ww[kForearm] = rest * arm * (1.0f - upper);
        ww[kUpperArm] = rest * arm * upper;
    }
    for (int pass = 0; pass < 5; ++pass) {
        std::vector<Weights> next = w;
        for (size_t i = 0; i < w.size(); ++i) {
            if (g.next[i].empty()) continue;
            Weights sum{};
            for (uint32_t n : g.next[i]) {
                for (int j = 0; j < kJointCount; ++j) sum[static_cast<size_t>(j)] += w[n][static_cast<size_t>(j)];
            }
            const float inv = 1.0f / static_cast<float>(g.next[i].size());
            for (int j = 0; j < kJointCount; ++j) {
                next[i][static_cast<size_t>(j)] = 0.5f * w[i][static_cast<size_t>(j)] +
                    0.5f * inv * sum[static_cast<size_t>(j)];
            }
        }
        w.swap(next);
    }
    rig.influences.resize(vertices.size());
    for (size_t i = 0; i < vertices.size(); ++i) {
        const Weights& ww = w[g.weld[i]];
        std::array<int, kJointCount> order{};
        std::iota(order.begin(), order.end(), 0);
        std::partial_sort(order.begin(), order.begin() + 4, order.end(),
            [&](int a, int b) { return ww[static_cast<size_t>(a)] > ww[static_cast<size_t>(b)]; });
        float total = 0.0f;
        for (int k = 0; k < 4; ++k) total += ww[static_cast<size_t>(order[static_cast<size_t>(k)])];
        for (int k = 0; k < 4; ++k) {
            rig.influences[i].joint[static_cast<size_t>(k)] = static_cast<uint8_t>(order[static_cast<size_t>(k)]);
            rig.influences[i].weight[static_cast<size_t>(k)] = total > 1e-6f
                ? ww[static_cast<size_t>(order[static_cast<size_t>(k)])] / total : (k == 0 ? 1.0f : 0.0f);
        }
    }
    rig.source = "mesh";
    rig.valid = true;
    return rig;
}

namespace {

struct FingerPose {
    std::array<glm::mat4, 3> m;
    std::array<glm::vec3, 4> p;
};

FingerPose bend(const Finger& f, const std::array<glm::quat, 3>& q) {
    FingerPose out;
    glm::mat4 acc(1.0f);
    out.p[0] = f.points[0];
    for (size_t k = 0; k < 3; ++k) {
        acc = acc * rotateAbout(f.points[k], q[k]);
        out.m[k] = acc;
        out.p[k + 1] = xform(acc, f.points[k + 1]);
    }
    return out;
}

} // namespace

Pose solveGrip(const HandRig& rig, const std::vector<Vertex>& vertices, const Handle& handle,
               const glm::vec3& armDirIn, float scale) {
    Pose pose;
    for (glm::mat4& m : pose.joints) m = glm::mat4(1.0f);
    if (!rig.valid) return pose;
    const float unit = std::max(scale, 1e-6f);
    const float r = handle.radius / unit; // solve in mesh units
    const float kw = rig.knuckleWidth;
    const glm::vec3 n = rig.palmNormal;

    // The handle crosses the palm from the base of the index finger to the heel below the
    // little finger. Its centre floats one radius above the skin.
    auto palmPoint = [&](const glm::vec3& p) {
        float high = -std::numeric_limits<float>::max();
        for (size_t i = 0; i < vertices.size(); ++i) {
            const Influence& inf = rig.influences[i];
            if (inf.joint[0] != kPalm && inf.joint[0] < kFingerBase) continue;
            const glm::vec3 d = posOf(vertices[i]) - p;
            const float h = glm::dot(d, n);
            if (glm::length(d - n * h) < 0.14f * kw) high = std::max(high, h);
        }
        if (high < -1e30f) high = rig.fingers[1].radius;
        return p + n * (high + r * 0.94f);
    };
    const glm::vec3 a = palmPoint(rig.fingers[1].points[0] + rig.forward * (0.10f * kw));
    const glm::vec3 b = palmPoint(rig.fingers[4].points[0] - rig.forward * (0.16f * kw));
    const glm::vec3 axis = norm(a - b, rig.across); // toward the thumb side
    const glm::vec3 center = 0.5f * (a + b);

    // Fingers: close every joint together and stop each one when what it carries touches.
    for (int f = 1; f < 5; ++f) {
        const Finger& fg = rig.fingers[static_cast<size_t>(f)];
        const glm::vec3 dir = norm(fg.points[1] - fg.points[0], rig.forward);
        const glm::vec3 hinge = norm(glm::cross(dir, n), rig.across);
        const float limit[3] = {92.0f, 108.0f, 72.0f};
        const float rate[3] = {1.0f, 1.05f, 0.70f};
        float deg[3] = {0.0f, 0.0f, 0.0f};
        bool stop[3] = {false, false, false};
        const float touch = r + fg.radius * 0.90f;
        FingerPose fp{};
        for (int step = 0; step < 240; ++step) {
            std::array<glm::quat, 3> q;
            for (size_t k = 0; k < 3; ++k) q[k] = glm::angleAxis(glm::radians(deg[k]), hinge);
            fp = bend(fg, q);
            for (int k = 2; k >= 0; --k) {
                // Skip the start of the first segment: it is buried in the palm.
                const glm::vec3 s0 = k == 0 ? glm::mix(fp.p[0], fp.p[1], 0.55f) : fp.p[static_cast<size_t>(k)];
                if (segmentToLine(s0, fp.p[static_cast<size_t>(k) + 1u], center, axis) <= touch) {
                    for (int j = 0; j <= k; ++j) stop[j] = true;
                    break;
                }
            }
            bool moving = false;
            for (int k = 0; k < 3; ++k) {
                if (stop[k] || deg[k] >= limit[k]) continue;
                deg[k] = std::min(deg[k] + rate[k], limit[k]);
                moving = true;
            }
            if (!moving) break;
        }
        for (int k = 0; k < 3; ++k) {
            pose.joints[static_cast<size_t>(fingerJoint(f, k))] = fp.m[static_cast<size_t>(k)];
            pose.flexDeg[static_cast<size_t>(f * 3 + k)] = deg[k];
        }
        for (int k = 1; k < 3; ++k) {
            const float gap = segmentToLine(fp.p[static_cast<size_t>(k)], fp.p[static_cast<size_t>(k) + 1u],
                center, axis) - r - fg.radius;
            pose.worstGap = std::max(pose.worstGap, gap * unit);
            pose.worstPenetration = std::max(pose.worstPenetration, -gap * unit);
        }
    }

    // Thumb: search its cone for the pose that closes the ring on the other side, resting on
    // the handle or on the fingers it meets, without passing through either.
    {
        const Finger& th = rig.fingers[0];
        const glm::vec3 d = norm(th.points[2] - th.points[0], rig.across);
        const glm::vec3 pad = norm(reject(n + rig.across * 0.0f - rig.across * 0.35f, d), n);
        const glm::vec3 hinge = norm(glm::cross(d, pad), n);
        std::array<std::array<glm::vec3, 4>, 5> closed{};
        for (int f = 1; f < 5; ++f) {
            const Finger& fg = rig.fingers[static_cast<size_t>(f)];
            closed[static_cast<size_t>(f)][0] = fg.points[0];
            for (int k = 0; k < 3; ++k) {
                closed[static_cast<size_t>(f)][static_cast<size_t>(k) + 1u] = xform(
                    pose.joints[static_cast<size_t>(fingerJoint(f, k))], fg.points[static_cast<size_t>(k) + 1u]);
            }
        }
        // The thumb belongs opposite the palm, next to where the index finger ends.
        const glm::vec3 wanted = norm(reject(closed[1][3] - center, axis) + reject(closed[1][2] - center, axis), n);
        const float axial = glm::dot(closed[1][2] - center, axis);
        float best = std::numeric_limits<float>::max();
        std::array<glm::quat, 3> bestQ{glm::quat(1, 0, 0, 0), glm::quat(1, 0, 0, 0), glm::quat(1, 0, 0, 0)};
        std::array<float, 3> bestDeg{};
        for (float swing = -30.0f; swing <= 70.0f; swing += 10.0f) {
            for (float close = -20.0f; close <= 70.0f; close += 10.0f) {
                const glm::quat q0 = glm::angleAxis(glm::radians(close), hinge) *
                    glm::angleAxis(glm::radians(swing), pad);
                const glm::quat q0b = glm::angleAxis(glm::radians(close), hinge) *
                    glm::angleAxis(glm::radians(-swing), pad);
                for (const glm::quat& base : {q0, q0b}) {
                    for (float m = 0.0f; m <= 50.0f; m += 10.0f) {
                        for (float ip = 0.0f; ip <= 75.0f; ip += 15.0f) {
                            const std::array<glm::quat, 3> q{base,
                                glm::angleAxis(glm::radians(m), hinge), glm::angleAxis(glm::radians(ip), hinge)};
                            const FingerPose fp = bend(th, q);
                            float cost = 0.0f;
                            for (int k = 0; k < 3; ++k) {
                                const glm::vec3 s0 = k == 0 ? glm::mix(fp.p[0], fp.p[1], 0.6f) : fp.p[static_cast<size_t>(k)];
                                const glm::vec3 s1 = fp.p[static_cast<size_t>(k) + 1u];
                                const float gap = segmentToLine(s0, s1, center, axis) - r - th.radius * 0.9f;
                                float nearest = gap;
                                for (int f = 1; f < 4; ++f) {
                                    for (int s = 1; s < 3; ++s) {
                                        const float fd = segmentToSegment(s0, s1,
                                            closed[static_cast<size_t>(f)][static_cast<size_t>(s)],
                                            closed[static_cast<size_t>(f)][static_cast<size_t>(s) + 1u]) -
                                            (th.radius + rig.fingers[static_cast<size_t>(f)].radius) * 0.9f;
                                        nearest = std::min(nearest, fd);
                                    }
                                }
                                const float e = nearest / kw;
                                const float weight = k == 0 ? 0.3f : 1.0f;
                                cost += weight * (e < 0.0f ? 60.0f * e * e : 8.0f * e * e);
                            }
                            const glm::vec3 radial = norm(reject(fp.p[3] - center, axis), n);
                            cost += 0.10f * (1.0f - glm::dot(radial, wanted));
                            const float slide = (glm::dot(fp.p[3] - center, axis) - axial) / kw;
                            cost += 0.12f * slide * slide;
                            cost += 0.00001f * (close * close + swing * swing) + 0.000008f * (m * m + ip * ip);
                            if (cost < best) {
                                best = cost;
                                bestQ = q;
                                bestDeg = {close, m, ip};
                            }
                        }
                    }
                }
            }
        }
        const FingerPose fp = bend(th, bestQ);
        for (int k = 0; k < 3; ++k) {
            pose.joints[static_cast<size_t>(fingerJoint(0, k))] = fp.m[static_cast<size_t>(k)];
            pose.flexDeg[static_cast<size_t>(k)] = bestDeg[static_cast<size_t>(k)];
        }
    }

    // Place the hand: its grip axis on the handle, turned so the arm leaves toward armDir.
    const glm::vec3 target = norm(handle.axis, glm::vec3(0, 1, 0));
    const glm::vec3 armDir = norm(armDirIn, glm::vec3(0, -1, 0));
    const glm::vec3 restArm = norm(rig.wrist - center, -rig.forward);
    const glm::vec3 u0 = norm(reject(restArm, axis), n);
    const glm::vec3 fallback = std::fabs(target.x) < 0.9f ? glm::vec3(1, 0, 0) : glm::vec3(0, 0, 1);
    const glm::vec3 u1 = norm(reject(armDir, target), norm(reject(fallback, target), fallback));
    const glm::mat3 from(axis, u0, glm::cross(axis, u0));
    const glm::mat3 to(target, u1, glm::cross(target, u1));
    const glm::mat3 rot = to * glm::transpose(from);
    pose.root = glm::translate(glm::mat4(1.0f), handle.center) * glm::mat4(rot) *
        glm::scale(glm::mat4(1.0f), glm::vec3(unit)) * glm::translate(glm::mat4(1.0f), -center);
    aimArm(rig, pose, armDir, armDir);
    return pose;
}

void aimArm(const HandRig& rig, Pose& pose, const glm::vec3& armDir, const glm::vec3& upperArmDir) {
    if (!rig.valid) return;
    // Bring the wanted directions into the rest space of the mesh.
    const glm::mat3 basis(pose.root);
    const float s = std::max(glm::length(basis[0]), 1e-9f);
    const glm::mat3 toRest = glm::transpose(basis / s);
    const glm::vec3 restFore = norm(rig.elbow - rig.wrist, -rig.forward);
    const glm::vec3 want = norm(toRest * armDir, restFore);
    const glm::quat qWrist = turn(restFore, want, 62.0f);
    pose.joints[kForearm] = rotateAbout(rig.wrist, qWrist);
    pose.joints[kUpperArm] = pose.joints[kForearm];
    if (rig.hasElbow) {
        const glm::vec3 restUpper = norm(rig.shoulderEnd - rig.elbow, restFore);
        const glm::vec3 now = qWrist * restUpper;
        const glm::vec3 wantUpper = norm(toRest * upperArmDir, now);
        const glm::quat qElbow = turn(now, wantUpper, 80.0f);
        const glm::vec3 pivot = xform(pose.joints[kForearm], rig.elbow);
        pose.joints[kUpperArm] = rotateAbout(pivot, qElbow) * pose.joints[kForearm];
    }
}

void skin(const HandRig& rig, const Pose& pose, const std::vector<Vertex>& rest,
          std::vector<Vertex>& out, size_t outOffset) {
    std::array<glm::mat4, kJointCount> m;
    std::array<glm::mat3, kJointCount> nrm;
    for (size_t j = 0; j < m.size(); ++j) {
        m[j] = pose.root * pose.joints[j];
        nrm[j] = glm::mat3(m[j]);
    }
    if (out.size() < outOffset + rest.size()) out.resize(outOffset + rest.size());
    for (size_t i = 0; i < rest.size(); ++i) {
        const Influence& inf = rig.influences[i];
        const glm::vec4 p(rest[i].position[0], rest[i].position[1], rest[i].position[2], 1.0f);
        const glm::vec3 n(rest[i].normal[0], rest[i].normal[1], rest[i].normal[2]);
        glm::vec3 sp(0.0f);
        glm::vec3 sn(0.0f);
        for (size_t k = 0; k < 4; ++k) {
            if (inf.weight[k] <= 0.0f) continue;
            sp += inf.weight[k] * glm::vec3(m[inf.joint[k]] * p);
            sn += inf.weight[k] * (nrm[inf.joint[k]] * n);
        }
        sn = norm(sn, glm::vec3(0, 1, 0));
        Vertex& v = out[outOffset + i];
        v = rest[i];
        for (int k = 0; k < 3; ++k) {
            v.position[k] = sp[k];
            v.normal[k] = sn[k];
        }
    }
}

bool measureHandle(const std::vector<Vertex>& vertices, float wantedY, Handle& out) {
    if (vertices.empty()) return false;
    float lo = std::numeric_limits<float>::max();
    float hi = -lo;
    for (const Vertex& v : vertices) {
        lo = std::min(lo, v.position[1]);
        hi = std::max(hi, v.position[1]);
    }
    struct Cut {
        glm::vec3 center{0.0f};
        float radius = 0.0f;
        bool ok = false;
    };
    auto cutAt = [&](float y) {
        Cut c;
        const float half = std::max(0.02f, (hi - lo) * 0.03f);
        glm::vec2 mn(1e9f), mx(-1e9f);
        int count = 0;
        for (int widen = 0; widen < 4 && count < 6; ++widen) {
            count = 0;
            mn = glm::vec2(1e9f);
            mx = glm::vec2(-1e9f);
            for (const Vertex& v : vertices) {
                if (std::fabs(v.position[1] - y) > half * static_cast<float>(1 << widen)) continue;
                mn = glm::min(mn, glm::vec2(v.position[0], v.position[2]));
                mx = glm::max(mx, glm::vec2(v.position[0], v.position[2]));
                ++count;
            }
        }
        if (count < 6) return c;
        const glm::vec2 ext = (mx - mn) * 0.5f;
        c.center = glm::vec3((mn.x + mx.x) * 0.5f, y, (mn.y + mx.y) * 0.5f);
        c.radius = 0.5f * (ext.x + ext.y);
        // Something a hand closes around: 1 to 8 cm thick and not a flat plate.
        c.ok = c.radius > 0.005f && c.radius < 0.040f &&
            std::max(ext.x, ext.y) < 3.0f * std::max(std::min(ext.x, ext.y), 1e-5f);
        return c;
    };
    Cut best = cutAt(wantedY);
    if (!best.ok) {
        float nearest = std::numeric_limits<float>::max();
        for (int i = 0; i <= 48; ++i) {
            const float y = lo + (hi - lo) * static_cast<float>(i) / 48.0f;
            const Cut c = cutAt(y);
            if (c.ok && std::fabs(y - wantedY) < nearest) {
                nearest = std::fabs(y - wantedY);
                best = c;
            }
        }
    }
    if (!best.ok) return false;
    out.center = best.center;
    out.axis = glm::vec3(0.0f, 1.0f, 0.0f);
    out.radius = best.radius;
    return true;
}

} // namespace handrig

// ---------------------------------------------------------------- skeleton source

namespace handrig {
namespace {

bool contains(const std::string& s, const char* t) { return s.find(t) != std::string::npos; }

} // namespace

int jointRole(const std::string& name, bool& outRight, bool& outHasSide) {
    std::string s;
    for (char ch : name) s.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    if (const size_t colon = s.rfind(':'); colon != std::string::npos) s = s.substr(colon + 1);
    outHasSide = false;
    outRight = false;
    auto endsWith = [&](const char* t) {
        const std::string e(t);
        return s.size() >= e.size() && s.compare(s.size() - e.size(), e.size(), e) == 0;
    };
    auto side = [&](bool right) {
        outHasSide = true;
        outRight = right;
    };
    if (contains(s, "right")) side(true);
    else if (contains(s, "left")) side(false);
    else if (endsWith("_r") || endsWith(".r") || endsWith("-r") || contains(s, ".r.") ||
             contains(s, "_r_") || s.rfind("r_", 0) == 0) side(true);
    else if (endsWith("_l") || endsWith(".l") || endsWith("-l") || contains(s, ".l.") ||
             contains(s, "_l_") || s.rfind("l_", 0) == 0) side(false);
    if (!outHasSide) return -1;
    if (contains(s, "twist") || contains(s, "roll") || contains(s, "helper")) return -1;
    if (contains(s, "toe") || contains(s, "foot") || contains(s, "leg") || contains(s, "ik")) return -1;
    // First digit after the finger name: 1..3, some rigs count from 0.
    auto segment = [&](size_t from) {
        for (size_t i = from; i < s.size(); ++i) {
            if (std::isdigit(static_cast<unsigned char>(s[i]))) {
                int v = s[i] - '0';
                if (v == 0 && i + 1u < s.size() && std::isdigit(static_cast<unsigned char>(s[i + 1u]))) {
                    v = s[i + 1u] - '0';
                }
                return v;
            }
        }
        if (contains(s, "proximal")) return 1;
        if (contains(s, "intermediate") || contains(s, "medial")) return 2;
        if (contains(s, "distal")) return 3;
        return -1;
    };
    if (contains(s, "metacarpal")) return kPalm;
    const char* fingers[5][2] = {{"thumb", "thumb"}, {"index", "index"}, {"middle", "middle"},
        {"ring", "ring"}, {"pinky", "little"}};
    for (int f = 0; f < 5; ++f) {
        for (const char* n : fingers[f]) {
            const size_t at = s.find(n);
            if (at == std::string::npos) continue;
            const int seg = segment(at);
            if (seg >= 1 && seg <= 3) return fingerJoint(f, seg - 1);
            return seg > 3 ? fingerJoint(f, 2) : -1;
        }
    }
    // MakeHuman default rig: finger1-1 .. finger5-3, finger 1 is the thumb.
    if (const size_t at = s.find("finger"); at != std::string::npos && at + 8u < s.size() &&
        std::isdigit(static_cast<unsigned char>(s[at + 6u])) && std::isdigit(static_cast<unsigned char>(s[at + 8u]))) {
        const int f = s[at + 6u] - '1';
        const int seg = s[at + 8u] - '1';
        if (f >= 0 && f < 5 && seg >= 0 && seg < 3) return fingerJoint(f, seg);
    }
    if (contains(s, "forearm") || contains(s, "lowerarm") || contains(s, "lower_arm") ||
        contains(s, "fore_arm") || contains(s, "elbow")) return kForearm;
    if (contains(s, "hand") || contains(s, "wrist")) return kPalm;
    if (contains(s, "clavicle") || contains(s, "shoulder")) return -1;
    if (contains(s, "upperarm") || contains(s, "upper_arm") || contains(s, "arm")) return kUpperArm;
    return -1;
}

bool armFromSkeleton(const SkeletonSource& skeleton, const std::vector<SkinnedPart>& parts,
                     bool rightSide, ArmMesh& out, std::string& reason) {
    out = ArmMesh{};
    if (skeleton.jointNames == nullptr || skeleton.parents == nullptr || parts.empty()) {
        reason = "no skeleton";
        return false;
    }
    const size_t jointCount = skeleton.jointNames->size();
    std::vector<int> role(jointCount, -1);
    std::array<int, kJointCount> jointFor{};
    jointFor.fill(-1);
    for (size_t j = 0; j < jointCount; ++j) {
        bool right = false;
        bool sided = false;
        const int r = jointRole((*skeleton.jointNames)[j], right, sided);
        if (r < 0 || !sided || right != rightSide) continue;
        role[j] = r;
        if (jointFor[static_cast<size_t>(r)] < 0) jointFor[static_cast<size_t>(r)] = static_cast<int>(j);
    }
    for (int r = 0; r < kJointCount; ++r) {
        if (jointFor[static_cast<size_t>(r)] < 0) {
            reason = "skeleton has no joint for role " + std::to_string(r);
            return false;
        }
    }
    // Twist and helper bones move with the role above them.
    for (size_t j = 0; j < jointCount; ++j) {
        int p = static_cast<int>(j);
        for (int guard = 0; guard < 64 && p >= 0 && role[static_cast<size_t>(p)] < 0; ++guard) {
            p = (*skeleton.parents)[static_cast<size_t>(p)];
        }
        if (p >= 0 && role[j] < 0) role[j] = role[static_cast<size_t>(p)];
    }
    auto at = [&](int r) { return skeleton.jointPositions[static_cast<size_t>(jointFor[static_cast<size_t>(r)])]; };
    HandRig& rig = out.rig;
    for (const SkinnedPart& part : parts) {
        if (part.vertices == nullptr || part.indices == nullptr) continue;
        std::vector<int> remap(part.vertices->size(), -1);
        std::vector<uint8_t> keep(part.vertices->size(), 0u);
        for (size_t v = 0; v < part.vertices->size(); ++v) {
            float arm = 0.0f;
            for (size_t k = 0; k < 4; ++k) {
                const size_t j = part.joints[v][k];
                if (j < jointCount && role[j] >= 0) arm += part.weights[v][k];
            }
            keep[v] = arm > 0.5f ? 1u : 0u;
        }
        const size_t tris = part.indices->size() / 3u;
        const bool perTri = part.triangleMaterials != nullptr && part.triangleMaterials->size() == tris;
        for (size_t t = 0; t < tris; ++t) {
            const uint32_t* q = &(*part.indices)[t * 3u];
            if (keep[q[0]] == 0u || keep[q[1]] == 0u || keep[q[2]] == 0u) continue;
            for (int k = 0; k < 3; ++k) {
                const uint32_t v = q[k];
                if (remap[v] < 0) {
                    remap[v] = static_cast<int>(out.vertices.size());
                    out.vertices.push_back((*part.vertices)[v]);
                    std::array<float, kJointCount> w{};
                    for (size_t i = 0; i < 4; ++i) {
                        const size_t j = part.joints[v][i];
                        if (j < jointCount && role[j] >= 0) w[static_cast<size_t>(role[j])] += part.weights[v][i];
                    }
                    Influence inf;
                    float total = 0.0f;
                    for (size_t i = 0; i < 4; ++i) {
                        const size_t best = static_cast<size_t>(std::max_element(w.begin(), w.end()) - w.begin());
                        inf.joint[i] = static_cast<uint8_t>(best);
                        inf.weight[i] = w[best];
                        total += w[best];
                        w[best] = 0.0f;
                    }
                    for (float& x : inf.weight) x /= std::max(total, 1e-6f);
                    rig.influences.push_back(inf);
                }
                out.indices.push_back(static_cast<uint32_t>(remap[v]));
            }
            out.triangleMaterials.push_back(perTri ? (*part.triangleMaterials)[t] : part.materialIndex);
        }
    }
    if (out.indices.size() < 300u) {
        reason = "no arm geometry is weighted to the skeleton";
        return false;
    }
    rig.wrist = at(kPalm);
    rig.elbow = at(kForearm);
    rig.shoulderEnd = at(kUpperArm);
    rig.hasElbow = true;
    for (int f = 0; f < 5; ++f) {
        Finger& fg = rig.fingers[static_cast<size_t>(f)];
        for (int s = 0; s < 3; ++s) fg.points[static_cast<size_t>(s)] = at(fingerJoint(f, s));
        const glm::vec3 dir = norm(fg.points[2] - fg.points[1], glm::vec3(0, 0, 1));
        // The tip and the thickness come from the skin.
        float reach = 0.0f;
        float sum = 0.0f;
        int count = 0;
        for (size_t v = 0; v < out.vertices.size(); ++v) {
            const Influence& inf = rig.influences[v];
            if (inf.weight[0] < 0.6f) continue;
            const glm::vec3 p = posOf(out.vertices[v]);
            if (inf.joint[0] == fingerJoint(f, 2)) {
                reach = std::max(reach, glm::dot(p - fg.points[2], dir));
            } else if (inf.joint[0] == fingerJoint(f, 1)) {
                sum += glm::length(reject(p - fg.points[1], dir));
                ++count;
            }
        }
        if (reach <= 0.0f) reach = glm::distance(fg.points[1], fg.points[2]) * 0.9f;
        fg.points[3] = fg.points[2] + dir * reach;
        fg.radius = count > 0 ? sum / static_cast<float>(count)
            : glm::distance(fg.points[1], fg.points[2]) * 0.35f;
    }
    glm::vec3 knuckles(0.0f);
    for (int f = 1; f < 5; ++f) knuckles += rig.fingers[static_cast<size_t>(f)].points[0] * 0.25f;
    const glm::vec3 across = rig.fingers[1].points[0] - rig.fingers[4].points[0];
    rig.knuckleWidth = std::max(glm::length(across), 1e-4f);
    rig.forward = norm(knuckles - rig.wrist, glm::vec3(0, 0, 1));
    rig.across = norm(reject(across, rig.forward), glm::vec3(1, 0, 0));
    rig.palmNormal = glm::cross(rig.across, rig.forward);
    if (glm::dot(rig.fingers[0].points[3] - knuckles, rig.palmNormal) +
        glm::dot(rig.fingers[2].points[3] - rig.fingers[2].points[0], rig.palmNormal) < 0.0f) {
        rig.palmNormal = -rig.palmNormal;
    }
    rig.source = "skeleton";
    rig.valid = true;
    return true;
}

} // namespace handrig
