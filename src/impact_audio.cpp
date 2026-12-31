#include "impact_audio.h"
#include "acoustics.h"
#include "audio_mixer.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

constexpr int kSampleRate = 48000;
constexpr int kMaterialSlots = 8;

struct SoundBank {
    std::vector<float> samples;
    float gain = 1.0f;
};

bool g_attempted = false;
SoundBank g_bank[5]; // index: 0 stone, 1 wood, 2 slate, 3 cobble/soil, 4 generic
SoundBank g_collapseBank[5];
std::chrono::steady_clock::time_point g_lastPlay[kMaterialSlots];
std::chrono::steady_clock::time_point g_lastCollapse[kMaterialSlots];
const char* const kBankNames[5] = {"stone", "timber", "slate", "cobble", "generic"};

constexpr int kToolCats = 4;
constexpr int kTargetCats = 4;
constexpr int kWeightCount = 3;
const char* const kToolNames[kToolCats] = {"iron", "wood", "stone", "water"};
const char* const kTargetNames[kTargetCats] = {"stone", "wood", "cobble", "slate"};
const char* const kWeightNames[kWeightCount] = {"light", "medium", "heavy"};

struct PairBank {
    SoundBank bank;
    std::string name;
};
PairBank g_pair[kToolCats][kTargetCats][kWeightCount];
bool g_pairsBuilt = false;
std::chrono::steady_clock::time_point g_lastPair[kToolCats][kTargetCats][kWeightCount];

acoustics::World g_acousticWorld;
bool g_acousticWorldInit = false;
bool g_listenerSet = false;
glm::vec3 g_listener{0.0f};
float g_effectsGain = 1.0f;
void (*g_loudCallback)(float) = nullptr;

void notifyLoudEvent(float strength) {
    if (g_loudCallback != nullptr) g_loudCallback(strength);
}

float rand01(uint32_t& s) {
    s ^= s << 13u;
    s ^= s >> 17u;
    s ^= s << 5u;
    return static_cast<float>(s & 0x00FFFFFFu) / 16777216.0f;
}

std::vector<float> synthImpact(float duration, float lowCoef, float noiseDecay,
                               float thumpFreq, float thumpDecay, float thumpAmp,
                               float clickDecay, float clickAmp, float roughness,
                               float roughnessHz, uint32_t seed) {
    const int count = static_cast<int>(duration * static_cast<float>(kSampleRate));
    std::vector<float> out(static_cast<size_t>(count), 0.0f);
    float low = 0.0f;
    float low2 = 0.0f;
    for (int i = 0; i < count; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        const float white = rand01(seed) * 2.0f - 1.0f;
        low += lowCoef * (white - low);
        low2 += (lowCoef * 0.35f) * (low - low2);
        const float bright = white - low;
        float amp = std::exp(-noiseDecay * t) * low * 1.6f +
            std::exp(-clickDecay * t) * bright * clickAmp;
        if (roughness > 0.0f) {
            amp *= 1.0f - roughness * 0.5f +
                roughness * 0.5f * std::sin(6.2831853f * roughnessHz * t + 1.3f);
        }
        amp += thumpAmp * std::sin(6.2831853f * thumpFreq * t) * std::exp(-thumpDecay * t);
        // Short fade-in avoids a click on the very first sample; fade-out ends cleanly.
        const float in = std::min(1.0f, t / 0.002f);
        const float outFade = std::clamp((duration - t) / 0.03f, 0.0f, 1.0f);
        out[static_cast<size_t>(i)] = amp * in * outFade;
    }
    float peak = 0.0f;
    for (float v : out) peak = std::max(peak, std::fabs(v));
    if (peak > 1e-5f) {
        const float norm = 0.65f / peak;
        for (float& v : out) v *= norm;
    }
    return out;
}

