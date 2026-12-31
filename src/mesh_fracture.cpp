#include "mesh_fracture.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <limits>
#include <numeric>
#include <unordered_map>

namespace fracture {
namespace {

struct Vtx {
    glm::vec3 p{0.0f};
    glm::vec3 n{0.0f};
    glm::vec2 uv{0.0f};
};

struct Tri {
    std::array<Vtx, 3> v;
    uint32_t material = 0;
    bool inner = false;
    bool thin = false;
    int shell = 0;
    int face = -1; // which cut made this inner triangle
    int src = -1;  // or which source triangle it is a part of
};

struct Plane {
    glm::vec3 n{0.0f, 1.0f, 0.0f}; // points out of the kept half
    float d = 0.0f;
    float dist(const glm::vec3& p) const { return glm::dot(n, p) - d; }
};

struct Random {
    uint32_t state;
    explicit Random(uint32_t seed) : state(seed * 2654435761u ^ 0x9E3779B9u) {}
    float next() {
        state = state * 747796405u + 2891336453u;
        const uint32_t word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
        return static_cast<float>((word >> 22u) ^ word) * 2.3283064365386963e-10f;
    }
    float range(float a, float b) { return a + (b - a) * next(); }
};

// Crossing point of an edge. Both triangles sharing the edge must get the same bits, so the
// ends are always taken in the same order.
Vtx crossing(const Vtx& a, float da, const Vtx& b, float db) {
    const bool swap = std::lexicographical_compare(&b.p.x, &b.p.x + 3, &a.p.x, &a.p.x + 3);
    const Vtx& p = swap ? b : a;
    const Vtx& q = swap ? a : b;
    const float dp = swap ? db : da;
    const float dq = swap ? da : db;
    const float t = dp / (dp - dq);
    return {p.p + (q.p - p.p) * t, p.n + (q.n - p.n) * t, p.uv + (q.uv - p.uv) * t};
}

// Gives points closer than "radius" the same id.
class PointWeld {
public:
    explicit PointWeld(float radius) : r_(radius), cell_(radius * 8.0f) {}
    uint32_t id(const glm::vec3& p) {
        const glm::vec3 q = p / cell_;
        const glm::vec3 lo = glm::floor(q - r_ / cell_);
        const glm::vec3 hi = glm::floor(q + r_ / cell_);
        for (float z = lo.z; z <= hi.z; z += 1.0f) {
            for (float y = lo.y; y <= hi.y; y += 1.0f) {
                for (float x = lo.x; x <= hi.x; x += 1.0f) {
                    const auto it = cells_.find(key({x, y, z}));
                    if (it == cells_.end()) continue;
                    for (uint32_t k : it->second) {
                        const glm::vec3 d = points[k] - p;
                        if (glm::dot(d, d) <= r_ * r_) return k;
                    }
                }
            }
        }
        const uint32_t n = static_cast<uint32_t>(points.size());
        points.push_back(p);
        cells_[key(glm::floor(q))].push_back(n);
        return n;
    }
    std::vector<glm::vec3> points;

private:
    static uint64_t key(const glm::vec3& c) {
        const auto k = [](float f) { return static_cast<uint64_t>(static_cast<int64_t>(f)) & 0x1FFFFFull; };
        return (k(c.x) << 42) | (k(c.y) << 21) | k(c.z);
    }
    float r_;
    float cell_;
    std::unordered_map<uint64_t, std::vector<uint32_t>> cells_;
};

glm::vec3 safeNormal(const glm::vec3& v, const glm::vec3& fallback) {
    const float l = glm::length(v);
    return l > 1e-12f ? v / l : fallback;
}

using Segment = std::pair<glm::vec3, glm::vec3>;

// Splits a triangle. "in" receives the side with dist <= 0, "out" the other (may be null).
// The cut edge, oriented as the closing face needs it, is added to segments.
void splitTri(const Tri& t, const Plane& pl, float eps, std::vector<Tri>& in, std::vector<Tri>* out,
              std::vector<Segment>* segments) {
    std::array<float, 3> d{};
    int inside = 0;
    int outside = 0;
    for (size_t i = 0; i < 3; ++i) {
        d[i] = pl.dist(t.v[i].p);
        if (std::fabs(d[i]) < eps) d[i] = 0.0f;
        inside += d[i] < 0.0f ? 1 : 0;
        outside += d[i] > 0.0f ? 1 : 0;
    }
    if (outside == 0) {
        if (inside == 0 && glm::dot(glm::cross(t.v[1].p - t.v[0].p, t.v[2].p - t.v[0].p), pl.n) < 0.0f) {
            if (out != nullptr) out->push_back(t); // skin of something on the other side
            return;
        }
        in.push_back(t);
        // Edges in the plane bound the cut too. Faces already lying in it add all of theirs,
        // which cancels exactly the area they cover.
        if (segments != nullptr) {
            for (size_t i = 0; i < 3; ++i) {
                const size_t j = (i + 1u) % 3u;
                if (d[i] == 0.0f && d[j] == 0.0f) segments->emplace_back(t.v[j].p, t.v[i].p);
            }
        }
        return;
    }
    if (inside == 0) {
        if (out != nullptr) out->push_back(t);
        return;
    }
    std::array<Vtx, 4> a{};
    std::array<Vtx, 4> b{};
    size_t na = 0;
    size_t nb = 0;
    std::array<glm::vec3, 2> cut{};
    size_t nc = 0;
    size_t enter = 0; // cut point where the outline leaves the kept side
    for (size_t i = 0; i < 3; ++i) {
        const size_t j = (i + 1u) % 3u;
        const Vtx& p = t.v[i];
        const Vtx& q = t.v[j];
        if (d[i] <= 0.0f) a[na++] = p;
        if (d[i] >= 0.0f) b[nb++] = p;
        if (d[i] == 0.0f && nc < 2u) {
            if (d[j] > 0.0f || (d[j] == 0.0f)) enter = nc;
            cut[nc++] = p.p;
        }
        if ((d[i] < 0.0f && d[j] > 0.0f) || (d[i] > 0.0f && d[j] < 0.0f)) {
            const Vtx m = crossing(p, d[i], q, d[j]);
            a[na++] = m;
            b[nb++] = m;
            if (nc < 2u) {
                if (d[i] < 0.0f) enter = nc;
                cut[nc++] = m.p;
            }
        }
    }
    auto emit = [&](const std::array<Vtx, 4>& poly, size_t n, std::vector<Tri>& dst) {
        for (size_t k = 1; k + 1u < n; ++k) {
            Tri r;
            r.v = {poly[0], poly[k], poly[k + 1u]};
            r.material = t.material;
            r.inner = t.inner;
            r.thin = t.thin;
            r.shell = t.shell;
            r.face = t.face;
            r.src = t.src;
            const glm::vec3 c = glm::cross(r.v[1].p - r.v[0].p, r.v[2].p - r.v[0].p);
            if (glm::dot(c, c) > 1e-20f) dst.push_back(r);
        }
    };
    emit(a, na, in);
    if (out != nullptr) emit(b, nb, *out);
    if (segments != nullptr && nc == 2u) segments->emplace_back(cut[1u - enter], cut[enter]);
}

float area2(const glm::vec2& a, const glm::vec2& b, const glm::vec2& c) {
    return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

bool insideLoop(const std::vector<glm::vec2>& loop, const glm::vec2& p) {
    bool in = false;
    for (size_t i = 0, j = loop.size() - 1u; i < loop.size(); j = i++) {
        if ((loop[i].y > p.y) != (loop[j].y > p.y) &&
            p.x < (loop[j].x - loop[i].x) * (p.y - loop[i].y) / (loop[j].y - loop[i].y) + loop[i].x) {
            in = !in;
        }
    }
    return in;
}

float loopArea(const std::vector<glm::vec2>& l) {
    float area = 0.0f;
    for (size_t i = 0; i < l.size(); ++i) {
        const glm::vec2 a = l[i] - l[0];
        const glm::vec2 b = l[(i + 1u) % l.size()] - l[0];
        area += a.x * b.y - b.x * a.y;
    }
    return 0.5f * area;
}

struct Outline {
    std::vector<uint32_t> ids;
    std::vector<glm::vec2> flat;
    float area = 0.0f;
};

// Joins a hole to the outline around it with a cut to the nearest corner it can see.
void bridge(Outline& outer, const Outline& hole) {
    size_t bestO = 0;
    size_t bestH = 0;
    float best = std::numeric_limits<float>::max();
    auto crosses = [](const glm::vec2& a, const glm::vec2& b, const std::vector<glm::vec2>& l) {
        for (size_t i = 0; i < l.size(); ++i) {
            const glm::vec2& c = l[i];
            const glm::vec2& d = l[(i + 1u) % l.size()];
            if (c == a || c == b || d == a || d == b) continue;
            if (area2(a, b, c) * area2(a, b, d) < 0.0f && area2(c, d, a) * area2(c, d, b) < 0.0f) return true;
        }
        return false;
    };
    const size_t step = std::max<size_t>(1u, hole.flat.size() / 24u);
    for (size_t h = 0; h < hole.flat.size(); h += step) {
        for (size_t o = 0; o < outer.flat.size(); ++o) {
            const glm::vec2 d = outer.flat[o] - hole.flat[h];
            const float l = glm::dot(d, d);
            if (l >= best || crosses(hole.flat[h], outer.flat[o], outer.flat) ||
                crosses(hole.flat[h], outer.flat[o], hole.flat)) continue;
            best = l;
            bestO = o;
            bestH = h;
        }
    }
    Outline j;
    auto push = [&](const Outline& src, size_t i) {
        j.ids.push_back(src.ids[i]);
        j.flat.push_back(src.flat[i]);
    };
    for (size_t i = 0; i <= bestO; ++i) push(outer, i);
    for (size_t i = 0; i <= hole.flat.size(); ++i) push(hole, (bestH + i) % hole.flat.size());
    for (size_t i = bestO; i < outer.flat.size(); ++i) push(outer, i);
    j.area = outer.area + hole.area;
    outer = std::move(j);
}

// Closes a cut: links the segments into outlines, takes holes into account, fills them.
void capCut(const std::vector<Segment>& segments, const Plane& pl, float weld, uint32_t material,
            float uvScale, int face, std::vector<Tri>& out) {
    if (segments.size() < 3u) return;
    const glm::vec3 ref = std::fabs(pl.n.y) < 0.9f ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0);
    const glm::vec3 u = glm::normalize(glm::cross(ref, pl.n));
    const glm::vec3 v = glm::cross(pl.n, u);
    PointWeld welder(weld);
    std::unordered_map<uint64_t, int> edges;
    std::vector<std::pair<uint32_t, uint32_t>> order;
    auto edgeKey = [](uint32_t a, uint32_t b) { return (static_cast<uint64_t>(a) << 32) | b; };
    for (const Segment& s : segments) {
        const uint32_t a = welder.id(s.first);
        const uint32_t b = welder.id(s.second);
        if (a == b) continue;
        const auto back = edges.find(edgeKey(b, a));
        if (back != edges.end() && back->second > 0) {
            --back->second;
            continue;
        }
        ++edges[edgeKey(a, b)];
        order.emplace_back(a, b);
    }
    const std::vector<glm::vec3>& pts = welder.points;
    std::vector<std::vector<uint32_t>> next(pts.size());
    for (const auto& [a, b] : order) {
        int& n = edges[edgeKey(a, b)];
        if (n <= 0) continue;
        --n;
        next[a].push_back(b);
    }
    std::vector<Outline> outers;
    std::vector<Outline> holes;
    const auto flatten = [&](uint32_t i) { return glm::vec2(glm::dot(pts[i], u), glm::dot(pts[i], v)); };
    // Chains that do not close (open shells, sloppy imports) start at their loose end and are
    // joined to whatever begins nearest.
    std::vector<int> degree(next.size(), 0);
    for (uint32_t a = 0; a < next.size(); ++a) {
        degree[a] += static_cast<int>(next[a].size());
        for (uint32_t b : next[a]) --degree[b];
    }
    std::vector<uint32_t> starts;
    for (uint32_t a = 0; a < next.size(); ++a) {
        if (degree[a] > 0) starts.push_back(a);
    }
    const size_t looseCount = starts.size();
    for (uint32_t a = 0; a < next.size(); ++a) starts.push_back(a);
    for (uint32_t start : starts) {
        while (!next[start].empty()) {
            Outline loop;
            uint32_t at = start;
            std::unordered_map<uint32_t, size_t> seen;
            while (true) {
                const auto [it, fresh] = seen.emplace(at, loop.ids.size());
                if (!fresh) { // closes here; what came before belongs to another outline
                    const size_t from = it->second;
                    for (size_t k = 0; k < from; ++k) {
                        next[loop.ids[k]].push_back(k + 1u < loop.ids.size() ? loop.ids[k + 1u] : at);
                    }
                    loop.ids.erase(loop.ids.begin(), loop.ids.begin() + static_cast<std::ptrdiff_t>(from));
                    break;
                }
                loop.ids.push_back(at);
                if (next[at].empty()) {
                    uint32_t to = start;
                    float nearest = glm::distance(pts[at], pts[start]);
                    for (size_t k = 0; k < looseCount; ++k) {
                        const float d = glm::distance(pts[at], pts[starts[k]]);
                        if (d < nearest && !next[starts[k]].empty()) {
                            nearest = d;
                            to = starts[k];
                        }
                    }
                    if (to == start) break;
                    at = to;
                    continue;
                }
                const uint32_t to = next[at].back();
                next[at].pop_back();
                at = to;
            }
            if (loop.ids.size() < 3u) continue;
            for (uint32_t i : loop.ids) loop.flat.push_back(flatten(i));
            loop.area = loopArea(loop.flat);
            if (std::fabs(loop.area) < weld * weld) continue;
            (loop.area > 0.0f ? outers : holes).push_back(std::move(loop));
        }
    }
    // A hole belongs to the smallest outline around it. One without an outline comes from an
    // inside-out import and is filled as if it were turned the right way.
    std::sort(holes.begin(), holes.end(), [](const Outline& a, const Outline& b) { return a.area < b.area; });
    const size_t solidOuters = outers.size();
    std::vector<std::vector<size_t>> owned(solidOuters);
    for (size_t h = 0; h < holes.size(); ++h) {
        size_t best = solidOuters;
        for (size_t o = 0; o < solidOuters; ++o) {
            if (outers[o].area <= -holes[h].area || !insideLoop(outers[o].flat, holes[h].flat[0])) continue;
            if (best == solidOuters || outers[o].area < outers[best].area) best = o;
        }
        if (best < solidOuters) {
            owned[best].push_back(h);
        } else {
            Outline f = holes[h];
            std::reverse(f.ids.begin(), f.ids.end());
            std::reverse(f.flat.begin(), f.flat.end());
            f.area = -f.area;
            outers.push_back(std::move(f));
        }
    }
    for (size_t o = 0; o < solidOuters; ++o) {
        for (size_t h : owned[o]) bridge(outers[o], holes[h]);
    }
    for (const Outline& loop : outers) {
        const std::vector<glm::vec2>& flat = loop.flat;
        auto emit = [&](size_t i, size_t j, size_t k) {
            Tri t;
            t.material = material;
            t.inner = true;
            t.shell = -1;
            t.face = face;
            const size_t q[3] = {i, j, k};
            for (size_t c = 0; c < 3; ++c) {
                t.v[c].p = pts[loop.ids[q[c]]];
                t.v[c].n = pl.n;
                t.v[c].uv = flat[q[c]] * uvScale;
            }
            out.push_back(t);
        };
        std::vector<size_t> ring(flat.size());
        std::iota(ring.begin(), ring.end(), size_t{0});
        const float tiny = std::max(loop.area * 1e-7f, 1e-14f);
        while (ring.size() > 3u) {
            size_t pick = ring.size();
            float quality = -1.0f;
            for (size_t i = 0; i < ring.size(); ++i) {
                const glm::vec2& a = flat[ring[(i + ring.size() - 1u) % ring.size()]];
                const glm::vec2& b = flat[ring[i]];
                const glm::vec2& c = flat[ring[(i + 1u) % ring.size()]];
                const float area = area2(a, b, c);
                if (area <= tiny) continue;
                const float longest = std::max(glm::dot(a - b, a - b), std::max(glm::dot(b - c, b - c), glm::dot(c - a, c - a)));
                const float q = area / longest;
                if (q <= quality) continue;
                bool ear = true;
                for (size_t k : ring) {
                    const glm::vec2& p = flat[k];
                    if (p == a || p == b || p == c) continue;
                    if (area2(a, b, p) >= 0.0f && area2(b, c, p) >= 0.0f && area2(c, a, p) >= 0.0f) {
                        ear = false;
                        break;
                    }
                }
                if (!ear) continue;
                pick = i;
                quality = q;
                if (ring.size() > 48u) break; // long outlines: first good ear, not the best
            }
            if (pick == ring.size()) break; // only slivers left
            emit(ring[(pick + ring.size() - 1u) % ring.size()], ring[pick], ring[(pick + 1u) % ring.size()]);
            ring.erase(ring.begin() + static_cast<std::ptrdiff_t>(pick));
        }
        if (ring.size() == 3u) {
            emit(ring[0], ring[1], ring[2]);
        } else {
            for (size_t k = 1; k + 1u < ring.size(); ++k) emit(ring[0], ring[k], ring[k + 1u]);
        }
    }
}

void bounds(const std::vector<Tri>& tris, glm::vec3& lo, glm::vec3& hi) {
    lo = glm::vec3(std::numeric_limits<float>::max());
    hi = -lo;
    for (const Tri& t : tris) {
        for (const Vtx& v : t.v) {
            lo = glm::min(lo, v.p);
            hi = glm::max(hi, v.p);
        }
    }
}

// Keeps the inner side of a plane and closes the cut.
std::vector<Tri> clip(const std::vector<Tri>& tris, const Plane& pl, float eps, uint32_t material,
                      float uvScale, int face) {
    std::vector<Tri> kept;
    kept.reserve(tris.size());
    std::vector<Segment> segments;
    for (const Tri& t : tris) splitTri(t, pl, eps, kept, nullptr, &segments);
    if (kept.size() == tris.size() && segments.empty()) return kept;
    capCut(segments, pl, eps * 40.0f, material, uvScale, face, kept);
    return kept;
}

// Fills an outline that lies in a source triangle, with that triangle's surface attributes.
// Returns false and leaves "out" alone when the area does not come out right.
bool fillLike(const Tri& t, const std::vector<Segment>& segments, float weld, double expected,
              std::vector<Tri>& out) {
    const glm::vec3 c = glm::cross(t.v[1].p - t.v[0].p, t.v[2].p - t.v[0].p);
    const float twice = glm::length(c);
    if (twice < weld * weld) return false;
    Plane pl;
    pl.n = c / twice;
    pl.d = glm::dot(pl.n, t.v[0].p);
    const size_t first = out.size();
    capCut(segments, pl, weld, t.material, 1.0f, t.face, out);
    double got = 0.0;
    for (size_t i = first; i < out.size(); ++i) {
        got += glm::length(glm::cross(out[i].v[1].p - out[i].v[0].p, out[i].v[2].p - out[i].v[0].p));
    }
    if (std::fabs(got - expected) > expected * 0.002 + twice * 1e-4) {
        out.resize(first);
        return false;
    }
    for (size_t i = first; i < out.size(); ++i) {
        out[i].inner = t.inner;
        out[i].shell = t.shell;
        out[i].src = t.src;
        for (Vtx& v : out[i].v) {
            const float w1 = glm::dot(glm::cross(v.p - t.v[0].p, t.v[2].p - t.v[0].p), pl.n) / twice;
            const float w2 = glm::dot(glm::cross(t.v[1].p - t.v[0].p, v.p - t.v[0].p), pl.n) / twice;
            const float w0 = 1.0f - w1 - w2;
            v.n = t.v[0].n * w0 + t.v[1].n * w1 + t.v[2].n * w2;
            v.uv = t.v[0].uv * w0 + t.v[1].uv * w1 + t.v[2].uv * w2;
        }
    }
    return true;
}

double doubleArea(const std::vector<Tri>& tris) {
    double a = 0.0;
    for (const Tri& t : tris) a += glm::length(glm::cross(t.v[1].p - t.v[0].p, t.v[2].p - t.v[0].p));
    return a;
}

// Every cut slices up what earlier cuts and the source left. Puts each flat face back into
// one polygon, drops corners that are straight in all faces they touch, and fills it again.
void tidy(std::vector<Tri>& tris, const std::vector<Plane>& planes, const std::vector<Tri>& source,
          float eps, uint32_t material, float uvScale) {
    const float weld = eps * 40.0f;
    struct Group {
        std::vector<Tri> tris;
        std::vector<std::pair<uint32_t, uint32_t>> edges;
    };
    std::vector<Group> groups(planes.size());
    std::unordered_map<int, size_t> bySource;
    for (const Tri& t : tris) {
        size_t g = static_cast<size_t>(t.face);
        if (t.face < 0) {
            const auto [it, fresh] = bySource.emplace(t.src, groups.size());
            if (fresh) groups.emplace_back();
            g = it->second;
        }
        groups[g].tris.push_back(t);
    }
    PointWeld welder(weld);
    std::vector<uint8_t> hard;
    for (Group& g : groups) {
        std::unordered_map<uint64_t, int> count;
        std::vector<std::pair<uint32_t, uint32_t>> all;
        auto key = [](uint32_t a, uint32_t b) { return (static_cast<uint64_t>(a) << 32) | b; };
        for (const Tri& t : g.tris) {
            const uint32_t id[3] = {welder.id(t.v[0].p), welder.id(t.v[1].p), welder.id(t.v[2].p)};
            for (size_t k = 0; k < 3; ++k) {
                const uint32_t a = id[k];
                const uint32_t b = id[(k + 1u) % 3u];
                if (a == b) continue;
                all.emplace_back(a, b);
                ++count[key(a, b)];
            }
        }
        for (const auto& [a, b] : all) {
            int& n = count[key(a, b)];
            if (n <= 0) continue;
            const auto back = count.find(key(b, a));
            if (back != count.end() && back->second > 0) {
                --n;
                --back->second;
                continue;
            }
        }
        for (const auto& [a, b] : all) {
            int& n = count[key(a, b)];
            if (n <= 0) continue;
            --n;
            g.edges.emplace_back(a, b);
        }
        hard.resize(welder.points.size(), 0u);
        std::unordered_map<uint32_t, uint32_t> in;
        std::unordered_map<uint32_t, uint32_t> out;
        for (const auto& [a, b] : g.edges) {
            if (!out.emplace(a, b).second) hard[a] = 1u;
            if (!in.emplace(b, a).second) hard[b] = 1u;
        }
        for (const auto& [a, b] : g.edges) {
            const auto prev = in.find(a);
            if (prev == in.end()) {
                hard[a] = 1u;
            } else {
                const glm::vec3 d0 = welder.points[a] - welder.points[prev->second];
                const glm::vec3 d1 = welder.points[b] - welder.points[a];
                const float l0 = glm::length(d0);
                const float l1 = glm::length(d1);
                const glm::vec3 off = glm::cross(d0, d1);
                if (glm::dot(d0, d1) <= 0.0f || glm::length(off) > weld * 0.25f * glm::length(d0 + d1) ||
                    glm::length(off) > 2e-3f * l0 * l1 + weld * 0.02f * (l0 + l1)) hard[a] = 1u;
            }
            if (out.find(b) == out.end()) hard[b] = 1u;
        }
    }
    std::vector<Tri> result;
    result.reserve(tris.size());
    std::vector<Segment> segments;
    for (size_t gi = 0; gi < groups.size(); ++gi) {
        const Group& g = groups[gi];
        if (g.tris.empty()) continue;
        std::unordered_map<uint32_t, uint32_t> out;
        for (const auto& [a, b] : g.edges) out.emplace(a, b);
        segments.clear();
        for (const auto& [a, b] : g.edges) {
            if (hard[a] == 0u) continue;
            uint32_t to = b;
            for (size_t guard = 0; hard[to] == 0u && guard < g.edges.size(); ++guard) to = out[to];
            segments.emplace_back(welder.points[a], welder.points[to]);
        }
        const double expected = doubleArea(g.tris);
        if (gi < planes.size()) {
            const size_t first = result.size();
            capCut(segments, planes[gi], weld, material, uvScale, static_cast<int>(gi), result);
            const std::vector<Tri> made(result.begin() + static_cast<std::ptrdiff_t>(first), result.end());
            if (std::fabs(doubleArea(made) - expected) > expected * 0.002) {
                result.resize(first);
                result.insert(result.end(), g.tris.begin(), g.tris.end());
            }
        } else if (!fillLike(source[static_cast<size_t>(g.tris[0].src)], segments, weld, expected, result)) {
            result.insert(result.end(), g.tris.begin(), g.tris.end());
        }
    }
    tris.swap(result);
}

// What remains of a triangle after a convex body took "inside" out of it.
bool remainder(const Tri& t, const std::vector<Tri>& inside, float weld, std::vector<Tri>& out) {
    const glm::vec3 c = glm::cross(t.v[1].p - t.v[0].p, t.v[2].p - t.v[0].p);
    const float twice = glm::length(c);
    float shortest = std::numeric_limits<float>::max();
    for (size_t k = 0; k < 3; ++k) {
        const float side = glm::distance(t.v[k].p, t.v[(k + 1u) % 3u].p);
        shortest = std::min(shortest, std::min(side, twice / std::max(side, 1e-12f)));
    }
    if (shortest < weld * 8.0f) return false;
    std::vector<Segment> segments;
    for (const Tri& i : inside) {
        for (size_t k = 0; k < 3; ++k) segments.emplace_back(i.v[(k + 1u) % 3u].p, i.v[k].p);
    }
    for (size_t k = 0; k < 3; ++k) {
        const glm::vec3 a = t.v[k].p;
        const glm::vec3 b = t.v[(k + 1u) % 3u].p;
        const glm::vec3 ab = b - a;
        const float len2 = glm::dot(ab, ab);
        std::vector<std::pair<float, glm::vec3>> on{{0.0f, a}, {1.0f, b}};
        for (const Tri& i : inside) {
            for (const Vtx& v : i.v) {
                const float s = glm::dot(v.p - a, ab) / len2;
                if (s <= 0.0f || s >= 1.0f) continue;
                const glm::vec3 off = v.p - (a + ab * s);
                if (glm::dot(off, off) < weld * weld * 0.25f) on.emplace_back(s, v.p);
            }
        }
        std::sort(on.begin(), on.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
        for (size_t i = 0; i + 1u < on.size(); ++i) segments.emplace_back(on[i].second, on[i + 1u].second);
    }
    return fillLike(t, segments, weld, std::max(0.0, twice - doubleArea(inside)), out);
}

glm::vec3 stretchFor(Style style, const glm::vec3& grain, const glm::vec3& normal) {
    // Returned as "how much longer a piece is along each world axis".
    glm::vec3 s(1.0f);
    const glm::vec3 g = glm::abs(grain);
    const glm::vec3 n = glm::abs(normal);
    switch (style) {
        case Style::Splinters: s += g * 4.5f; break;
        case Style::Plates: s -= n * 0.55f; break;
        case Style::Shards: s -= n * 0.80f; break;
        case Style::Blocks: s.y *= 0.72f; break;
        case Style::Rubble: break;
    }
    return glm::max(s, glm::vec3(0.15f));
}

struct Cell {
    glm::vec3 site{0.0f};
    std::vector<Plane> planes;
};

std::vector<Cell> voronoi(const std::vector<glm::vec3>& sites, const glm::vec3& stretch) {
    const glm::vec3 w = 1.0f / (stretch * stretch);
    std::vector<Cell> cells(sites.size());
    for (size_t i = 0; i < sites.size(); ++i) {
        cells[i].site = sites[i];
        std::vector<std::pair<float, size_t>> order;
        for (size_t j = 0; j < sites.size(); ++j) {
            if (j == i) continue;
            const glm::vec3 d = (sites[j] - sites[i]) / stretch;
            order.emplace_back(glm::dot(d, d), j);
        }
        std::sort(order.begin(), order.end());
        for (const auto& [unused, j] : order) {
            (void)unused;
            const glm::vec3 d = sites[j] - sites[i];
            const glm::vec3 g = d * w;
            const float l = glm::length(g);
            if (l < 1e-9f) continue;
            Plane p;
            p.n = g / l;
            p.d = glm::dot(p.n, (sites[i] + sites[j]) * 0.5f);
            cells[i].planes.push_back(p);
        }
    }
    return cells;
}

float signedVolume(const std::vector<Tri>& tris, const glm::vec3& c) {
    float v = 0.0f;
    for (const Tri& t : tris) if (!t.thin) v += glm::dot(t.v[0].p - c, glm::cross(t.v[1].p - c, t.v[2].p - c)) / 6.0f;
    return v;
}

MeshPart toMesh(const std::vector<Tri>& tris, const glm::vec3& origin) {
    MeshPart m;
    struct Key {
        std::array<float, 8> f;
        bool operator==(const Key& o) const { return f == o.f; }
    };
    struct Hash {
        size_t operator()(const Key& k) const {
            uint64_t h = 1469598103934665603ull;
            for (float x : k.f) {
                uint32_t b = 0;
                static_assert(sizeof(b) == sizeof(x));
                std::copy_n(reinterpret_cast<const unsigned char*>(&x), sizeof(x), reinterpret_cast<unsigned char*>(&b));
                h = (h ^ b) * 1099511628211ull;
            }
            return static_cast<size_t>(h);
        }
    };
    std::unordered_map<Key, uint32_t, Hash> seen;
    seen.reserve(tris.size() * 2u);
    m.boundsMin = glm::vec3(std::numeric_limits<float>::max());
    m.boundsMax = -m.boundsMin;
    for (const Tri& t : tris) {
        for (const Vtx& v : t.v) {
            const glm::vec3 p = v.p - origin;
            const glm::vec3 n = safeNormal(v.n, glm::vec3(0, 1, 0));
            const Key key{{p.x, p.y, p.z, n.x, n.y, n.z, v.uv.x, v.uv.y}};
            const auto [it, fresh] = seen.emplace(key, static_cast<uint32_t>(m.vertices.size()));
            if (fresh) {
                Vertex out{};
                for (int k = 0; k < 3; ++k) {
                    out.position[k] = p[k];
                    out.normal[k] = n[k];
                }
                out.uv[0] = v.uv.x;
                out.uv[1] = v.uv.y;
                m.vertices.push_back(out);
                m.boundsMin = glm::min(m.boundsMin, p);
                m.boundsMax = glm::max(m.boundsMax, p);
            }
            m.indices.push_back(it->second);
        }
        m.triangleMaterials.push_back(t.material);
    }
    if (tris.empty()) m.boundsMin = m.boundsMax = glm::vec3(0.0f);
    return m;
}

bool toPiece(const std::vector<Tri>& tris, float minVolume, Piece& out, float extraVolume = 0.0f) {
    if (tris.empty() || (tris.size() < 4u && extraVolume <= 0.0f)) return false;
    glm::vec3 lo, hi;
    bounds(tris, lo, hi);
    const glm::vec3 ext = hi - lo;
    out.center = 0.5f * (lo + hi);
    out.volume = extraVolume > 0.0f ? extraVolume : std::fabs(signedVolume(tris, out.center));
    if (out.volume < minVolume) return false;
    if (std::max(ext.x, std::max(ext.y, ext.z)) < 1e-4f) return false;
    out.mesh = toMesh(tris, out.center);
    return !out.mesh.empty();
}

std::vector<Tri> loadTris(const SourceMesh& s) {
    std::vector<Tri> tris;
    const size_t n = s.indices->size() / 3u;
    const bool perTri = s.triangleMaterials != nullptr && s.triangleMaterials->size() == n;
    tris.resize(n);
    for (size_t t = 0; t < n; ++t) {
        for (size_t k = 0; k < 3; ++k) {
            const Vertex& v = (*s.vertices)[(*s.indices)[t * 3u + k]];
            tris[t].v[k].p = {v.position[0], v.position[1], v.position[2]};
            tris[t].v[k].n = {v.normal[0], v.normal[1], v.normal[2]};
            tris[t].v[k].uv = {v.uv[0], v.uv[1]};
        }
        tris[t].src = static_cast<int>(t);
        tris[t].material = perTri ? (*s.triangleMaterials)[t] : s.materialIndex;
        tris[t].thin = s.thinMaterials != nullptr && tris[t].material < s.thinMaterials->size() &&
            (*s.thinMaterials)[tris[t].material] != 0u;
    }
    return tris;
}

// Texture repeats per unit length on the original surface, so inner faces match it.
float measureUv(const std::vector<Tri>& tris) {
    double uvArea = 0.0;
    double area = 0.0;
    for (const Tri& t : tris) {
        area += 0.5 * glm::length(glm::cross(t.v[1].p - t.v[0].p, t.v[2].p - t.v[0].p));
        uvArea += 0.5 * std::fabs(area2(t.v[0].uv, t.v[1].uv, t.v[2].uv));
    }
    if (area < 1e-12 || uvArea < 1e-12) return 1.0f;
    return static_cast<float>(std::sqrt(uvArea / area));
}

glm::vec3 grainOf(const glm::vec3& ext) {
    if (ext.y >= ext.x && ext.y >= ext.z) return {0, 1, 0};
    return ext.x >= ext.z ? glm::vec3(1, 0, 0) : glm::vec3(0, 0, 1);
}

glm::vec3 thinOf(const glm::vec3& ext) {
    if (ext.y <= ext.x && ext.y <= ext.z) return {0, 1, 0};
    return ext.x <= ext.z ? glm::vec3(1, 0, 0) : glm::vec3(0, 0, 1);
}

using SheetTaker = std::function<float(const std::vector<Plane>&, std::vector<Tri>&)>;

std::vector<Piece> breakSolid(const std::vector<Tri>& solid, const std::vector<Tri>& source,
                              const std::vector<Plane>& solidFaces,
                              const std::vector<glm::vec3>& sites,
                              const glm::vec3& stretch, float eps, uint32_t material, float uvScale,
                              float minVolume, const SheetTaker& takeFlat = {}) {
    std::vector<Piece> pieces;
    for (const Cell& cell : voronoi(sites, stretch)) {
        std::vector<Tri> part = solid;
        std::vector<Plane> faces = solidFaces;
        for (const Plane& pl : cell.planes) {
            if (part.empty()) break;
            // Neighbours beyond the current piece cannot touch it any more.
            bool crosses = false;
            for (const Tri& t : part) {
                if (pl.dist(t.v[0].p) > eps || pl.dist(t.v[1].p) > eps || pl.dist(t.v[2].p) > eps) {
                    crosses = true;
                    break;
                }
            }
            if (!crosses) continue;
            part = clip(part, pl, eps, material, uvScale, static_cast<int>(faces.size()));
            faces.push_back(pl);
        }
        tidy(part, faces, source, eps, material, uvScale);
        float extra = 0.0f;
        if (takeFlat) {
            glm::vec3 lo, hi;
            bounds(part, lo, hi);
            const float own = part.empty() ? 0.0f : std::fabs(signedVolume(part, 0.5f * (lo + hi)));
            const float flat = takeFlat(cell.planes, part);
            if (flat > 0.0f) extra = own + flat;
        }
        Piece p;
        if (toPiece(part, extra > 0.0f ? 0.0f : minVolume, p, extra)) pieces.push_back(std::move(p));
    }
    return pieces;
}

// Connected parts, numbered from 0 in order of appearance.
std::vector<int> components(const std::vector<Tri>& tris, float weld) {
    PointWeld welder(weld);
    std::vector<uint32_t> parent;
    auto find = [&](uint32_t c) {
        while (parent[c] != c) {
            parent[c] = parent[parent[c]];
            c = parent[c];
        }
        return c;
    };
    std::vector<uint32_t> first(tris.size());
    for (size_t i = 0; i < tris.size(); ++i) {
        uint32_t root = 0;
        for (size_t k = 0; k < 3; ++k) {
            const uint32_t id = welder.id(tris[i].v[k].p);
            while (parent.size() <= id) parent.push_back(static_cast<uint32_t>(parent.size()));
            if (k == 0) root = find(id);
            else parent[find(id)] = root;
            root = find(root);
        }
        first[i] = root;
    }
    std::vector<int> label(parent.size(), -1);
    std::vector<int> out(tris.size());
    int count = 0;
    for (size_t i = 0; i < tris.size(); ++i) {
        int& l = label[find(first[i])];
        if (l < 0) l = count++;
        out[i] = l;
    }
    return out;
}

// Leaves, and shells that are a single sheet: nothing inside to fill. A sheet has a long rim
// for its area (a disc 12.6, a square 16), an open tube or a box without a floor has not.
std::vector<uint8_t> findSheets(const std::vector<Tri>& tris, float weld) {
    std::vector<uint8_t> sheet(tris.size(), 0u);
    int shells = 0;
    for (const Tri& t : tris) shells = std::max(shells, t.shell + 1);
    std::vector<double> area(static_cast<size_t>(shells), 0.0);
    std::vector<double> rim(static_cast<size_t>(shells), 0.0);
    PointWeld welder(weld);
    struct Side { int uses = 0; int shell = 0; float length = 0.0f; };
    std::unordered_map<uint64_t, Side> sides;
    sides.reserve(tris.size() * 2u);
    for (const Tri& t : tris) {
        if (t.thin || t.shell < 0) continue;
        area[static_cast<size_t>(t.shell)] += 0.5 * glm::length(glm::cross(t.v[1].p - t.v[0].p, t.v[2].p - t.v[0].p));
        const uint32_t id[3] = {welder.id(t.v[0].p), welder.id(t.v[1].p), welder.id(t.v[2].p)};
        for (size_t k = 0; k < 3; ++k) {
            const uint32_t a = std::min(id[k], id[(k + 1u) % 3u]);
            const uint32_t b = std::max(id[k], id[(k + 1u) % 3u]);
            if (a == b) continue;
            Side& s = sides[(static_cast<uint64_t>(a) << 32) | b];
            ++s.uses;
            s.shell = t.shell;
            s.length = glm::distance(t.v[k].p, t.v[(k + 1u) % 3u].p);
        }
    }
    for (const auto& [unused, s] : sides) {
        (void)unused;
        if (s.uses == 1) rim[static_cast<size_t>(s.shell)] += static_cast<double>(s.length);
    }
    for (size_t i = 0; i < tris.size(); ++i) {
        const size_t s = static_cast<size_t>(std::max(tris[i].shell, 0));
        sheet[i] = tris[i].thin || rim[s] * rim[s] > 9.0 * area[s] ? 1u : 0u;
    }
    return sheet;
}

// Gives a cut-out patch of a sheet a back and sides, so it falls as a solid piece.
void thicken(std::vector<Tri>& tris, const glm::vec3& outward, float thickness, float weld,
             uint32_t material, float uvScale, bool rimOnly) {
    PointWeld welder(weld);
    std::vector<glm::vec3> normal;
    const size_t n = tris.size();
    std::vector<std::array<uint32_t, 3>> id(n);
    std::unordered_map<uint64_t, int> uses;
    const auto key = [](uint32_t a, uint32_t b) { return (static_cast<uint64_t>(a) << 32) | b; };
    for (size_t i = 0; i < n; ++i) {
        glm::vec3 g = glm::cross(tris[i].v[1].p - tris[i].v[0].p, tris[i].v[2].p - tris[i].v[0].p);
        if (glm::dot(g, outward) < 0.0f) g = -g;
        for (size_t k = 0; k < 3; ++k) {
            id[i][k] = welder.id(tris[i].v[k].p);
            normal.resize(welder.points.size(), glm::vec3(0.0f));
            normal[id[i][k]] += g;
        }
        for (size_t k = 0; k < 3; ++k) ++uses[key(id[i][k], id[i][(k + 1u) % 3u])];
    }
    const auto back = [&](uint32_t p) { return welder.points[p] - safeNormal(normal[p], outward) * thickness; };
    std::vector<Tri> added;
    const auto face = [&](const glm::vec3& a, const glm::vec3& b, const glm::vec3& c) {
        Tri t;
        const glm::vec3 g = safeNormal(glm::cross(b - a, c - a), outward);
        const glm::vec3 u = std::fabs(g.y) < 0.9f ? glm::normalize(glm::cross(glm::vec3(0, 1, 0), g)) : glm::vec3(1, 0, 0);
        const glm::vec3 w = glm::cross(g, u);
        const glm::vec3 p[3] = {a, b, c};
        for (size_t k = 0; k < 3; ++k) t.v[k] = {p[k], g, glm::vec2(glm::dot(p[k], u), glm::dot(p[k], w)) * uvScale};
        t.material = material;
        t.inner = true;
        t.shell = -1;
        added.push_back(t);
    };
    for (size_t i = 0; i < n; ++i) {
        const bool facesOut = glm::dot(glm::cross(tris[i].v[1].p - tris[i].v[0].p, tris[i].v[2].p - tris[i].v[0].p), outward) >= 0.0f;
        if (!rimOnly) {
            if (facesOut) face(back(id[i][0]), back(id[i][2]), back(id[i][1]));
            else face(back(id[i][0]), back(id[i][1]), back(id[i][2]));
        }
        for (size_t k = 0; k < 3; ++k) {
            const uint32_t a = id[i][k];
            const uint32_t b = id[i][(k + 1u) % 3u];
            if (a == b || uses.count(key(b, a)) != 0u) continue;
            const glm::vec3& pa = welder.points[a];
            const glm::vec3& pb = welder.points[b];
            // The piece shows its sides outward, the hole it left shows them inward.
            if (facesOut != rimOnly) {
                face(pb, pa, back(a));
                face(pb, back(a), back(b));
            } else {
                face(pa, pb, back(b));
                face(pa, back(b), back(a));
            }
        }
    }
    if (rimOnly) tris.clear();
    tris.insert(tris.end(), added.begin(), added.end());
}

float surface(const std::vector<Tri>& tris) { return static_cast<float>(0.5 * doubleArea(tris)); }

// The part of loose sheets and leaves inside a cell, ready to join a piece.
float takeSheets(const std::vector<Tri>& sheets, const std::vector<Plane>& planes, float eps,
                 const glm::vec3& outward, float thickness, uint32_t material, float uvScale,
                 std::vector<Tri>& out) {
    std::vector<Tri> part = sheets;
    for (const Plane& pl : planes) {
        std::vector<Tri> kept;
        kept.reserve(part.size());
        for (const Tri& t : part) splitTri(t, pl, eps, kept, nullptr, nullptr);
        part.swap(kept);
        if (part.empty()) return 0.0f;
    }
    std::vector<Tri> solid;
    float volume = 0.0f;
    for (const Tri& t : part) {
        if (t.thin) out.push_back(t);
        else solid.push_back(t);
    }
    volume += surface(solid) * thickness + (surface(part) - surface(solid)) * thickness * 0.1f;
    if (!solid.empty()) {
        thicken(solid, outward, thickness, eps * 40.0f, material, uvScale, false);
        out.insert(out.end(), solid.begin(), solid.end());
    }
    return volume;
}

void renumber(std::vector<Tri>& tris) {
    for (size_t i = 0; i < tris.size(); ++i) tris[i].src = static_cast<int>(i);
}

} // namespace

static CarveResult carveImpl(const SourceMesh& source, const Bite& bite, AnchorFn anchored,
                             const void* user, const std::vector<int>* forced) {
    CarveResult result;
    if (source.vertices == nullptr || source.indices == nullptr || source.indices->size() < 3u) return result;
    std::vector<Tri> tris = loadTris(source);
    glm::vec3 lo, hi;
    bounds(tris, lo, hi);
    const glm::vec3 ext = hi - lo;
    const float r = std::max(bite.radius, 1e-3f);
    // Points closer than this to a cut count as on it. Must stay far below the welding
    // distance: where a long edge meets subdivided ones, both sides are cut separately.
    const float eps = std::max(glm::length(ext), glm::length(glm::max(glm::abs(lo), glm::abs(hi)))) * 6e-7f;
    const float uvScale = bite.uvPerUnit > 0.0f ? bite.uvPerUnit : measureUv(tris);
    const glm::vec3 grain = grainOf(ext);
    const glm::vec3 normal = safeNormal(bite.normal, glm::vec3(0, 0, 1));
    Random rnd(bite.seed);
    {
        const std::vector<int> shells = components(tris, eps * 40.0f);
        for (size_t i = 0; i < tris.size(); ++i) tris[i].shell = shells[i];
    }

    // The bite: an irregular convex body around the hit, shaped by the material.
    glm::vec3 shape(1.0f);
    if (bite.style == Style::Splinters) shape = glm::vec3(0.62f) + glm::abs(grain) * 1.1f;
    if (bite.style == Style::Plates || bite.style == Style::Shards) shape = glm::vec3(1.0f) - glm::abs(normal) * 0.25f;
    std::vector<Plane> hull;
    constexpr int kFaces = 13;
    const float turn = rnd.range(0.0f, 6.2831853f);
    for (int i = 0; i < kFaces; ++i) {
        const float y = 1.0f - 2.0f * (static_cast<float>(i) + 0.5f) / static_cast<float>(kFaces);
        const float a = turn + 2.39996323f * static_cast<float>(i);
        const float q = std::sqrt(std::max(0.0f, 1.0f - y * y));
        glm::vec3 d(std::cos(a) * q, y, std::sin(a) * q);
        d = glm::normalize(d + 0.22f * glm::vec3(rnd.range(-1, 1), rnd.range(-1, 1), rnd.range(-1, 1)));
        Plane pl;
        pl.n = glm::normalize(d / shape);
        pl.d = glm::dot(pl.n, bite.center) + r * rnd.range(0.72f, 1.02f) * glm::length(d * shape);
        hull.push_back(pl);
    }

    // Sheets and leaves have no inside: they are cut apart from the solid shells.
    std::vector<Tri> flats;
    {
        const std::vector<uint8_t> flat = findSheets(tris, eps * 40.0f);
        std::vector<Tri> solid;
        solid.reserve(tris.size());
        for (size_t i = 0; i < tris.size(); ++i) (flat[i] != 0u ? flats : solid).push_back(tris[i]);
        tris.swap(solid);
        renumber(tris);
    }

    // Only triangles near the bite take part; the rest of the mesh is copied as it is.
    const float reach = r * 1.35f * std::max(shape.x, std::max(shape.y, shape.z));
    std::vector<Tri> rest;
    std::vector<Tri> nearby;
    rest.reserve(tris.size());
    for (const Tri& t : tris) {
        const glm::vec3 tlo = glm::min(t.v[0].p, glm::min(t.v[1].p, t.v[2].p));
        const glm::vec3 thi = glm::max(t.v[0].p, glm::max(t.v[1].p, t.v[2].p));
        const glm::vec3 c = glm::clamp(bite.center, tlo, thi);
        if (glm::distance(c, bite.center) <= reach) nearby.push_back(t);
        else rest.push_back(t);
    }
    // Filling a cut needs the whole outline, so the inside starts from every triangle.
    std::vector<Tri> bit;
    if (!nearby.empty()) bit = tris;
    for (size_t f = 0; f < hull.size() && !bit.empty(); ++f) {
        bit = clip(bit, hull[f], eps, bite.innerMaterial, uvScale, static_cast<int>(f));
    }
    if (!bit.empty()) tidy(bit, hull, tris, eps, bite.innerMaterial, uvScale);
    if (!bit.empty() && std::fabs(signedVolume(bit, bite.center)) < r * r * r * 0.002f) bit.clear();
    std::vector<Tri> cutFlats;
    const float sheetThickness = r * 0.22f;
    for (const Tri& t : flats) {
        const glm::vec3 tlo = glm::min(t.v[0].p, glm::min(t.v[1].p, t.v[2].p));
        const glm::vec3 thi = glm::max(t.v[0].p, glm::max(t.v[1].p, t.v[2].p));
        if (glm::distance(glm::clamp(bite.center, tlo, thi), bite.center) > reach) {
            rest.push_back(t);
            continue;
        }
        std::vector<Tri> inside{t};
        for (const Plane& pl : hull) {
            std::vector<Tri> stay;
            for (const Tri& s : inside) splitTri(s, pl, eps, stay, &rest, nullptr);
            inside.swap(stay);
        }
        cutFlats.insert(cutFlats.end(), inside.begin(), inside.end());
    }
    if (bit.empty() && cutFlats.empty()) return result;
    {
        std::vector<Tri> edge; // a broken sheet shows how thick it is
        for (const Tri& t : cutFlats) {
            if (!t.thin) edge.push_back(t);
        }
        if (!edge.empty()) {
            thicken(edge, normal, sheetThickness, eps * 40.0f, bite.innerMaterial, uvScale, true);
            rest.insert(rest.end(), edge.begin(), edge.end());
        }
    }
    // Outside: each near triangle minus the part of it that went with the bite.
    std::unordered_map<int, std::vector<Tri>> taken;
    for (const Tri& t : bit) {
        if (t.face < 0) taken[t.src].push_back(t);
    }
    for (const Tri& t : nearby) {
        const auto it = taken.find(t.src);
        if (it == taken.end()) {
            rest.push_back(t); // the bite passes by
            continue;
        }
        if (remainder(t, it->second, eps * 40.0f, rest)) continue;
        // Too thin to outline: slice it plane by plane.
        std::vector<Tri> inside{t};
        for (const Plane& pl : hull) {
            std::vector<Tri> stay;
            for (const Tri& s : inside) splitTri(s, pl, eps, stay, &rest, nullptr);
            inside.swap(stay);
        }
    }
    // The walls of the hole are the inner faces of the bite, seen from the other side.
    for (const Tri& t : bit) {
        if (!t.inner) continue;
        Tri w = t;
        std::swap(w.v[1], w.v[2]);
        for (Vtx& v : w.v) v.n = -v.n;
        rest.push_back(w);
    }
    result.changed = true;

    // Pieces out of the bite.
    {
        glm::vec3 blo, bhi;
        {
            std::vector<Tri> all = bit;
            all.insert(all.end(), cutFlats.begin(), cutFlats.end());
            bounds(all, blo, bhi);
        }
        const int count = bite.style == Style::Shards ? 14 : bite.style == Style::Splinters ? 7 :
            bite.style == Style::Plates ? 9 : 8;
        std::vector<glm::vec3> sites;
        for (int guard = 0; guard < 400 && static_cast<int>(sites.size()) < count; ++guard) {
            const glm::vec3 p(rnd.range(blo.x, bhi.x), rnd.range(blo.y, bhi.y), rnd.range(blo.z, bhi.z));
            bool ok = true;
            for (const Plane& pl : hull) ok = ok && pl.dist(p) < -r * 0.05f;
            const glm::vec3 st = stretchFor(bite.style, grain, normal);
            for (const glm::vec3& s : sites) {
                ok = ok && glm::length((s - p) / st) > r * (guard < 200 ? 0.42f : 0.22f);
            }
            if (ok) sites.push_back(p);
        }
        if (sites.empty()) sites.push_back(bite.center);
        result.pieces = breakSolid(bit, tris, hull, sites, stretchFor(bite.style, grain, normal), eps,
            bite.innerMaterial, uvScale, r * r * r * 0.0004f,
            [&](const std::vector<Plane>& planes, std::vector<Tri>& part) {
                return takeSheets(cutFlats, planes, eps, normal, sheetThickness, bite.innerMaterial, uvScale, part);
            });
    }

    // Parts of the rest that hang on nothing.
    {
        std::vector<int> group = components(rest, eps * 40.0f);
        const int count = rest.empty() ? 0 : *std::max_element(group.begin(), group.end()) + 1;
        if (count > 0) {
            struct Info {
                glm::vec3 lo{std::numeric_limits<float>::max()};
                glm::vec3 hi{-std::numeric_limits<float>::max()};
                int shell = -1;
                bool touched = false;
                bool held = false;
                bool thin = true;
                int host = -1; // the part that carries these leaves
            };
            std::vector<Info> info(static_cast<size_t>(count));
            for (size_t i = 0; i < rest.size(); ++i) {
                Info& g = info[static_cast<size_t>(group[i])];
                g.touched = g.touched || rest[i].inner;
                g.thin = g.thin && rest[i].thin;
                if (rest[i].shell >= 0) g.shell = rest[i].shell;
                for (const Vtx& v : rest[i].v) {
                    g.lo = glm::min(g.lo, v.p);
                    g.hi = glm::max(g.hi, v.p);
                    g.held = g.held || anchored == nullptr || anchored(v.p, user);
                }
            }
            if (anchored == nullptr && forced == nullptr) {
                // Lying free: the biggest part stays the body, what is cut off it comes away.
                size_t biggest = 0;
                float size = -1.0f;
                for (size_t k = 0; k < info.size(); ++k) {
                    const glm::vec3 e = info[k].hi - info[k].lo;
                    const float v = (e.x + 1e-4f) * (e.y + 1e-4f) * (e.z + 1e-4f);
                    if (info[k].thin || v <= size) continue;
                    size = v;
                    biggest = k;
                }
                for (size_t k = 0; k < info.size(); ++k) info[k].held = k == biggest;
            }
            for (Info& g : info) g.held = g.thin || g.held || !g.touched;
            // Models are often many separate shells (every brick its own). Shells that touch
            // hold each other; halves of one shell do not, they have just been
            // cut apart, unless one still sits around the other.
            const glm::vec3 slack(std::max(glm::length(ext) * 1e-3f, eps * 4.0f));
            for (bool grew = true; grew;) {
                grew = false;
                for (Info& g : info) {
                    if (g.held) continue;
                    for (const Info& h : info) {
                        if (!h.held || h.thin || glm::any(glm::greaterThan(g.lo - slack, h.hi)) ||
                            glm::any(glm::greaterThan(h.lo, g.hi + slack))) continue;
                        const glm::vec3 both = glm::max(glm::min(g.hi, h.hi) - glm::max(g.lo, h.lo), 0.0f);
                        const glm::vec3 a = g.hi - g.lo;
                        const glm::vec3 b = h.hi - h.lo;
                        const bool nested = both.x * both.y * both.z >
                            0.25f * std::min(a.x * a.y * a.z, b.x * b.y * b.z);
                        if (h.shell != g.shell || nested) {
                            g.held = true;
                            grew = true;
                            break;
                        }
                    }
                }
            }
            if (forced != nullptr) {
                for (Info& g : info) g.held = true;
                for (int k : *forced) {
                    if (k >= 0 && k < count) info[static_cast<size_t>(k)].held = false;
                }
            }
            for (Info& g : info) {
                if (!g.thin) continue;
                g.held = true;
                int carrier = -1;
                for (size_t k = 0; k < info.size(); ++k) {
                    const Info& h = info[k];
                    if (h.thin || glm::any(glm::greaterThan(g.lo - slack, h.hi)) ||
                        glm::any(glm::greaterThan(h.lo, g.hi + slack))) continue;
                    if (h.held) {
                        carrier = -1;
                        break;
                    }
                    carrier = static_cast<int>(k);
                }
                g.host = carrier;
            }
            for (int k = 0; k < count; ++k) {
                if (!info[static_cast<size_t>(k)].held) result.loose.push_back(k);
            }
            std::vector<std::vector<Tri>> loose(static_cast<size_t>(count));
            std::vector<Tri> stay;
            stay.reserve(rest.size());
            for (size_t i = 0; i < rest.size(); ++i) {
                const size_t g = static_cast<size_t>(group[i]);
                if (info[g].host >= 0) loose[static_cast<size_t>(info[g].host)].push_back(rest[i]);
                else (info[g].held ? stay : loose[g]).push_back(rest[i]);
            }
            for (const std::vector<Tri>& part : loose) {
                Piece p;
                if (toPiece(part, r * r * r * 0.0002f, p)) result.islands.push_back(std::move(p));
            }
            rest.swap(stay);
        }
    }
    result.rest = toMesh(rest, glm::vec3(0.0f));
    return result;
}

CarveResult carve(const SourceMesh& source, const Bite& bite, AnchorFn anchored, const void* user) {
    return carveImpl(source, bite, anchored, user, nullptr);
}

CarveResult recarve(const SourceMesh& source, const Bite& bite, const std::vector<int>& loose) {
    return carveImpl(source, bite, nullptr, nullptr, &loose);
}

std::vector<Piece> shatter(const SourceMesh& source, int pieceCount, Style style, uint32_t seed,
                           uint32_t innerMaterial) {
    if (source.vertices == nullptr || source.indices == nullptr || source.indices->size() < 3u) return {};
    std::vector<Tri> tris = loadTris(source);
    glm::vec3 lo, hi;
    bounds(tris, lo, hi);
    const glm::vec3 ext = glm::max(hi - lo, glm::vec3(1e-4f));
    const float size = glm::length(ext);
    const glm::vec3 stretch = stretchFor(style, grainOf(ext), thinOf(ext));
    Random rnd(seed);
    // Best-candidate sampling in the stretched space gives evenly sized pieces.
    std::vector<glm::vec3> sites;
    const int count = std::clamp(pieceCount, 2, 40);
    for (int i = 0; i < count; ++i) {
        glm::vec3 best(0.0f);
        float bestD = -1.0f;
        for (int c = 0; c < 12; ++c) {
            const glm::vec3 p = lo + ext * glm::vec3(rnd.next(), rnd.next(), rnd.next());
            float d = std::numeric_limits<float>::max();
            for (const glm::vec3& s : sites) d = std::min(d, glm::length((s - p) / stretch));
            if (d > bestD) {
                bestD = d;
                best = p;
            }
        }
        sites.push_back(best);
    }
    const float eps = std::max(size, glm::length(glm::max(glm::abs(lo), glm::abs(hi)))) * 6e-7f;
    const float uvScale = measureUv(tris);
    {
        const std::vector<int> shells = components(tris, eps * 40.0f);
        for (size_t i = 0; i < tris.size(); ++i) tris[i].shell = shells[i];
    }
    const std::vector<uint8_t> flat = findSheets(tris, eps * 40.0f);
    std::vector<Tri> flats;
    std::vector<Tri> solid;
    for (size_t i = 0; i < tris.size(); ++i) (flat[i] != 0u ? flats : solid).push_back(tris[i]);
    renumber(solid);
    glm::vec3 outward(0.0f);
    for (const Tri& t : flats) outward += glm::cross(t.v[1].p - t.v[0].p, t.v[2].p - t.v[0].p);
    outward = safeNormal(outward, thinOf(ext));
    const float thickness = std::min(size * 0.03f, std::max(ext.x, std::max(ext.y, ext.z)) * 0.04f);
    return breakSolid(solid, solid, {}, sites, stretch, eps, innerMaterial, uvScale,
        ext.x * ext.y * ext.z * 1e-5f, [&](const std::vector<Plane>& planes, std::vector<Tri>& part) {
            return flats.empty() ? 0.0f
                : takeSheets(flats, planes, eps, outward, thickness, innerMaterial, uvScale, part);
        });
}

FellResult fell(const SourceMesh& source, const glm::vec3& at, const glm::vec3& up,
                uint32_t innerMaterial, float uvPerUnit) {
    FellResult result;
    if (source.vertices == nullptr || source.indices == nullptr || source.indices->size() < 3u) return result;
    std::vector<Tri> wood = loadTris(source);
    glm::vec3 lo, hi;
    bounds(wood, lo, hi);
    const float eps = std::max(glm::length(hi - lo), glm::length(glm::max(glm::abs(lo), glm::abs(hi)))) * 6e-7f;
    const float uvScale = uvPerUnit > 0.0f ? uvPerUnit : measureUv(wood);
    std::vector<Tri> leaves;
    std::vector<Tri> solid;
    for (const Tri& t : wood) (t.thin ? leaves : solid).push_back(t);
    renumber(solid);
    Plane cut;
    cut.n = safeNormal(up, glm::vec3(0, 1, 0));
    cut.d = glm::dot(cut.n, at);
    std::vector<Tri> below = clip(solid, cut, eps, innerMaterial, uvScale, -2);
    std::vector<Tri> above = clip(solid, Plane{-cut.n, -cut.d}, eps, innerMaterial, uvScale, -2);
    for (const Tri& t : leaves) {
        (cut.dist((t.v[0].p + t.v[1].p + t.v[2].p) / 3.0f) > 0.0f ? above : below).push_back(t);
    }
    if (above.empty()) return result;
    // Weight comes from the wood alone.
    std::vector<Tri> trunk;
    for (const Tri& t : above) {
        if (!t.thin) trunk.push_back(t);
    }
    result.ok = toPiece(above, 0.0f, result.top, std::max(std::fabs(signedVolume(trunk, at)), 1e-6f));
    result.stump = toMesh(below, glm::vec3(0.0f));
    return result;
}

} // namespace fracture
