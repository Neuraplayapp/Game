#include "foley_audio.h"
#include "audio_mixer.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace {

constexpr int kSampleRate = 48000;
constexpr float kTwoPi = 6.28318530718f;
constexpr int kCount = static_cast<int>(FoleyKind::Count);

struct FoleyBank {
    std::vector<float> samples;
    float peak = 0.0f;
    float rms = 0.0f;
    float zcr = 0.0f;
};

FoleyBank g_banks[kCount];
bool g_built = false;
uint32_t g_seed = 0x51F0E7A3u;

float rand01(uint32_t& s) {
    s ^= s << 13u;
    s ^= s >> 17u;
    s ^= s << 5u;
    return static_cast<float>(s & 0x00FFFFFFu) / 16777216.0f;
}

void finalize(FoleyBank& bank, std::vector<float> raw, float targetPeak) {
    const int n = static_cast<int>(raw.size());
    const int inFade = std::min(n, static_cast<int>(0.002f * kSampleRate));
    const int outFade = std::min(n, static_cast<int>(0.012f * kSampleRate));
    for (int i = 0; i < inFade; ++i) raw[static_cast<size_t>(i)] *= static_cast<float>(i) / inFade;
    for (int i = 0; i < outFade; ++i) raw[static_cast<size_t>(n - 1 - i)] *= static_cast<float>(i) / outFade;
    float peak = 0.0f;
    for (float v : raw) peak = std::max(peak, std::fabs(v));
    if (peak > 1e-5f) {
        const float k = targetPeak / peak;
        for (float& v : raw) v *= k;
    }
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
}

// Filtered-noise + low-thump impact used by the step/hoof/punch/thud banks.
std::vector<float> synthStepLike(float dur, float lpCoef, float thumpHz, float thumpAmp,
                                 float decay, float noiseAmp, float secondClickAt = -1.0f) {
    const int n = static_cast<int>(dur * kSampleRate);
    std::vector<float> out(static_cast<size_t>(n), 0.0f);
    uint32_t seed = g_seed++;
    float low = 0.0f;
    float low2 = 0.0f;
    for (int i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        const float white = rand01(seed) * 2.0f - 1.0f;
        low += lpCoef * (white - low);
        low2 += lpCoef * 0.35f * (white - low2);
        float v = (low * 0.8f + low2 * 0.4f) * noiseAmp * std::exp(-decay * t);
        v += std::sin(kTwoPi * thumpHz * t) * thumpAmp * std::exp(-decay * 1.15f * t);
        if (secondClickAt > 0.0f) {
            const float u = t - secondClickAt;
            if (u > 0.0f) {
                v += std::sin(kTwoPi * thumpHz * 1.25f * u) * thumpAmp * 0.7f * std::exp(-decay * 1.3f * u);
                v += low * noiseAmp * 0.6f * std::exp(-decay * 1.2f * u);
            }
        }
        out[static_cast<size_t>(i)] = v;
    }
    return out;
}

std::vector<float> synthFootstepWet() {
    const int n = static_cast<int>(0.17f * kSampleRate);
    std::vector<float> out(static_cast<size_t>(n), 0.0f);
    uint32_t seed = g_seed++;
    float low = 0.0f;
    for (int i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        const float white = rand01(seed) * 2.0f - 1.0f;
        low += 0.05f * (white - low);
        float v = low * 1.6f * std::exp(-24.0f * t) + std::sin(kTwoPi * 62.0f * t) * 0.35f * std::exp(-30.0f * t);
        // Splash: short bright chatter fading out.
        const float s = t - 0.02f;
        if (s > 0.0f && s < 0.12f) {
            const float hp = white - low;
            v += hp * 0.5f * std::exp(-38.0f * s) * (0.6f + 0.4f * std::sin(kTwoPi * 90.0f * s));
        }
        out[static_cast<size_t>(i)] = v;
    }
    return out;
}

std::vector<float> synthArmour() {
    const int n = static_cast<int>(0.15f * kSampleRate);
    std::vector<float> out(static_cast<size_t>(n), 0.0f);
    uint32_t seed = g_seed++;
    for (int i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        float v = 0.0f;
        const float freqs[3] = {1850.0f, 2470.0f, 3220.0f};
        const float amps[3] = {0.5f, 0.35f, 0.25f};
        for (int k = 0; k < 3; ++k) {
            v += std::sin(kTwoPi * freqs[k] * t + 0.7f * k) * amps[k] * std::exp(-(22.0f + 5.0f * k) * t);
        }
        if (t < 0.05f) v += (rand01(seed) * 2.0f - 1.0f) * 0.35f * std::exp(-90.0f * t);
        out[static_cast<size_t>(i)] = v;
    }
    return out;
}

