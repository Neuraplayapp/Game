#include "weapon_model.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <array>
#include <cmath>

namespace weapon {

namespace {

constexpr int kCuts = 48;

struct Cut {
    glm::vec2 lo{1e9f}, hi{-1e9f};
    int n = 0;
    float width() const { return n > 0 ? std::max(hi.x - lo.x, hi.y - lo.y) : 0.0f; }
    glm::vec2 middle() const { return 0.5f * (lo + hi); }
};

glm::vec3 pos(const Vertex& v) { return {v.position[0], v.position[1], v.position[2]}; }

void turnAll(std::vector<Vertex>& vs, const glm::mat3& r) {
    for (Vertex& v : vs) {
        const glm::vec3 p = r * pos(v);
        const glm::vec3 n = r * glm::vec3(v.normal[0], v.normal[1], v.normal[2]);
        for (int k = 0; k < 3; ++k) {
            v.position[k] = p[k];
            v.normal[k] = n[k];
        }
    }
}

void bounds(const std::vector<Vertex>& vs, glm::vec3& lo, glm::vec3& hi) {
    lo = glm::vec3(1e9f);
    hi = glm::vec3(-1e9f);
    for (const Vertex& v : vs) {
        lo = glm::min(lo, pos(v));
        hi = glm::max(hi, pos(v));
    }
}

// Quarter turns that bring axis `a` onto axis `b`; proper rotations, nothing is mirrored.
glm::mat3 bring(int a, int b) {
    if (a == b) return glm::mat3(1.0f);
    glm::mat3 r(0.0f);
    const int c = 3 - a - b;
    r[a][b] = 1.0f;
    r[b][a] = -1.0f;
    r[c][c] = 1.0f;
    return r;
}

std::array<Cut, kCuts> cuts(const std::vector<Vertex>& vs, float lo, float hi) {
    std::array<Cut, kCuts> c;
    for (const Vertex& v : vs) {
        const int i = std::clamp(static_cast<int>((v.position[1] - lo) / std::max(hi - lo, 1e-6f) * kCuts), 0, kCuts - 1);
        Cut& k = c[static_cast<size_t>(i)];
        const glm::vec2 p(v.position[0], v.position[2]);
        k.lo = glm::min(k.lo, p);
        k.hi = glm::max(k.hi, p);
        ++k.n;
    }
    // Long plain stretches have no vertices in between: they are as wide as their neighbours.
    for (int i = 1; i < kCuts; ++i) {
        if (c[static_cast<size_t>(i)].n == 0) c[static_cast<size_t>(i)] = c[static_cast<size_t>(i - 1)];
    }
    for (int i = kCuts - 2; i >= 0; --i) {
        if (c[static_cast<size_t>(i)].n == 0) c[static_cast<size_t>(i)] = c[static_cast<size_t>(i + 1)];
    }
    return c;
}

} // namespace

Kind kindFrom(const std::string& name) {
    return name == "hafted" ? Kind::Hafted : name == "shield" ? Kind::Shield : Kind::Blade;
}

bool frame(std::vector<Vertex>& vs, Kind kind, float length) {
    if (vs.size() < 8 || length <= 0.0f) return false;
    glm::vec3 lo, hi;
    bounds(vs, lo, hi);
    glm::vec3 e = hi - lo;
    if (!(e.x + e.y + e.z > 1e-5f)) return false;

    if (kind == Kind::Shield) {
        const int thin = e.x <= e.y && e.x <= e.z ? 0 : e.y <= e.x && e.y <= e.z ? 1 : 2;
        turnAll(vs, bring(thin, 2));
        bounds(vs, lo, hi);
        e = hi - lo;
        const float s = length / std::max(std::max(e.y, e.x), 1e-5f);
        const glm::vec3 mid = 0.5f * (lo + hi);
        for (Vertex& v : vs) {
            for (int k = 0; k < 3; ++k) v.position[k] = (v.position[k] - mid[k]) * s;
        }
        return true;
    }

    const int tall = e.x >= e.y && e.x >= e.z ? 0 : e.y >= e.z ? 1 : 2;
    turnAll(vs, bring(tall, 1));
    bounds(vs, lo, hi);
    std::array<Cut, kCuts> c = cuts(vs, lo.y, hi.y);
    std::array<float, kCuts> w{};
    for (int i = 0; i < kCuts; ++i) w[static_cast<size_t>(i)] = c[static_cast<size_t>(i)].width();
    std::array<float, kCuts> sorted = w;
    std::sort(sorted.begin(), sorted.end());
    const float usual = sorted[kCuts / 2];

    bool handleBelow = true;
    int guard = -1;
    if (kind == Kind::Blade) {
        // The cross-guard is the widest place, near one end; the handle is the short side of it.
        const int widest = static_cast<int>(std::max_element(w.begin(), w.end()) - w.begin());
        if (w[static_cast<size_t>(widest)] > 1.35f * usual) {
            guard = widest;
            handleBelow = widest < kCuts / 2;
        } else { // none: a knife or a plain blade runs out to a point
            const float below = w[1] + w[2] + w[3], above = w[kCuts - 2] + w[kCuts - 3] + w[kCuts - 4];
            handleBelow = below >= above;
            guard = handleBelow ? kCuts / 4 : kCuts - 1 - kCuts / 4;
        }
    } else {
        float below = 0.0f, above = 0.0f;
        for (int i = 0; i < kCuts / 3; ++i) {
            below = std::max(below, w[static_cast<size_t>(i)]);
            above = std::max(above, w[static_cast<size_t>(kCuts - 1 - i)]);
        }
        handleBelow = above >= below;
    }
    if (!handleBelow) {
        turnAll(vs, glm::mat3(1, 0, 0, 0, -1, 0, 0, 0, -1)); // half a turn about x
        bounds(vs, lo, hi);
        c = cuts(vs, lo.y, hi.y);
        if (guard >= 0) guard = kCuts - 1 - guard;
    }
    // The wide way of the blade or the head goes along x.
    float acrossX = 0.0f, acrossZ = 0.0f;
    for (int i = kCuts / 2; i < kCuts; ++i) {
        acrossX = std::max(acrossX, c[static_cast<size_t>(i)].hi.x - c[static_cast<size_t>(i)].lo.x);
        acrossZ = std::max(acrossZ, c[static_cast<size_t>(i)].hi.y - c[static_cast<size_t>(i)].lo.y);
    }
    if (acrossZ > acrossX) {
        turnAll(vs, bring(2, 0));
        bounds(vs, lo, hi);
        c = cuts(vs, lo.y, hi.y);
    }
    const float full = hi.y - lo.y;
    const float s = length / full;
    // The fist: half way between the end and the guard, or a hand's breadth above the end.
    const float at = kind == Kind::Blade ? lo.y + full * (static_cast<float>(guard) + 0.5f) / kCuts * 0.52f : lo.y + 0.17f / s;
    const int cut = std::clamp(static_cast<int>((at - lo.y) / full * kCuts), 0, kCuts - 1);
    const glm::vec2 mid = c[static_cast<size_t>(cut)].middle();
    for (Vertex& v : vs) {
        v.position[0] = (v.position[0] - mid.x) * s;
        v.position[1] = (v.position[1] - at) * s + kGrip;
        v.position[2] = (v.position[2] - mid.y) * s;
    }
    return true;
}

} // namespace weapon
