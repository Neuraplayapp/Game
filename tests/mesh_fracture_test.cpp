// Breaking any mesh: closed solids, single-sheet walls, open trunks with leaf cards, inside-out imports.
#include "mesh_fracture.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>

using namespace fracture;
using V3 = glm::vec3;

namespace {
struct Model {
    std::vector<Vertex> v;
    std::vector<uint32_t> i;
    std::vector<uint32_t> m;
    std::vector<uint8_t> thin{0u, 1u};
    void tri(V3 a, V3 b, V3 c, uint32_t mat) {
        const V3 n = glm::normalize(glm::cross(b - a, c - a));
        for (const V3& p : {a, b, c}) {
            Vertex x{};
            for (int k = 0; k < 3; ++k) {
                x.position[k] = p[k];
                x.normal[k] = n[k];
            }
            x.uv[0] = p.x + p.z;
            x.uv[1] = p.y;
            i.push_back(static_cast<uint32_t>(v.size()));
            v.push_back(x);
        }
        m.push_back(mat);
    }
    void quad(V3 a, V3 b, V3 c, V3 d, uint32_t mat) {
        tri(a, b, c, mat);
        tri(a, c, d, mat);
    }
    void tube(float r, float h, bool insideOut) {
        constexpr int n = 14, k = 12;
        for (int j = 0; j < k; ++j) {
            for (int q = 0; q < n; ++q) {
                const auto p = [&](int a, int b) {
                    const float t = 6.2831853f * static_cast<float>(a) / n;
                    return V3(std::cos(t) * r, h * static_cast<float>(b) / k, std::sin(t) * r);
                };
                if (insideOut) quad(p(q, j), p(q + 1, j), p(q + 1, j + 1), p(q, j + 1), 0);
                else quad(p(q, j), p(q, j + 1), p(q + 1, j + 1), p(q + 1, j), 0);
            }
        }
    }
    void leaves(int n, float lo, float hi) {
        for (int k = 0; k < n; ++k) {
            const float a = static_cast<float>(k) * 2.4f;
            const V3 d(std::cos(a), 0, std::sin(a)), s(-d.z, 0, d.x);
            const V3 o = d * 0.3f + V3(0, lo + (hi - lo) * static_cast<float>(k) / static_cast<float>(n), 0);
            quad(o - s * 0.3f, o + s * 0.3f, o + d * 1.5f + s * 0.3f, o + d * 1.5f - s * 0.3f, 1);
        }
    }
    SourceMesh source() const { return {&v, &i, &m, 0, &thin}; }
};
bool ground(const V3& p, const void*) { return p.y < 0.05f; }
int failed = 0;
void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    failed += ok ? 0 : 1;
}
Bite bite(V3 c, V3 n, float r, Style s) {
    Bite b;
    b.center = c;
    b.normal = n;
    b.radius = r;
    b.style = s;
    b.innerMaterial = 2;
    return b;
}
} // namespace

int main() {
    {
        Model w;
        w.quad({-2, 0, 0}, {2, 0, 0}, {2, 3, 0}, {-2, 3, 0}, 0);
        const Bite b = bite({0, 1.5f, -0.05f}, {0, 0, 1}, 0.35f, Style::Blocks);
        const CarveResult r = carve(w.source(), b, ground, nullptr);
        check(r.changed && r.pieces.size() >= 4u && !r.rest.empty(), "a wall that is a single sheet gets a hole");
        float thinnest = 1.0f;
        for (const Piece& p : r.pieces) thinnest = std::min(thinnest, p.mesh.boundsMax.z - p.mesh.boundsMin.z);
        check(thinnest > 0.02f, "its pieces have thickness");
        const CarveResult again = recarve(w.source(), b, r.loose);
        check(again.rest.indices == r.rest.indices && again.pieces.size() == r.pieces.size(), "replaying a saved bite gives the same mesh");
    }
    {
        Model t;
        t.tube(0.3f, 8.0f, false);
        t.leaves(400, 2.0f, 8.0f);
        const FellResult f = fell(t.source(), {0, 0.9f, 0}, {0.15f, 1, 0}, 2, 1.0f);
        check(f.ok && f.stump.boundsMax.y < 1.1f, "a felled tree leaves a stump");
        check(f.top.mesh.indices.size() / 3u > 1000u && f.top.volume < 4.0f, "the crown goes with the trunk, weight is the wood's");
        const Bite b = bite({0, 3.1f, 0}, {1, 0, 0}, 0.75f, Style::Splinters);
        check(carve(t.source(), b, ground, nullptr).islands.size() == 1u, "a trunk cut through drops its top");
        check(carve(t.source(), b, nullptr, nullptr).islands.size() == 1u, "a log lying free comes apart in two");
    }
    {
        Model t;
        t.tube(0.3f, 3.0f, true);
        check(carve(t.source(), bite({0.28f, 1.1f, 0}, {1, 0, 0}, 0.25f, Style::Rubble), ground, nullptr).changed, "an inside-out import still breaks");
    }
    {
        Model f;
        f.leaves(40, 0.0f, 1.0f);
        check(shatter(f.source(), 5, Style::Rubble, 3, 2).size() >= 3u, "a plant made of cards comes apart");
        Model q;
        q.quad({-0.2f, 0, 0}, {0.2f, 0, 0}, {0.2f, 0.4f, 0}, {-0.2f, 0.4f, 0}, 0);
        check(shatter(q.source(), 6, Style::Shards, 3, 2).size() >= 3u, "a single quad comes apart");
    }
    std::printf("%s\n", failed == 0 ? "mesh_fracture: PASS" : "mesh_fracture: FAIL");
    return failed == 0 ? 0 : 1;
}
