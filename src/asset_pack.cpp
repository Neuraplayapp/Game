#include "asset_pack.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>

#include <stb_image.h>

namespace assetpack {
namespace {

constexpr uint8_t kKey[32] = {
    0x7a, 0x3f, 0x1c, 0x9e, 0x5b, 0x2d, 0x86, 0x40,
    0xa1, 0xf0, 0xc3, 0xe7, 0xb9, 0xd2, 0x54, 0x6f,
    0x8c, 0x1e, 0x0a, 0x4b, 0x6d, 0x9f, 0x2c, 0x3e,
    0x5a, 0x7b, 0x8c, 0x9d, 0x0e, 0x1f, 0x24, 0x36};

constexpr uint8_t kMagic[8] = {'V', 'K', 'A', 'S', 'S', 'E', 'T', '1'};
constexpr size_t kHeaderSize = 80;
constexpr uint32_t kVersion = 1;
constexpr uint32_t kMaxPlainSize = 512u * 1024u * 1024u;
constexpr uint32_t kMaxImageDim = 16384u;

constexpr uint32_t kRoundConstants[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u,
    0xab1c5ed5u, 0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu,
    0x9bdc06a7u, 0xc19bf174u, 0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu,
    0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau, 0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
    0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u, 0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu,
    0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u, 0xa2bfe8a1u, 0xa81a664bu,
    0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u, 0x19a4c116u,
    0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u,
    0xc67178f2u};

inline uint32_t rotr(uint32_t x, uint32_t n) { return (x >> n) | (x << (32u - n)); }

struct Sha256 {
    uint32_t state[8] = {0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
                         0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};
    uint8_t block[64] = {};
    uint64_t bits = 0;
    size_t used = 0;

    void compress(const uint8_t* p) {
        uint32_t w[64];
        for (int i = 0; i < 16; ++i) {
            w[i] = (static_cast<uint32_t>(p[i * 4]) << 24u) |
                   (static_cast<uint32_t>(p[i * 4 + 1]) << 16u) |
                   (static_cast<uint32_t>(p[i * 4 + 2]) << 8u) |
                   static_cast<uint32_t>(p[i * 4 + 3]);
        }
        for (int i = 16; i < 64; ++i) {
            const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = state[0], b = state[1], c = state[2], d = state[3];
        uint32_t e = state[4], f = state[5], g = state[6], h = state[7];
        for (int i = 0; i < 64; ++i) {
            const uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            const uint32_t ch = (e & f) ^ (~e & g);
            const uint32_t t1 = h + S1 + ch + kRoundConstants[i] + w[i];
            const uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const uint32_t t2 = S0 + maj;
            h = g; g = f; f = e; e = d + t1;
            d = c; c = b; b = a; a = t1 + t2;
        }
        state[0] += a; state[1] += b; state[2] += c; state[3] += d;
        state[4] += e; state[5] += f; state[6] += g; state[7] += h;
    }

    void update(const uint8_t* data, size_t len) {
        bits += static_cast<uint64_t>(len) * 8u;
        while (len > 0) {
            const size_t take = std::min<size_t>(len, 64u - used);
            std::memcpy(block + used, data, take);
            used += take;
            data += take;
            len -= take;
            if (used == 64u) {
                compress(block);
                used = 0;
            }
        }
    }

    void finish(uint8_t out[32]) {
        const uint64_t totalBits = bits;
        const uint8_t pad = 0x80u;
        update(&pad, 1);
        const uint8_t zero = 0;
        while (used != 56u) update(&zero, 1);
        uint8_t lenBytes[8];
        for (int i = 0; i < 8; ++i) {
            lenBytes[7 - i] = static_cast<uint8_t>((totalBits >> (i * 8)) & 0xffu);
        }
        update(lenBytes, 8);
        for (int i = 0; i < 8; ++i) {
            out[i * 4] = static_cast<uint8_t>(state[i] >> 24u);
            out[i * 4 + 1] = static_cast<uint8_t>(state[i] >> 16u);
            out[i * 4 + 2] = static_cast<uint8_t>(state[i] >> 8u);
            out[i * 4 + 3] = static_cast<uint8_t>(state[i]);
        }
    }
};

void hmacSha256(const uint8_t* data, size_t len, uint8_t out[32]) {
    uint8_t ipad[64];
    uint8_t opad[64];
    for (int i = 0; i < 64; ++i) {
        const uint8_t k = i < 32 ? kKey[i] : 0u;
        ipad[i] = static_cast<uint8_t>(k ^ 0x36u);
        opad[i] = static_cast<uint8_t>(k ^ 0x5cu);
    }
    Sha256 inner;
    inner.update(ipad, 64);
    inner.update(data, len);
    uint8_t innerDigest[32];
    inner.finish(innerDigest);
    Sha256 outer;
    outer.update(opad, 64);
    outer.update(innerDigest, 32);
    outer.finish(out);
}

void hmacSha256Two(const uint8_t* a, size_t alen, const uint8_t* b, size_t blen, uint8_t out[32]) {
    uint8_t ipad[64];
    uint8_t opad[64];
    for (int i = 0; i < 64; ++i) {
        const uint8_t k = i < 32 ? kKey[i] : 0u;
        ipad[i] = static_cast<uint8_t>(k ^ 0x36u);
        opad[i] = static_cast<uint8_t>(k ^ 0x5cu);
    }
    Sha256 inner;
    inner.update(ipad, 64);
    inner.update(a, alen);
    inner.update(b, blen);
    uint8_t innerDigest[32];
    inner.finish(innerDigest);
    Sha256 outer;
    outer.update(opad, 64);
    outer.update(innerDigest, 32);
    outer.finish(out);
}

uint32_t readU32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8u) |
           (static_cast<uint32_t>(p[2]) << 16u) | (static_cast<uint32_t>(p[3]) << 24u);
}

void xorKeystream(const uint8_t* nonce, const uint8_t* in, uint8_t* out, size_t size) {
    uint8_t msg[20];
    std::memcpy(msg, nonce, 16);
    size_t offset = 0;
    uint32_t counter = 0;
    while (offset < size) {
        msg[16] = static_cast<uint8_t>(counter & 0xffu);
        msg[17] = static_cast<uint8_t>((counter >> 8u) & 0xffu);
        msg[18] = static_cast<uint8_t>((counter >> 16u) & 0xffu);
        msg[19] = static_cast<uint8_t>((counter >> 24u) & 0xffu);
        uint8_t stream[32];
        hmacSha256(msg, sizeof(msg), stream);
        const size_t take = std::min<size_t>(32u, size - offset);
        for (size_t i = 0; i < take; ++i) out[offset + i] = static_cast<uint8_t>(in[offset + i] ^ stream[i]);
        offset += take;
        ++counter;
    }
}

} // namespace

