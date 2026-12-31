#include "bc_compress.h"

#include <vulkan/vulkan.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <thread>

namespace {

constexpr uint32_t kCacheVersion = 1u;
const uint8_t kCacheMagic[4] = {'V', 'K', 'B', 'C'};

// BC7 4-bit interpolation weights on a 0..64 scale (mode 6).
const int kWeights4[16] = {0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64};

inline int quant7(int v8, int pbit) {
    int q = (v8 - pbit + 1) >> 1;
    if (q < 0) q = 0;
    if (q > 127) q = 127;
    return q;
}

struct CacheHeader {
    char magic[4];
    uint32_t version;
    uint32_t kind;
    uint32_t width;
    uint32_t height;
    uint32_t mipCount;
    uint32_t reserved;
    uint64_t dataSize;
};

inline uint32_t mipDim(uint32_t v) {
    const uint32_t h = v >> 1;
    const uint32_t r = h & ~3u;
    return std::max(4u, r);
}

void downsampleLevel(const uint8_t* src, uint32_t sw, uint32_t sh,
                     uint8_t* dst, uint32_t dw, uint32_t dh) {
    for (uint32_t y = 0; y < dh; ++y) {
        const uint32_t y0 = static_cast<uint32_t>(static_cast<uint64_t>(y) * sh / dh);
        const uint32_t y1 = std::min(sh, std::max(y0 + 1, static_cast<uint32_t>(
            (static_cast<uint64_t>(y + 1) * sh + dh - 1) / dh)));
        for (uint32_t x = 0; x < dw; ++x) {
            const uint32_t x0 = static_cast<uint32_t>(static_cast<uint64_t>(x) * sw / dw);
            const uint32_t x1 = std::min(sw, std::max(x0 + 1, static_cast<uint32_t>(
                (static_cast<uint64_t>(x + 1) * sw + dw - 1) / dw)));
            uint32_t sum[4] = {0u, 0u, 0u, 0u};
            uint32_t n = 0u;
            for (uint32_t yy = y0; yy < y1; ++yy) {
                for (uint32_t xx = x0; xx < x1; ++xx) {
                    const uint8_t* p = src + (static_cast<size_t>(yy) * sw + xx) * 4u;
                    sum[0] += p[0];
                    sum[1] += p[1];
                    sum[2] += p[2];
                    sum[3] += p[3];
                    ++n;
                }
            }
            if (n == 0u) n = 1u;
            uint8_t* q = dst + (static_cast<size_t>(y) * dw + x) * 4u;
            q[0] = static_cast<uint8_t>(sum[0] / n);
            q[1] = static_cast<uint8_t>(sum[1] / n);
            q[2] = static_cast<uint8_t>(sum[2] / n);
            q[3] = static_cast<uint8_t>(sum[3] / n);
        }
    }
}

uint64_t fnv1a64(const uint8_t* data, size_t size, uint64_t seed = 1469598103934665603ull) {
    uint64_t h = seed;
    for (size_t i = 0; i < size; ++i) {
        h ^= static_cast<uint64_t>(data[i]);
        h *= 1099511628211ull;
    }
    return h;
}

void encodeBlocks(const uint8_t* rgba, uint32_t w, uint32_t h, BcTextureKind kind,
                  uint32_t blockRowStart, uint32_t blockRowEnd, uint8_t* out) {
    const uint32_t blocksWide = w / 4u;
    const size_t blockBytes = bcBytesPerBlock(kind);
    for (uint32_t by = blockRowStart; by < blockRowEnd; ++by) {
        for (uint32_t bx = 0; bx < blocksWide; ++bx) {
            uint8_t block[64];
            uint8_t rCh[16];
            uint8_t gCh[16];
            for (int y = 0; y < 4; ++y) {
                for (int x = 0; x < 4; ++x) {
                    const uint32_t sx = bx * 4u + static_cast<uint32_t>(x);
                    const uint32_t sy = by * 4u + static_cast<uint32_t>(y);
                    const uint8_t* p = rgba + (static_cast<size_t>(sy) * w + sx) * 4u;
                    const int idx = y * 4 + x;
                    block[idx * 4 + 0] = p[0];
                    block[idx * 4 + 1] = p[1];
                    block[idx * 4 + 2] = p[2];
                    block[idx * 4 + 3] = p[3];
                    rCh[idx] = p[0];
                    gCh[idx] = p[1];
                }
            }
            uint8_t* dst = out + (static_cast<size_t>(by) * blocksWide + bx) * blockBytes;
            if (kind == BcTextureKind::ColorSrgb || kind == BcTextureKind::ColorLinear) {
                bcEncodeBc7Block(block, dst);
            } else if (kind == BcTextureKind::NormalBc5) {
                bcEncodeBc5Block(rCh, gCh, dst);
            } else {
                bcEncodeBc4Block(rCh, dst);
            }
        }
    }
}

std::string cacheDirectory() {
    return "assets_cache/textures";
}

std::string cacheFilePath(uint64_t hash, BcTextureKind kind, uint32_t w, uint32_t h) {
    char name[160];
    std::snprintf(name, sizeof(name), "%016llx_k%u_%ux%u.vkcache",
        static_cast<unsigned long long>(hash), static_cast<unsigned>(kind), w, h);
    return cacheDirectory() + "/" + name;
}

bool readCache(const std::string& path, BcTextureKind kind, uint32_t w, uint32_t h,
               BcEncodedTexture& out) {
    std::ifstream file(path, std::ios::binary);
    if (!file) return false;
    CacheHeader hdr{};
    file.read(reinterpret_cast<char*>(&hdr), sizeof(hdr));
    if (!file || std::memcmp(hdr.magic, kCacheMagic, 4) != 0 || hdr.version != kCacheVersion ||
        hdr.kind != static_cast<uint32_t>(kind) || hdr.width != w || hdr.height != h ||
        hdr.mipCount == 0u || hdr.mipCount > 16u) {
        return false;
    }
    std::vector<uint8_t> blob(static_cast<size_t>(hdr.dataSize));
    file.read(reinterpret_cast<char*>(blob.data()), static_cast<std::streamsize>(blob.size()));
    if (!file) return false;
    // Reconstruct per-mip slices from the deterministic mip dimensions.
    out.mipData.clear();
    out.kind = kind;
    out.width = w;
    out.height = h;
    out.mipCount = hdr.mipCount;
    const size_t blockBytes = bcBytesPerBlock(kind);
    size_t offset = 0;
    uint32_t mw = w;
    uint32_t mh = h;
    for (uint32_t level = 0; level < hdr.mipCount; ++level) {
        const size_t levelBytes = static_cast<size_t>(mw / 4u) * (mh / 4u) * blockBytes;
        if (offset + levelBytes > blob.size()) return false;
        out.mipData.emplace_back(blob.begin() + static_cast<std::ptrdiff_t>(offset),
            blob.begin() + static_cast<std::ptrdiff_t>(offset + levelBytes));
        offset += levelBytes;
        if (level + 1u < hdr.mipCount) {
            mw = mipDim(mw);
            mh = mipDim(mh);
        }
    }
    out.fromCache = true;
    return true;
}

bool writeCache(const std::string& path, BcTextureKind kind, uint32_t w, uint32_t h,
                uint32_t mipCount, const std::vector<std::vector<uint8_t>>& mips) {
    std::error_code ec;
    std::filesystem::create_directories(cacheDirectory(), ec);
    std::vector<uint8_t> blob;
    for (const auto& m : mips) blob.insert(blob.end(), m.begin(), m.end());
    CacheHeader hdr{};
    std::memcpy(hdr.magic, kCacheMagic, 4);
    hdr.version = kCacheVersion;
    hdr.kind = static_cast<uint32_t>(kind);
    hdr.width = w;
    hdr.height = h;
    hdr.mipCount = mipCount;
    hdr.reserved = 0u;
    hdr.dataSize = static_cast<uint64_t>(blob.size());
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file) return false;
    file.write(reinterpret_cast<const char*>(&hdr), sizeof(hdr));
    file.write(reinterpret_cast<const char*>(blob.data()), static_cast<std::streamsize>(blob.size()));
    return static_cast<bool>(file);
}

} // namespace

