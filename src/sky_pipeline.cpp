// Step 10 — HDRI sky metadata extraction, disk cache and BC6H (mode 11)
// block compression. See sky_pipeline.h for the public contract.

#include "sky_pipeline.h"

#include "asset_pack.h"

#include <stb_image.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr const char* kCacheDir = "assets_cache/sky_meta";
constexpr uint32_t kCacheVersion = 1;
constexpr int kWeights[16] = {0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64};
constexpr float kChannelWeights[3] = {0.25f, 0.5f, 0.25f};

std::mutex gSkyMetaMutex;

// Decodes either a loose HDR/EXR file or a cooked, tamper-checked .vkasset.
// On success pixels points at data owned by either the stb buffer (free it with
// stbi_image_free) or the cooked vector.
bool openHdrPixels(const std::string& path, float*& stbPixels, std::vector<float>& cooked,
                   const float*& data, int& width, int& height, std::string& error) {
    stbPixels = nullptr;
    width = 0;
    height = 0;
    if (assetpack::isAssetPackFile(path)) {
        if (!assetpack::decodeHdrFloat(path, cooked, width, height, error)) return false;
        data = cooked.data();
        return true;
    }
    int channels = 0;
    stbPixels = stbi_loadf(path.c_str(), &width, &height, &channels, 4);
    if (stbPixels == nullptr || width <= 0 || height <= 0) {
        error = std::string("decode failed: ") +
            (stbi_failure_reason() ? stbi_failure_reason() : "unknown");
        if (stbPixels != nullptr) stbi_image_free(stbPixels);
        stbPixels = nullptr;
        return false;
    }
    data = stbPixels;
    return true;
}

uint16_t floatToHalfBits(float value) {
    if (!std::isfinite(value)) {
        value = 0.0f;
    }
    value = std::clamp(value, 0.0f, 65504.0f);
    uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    const uint32_t sign = (bits >> 16) & 0x8000u;
    const uint32_t rawExp = (bits >> 23) & 0xFFu;
    const uint32_t mantissa = bits & 0x007FFFFFu;
    if (rawExp == 0xFFu) {
        return static_cast<uint16_t>(sign); // NaN/Inf -> 0
    }
    const int exp = static_cast<int>(rawExp) - 127 + 15;
    if (exp <= 0) {
        if (exp < -10) {
            return static_cast<uint16_t>(sign);
        }
        const uint32_t m = (mantissa | 0x00800000u) >> (14 - exp);
        return static_cast<uint16_t>(sign | ((m + 1u) >> 1));
    }
    if (exp >= 31) {
        return static_cast<uint16_t>(sign | 0x7BFFu);
    }
    const uint32_t m = (mantissa + 0x00001000u) >> 13;
    uint32_t h = sign | (static_cast<uint32_t>(exp) << 10) | m;
    if ((h & 0x7FFFu) >= 0x7C00u) {
        h = sign | 0x7BFFu;
    }
    return static_cast<uint16_t>(h);
}

float halfBitsToFloat(uint16_t h) {
    const uint32_t sign = static_cast<uint32_t>(h & 0x8000u) << 16;
    const uint32_t exp = (h >> 10) & 0x1Fu;
    const uint32_t mant = h & 0x3FFu;
    uint32_t bits = 0;
    if (exp == 0) {
        if (mant == 0) {
            bits = sign;
        } else {
            // Denormal half -> normalized float.
            float v = static_cast<float>(mant) * (1.0f / 16777216.0f);
            return (h & 0x8000u) ? -v : v;
        }
    } else if (exp == 31) {
        bits = sign | 0x7F800000u | (mant << 13);
    } else {
        bits = sign | ((exp + 127 - 15) << 23) | (mant << 13);
    }
    float out = 0.0f;
    std::memcpy(&out, &bits, sizeof(out));
    return out;
}

struct BitWriter {
    uint8_t bytes[16];
    int pos = 0;
    BitWriter() { std::memset(bytes, 0, sizeof(bytes)); }
    void write(uint32_t value, int count) {
        for (int i = 0; i < count; ++i) {
            if ((value >> i) & 1u) {
                bytes[pos >> 3] |= static_cast<uint8_t>(1u << (pos & 7));
            }
            ++pos;
        }
    }
};

struct BitReader {
    const uint8_t* bytes;
    int pos = 0;
    explicit BitReader(const uint8_t* b) : bytes(b) {}
    uint32_t read(int count) {
        uint32_t v = 0;
        for (int i = 0; i < count; ++i) {
            const uint32_t bit = (bytes[pos >> 3] >> (pos & 7)) & 1u;
            v |= bit << i;
            ++pos;
        }
        return v;
    }
};

// Approximate reconstruction of the decoded half-bits for a palette value in
// endpoint space (0..1023). Mirrors BC6H unquantize -> interpolate -> finish.
inline float reconHalfBits(float v) {
    if (v <= 0.0f) {
        return 0.0f;
    }
    return std::min((v + 0.5f) * 31.0f, 31743.0f);
}

