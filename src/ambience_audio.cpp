// Phase 5 L11c: procedural ambience beds (wind, forest, rain, fire, tavern,
// crowd, cave), point sounds (birds, sign creak, running water, animals),
// three crossfaded music layers (calm, tension, danger) and loud-event ducking.
// All banks are synthesized once at init and loop cleanly; the mixer runs on
// its own SDL3 float stream and also advances state headless without a device.
#include "ambience_audio.h"
#include "impact_audio.h"
#include "audio_mixer.h"
#include "music_assets.h"
#include "acoustics.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

constexpr int kSampleRate = 48000;
constexpr int kBedCount = 7;
constexpr int kMusicCount = 3;
constexpr int kPointCount = 4;
constexpr int kMaxVoices = audio_mixer::kMaxVoices;
constexpr int kMaxPointVoices = kMaxVoices - kBedCount - kMusicCount;

constexpr float kTwoPi = 6.28318530718f;
constexpr float kBedTau = 0.45f;
constexpr float kMusicTau = 0.70f;
constexpr float kDuckHold = 0.35f;
constexpr float kDuckAttackTau = 0.035f;
constexpr float kDuckReleaseTau = 0.65f;
constexpr float kBirdSilenceSeconds = 8.0f;

enum BedIndex {
    BedWind = 0,
    BedForest = 1,
    BedRain = 2,
    BedFire = 3,
    BedTavern = 4,
    BedCrowd = 5,
    BedCave = 6,
};

enum MusicIndex {
    MusicCalm = 0,
    MusicTension = 1,
    MusicDanger = 2,
};

const char* const kBedNames[kBedCount] = {
    "wind", "forest", "rain", "fire", "tavern", "crowd", "cave"};
const char* const kMusicNames[kMusicCount] = {"calm", "tension", "danger"};
const char* const kPointNames[kPointCount] = {"birds", "sign_creak", "running_water", "animal"};

struct LoopBank {
    std::vector<float> samples;
    float peak = 0.0f;
    float rms = 0.0f;
    float zcr = 0.0f; // zero crossings per second
};

struct PointVoice {
    int kind = 0;
    audio_mixer::VoiceHandle handle = 0;
    float remaining = 0.0f;
    float gain = 1.0f;
    glm::vec3 pos{0.0f};
};

struct MixState {
    float bedGain[kBedCount] = {};
    float musicGain[kMusicCount] = {1.0f, 0.0f, 0.0f};
    float duckGain = 1.0f;
    float duckTimer = 0.0f;
    float duckHoldTarget = 0.45f;
    float volumes[4] = {1.0f, 1.0f, 1.0f, 1.0f}; // ambience, music, voice, effects
    float birdSilence = 0.0f;
    double bedCursor[kBedCount] = {};
    double musicCursor[kMusicCount] = {};
    float birdTimer = 0.80f;
    float signTimer = 6.5f;
    float waterTimer = 4.5f;
    float animalTimer = 8.5f;
    uint32_t schedRng = 0x5EED1234u;
    int birdsEmitted = 0;
    int birdsSuppressed = 0;
    int pointEvents = 0;
    int lastDominantMusic = 0;
    float logTimer = 0.0f;
    float loggedBed[kBedCount] = {-1.0f, -1.0f, -1.0f, -1.0f, -1.0f, -1.0f, -1.0f};
    float loggedMusic[kMusicCount] = {-1.0f, -1.0f, -1.0f};
};

LoopBank g_beds[kBedCount];
LoopBank g_music[kMusicCount];
LoopBank g_points[kPointCount];
bool g_banksBuilt = false;
audio_mixer::VoiceHandle g_bedVoices[kBedCount] = {};
audio_mixer::VoiceHandle g_musicVoices[kMusicCount] = {};
bool g_initialized = false;
bool g_attempted = false;
bool g_selfTestQuiet = false;
glm::vec3 g_listener{0.0f};
std::vector<PointVoice> g_pointVoices;
MixState g_mix;
uint32_t g_synthSeed = 0xA5A5F00Du;

float rand01(uint32_t& s) {
    s ^= s << 13u;
    s ^= s >> 17u;
    s ^= s << 5u;
    return static_cast<float>(s & 0x00FFFFFFu) / 16777216.0f;
}

float clamp01(float v) { return std::clamp(v, 0.0f, 1.0f); }

float smoothstepf(float edge0, float edge1, float x) {
    const float u = clamp01((x - edge0) / (edge1 - edge0));
    return u * u * (3.0f - 2.0f * u);
}

float approxExp(float x) {
    // Cheap deterministic exponential for tau-style smoothing (x in 0..1).
    return 1.0f - std::exp(-x);
}

float daylightFactor(float hour) {
    const float h = std::fmod(std::fmod(hour, 24.0f) + 24.0f, 24.0f);
    return clamp01(smoothstepf(5.0f, 7.0f, h) * (1.0f - smoothstepf(19.0f, 21.0f, h)));
}

// Seamless loop: the tail of `raw` (last `fade` samples) is equal-power blended
// into the head so the loop point is continuous, then normalized to targetPeak.
LoopBank finalizeLoop(const std::vector<float>& raw, int fade, float targetPeak) {
    LoopBank bank;
    const int total = static_cast<int>(raw.size());
    const int n = std::max(1, total - fade);
    bank.samples.assign(static_cast<size_t>(n), 0.0f);
    for (int i = 0; i < n; ++i) bank.samples[static_cast<size_t>(i)] = raw[static_cast<size_t>(i)];
    for (int i = 0; i < fade && i < n; ++i) {
        const float u = static_cast<float>(i) / static_cast<float>(fade);
        // Equal-power crossfade: linear weights dip the noise power ~3 dB at the
        // seam, which read as a once-per-loop "wave" pump on the wind bed.
        const float head = std::sqrt(u);
        const float tail = std::sqrt(1.0f - u);
        bank.samples[static_cast<size_t>(i)] =
            raw[static_cast<size_t>(i)] * head + raw[static_cast<size_t>(n + i)] * tail;
    }
    float peak = 0.0f;
    for (float v : bank.samples) peak = std::max(peak, std::fabs(v));
    if (peak > 1e-5f) {
        const float k = targetPeak / peak;
        for (float& v : bank.samples) v *= k;
    }
    bank.peak = targetPeak;
    double sum2 = 0.0;
    int crossings = 0;
    float prev = 0.0f;
    for (size_t i = 0; i < bank.samples.size(); ++i) {
        const float v = bank.samples[i];
        sum2 += static_cast<double>(v) * static_cast<double>(v);
        if (i > 0 && ((v >= 0.0f) != (prev >= 0.0f))) ++crossings;
        prev = v;
    }
    bank.rms = static_cast<float>(std::sqrt(sum2 / static_cast<double>(std::max<size_t>(1, bank.samples.size()))));
    bank.zcr = static_cast<float>(crossings) * static_cast<float>(kSampleRate) /
        static_cast<float>(std::max<size_t>(1, bank.samples.size()));
    return bank;
}

LoopBank finalizeOneShot(std::vector<float>& raw, float targetPeak) {
    const int n = static_cast<int>(raw.size());
    const int inFade = std::min(n, static_cast<int>(0.004f * kSampleRate));
    const int outFade = std::min(n, static_cast<int>(0.020f * kSampleRate));
    for (int i = 0; i < inFade; ++i) {
        raw[static_cast<size_t>(i)] *= static_cast<float>(i) / static_cast<float>(inFade);
    }
    for (int i = 0; i < outFade; ++i) {
        raw[static_cast<size_t>(n - 1 - i)] *= static_cast<float>(i) / static_cast<float>(outFade);
    }
    float peak = 0.0f;
    for (float v : raw) peak = std::max(peak, std::fabs(v));
    if (peak > 1e-5f) {
        const float k = targetPeak / peak;
        for (float& v : raw) v *= k;
    }
    LoopBank bank;
    bank.samples = std::move(raw);
    bank.peak = targetPeak;
    double sum2 = 0.0;
    int crossings = 0;
    float prev = 0.0f;
    for (size_t i = 0; i < bank.samples.size(); ++i) {
        const float v = bank.samples[i];
        sum2 += static_cast<double>(v) * static_cast<double>(v);
        if (i > 0 && ((v >= 0.0f) != (prev >= 0.0f))) ++crossings;
        prev = v;
    }
    bank.rms = static_cast<float>(std::sqrt(sum2 / static_cast<double>(std::max<size_t>(1, bank.samples.size()))));
    bank.zcr = static_cast<float>(crossings) * static_cast<float>(kSampleRate) /
        static_cast<float>(std::max<size_t>(1, bank.samples.size()));
    return bank;
}

// ---- Bed synthesis (all loops are N + fade samples, faded by finalizeLoop) ----

