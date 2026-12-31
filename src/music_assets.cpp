#include "music_assets.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace music_assets {
namespace {

uint16_t rd16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8u);
}

uint32_t rd32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8u) |
        (static_cast<uint32_t>(p[2]) << 16u) | (static_cast<uint32_t>(p[3]) << 24u);
}

std::string exeDir() {
#ifdef _WIN32
    char buf[MAX_PATH];
    const DWORD n = GetModuleFileNameA(nullptr, buf, MAX_PATH);
    if (n > 0 && n < MAX_PATH) {
        std::error_code ec;
        const std::filesystem::path p(std::string(buf, n));
        return p.parent_path().generic_string() + "/";
    }
#endif
    return std::string();
}

bool readFile(const std::string& path, std::vector<uint8_t>& bytes) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) return false;
    const std::streamoff size = in.tellg();
    if (size <= 0 || size > 512LL * 1024 * 1024) return false;
    bytes.resize(static_cast<size_t>(size));
    in.seekg(0, std::ios::beg);
    in.read(reinterpret_cast<char*>(bytes.data()), size);
    return in.good() || in.eof();
}

bool resampleTo48k(const std::vector<float>& in, int srcRate, std::vector<float>& out) {
    if (srcRate == kSampleRate) {
        out = in;
        return true;
    }
    if (srcRate <= 0 || in.empty()) return false;
    const double ratio = static_cast<double>(srcRate) / static_cast<double>(kSampleRate);
    const size_t outCount = static_cast<size_t>(std::llround(
        static_cast<double>(in.size()) / ratio));
    out.resize(outCount);
    for (size_t i = 0; i < outCount; ++i) {
        const double pos = static_cast<double>(i) * ratio;
        const size_t i0 = static_cast<size_t>(pos);
        const size_t i1 = std::min(i0 + 1, in.size() - 1);
        const float frac = static_cast<float>(pos - static_cast<double>(i0));
        out[i] = in[std::min(i0, in.size() - 1)] * (1.0f - frac) + in[i1] * frac;
    }
    return true;
}

} // namespace

const char* layerName(int layer) {
    switch (layer) {
        case 0: return "calm";
        case 1: return "tension";
        case 2: return "danger";
        default: return "unknown";
    }
}

const char* layerRelPath(int layer) {
    switch (layer) {
        case 0: return "assets/audio/music/crusader_calm.wav";
        case 1: return "assets/audio/music/crusader_tension.wav";
        case 2: return "assets/audio/music/crusader_danger.wav";
        default: return "";
    }
}

