// E21 manual decals: procedural textures, tiled patch meshes, placement frame
// and budget eviction. Headless and deterministic.
#include "decal.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace decal {
namespace {

float clamp01(float v) { return std::clamp(v, 0.0f, 1.0f); }

float sstep(float e0, float e1, float x) {
    const float t = clamp01((x - e0) / (e1 - e0));
    return t * t * (3.0f - 2.0f * t);
}

uint32_t hashU(uint32_t x, uint32_t y, uint32_t seed) {
    uint32_t h = x * 374761393u + y * 668265263u + seed * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

float hash01(int x, int y, uint32_t seed) {
    return static_cast<float>(hashU(static_cast<uint32_t>(x), static_cast<uint32_t>(y), seed) &
        0xFFFFFFu) / 16777216.0f;
}

float vnoise(float x, float y, uint32_t seed) {
    const int xi = static_cast<int>(std::floor(x));
    const int yi = static_cast<int>(std::floor(y));
    const float fx = x - static_cast<float>(xi);
    const float fy = y - static_cast<float>(yi);
    const float ux = fx * fx * (3.0f - 2.0f * fx);
    const float uy = fy * fy * (3.0f - 2.0f * fy);
    const float a = hash01(xi, yi, seed);
    const float b = hash01(xi + 1, yi, seed);
    const float c = hash01(xi, yi + 1, seed);
    const float d = hash01(xi + 1, yi + 1, seed);
    const float ab = a + (b - a) * ux;
    const float cd = c + (d - c) * ux;
    return ab + (cd - ab) * uy;
}

float fbm(float x, float y, uint32_t seed, int octaves) {
    float sum = 0.0f;
    float amp = 0.5f;
    float norm = 0.0f;
    for (int i = 0; i < octaves; ++i) {
        sum += amp * vnoise(x, y, seed + static_cast<uint32_t>(i) * 97u);
        norm += amp;
        x *= 2.03f;
        y *= 2.01f;
        amp *= 0.5f;
    }
    return norm > 0.0f ? sum / norm : 0.0f;
}

glm::vec3 mix3(const glm::vec3& a, const glm::vec3& b, float t) {
    return a + (b - a) * clamp01(t);
}

struct Sample {
    float alpha = 0.0f;
    glm::vec3 color{0.0f};
};

Sample sampleDecal(Type type, float u, float v) {
    const float r = std::sqrt(u * u + v * v);
    Sample s;
    switch (type) {
        case Type::Grime: {
            const float n1 = fbm(u * 3.1f + 5.0f, v * 3.1f - 2.0f, 101u, 4);
            const float n2 = fbm(u * 7.3f, v * 7.3f, 202u, 3);
            const float n3 = vnoise(u * 36.0f, v * 36.0f, 203u);
            const float m = 1.0f - sstep(0.34f, 0.86f, r + 0.46f * (n1 - 0.5f) + 0.16f * (n2 - 0.5f));
            s.alpha = clamp01(m * 1.08f);
            s.color = mix3(glm::vec3(0.27f, 0.24f, 0.15f), glm::vec3(0.42f, 0.39f, 0.23f), n2);
            s.color *= 0.82f + 0.24f * n3;
            break;
        }
        case Type::Scorch: {
            const float n1 = fbm(u * 3.4f - 4.0f, v * 3.4f + 3.0f, 303u, 4);
            const float n2 = fbm(u * 8.0f, v * 8.0f, 404u, 3);
            const float core = sstep(0.05f, 0.55f, r + 0.20f * (n1 - 0.5f));
            const float m = 1.0f - sstep(0.30f, 0.82f, r + 0.36f * (n1 - 0.5f));
            s.alpha = clamp01(m * 1.05f);
            const glm::vec3 charred(0.055f, 0.045f, 0.038f);
            const glm::vec3 brown(0.34f, 0.21f, 0.11f);
            s.color = mix3(charred, brown, core) * (0.85f + 0.30f * n2);
            break;
        }
        case Type::Moss: {
            const float n1 = fbm(u * 4.1f + 3.0f, v * 4.1f + 1.0f, 505u, 4);
            const float n2 = fbm(u * 9.0f - 2.0f, v * 9.0f, 606u, 3);
            const float clump = (1.0f - r * 0.92f) * 0.78f + n1 * 0.42f - 0.12f;
            const float gate = sstep(0.34f, 0.52f, n2);
            s.alpha = clamp01(sstep(0.38f, 0.60f, clump) * (0.55f + 0.45f * gate));
            s.color = mix3(glm::vec3(0.21f, 0.40f, 0.10f), glm::vec3(0.45f, 0.60f, 0.17f), n2);
            if (n2 > 0.78f) s.color = mix3(s.color, glm::vec3(0.58f, 0.68f, 0.24f), 0.6f);
            break;
        }
        case Type::Blood: {
            const float n1 = fbm(u * 3.6f + 2.0f, v * 3.6f - 5.0f, 707u, 3);
            float m = 1.0f - sstep(0.22f, 0.56f, r + 0.30f * (n1 - 0.5f));
            uint32_t seed = 4242u;
            for (int k = 0; k < 10; ++k) {
                seed = seed * 747796405u + 2891336453u;
                const float a = static_cast<float>((seed >> 8) & 1023u) / 1024.0f * 6.2831853f;
                seed = seed * 747796405u + 2891336453u;
                const float d = 0.36f + 0.34f * static_cast<float>((seed >> 8) & 1023u) / 1024.0f;
                seed = seed * 747796405u + 2891336453u;
                const float rad = 0.030f + 0.050f * static_cast<float>((seed >> 8) & 1023u) / 1024.0f;
                const float dx = u - std::cos(a) * d;
                const float dy = v - std::sin(a) * d;
                const float dd = std::sqrt(dx * dx + dy * dy);
                m = std::max(m, 1.0f - sstep(rad * 0.55f, rad, dd));
            }
            s.alpha = clamp01(m * 1.05f);
            const float streak = fbm(u * 8.0f, v * 8.0f, 808u, 2);
            s.color = mix3(glm::vec3(0.46f, 0.035f, 0.035f), glm::vec3(0.68f, 0.085f, 0.065f), streak);
            break;
        }
        case Type::Cracks: {
            float m = 0.0f;
            for (int k = 0; k < 6; ++k) {
                const float ang = static_cast<float>(k) * 1.0471976f + 0.31f * std::sin(static_cast<float>(k) * 2.3f);
                const float dx = std::cos(ang);
                const float dy = std::sin(ang);
                const float t = u * dx + v * dy;
                const float perp = -u * dy + v * dx;
                if (t < -0.04f || t > 0.94f) continue;
                const float tt = std::clamp(t, 0.0f, 0.94f);
                const float jag = (fbm(tt * 7.0f + static_cast<float>(k) * 9.0f,
                    static_cast<float>(k) * 3.7f, 909u + static_cast<uint32_t>(k), 3) - 0.5f) * 0.11f;
                const float width = 0.020f * (1.0f - 0.75f * tt / 0.94f);
                const float dist = std::fabs(perp + jag);
                float line = 1.0f - sstep(width * 0.35f, width, dist);
                line *= 1.0f - sstep(0.78f, 0.94f, tt);
                m = std::max(m, line);
                // Short branch fissure leaving the trunk at mid length.
                if (k < 4 && t >= 0.20f && t <= 0.62f) {
                    const float bang = ang + (k % 2 == 0 ? 0.72f : -0.72f);
                    const float bx = std::cos(bang);
                    const float by = std::sin(bang);
                    const float ox = dx * t;
                    const float oy = dy * t;
                    const float bt = (u - ox) * bx + (v - oy) * by;
                    const float bp = -(u - ox) * by + (v - oy) * bx;
                    if (bt >= 0.0f && bt <= 0.34f) {
                        const float bj = (fbm(bt * 9.0f + static_cast<float>(k) * 5.0f, 7.0f,
                            919u + static_cast<uint32_t>(k), 3) - 0.5f) * 0.07f;
                        const float bw = 0.014f * (1.0f - 0.7f * bt / 0.34f);
                        const float bl = 1.0f - sstep(bw * 0.35f, bw, std::fabs(bp + bj));
                        m = std::max(m, bl * (1.0f - sstep(0.22f, 0.34f, bt)));
                    }
                }
            }
            s.alpha = clamp01(m);
            const float grain = vnoise(u * 30.0f, v * 30.0f, 929u);
            s.color = glm::vec3(0.030f, 0.028f, 0.026f) * (0.8f + 0.4f * grain);
            break;
        }
        case Type::Puddle:
        default: {
            const float n1 = fbm(u * 3.0f + 1.0f, v * 3.0f - 3.0f, 1111u, 3);
            const float m = 1.0f - sstep(0.66f, 0.86f, r + 0.14f * (n1 - 0.5f));
            s.alpha = clamp01(m);
            const float ripple = 0.5f + 0.5f * std::sin(r * 34.0f + n1 * 5.0f);
            const glm::vec3 deep(0.10f, 0.17f, 0.20f);
            const glm::vec3 light(0.24f, 0.35f, 0.39f);
            s.color = mix3(deep, light, ripple * 0.55f + n1 * 0.25f);
            break;
        }
    }
    return s;
}

} // namespace

const char* typeName(Type type) {
    switch (type) {
        case Type::Grime: return "grime";
        case Type::Scorch: return "scorch";
        case Type::Moss: return "moss";
        case Type::Blood: return "blood";
        case Type::Cracks: return "cracks";
        case Type::Puddle: return "puddle";
        default: return "unknown";
    }
}

bool parseType(const std::string& text, Type& out) {
    std::string lower = text;
    for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    for (int i = 0; i < kTypeCount; ++i) {
        const Type t = static_cast<Type>(i);
        if (lower == typeName(t)) {
            out = t;
            return true;
        }
    }
    if (lower.size() == 1 && lower[0] >= '0' && lower[0] <= '5') {
        out = static_cast<Type>(lower[0] - '0');
        return true;
    }
    return false;
}

float wrapAmount(int variant) {
    static const float kAmounts[kWrapVariants] = {0.0f, 0.5f, 1.0f};
    return kAmounts[std::clamp(variant, 0, kWrapVariants - 1)];
}

int wrapVariant(float wrap) {
    return std::clamp(static_cast<int>(std::lround(clamp01(wrap) * 2.0f)), 0, kWrapVariants - 1);
}

float alphaCutoff(Type type) {
    return type == Type::Puddle ? 0.45f : 0.5f;
}

void buildTilePatch(int wrapVariant, int tile, std::vector<PatchVertex>& verts,
                    std::vector<uint32_t>& indices) {
    verts.clear();
    indices.clear();
    if (tile < 0 || tile >= kTiles) return;
    const float wrap = wrapAmount(wrapVariant);
    const int qx = tile & 1;
    const int qy = (tile >> 1) & 1;
    const float x0 = -0.5f + 0.5f * static_cast<float>(qx);
    const float y0 = -0.5f + 0.5f * static_cast<float>(qy);
    const int n = kSubdivisions + 1;
    verts.reserve(static_cast<size_t>(n * n));
    for (int iy = 0; iy < n; ++iy) {
        for (int ix = 0; ix < n; ++ix) {
            const float fx = static_cast<float>(ix) / static_cast<float>(kSubdivisions);
            const float fy = static_cast<float>(iy) / static_cast<float>(kSubdivisions);
            const float x = x0 + 0.5f * fx;
            const float y = y0 + 0.5f * fy;
            // Corners tuck below the surface as wrap grows; the unit patch keeps
            // curvature proportional to the placed size.
            const float z = -wrap * 0.05f * ((x * x + y * y) * 4.0f);
            PatchVertex pv{};
            pv.px = x;
            pv.py = y;
            pv.pz = z;
            pv.nx = 0.0f;
            pv.ny = 0.0f;
            pv.nz = 1.0f;
            pv.u = 0.5f * static_cast<float>(qx) + 0.5f * fx;
            pv.v = 0.5f * static_cast<float>(qy) + 0.5f * fy;
            verts.push_back(pv);
        }
    }
    for (int iy = 0; iy < kSubdivisions; ++iy) {
        for (int ix = 0; ix < kSubdivisions; ++ix) {
            const uint32_t a = static_cast<uint32_t>(iy * n + ix);
            const uint32_t b = a + 1u;
            const uint32_t c = a + static_cast<uint32_t>(n) + 1u;
            const uint32_t d = a + static_cast<uint32_t>(n);
            indices.push_back(a);
            indices.push_back(b);
            indices.push_back(c);
            indices.push_back(a);
            indices.push_back(c);
            indices.push_back(d);
        }
    }
}

void buildTexture(Type type, int size, std::vector<uint8_t>& rgba) {
    size = std::max(size, 16);
    rgba.resize(static_cast<size_t>(size) * static_cast<size_t>(size) * 4u);
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(size) * 2.0f - 1.0f;
            const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(size) * 2.0f - 1.0f;
            const Sample s = sampleDecal(type, u, v);
            uint8_t* px = &rgba[(static_cast<size_t>(y) * static_cast<size_t>(size) +
                static_cast<size_t>(x)) * 4u];
            px[0] = static_cast<uint8_t>(std::clamp(s.color.r, 0.0f, 1.0f) * 255.0f + 0.5f);
            px[1] = static_cast<uint8_t>(std::clamp(s.color.g, 0.0f, 1.0f) * 255.0f + 0.5f);
            px[2] = static_cast<uint8_t>(std::clamp(s.color.b, 0.0f, 1.0f) * 255.0f + 0.5f);
            px[3] = static_cast<uint8_t>(clamp01(s.alpha) * 255.0f + 0.5f);
        }
    }
}

