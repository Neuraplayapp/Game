// E12 follow-up: IESNA LM-63 photometric web profiles for local lights.
// Headlessly testable (no renderer or SDL dependencies): parse, resample to a
// fixed grid shared with shaders/ies_lookup.glsl, pack for the GPU buffer.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace ies {

constexpr int kMaxProfiles = 8;
constexpr int kVerticalSamples = 16;
constexpr int kHorizontalSamples = 8;
constexpr int kTableFloats = kVerticalSamples * kHorizontalSamples;

struct Profile {
    std::string name;
    // Angular coverage of the table. vMaxRad is measured from the luminaire's
    // down axis (vertical angle 0 = nadir, pi = zenith); the horizontal table
    // spans -hMaxRad..+hMaxRad around the reference azimuth.
    float vMaxRad = 1.5707963f;
    float hMaxRad = 1.5707963f;
    // Source photometric data (candela after candela multiplier and ballast
    // factor); informational, the shader uses the normalized table.
    float peakCandela = 0.0f;
    float lumens = 0.0f;
    int photometricType = 1; // 1 = C, 2 = B, 3 = A (LM-63)
    int sourceFormat = 2002;
    // Normalized candela table, row-major [v][h], max entry = 1.0.
    float table[kTableFloats] = {};
};

// GPU mirror, std430 layout. header = { profile count, 0, 0, 0 }.
// meta = { vMaxRad, hMaxRad, peakCandela, lumens }.
struct GpuProfile {
    float meta[4];
    float table[kTableFloats];
};
struct GpuBlock {
    float header[4];
    GpuProfile profiles[kMaxProfiles];
};
constexpr size_t kGpuBlockBytes = 16 + static_cast<size_t>(kMaxProfiles) * (16 + kTableFloats * 4);

// Parses an IESNA LM-63 file body (1986, 1991, 1995 or 2002; TILT=NONE).
bool parseLm63(const std::string& text, Profile& out, std::string* err);
bool loadFile(const std::string& path, Profile& out, std::string* err);

// CPU mirror of shaders/ies_lookup.glsl sampling (toSurfaceDir and axis are
// unit vectors; returns 0 outside the profile's angular coverage).
float sampleProfile(const Profile& profile, const float toSurfaceDir[3], const float axis[3]);

// Pack loaded profiles (first kMaxProfiles) into the GPU block.
void packGpuBlock(const std::vector<Profile>& profiles, GpuBlock& out);

// Authored built-in LM-63 sources compiled into the binary (also written to
// assets/ies/). Order: downlight spot, wallwash, torch, candle.
int builtinCount();
const char* builtinName(int index);
const char* builtinSource(int index);
bool builtinProfile(int index, Profile& out, std::string* err);

// Runs parser, resampler and sampling checks; writes a one-line report.
bool selfTest(std::string* report);

// Photo-calibrated light source check (E12): candle/torch/hearth candela,
// illuminance at 1 m and photographic EV100 against reference photo ranges.
bool calibrationTest(std::string* report);

} // namespace ies
