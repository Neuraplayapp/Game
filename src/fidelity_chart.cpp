// E22 fidelity reference props, frame zone sampling and full-room checklist.
#include "fidelity_chart.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace fidelity_chart {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kK = 12.5;   // reflected-light calibration constant
constexpr double kC = 250.0;  // incident-light calibration constant
constexpr double kIso = 100.0;

const Patch kPatches[kChartPatches] = {
    {"dark skin", 115.0f / 255.0f, 82.0f / 255.0f, 68.0f / 255.0f},
    {"light skin", 194.0f / 255.0f, 150.0f / 255.0f, 130.0f / 255.0f},
    {"blue sky", 98.0f / 255.0f, 122.0f / 255.0f, 157.0f / 255.0f},
    {"foliage", 87.0f / 255.0f, 108.0f / 255.0f, 67.0f / 255.0f},
    {"blue flower", 133.0f / 255.0f, 128.0f / 255.0f, 177.0f / 255.0f},
    {"bluish green", 103.0f / 255.0f, 189.0f / 255.0f, 170.0f / 255.0f},
    {"orange", 214.0f / 255.0f, 126.0f / 255.0f, 44.0f / 255.0f},
    {"purplish blue", 80.0f / 255.0f, 91.0f / 255.0f, 166.0f / 255.0f},
    {"moderate red", 193.0f / 255.0f, 90.0f / 255.0f, 99.0f / 255.0f},
    {"purple", 94.0f / 255.0f, 60.0f / 255.0f, 108.0f / 255.0f},
    {"yellow green", 157.0f / 255.0f, 188.0f / 255.0f, 64.0f / 255.0f},
    {"orange yellow", 224.0f / 255.0f, 163.0f / 255.0f, 46.0f / 255.0f},
    {"blue", 56.0f / 255.0f, 61.0f / 255.0f, 150.0f / 255.0f},
    {"green", 70.0f / 255.0f, 148.0f / 255.0f, 73.0f / 255.0f},
    {"red", 175.0f / 255.0f, 54.0f / 255.0f, 60.0f / 255.0f},
    {"yellow", 231.0f / 255.0f, 199.0f / 255.0f, 31.0f / 255.0f},
    {"magenta", 187.0f / 255.0f, 86.0f / 255.0f, 149.0f / 255.0f},
    {"cyan", 8.0f / 255.0f, 133.0f / 255.0f, 161.0f / 255.0f},
    {"white 9.5", 243.0f / 255.0f, 243.0f / 255.0f, 242.0f / 255.0f},
    {"neutral 8", 200.0f / 255.0f, 200.0f / 255.0f, 200.0f / 255.0f},
    {"neutral 6.5", 160.0f / 255.0f, 160.0f / 255.0f, 160.0f / 255.0f},
    {"neutral 5", 122.0f / 255.0f, 122.0f / 255.0f, 121.0f / 255.0f},
    {"neutral 3.5", 85.0f / 255.0f, 85.0f / 255.0f, 85.0f / 255.0f},
    {"black 2", 52.0f / 255.0f, 52.0f / 255.0f, 52.0f / 255.0f},
};

double clamp01(double v) { return std::clamp(v, 0.0, 1.0); }

void pushQuad(std::vector<Vert>& verts, std::vector<uint32_t>& indices,
              const glm::vec3& p0, const glm::vec3& p1, const glm::vec3& p2, const glm::vec3& p3,
              const glm::vec3& n, const glm::vec2& t0, const glm::vec2& t1, const glm::vec2& t2,
              const glm::vec2& t3) {
    const uint32_t base = static_cast<uint32_t>(verts.size());
    auto add = [&](const glm::vec3& p, const glm::vec2& t) {
        Vert v{};
        v.px = p.x; v.py = p.y; v.pz = p.z;
        v.nx = n.x; v.ny = n.y; v.nz = n.z;
        v.u = t.x; v.v = t.y;
        verts.push_back(v);
    };
    add(p0, t0);
    add(p1, t1);
    add(p2, t2);
    add(p3, t3);
    indices.push_back(base + 0u);
    indices.push_back(base + 1u);
    indices.push_back(base + 2u);
    indices.push_back(base + 0u);
    indices.push_back(base + 2u);
    indices.push_back(base + 3u);
}