glm::mat4 localFrame(const glm::mat4& ownerWorld, const glm::vec3& hitWorld,
                     const glm::vec3& hitNormal, float yawDeg, float size, float lift) {
    glm::vec3 n = hitNormal;
    const float nlen = glm::length(n);
    n = nlen > 1e-5f ? (n / nlen) : glm::vec3(0.0f, 0.0f, 1.0f);
    size = std::clamp(size, 0.2f, 8.0f);
    const glm::vec3 lifted = hitWorld + n * lift;
    const glm::vec3 localHit = glm::vec3(glm::inverse(ownerWorld) * glm::vec4(lifted, 1.0f));
    // World normal -> owner-local normal: n_local = M^T * n_world (normals map
    // with the inverse transpose from local to world).
    const glm::mat3 nMat = glm::transpose(glm::mat3(ownerWorld));
    glm::vec3 ln = nMat * n;
    const float lnlen = glm::length(ln);
    ln = lnlen > 1e-5f ? (ln / lnlen) : glm::vec3(0.0f, 0.0f, 1.0f);
    const glm::vec3 up = std::fabs(ln.y) > 0.9f ? glm::vec3(0.0f, 0.0f, 1.0f)
                                                 : glm::vec3(0.0f, 1.0f, 0.0f);
    glm::vec3 x = glm::cross(up, ln);
    const float xlen = glm::length(x);
    x = xlen > 1e-5f ? (x / xlen) : glm::vec3(1.0f, 0.0f, 0.0f);
    const glm::vec3 y = glm::cross(ln, x);
    const float a = glm::radians(yawDeg);
    const glm::vec3 xr = x * std::cos(a) + y * std::sin(a);
    const glm::vec3 yr = glm::cross(ln, xr);
    glm::mat4 rot(1.0f);
    rot[0] = glm::vec4(xr, 0.0f);
    rot[1] = glm::vec4(yr, 0.0f);
    rot[2] = glm::vec4(ln, 0.0f);
    return glm::translate(glm::mat4(1.0f), localHit) * rot *
        glm::scale(glm::mat4(1.0f), glm::vec3(size));
}