void buildBank() {
    g_bank[0].samples = synthImpact(0.42f, 0.065f, 11.0f, 82.0f, 17.0f, 0.55f, 65.0f, 0.55f,
        0.0f, 0.0f, 0x1234567u); // stone crack + deep thud
    g_bank[1].samples = synthImpact(0.30f, 0.22f, 15.0f, 165.0f, 22.0f, 0.42f, 80.0f, 0.35f,
        0.0f, 0.0f, 0x2345678u); // timber knock / splinter
    g_bank[2].samples = synthImpact(0.46f, 0.42f, 19.0f, 310.0f, 28.0f, 0.18f, 95.0f, 0.75f,
        0.35f, 23.0f, 0x3456789u); // slate clatter
    g_bank[3].samples = synthImpact(0.38f, 0.12f, 10.0f, 110.0f, 19.0f, 0.38f, 60.0f, 0.45f,
        0.55f, 37.0f, 0x456789Au); // cobble/soil crunch
    g_bank[4].samples = synthImpact(0.32f, 0.14f, 13.0f, 120.0f, 20.0f, 0.35f, 70.0f, 0.40f,
        0.0f, 0.0f, 0x56789ABu);
    g_bank[0].gain = 1.0f;
    g_bank[1].gain = 0.95f;
    g_bank[2].gain = 0.85f;
    g_bank[3].gain = 0.95f;
    g_bank[4].gain = 0.85f;
    // Collapse rumbles: long low decay with material colour and debris crackle.
    g_collapseBank[0].samples = synthImpact(1.45f, 0.030f, 2.2f, 41.0f, 2.15f, 0.85f, 22.0f, 0.20f,
        0.35f, 7.0f, 0x6111001u);
    g_collapseBank[1].samples = synthImpact(1.20f, 0.075f, 3.0f, 72.0f, 2.8f, 0.62f, 26.0f, 0.24f,
        0.25f, 9.0f, 0x6111002u);
    g_collapseBank[2].samples = synthImpact(1.55f, 0.16f, 3.6f, 128.0f, 3.4f, 0.38f, 38.0f, 0.55f,
        0.55f, 19.0f, 0x6111003u);
    g_collapseBank[3].samples = synthImpact(1.30f, 0.055f, 2.5f, 55.0f, 2.4f, 0.72f, 24.0f, 0.22f,
        0.50f, 13.0f, 0x6111004u);
    g_collapseBank[4].samples = synthImpact(1.10f, 0.060f, 2.8f, 60.0f, 2.6f, 0.55f, 25.0f, 0.20f,
        0.0f, 0.0f, 0x6111005u);
    for (int i = 0; i < 5; ++i) g_collapseBank[i].gain = g_bank[i].gain;
}

int bankIndexForMaterial(int materialId) {
    switch (materialId) {
        case 5: return 1; // timber
        case 6: return 2; // slate
        case 7: return 3; // cobble/soil
        case 4: return 0; // masonry
        case 2: return 4; // generic chips
        default: return 0;
    }
}

int targetCatForMaterial(int materialId) {
    switch (materialId) {
        case 5: return 1; // timber
        case 7: return 2; // cobble / soil
        case 6: return 3; // slate
        default: return 0; // stone / masonry
    }
}

void ensurePairBanks() {
    if (g_pairsBuilt) return;
    g_pairsBuilt = true;
    struct TargetBase {
        float lowCoef, noiseDecay, thumpFreq, thumpDecay, thumpAmp;
        float clickDecay, clickAmp, roughness, roughnessHz;
    };
    static const TargetBase targets[kTargetCats] = {
        {0.065f, 11.0f, 82.0f, 17.0f, 0.55f, 65.0f, 0.55f, 0.00f, 0.0f},   // stone
        {0.220f, 15.0f, 165.0f, 22.0f, 0.42f, 80.0f, 0.35f, 0.00f, 0.0f},  // wood
        {0.120f, 10.0f, 110.0f, 19.0f, 0.38f, 60.0f, 0.45f, 0.55f, 37.0f}, // cobble
        {0.420f, 19.0f, 310.0f, 28.0f, 0.18f, 95.0f, 0.75f, 0.35f, 23.0f},
    };
    static const float toolThumpMul[kToolCats] = {1.15f, 0.85f, 0.95f, 1.30f};
    static const float toolClickMul[kToolCats] = {1.35f, 0.80f, 1.00f, 0.55f};
    static const float toolDecayMul[kToolCats] = {1.20f, 0.90f, 1.00f, 0.70f};
    for (int ti = 0; ti < kToolCats; ++ti) {
        for (int tc = 0; tc < kTargetCats; ++tc) {
            for (int wi = 0; wi < kWeightCount; ++wi) {
                const TargetBase& b = targets[tc];
                const bool light = wi == 0;
                const bool heavy = wi == 2;
                const float dur = 0.22f + (heavy ? 0.28f : (wi == 1 ? 0.14f : 0.0f));
                const float lowCoef = b.lowCoef * (heavy ? 0.72f : (light ? 1.25f : 1.0f));
                const float noiseDecay = b.noiseDecay * toolDecayMul[ti] *
                    (heavy ? 0.70f : (light ? 1.40f : 1.0f));
                const float thumpFreq = b.thumpFreq * toolThumpMul[ti] *
                    (heavy ? 0.80f : (light ? 1.25f : 1.0f));
                const float thumpDecay = b.thumpDecay *
                    (heavy ? 0.65f : (light ? 1.35f : 1.0f));
                const float thumpAmp = b.thumpAmp * (heavy ? 1.20f : (light ? 0.75f : 1.0f));
                const float clickDecay = b.clickDecay * toolClickMul[ti] *
                    (heavy ? 0.75f : (light ? 1.35f : 1.0f));
                const float clickAmp = b.clickAmp * toolClickMul[ti] *
                    (heavy ? 1.10f : (light ? 0.80f : 1.0f));
                const float roughness = b.roughness * (ti == 3 ? 0.40f : 1.0f);
                const float roughHz = b.roughnessHz * (ti == 3 ? 1.40f : 1.0f);
                const uint32_t seed = 0x9E3779B9u ^
                    (static_cast<uint32_t>(ti + 1) * 0x85EBCA6Bu) ^
                    (static_cast<uint32_t>(tc + 1) * 0xC2B2AE35u) ^
                    (static_cast<uint32_t>(wi + 1) * 0x27D4EB2Fu);
                PairBank& pb = g_pair[ti][tc][wi];
                pb.bank.samples = synthImpact(dur, lowCoef, noiseDecay, thumpFreq,
                    thumpDecay, thumpAmp, clickDecay, clickAmp, roughness, roughHz, seed);
                pb.bank.gain = heavy ? 1.10f : (light ? 0.72f : 0.92f);
                pb.name = std::string(kToolNames[ti]) + "_on_" + kTargetNames[tc] +
                    "_" + kWeightNames[wi];
            }
        }
    }
}

