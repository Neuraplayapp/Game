// Cooked crusader music loops (generated offline with ACE-Step 1.5) loaded as
// 48 kHz mono float banks for the adaptive music layers. When an asset is
// absent the ambience module keeps its procedural fallback so tests and
// minimal builds still work.
#pragma once

#include <string>
#include <vector>

namespace music_assets {

constexpr int kSampleRate = 48000;
constexpr int kBpm = 72;
constexpr int kBeatsPerBar = 4;
constexpr int kMusicBars = 8;
constexpr int kBeatsTotal = kBeatsPerBar * kMusicBars;
constexpr int kBeatSamples = 40000; // 48000 * 60 / 72
constexpr int kLoopSamples = kBeatsTotal * kBeatSamples; // 1,280,000 = 26.667 s

// Layer names match the ambience music layers: 0 calm, 1 tension, 2 danger.
const char* layerName(int layer);
const char* layerRelPath(int layer); // assets/audio/music/crusader_<name>.wav

// Minimal RIFF/WAVE reader: PCM 8/16/24/32-bit and IEEE float 32-bit, mono or
// stereo (stereo is averaged), any sample rate (resampled to 48 kHz).
bool loadWavMono48k(const std::string& path, std::vector<float>& out, std::string& error);

// Loads the cooked loop for one layer (exact kLoopSamples when valid). Tries the
// repo-relative path first and the executable-relative path as a fallback.
bool loadCrusaderLayer(int layer, std::vector<float>& out, std::string& usedPath,
                       std::string& error);

} // namespace music_assets