uint32_t bcVkFormatForKind(BcTextureKind kind) {
    switch (kind) {
        case BcTextureKind::ColorSrgb: return static_cast<uint32_t>(VK_FORMAT_BC7_SRGB_BLOCK);
        case BcTextureKind::ColorLinear: return static_cast<uint32_t>(VK_FORMAT_BC7_UNORM_BLOCK);
        case BcTextureKind::NormalBc5: return static_cast<uint32_t>(VK_FORMAT_BC5_UNORM_BLOCK);
        case BcTextureKind::DataBc4: return static_cast<uint32_t>(VK_FORMAT_BC4_UNORM_BLOCK);
    }
    return 0u;
}

uint32_t bcBytesPerBlock(BcTextureKind kind) {
    switch (kind) {
        case BcTextureKind::ColorSrgb:
        case BcTextureKind::ColorLinear:
        case BcTextureKind::NormalBc5:
            return 16u;
        case BcTextureKind::DataBc4:
            return 8u;
    }
    return 16u;
}

void bcEncodeBc7Block(const uint8_t px[64], uint8_t out[16]) {
    int mn[4] = {255, 255, 255, 255};
    int mx[4] = {0, 0, 0, 0};
    for (int i = 0; i < 16; ++i) {
        for (int c = 0; c < 4; ++c) {
            const int v = px[i * 4 + c];
            if (v < mn[c]) mn[c] = v;
            if (v > mx[c]) mx[c] = v;
        }
    }
    int bestErr = 0x7fffffff;
    uint8_t best[16] = {0};
    for (int pbit = 0; pbit < 2; ++pbit) {
        int e0[4], e1[4], v0[4], v1[4];
        for (int c = 0; c < 4; ++c) {
            e0[c] = quant7(mn[c], pbit);
            e1[c] = quant7(mx[c], pbit);
            v0[c] = (e0[c] << 1) | pbit;
            v1[c] = (e1[c] << 1) | pbit;
        }
        int pal[16][4];
        for (int k = 0; k < 16; ++k) {
            const int w = kWeights4[k];
            for (int c = 0; c < 4; ++c) {
                pal[k][c] = ((64 - w) * v0[c] + w * v1[c] + 32) >> 6;
            }
        }
        int idx[16] = {0};
        int err = 0;
        bool aborted = false;
        for (int i = 0; i < 16; ++i) {
            const int limit = (i == 0) ? 8 : 16;
            int bi = 0;
            int be = 0x7fffffff;
            const int r = px[i * 4 + 0], g = px[i * 4 + 1], b = px[i * 4 + 2], a = px[i * 4 + 3];
            for (int k = 0; k < limit; ++k) {
                const int dr = pal[k][0] - r;
                const int dg = pal[k][1] - g;
                const int db = pal[k][2] - b;
                const int da = pal[k][3] - a;
                const int e = dr * dr + dg * dg + db * db + da * da;
                if (e < be) {
                    be = e;
                    bi = k;
                }
            }
            idx[i] = bi;
            err += be;
            if (err >= bestErr) {
                aborted = true;
                break;
            }
        }
        if (aborted) continue;
        bool swapped = false;
        if (idx[0] >= 8) {
            for (int i = 0; i < 16; ++i) idx[i] = 15 - idx[i];
            swapped = true;
        }
        uint8_t blk[16] = {0};
        blk[0] |= 0x40u; // mode 6: bits 0..6 = 0000001
        int bitPos = 7;
        auto putBits = [&](uint32_t val, int nbits) {
            for (int b = 0; b < nbits; ++b) {
                if ((val >> b) & 1u) blk[bitPos >> 3] |= static_cast<uint8_t>(1u << (bitPos & 7));
                ++bitPos;
            }
        };
        int a0[4], a1[4];
        for (int c = 0; c < 4; ++c) {
            a0[c] = swapped ? e1[c] : e0[c];
            a1[c] = swapped ? e0[c] : e1[c];
        }
        putBits(static_cast<uint32_t>(a0[0]), 7);
        putBits(static_cast<uint32_t>(a1[0]), 7);
        putBits(static_cast<uint32_t>(a0[1]), 7);
        putBits(static_cast<uint32_t>(a1[1]), 7);
        putBits(static_cast<uint32_t>(a0[2]), 7);
        putBits(static_cast<uint32_t>(a1[2]), 7);
        putBits(static_cast<uint32_t>(a0[3]), 7);
        putBits(static_cast<uint32_t>(a1[3]), 7);
        putBits(static_cast<uint32_t>(pbit), 1);
        putBits(static_cast<uint32_t>(pbit), 1);
        putBits(static_cast<uint32_t>(idx[0] & 7), 3);
        for (int i = 1; i < 16; ++i) putBits(static_cast<uint32_t>(idx[i]), 4);
        bestErr = err;
        std::memcpy(best, blk, 16);
    }
    std::memcpy(out, best, 16);
}