bool isAssetPackFile(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    char magic[8] = {};
    in.read(magic, 8);
    return in.gcount() == 8 && std::memcmp(magic, kMagic, 8) == 0;
}

bool readPayload(const std::string& path, PackType& type, uint32_t& width, uint32_t& height,
                 std::vector<uint8_t>& payload, std::string& error) {
    payload.clear();
    error.clear();
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        error = "cannot open asset pack " + path;
        return false;
    }
    in.seekg(0, std::ios::end);
    const std::streamoff end = in.tellg();
    if (end < static_cast<std::streamoff>(kHeaderSize)) {
        error = "asset pack too small: " + path;
        return false;
    }
    const uint64_t fileSize = static_cast<uint64_t>(end);
    // Read and validate the fixed header before touching the payload, so a
    // crafted file cannot force a large allocation or be partially parsed.
    in.seekg(0);
    uint8_t header[kHeaderSize] = {};
    if (!in.read(reinterpret_cast<char*>(header), kHeaderSize) ||
        in.gcount() != static_cast<std::streamsize>(kHeaderSize)) {
        error = "cannot read asset pack header " + path;
        return false;
    }
    if (std::memcmp(header, kMagic, 8) != 0) {
        error = "bad asset pack magic: " + path;
        return false;
    }
    const uint32_t version = readU32(header + 8);
    const uint32_t rawType = readU32(header + 12);
    const uint32_t packWidth = readU32(header + 16);
    const uint32_t packHeight = readU32(header + 20);
    const uint32_t plainSize = readU32(header + 24);
    const uint32_t payloadSize = readU32(header + 28);
    if (version != kVersion) {
        error = "unsupported asset pack version " + std::to_string(version);
        return false;
    }
    if (rawType > static_cast<uint32_t>(PackType::Blob)) {
        error = "unknown asset pack type";
        return false;
    }
    if (plainSize != payloadSize) {
        error = "asset pack plaintext/payload size mismatch";
        return false;
    }
    if (plainSize > kMaxPlainSize) {
        error = "asset pack plaintext size out of range";
        return false;
    }
    if (static_cast<uint64_t>(kHeaderSize) + static_cast<uint64_t>(payloadSize) != fileSize) {
        error = "asset pack size mismatch (truncated or extended)";
        return false;
    }
    if (rawType == static_cast<uint32_t>(PackType::Image) &&
        (packWidth == 0u || packHeight == 0u || packWidth > kMaxImageDim ||
            packHeight > kMaxImageDim)) {
        error = "asset pack image dimensions out of range";
        return false;
    }
    if (rawType == static_cast<uint32_t>(PackType::Hdr) &&
        ((packWidth != 0u && packWidth > kMaxImageDim) ||
            (packHeight != 0u && packHeight > kMaxImageDim))) {
        error = "asset pack HDR dimensions out of range";
        return false;
    }
    payload.resize(plainSize);
    if (payloadSize > 0u) {
        if (!in.read(reinterpret_cast<char*>(payload.data()),
                static_cast<std::streamsize>(payloadSize)) ||
            in.gcount() != static_cast<std::streamsize>(payloadSize)) {
            payload.clear();
            error = "cannot read asset pack payload " + path;
            return false;
        }
    }
    const uint8_t* nonce = header + 32;
    const uint8_t* storedMac = header + 48;
    uint8_t expectedMac[32];
    uint8_t headerAndNonce[48];
    std::memcpy(headerAndNonce, header, 48);
    hmacSha256Two(headerAndNonce, 48, payload.data(), payloadSize, expectedMac);
    uint8_t diff = 0;
    for (int i = 0; i < 32; ++i) diff |= static_cast<uint8_t>(storedMac[i] ^ expectedMac[i]);
    if (diff != 0) {
        payload.clear();
        error = "asset pack tamper check failed: " + path;
        return false;
    }
    xorKeystream(nonce, payload.data(), payload.data(), plainSize);
    width = packWidth;
    height = packHeight;
    type = static_cast<PackType>(rawType);
    return true;
}

