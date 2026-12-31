#pragma once

#include <cstdint>
#include <string>
#include <vector>

// GPU block compression for every uploaded texture:
//   ColorSrgb / ColorLinear -> BC7 (mode 6 RGBA, 4x smaller than RGBA8)
//   NormalBc5               -> BC5 (two-channel RG, Z reconstructed in shader)
//   DataBc4                 -> BC4 (single-channel grayscale in R, 8x smaller)
// Encoded mip chains are cached on disk under assets_cache/textures keyed by
// content hash + kind + dimensions so later launches skip the encoder.
enum class BcTextureKind : uint32_t {
    ColorSrgb = 0,
    ColorLinear = 1,
    NormalBc5 = 2,
    DataBc4 = 3,
};

struct BcEncodedTexture {
    BcTextureKind kind = BcTextureKind::ColorSrgb;
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t mipCount = 0;
    uint64_t sourceHash = 0;
    bool fromCache = false;
    std::vector<std::vector<uint8_t>> mipData;
};

// VkFormat values for the BC kinds (kept numeric so this header stays free of
// Vulkan includes for the CPU-side tools).
uint32_t bcVkFormatForKind(BcTextureKind kind);
uint32_t bcBytesPerBlock(BcTextureKind kind);

// Returns false when the image is too small for 4x4 blocks (caller falls back
// to uncompressed RGBA8). Width/height are padded up to a multiple of 4.
bool bcEncodeTexture(const uint8_t* rgba, uint32_t width, uint32_t height,
                     BcTextureKind kind, BcEncodedTexture& out);

// Compresses a single 4x4 RGBA block (test/utility entry points).
void bcEncodeBc7Block(const uint8_t blockRgba[64], uint8_t out[16]);
void bcEncodeBc4Block(const uint8_t channel[16], uint8_t out[8]);
void bcEncodeBc5Block(const uint8_t r[16], const uint8_t g[16], uint8_t out[16]);
