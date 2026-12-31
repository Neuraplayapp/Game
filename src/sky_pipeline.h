// Step 10 — HDRI sky registry, metadata extraction and BC6H compression.
//
// Every Poly Haven sky (.exr converted to .hdr by tools/exr_to_hdr_batch.py)
// is analysed once: peak-luminance sun direction/color, average horizon and
// zenith radiance are written to assets_cache/sky_meta/<stem>.meta.json, and
// the 4096x2048 equirect is block-compressed to BC6H (mode 11, one-region,
// 10-bit endpoints) and cached next to the metadata. Subsequent launches
// stream the cached blocks straight to the GPU (no decode, no re-encode).
#pragma once

#include <glm/glm.hpp>

#include <cstdint>
#include <string>
#include <vector>

struct SkyMeta {
    bool valid = false;
    float sunAzimuth = 0.948f;
    float sunElevation = 0.1381f;
    glm::vec3 sunDirection{0.8203f, 0.1376f, 0.5452f};
    glm::vec3 sunColor{1.0f, 0.697f, 0.2f};
    float sunPeak = 1.0f;
    glm::vec3 horizonColor{0.62f, 0.68f, 0.78f};
    glm::vec3 zenithColor{0.20f, 0.32f, 0.56f};
    float horizonLuminance = 0.45f;
    float avgLuminance = 0.40f;
    std::string sourcePath;
    std::string sourceStamp;
};

// CPU-side payload for one HDRI sky slot (already BC6H-compressed).
struct SkyCpuData {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> bc6hBlocks; // (w/4)*(h/4)*16 bytes, VK_FORMAT_BC6H_UFLOAT_BLOCK
    SkyMeta meta;
    std::string path;
    bool ok = false;
    std::string error;
};

// Weather preset <-> sky binding. `label` is the UI name, `key` the legacy
// preset key used by applyWeatherPreset(), `skyStem` the puresky HDRI prefix.
struct SkyWeatherPreset {
    const char* label;
    const char* key;
    const char* skyStem;
};

const std::vector<SkyWeatherPreset>& skyWeatherPresets();

// Resolve a preset key or label ("Clear Sun", "clear", "misty", ...) to the
// sky file path found in `skyDir` (returns empty when no mapping exists).
std::string skyPathForPreset(const std::string& presetKeyOrLabel,
    const std::string& skyDir = "assets_src/skies");

// Metadata only: reads the JSON cache, or decodes the HDR once to analyse it.
// Never writes the BC6H block cache.
SkyMeta skyMetaForPath(const std::string& hdrPath);

// Full pipeline (thread-safe, no GPU work): decode HDR, downsample to
// maxWidth x maxHeight, compress to BC6H blocks + extract metadata, all disk
// cached under assets_cache/sky_meta/.
SkyCpuData loadSkyCpu(const std::string& hdrPath, int maxWidth = 4096, int maxHeight = 2048);

// BC6H helpers (exposed for self-test / tools).
void encodeBc6hBlock(const float rgb[16][3], uint8_t outBlock[16]);
void decodeBc6hBlock(const uint8_t inBlock[16], float outRgb[16][3]);
bool runBc6hEncoderSelfTest(std::string* report = nullptr);