inline int quantizeEndpoint(float v) {
    return std::clamp(static_cast<int>(std::lround(v + 0.49f)), 0, 1023);
}

struct BlockFit {
    int qa[3] = {0, 0, 0};
    int qb[3] = {0, 0, 0};
    int idx[16] = {};
    float error = 1e30f;
};

} // namespace

void encodeBc6hBlock(const float rgb[16][3], uint8_t outBlock[16]) {
    float halfBits[16][3];
    float ep[16][3];
    for (int i = 0; i < 16; ++i) {
        for (int c = 0; c < 3; ++c) {
            const uint16_t h = floatToHalfBits(rgb[i][c]);
            halfBits[i][c] = static_cast<float>(h);
            ep[i][c] = std::clamp(static_cast<float>(h) / 31.0f - 0.5f, 0.0f, 1023.0f);
        }
    }
    auto lum = [&](int i) {
        return 0.2126f * halfBits[i][0] + 0.7152f * halfBits[i][1] + 0.0722f * halfBits[i][2];
    };
    int iMin = 0;
    int iMax = 0;
    for (int i = 1; i < 16; ++i) {
        if (lum(i) < lum(iMin)) iMin = i;
        if (lum(i) > lum(iMax)) iMax = i;
    }
    float A[3];
    float B[3];
    for (int c = 0; c < 3; ++c) {
        A[c] = ep[iMin][c];
        B[c] = ep[iMax][c];
    }

    BlockFit best;
    for (int iter = 0; iter < 5; ++iter) {
        int qa[3];
        int qb[3];
        for (int c = 0; c < 3; ++c) {
            qa[c] = quantizeEndpoint(A[c]);
            qb[c] = quantizeEndpoint(B[c]);
        }
        float dir[3];
        for (int c = 0; c < 3; ++c) {
            dir[c] = B[c] - A[c];
        }
        const float dirLen2 = dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2];
        int idx[16];
        float totalErr = 0.0f;
        for (int i = 0; i < 16; ++i) {
            int k0 = 0;
            if (dirLen2 > 1e-6f) {
                const float t = std::clamp(((ep[i][0] - A[0]) * dir[0] + (ep[i][1] - A[1]) * dir[1] +
                    (ep[i][2] - A[2]) * dir[2]) / dirLen2, 0.0f, 1.0f);
                k0 = std::clamp(static_cast<int>(std::lround(t * 15.0f)), 0, 15);
            }
            int bestK = k0;
            float bestE = 1e30f;
            const int kFirst = std::max(0, k0 - 1);
            const int kLast = std::min(15, k0 + 1);
            for (int k = kFirst; k <= kLast; ++k) {
                const float t = static_cast<float>(kWeights[k]) * (1.0f / 64.0f);
                float err = 0.0f;
                for (int c = 0; c < 3; ++c) {
                    const float v = static_cast<float>(qa[c]) +
                        static_cast<float>(qb[c] - qa[c]) * t;
                    const float d = reconHalfBits(v) - halfBits[i][c];
                    err += kChannelWeights[c] * d * d;
                }
                if (err < bestE) {
                    bestE = err;
                    bestK = k;
                }
            }
            idx[i] = bestK;
            totalErr += bestE;
        }
        if (totalErr < best.error) {
            best.error = totalErr;
            for (int c = 0; c < 3; ++c) {
                best.qa[c] = qa[c];
                best.qb[c] = qb[c];
            }
            for (int i = 0; i < 16; ++i) {
                best.idx[i] = idx[i];
            }
        }
        if (iter == 4) {
            break;
        }
        // Least-squares endpoint refit for the current index assignment.
        double s00 = 0.0;
        double s01 = 0.0;
        double s11 = 0.0;
        double b0[3] = {0.0, 0.0, 0.0};
        double b1[3] = {0.0, 0.0, 0.0};
        for (int i = 0; i < 16; ++i) {
            const double t = static_cast<double>(kWeights[idx[i]]) / 64.0;
            const double o = 1.0 - t;
            s00 += o * o;
            s01 += o * t;
            s11 += t * t;
            for (int c = 0; c < 3; ++c) {
                b0[c] += o * ep[i][c];
                b1[c] += t * ep[i][c];
            }
        }
        // Regularize the fit when the assignment is nearly flat.
        s00 += 1e-4;
        s11 += 1e-4;
        const double det = s00 * s11 - s01 * s01;
        if (std::fabs(det) < 1e-12) {
            break;
        }
        for (int c = 0; c < 3; ++c) {
            const double na = (b0[c] * s11 - b1[c] * s01) / det;
            const double nb = (s00 * b1[c] - s01 * b0[c]) / det;
            A[c] = static_cast<float>(std::clamp(na, 0.0, 1023.0));
            B[c] = static_cast<float>(std::clamp(nb, 0.0, 1023.0));
        }
    }

    // Anchor texel (0,0) is stored with 3 bits: swap endpoints + invert indices
    // if its index has the top bit set (palette is symmetric: w[15-k] = 64-w[k]).
    if (best.idx[0] > 7) {
        for (int c = 0; c < 3; ++c) {
            std::swap(best.qa[c], best.qb[c]);
        }
        for (int i = 0; i < 16; ++i) {
            best.idx[i] = 15 - best.idx[i];
        }
    }

    BitWriter w;
    w.write(0x3u, 5); // mode 11 = 0b00011 (LSB first)
    w.write(static_cast<uint32_t>(best.qa[0]), 10);
    w.write(static_cast<uint32_t>(best.qa[1]), 10);
    w.write(static_cast<uint32_t>(best.qa[2]), 10);
    w.write(static_cast<uint32_t>(best.qb[0]), 10);
    w.write(static_cast<uint32_t>(best.qb[1]), 10);
    w.write(static_cast<uint32_t>(best.qb[2]), 10);
    for (int i = 0; i < 16; ++i) {
        w.write(static_cast<uint32_t>(best.idx[i]), i == 0 ? 3 : 4);
    }
    std::memcpy(outBlock, w.bytes, 16);
}

