#pragma once

#include <cstdint>
#include <string>
#include <vector>

// Cooked, encrypted, tamper-checked runtime asset containers (.vkasset).
// Format: 80-byte header (magic, version, type, dims, sizes, nonce, HMAC-SHA256)
// followed by an XOR-keystream payload. HMAC covers header fields, nonce and
// ciphertext, so any modification makes the asset fail to load.
namespace assetpack {

enum class PackType : uint32_t {
    Image = 0, // encoded image bytes (jpg/png) decoded through stb_image
    Hdr = 1,   // Radiance HDR bytes decoded through stb_image
    Blob = 2,  // opaque cooked bytes (for example a packed glTF container)
};

bool isAssetPackFile(const std::string& path);

// Verifies the tamper digest and decrypts the payload. On failure returns false
// and fills error; payload is cleared.
bool readPayload(const std::string& path, PackType& type, uint32_t& width, uint32_t& height,
                 std::vector<uint8_t>& payload, std::string& error);

// Decodes an Image pack to RGBA8 pixels (height rows, width * 4 bytes per row).
bool decodeImageRgba(const std::string& path, std::vector<uint8_t>& outRgba, int& width, int& height,
                     std::string& error);

// Decodes an Hdr pack to RGBA float pixels.
bool decodeHdrFloat(const std::string& path, std::vector<float>& outRgba, int& width, int& height,
                    std::string& error);

} // namespace assetpack