void bcEncodeBc4Block(const uint8_t channel[16], uint8_t out[8]) {
    int mx = 0;
    int mn = 255;
    for (int i = 0; i < 16; ++i) {
        if (channel[i] > mx) mx = channel[i];
        if (channel[i] < mn) mn = channel[i];
    }
    const int r0 = mx;
    const int r1 = mn;
    out[0] = static_cast<uint8_t>(r0);
    out[1] = static_cast<uint8_t>(r1);
    if (r0 == r1) {
        for (int i = 2; i < 8; ++i) out[i] = 0;
        return;
    }
    // 8-value palette (r0 > r1 mode).
    int pal[8];
    pal[0] = r0;
    pal[1] = r1;
    for (int i = 2; i < 8; ++i) {
        pal[i] = ((8 - i) * r0 + (i - 1) * r1 + 3) / 7;
    }
    uint64_t bits = 0;
    for (int i = 0; i < 16; ++i) {
        int best = 0;
        int be = 0x7fffffff;
        for (int k = 0; k < 8; ++k) {
            const int d = static_cast<int>(channel[i]) - pal[k];
            const int e = d * d;
            if (e < be) {
                be = e;
                best = k;
            }
        }
        bits |= static_cast<uint64_t>(best & 7) << (3 * i);
    }
    for (int i = 0; i < 6; ++i) {
        out[2 + i] = static_cast<uint8_t>((bits >> (8 * i)) & 0xFFu);
    }
}