void decodeBc6hBlock(const uint8_t inBlock[16], float outRgb[16][3]) {
    BitReader r(inBlock);
    uint32_t mode = r.read(2);
    if (mode > 1u) {
        mode |= r.read(3) << 2;
    }
    // This encoder only emits mode 11 (0b00011); other modes are not needed
    // for the self-test and decode to black here.
    if (mode != 3u) {
        std::memset(outRgb, 0, sizeof(float) * 16 * 3);
        return;
    }
    int ea[3];
    int eb[3];
    for (int c = 0; c < 3; ++c) ea[c] = static_cast<int>(r.read(10));
    for (int c = 0; c < 3; ++c) eb[c] = static_cast<int>(r.read(10));
    auto unquantize = [](int v) {
        if (v == 0) return 0;
        if (v == 1023) return 0xFFFF;
        return ((v << 16) + 0x8000) >> 10;
    };
    int ua[3];
    int ub[3];
    for (int c = 0; c < 3; ++c) {
        ua[c] = unquantize(ea[c]);
        ub[c] = unquantize(eb[c]);
    }
    for (int i = 0; i < 16; ++i) {
        const int index = static_cast<int>(r.read(i == 0 ? 3 : 4));
        const int w = kWeights[index];
        for (int c = 0; c < 3; ++c) {
            const int interp = (ua[c] * (64 - w) + ub[c] * w + 32) >> 6;
            const uint16_t h = static_cast<uint16_t>((interp * 31) >> 6);
            outRgb[i][c] = halfBitsToFloat(h);
        }
    }
}

bool runBc6hEncoderSelfTest(std::string* report) {
    struct Case {
        const char* name;
        float base[3];
        float dx[3];
        float dy[3];
    };
    const Case cases[] = {
        {"flat-blue", {0.32f, 0.48f, 0.85f}, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}},
        {"sky-gradient", {0.20f, 0.30f, 0.60f}, {0.02f, 0.03f, 0.06f}, {0.05f, 0.08f, 0.12f}},
        {"sunset-band", {1.80f, 1.10f, 0.45f}, {-0.10f, -0.06f, -0.03f}, {0.18f, 0.12f, 0.06f}},
        {"sun-spot", {0.10f, 0.12f, 0.20f}, {0.01f, 0.02f, 0.03f}, {0.02f, 0.02f, 0.04f}},
    };
    double worstMean = 0.0;
    double worstMax = 0.0;
    bool ok = true;
    for (int ci = 0; ci < 4; ++ci) {
        float rgb[16][3];
        for (int y = 0; y < 4; ++y) {
            for (int x = 0; x < 4; ++x) {
                for (int c = 0; c < 3; ++c) {
                    float v = cases[ci].base[c] + cases[ci].dx[c] * x + cases[ci].dy[c] * y;
                    if (ci == 3 && x == 1 && y == 2) {
                        v = 40.0f; // HDR sun highlight
                    }
                    rgb[y * 4 + x][c] = std::max(v, 0.0f);
                }
            }
        }
        uint8_t block[16];
        encodeBc6hBlock(rgb, block);
        float dec[16][3];
        decodeBc6hBlock(block, dec);
        double sum = 0.0;
        double peakErr = 0.0;
        for (int i = 0; i < 16; ++i) {
            for (int c = 0; c < 3; ++c) {
                const float orig = rgb[i][c];
                const float scale = std::max(std::fabs(orig), 1e-3f);
                const double rel = std::fabs(dec[i][c] - orig) / scale;
                sum += rel;
                peakErr = std::max(peakErr, rel);
            }
        }
        const double meanRel = sum / 48.0;
        worstMean = std::max(worstMean, meanRel);
        worstMax = std::max(worstMax, peakErr);
        if (meanRel > 0.12 || peakErr > 0.9) {
            ok = false;
        }
        if (report != nullptr) {
            std::ostringstream os;
            os << "[bc6h] self-test case " << cases[ci].name << ": mean rel err "
               << meanRel * 100.0 << "%, peak " << peakErr * 100.0 << "%\n";
            *report += os.str();
        }
    }
    if (report != nullptr) {
        std::ostringstream os;
        os << "[bc6h] self-test " << (ok ? "PASS" : "FAIL") << " (worst mean "
           << worstMean * 100.0 << "%, worst peak " << worstMax * 100.0 << "%)\n";
        *report += os.str();
    }
    return ok;
}