std::vector<float> synthWind() {
    // 24 s rolling wind: slow brown-noise body with a soft leaf-hiss band. The
    // earlier 2 s loop with non-periodic gust LFOs pulsed a whooshing wave every
    // two seconds. Every gust LFO below completes an integer number of cycles over
    // the loop, so the 2 s equal-power tail crossfade joins identical envelopes.
    const float seconds = 24.0f;
    const int fade = static_cast<int>(2.0f * kSampleRate);
    const int n = static_cast<int>(seconds * kSampleRate);
    std::vector<float> raw(static_cast<size_t>(n + fade), 0.0f);
    uint32_t seed = g_synthSeed ^ 0x1111u;
    float low = 0.0f;
    float mid = 0.0f;
    float air = 0.0f;
    for (int i = 0; i < n + fade; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        const float white = rand01(seed) * 2.0f - 1.0f;
        low += 0.006f * (white - low); // ~45 Hz body
        mid += 0.030f * (low - mid);   // ~230 Hz rolling air
        air += 0.140f * (white - air); // ~1.1 kHz leaf hiss
        const float g1 = std::sin(kTwoPi * (3.0f / seconds) * t + 0.4f);
        const float g2 = std::sin(kTwoPi * (5.0f / seconds) * t + 1.7f);
        const float g3 = std::sin(kTwoPi * (11.0f / seconds) * t + 0.9f);
        const float gust = 0.55f + 0.24f * g1 + 0.13f * g2 + 0.05f * g3;
        const float leaf = 0.35f + 0.20f * std::sin(kTwoPi * (5.0f / seconds) * t + 0.2f) +
            0.10f * g3;
        const float body = mid * 1.9f;
        const float hiss = (air - mid) * 0.35f;
        raw[static_cast<size_t>(i)] = body * gust + hiss * leaf;
    }
    return raw;
}