void bcEncodeBc5Block(const uint8_t r[16], const uint8_t g[16], uint8_t out[16]) {
    bcEncodeBc4Block(r, out);
    bcEncodeBc4Block(g, out + 8);
}

bool bcEncodeTexture(const uint8_t* rgba, uint32_t width, uint32_t height,
                     BcTextureKind kind, BcEncodedTexture& out) {
    if (rgba == nullptr || width < 4u || height < 4u) return false;
    // Pad to multiple of 4 so block encoding covers the whole image.
    const uint32_t pw = (width + 3u) & ~3u;
    const uint32_t ph = (height + 3u) & ~3u;
    std::vector<uint8_t> padded(static_cast<size_t>(pw) * ph * 4u, 0u);
    for (uint32_t y = 0; y < ph; ++y) {
        const uint32_t sy = std::min(y, height - 1u);
        const uint8_t* srcRow = rgba + static_cast<size_t>(sy) * width * 4u;
        uint8_t* dstRow = padded.data() + static_cast<size_t>(y) * pw * 4u;
        std::memcpy(dstRow, srcRow, static_cast<size_t>(width) * 4u);
        if (pw > width) {
            const uint8_t* lastPixel = srcRow + static_cast<size_t>(width - 1u) * 4u;
            for (uint32_t x = width; x < pw; ++x) {
                std::memcpy(dstRow + static_cast<size_t>(x) * 4u, lastPixel, 4u);
            }
        }
    }
    uint64_t hash = fnv1a64(padded.data(), padded.size());
    hash = fnv1a64(reinterpret_cast<const uint8_t*>(&pw), sizeof(pw), hash);
    hash = fnv1a64(reinterpret_cast<const uint8_t*>(&ph), sizeof(ph), hash);
    const uint32_t kindBits = static_cast<uint32_t>(kind);
    hash = fnv1a64(reinterpret_cast<const uint8_t*>(&kindBits), sizeof(kindBits), hash);
    out = BcEncodedTexture{};
    out.sourceHash = hash;
    out.width = pw;
    out.height = ph;

    const std::string cachePath = cacheFilePath(hash, kind, pw, ph);
    if (readCache(cachePath, kind, pw, ph, out)) {
        return true;
    }

    // Build CPU RGBA mip chain down to 4x4.
    out.kind = kind;
    out.fromCache = false;
    out.mipData.clear();
    std::vector<uint8_t> level = std::move(padded);
    uint32_t mw = pw;
    uint32_t mh = ph;
    uint32_t levelIndex = 0;
    const unsigned hw = std::thread::hardware_concurrency();
    const uint32_t threadCount = std::max(1u, std::min(8u, hw == 0u ? 4u : hw));
    for (;;) {
        const uint32_t blocksWide = mw / 4u;
        const uint32_t blocksHigh = mh / 4u;
        const size_t blockBytes = bcBytesPerBlock(kind);
        std::vector<uint8_t> encoded(static_cast<size_t>(blocksWide) * blocksHigh * blockBytes);
        if (blocksHigh >= 8u && threadCount > 1u) {
            std::vector<std::thread> threads;
            const uint32_t chunk = (blocksHigh + threadCount - 1u) / threadCount;
            for (uint32_t t = 0; t < threadCount; ++t) {
                const uint32_t y0 = t * chunk;
                if (y0 >= blocksHigh) break;
                const uint32_t y1 = std::min(blocksHigh, y0 + chunk);
                threads.emplace_back([&, y0, y1]() {
                    encodeBlocks(level.data(), mw, mh, kind, y0, y1, encoded.data());
                });
            }
            for (std::thread& th : threads) th.join();
        } else {
            encodeBlocks(level.data(), mw, mh, kind, 0u, blocksHigh, encoded.data());
        }
        out.mipData.push_back(std::move(encoded));
        ++levelIndex;
        if (mw == 4u && mh == 4u) break;
        const uint32_t nw = mipDim(mw);
        const uint32_t nh = mipDim(mh);
        if (nw == mw && nh == mh) break;
        std::vector<uint8_t> next(static_cast<size_t>(nw) * nh * 4u);
        downsampleLevel(level.data(), mw, mh, next.data(), nw, nh);
        level.swap(next);
        mw = nw;
        mh = nh;
    }
    out.mipCount = levelIndex;
    writeCache(cachePath, kind, pw, ph, out.mipCount, out.mipData);
    return true;
}