void buildCardMesh(float halfW, float height, float halfT, std::vector<Vert>& verts,
                   std::vector<uint32_t>& indices) {
    verts.clear();
    indices.clear();
    // Front (+Z): same winding/UV convention as makeBoxMesh.
    pushQuad(verts, indices, {-halfW, 0, halfT}, {halfW, 0, halfT}, {halfW, height, halfT},
        {-halfW, height, halfT}, {0, 0, 1}, {0, 1}, {1, 1}, {1, 0}, {0, 0});
    // Back (-Z).
    pushQuad(verts, indices, {halfW, 0, -halfT}, {-halfW, 0, -halfT}, {-halfW, height, -halfT},
        {halfW, height, -halfT}, {0, 0, -1}, {0, 1}, {1, 1}, {1, 0}, {0, 0});
    // +X.
    pushQuad(verts, indices, {halfW, 0, halfT}, {halfW, 0, -halfT}, {halfW, height, -halfT},
        {halfW, height, halfT}, {1, 0, 0}, {0, 1}, {1, 1}, {1, 0}, {0, 0});
    // -X.
    pushQuad(verts, indices, {-halfW, 0, -halfT}, {-halfW, 0, halfT}, {-halfW, height, halfT},
        {-halfW, height, -halfT}, {-1, 0, 0}, {0, 1}, {1, 1}, {1, 0}, {0, 0});
    // Top (+Y).
    pushQuad(verts, indices, {-halfW, height, halfT}, {halfW, height, halfT},
        {halfW, height, -halfT}, {-halfW, height, -halfT}, {0, 1, 0},
        {0, 1}, {1, 1}, {1, 0}, {0, 0});
    // Bottom (-Y).
    pushQuad(verts, indices, {-halfW, 0, -halfT}, {halfW, 0, -halfT}, {halfW, 0, halfT},
        {-halfW, 0, halfT}, {0, -1, 0}, {0, 1}, {1, 1}, {1, 0}, {0, 0});
}

void buildSphereMesh(float radius, const glm::vec3& center, std::vector<Vert>& verts,
                     std::vector<uint32_t>& indices) {
    verts.clear();
    indices.clear();
    const int slices = 24;
    const int stacks = 14;
    for (int st = 0; st <= stacks; ++st) {
        const float v = static_cast<float>(st) / static_cast<float>(stacks);
        const float phi = v * static_cast<float>(kPi);
        const float y = std::cos(phi);
        const float r = std::sin(phi);
        for (int sl = 0; sl <= slices; ++sl) {
            const float u = static_cast<float>(sl) / static_cast<float>(slices);
            const float theta = u * static_cast<float>(2.0 * kPi);
            const glm::vec3 n(r * std::cos(theta), y, r * std::sin(theta));
            const glm::vec3 p = center + n * radius;
            Vert vert{};
            vert.px = p.x; vert.py = p.y; vert.pz = p.z;
            vert.nx = n.x; vert.ny = n.y; vert.nz = n.z;
            vert.u = u; vert.v = v;
            verts.push_back(vert);
        }
    }
    const uint32_t row = static_cast<uint32_t>(slices + 1);
    for (int st = 0; st < stacks; ++st) {
        for (int sl = 0; sl < slices; ++sl) {
            const uint32_t a = static_cast<uint32_t>(st) * row + static_cast<uint32_t>(sl);
            const uint32_t b = a + row;
            indices.push_back(a);
            indices.push_back(b);
            indices.push_back(a + 1u);
            indices.push_back(a + 1u);
            indices.push_back(b);
            indices.push_back(b + 1u);
        }
    }
}

double lumaOf(double r, double g, double b) {
    return 0.2126 * r + 0.7152 * g + 0.0722 * b;
}

} // namespace

const Patch& chartPatch(int index) {
    return kPatches[std::clamp(index, 0, kChartPatches - 1)];
}

glm::vec3 chartPatchLinear(int index) {
    const Patch& p = chartPatch(index);
    return glm::vec3(static_cast<float>(linearFromSrgb(p.sr)),
        static_cast<float>(linearFromSrgb(p.sg)),
        static_cast<float>(linearFromSrgb(p.sb)));
}

const char* propName(Prop prop) {
    switch (prop) {
        case Prop::GreyCard: return "grey_card";
        case Prop::ChromeBall: return "chrome_ball";
        case Prop::ColourChart: return "colour_chart";
        default: return "prop";
    }
}