std::vector<float> synthForest() {
    // 12 s leaf-rustle bed with discrete bird chirps: the quiet rustle layer is
    // separated from the chirps so the forest does not read as a second wind
    // wash. LFOs complete integer cycles over the loop for a seamless crossfade.
    const float seconds = 12.0f;
    const int fade = static_cast<int>(1.0f * kSampleRate);
    const int n = static_cast<int>(seconds * kSampleRate);
    std::vector<float> raw(static_cast<size_t>(n + fade), 0.0f);
    uint32_t seed = g_synthSeed ^ 0x2222u;
    float low = 0.0f;
    float high = 0.0f;
    const float chirpT[4] = {0.9f, 3.3f, 6.1f, 9.4f};
    const float chirpF0[4] = {2500.0f, 3150.0f, 2300.0f, 2900.0f};
    const float chirpF1[4] = {3900.0f, 4600.0f, 3500.0f, 4300.0f};
    const float chirpGain[4] = {0.55f, 0.42f, 0.50f, 0.36f};
    float chirpPhase[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    for (int i = 0; i < n + fade; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        const float white = rand01(seed) * 2.0f - 1.0f;
        low += 0.030f * (white - low);   // soft leaf rustle
        high += 0.180f * (white - high); // light foliage hiss
        const float sway = 0.55f + 0.25f * std::sin(kTwoPi * (2.0f / seconds) * t) +
            0.12f * std::sin(kTwoPi * (5.0f / seconds) * t + 1.3f);
        float v = (low * 0.45f + (high - low) * 0.10f) * sway;
        for (int c = 0; c < 4; ++c) {
            const float u = (t - chirpT[c]) / 0.095f;
            if (u > 0.0f && u < 1.0f) {
                const float f = chirpF0[c] + (chirpF1[c] - chirpF0[c]) * u;
                chirpPhase[c] += kTwoPi * f / static_cast<float>(kSampleRate);
                v += std::sin(chirpPhase[c]) * std::sin(3.14159265f * u) * chirpGain[c];
            }
        }
        raw[static_cast<size_t>(i)] = v;
    }
    return raw;
}

std::vector<float> synthRain() {
    const float seconds = 10.0f;
    const int fade = static_cast<int>(0.8f * kSampleRate);
    const int n = static_cast<int>(seconds * kSampleRate);
    std::vector<float> raw(static_cast<size_t>(n + fade), 0.0f);
    uint32_t seed = g_synthSeed ^ 0x3333u;
    float low = 0.0f;
    float drop = 0.0f;
    for (int i = 0; i < n + fade; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        const float white = rand01(seed) * 2.0f - 1.0f;
        low += 0.30f * (white - low);
        const float hiss = (white - low) * 0.85f;
        if (rand01(seed) < 0.00035f) drop += 0.7f;
        drop *= 0.992f;
        const float swell = 0.86f + 0.14f * std::sin(kTwoPi * (2.0f / seconds) * t + 0.5f);
        raw[static_cast<size_t>(i)] = (hiss + drop * (rand01(seed) * 2.0f - 1.0f) * 0.8f) * swell;
    }
    return raw;
}

std::vector<float> synthFire() {
    const float seconds = 7.0f;
    const int fade = static_cast<int>(0.6f * kSampleRate);
    const int n = static_cast<int>(seconds * kSampleRate);
    std::vector<float> raw(static_cast<size_t>(n + fade), 0.0f);
    uint32_t seed = g_synthSeed ^ 0x4444u;
    float rumble = 0.0f;
    float crackle = 0.0f;
    for (int i = 0; i < n + fade; ++i) {
        const float white = rand01(seed) * 2.0f - 1.0f;
        rumble += 0.030f * (white - rumble);
        if (rand01(seed) < 0.00080f) crackle = 0.55f + 0.45f * rand01(seed);
        crackle *= 0.9935f;
        raw[static_cast<size_t>(i)] = rumble * 2.2f + crackle * (rand01(seed) * 2.0f - 1.0f) * 1.3f;
    }
    return raw;
}

std::vector<float> synthTavern() {
    const float seconds = 9.0f;
    const int fade = static_cast<int>(0.7f * kSampleRate);
    const int n = static_cast<int>(seconds * kSampleRate);
    std::vector<float> raw(static_cast<size_t>(n + fade), 0.0f);
    uint32_t seed = g_synthSeed ^ 0x5555u;
    float low = 0.0f;
    float low2 = 0.0f;
    const float clinks[4] = {0.55f, 1.52f, 4.32f, 7.18f};
    for (int i = 0; i < n + fade; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        const float white = rand01(seed) * 2.0f - 1.0f;
        low += 0.085f * (white - low);
        low2 += 0.020f * (low - low2);
        float v = (low - low2) * 1.6f;
        v *= 0.72f + 0.20f * std::sin(kTwoPi * (12.0f / seconds) * t) +
            0.08f * std::sin(kTwoPi * (26.0f / seconds) * t + 0.7f);
        for (int c = 0; c < 4; ++c) {
            const float d = t - clinks[c];
            if (d > 0.0f && d < 0.21f) {
                const float f = (c & 1) ? 2850.0f : 2350.0f;
                v += std::sin(kTwoPi * f * d) * std::exp(-25.0f * d) * ((c & 1) ? 0.45f : 0.55f);
            }
        }
        raw[static_cast<size_t>(i)] = v;
    }
    return raw;
}

std::vector<float> synthCrowd() {
    const float seconds = 8.0f;
    const int fade = static_cast<int>(0.6f * kSampleRate);
    const int n = static_cast<int>(seconds * kSampleRate);
    std::vector<float> raw(static_cast<size_t>(n + fade), 0.0f);
    uint32_t seed = g_synthSeed ^ 0x6666u;
    float lowA = 0.0f;
    float lowB = 0.0f;
    for (int i = 0; i < n + fade; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        const float white = rand01(seed) * 2.0f - 1.0f;
        lowA += 0.22f * (white - lowA);
        lowB += 0.055f * (lowA - lowB);
        float v = (lowA - lowB) * 1.9f;
        // Chatter amplitude modulation keeps the crowd distinct from the tavern murmur.
        v *= 0.62f + 0.22f * std::sin(kTwoPi * (33.0f / seconds) * t) +
            0.16f * std::sin(kTwoPi * (54.0f / seconds) * t + 1.2f);
        raw[static_cast<size_t>(i)] = v;
    }
    return raw;
}

std::vector<float> synthCave() {
    const float seconds = 11.0f;
    const int fade = static_cast<int>(0.8f * kSampleRate);
    const int n = static_cast<int>(seconds * kSampleRate);
    std::vector<float> raw(static_cast<size_t>(n + fade), 0.0f);
    uint32_t seed = g_synthSeed ^ 0x7777u;
    float low = 0.0f;
    const float dripT[5] = {0.42f, 2.28f, 4.07f, 6.9f, 9.3f};
    for (int i = 0; i < n + fade; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        const float white = rand01(seed) * 2.0f - 1.0f;
        low += 0.0045f * (white - low);
        // Tones at 55/82/110 Hz complete integer cycles over the 11 s loop.
        float v = std::sin(kTwoPi * 55.0f * t) * 0.42f +
            std::sin(kTwoPi * 82.0f * t + 0.6f) * 0.28f +
            std::sin(kTwoPi * 110.0f * t + 1.9f) * 0.10f +
            low * 2.0f;
        for (int d = 0; d < 5; ++d) {
            const float u = t - dripT[d];
            if (u > 0.0f && u < 0.16f) {
                const float f = 1250.0f - 5200.0f * u;
                v += std::sin(kTwoPi * f * u) * std::exp(-30.0f * u) * 0.50f;
            }
        }
        raw[static_cast<size_t>(i)] = v;
    }
    return raw;
}

// ---- Music layers: 72 BPM, 4/4, 8 bars (32 beats), D Dorian (Dm - C - F - C) ----
// The shipped score is generated offline with ACE-Step 1.5 and cooked into
// seamless 8-bar loops (assets/audio/music/crusader_*.wav); when the cooked
// asset is absent the procedural 5-stem arrangement below is the fallback.
// All three layers share the tempo map and bar grid so they crossfade in time.
constexpr float kMusicBpm = 72.0f;
constexpr int kMusicBeatsPerBar = music_assets::kBeatsPerBar;
constexpr int kMusicBars = music_assets::kMusicBars;
constexpr int kMusicBeatsTotal = kMusicBeatsPerBar * kMusicBars;
constexpr int kMusicStems = 5;
constexpr int kMusicBeatSamples = music_assets::kBeatSamples;
constexpr int kMusicSamples = music_assets::kLoopSamples;

const float kChordRoot[kMusicBars] = {50.0f, 48.0f, 53.0f, 48.0f, 50.0f, 48.0f, 53.0f, 48.0f};
const float kChordThird[kMusicBars] = {53.0f, 52.0f, 57.0f, 52.0f, 53.0f, 52.0f, 57.0f, 52.0f};
const float kChordFifth[kMusicBars] = {57.0f, 55.0f, 60.0f, 55.0f, 57.0f, 55.0f, 60.0f, 55.0f};
const float kCalmLeadA[kMusicBars] = {69.0f, 74.0f, 72.0f, 67.0f, 69.0f, 74.0f, 76.0f, 67.0f};
const float kCalmLeadB[kMusicBars] = {65.0f, 72.0f, 69.0f, 64.0f, 65.0f, 72.0f, 69.0f, 64.0f};

float midiToHz(float midi) {
    return 440.0f * std::pow(2.0f, (midi - 69.0f) / 12.0f);
}

struct ScoreNote {
    float startBeat = 0.0f;
    float lenBeats = 1.0f;
    float midi = 60.0f;
    float amp = 0.1f;
    float decay = 0.0f;
    float attack = 0.01f;
    int harmonics = 2;
};

// Renders one tone into the loop buffer, wrapping at the loop point.
void addScoreNote(std::vector<float>& out, const ScoreNote& n, float detune = 0.0f) {
    const int total = static_cast<int>(out.size());
    if (total <= 0) return;
    const int start = static_cast<int>(n.startBeat * static_cast<float>(kMusicBeatSamples));
    const int len = std::max(1, static_cast<int>(n.lenBeats * static_cast<float>(kMusicBeatSamples)));
    const float freq = midiToHz(n.midi) * (1.0f + detune);
    for (int i = 0; i < len; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        float env = 1.0f;
        if (n.attack > 0.0f) env = std::min(1.0f, t / n.attack);
        if (n.decay > 0.0f) env *= std::exp(-n.decay * t);
        const float rem = static_cast<float>(len - i) / static_cast<float>(kSampleRate);
        if (rem < 0.03f) env *= rem / 0.03f;
        const float ph = kTwoPi * freq * t;
        float v = std::sin(ph);
        if (n.harmonics >= 2) v += 0.42f * std::sin(2.0f * ph);
        if (n.harmonics >= 3) v += 0.22f * std::sin(3.0f * ph);
        if (n.harmonics >= 4) v += 0.10f * std::sin(4.0f * ph);
        out[static_cast<size_t>((start + i) % total)] += v * n.amp * env;
    }
}

void addKick(std::vector<float>& out, int startSample, float amp) {
    const int total = static_cast<int>(out.size());
    const int len = static_cast<int>(0.28f * kSampleRate);
    for (int i = 0; i < len; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        const float f = 45.0f + 85.0f * std::exp(-28.0f * t);
        const float env = std::exp(-11.0f * t);
        out[static_cast<size_t>((startSample + i) % total)] += std::sin(kTwoPi * f * t) * env * amp;
    }
}

void addSnare(std::vector<float>& out, int startSample, float amp, uint32_t& seed) {
    const int total = static_cast<int>(out.size());
    const int len = static_cast<int>(0.16f * kSampleRate);
    for (int i = 0; i < len; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        const float env = std::exp(-22.0f * t);
        const float noise = rand01(seed) * 2.0f - 1.0f;
        const float body = std::sin(kTwoPi * 185.0f * t) * 0.5f;
        out[static_cast<size_t>((startSample + i) % total)] += (noise * 0.7f + body) * env * amp;
    }
}

void addHat(std::vector<float>& out, int startSample, float amp, uint32_t& seed) {
    const int total = static_cast<int>(out.size());
    const int len = static_cast<int>(0.045f * kSampleRate);
    float prev = 0.0f;
    for (int i = 0; i < len; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        const float noise = rand01(seed) * 2.0f - 1.0f;
        const float hp = noise - prev;
        prev = noise;
        out[static_cast<size_t>((startSample + i) % total)] += hp * std::exp(-70.0f * t) * amp;
    }
}

std::vector<float> synthMusicCalm() {
    std::vector<float> out(kMusicSamples, 0.0f);
    for (int bar = 0; bar < kMusicBars; ++bar) {
        const float b0 = static_cast<float>(bar * kMusicBeatsPerBar);
        const float root = kChordRoot[bar];
        const float third = kChordThird[bar];
        const float fifth = kChordFifth[bar];
        // Stem 0: detuned pad chord per bar.
        for (int c = 0; c < 3; ++c) {
            const float m = (c == 0 ? root : (c == 1 ? third : fifth)) + 12.0f;
            addScoreNote(out, ScoreNote{b0, 4.0f, m, 0.085f, 0.0f, 0.9f, 2}, -0.0035f);
            addScoreNote(out, ScoreNote{b0, 4.0f, m, 0.085f, 0.0f, 0.9f, 2}, 0.0035f);
        }
        // Stem 1: eighth-note arpeggio.
        const float arp[4] = {root + 12.0f, third + 12.0f, fifth + 12.0f, third + 24.0f};
        for (int e = 0; e < 8; ++e) {
            addScoreNote(out, ScoreNote{b0 + e * 0.5f, 0.55f, arp[e % 4], 0.15f, 2.6f, 0.008f, 3});
        }
        // Stem 2: melody.
        addScoreNote(out, ScoreNote{b0, 1.75f, kCalmLeadA[bar], 0.19f, 0.9f, 0.05f, 2});
        addScoreNote(out, ScoreNote{b0 + 2.0f, 1.75f, kCalmLeadB[bar], 0.16f, 1.1f, 0.05f, 2});
        // Stem 3: soft bass half notes.
        addScoreNote(out, ScoreNote{b0, 1.8f, root - 12.0f, 0.20f, 0.8f, 0.02f, 1});
        addScoreNote(out, ScoreNote{b0 + 2.0f, 1.8f, root - 12.0f, 0.15f, 0.9f, 0.02f, 1});
        // Stem 4: quiet high fifth sparkle on beat three.
        addScoreNote(out, ScoreNote{b0 + 3.0f, 0.9f, fifth + 24.0f, 0.045f, 3.0f, 0.02f, 2});
    }
    return out;
}

std::vector<float> synthMusicTension() {
    std::vector<float> out(kMusicSamples, 0.0f);
    uint32_t seed = g_synthSeed ^ 0x8001u;
    for (int bar = 0; bar < kMusicBars; ++bar) {
        const float b0 = static_cast<float>(bar * kMusicBeatsPerBar);
        const int barSample = bar * kMusicBeatsPerBar * kMusicBeatSamples;
        const float root = kChordRoot[bar];
        const float third = kChordThird[bar];
        const float fifth = kChordFifth[bar];
        // Stem 0: eighth-note string ostinato root/fifth.
        for (int e = 0; e < 8; ++e) {
            const float m = (e % 2 == 0) ? root + 12.0f : fifth + 12.0f;
            addScoreNote(out, ScoreNote{b0 + e * 0.5f, 0.42f, m, 0.14f, 5.0f, 0.004f, 3});
        }
        // Stem 1: minor-second cluster for unease.
        addScoreNote(out, ScoreNote{b0, 4.0f, root + 24.0f, 0.05f, 0.0f, 0.6f, 2});
        addScoreNote(out, ScoreNote{b0, 4.0f, root + 25.0f, 0.04f, 0.0f, 0.6f, 2});
        // Stem 2: quarter-note bass pulse.
        for (int q = 0; q < 4; ++q) {
            addScoreNote(out, ScoreNote{b0 + q, 0.42f, root - 12.0f, 0.18f, 4.2f, 0.004f, 1});
        }
        // Stem 3: low pad with third.
        addScoreNote(out, ScoreNote{b0, 4.0f, root, 0.09f, 0.0f, 0.3f, 2});
        addScoreNote(out, ScoreNote{b0, 4.0f, third, 0.07f, 0.0f, 0.3f, 2});
        // Stem 4: clock tick on every beat.
        for (int q = 0; q < 4; ++q) addHat(out, barSample + q * kMusicBeatSamples, 0.09f, seed);
    }
    return out;
}

std::vector<float> synthMusicDanger() {
    std::vector<float> out(kMusicSamples, 0.0f);
    uint32_t seed = g_synthSeed ^ 0x8002u;
    for (int bar = 0; bar < kMusicBars; ++bar) {
        const float b0 = static_cast<float>(bar * kMusicBeatsPerBar);
        const int barSample = bar * kMusicBeatsPerBar * kMusicBeatSamples;
        const float root = kChordRoot[bar];
        const float third = kChordThird[bar];
        const float fifth = kChordFifth[bar];
        // Stem 0: kick.
        addKick(out, barSample + 0 * kMusicBeatSamples, 0.50f);
        addKick(out, barSample + 2 * kMusicBeatSamples, 0.45f);
        addKick(out, barSample + (7 * kMusicBeatSamples) / 2, 0.30f);
        // Stem 1: snare on two and four.
        addSnare(out, barSample + 1 * kMusicBeatSamples, 0.32f, seed);
        addSnare(out, barSample + 3 * kMusicBeatSamples, 0.34f, seed);
        // Stem 2: eighth hats with accented offbeats.
        for (int e = 0; e < 8; ++e) {
            addHat(out, barSample + e * kMusicBeatSamples / 2, (e % 2 == 0) ? 0.12f : 0.18f, seed);
        }
        // Stem 3: driving bass ostinato.
        const float ost[8] = {root - 12.0f, root - 12.0f, fifth - 12.0f, root - 12.0f,
            root - 12.0f, root - 12.0f, fifth - 12.0f, third - 12.0f};
        for (int e = 0; e < 8; ++e) {
            addScoreNote(out, ScoreNote{b0 + e * 0.5f, 0.42f, ost[e], 0.16f, 3.8f, 0.003f, 2});
        }
        // Stem 4: chord stabs on the downbeat and the and-of-three.
        for (int s = 0; s < 2; ++s) {
            const float sb = b0 + (s == 0 ? 0.0f : 2.5f);
            addScoreNote(out, ScoreNote{sb, 0.7f, root + 12.0f, 0.12f, 4.5f, 0.004f, 3});
            addScoreNote(out, ScoreNote{sb, 0.7f, third + 12.0f, 0.10f, 4.5f, 0.004f, 3});
            addScoreNote(out, ScoreNote{sb, 0.7f, fifth + 12.0f, 0.10f, 4.5f, 0.004f, 3});
        }
    }
    return out;
}

// ---- Point sound one-shots ----

std::vector<float> synthPointBirds() {
    const float dur = 0.36f;
    const int n = static_cast<int>(dur * kSampleRate);
    std::vector<float> out(static_cast<size_t>(n), 0.0f);
    const float starts[3] = {0.02f, 0.14f, 0.26f};
    const float durs[3] = {0.085f, 0.075f, 0.090f};
    const float f0[3] = {2800.0f, 3200.0f, 2550.0f};
    const float f1[3] = {4300.0f, 4700.0f, 3950.0f};
    float phase[3] = {0.0f, 0.0f, 0.0f};
    for (int i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        float v = 0.0f;
        for (int c = 0; c < 3; ++c) {
            const float u = (t - starts[c]) / durs[c];
            if (u <= 0.0f || u >= 1.0f) continue;
            const float f = f0[c] + (f1[c] - f0[c]) * u;
            phase[c] += kTwoPi * f / static_cast<float>(kSampleRate);
            v += std::sin(phase[c]) * std::sin(3.14159265f * u) * 0.8f;
        }
        out[static_cast<size_t>(i)] = v;
    }
    return out;
}

std::vector<float> synthPointSignCreak() {
    const float dur = 0.55f;
    const int n = static_cast<int>(dur * kSampleRate);
    std::vector<float> out(static_cast<size_t>(n), 0.0f);
    float phase = 0.0f;
    for (int i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        const float u = t / dur;
        const float f = 380.0f - 120.0f * u + 18.0f * std::sin(kTwoPi * 7.0f * t);
        phase += kTwoPi * f / static_cast<float>(kSampleRate);
        const float env = std::sin(3.14159265f * u) * (0.65f + 0.35f * std::sin(kTwoPi * 13.0f * t));
        out[static_cast<size_t>(i)] = (std::sin(phase) + 0.35f * std::sin(phase * 2.0f)) * env;
    }
    return out;
}

std::vector<float> synthPointRunningWater() {
    const float dur = 0.65f;
    const int n = static_cast<int>(dur * kSampleRate);
    std::vector<float> out(static_cast<size_t>(n), 0.0f);
    uint32_t seed = g_synthSeed ^ 0x9999u;
    float a = 0.0f;
    float b = 0.0f;
    for (int i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        const float white = rand01(seed) * 2.0f - 1.0f;
        a += 0.26f * (white - a);
        b += 0.04f * (a - b);
        const float env = 0.7f + 0.3f * std::sin(kTwoPi * 3.1f * t);
        out[static_cast<size_t>(i)] = (a - b) * env * 1.6f;
    }
    return out;
}

std::vector<float> synthPointAnimal() {
    const float dur = 0.45f;
    const int n = static_cast<int>(dur * kSampleRate);
    std::vector<float> out(static_cast<size_t>(n), 0.0f);
    float phase = 0.0f;
    for (int i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        const float u = t / dur;
        const float f = 190.0f - 40.0f * u + 7.0f * std::sin(kTwoPi * 6.0f * t);
        phase += kTwoPi * f / static_cast<float>(kSampleRate);
        const float env = std::sin(3.14159265f * u) * std::exp(-1.2f * u);
        out[static_cast<size_t>(i)] = std::sin(phase) * env + 0.2f * std::sin(phase * 2.0f) * env;
    }
    return out;
}

void buildBanks() {
    if (g_banksBuilt) return;
    g_banksBuilt = true;
    g_beds[BedWind] = finalizeLoop(synthWind(), 96000, 0.20f);
    g_beds[BedForest] = finalizeLoop(synthForest(), 48000, 0.22f);
    g_beds[BedRain] = finalizeLoop(synthRain(), 38400, 0.26f);
    g_beds[BedFire] = finalizeLoop(synthFire(), 28800, 0.24f);
    g_beds[BedTavern] = finalizeLoop(synthTavern(), 33600, 0.24f);
    g_beds[BedCrowd] = finalizeLoop(synthCrowd(), 28800, 0.22f);
    g_beds[BedCave] = finalizeLoop(synthCave(), 38400, 0.24f);
    auto loadMusicLayer = [&](int layer, std::vector<float> (*fallback)(), float fallbackPeak) {
        std::vector<float> samples;
        std::string usedPath;
        std::string err;
        if (music_assets::loadCrusaderLayer(layer, samples, usedPath, err)) {
            double sum2 = 0.0;
            float maxAbs = 0.0f;
            for (float v : samples) {
                sum2 += static_cast<double>(v) * static_cast<double>(v);
                maxAbs = std::max(maxAbs, std::fabs(v));
            }
            const float rms = static_cast<float>(std::sqrt(
                sum2 / static_cast<double>(std::max<size_t>(1, samples.size()))));
            std::printf("[music] loaded layer=%s source=asset file=%s frames=%zu loop=%.2fs "
                        "rms=%.3f peak=%.3f\n",
                music_assets::layerName(layer), usedPath.c_str(), samples.size(),
                static_cast<double>(samples.size()) / static_cast<double>(kSampleRate),
                static_cast<double>(rms), static_cast<double>(maxAbs));
            // Keep the cooked layer levels (RMS 0.045/0.062/0.082); only normalize the
            // fallback. The seam is already folded by tools/cook_crusader_music.py.
            return finalizeLoop(samples, 0, std::max(0.05f, maxAbs));
        }
        std::printf("[music] layer=%s source=procedural (%s)\n", music_assets::layerName(layer),
            err.c_str());
        return finalizeLoop(fallback(), 0, fallbackPeak);
    };
    g_music[MusicCalm] = loadMusicLayer(MusicCalm, &synthMusicCalm, 0.30f);
    g_music[MusicTension] = loadMusicLayer(MusicTension, &synthMusicTension, 0.34f);
    g_music[MusicDanger] = loadMusicLayer(MusicDanger, &synthMusicDanger, 0.38f);
    std::vector<float> birds = synthPointBirds();
    std::vector<float> creak = synthPointSignCreak();
    std::vector<float> water = synthPointRunningWater();
    std::vector<float> animal = synthPointAnimal();
    g_points[0] = finalizeOneShot(birds, 0.55f);
    g_points[1] = finalizeOneShot(creak, 0.50f);
    g_points[2] = finalizeOneShot(water, 0.48f);
    g_points[3] = finalizeOneShot(animal, 0.50f);
}

void resetMixState() {
    const float keepVolumes[4] = {g_mix.volumes[0], g_mix.volumes[1], g_mix.volumes[2],
                                  g_mix.volumes[3]};
    g_mix = MixState();
    for (int i = 0; i < 4; ++i) g_mix.volumes[i] = keepVolumes[i];
    g_pointVoices.clear();
    g_listener = glm::vec3(0.0f);
}

// Pure target-gain evaluation: beds blend by place, weather and time; music
// layers crossfade from calm through tension into danger.
void evaluateTargets(const AmbienceContext& ctx, float bed[kBedCount], float music[kMusicCount]) {
    const float day = daylightFactor(ctx.timeOfDay);
    const float rain = clamp01(ctx.rain);
    const float windN = std::clamp(ctx.wind / 12.0f, 0.0f, 1.0f);
    const float indoor = ctx.indoors ? 1.0f : 0.0f;
    bed[BedWind] = clamp01((0.04f + 0.50f * windN + 0.14f * rain) * (1.0f - 0.35f * indoor));
    bed[BedForest] = clamp01(ctx.forest) * day * (1.0f - 0.35f * rain) * (1.0f - 0.80f * indoor);
    bed[BedRain] = rain * (0.55f + 0.45f * (1.0f - 0.55f * indoor));
    bed[BedFire] = clamp01(ctx.fire);
    bed[BedTavern] = clamp01(ctx.tavern);
    bed[BedCrowd] = clamp01(ctx.crowd);
    bed[BedCave] = clamp01(ctx.cave);
    const float d = clamp01(ctx.danger);
    const float toTension = smoothstepf(0.15f, 0.55f, d);
    const float toDanger = smoothstepf(0.60f, 0.90f, d);
    music[MusicCalm] = 1.0f - toTension;
    music[MusicTension] = toTension * (1.0f - toDanger);
    music[MusicDanger] = toDanger;
}

// Point voices are one-shots on the shared stereo mixer; retire their bookkeeping
// when the sample has finished.
void expirePointVoices(float dt) {
    for (PointVoice& v : g_pointVoices) v.remaining -= dt;
    g_pointVoices.erase(std::remove_if(g_pointVoices.begin(), g_pointVoices.end(),
        [](const PointVoice& v) { return v.remaining <= 0.0f; }), g_pointVoices.end());
}

// Push smoothed loop gains, ducking and bus volumes into the shared mixer.
void applyMixerState() {
    audio_mixer::setDuckGain(g_mix.duckGain);
    for (int b = 0; b < kBedCount; ++b) {
        if (g_bedVoices[b] != 0) {
            audio_mixer::updateVoice(g_bedVoices[b], g_mix.bedGain[b], 0.0f, 0.0f);
        }
    }
    for (int m = 0; m < kMusicCount; ++m) {
        if (g_musicVoices[m] != 0) {
            audio_mixer::updateVoice(g_musicVoices[m], g_mix.musicGain[m], 0.0f, 0.0f);
        }
    }
}

float nextSchedRand() {
    g_mix.schedRng = g_mix.schedRng * 1664525u + 1013904223u;
    return static_cast<float>((g_mix.schedRng >> 8u) & 0xFFFFFFu) / 16777216.0f;
}

void schedulePoints(const AmbienceContext& ctx, float dt) {
    const float day = daylightFactor(ctx.timeOfDay);
    // Birds: daytime outdoors, silent after an explosion.
    g_mix.birdTimer -= dt;
    if (g_mix.birdTimer <= 0.0f) {
        g_mix.birdTimer = 2.2f + 2.0f * nextSchedRand();
        if (g_mix.birdSilence > 0.0f) {
            ++g_mix.birdsSuppressed;
            std::printf("[ambience] point suppressed kind=birds silence=%.1fs\n",
                static_cast<double>(g_mix.birdSilence));
        } else if (ctx.forest > 0.20f && !ctx.indoors && day > 0.40f) {
            const float ang = nextSchedRand() * kTwoPi;
            const float rad = 10.0f + 16.0f * nextSchedRand();
            const glm::vec3 pos = ctx.listener + glm::vec3(std::cos(ang) * rad,
                2.0f + 4.0f * nextSchedRand(), std::sin(ang) * rad);
            ambienceAudioEmitPoint(AmbiencePointKind::Birds, pos,
                0.55f + 0.35f * clamp01(ctx.forest));
        }
    }
    // Creaking sign: outdoors with some wind.
    g_mix.signTimer -= dt;
    if (g_mix.signTimer <= 0.0f) {
        g_mix.signTimer = 6.5f + 4.0f * nextSchedRand();
        if (!ctx.indoors && ctx.wind > 1.0f) {
            const float ang = nextSchedRand() * kTwoPi;
            ambienceAudioEmitPoint(AmbiencePointKind::SignCreak,
                ctx.listener + glm::vec3(std::cos(ang) * 7.0f, 2.5f, std::sin(ang) * 7.0f), 0.45f);
        }
    }
    // Running water: caves (streams and rivers in the open are placed where they really are).
    g_mix.waterTimer -= dt;
    if (g_mix.waterTimer <= 0.0f) {
        g_mix.waterTimer = 4.5f + 2.5f * nextSchedRand();
        if (ctx.cave > 0.35f) {
            const float ang = nextSchedRand() * kTwoPi;
            ambienceAudioEmitPoint(AmbiencePointKind::RunningWater,
                ctx.listener + glm::vec3(std::cos(ang) * 12.0f, -0.5f, std::sin(ang) * 12.0f),
                0.50f);
        }
    }
    // Animals: forest at dusk and night.
    g_mix.animalTimer -= dt;
    if (g_mix.animalTimer <= 0.0f) {
        g_mix.animalTimer = 6.0f + 5.0f * nextSchedRand();
        if (ctx.forest > 0.45f && !ctx.indoors && day < 0.60f) {
            const float ang = nextSchedRand() * kTwoPi;
            ambienceAudioEmitPoint(AmbiencePointKind::Animal,
                ctx.listener + glm::vec3(std::cos(ang) * 16.0f, 1.0f, std::sin(ang) * 16.0f),
                0.50f);
        }
    }
}

void logLiveIfChanged() {
    if (g_selfTestQuiet) return;
    bool changed = false;
    for (int b = 0; b < kBedCount; ++b) {
        if (std::fabs(g_mix.bedGain[b] - g_mix.loggedBed[b]) > 0.06f) changed = true;
    }
    for (int m = 0; m < kMusicCount; ++m) {
        if (std::fabs(g_mix.musicGain[m] - g_mix.loggedMusic[m]) > 0.06f) changed = true;
    }
    if (!changed) return;
    for (int b = 0; b < kBedCount; ++b) g_mix.loggedBed[b] = g_mix.bedGain[b];
    for (int m = 0; m < kMusicCount; ++m) g_mix.loggedMusic[m] = g_mix.musicGain[m];
    std::printf("[ambience] live beds=wind:%.2f,forest:%.2f,rain:%.2f,fire:%.2f,tavern:%.2f,"
                "crowd:%.2f,cave:%.2f music=calm:%.2f,tension:%.2f,danger:%.2f duck=%.2f voices=%d/%d\n",
        static_cast<double>(g_mix.bedGain[0]), static_cast<double>(g_mix.bedGain[1]),
        static_cast<double>(g_mix.bedGain[2]), static_cast<double>(g_mix.bedGain[3]),
        static_cast<double>(g_mix.bedGain[4]), static_cast<double>(g_mix.bedGain[5]),
        static_cast<double>(g_mix.bedGain[6]), static_cast<double>(g_mix.musicGain[0]),
        static_cast<double>(g_mix.musicGain[1]), static_cast<double>(g_mix.musicGain[2]),
        static_cast<double>(g_mix.duckGain),
        static_cast<int>(g_pointVoices.size() + kBedCount + kMusicCount), kMaxVoices);
}

bool banksDistinct(const LoopBank* banks, int count) {
    for (int i = 0; i < count; ++i) {
        if (banks[i].samples.empty() || banks[i].rms < 0.01f || banks[i].peak < 0.05f) return false;
        for (int j = i + 1; j < count; ++j) {
            const bool rmsDiff = std::fabs(banks[i].rms - banks[j].rms) > 0.012f;
            const bool zcrDiff = std::fabs(banks[i].zcr - banks[j].zcr) > 55.0f;
            const bool lenDiff = banks[i].samples.size() != banks[j].samples.size();
            if (!rmsDiff && !zcrDiff && !lenDiff) return false;
        }
    }
    return true;
}

} // namespace