acoustics::World& ensureAcousticWorld() {
    if (!g_acousticWorldInit) {
        g_acousticWorld = acoustics::World();
        const int hall = g_acousticWorld.addRoom("keep_hall",
            glm::vec3(-8.0f, 1.5f, 0.0f), glm::vec3(4.0f, 1.5f, 4.0f), 0.90f);
        const int court = g_acousticWorld.addRoom("courtyard",
            glm::vec3(4.0f, 3.0f, 6.0f), glm::vec3(8.0f, 3.0f, 8.0f), 0.40f);
        g_acousticWorld.addPortal(hall, court, glm::vec3(-4.0f, 1.5f, 0.0f),
            acoustics::Surface::Door, 2.0f);
        g_acousticWorldInit = true;
    }
    return g_acousticWorld;
}

void emitBank(const SoundBank& bank, const std::string& bankName, int materialId,
              const char* pairName, const char* toolName, const char* targetName,
              const char* weightName, float strength, float acousticGain,
              float wet, float reverbTime, const glm::vec3* position, float lowpassHz,
              std::chrono::steady_clock::time_point& lastPlay,
              double minIntervalMs, bool pairLog) {
    const double durSec = static_cast<double>(bank.samples.size()) / kSampleRate;
    if (bank.samples.empty()) return;
    notifyLoudEvent(std::clamp(strength, 0.05f, 2.0f));
    if (!audio_mixer::telemetry().deviceOpen) {
        if (pairLog) {
            std::printf("[audio] pair tool=%s target=%s weight=%s bank=%s dur=%.2fs "
                        "peak=%.3f energy=%.2f acoustic_gain=%.2f wet=%.2f reverb=%.2f "
                        "(no output device)\n",
                toolName, targetName, weightName, bankName.c_str(), durSec,
                static_cast<double>(0.65f * bank.gain * acousticGain * g_effectsGain),
                static_cast<double>(strength), static_cast<double>(acousticGain),
                static_cast<double>(wet), static_cast<double>(reverbTime));
        } else {
            std::printf("[audio] at material=%d bank=%s acoustic_gain=%.2f wet=%.2f "
                        "reverb=%.2f strength=%.2f (no output device)\n",
                materialId, bankName.c_str(), static_cast<double>(acousticGain),
                static_cast<double>(wet), static_cast<double>(reverbTime),
                static_cast<double>(strength));
        }
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    const double sinceMs = std::chrono::duration<double, std::milli>(now - lastPlay).count();
    if (sinceMs < minIntervalMs) return;
    lastPlay = now;
    const float gain = std::clamp(strength, 0.05f, 2.0f) * bank.gain * acousticGain *
        g_effectsGain;
    const float pan = position != nullptr ? audio_mixer::panForSource(*position) : 0.0f;
    audio_mixer::OneShot dry;
    dry.samples = bank.samples.data();
    dry.count = bank.samples.size();
    dry.gain = gain;
    dry.pan = pan;
    dry.lowpassHz = lowpassHz;
    dry.bus = audio_mixer::BusEffects;
    audio_mixer::playOneShot(dry);
    if (wet > 0.01f && reverbTime > 0.02f) {
        const int delay = std::max(1, static_cast<int>(0.055f * reverbTime * 2.0f * kSampleRate));
        for (int rep = 0; rep < 3; ++rep) {
            const float amp = wet * (rep == 0 ? 0.35f : (rep == 1 ? 0.18f : 0.08f));
            audio_mixer::OneShot echo = dry;
            echo.gain = gain * amp;
            echo.delayFrames = delay * (rep + 1);
            audio_mixer::playOneShot(echo);
        }
    }
    if (pairLog) {
        std::printf("[audio] pair tool=%s target=%s weight=%s bank=%s dur=%.2fs "
                    "peak=%.3f energy=%.2f acoustic_gain=%.2f wet=%.2f reverb=%.2f\n",
            toolName, targetName, weightName, bankName.c_str(), durSec,
            static_cast<double>(0.65f * bank.gain * acousticGain * g_effectsGain),
            static_cast<double>(strength), static_cast<double>(acousticGain),
            static_cast<double>(wet), static_cast<double>(reverbTime));
    } else {
        std::printf("[audio] at material=%d bank=%s acoustic_gain=%.2f wet=%.2f "
                    "reverb=%.2f strength=%.2f\n",
            materialId, bankName.c_str(), static_cast<double>(acousticGain),
            static_cast<double>(wet), static_cast<double>(reverbTime),
            static_cast<double>(strength));
    }
    (void)pairName;
}

} // namespace