bool parseProp(const std::string& text, Prop& out) {
    if (text == "grey" || text == "grey_card" || text == "gray" || text == "0") {
        out = Prop::GreyCard;
        return true;
    }
    if (text == "chrome" || text == "chrome_ball" || text == "ball" || text == "1") {
        out = Prop::ChromeBall;
        return true;
    }
    if (text == "chart" || text == "colour_chart" || text == "color_chart" || text == "2") {
        out = Prop::ColourChart;
        return true;
    }
    return false;
}

void buildChartTexture(std::vector<uint8_t>& rgba) {
    rgba.resize(static_cast<size_t>(kChartTexW) * static_cast<size_t>(kChartTexH) * 4u);
    const uint8_t gap = 18u;
    for (int y = 0; y < kChartTexH; ++y) {
        for (int x = 0; x < kChartTexW; ++x) {
            const int col = x / kChartCellPx;
            const int row = y / kChartCellPx;
            const int lx = x % kChartCellPx;
            const int ly = y % kChartCellPx;
            uint8_t* px = &rgba[(static_cast<size_t>(y) * static_cast<size_t>(kChartTexW) +
                static_cast<size_t>(x)) * 4u];
            const bool inside = lx >= 4 && lx < kChartCellPx - 4 && ly >= 4 &&
                ly < kChartCellPx - 4 && col < kChartCols && row < kChartRows;
            if (!inside) {
                px[0] = gap; px[1] = gap; px[2] = gap; px[3] = 255u;
                continue;
            }
            const Patch& p = kPatches[row * kChartCols + col];
            px[0] = static_cast<uint8_t>(std::clamp(p.sr * 255.0f + 0.5f, 0.0f, 255.0f));
            px[1] = static_cast<uint8_t>(std::clamp(p.sg * 255.0f + 0.5f, 0.0f, 255.0f));
            px[2] = static_cast<uint8_t>(std::clamp(p.sb * 255.0f + 0.5f, 0.0f, 255.0f));
            px[3] = 255u;
        }
    }
}

void buildPropMesh(Prop prop, std::vector<Vert>& verts, std::vector<uint32_t>& indices) {
    switch (prop) {
        case Prop::GreyCard:
            buildCardMesh(0.30f, 0.60f, 0.006f, verts, indices);
            break;
        case Prop::ChromeBall:
            buildSphereMesh(0.15f, glm::vec3(0.0f, 0.15f, 0.0f), verts, indices);
            break;
        case Prop::ColourChart:
            buildCardMesh(0.36f, 0.48f, 0.006f, verts, indices);
            break;
        default:
            verts.clear();
            indices.clear();
            break;
    }
}

double srgbFromLinear(double linear) {
    const double c = clamp01(linear);
    return c <= 0.0031308 ? 12.92 * c : 1.055 * std::pow(c, 1.0 / 2.4) - 0.055;
}

double linearFromSrgb(double srgb) {
    const double s = clamp01(srgb);
    return s <= 0.04045 ? s / 12.92 : std::pow((s + 0.055) / 1.055, 2.4);
}

double expectedGreyLinear(double incidentLux, double cameraEv100) {
    if (!(incidentLux > 0.0) || !std::isfinite(cameraEv100)) return 0.0;
    const double luminance = static_cast<double>(kGreyReflectance) * incidentLux / kPi;
    if (!(luminance > 0.0)) return 0.0;
    const double evCard = std::log2(luminance * kIso / kK);
    return std::clamp(static_cast<double>(kGreyReflectance) * std::pow(2.0, evCard - cameraEv100),
        0.0, 4.0);
}

double expectedGreySrgb8(double incidentLux, double cameraEv100) {
    const double lin = std::clamp(expectedGreyLinear(incidentLux, cameraEv100), 0.0, 1.0);
    return srgbFromLinear(lin) * 255.0;
}

double cameraEv100FromExposure(double exposure, double engineLightScale) {
    if (!(exposure > 1e-6) || !(engineLightScale > 1e-6)) return 0.0;
    const double ratio = static_cast<double>(kGreyReflectance) * kIso /
        (kK * engineLightScale * exposure);
    return ratio > 1e-9 ? std::log2(ratio) : -10.0;
}