void ambienceAudioInit() {
    if (g_attempted) return;
    g_attempted = true;
    buildBanks();
    resetMixState();
    // Wire loud impacts into the ducking envelope and share the effects bus volume.
    impactAudioSetLoudCallback(&ambienceAudioNotifyLoudEvent);
    impactAudioSetEffectsGain(g_mix.volumes[3]);
    audio_mixer::init();
    // Start loop voices on the shared stereo mixer buses; gains stay at zero until
    // the place/weather/danger targets ramp them in.
    for (int b = 0; b < kBedCount; ++b) {
        if (!g_beds[b].samples.empty()) {
            g_bedVoices[b] = audio_mixer::playLoop(g_beds[b].samples.data(),
                g_beds[b].samples.size(), 0.0f, 0.0f, 0.0f, audio_mixer::BusAmbience);
        }
    }
    for (int m = 0; m < kMusicCount; ++m) {
        if (!g_music[m].samples.empty()) {
            g_musicVoices[m] = audio_mixer::playLoop(g_music[m].samples.data(),
                g_music[m].samples.size(), 0.0f, 0.0f, 0.0f, audio_mixer::BusMusic);
        }
    }
    audio_mixer::setBusVolume(audio_mixer::BusAmbience, g_mix.volumes[0]);
    audio_mixer::setBusVolume(audio_mixer::BusMusic, g_mix.volumes[1]);
    audio_mixer::setBusVolume(audio_mixer::BusVoice, g_mix.volumes[2]);
    audio_mixer::setBusVolume(audio_mixer::BusEffects, g_mix.volumes[3]);
    g_initialized = true;
    const audio_mixer::Telemetry mix = audio_mixer::telemetry();
    std::printf("[ambience] procedural ambience ready (48000 Hz stereo mixer, beds=%d music=%d "
                "point=%d voices=%d, device=%s; music bpm=%.0f bars=%d stems=%d loop=%.2fs)\n",
        kBedCount, kMusicCount, kPointCount, kMaxVoices, mix.deviceOpen ? "on" : "headless",
        static_cast<double>(kMusicBpm), kMusicBars, kMusicStems,
        static_cast<double>(kMusicSamples) / kSampleRate);
}