namespace {

std::string fileStamp(const std::string& path) {
    std::error_code ec;
    const auto size = std::filesystem::file_size(path, ec);
    if (ec) {
        return std::string();
    }
    const auto mtime = std::filesystem::last_write_time(path, ec);
    const auto ticks = ec ? 0 : static_cast<long long>(mtime.time_since_epoch().count());
    std::ostringstream os;
    os << size << ":" << ticks;
    return os.str();
}

std::string stemOf(const std::string& path) {
    return std::filesystem::path(path).stem().string();
}

std::string metaJsonPath(const std::string& stem) {
    return std::string(kCacheDir) + "/" + stem + ".meta.json";
}

std::string blockCachePath(const std::string& stem, int width, int height) {
    std::ostringstream os;
    os << kCacheDir << "/" << stem << "_" << width << "x" << height << ".bc6h";
    return os.str();
}

bool jsonNumber(const std::string& text, const char* key, float& out) {
    const std::string needle = std::string("\"") + key + "\"";
    const size_t keyPos = text.find(needle);
    if (keyPos == std::string::npos) {
        return false;
    }
    const size_t colon = text.find(':', keyPos + needle.size());
    if (colon == std::string::npos) {
        return false;
    }
    const char* begin = text.c_str() + colon + 1;
    char* end = nullptr;
    const float value = std::strtof(begin, &end);
    if (end == begin) {
        return false;
    }
    out = value;
    return true;
}

bool jsonString(const std::string& text, const char* key, std::string& out) {
    const std::string needle = std::string("\"") + key + "\"";
    const size_t keyPos = text.find(needle);
    if (keyPos == std::string::npos) {
        return false;
    }
    const size_t colon = text.find(':', keyPos + needle.size());
    if (colon == std::string::npos) {
        return false;
    }
    const size_t open = text.find('"', colon + 1);
    if (open == std::string::npos) {
        return false;
    }
    const size_t close = text.find('"', open + 1);
    if (close == std::string::npos) {
        return false;
    }
    out = text.substr(open + 1, close - open - 1);
    return true;
}

bool readMetaJson(const std::string& jsonPath, const std::string& expectedStamp, SkyMeta& out) {
    std::ifstream in(jsonPath);
    if (!in) {
        return false;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    const std::string text = ss.str();
    std::string stamp;
    if (!expectedStamp.empty()) {
        if (!jsonString(text, "sourceStamp", stamp) || stamp != expectedStamp) {
            return false;
        }
    }
    SkyMeta m;
    float v = 0.0f;
    if (!jsonNumber(text, "sunAzimuth", v)) return false;
    m.sunAzimuth = v;
    if (!jsonNumber(text, "sunElevation", v)) return false;
    m.sunElevation = v;
    if (!jsonNumber(text, "sunDirX", v)) return false;
    m.sunDirection.x = v;
    if (!jsonNumber(text, "sunDirY", v)) return false;
    m.sunDirection.y = v;
    if (!jsonNumber(text, "sunDirZ", v)) return false;
    m.sunDirection.z = v;
    if (!jsonNumber(text, "sunColorR", v)) return false;
    m.sunColor.r = v;
    if (!jsonNumber(text, "sunColorG", v)) return false;
    m.sunColor.g = v;
    if (!jsonNumber(text, "sunColorB", v)) return false;
    m.sunColor.b = v;
    if (!jsonNumber(text, "sunPeak", v)) return false;
    m.sunPeak = v;
    if (!jsonNumber(text, "horizonR", v)) return false;
    m.horizonColor.r = v;
    if (!jsonNumber(text, "horizonG", v)) return false;
    m.horizonColor.g = v;
    if (!jsonNumber(text, "horizonB", v)) return false;
    m.horizonColor.b = v;
    if (!jsonNumber(text, "zenithR", v)) return false;
    m.zenithColor.r = v;
    if (!jsonNumber(text, "zenithG", v)) return false;
    m.zenithColor.g = v;
    if (!jsonNumber(text, "zenithB", v)) return false;
    m.zenithColor.b = v;
    if (!jsonNumber(text, "horizonLuminance", v)) return false;
    m.horizonLuminance = v;
    if (!jsonNumber(text, "avgLuminance", v)) return false;
    m.avgLuminance = v;
    jsonString(text, "sourcePath", m.sourcePath);
    m.sourceStamp = stamp;
    m.valid = true;
    out = m;
    return true;
}

void writeMetaJson(const std::string& jsonPath, const SkyMeta& m) {
    std::ofstream out(jsonPath, std::ios::binary | std::ios::trunc);
    if (!out) {
        return;
    }
    out << "{\n";
    out << "  \"sourcePath\": \"" << m.sourcePath << "\",\n";
    out << "  \"sourceStamp\": \"" << m.sourceStamp << "\",\n";
    out << "  \"sunAzimuth\": " << m.sunAzimuth << ",\n";
    out << "  \"sunElevation\": " << m.sunElevation << ",\n";
    out << "  \"sunDirX\": " << m.sunDirection.x << ",\n";
    out << "  \"sunDirY\": " << m.sunDirection.y << ",\n";
    out << "  \"sunDirZ\": " << m.sunDirection.z << ",\n";
    out << "  \"sunColorR\": " << m.sunColor.r << ",\n";
    out << "  \"sunColorG\": " << m.sunColor.g << ",\n";
    out << "  \"sunColorB\": " << m.sunColor.b << ",\n";
    out << "  \"sunPeak\": " << m.sunPeak << ",\n";
    out << "  \"horizonR\": " << m.horizonColor.r << ",\n";
    out << "  \"horizonG\": " << m.horizonColor.g << ",\n";
    out << "  \"horizonB\": " << m.horizonColor.b << ",\n";
    out << "  \"zenithR\": " << m.zenithColor.r << ",\n";
    out << "  \"zenithG\": " << m.zenithColor.g << ",\n";
    out << "  \"zenithB\": " << m.zenithColor.b << ",\n";
    out << "  \"horizonLuminance\": " << m.horizonLuminance << ",\n";
    out << "  \"avgLuminance\": " << m.avgLuminance << "\n";
    out << "}\n";
}

SkyMeta analysePixels(const float* rgba, int width, int height, const std::string& path,
    const std::string& stamp) {
    SkyMeta m;
    m.sourcePath = path;
    m.sourceStamp = stamp;
    double bestLum = -1.0;
    int sunX = 0;
    int sunY = 0;
    double sunR = 0.0;
    double sunG = 0.0;
    double sunB = 0.0;
    double horizonSum[3] = {0.0, 0.0, 0.0};
    double horizonCount = 0.0;
    double zenithSum[3] = {0.0, 0.0, 0.0};
    double zenithCount = 0.0;
    double lumSum = 0.0;
    double lumCount = 0.0;
    for (int y = 0; y < height; ++y) {
        const double v = (static_cast<double>(y) + 0.5) / static_cast<double>(height);
        const double phi = (0.5 - v) * kPi;
        const double elDeg = phi * 180.0 / kPi;
        const bool horizonBand = elDeg >= 0.0 && elDeg <= 12.0;
        const bool zenithBand = elDeg >= 55.0 && elDeg <= 85.0;
        for (int x = 0; x < width; ++x) {
            const size_t base = (static_cast<size_t>(y) * static_cast<size_t>(width) +
                static_cast<size_t>(x)) * 4u;
            const float rf = rgba[base + 0];
            const float gf = rgba[base + 1];
            const float bf = rgba[base + 2];
            const double r = (std::isfinite(rf) && rf > 0.0f) ? rf : 0.0;
            const double g = (std::isfinite(gf) && gf > 0.0f) ? gf : 0.0;
            const double b = (std::isfinite(bf) && bf > 0.0f) ? bf : 0.0;
            const double lum = 0.2126 * r + 0.7152 * g + 0.0722 * b;
            if (lum > bestLum) {
                bestLum = lum;
                sunX = x;
                sunY = y;
                sunR = r;
                sunG = g;
                sunB = b;
            }
            if (horizonBand) {
                horizonSum[0] += r;
                horizonSum[1] += g;
                horizonSum[2] += b;
                horizonCount += 1.0;
            }
            if (zenithBand) {
                zenithSum[0] += r;
                zenithSum[1] += g;
                zenithSum[2] += b;
                zenithCount += 1.0;
            }
            lumSum += std::min(lum, 64.0);
            lumCount += 1.0;
        }
    }
    const double u = (static_cast<double>(sunX) + 0.5) / static_cast<double>(width);
    const double vv = (static_cast<double>(sunY) + 0.5) / static_cast<double>(height);
    const double theta = (u - 0.5) * 2.0 * kPi;
    const double phi = (0.5 - vv) * kPi;
    const double dx = std::cos(phi) * std::cos(theta);
    const double dy = std::sin(phi);
    const double dz = std::cos(phi) * std::sin(theta);
    const double elevation = std::asin(std::clamp(dy, -1.0, 1.0));
    const double azimuth = std::atan2(dx, dz);
    const double peak = std::max({sunR, sunG, sunB, 1e-6});
    m.sunDirection = glm::vec3(static_cast<float>(dx), static_cast<float>(dy), static_cast<float>(dz));
    m.sunAzimuth = static_cast<float>(azimuth);
    m.sunElevation = std::clamp(static_cast<float>(elevation), -0.10f, 1.45f);
    m.sunColor = glm::vec3(static_cast<float>(sunR / peak), static_cast<float>(sunG / peak),
        static_cast<float>(sunB / peak));
    m.sunPeak = static_cast<float>(peak);
    if (horizonCount > 0.0) {
        m.horizonColor = glm::vec3(static_cast<float>(horizonSum[0] / horizonCount),
            static_cast<float>(horizonSum[1] / horizonCount),
            static_cast<float>(horizonSum[2] / horizonCount));
    }
    if (zenithCount > 0.0) {
        m.zenithColor = glm::vec3(static_cast<float>(zenithSum[0] / zenithCount),
            static_cast<float>(zenithSum[1] / zenithCount),
            static_cast<float>(zenithSum[2] / zenithCount));
    }
    m.horizonLuminance = 0.2126f * m.horizonColor.r + 0.7152f * m.horizonColor.g +
        0.0722f * m.horizonColor.b;
    m.avgLuminance = lumCount > 0.0 ? static_cast<float>(lumSum / lumCount) : 0.0f;
    m.valid = true;
    return m;
}

std::vector<float> downsampleEquirect(const float* src, int sw, int sh, int tw, int th) {
    std::vector<float> dst(static_cast<size_t>(tw) * static_cast<size_t>(th) * 4u, 0.0f);
    if (sw == tw && sh == th) {
        for (size_t i = 0; i < static_cast<size_t>(tw) * static_cast<size_t>(th); ++i) {
            for (int c = 0; c < 4; ++c) {
                const float v = src[i * 4u + static_cast<size_t>(c)];
                dst[i * 4u + static_cast<size_t>(c)] =
                    (std::isfinite(v) && v > 0.0f) ? v : 0.0f;
            }
        }
        return dst;
    }
    const double sx = static_cast<double>(sw) / static_cast<double>(tw);
    const double sy = static_cast<double>(sh) / static_cast<double>(th);
    for (int ty = 0; ty < th; ++ty) {
        const double y0 = static_cast<double>(ty) * sy;
        const double y1 = static_cast<double>(ty + 1) * sy;
        const int py0 = std::max(0, static_cast<int>(std::floor(y0)));
        const int py1 = std::min(sh, static_cast<int>(std::ceil(y1)));
        for (int tx = 0; tx < tw; ++tx) {
            const double x0 = static_cast<double>(tx) * sx;
            const double x1 = static_cast<double>(tx + 1) * sx;
            const int px0 = std::max(0, static_cast<int>(std::floor(x0)));
            const int px1 = std::min(sw, static_cast<int>(std::ceil(x1)));
            double acc[4] = {0.0, 0.0, 0.0, 0.0};
            double area = 0.0;
            for (int py = py0; py < py1; ++py) {
                const double wy = std::min(static_cast<double>(py + 1), y1) -
                    std::max(static_cast<double>(py), y0);
                if (wy <= 0.0) continue;
                for (int px = px0; px < px1; ++px) {
                    const double wx = std::min(static_cast<double>(px + 1), x1) -
                        std::max(static_cast<double>(px), x0);
                    if (wx <= 0.0) continue;
                    const double w = wx * wy;
                    const size_t base = (static_cast<size_t>(py) * static_cast<size_t>(sw) +
                        static_cast<size_t>(px)) * 4u;
                    for (int c = 0; c < 4; ++c) {
                        const float v = src[base + static_cast<size_t>(c)];
                        acc[c] += w * ((std::isfinite(v) && v > 0.0f) ? static_cast<double>(v) : 0.0);
                    }
                    area += w;
                }
            }
            const size_t outBase = (static_cast<size_t>(ty) * static_cast<size_t>(tw) +
                static_cast<size_t>(tx)) * 4u;
            if (area > 0.0) {
                for (int c = 0; c < 4; ++c) {
                    dst[outBase + static_cast<size_t>(c)] = static_cast<float>(acc[c] / area);
                }
            }
        }
    }
    return dst;
}

} // namespace

const std::vector<SkyWeatherPreset>& skyWeatherPresets() {
    static const std::vector<SkyWeatherPreset> kPresets = {
        {"Clear Sun", "clear", "rustig_koppie_puresky"},
        {"Misty Morning", "misty", "mud_road_puresky"},
        {"Overcast Rain", "rain", "overcast_soil_puresky"},
        {"Stormy Dusk", "storm", "qwantani_dusk_2_puresky"},
    };
    return kPresets;
}

static std::string lowerCopy(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

static const char* skyStemForKey(const std::string& raw) {
    const std::string key = lowerCopy(raw);
    // Mapped from the per-sky metadata cache (sun elevation, peak luminance and
    // horizon radiance): rustig_koppie = bright daytime blue sky (sun ~28 deg),
    // mud_road = dim hazy grey (peak < 1, no sun disc), overcast_soil = neutral
    // grey overcast, qwantani_dusk_2 = warm low dusk sun.
    if (key == "clear" || key == "clear sun" || key == "sunny") return "rustig_koppie_puresky";
    if (key == "misty" || key == "misty morning" || key == "morning") return "mud_road_puresky";
    if (key == "overcast" || key == "overcast rain" || key == "rain") return "overcast_soil_puresky";
    if (key == "storm" || key == "stormy dusk" || key == "stormy") return "qwantani_dusk_2_puresky";
    if (key == "snow" || key == "snowfall" || key == "winter") return "overcast_soil_puresky";
    if (key == "dusk") return "belfast_sunset_puresky";
    return nullptr;
}

std::string skyPathForPreset(const std::string& presetKeyOrLabel, const std::string& skyDir) {
    const char* stem = skyStemForKey(presetKeyOrLabel);
    if (stem == nullptr) {
        for (const SkyWeatherPreset& p : skyWeatherPresets()) {
            if (lowerCopy(p.label) == lowerCopy(presetKeyOrLabel) ||
                std::string(p.key) == lowerCopy(presetKeyOrLabel)) {
                stem = p.skyStem;
                break;
            }
        }
    }
    if (stem == nullptr) {
        return std::string();
    }
    std::error_code ec;
    const std::string prefix(stem);
    for (const auto& entry : std::filesystem::directory_iterator(skyDir, ec)) {
        if (ec || !entry.is_regular_file()) {
            continue;
        }
        const std::filesystem::path p = entry.path();
        std::string ext = lowerCopy(p.extension().string());
        if (ext != ".hdr" && ext != ".exr") {
            continue;
        }
        const std::string filename = p.filename().string();
        if (filename.rfind(prefix, 0) == 0) {
            // Prefer the converted .hdr twin when both exist.
            if (ext == ".exr") {
                std::filesystem::path twin = p;
                twin.replace_extension(".hdr");
                std::error_code twinEc;
                if (std::filesystem::exists(twin, twinEc)) {
                    return twin.generic_string();
                }
            }
            return p.generic_string();
        }
    }
    return std::string();
}

SkyMeta skyMetaForPath(const std::string& hdrPath) {
    std::lock_guard<std::mutex> lock(gSkyMetaMutex);
    SkyMeta meta;
    if (hdrPath.empty()) {
        return meta;
    }
    const std::string stem = stemOf(hdrPath);
    const std::string stamp = fileStamp(hdrPath);
    std::error_code ec;
    std::filesystem::create_directories(kCacheDir, ec);
    if (readMetaJson(metaJsonPath(stem), stamp, meta)) {
        return meta;
    }
    int width = 0;
    int height = 0;
    float* stbPixels = nullptr;
    std::vector<float> cooked;
    const float* pixels = nullptr;
    std::string decodeError;
    if (!openHdrPixels(hdrPath, stbPixels, cooked, pixels, width, height, decodeError)) {
        std::fprintf(stderr, "[sky] failed to decode %s: %s\n", hdrPath.c_str(), decodeError.c_str());
        return meta;
    }
    meta = analysePixels(pixels, width, height, hdrPath, stamp);
    if (stbPixels != nullptr) stbi_image_free(stbPixels);
    writeMetaJson(metaJsonPath(stem), meta);
    return meta;
}

SkyCpuData loadSkyCpu(const std::string& hdrPath, int maxWidth, int maxHeight) {
    SkyCpuData out;
    out.path = hdrPath;
    std::lock_guard<std::mutex> lock(gSkyMetaMutex);
    {
        std::FILE* probe = std::fopen(hdrPath.c_str(), "rb");
        if (probe == nullptr) {
            out.error = "missing sky file " + hdrPath;
            return out;
        }
        std::fclose(probe);
    }
    const std::string stem = stemOf(hdrPath);
    const std::string stamp = fileStamp(hdrPath);
    std::error_code ec;
    std::filesystem::create_directories(kCacheDir, ec);

    // Fast path: metadata + BC6H blocks already cached for this source stamp.
    if (readMetaJson(metaJsonPath(stem), stamp, out.meta)) {
        const std::string blockPath = blockCachePath(stem, maxWidth, maxHeight);
        std::ifstream in(blockPath, std::ios::binary);
        if (in) {
            char magic[8] = {};
            uint32_t version = 0;
            uint32_t width = 0;
            uint32_t height = 0;
            uint32_t stampLen = 0;
            in.read(magic, 8);
            in.read(reinterpret_cast<char*>(&version), sizeof(version));
            in.read(reinterpret_cast<char*>(&width), sizeof(width));
            in.read(reinterpret_cast<char*>(&height), sizeof(height));
            in.read(reinterpret_cast<char*>(&stampLen), sizeof(stampLen));
            if (in && std::memcmp(magic, "VSKYBC6H", 8) == 0 && version == kCacheVersion &&
                stampLen == stamp.size() && stampLen < 256u) {
                std::string cachedStamp(stampLen, '\0');
                in.read(cachedStamp.data(), static_cast<std::streamsize>(stampLen));
                const size_t blockBytes = static_cast<size_t>(width / 4u) *
                    static_cast<size_t>(height / 4u) * 16u;
                if (in && cachedStamp == stamp && width > 0 && height > 0 &&
                    (width % 4u) == 0 && (height % 4u) == 0 && blockBytes > 0) {
                    out.width = static_cast<int>(width);
                    out.height = static_cast<int>(height);
                    out.bc6hBlocks.resize(blockBytes);
                    in.read(reinterpret_cast<char*>(out.bc6hBlocks.data()),
                        static_cast<std::streamsize>(blockBytes));
                    if (in) {
                        out.ok = true;
                        std::printf("[sky] cache hit %s: %ux%u BC6H, sun az=%.3f el=%.3f "
                            "horizon=(%.2f,%.2f,%.2f)\n",
                            stem.c_str(), width, height, out.meta.sunAzimuth,
                            out.meta.sunElevation, out.meta.horizonColor.r,
                            out.meta.horizonColor.g, out.meta.horizonColor.b);
                        return out;
                    }
                }
            }
        }
    }

    // Slow path: decode once, downsample, analyse and block-compress.
    int width = 0;
    int height = 0;
    float* stbPixels = nullptr;
    std::vector<float> cooked;
    const float* pixels = nullptr;
    std::string decodeError;
    if (!openHdrPixels(hdrPath, stbPixels, cooked, pixels, width, height, decodeError)) {
        out.error = decodeError;
        return out;
    }
    const double scale = std::min({1.0, static_cast<double>(maxWidth) / width,
        static_cast<double>(maxHeight) / height});
    int targetW = std::max(4, (static_cast<int>(width * scale) / 4) * 4);
    int targetH = std::max(4, (static_cast<int>(height * scale) / 4) * 4);
    if (scale >= 1.0) {
        targetW = (width / 4) * 4;
        targetH = (height / 4) * 4;
    }
    std::vector<float> downsampled = downsampleEquirect(pixels, width, height, targetW, targetH);
    if (stbPixels != nullptr) stbi_image_free(stbPixels);

    out.width = targetW;
    out.height = targetH;
    out.meta = analysePixels(downsampled.data(), targetW, targetH, hdrPath, stamp);
    writeMetaJson(metaJsonPath(stem), out.meta);

    const int blocksX = targetW / 4;
    const int blocksY = targetH / 4;
    out.bc6hBlocks.resize(static_cast<size_t>(blocksX) * static_cast<size_t>(blocksY) * 16u);
    float block[16][3];
    for (int by = 0; by < blocksY; ++by) {
        for (int bx = 0; bx < blocksX; ++bx) {
            for (int y = 0; y < 4; ++y) {
                for (int x = 0; x < 4; ++x) {
                    const size_t px = (static_cast<size_t>(by * 4 + y) *
                        static_cast<size_t>(targetW) + static_cast<size_t>(bx * 4 + x)) * 4u;
                    block[y * 4 + x][0] = downsampled[px + 0];
                    block[y * 4 + x][1] = downsampled[px + 1];
                    block[y * 4 + x][2] = downsampled[px + 2];
                }
            }
            encodeBc6hBlock(block, &out.bc6hBlocks[(static_cast<size_t>(by) * blocksX +
                static_cast<size_t>(bx)) * 16u]);
        }
    }
    {
        const std::string blockPath = blockCachePath(stem, maxWidth, maxHeight);
        std::ofstream file(blockPath, std::ios::binary | std::ios::trunc);
        if (file) {
            file.write("VSKYBC6H", 8);
            file.write(reinterpret_cast<const char*>(&kCacheVersion), sizeof(kCacheVersion));
            const uint32_t w32 = static_cast<uint32_t>(targetW);
            const uint32_t h32 = static_cast<uint32_t>(targetH);
            const uint32_t stampLen = static_cast<uint32_t>(stamp.size());
            file.write(reinterpret_cast<const char*>(&w32), sizeof(w32));
            file.write(reinterpret_cast<const char*>(&h32), sizeof(h32));
            file.write(reinterpret_cast<const char*>(&stampLen), sizeof(stampLen));
            file.write(stamp.data(), static_cast<std::streamsize>(stamp.size()));
            file.write(reinterpret_cast<const char*>(out.bc6hBlocks.data()),
                static_cast<std::streamsize>(out.bc6hBlocks.size()));
        }
    }
    out.ok = true;
    std::printf("[sky] compressed %s -> %dx%d BC6H (%.2f MiB), sun az=%.3f el=%.3f "
        "color=(%.2f,%.2f,%.2f) peak=%.1f horizon=(%.2f,%.2f,%.2f)\n",
        stem.c_str(), targetW, targetH,
        static_cast<double>(out.bc6hBlocks.size()) / (1024.0 * 1024.0),
        out.meta.sunAzimuth, out.meta.sunElevation, out.meta.sunColor.r,
        out.meta.sunColor.g, out.meta.sunColor.b, out.meta.sunPeak,
        out.meta.horizonColor.r, out.meta.horizonColor.g, out.meta.horizonColor.b);
    return out;
}