ZoneStats sampleZone(const uint8_t* rgba, int width, int height,
                     int x0, int y0, int x1, int y1) {
    ZoneStats out;
    if (rgba == nullptr || width <= 0 || height <= 0) return out;
    x0 = std::clamp(std::min(x0, x1), 0, width - 1);
    x1 = std::clamp(std::max(x0, x1), 0, width - 1);
    y0 = std::clamp(std::min(y0, y1), 0, height - 1);
    y1 = std::clamp(std::max(y0, y1), 0, height - 1);
    double sr = 0.0, sg = 0.0, sb = 0.0;
    double sl = 0.0, sl2 = 0.0, ssat = 0.0;
    double mn = 1e30, mx = -1e30;
    int count = 0;
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            const uint8_t* p = &rgba[(static_cast<size_t>(y) * static_cast<size_t>(width) +
                static_cast<size_t>(x)) * 4u];
            const double r = p[0], g = p[1], b = p[2];
            const double l = lumaOf(r, g, b);
            sr += r; sg += g; sb += b;
            sl += l; sl2 += l * l;
            const double hi = std::max({r, g, b});
            const double lo = std::min({r, g, b});
            ssat += hi > 0.0 ? (hi - lo) / hi : 0.0;
            mn = std::min(mn, l);
            mx = std::max(mx, l);
            ++count;
        }
    }
    if (count <= 0) return out;
    const double inv = 1.0 / static_cast<double>(count);
    out.pixels = count;
    out.meanR = sr * inv;
    out.meanG = sg * inv;
    out.meanB = sb * inv;
    out.meanLuma = sl * inv;
    out.minLuma = mn;
    out.maxLuma = mx;
    const double var = std::max(0.0, sl2 * inv - out.meanLuma * out.meanLuma);
    out.stdLuma = std::sqrt(var);
    out.meanSat = ssat * inv;
    return out;
}

bool samplePixel(const uint8_t* rgba, int width, int height, int x, int y,
                 uint8_t outRgba[4], double& outLuma) {
    if (rgba == nullptr || width <= 0 || height <= 0 || x < 0 || y < 0 || x >= width || y >= height) {
        return false;
    }
    const uint8_t* p = &rgba[(static_cast<size_t>(y) * static_cast<size_t>(width) +
        static_cast<size_t>(x)) * 4u];
    outRgba[0] = p[0];
    outRgba[1] = p[1];
    outRgba[2] = p[2];
    outRgba[3] = p[3];
    outLuma = lumaOf(static_cast<double>(p[0]), static_cast<double>(p[1]),
        static_cast<double>(p[2]));
    return true;
}

ChartReport measureChart(const uint8_t* rgba, int width, int height,
                         int x0, int y0, int x1, int y1, double greyLinear) {
    ChartReport rep;
    if (rgba == nullptr || width <= 0 || height <= 0 || !(greyLinear > 1e-5)) return rep;
    if (x1 < x0) std::swap(x0, x1);
    if (y1 < y0) std::swap(y0, y1);
    const double cw = static_cast<double>(x1 - x0 + 1) / static_cast<double>(kChartCols);
    const double ch = static_cast<double>(y1 - y0 + 1) / static_cast<double>(kChartRows);
    double errSum = 0.0;
    double neutralSum = 0.0;
    int neutralCount = 0;
    for (int i = 0; i < kChartPatches; ++i) {
        const int col = i % kChartCols;
        const int row = i / kChartCols;
        // Centre 60% of the cell (skips the dark patch border and any edge spill).
        const int sx0 = static_cast<int>(std::floor(x0 + (col + 0.2) * cw));
        const int sx1 = static_cast<int>(std::ceil(x0 + (col + 0.8) * cw)) - 1;
        const int sy0 = static_cast<int>(std::floor(y0 + (row + 0.2) * ch));
        const int sy1 = static_cast<int>(std::ceil(y0 + (row + 0.8) * ch)) - 1;
        const ZoneStats z = sampleZone(rgba, width, height, sx0, sy0, sx1, sy1);
        const double lr = linearFromSrgb(z.meanR / 255.0);
        const double lg = linearFromSrgb(z.meanG / 255.0);
        const double lb = linearFromSrgb(z.meanB / 255.0);
        const double scale = static_cast<double>(kGreyReflectance) / greyLinear;
        const double mr = lr * scale, mg = lg * scale, mb = lb * scale;
        const glm::vec3 e = chartPatchLinear(i);
        rep.measured[i][0] = mr;
        rep.measured[i][1] = mg;
        rep.measured[i][2] = mb;
        rep.expected[i][0] = e.x;
        rep.expected[i][1] = e.y;
        rep.expected[i][2] = e.z;
        const double er = std::fabs(mr - static_cast<double>(e.x)) /
            std::max(static_cast<double>(e.x), 0.03);
        const double eg = std::fabs(mg - static_cast<double>(e.y)) /
            std::max(static_cast<double>(e.y), 0.03);
        const double eb = std::fabs(mb - static_cast<double>(e.z)) /
            std::max(static_cast<double>(e.z), 0.03);
        const double err = (er + eg + eb) / 3.0;
        errSum += err;
        rep.maxError = std::max(rep.maxError, err);
        if (i >= 18 && i <= 22) {
            neutralSum += err;
            ++neutralCount;
        }
        ++rep.patches;
    }
    if (rep.patches > 0) rep.meanError = errSum / static_cast<double>(rep.patches);
    if (neutralCount > 0) rep.neutralError = neutralSum / static_cast<double>(neutralCount);
    return rep;
}