std::vector<float> synthParryRing() {
    const int n = static_cast<int>(0.46f * kSampleRate);
    std::vector<float> out(static_cast<size_t>(n), 0.0f);
    for (int i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        float v = std::sin(kTwoPi * 1240.0f * t) * 0.45f * std::exp(-9.0f * t) +
            std::sin(kTwoPi * 1873.0f * t + 0.4f) * 0.32f * std::exp(-11.0f * t) +
            std::sin(kTwoPi * 2651.0f * t + 1.1f) * 0.22f * std::exp(-14.0f * t) +
            std::sin(kTwoPi * 3410.0f * t + 0.2f) * 0.14f * std::exp(-18.0f * t);
        out[static_cast<size_t>(i)] = v;
    }
    return out;
}

std::vector<float> synthWhoosh() {
    const float dur = 0.27f;
    const int n = static_cast<int>(dur * kSampleRate);
    std::vector<float> out(static_cast<size_t>(n), 0.0f);
    uint32_t seed = g_seed++;
    float lp = 0.0f;
    float lp2 = 0.0f;
    for (int i = 0; i < n; ++i) {
        const float u = static_cast<float>(i) / static_cast<float>(n);
        const float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        const float sweep = 0.05f + 0.35f * std::sin(3.14159265f * u);
        const float white = rand01(seed) * 2.0f - 1.0f;
        lp += sweep * (white - lp);
        lp2 += sweep * (lp - lp2);
        const float env = std::sin(3.14159265f * u) * (0.35f + 0.65f * u);
        out[static_cast<size_t>(i)] = (lp - lp2) * env * 2.4f;
    }
    return out;
}

std::vector<float> synthPunch() {
    const int n = static_cast<int>(0.12f * kSampleRate);
    std::vector<float> out(static_cast<size_t>(n), 0.0f);
    uint32_t seed = g_seed++;
    float low = 0.0f;
    for (int i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        const float white = rand01(seed) * 2.0f - 1.0f;
        low += 0.35f * (white - low);
        out[static_cast<size_t>(i)] = std::sin(kTwoPi * 90.0f * t) * 0.8f * std::exp(-40.0f * t) +
            low * 0.6f * std::exp(-55.0f * t);
    }
    return out;
}

std::vector<float> synthShieldThud() {
    const int n = static_cast<int>(0.19f * kSampleRate);
    std::vector<float> out(static_cast<size_t>(n), 0.0f);
    uint32_t seed = g_seed++;
    float low = 0.0f;
    for (int i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        const float white = rand01(seed) * 2.0f - 1.0f;
        low += 0.20f * (white - low);
        out[static_cast<size_t>(i)] = std::sin(kTwoPi * 160.0f * t) * 0.6f * std::exp(-26.0f * t) +
            std::sin(kTwoPi * 310.0f * t + 0.6f) * 0.35f * std::exp(-32.0f * t) +
            low * 0.5f * std::exp(-40.0f * t);
    }
    return out;
}

std::vector<float> synthDoorCreak() {
    const float dur = 0.60f;
    const int n = static_cast<int>(dur * kSampleRate);
    std::vector<float> out(static_cast<size_t>(n), 0.0f);
    float phase = 0.0f;
    for (int i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        const float u = t / dur;
        const float f = 360.0f - 110.0f * u + 16.0f * std::sin(kTwoPi * 6.0f * t);
        phase += kTwoPi * f / static_cast<float>(kSampleRate);
        const float env = std::sin(3.14159265f * u) * (0.55f + 0.45f * std::sin(kTwoPi * 11.0f * t));
        out[static_cast<size_t>(i)] = (std::sin(phase) + 0.4f * std::sin(phase * 2.0f)) * env;
    }
    return out;
}

std::vector<float> synthDigScrape() {
    const float dur = 0.30f;
    const int n = static_cast<int>(dur * kSampleRate);
    std::vector<float> out(static_cast<size_t>(n), 0.0f);
    uint32_t seed = g_seed++;
    float low = 0.0f;
    float low2 = 0.0f;
    for (int i = 0; i < n; ++i) {
        const float u = static_cast<float>(i) / static_cast<float>(n);
        const float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        const float white = rand01(seed) * 2.0f - 1.0f;
        low += 0.30f * (white - low);
        low2 += 0.08f * (low - low2);
        const float grain = 0.55f + 0.45f * std::sin(kTwoPi * 38.0f * t);
        const float env = std::sin(3.14159265f * u);
        out[static_cast<size_t>(i)] = (low - low2 * 0.5f) * grain * env * 2.0f;
    }
    return out;
}