bool loadWavMono48k(const std::string& path, std::vector<float>& out, std::string& error) {
    out.clear();
    error.clear();
    std::vector<uint8_t> bytes;
    if (!readFile(path, bytes)) {
        error = "cannot read file";
        return false;
    }
    if (bytes.size() < 44 || std::memcmp(bytes.data(), "RIFF", 4) != 0 ||
        std::memcmp(bytes.data() + 8, "WAVE", 4) != 0) {
        error = "not a RIFF/WAVE file";
        return false;
    }
    uint16_t format = 0;
    uint16_t channels = 0;
    uint32_t sampleRate = 0;
    uint16_t blockAlign = 0;
    uint16_t bits = 0;
    bool haveFmt = false;
    size_t dataOffset = 0;
    size_t dataSize = 0;
    size_t pos = 12;
    while (pos + 8 <= bytes.size()) {
        const uint8_t* hdr = bytes.data() + pos;
        const uint32_t chunkSize = rd32(hdr + 4);
        const size_t body = pos + 8;
        if (body + chunkSize > bytes.size()) {
            if (std::memcmp(hdr, "data", 4) == 0) {
                // Some writers put a slightly wrong size on the final data chunk.
                dataOffset = body;
                dataSize = bytes.size() - body;
                break;
            }
            error = "truncated WAV chunk";
            return false;
        }
        if (std::memcmp(hdr, "fmt ", 4) == 0 && chunkSize >= 16) {
            format = rd16(bytes.data() + body);
            channels = rd16(bytes.data() + body + 2);
            sampleRate = rd32(bytes.data() + body + 4);
            blockAlign = rd16(bytes.data() + body + 12);
            bits = rd16(bytes.data() + body + 14);
            if (format == 0xFFFEu && chunkSize >= 26) format = rd16(bytes.data() + body + 24);
            haveFmt = true;
        } else if (std::memcmp(hdr, "data", 4) == 0) {
            dataOffset = body;
            dataSize = chunkSize;
        }
        pos = body + chunkSize + (chunkSize & 1u);
    }
    if (!haveFmt || dataOffset == 0 || dataSize == 0) {
        error = "missing fmt or data chunk";
        return false;
    }
    if (channels < 1 || channels > 2) {
        error = "unsupported channel count";
        return false;
    }
    if (!((format == 1 && (bits == 8 || bits == 16 || bits == 24 || bits == 32)) ||
          (format == 3 && bits == 32))) {
        error = "unsupported WAV format";
        return false;
    }
    const size_t bytesPerSample = bits / 8u;
    const size_t frameBytes = bytesPerSample * channels;
    if (blockAlign != 0 && frameBytes != blockAlign && frameBytes > blockAlign) {
        error = "inconsistent block alignment";
        return false;
    }
    const size_t frames = dataSize / frameBytes;
    if (frames == 0) {
        error = "no audio frames";
        return false;
    }
    std::vector<float> mono(frames, 0.0f);
    const uint8_t* data = bytes.data() + dataOffset;
    for (size_t f = 0; f < frames; ++f) {
        float sum = 0.0f;
        for (uint16_t c = 0; c < channels; ++c) {
            const uint8_t* s = data + f * frameBytes + static_cast<size_t>(c) * bytesPerSample;
            float v = 0.0f;
            if (format == 3) {
                std::memcpy(&v, s, sizeof(float));
            } else if (bits == 8) {
                v = (static_cast<float>(s[0]) - 128.0f) / 128.0f;
            } else if (bits == 16) {
                const int16_t x = static_cast<int16_t>(rd16(s));
                v = static_cast<float>(x) / 32768.0f;
            } else if (bits == 24) {
                int32_t x = static_cast<int32_t>(s[0]) | (static_cast<int32_t>(s[1]) << 8) |
                    (static_cast<int32_t>(s[2]) << 16);
                if (x & 0x800000) x |= ~0xFFFFFF;
                v = static_cast<float>(x) / 8388608.0f;
            } else {
                const int32_t x = static_cast<int32_t>(rd32(s));
                v = static_cast<float>(x) / 2147483648.0f;
            }
            sum += v;
        }
        mono[f] = sum / static_cast<float>(channels);
    }
    if (!resampleTo48k(mono, static_cast<int>(sampleRate), out)) {
        error = "resample failed";
        return false;
    }
    return true;
}

bool loadCrusaderLayer(int layer, std::vector<float>& out, std::string& usedPath,
                       std::string& error) {
    out.clear();
    usedPath.clear();
    error.clear();
    const char* rel = layerRelPath(layer);
    if (rel == nullptr || rel[0] == '\0') {
        error = "invalid layer";
        return false;
    }
    std::vector<std::string> candidates;
    candidates.emplace_back(rel);
    const std::string base = exeDir();
    if (!base.empty()) candidates.push_back(base + rel);
    std::string lastError;
    for (const std::string& path : candidates) {
        std::error_code ec;
        if (!std::filesystem::exists(path, ec)) continue;
        std::vector<float> samples;
        std::string err;
        if (!loadWavMono48k(path, samples, err)) {
            lastError = path + ": " + err;
            continue;
        }
        if (samples.size() != static_cast<size_t>(kLoopSamples)) {
            lastError = path + ": expected " + std::to_string(kLoopSamples) +
                " frames (8 bars at 72 BPM), got " + std::to_string(samples.size());
            continue;
        }
        out = std::move(samples);
        usedPath = path;
        return true;
    }
    error = lastError.empty() ? std::string("not found: ") + rel : lastError;
    return false;
}

} // namespace music_assets