void ambienceAudioShutdown() {
    for (int b = 0; b < kBedCount; ++b) g_bedVoices[b] = 0;
    for (int m = 0; m < kMusicCount; ++m) g_musicVoices[m] = 0;
    for (PointVoice& v : g_pointVoices) {
        if (v.handle != 0) audio_mixer::stopVoice(v.handle);
    }
    g_pointVoices.clear();
    g_initialized = false;
}

void ambienceAudioUpdate(const AmbienceContext& context) {
    buildBanks();
    const float dt = std::clamp(context.dt, 0.0f, 0.25f);
    g_listener = context.listener;
    float targetBed[kBedCount];
    float targetMusic[kMusicCount];
    evaluateTargets(context, targetBed, targetMusic);
    const float bedK = dt > 0.0f ? approxExp(dt / kBedTau) : 0.0f;
    for (int b = 0; b < kBedCount; ++b) {
        g_mix.bedGain[b] += (targetBed[b] - g_mix.bedGain[b]) * bedK;
        g_mix.bedGain[b] = std::clamp(g_mix.bedGain[b], 0.0f, 1.0f);
    }
    const float musicK = dt > 0.0f ? approxExp(dt / kMusicTau) : 0.0f;
    for (int m = 0; m < kMusicCount; ++m) {
        g_mix.musicGain[m] += (targetMusic[m] - g_mix.musicGain[m]) * musicK;
        g_mix.musicGain[m] = std::clamp(g_mix.musicGain[m], 0.0f, 1.0f);
    }
    if (g_mix.duckTimer > 0.0f) g_mix.duckTimer = std::max(0.0f, g_mix.duckTimer - dt);
    const float duckTarget = g_mix.duckTimer > 0.0f ? g_mix.duckHoldTarget : 1.0f;
    const float duckTau = g_mix.duckTimer > 0.0f ? kDuckAttackTau : kDuckReleaseTau;
    const float duckK = dt > 0.0f ? approxExp(dt / duckTau) : 0.0f;
    g_mix.duckGain += (duckTarget - g_mix.duckGain) * duckK;
    g_mix.duckGain = std::clamp(g_mix.duckGain, 0.0f, 1.0f);
    g_mix.birdSilence = std::max(0.0f, g_mix.birdSilence - dt);

    schedulePoints(context, dt);
    expirePointVoices(dt);
    applyMixerState();

    int dominant = 0;
    if (g_mix.musicGain[MusicTension] > g_mix.musicGain[dominant]) dominant = MusicTension;
    if (g_mix.musicGain[MusicDanger] > g_mix.musicGain[dominant]) dominant = MusicDanger;
    if (dominant != g_mix.lastDominantMusic) {
        if (!g_selfTestQuiet) {
            std::printf("[ambience] music layer=%s -> %s (calm=%.2f tension=%.2f danger=%.2f)\n",
                kMusicNames[g_mix.lastDominantMusic], kMusicNames[dominant],
                static_cast<double>(g_mix.musicGain[MusicCalm]),
                static_cast<double>(g_mix.musicGain[MusicTension]),
                static_cast<double>(g_mix.musicGain[MusicDanger]));
        }
        g_mix.lastDominantMusic = dominant;
    }
    g_mix.logTimer -= dt;
    if (g_mix.logTimer <= 0.0f) {
        g_mix.logTimer = 1.20f;
        logLiveIfChanged();
    }
}