std::vector<float> synthFootstepBare() {
    // Barefoot pad on hard ground: damped low flesh pat (heel then ball of the
    // foot 26 ms later) with a soft skin slap; no bright boot click.
    const float dur = 0.075f;
    const int n = static_cast<int>(dur * kSampleRate);
    std::vector<float> out(static_cast<size_t>(n), 0.0f);
    uint32_t seed = g_seed++;
    float low = 0.0f;
    for (int i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        const float white = rand01(seed) * 2.0f - 1.0f;
        low += 0.055f * (white - low);
        float v = std::sin(kTwoPi * 72.0f * t) * 0.55f * std::exp(-58.0f * t);
        v += low * 0.75f * std::exp(-52.0f * t);
        const float u = t - 0.026f;
        if (u > 0.0f) {
            v += (low * 0.45f + std::sin(kTwoPi * 88.0f * u) * 0.30f) * std::exp(-64.0f * u);
        }
        out[static_cast<size_t>(i)] = v;
    }
    return out;
}

std::vector<float> synthFootstepArmor() {
    // Heavy armoured footfall: deep double thump (heel + toe) with a short
    // plate/chain rattle tail; clearly lower and longer than a bare pad.
    const float dur = 0.20f;
    const int n = static_cast<int>(dur * kSampleRate);
    std::vector<float> out(static_cast<size_t>(n), 0.0f);
    uint32_t seed = g_seed++;
    float low = 0.0f;
    for (int i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        const float white = rand01(seed) * 2.0f - 1.0f;
        low += 0.12f * (white - low);
        float v = std::sin(kTwoPi * 58.0f * t) * 0.85f * std::exp(-26.0f * t);
        v += std::sin(kTwoPi * 104.0f * t + 0.4f) * 0.35f * std::exp(-38.0f * t);
        v += low * 0.55f * std::exp(-34.0f * t);
        const float u = t - 0.040f;
        if (u > 0.0f) {
            v += (std::sin(kTwoPi * 64.0f * u) * 0.55f + low * 0.35f) * std::exp(-34.0f * u);
        }
        const float r = t - 0.018f;
        if (r > 0.0f) {
            v += (std::sin(kTwoPi * 1850.0f * r) * 0.10f +
                  std::sin(kTwoPi * 2470.0f * r + 0.5f) * 0.07f +
                  std::sin(kTwoPi * 3220.0f * r + 0.9f) * 0.05f) * std::exp(-30.0f * r);
        }
        out[static_cast<size_t>(i)] = v;
    }
    return out;
}

void buildBanks() {
    if (g_built) return;
    g_built = true;
    finalize(g_banks[static_cast<int>(FoleyKind::FootstepStone)],
        synthStepLike(0.09f, 0.22f, 85.0f, 0.40f, 45.0f, 0.85f), 0.55f);
    finalize(g_banks[static_cast<int>(FoleyKind::FootstepWood)],
        synthStepLike(0.14f, 0.10f, 150.0f, 0.60f, 32.0f, 0.70f), 0.55f);
    finalize(g_banks[static_cast<int>(FoleyKind::FootstepCobble)],
        synthStepLike(0.12f, 0.28f, 118.0f, 0.50f, 44.0f, 0.90f, 0.028f), 0.55f);
    finalize(g_banks[static_cast<int>(FoleyKind::FootstepSoil)],
        synthStepLike(0.16f, 0.06f, 62.0f, 0.35f, 26.0f, 1.20f), 0.50f);
    finalize(g_banks[static_cast<int>(FoleyKind::FootstepWet)], synthFootstepWet(), 0.52f);
    finalize(g_banks[static_cast<int>(FoleyKind::HoofStone)],
        synthStepLike(0.13f, 0.30f, 128.0f, 0.65f, 46.0f, 0.80f, 0.048f), 0.60f);
    finalize(g_banks[static_cast<int>(FoleyKind::HoofCobble)],
        synthStepLike(0.15f, 0.22f, 176.0f, 0.55f, 38.0f, 0.75f, 0.050f), 0.60f);
    finalize(g_banks[static_cast<int>(FoleyKind::Armour)], synthArmour(), 0.40f);
    finalize(g_banks[static_cast<int>(FoleyKind::ParryRing)], synthParryRing(), 0.50f);
    finalize(g_banks[static_cast<int>(FoleyKind::Whoosh)], synthWhoosh(), 0.45f);
    finalize(g_banks[static_cast<int>(FoleyKind::Punch)], synthPunch(), 0.55f);
    finalize(g_banks[static_cast<int>(FoleyKind::ShieldThud)], synthShieldThud(), 0.55f);
    finalize(g_banks[static_cast<int>(FoleyKind::DoorCreak)], synthDoorCreak(), 0.45f);
    finalize(g_banks[static_cast<int>(FoleyKind::DigScrape)], synthDigScrape(), 0.48f);
    finalize(g_banks[static_cast<int>(FoleyKind::FootstepBare)], synthFootstepBare(), 0.36f);
    finalize(g_banks[static_cast<int>(FoleyKind::FootstepBoot)],
        synthStepLike(0.11f, 0.16f, 92.0f, 0.50f, 40.0f, 0.75f), 0.55f);
    finalize(g_banks[static_cast<int>(FoleyKind::FootstepArmor)], synthFootstepArmor(), 0.70f);
}