void impactAudioInit() {
    if (g_attempted) return;
    g_attempted = true;
    buildBank();
    // Synthesize the material-pair banks and the acoustic room world at startup
    // so the first break does not pay the lazy-build cost inside the frame.
    ensurePairBanks();
    ensureAcousticWorld();
    audio_mixer::init();
    const audio_mixer::Telemetry mix = audio_mixer::telemetry();
    std::printf("[audio] procedural impact sounds ready (48 kHz stereo mixer effects bus, %zu ms stone, device=%s)\n",
        g_bank[0].samples.size() / 48u, mix.deviceOpen ? "on" : "headless");
}

void impactAudioShutdown() {
    audio_mixer::shutdown();
}

void playImpactSound(int materialId, float strength) {
    const int slot = std::clamp(materialId, 0, kMaterialSlots - 1);
    const int idx = bankIndexForMaterial(materialId);
    const SoundBank& bank = g_bank[idx];
    notifyLoudEvent(std::clamp(strength, 0.05f, 2.0f));
    if (bank.samples.empty() || !audio_mixer::telemetry().deviceOpen) {
        if (!bank.samples.empty()) {
            std::printf("[audio] impact material=%d bank=%s dur=%.2fs peak=%.3f strength=%.2f (no output device)\n",
                materialId, kBankNames[idx], static_cast<double>(bank.samples.size()) / kSampleRate,
                static_cast<double>(0.65f * bank.gain * g_effectsGain), static_cast<double>(strength));
        }
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    const double sinceMs = std::chrono::duration<double, std::milli>(now - g_lastPlay[slot]).count();
    if (sinceMs < 45.0) return;
    g_lastPlay[slot] = now;
    const float gain = std::clamp(strength, 0.05f, 2.0f) * bank.gain * g_effectsGain;
    audio_mixer::OneShot shot;
    shot.samples = bank.samples.data();
    shot.count = bank.samples.size();
    shot.gain = gain;
    shot.pan = 0.0f;
    shot.lowpassHz = 0.0f;
    shot.bus = audio_mixer::BusEffects;
    audio_mixer::playOneShot(shot);
    std::printf("[audio] impact material=%d bank=%s dur=%.2fs peak=%.3f strength=%.2f\n",
        materialId, kBankNames[idx], static_cast<double>(bank.samples.size()) / kSampleRate,
        static_cast<double>(0.65f * bank.gain * g_effectsGain), static_cast<double>(strength));
}

void playCollapseSound(int materialId, float strength, float sizeScale) {
    const int slot = std::clamp(materialId, 0, kMaterialSlots - 1);
    const int idx = bankIndexForMaterial(materialId);
    const SoundBank& bank = g_collapseBank[idx];
    const double durSec = static_cast<double>(bank.samples.size()) / kSampleRate;
    if (!bank.samples.empty()) notifyLoudEvent(std::clamp(strength, 0.05f, 1.5f));
    if (!bank.samples.empty() && !audio_mixer::telemetry().deviceOpen) {
        std::printf("[audio] collapse material=%d bank=%s dur=%.2fs peak=%.3f strength=%.2f (no output device)\n",
            materialId, kBankNames[idx], durSec, static_cast<double>(0.65f * bank.gain * g_effectsGain),
            static_cast<double>(strength));
        return;
    }
    if (bank.samples.empty()) return;
    const auto now = std::chrono::steady_clock::now();
    const double sinceMs = std::chrono::duration<double, std::milli>(now - g_lastCollapse[slot]).count();
    if (sinceMs < 180.0) return;
    g_lastCollapse[slot] = now;
    const float gain = std::clamp(strength, 0.05f, 1.5f) * bank.gain * g_effectsGain;
    const float size = std::clamp(sizeScale, 0.5f, 1.6f);
    audio_mixer::OneShot shot;
    shot.samples = bank.samples.data();
    shot.count = bank.samples.size();
    shot.gain = gain;
    shot.rate = std::clamp(1.0f / size, 0.625f, 2.0f);
    shot.pan = 0.0f;
    shot.lowpassHz = 0.0f;
    shot.bus = audio_mixer::BusEffects;
    audio_mixer::playOneShot(shot);
    std::printf("[audio] collapse material=%d bank=%s dur=%.2fs peak=%.3f strength=%.2f\n",
        materialId, kBankNames[idx], durSec, static_cast<double>(0.65f * bank.gain * g_effectsGain),
        static_cast<double>(strength));
}

void impactAudioSetListener(const glm::vec3& position) {
    g_listener = position;
    g_listenerSet = true;
    audio_mixer::setListenerPosition(position);
}

void impactAudioClearListener() {
    g_listenerSet = false;
}

int impactAudioBreakWall(const glm::vec3& position, float radius) {
    acoustics::World& world = ensureAcousticWorld();
    const int changes = world.breakWall(position, radius, acoustics::Surface::ThickStone);
    if (changes > 0) {
        std::printf("[audio] acoustic break at (%.2f %.2f %.2f) r=%.2f changes=%d "
                    "portals=%zu rooms=%zu\n",
            static_cast<double>(position.x), static_cast<double>(position.y),
            static_cast<double>(position.z), static_cast<double>(radius), changes,
            world.portalCount(), world.roomCount());
    } else {
        std::printf("[audio] wall break at (%.2f %.2f %.2f) r=%.2f changes=0 "
                    "portals=%zu rooms=%zu\n",
            static_cast<double>(position.x), static_cast<double>(position.y),
            static_cast<double>(position.z), static_cast<double>(radius),
            world.portalCount(), world.roomCount());
    }
    return changes;
}

acoustics::World& impactAudioAcousticWorld() {
    return ensureAcousticWorld();
}

void impactAudioSetLoudCallback(void (*callback)(float strength)) {
    g_loudCallback = callback;
}

void impactAudioSetEffectsGain(float gain) {
    g_effectsGain = std::clamp(gain, 0.0f, 2.0f);
}

float impactAudioEffectsGain() {
    return g_effectsGain;
}

void playImpactSoundAt(int materialId, float strength, const glm::vec3& position) {
    if (!g_listenerSet) {
        playImpactSound(materialId, strength);
        return;
    }
    const int slot = std::clamp(materialId, 0, kMaterialSlots - 1);
    const int idx = bankIndexForMaterial(materialId);
    const acoustics::PathResult path = ensureAcousticWorld().trace(g_listener, position);
    const float acousticGain = path.ok ? std::clamp(path.gain, 0.02f, 1.5f) : 0.02f;
    if (!path.ok) {
        std::printf("[audio] at material=%d blocked path from (%.2f %.2f %.2f) to (%.2f %.2f %.2f)\n",
            materialId, static_cast<double>(g_listener.x),
            static_cast<double>(g_listener.y), static_cast<double>(g_listener.z),
            static_cast<double>(position.x), static_cast<double>(position.y),
            static_cast<double>(position.z));
    }
    emitBank(g_bank[idx], kBankNames[idx], materialId, nullptr, "", "", "",
        strength, acousticGain, path.wet, path.reverbTime, &position, path.lowpassHz,
        g_lastPlay[slot], 45.0, false);
}

const char* impactPairBankName(int toolMaterial, int targetMaterial, float energy) {
    ensurePairBanks();
    const int ti = std::clamp(toolMaterial - 1, 0, kToolCats - 1);
    const int tc = targetCatForMaterial(targetMaterial);
    const int wi = energy < 0.35f ? 0 : (energy < 0.75f ? 1 : 2);
    return g_pair[ti][tc][wi].name.c_str();
}

void playImpactPair(int toolMaterial, int targetMaterial, float energy,
                    const glm::vec3* position) {
    ensurePairBanks();
    const int ti = std::clamp(toolMaterial - 1, 0, kToolCats - 1);
    const int tc = targetCatForMaterial(targetMaterial);
    const int wi = energy < 0.35f ? 0 : (energy < 0.75f ? 1 : 2);
    PairBank& pb = g_pair[ti][tc][wi];
    float acousticGain = 1.0f;
    float wet = 0.0f;
    float reverbTime = 0.18f;
    float lowpassHz = 20000.0f;
    if (position != nullptr && g_listenerSet) {
        const acoustics::PathResult path = ensureAcousticWorld().trace(g_listener, *position);
        acousticGain = path.ok ? std::clamp(path.gain, 0.02f, 1.5f) : 0.02f;
        wet = path.wet;
        reverbTime = path.reverbTime;
        lowpassHz = path.lowpassHz;
    }
    emitBank(pb.bank, pb.name, targetMaterial, pb.name.c_str(), kToolNames[ti],
        kTargetNames[tc], kWeightNames[wi], std::clamp(energy, 0.05f, 2.0f),
        acousticGain, wet, reverbTime, position, lowpassHz, g_lastPair[ti][tc][wi], 30.0, true);
}

bool impactAudioSelfTest(std::string& report) {
    ensurePairBanks();
    const std::string p1 = impactPairBankName(kToolIron, 4, 0.20f);
    const std::string p2 = impactPairBankName(kToolWood, 5, 0.60f);
    const std::string p3 = impactPairBankName(kToolStone, 7, 0.95f);
    const std::string p4 = impactPairBankName(kToolIron, 6, 0.60f);
    const bool namesOk = p1 == "iron_on_stone_light" &&
        p2 == "wood_on_wood_medium" && p3 == "stone_on_cobble_heavy" &&
        p4 == "iron_on_slate_medium";
    const bool distinctOk = p1 != p2 && p2 != p3 && p3 != p4 && p1 != p4;

    g_acousticWorld = acoustics::World();
    g_acousticWorldInit = false;
    impactAudioClearListener();
    acoustics::World& world = ensureAcousticWorld();
    const glm::vec3 listener(2.0f, 1.5f, 6.0f);
    const glm::vec3 source(-8.0f, 1.5f, 0.0f);
    impactAudioSetListener(listener);
    const acoustics::PathResult before = world.trace(listener, source);
    const int changes = impactAudioBreakWall(glm::vec3(-4.0f, 1.5f, 0.0f), 1.0f);
    const acoustics::PathResult after = world.trace(listener, source);
    const bool acousticOk = before.ok && after.ok && before.portalsUsed == 1 &&
        after.portalsUsed == 1 && before.gain > 0.05f &&
        after.gain > before.gain * 1.8f && changes >= 1;

    playImpactSoundAt(4, 1.0f, source);
    playImpactPair(kToolIron, 4, 0.20f, &source);
    playImpactPair(kToolWood, 5, 0.60f, &source);
    playImpactPair(kToolStone, 7, 0.95f, &source);
    playImpactPair(kToolIron, 6, 0.60f, &source);

    const bool pass = namesOk && distinctOk && acousticOk;
    char buf[256];
    std::snprintf(buf, sizeof(buf),
        "pairs=%d distinct=%d acoustic=%d gain=%.2f->%.2f changes=%d calls=5 -> %s",
        namesOk ? 4 : 0, distinctOk ? 1 : 0, acousticOk ? 1 : 0,
        static_cast<double>(before.gain), static_cast<double>(after.gain), changes,
        pass ? "PASS" : "FAIL");
    report = buf;
    return pass;
}