void ambienceAudioSetVolumes(float ambience, float music, float voice, float effects) {
    const float next[4] = {std::clamp(ambience, 0.0f, 2.0f), std::clamp(music, 0.0f, 2.0f),
        std::clamp(voice, 0.0f, 2.0f), std::clamp(effects, 0.0f, 2.0f)};
    bool changed = false;
    for (int i = 0; i < 4; ++i) {
        if (std::fabs(g_mix.volumes[i] - next[i]) > 1e-4f) changed = true;
        g_mix.volumes[i] = next[i];
    }
    impactAudioSetEffectsGain(g_mix.volumes[3]);
    audio_mixer::setBusVolume(audio_mixer::BusAmbience, g_mix.volumes[0]);
    audio_mixer::setBusVolume(audio_mixer::BusMusic, g_mix.volumes[1]);
    audio_mixer::setBusVolume(audio_mixer::BusVoice, g_mix.volumes[2]);
    audio_mixer::setBusVolume(audio_mixer::BusEffects, g_mix.volumes[3]);
    if (!changed) return;
    std::printf("[ambience] volumes ambience=%.2f music=%.2f voice=%.2f effects=%.2f\n",
        static_cast<double>(g_mix.volumes[0]), static_cast<double>(g_mix.volumes[1]),
        static_cast<double>(g_mix.volumes[2]), static_cast<double>(g_mix.volumes[3]));
}

void ambienceAudioNotifyLoudEvent(float strength) {
    buildBanks();
    const float s = std::clamp(strength, 0.05f, 2.0f);
    const float target = std::clamp(1.0f - 0.55f * s, 0.25f, 0.95f);
    const bool fresh = g_mix.duckTimer <= 0.02f || target < g_mix.duckHoldTarget - 0.02f;
    g_mix.duckTimer = kDuckHold;
    g_mix.duckHoldTarget = target;
    if (fresh && !g_selfTestQuiet) {
        std::printf("[ambience] duck %.2f -> %.2f (loud event strength=%.2f)\n",
            static_cast<double>(g_mix.duckGain), static_cast<double>(target),
            static_cast<double>(s));
    }
}