int pickEviction(const std::vector<EvictionCandidate>& groups, float smallSize) {
    if (groups.empty()) return -1;
    int bestSmall = -1;
    int bestAny = -1;
    for (size_t i = 0; i < groups.size(); ++i) {
        const int ii = static_cast<int>(i);
        if (bestAny < 0 || groups[i].sequence < groups[static_cast<size_t>(bestAny)].sequence) {
            bestAny = ii;
        }
        if (groups[i].size < smallSize &&
            (bestSmall < 0 || groups[i].sequence < groups[static_cast<size_t>(bestSmall)].sequence)) {
            bestSmall = ii;
        }
    }
    return bestSmall >= 0 ? bestSmall : bestAny;
}

bool selfTest(std::string& report) {
    bool ok = true;
    bool textureOk = true;
    // 1. Textures exist, are deterministic, have a sane coverage and differ.
    const int ts = 96;
    std::vector<std::vector<uint8_t>> first(static_cast<size_t>(kTypeCount));
    float coverage[kTypeCount] = {};
    glm::vec3 meanColor[kTypeCount];

    for (int t = 0; t < kTypeCount; ++t) {
        const Type type = static_cast<Type>(t);
        std::vector<uint8_t> a;
        std::vector<uint8_t> b;
        buildTexture(type, ts, a);
        buildTexture(type, ts, b);
        first[static_cast<size_t>(t)] = a;
        bool same = a.size() == b.size();
        size_t covered = 0;
        double sr = 0.0;
        double sg = 0.0;
        double sb = 0.0;
        double sa = 0.0;
        const float cutoff = alphaCutoff(type);
        for (size_t i = 0; i + 3 < a.size(); i += 4) {
            if (!same || a[i] != b[i] || a[i + 1] != b[i + 1] || a[i + 2] != b[i + 2] ||
                a[i + 3] != b[i + 3]) {
                same = false;
            }
            sr += a[i];
            sg += a[i + 1];
            sb += a[i + 2];
            sa += a[i + 3];
            if (static_cast<float>(a[i + 3]) >= cutoff * 255.0f) ++covered;
        }
        const size_t pixels = static_cast<size_t>(ts) * static_cast<size_t>(ts);
        coverage[t] = static_cast<float>(covered) / static_cast<float>(pixels);
        meanColor[t] = glm::vec3(static_cast<float>(sr), static_cast<float>(sg),
            static_cast<float>(sb)) / (255.0f * static_cast<float>(pixels));
        const bool texOk = same && a.size() == pixels * 4u && coverage[t] > 0.02f &&
            coverage[t] < 0.90f && sa > 0.0;
        if (!texOk) {
            ok = false;
            textureOk = false;
            std::printf("[decal-pure] texture %s failed (same=%d coverage=%.3f)\n",
                typeName(type), same ? 1 : 0, static_cast<double>(coverage[t]));
        }
    }
    bool distinct = true;
    for (int a = 0; a < kTypeCount; ++a) {
        for (int b = a + 1; b < kTypeCount; ++b) {
            const float l1 = std::fabs(meanColor[a].r - meanColor[b].r) +
                std::fabs(meanColor[a].g - meanColor[b].g) +
                std::fabs(meanColor[a].b - meanColor[b].b);
            const float dc = std::fabs(coverage[a] - coverage[b]);
            if (l1 < 0.015f && dc < 0.04f) distinct = false;
        }
    }
    if (!distinct) ok = false;

    // 2. Patches: 2x2 tiles cover the unit patch, UV quadrants match, wrap bends corners.
    int patchOk = 1;
    int tileCount[kTiles] = {};
    float wrapZ[kWrapVariants] = {};
    for (int w = 0; w < kWrapVariants; ++w) {
        for (int t = 0; t < kTiles; ++t) {
            std::vector<PatchVertex> pv;
            std::vector<uint32_t> pi;
            buildTilePatch(w, t, pv, pi);
            tileCount[t] += static_cast<int>(pv.size());
            const size_t expectVerts = static_cast<size_t>(kSubdivisions + 1) *
                static_cast<size_t>(kSubdivisions + 1);
            const size_t expectIdx = static_cast<size_t>(kSubdivisions) *
                static_cast<size_t>(kSubdivisions) * 6u;
            if (pv.size() != expectVerts || pi.size() != expectIdx) patchOk = 0;
            const int qx = t & 1;
            const int qy = (t >> 1) & 1;
            for (const PatchVertex& p : pv) {
                if (p.px < -0.5001f || p.px > 0.5001f || p.py < -0.5001f || p.py > 0.5001f) patchOk = 0;
                if (p.px < 0.0f && qx != 0) patchOk = 0;
                if (p.px > 0.0f && qx != 1) patchOk = 0;
                if (p.py < 0.0f && qy != 0) patchOk = 0;
                if (p.py > 0.0f && qy != 1) patchOk = 0;
                if (p.u < -0.001f || p.u > 1.001f || p.v < -0.001f || p.v > 1.001f) patchOk = 0;
                if (w == 0 && std::fabs(p.pz) > 1e-6f) patchOk = 0;
                wrapZ[w] = std::max(wrapZ[w], std::fabs(p.pz));
            }
            for (const uint32_t i : pi) {
                if (i >= pv.size()) patchOk = 0;
            }
            // UV quadrant consistency: every vertex UV must lie in the tile quadrant.
            for (const PatchVertex& p : pv) {
                const float u0 = 0.5f * static_cast<float>(qx);
                const float v0 = 0.5f * static_cast<float>(qy);
                if (p.u < u0 - 0.001f || p.u > u0 + 0.501f || p.v < v0 - 0.001f ||
                    p.v > v0 + 0.501f) {
                    patchOk = 0;
                }
            }

        }
    }
    for (int t = 0; t < kTiles; ++t) {
        if (tileCount[t] != kWrapVariants * (kSubdivisions + 1) * (kSubdivisions + 1)) patchOk = 0;
    }
    const bool wrapOk = wrapZ[0] <= 1e-6f && wrapZ[1] > 0.01f && wrapZ[2] > wrapZ[1] * 1.5f;
    if (!wrapOk) patchOk = 0;
    if (patchOk == 0) ok = false;

    // 3. Placement frame: Z column = surface normal, origin lifted, size scaled.
    int frameOk = 1;
    {
        const glm::mat4 owner = glm::translate(glm::mat4(1.0f), glm::vec3(2.0f, 1.5f, 3.0f)) *
            glm::rotate(glm::mat4(1.0f), glm::radians(30.0f), glm::vec3(0.0f, 1.0f, 0.0f));
        const glm::vec3 normal = glm::normalize(glm::vec3(0.0f, 0.0f, 1.0f));
        const glm::vec3 hit = glm::vec3(owner * glm::vec4(0.1f, 0.2f, 0.5f, 1.0f));
        const glm::vec3 worldNormal = glm::normalize(glm::mat3(owner) * normal);
        const glm::mat4 f = localFrame(owner, hit, worldNormal, 0.0f, 1.4f, 0.008f);
        const glm::mat4 world = owner * f;
        const glm::vec3 zcol = glm::normalize(glm::vec3(world[2]));
        const float dotN = glm::dot(zcol, worldNormal);
        const float xlen = glm::length(glm::vec3(world[0]));
        const float ylen = glm::length(glm::vec3(world[1]));
        const glm::vec3 expectOrigin = hit + worldNormal * 0.008f;
        const float originErr = glm::length(glm::vec3(world[3]) - expectOrigin);
        // Yaw 90 must rotate the patch inside the surface plane.
        const glm::mat4 f90 = localFrame(owner, hit, worldNormal, 90.0f, 1.4f, 0.008f);
        const glm::mat4 w90 = owner * f90;
        const float dotX = std::fabs(glm::dot(glm::normalize(glm::vec3(w90[0])), worldNormal));
        const float crossX = glm::dot(glm::normalize(glm::vec3(w90[0])),
            glm::normalize(glm::cross(worldNormal, glm::vec3(world[0]))));
        // Terrain case: identity owner, upward normal.
        const glm::mat4 ft = localFrame(glm::mat4(1.0f), glm::vec3(4.0f, 0.5f, -2.0f),
            glm::vec3(0.0f, 1.0f, 0.0f), 25.0f, 2.0f, 0.008f);
        const float dotUp = glm::dot(glm::normalize(glm::vec3(ft[2])), glm::vec3(0.0f, 1.0f, 0.0f));
        if (dotN < 0.9999f || std::fabs(xlen - 1.4f) > 1e-3f || std::fabs(ylen - 1.4f) > 1e-3f ||
            originErr > 1e-4f || dotX > 1e-4f || crossX < 0.999f || dotUp < 0.9999f) {
            frameOk = 0;
            ok = false;
            std::printf("[decal-pure] frame dotN=%.4f xlen=%.4f ylen=%.4f originErr=%.6f dotX=%.5f crossX=%.5f dotUp=%.4f\n",
                static_cast<double>(dotN), static_cast<double>(xlen), static_cast<double>(ylen),
                static_cast<double>(originErr), static_cast<double>(dotX),
                static_cast<double>(crossX), static_cast<double>(dotUp));
        }
        (void)f;
    }

    // 4. Eviction: oldest small decal first, else oldest overall.
    int evictOk = 1;
    {
        std::vector<EvictionCandidate> g = {
            {1, 1.2f, 10}, {2, 0.5f, 20}, {3, 0.6f, 30}, {4, 1.5f, 40}};
        if (pickEviction(g, 0.9f) != 1) evictOk = 0;
        std::vector<EvictionCandidate> big = {
            {1, 1.4f, 50}, {2, 1.1f, 30}, {3, 1.8f, 40}};
        if (pickEviction(big, 0.9f) != 1) evictOk = 0;
        std::vector<EvictionCandidate> empty;
        if (pickEviction(empty, 0.9f) != -1) evictOk = 0;
        std::vector<EvictionCandidate> tie = {{7, 0.5f, 5}, {8, 0.5f, 5}};
        if (pickEviction(tie, 0.9f) != 0) evictOk = 0;
        if (evictOk == 0) ok = false;
    }

    char buf[192];
    std::snprintf(buf, sizeof(buf), "tex=%d distinct=%d patch=%d frame=%d evict=%d",
        textureOk ? 1 : 0, distinct ? 1 : 0, patchOk, frameOk, evictOk);
    report = buf;
    return ok && textureOk && distinct && patchOk != 0 && frameOk != 0 && evictOk != 0;
}

} // namespace decal