bool decodeImageRgba(const std::string& path, std::vector<uint8_t>& outRgba, int& width, int& height,
                     std::string& error) {
    PackType type = PackType::Blob;
    uint32_t packW = 0, packH = 0;
    std::vector<uint8_t> encoded;
    if (!readPayload(path, type, packW, packH, encoded, error)) return false;
    if (type != PackType::Image) {
        error = "asset pack is not an image: " + path;
        return false;
    }
    int channels = 0;
    stbi_uc* pixels = stbi_load_from_memory(encoded.data(), static_cast<int>(encoded.size()), &width,
        &height, &channels, 4);
    if (pixels == nullptr || width <= 0 || height <= 0) {
        error = std::string("cooked image decode failed: ") +
            (stbi_failure_reason() ? stbi_failure_reason() : "unknown");
        if (pixels != nullptr) stbi_image_free(pixels);
        return false;
    }
    outRgba.assign(pixels, pixels + static_cast<size_t>(width) * static_cast<size_t>(height) * 4u);
    stbi_image_free(pixels);
    return true;
}

bool decodeHdrFloat(const std::string& path, std::vector<float>& outRgba, int& width, int& height,
                    std::string& error) {
    PackType type = PackType::Blob;
    uint32_t packW = 0, packH = 0;
    std::vector<uint8_t> encoded;
    if (!readPayload(path, type, packW, packH, encoded, error)) return false;
    if (type != PackType::Hdr) {
        error = "asset pack is not an HDR image: " + path;
        return false;
    }
    int channels = 0;
    float* pixels = stbi_loadf_from_memory(encoded.data(), static_cast<int>(encoded.size()), &width,
        &height, &channels, 4);
    if (pixels == nullptr || width <= 0 || height <= 0) {
        error = std::string("cooked HDR decode failed: ") +
            (stbi_failure_reason() ? stbi_failure_reason() : "unknown");
        if (pixels != nullptr) stbi_image_free(pixels);
        return false;
    }
    outRgba.assign(pixels, pixels + static_cast<size_t>(width) * static_cast<size_t>(height) * 4u);
    stbi_image_free(pixels);
    return true;
}

} // namespace assetpack