void ambienceAudioExplosion(const glm::vec3& position, float strength) {
    buildBanks();
    const float s = std::clamp(strength, 0.25f, 2.0f);
    g_mix.birdSilence = kBirdSilenceSeconds * std::clamp(s, 0.6f, 1.5f);
    g_mix.birdTimer = 0.35f;
    ambienceAudioNotifyLoudEvent(s);
    std::printf("[ambience] explosion at (%.2f %.2f %.2f) strength=%.2f birds silent for %.1fs\n",
        static_cast<double>(position.x), static_cast<double>(position.y),
        static_cast<double>(position.z), static_cast<double>(s),
        static_cast<double>(g_mix.birdSilence));
}

void ambienceAudioEmitPoint(AmbiencePointKind kind, const glm::vec3& position, float strength) {
    buildBanks();
    const int idx = std::clamp(static_cast<int>(kind), 0, kPointCount - 1);
    if (idx == static_cast<int>(AmbiencePointKind::Birds) && g_mix.birdSilence > 0.0f) {
        ++g_mix.birdsSuppressed;
        std::printf("[ambience] point suppressed kind=birds silence=%.1fs\n",
            static_cast<double>(g_mix.birdSilence));
        return;
    }
    const float dist = glm::length(position - g_listener);
    const float att = 1.0f / (1.0f + dist * 0.09f + dist * dist * 0.0025f);
    const float gain = std::clamp(strength, 0.05f, 1.5f) * std::clamp(att, 0.05f, 1.0f);
    if (static_cast<int>(g_pointVoices.size()) >= kMaxPointVoices) {
        std::printf("[ambience] voice limit reached (%d) dropping oldest kind=%s\n", kMaxVoices,
            kPointNames[g_pointVoices.front().kind]);
        if (g_pointVoices.front().handle != 0) {
            audio_mixer::stopVoice(g_pointVoices.front().handle);
        }
        g_pointVoices.erase(g_pointVoices.begin());
    }
    PointVoice v;
    v.kind = idx;
    v.gain = gain;
    v.pos = position;
    v.remaining = static_cast<float>(g_points[idx].samples.size()) / static_cast<float>(kSampleRate);
    audio_mixer::OneShot shot;
    shot.samples = g_points[idx].samples.data();
    shot.count = g_points[idx].samples.size();
    shot.gain = gain;
    shot.pan = audio_mixer::panForSource(position);
    float lowpassHz = 0.0f;
    {
        const acoustics::PathResult path = impactAudioAcousticWorld().trace(g_listener, position);
        if (path.ok) lowpassHz = path.lowpassHz;
    }
    shot.lowpassHz = lowpassHz;
    shot.bus = audio_mixer::BusAmbience;
    v.handle = audio_mixer::playOneShot(shot);
    g_pointVoices.push_back(v);
    ++g_mix.pointEvents;
    if (idx == static_cast<int>(AmbiencePointKind::Birds)) ++g_mix.birdsEmitted;
    std::printf("[ambience] point kind=%s pos=(%.1f %.1f %.1f) dist=%.1f gain=%.2f voices=%d\n",
        kPointNames[idx], static_cast<double>(position.x), static_cast<double>(position.y),
        static_cast<double>(position.z), static_cast<double>(dist),
        static_cast<double>(gain),
        static_cast<int>(g_pointVoices.size() + kBedCount + kMusicCount));
}

const char* ambienceBedName(int index) {
    return index >= 0 && index < kBedCount ? kBedNames[index] : "unknown";
}

namespace {

// Loop health metrics for one bed: length, seam continuity (mean step across the
// wrap boundary vs the interior) and envelope smoothness (max jump between
// adjacent 0.25 s RMS windows relative to peak; a looping "wave" pump shows up
// as a large env step).
bool measureBedLoop(const LoopBank& b, double& loopSeconds, double& seamRatio, double& envStep) {
    const size_t count = b.samples.size();
    if (count < static_cast<size_t>(kSampleRate) || b.peak <= 1e-6f) {
        loopSeconds = seamRatio = envStep = 0.0;
        return false;
    }
    loopSeconds = static_cast<double>(count) / static_cast<double>(kSampleRate);
    double interior = 0.0;
    size_t interiorN = 0;
    for (size_t i = 0; i + 1 < count; i += 37) {
        interior += std::fabs(static_cast<double>(b.samples[i + 1]) - b.samples[i]);
        ++interiorN;
    }
    interior /= static_cast<double>(std::max<size_t>(1, interiorN));
    const int w = 480;
    double seam = 0.0;
    int seamN = 0;
    const int n = static_cast<int>(count);
    for (int k = -w; k < w; ++k) {
        const size_t a = static_cast<size_t>((k + n) % n);
        const size_t c = static_cast<size_t>((k + 1 + n) % n);
        seam += std::fabs(static_cast<double>(b.samples[c]) - b.samples[a]);
        ++seamN;
    }
    seam /= static_cast<double>(seamN);
    seamRatio = interior > 1e-9 ? seam / interior : 0.0;
    const size_t win = static_cast<size_t>(0.5f * kSampleRate);
    const size_t windows = count / win;
    double prevRms = 0.0;
    double maxStep = 0.0;
    for (size_t i = 0; i < windows; ++i) {
        double sum2 = 0.0;
        for (size_t k = 0; k < win; ++k) {
            const float v = b.samples[i * win + k];
            sum2 += static_cast<double>(v) * v;
        }
        const double rms = std::sqrt(sum2 / static_cast<double>(win));
        if (i > 0) maxStep = std::max(maxStep, std::fabs(rms - prevRms));
        prevRms = rms;
    }
    envStep = maxStep / static_cast<double>(b.peak);
    return true;
}

} // namespace

bool ambienceWindLoopCheck(std::string& report) {
    buildBanks();
    const LoopBank& b = g_beds[BedWind];
    double loopSeconds = 0.0, seamRatio = 0.0, envStep = 0.0;
    if (!measureBedLoop(b, loopSeconds, seamRatio, envStep)) {
        report = "wind bank empty -> FAIL";
        return false;
    }
    const bool pass = loopSeconds >= 20.0 && seamRatio > 0.25 && seamRatio < 2.5 &&
        envStep < 0.12;
    char buf[192];
    std::snprintf(buf, sizeof(buf),
        "wind loop=%.2fs seam_ratio=%.2f env_step=%.3f peak=%.2f -> %s", loopSeconds,
        seamRatio, envStep, static_cast<double>(b.peak), pass ? "PASS" : "FAIL");
    report = buf;
    return pass;
}

bool ambienceBedLoopsCheck(std::string& report) {
    buildBanks();
    bool pass = true;
    double minLoop = 1e9, maxSeam = 0.0, worstNoiseEnv = 0.0, worstEventEnv = 0.0;
    char details[512];
    details[0] = '\0';
    size_t used = 0;
    for (int bed = 0; bed < kBedCount; ++bed) {
        double loopSeconds = 0.0, seamRatio = 0.0, envStep = 0.0;
        const bool ok = measureBedLoop(g_beds[bed], loopSeconds, seamRatio, envStep);
        // Continuous noise beds (wind, forest, rain) must stay smooth so they never
        // pump like waves; event beds (fire crackle, clinks, crowd, cave drips) may
        // spike on their discrete events.
        const bool noiseBed = bed == BedWind || bed == BedForest || bed == BedRain;
        const double envLimit = noiseBed ? 0.18 : 0.35;
        const bool bedOk = ok && loopSeconds >= 6.0 && seamRatio > 0.25 && seamRatio < 2.5 &&
            envStep < envLimit;
        if (noiseBed) worstNoiseEnv = std::max(worstNoiseEnv, envStep);
        else worstEventEnv = std::max(worstEventEnv, envStep);
        if (!bedOk) pass = false;
        minLoop = std::min(minLoop, ok ? loopSeconds : 0.0);
        maxSeam = std::max(maxSeam, seamRatio);
        if (used + 56 < sizeof(details)) {
            const int w = std::snprintf(details + used, sizeof(details) - used, "%s%s=%.1fs/env%.2f",
                bed == 0 ? "" : " ", kBedNames[bed], loopSeconds, envStep);
            if (w > 0) used += static_cast<size_t>(w);
        }
    }
    char buf[768];
    std::snprintf(buf, sizeof(buf),
        "beds=%d [%s] min_loop=%.2fs max_seam_ratio=%.2f noise_env=%.3f event_env=%.3f -> %s",
        kBedCount, details, minLoop, maxSeam, worstNoiseEnv, worstEventEnv,
        pass ? "PASS" : "FAIL");
    report = buf;
    return pass;
}

const char* ambienceMusicLayerName(int index) {
    return (index >= 0 && index < kMusicCount) ? kMusicNames[index] : "?";
}