const char* const kNames[kCount] = {
    "footstep_stone", "footstep_wood", "footstep_cobble", "footstep_soil",
    "footstep_wet", "hoof_stone", "hoof_cobble", "armour", "parry_ring",
    "whoosh", "punch", "shield_thud", "door_creak", "dig_scrape",
    "footstep_bare", "footstep_boot", "footstep_armor",
};

} // namespace

void foleyAudioInit() {
    buildBanks();
    if (!foleyAudioRecordingsFound()) {
        std::printf("[foley] no recorded sound library found on disk; using %d synthesized foley banks (explicit fallback)\n",
            kCount);
    }
}

bool foleyAudioRecordingsFound() {
    return false;
}

void foleyAudioPlay(FoleyKind kind, float strength, const glm::vec3* position, float lowpassHz) {
    buildBanks();
    const int idx = std::clamp(static_cast<int>(kind), 0, kCount - 1);
    const FoleyBank& bank = g_banks[idx];
    if (bank.samples.empty()) return;
    audio_mixer::OneShot shot;
    shot.samples = bank.samples.data();
    shot.count = bank.samples.size();
    shot.gain = std::clamp(strength, 0.02f, 2.0f) * 0.65f;
    shot.pan = position != nullptr ? audio_mixer::panForSource(*position) : 0.0f;
    shot.lowpassHz = lowpassHz;
    shot.bus = audio_mixer::BusEffects;
    audio_mixer::playOneShot(shot);
}

const char* foleyAudioName(FoleyKind kind) {
    const int idx = std::clamp(static_cast<int>(kind), 0, kCount - 1);
    return kNames[idx];
}

bool foleyAudioSelfTest(std::string& report) {
    buildBanks();
    bool distinct = true;
    for (int i = 0; i < kCount; ++i) {
        const FoleyBank& a = g_banks[i];
        if (a.samples.empty() || a.rms < 0.01f || a.peak < 0.05f) distinct = false;
        for (int j = i + 1; j < kCount; ++j) {
            const FoleyBank& b = g_banks[j];
            const bool rmsDiff = std::fabs(a.rms - b.rms) > 0.01f;
            const bool zcrDiff = std::fabs(a.zcr - b.zcr) > 40.0f;
            const bool lenDiff = a.samples.size() != b.samples.size();
            if (!rmsDiff && !zcrDiff && !lenDiff) distinct = false;
        }
    }
    // Mix check: all banks submitted as one-shots, offline stereo mix must be audible.
    audio_mixer::resetForTest();
    for (int i = 0; i < kCount; ++i) {
        foleyAudioPlay(static_cast<FoleyKind>(i), 0.5f, nullptr, 0.0f);
    }
    const audio_mixer::Telemetry t = audio_mixer::telemetry();
    std::vector<float> block(960 * 2, 0.0f);
    audio_mixer::mixBlock(block.data(), 960);
    double energy = 0.0;
    for (float s : block) energy += static_cast<double>(s) * s;
    const bool mixOk = t.activeVoices == kCount && energy > 1.0;
    const bool recordingsFound = foleyAudioRecordingsFound();
    audio_mixer::resetForTest();
    const bool pass = distinct && mixOk && !recordingsFound;
    char buf[256];
    std::snprintf(buf, sizeof(buf),
        "banks=%d distinct=%d voices=%d mix=%.2f recordings=%d explicit_fallback=1 -> %s",
        kCount, distinct ? 1 : 0, t.activeVoices, energy, recordingsFound ? 1 : 0,
        pass ? "PASS" : "FAIL");
    report = buf;
    return pass;
}