WhiteBalance greyCardWhiteBalance(const ZoneStats& grey) {
    WhiteBalance wb;
    if (grey.pixels <= 0 || grey.meanG <= 1e-5) return wb;
    wb.rOverG = grey.meanR / grey.meanG;
    wb.bOverG = grey.meanB / grey.meanG;
    wb.deviation = std::max(std::fabs(wb.rOverG - 1.0), std::fabs(wb.bOverG - 1.0));
    return wb;
}

ChecklistResult evaluateChecklist(const ChecklistInputs& in) {
    ChecklistResult r;
    r.capture = in.captureSaved && in.frameMeanLuma >= 0.5 && std::isfinite(in.frameMeanLuma);
    r.roomLighting = in.roomLit && in.roomRange;
    r.roomUniformity = in.roomUniform;
    const double greyDelta = std::fabs(in.grey.meanLuma - in.greyExpectedSrgb);
    r.exposure = in.greyFound && in.grey.pixels >= 16 && in.grey.meanLuma >= 55.0 &&
        in.grey.meanLuma <= 205.0 && greyDelta <= 38.0;
    const WhiteBalance wb = greyCardWhiteBalance(in.grey);
    r.whiteBalance = in.greyFound && wb.deviation <= 0.16;
    r.chrome = in.chromeFound && in.chrome.pixels >= 16 &&
        (in.chrome.maxLuma - in.chrome.minLuma) >= 50.0 && in.chrome.meanSat <= 0.30;
    r.chart = in.chartFound && in.chart.patches == kChartPatches &&
        in.chart.meanError <= 0.65 && in.chart.neutralError <= 0.45;
    r.calibrated = in.roomCalibrated;
    r.passed = (r.capture ? 1 : 0) + (r.roomLighting ? 1 : 0) + (r.roomUniformity ? 1 : 0) +
        (r.exposure ? 1 : 0) + (r.whiteBalance ? 1 : 0) + (r.chrome ? 1 : 0) +
        (r.chart ? 1 : 0) + (r.calibrated ? 1 : 0);
    r.total = 8;
    r.ok = r.passed == r.total;
    return r;
}