AmbienceMusicInfo ambienceMusicInfo() {
    AmbienceMusicInfo info;
    info.bpm = kMusicBpm;
    info.beatsPerBar = kMusicBeatsPerBar;
    info.bars = kMusicBars;
    info.stems = kMusicStems;
    info.loopSeconds = static_cast<float>(kMusicSamples) / static_cast<float>(kSampleRate);
    return info;
}

const char* ambiencePointName(AmbiencePointKind kind) {
    const int idx = std::clamp(static_cast<int>(kind), 0, kPointCount - 1);
    return kPointNames[idx];
}

AmbienceReport ambienceAudioReport() {
    AmbienceReport r;
    r.running = g_initialized;
    int activeBeds = 0;
    for (int b = 0; b < kBedCount; ++b) {
        r.bedGain[b] = g_mix.bedGain[b];
        if (g_mix.bedGain[b] > 0.01f) ++activeBeds;
    }
    int activeMusic = 0;
    for (int m = 0; m < kMusicCount; ++m) {
        r.musicGain[m] = g_mix.musicGain[m];
        if (g_mix.musicGain[m] > 0.01f) ++activeMusic;
    }
    for (int i = 0; i < 4; ++i) r.volumes[i] = g_mix.volumes[i];
    r.duckGain = g_mix.duckGain;
    r.activeBeds = activeBeds;
    r.activeMusic = activeMusic;
    r.pointVoices = static_cast<int>(g_pointVoices.size());
    r.activeVoices = std::min(kMaxVoices, activeBeds + activeMusic + r.pointVoices);
    r.maxVoices = kMaxVoices;
    r.birdSilence = g_mix.birdSilence;
    r.birdsEmitted = g_mix.birdsEmitted;
    r.birdsSuppressed = g_mix.birdsSuppressed;
    r.pointEvents = g_mix.pointEvents;
    return r;
}

bool ambienceAudioSelfTest(std::string& report) {
    buildBanks();
    const bool bedsOk = banksDistinct(g_beds, kBedCount);
    const bool musicBanksOk = banksDistinct(g_music, kMusicCount);
    const bool tempoMapOk = g_music[0].samples.size() == static_cast<size_t>(kMusicSamples) &&
        g_music[1].samples.size() == static_cast<size_t>(kMusicSamples) &&
        g_music[2].samples.size() == static_cast<size_t>(kMusicSamples);
    // Beat sync: the danger layer must be louder on beats than off the beat.
    bool beatSyncOk = false;
    if (tempoMapOk) {
        const std::vector<float>& d = g_music[MusicDanger].samples;
        const int win = kMusicBeatSamples / 6;
        double onBeat = 0.0;
        double offBeat = 0.0;
        for (int beat = 0; beat < kMusicBeatsTotal; ++beat) {
            const size_t a = static_cast<size_t>(beat * kMusicBeatSamples);
            for (int i = 0; i < win; ++i) {
                const float on = d[a + static_cast<size_t>(i)];
                const float off = d[a + static_cast<size_t>(kMusicBeatSamples / 2 + i)];
                onBeat += static_cast<double>(on) * on;
                offBeat += static_cast<double>(off) * off;
            }
        }
        beatSyncOk = onBeat > offBeat * 1.15;
    }
    const bool pointBanksOk = banksDistinct(g_points, kPointCount);

    // Target blend checks (pure): place/weather/time drive the beds.
    AmbienceContext c;
    c.timeOfDay = 10.0f;
    float bed[kBedCount];
    float mus[kMusicCount];
    evaluateTargets(c, bed, mus);
    const bool calmOk = mus[MusicCalm] > 0.95f && mus[MusicDanger] < 0.01f;
    c.forest = 1.0f;
    evaluateTargets(c, bed, mus);
    const bool forestOk = bed[BedForest] > 0.50f && bed[BedWind] < 0.40f;
    c.forest = 0.0f;
    c.rain = 1.0f;
    c.wind = 10.0f;
    evaluateTargets(c, bed, mus);
    const bool rainOk = bed[BedRain] > 0.70f && bed[BedWind] > 0.50f;
    c.rain = 0.0f;
    c.wind = 0.0f;
    c.tavern = 1.0f;
    evaluateTargets(c, bed, mus);
    const bool tavernOk = bed[BedTavern] > 0.80f;
    c.tavern = 0.0f;
    c.cave = 1.0f;
    evaluateTargets(c, bed, mus);
    const bool caveOk = bed[BedCave] > 0.80f;
    c.cave = 0.0f;
    c.fire = 1.0f;
    evaluateTargets(c, bed, mus);
    const bool fireOk = bed[BedFire] > 0.80f;
    c.fire = 0.0f;
    c.danger = 1.0f;
    evaluateTargets(c, bed, mus);
    const bool dangerOk = mus[MusicDanger] > 0.95f && mus[MusicCalm] < 0.01f;
    c.danger = 0.5f;
    evaluateTargets(c, bed, mus);
    const bool tensionOk = mus[MusicTension] > 0.80f && mus[MusicCalm] < 0.25f &&
        mus[MusicDanger] < 0.01f;
    c.danger = 0.0f;
    c.forest = 1.0f;
    c.timeOfDay = 23.0f;
    evaluateTargets(c, bed, mus);
    const bool nightOk = bed[BedForest] < 0.01f && daylightFactor(23.0f) < 0.01f &&
        daylightFactor(12.0f) > 0.99f;
    const bool blendOk = calmOk && forestOk && rainOk && tavernOk && caveOk && fireOk;
    const bool musicOk = musicBanksOk && tempoMapOk && beatSyncOk && dangerOk && tensionOk && nightOk;

    // Smoothing: continuous crossfade, no hard cut on danger change.
    resetMixState();
    g_selfTestQuiet = true;
    AmbienceContext sim;
    sim.timeOfDay = 10.0f;
    sim.forest = 1.0f;
    sim.listener = glm::vec3(0.0f, 1.6f, 0.0f);
    sim.dt = 1.0f / 60.0f;
    for (int i = 0; i < 240; ++i) ambienceAudioUpdate(sim); // 4 s
    const bool birdsOk = g_mix.birdsEmitted >= 1;
    const bool voicesOk = (static_cast<int>(g_pointVoices.size()) + kBedCount + kMusicCount) <= kMaxVoices;
    const int emittedBefore = g_mix.birdsEmitted;
    ambienceAudioExplosion(glm::vec3(8.0f, 2.0f, 8.0f), 1.0f);
    for (int i = 0; i < 120; ++i) ambienceAudioUpdate(sim); // 2 s
    const bool silenceOk = g_mix.birdSilence > 0.0f && g_mix.birdsEmitted == emittedBefore &&
        g_mix.birdsSuppressed >= 1;
    // Duck drops on a loud event and recovers without a cut.
    ambienceAudioNotifyLoudEvent(1.0f);
    for (int i = 0; i < 3; ++i) ambienceAudioUpdate(sim);
    const bool duckDropped = g_mix.duckGain < 0.85f;
    for (int i = 0; i < 300; ++i) ambienceAudioUpdate(sim); // 5 s
    const bool duckRecovered = g_mix.duckGain > 0.95f;
    // Music crossfade: calm -> danger over 1.5 s, then back.
    g_mix.birdSilence = 0.0f;
    sim.forest = 0.0f;
    sim.danger = 1.0f;
    float maxStep = 0.0f;
    float prevCalm = g_mix.musicGain[MusicCalm];
    for (int i = 0; i < 90; ++i) {
        ambienceAudioUpdate(sim);
        maxStep = std::max(maxStep, std::fabs(g_mix.musicGain[MusicCalm] - prevCalm));
        prevCalm = g_mix.musicGain[MusicCalm];
    }
    const bool musicFadeOk = g_mix.musicGain[MusicDanger] > 0.80f && maxStep < 0.05f;
    const bool pointOk = pointBanksOk && birdsOk && silenceOk;
    const bool duckOk = duckDropped && duckRecovered;
    g_selfTestQuiet = false;
    resetMixState();

    const bool pass = bedsOk && blendOk && musicOk && pointOk && duckOk && voicesOk &&
        musicFadeOk;
    char buf[256];
    std::snprintf(buf, sizeof(buf),
        "beds=%d distinct=%d blend=%d point=%d birds=%d duck=%d music=%d voices=%d -> %s",
        kBedCount, bedsOk ? 1 : 0, blendOk ? 1 : 0, pointOk ? 1 : 0, birdsOk ? 1 : 0,
        duckOk ? 1 : 0, musicOk && musicFadeOk ? 1 : 0, voicesOk ? 1 : 0,
        pass ? "PASS" : "FAIL");
    report = buf;
    return pass;
}