bool selfTest(std::string& report) {
    bool ok = true;

    // 1. ColorChecker table: 24 patches, linear round trip, 18% grey neighbourhood.
    int chartOk = 1;
    double minLuma = 1e9, maxLuma = -1e9;
    for (int i = 0; i < kChartPatches; ++i) {
        const Patch& p = kPatches[i];
        const glm::vec3 lin = chartPatchLinear(i);
        for (int c = 0; c < 3; ++c) {
            const double s = c == 0 ? p.sr : (c == 1 ? p.sg : p.sb);
            const double back = srgbFromLinear(linearFromSrgb(s));
            if (std::fabs(back - s) > 1e-6) chartOk = 0;
            if (lin[c] < 0.0f || lin[c] > 1.0f) chartOk = 0;
        }
        const double l = lumaOf(p.sr, p.sg, p.sb);
        minLuma = std::min(minLuma, l);
        maxLuma = std::max(maxLuma, l);
    }
    if (!(minLuma < 0.25 && maxLuma > 0.85)) chartOk = 0; // black 2 .. white 9.5 span
    if (chartOk == 0) ok = false;

    // 2. Chart texture: deterministic, right size, patch centres match the table,
    //    distinct patches on a dark surround.
    int texOk = 1;
    {
        std::vector<uint8_t> a, b;
        buildChartTexture(a);
        buildChartTexture(b);
        if (a != b || a.size() != static_cast<size_t>(kChartTexW) * kChartTexH * 4u) texOk = 0;
        if (texOk) {
            for (int i = 0; i < kChartPatches; ++i) {
                const int col = i % kChartCols;
                const int row = i / kChartCols;
                const int cx = col * kChartCellPx + kChartCellPx / 2;
                const int cy = row * kChartCellPx + kChartCellPx / 2;
                const uint8_t* px = &a[(static_cast<size_t>(cy) * kChartTexW +
                    static_cast<size_t>(cx)) * 4u];
                const Patch& p = kPatches[i];
                if (std::abs(static_cast<int>(px[0]) - static_cast<int>(p.sr * 255.0f + 0.5f)) > 0 ||
                    std::abs(static_cast<int>(px[1]) - static_cast<int>(p.sg * 255.0f + 0.5f)) > 0 ||
                    std::abs(static_cast<int>(px[2]) - static_cast<int>(p.sb * 255.0f + 0.5f)) > 0 ||
                    px[3] != 255u) {
                    texOk = 0;
                }
                // Gap pixel between patches must be the dark surround.
                const uint8_t* gap = &a[(static_cast<size_t>(row * kChartCellPx + 1) *
                    kChartTexW + static_cast<size_t>(col * kChartCellPx + 1)) * 4u];
                if (gap[0] != 18u || gap[1] != 18u || gap[2] != 18u) texOk = 0;
            }
        }
    }
    if (texOk == 0) ok = false;

    // 3. Prop meshes: bounds, normals, UVs, winding/index sanity.
    int meshOk = 1;
    for (int pi = 0; pi < kPropCount; ++pi) {
        const Prop prop = static_cast<Prop>(pi);
        std::vector<Vert> v;
        std::vector<uint32_t> idx;
        buildPropMesh(prop, v, idx);
        if (v.empty() || idx.empty() || (idx.size() % 3u) != 0u) {
            meshOk = 0;
            continue;
        }
        float mnx = 1e9f, mxx = -1e9f, mny = 1e9f, mxy = -1e9f, mnz = 1e9f, mxz = -1e9f;
        for (const Vert& p : v) {
            mnx = std::min(mnx, p.px); mxx = std::max(mxx, p.px);
            mny = std::min(mny, p.py); mxy = std::max(mxy, p.py);
            mnz = std::min(mnz, p.pz); mxz = std::max(mxz, p.pz);
            const float nlen = std::sqrt(p.nx * p.nx + p.ny * p.ny + p.nz * p.nz);
            if (std::fabs(nlen - 1.0f) > 1e-4f) meshOk = 0;
            if (p.u < -1e-4f || p.u > 1.0001f || p.v < -1e-4f || p.v > 1.0001f) meshOk = 0;
        }
        for (const uint32_t i : idx) {
            if (i >= v.size()) meshOk = 0;
        }
        if (prop == Prop::GreyCard) {
            if (std::fabs(mny) > 1e-4f || std::fabs(mxy - 0.60f) > 1e-3f ||
                std::fabs(mxx - 0.30f) > 1e-3f || std::fabs(mnx + 0.30f) > 1e-3f ||
                std::fabs(mxz - 0.006f) > 1e-4f) {
                meshOk = 0;
            }
        } else if (prop == Prop::ChromeBall) {
            if (std::fabs(mny) > 1e-3f || std::fabs(mxy - 0.30f) > 1e-3f ||
                std::fabs(mxx - 0.15f) > 1e-3f || std::fabs(mnx + 0.15f) > 1e-3f ||
                std::fabs(mxz - 0.15f) > 1e-3f) {
                meshOk = 0;
            }
        } else if (prop == Prop::ColourChart) {
            if (std::fabs(mny) > 1e-4f || std::fabs(mxy - 0.48f) > 1e-3f ||
                std::fabs(mxx - 0.36f) > 1e-3f || std::fabs(mnx + 0.36f) > 1e-3f) {
                meshOk = 0;
            }
        }
    }
    if (meshOk == 0) ok = false;

    // 4. Frame sampling: synthetic 160x120 frame with known rectangles.
    int sampleOk = 1;
    double greySrgb = 0.0;
    {
        const int W = 160, H = 120;
        std::vector<uint8_t> img(static_cast<size_t>(W) * H * 4u, 0);
        auto fillRect = [&](int x0, int y0, int x1, int y1, int r, int g, int b) {
            for (int y = y0; y <= y1; ++y) {
                for (int x = x0; x <= x1; ++x) {
                    uint8_t* p = &img[(static_cast<size_t>(y) * W + x) * 4u];
                    p[0] = static_cast<uint8_t>(r); p[1] = static_cast<uint8_t>(g);
                    p[2] = static_cast<uint8_t>(b); p[3] = 255u;
                }
            }
        };
        fillRect(0, 0, W - 1, H - 1, 40, 40, 40);
        fillRect(10, 10, 49, 49, 118, 118, 118); // 18% grey card zone
        const ZoneStats gz = sampleZone(img.data(), W, H, 10, 10, 49, 49);
        greySrgb = gz.meanLuma;
        if (gz.pixels != 1600 || std::fabs(gz.meanR - 118.0) > 1e-6 ||
            std::fabs(gz.meanLuma - 118.0) > 1e-6 || std::fabs(gz.stdLuma) > 1e-4 ||
            std::fabs(gz.minLuma - 118.0) > 1e-6 || std::fabs(gz.maxLuma - 118.0) > 1e-6 ||
            std::fabs(gz.meanSat) > 1e-6) {
            sampleOk = 0;
        }
        // Chrome gradient zone: 20..240 luma with contrast and neutral saturation.
        for (int y = 55; y <= 84; ++y) {
            for (int x = 10; x <= 39; ++x) {
                const int val = 20 + (x - 10) * 220 / 29;
                uint8_t* p = &img[(static_cast<size_t>(y) * W + x) * 4u];
                p[0] = static_cast<uint8_t>(val); p[1] = static_cast<uint8_t>(val);
                p[2] = static_cast<uint8_t>(val); p[3] = 255u;
            }
        }
        const ZoneStats cz = sampleZone(img.data(), W, H, 10, 55, 39, 84);
        if (cz.pixels != 900 || cz.maxLuma - cz.minLuma < 200.0 || cz.meanSat > 0.01) {
            sampleOk = 0;
        }
        // Out-of-range rectangle clamps, pixel sampling rejects out-of-bounds.
        const ZoneStats clamped = sampleZone(img.data(), W, H, -50, -50, 5000, 5000);
        if (clamped.pixels != W * H) sampleOk = 0;
        uint8_t px[4] = {};
        double luma = 0.0;
        if (!samplePixel(img.data(), W, H, 20, 20, px, luma) || px[0] != 118 || std::fabs(luma - 118.0) > 1e-6) {
            sampleOk = 0;
        }
        if (samplePixel(img.data(), W, H, W, 0, px, luma)) sampleOk = 0;
        const WhiteBalance wb = greyCardWhiteBalance(gz);
        if (std::fabs(wb.rOverG - 1.0) > 1e-9 || std::fabs(wb.bOverG - 1.0) > 1e-9 ||
            wb.deviation > 1e-9) {
            sampleOk = 0;
        }
    }
    if (sampleOk == 0) ok = false;

    // 5. Colour chart measurement on a synthetic chart drawn with the table
    //    (patch sRGB colours at 0.18-relative linear), plus exposure model and
    //    the checklist clauses (all pass, then each single failure flips it).
    int chartMeasureOk = 1;
    int checklistOk = 1;
    {
        const int W = 240, H = 160;
        std::vector<uint8_t> img(static_cast<size_t>(W) * H * 4u, 0);
        const int x0 = 10, y0 = 10, x1 = 10 + kChartCols * 36 - 1, y1 = 10 + kChartRows * 36 - 1;
        for (int i = 0; i < kChartPatches; ++i) {
            const int col = i % kChartCols;
            const int row = i / kChartCols;
            const Patch& p = kPatches[i];
            for (int yy = 0; yy < 36; ++yy) {
                for (int xx = 0; xx < 36; ++xx) {
                    uint8_t* q = &img[(static_cast<size_t>(y0 + row * 36 + yy) * W +
                        (x0 + col * 36 + xx)) * 4u];
                    q[0] = static_cast<uint8_t>(p.sr * 255.0f + 0.5f);
                    q[1] = static_cast<uint8_t>(p.sg * 255.0f + 0.5f);
                    q[2] = static_cast<uint8_t>(p.sb * 255.0f + 0.5f);
                    q[3] = 255u;
                }
            }
        }
        const double greyLin = linearFromSrgb(greySrgb / 255.0); // 118 sRGB is ~0.18 linear
        const ChartReport rep = measureChart(img.data(), W, H, x0, y0, x1, y1, greyLin);
        if (rep.patches != kChartPatches || rep.meanError > 0.05 || rep.neutralError > 0.05 ||
            rep.maxError > 0.12) {
            chartMeasureOk = 0;
        }
        // Exposure model: 18% card metered under its own incident EV lands near mid-grey.
        const double ev = std::log2(5.9 * kIso / kC);
        const double expLin = expectedGreyLinear(5.9, ev);
        const double expSrgb = expectedGreySrgb8(5.9, ev);
        if (std::fabs(expLin - 0.206) > 0.01 || std::fabs(expSrgb - 125.5) > 2.0) chartMeasureOk = 0;
        if (!(expectedGreySrgb8(50.0, ev) > expectedGreySrgb8(5.0, ev))) chartMeasureOk = 0;
        if (expectedGreyLinear(0.0, ev) != 0.0) chartMeasureOk = 0;

        ChecklistInputs in;
        in.captureSaved = true;
        in.frameMeanLuma = 96.0;
        in.roomLit = in.roomRange = in.roomUniform = in.roomCalibrated = true;
        in.greyFound = true;
        in.grey.pixels = 400;
        in.grey.meanR = 121.0; in.grey.meanG = 119.0; in.grey.meanB = 116.0;
        in.grey.meanLuma = 118.6;
        in.greyExpectedSrgb = expSrgb;
        in.chromeFound = true;
        in.chrome.pixels = 225;
        in.chrome.meanLuma = 120.0;
        in.chrome.minLuma = 20.0;
        in.chrome.maxLuma = 230.0;
        in.chrome.meanSat = 0.04;
        in.chartFound = true;
        in.chart = rep;
        ChecklistResult ideal = evaluateChecklist(in);
        if (!ideal.ok || ideal.passed != 8 || ideal.total != 8) checklistOk = 0;
        auto eachClauseFails = [&](auto mutate, bool ChecklistResult::*member) {
            ChecklistInputs bad = in;
            mutate(bad);
            const ChecklistResult r = evaluateChecklist(bad);
            if (r.ok || r.*member) checklistOk = 0;
        };
        eachClauseFails([](ChecklistInputs& b) { b.captureSaved = false; }, &ChecklistResult::capture);
        eachClauseFails([](ChecklistInputs& b) { b.roomLit = false; }, &ChecklistResult::roomLighting);
        eachClauseFails([](ChecklistInputs& b) { b.roomUniform = false; }, &ChecklistResult::roomUniformity);
        eachClauseFails([](ChecklistInputs& b) { b.grey.meanLuma = 30.0; }, &ChecklistResult::exposure);
        eachClauseFails([](ChecklistInputs& b) { b.grey.meanR = 190.0; }, &ChecklistResult::whiteBalance);
        eachClauseFails([](ChecklistInputs& b) { b.chrome.maxLuma = 25.0; }, &ChecklistResult::chrome);
        eachClauseFails([](ChecklistInputs& b) { b.chart.meanError = 0.9; }, &ChecklistResult::chart);
        eachClauseFails([](ChecklistInputs& b) { b.roomCalibrated = false; }, &ChecklistResult::calibrated);
    }
    if (chartMeasureOk == 0) ok = false;
    if (checklistOk == 0) ok = false;

    char buf[256];
    std::snprintf(buf, sizeof(buf),
        "chart=%d tex=%d mesh=%d sample=%d measure=%d checklist=%d",
        chartOk, texOk, meshOk, sampleOk, chartMeasureOk, checklistOk);
    report = buf;
    return ok && chartOk && texOk && meshOk && sampleOk && chartMeasureOk && checklistOk;
}

} // namespace fidelity_chart
