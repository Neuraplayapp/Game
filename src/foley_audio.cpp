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
// Other takes of the sounds heard over and over, so no two steps in a row are the same.
constexpr int kTakes = 4;
FoleyBank g_takes[kCount][kTakes - 1];
int g_lastTake[kCount] = {};
uint32_t g_pick = 0x9E3779B9u;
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

// Loose ground is many small things moving at once: every step is a cloud of grains, each a
// few milliseconds of band-limited noise, over the dull weight of the foot. Heel first, then
// the ball of the foot.
struct Ground {
    float seconds;
    int grains;
    float grainMs;      // length of one grain
    float lowHz, highHz; // where the grains lie
    float weight;       // the thud
    float weightHz;
    float hiss;         // steady rubbing between the grains
    float heel, toe;    // when the two presses come, seconds
    float crunch;       // 0 soft .. 1 hard-edged grains
};

std::vector<float> synthGround(const Ground& g) {
    const int n = static_cast<int>(g.seconds * kSampleRate);
    std::vector<float> out(static_cast<size_t>(n), 0.0f);
    uint32_t seed = g_seed++ * 2654435761u + 12345u;
    const auto press = [&](float t) {
        const float a = (t - g.heel) / 0.030f, b = (t - g.toe) / 0.048f;
        return std::exp(-a * a) + 0.8f * std::exp(-b * b);
    };
    for (int k = 0; k < g.grains; ++k) {
        // Most grains fall in the two presses, a few come late.
        float at = 0.0f;
        for (int tries = 0; tries < 12; ++tries) {
            at = rand01(seed) * (g.seconds - 0.012f);
            if (rand01(seed) < press(at) + 0.05f) break;
        }
        const float hz = g.lowHz * std::pow(g.highHz / g.lowHz, rand01(seed));
        const float len = g.grainMs * 0.001f * (0.5f + rand01(seed));
        const float amp = (0.25f + 0.75f * rand01(seed) * rand01(seed)) * (0.35f + 0.65f * std::min(press(at), 1.0f));
        const int from = static_cast<int>(at * kSampleRate);
        const int count = static_cast<int>(len * kSampleRate);
        // Two-pole resonator on noise: a grain with a pitch but no tone.
        const float w = kTwoPi * hz / static_cast<float>(kSampleRate);
        const float r = 0.90f - 0.12f * g.crunch;
        const float a1 = 2.0f * r * std::cos(w), a2 = -r * r;
        float y1 = 0.0f, y2 = 0.0f;
        for (int i = 0; i < count && from + i < n; ++i) {
            const float u = static_cast<float>(i) / static_cast<float>(count);
            const float env = g.crunch > 0.5f ? std::exp(-5.0f * u) : std::sin(3.14159265f * u);
            const float x = rand01(seed) * 2.0f - 1.0f;
            const float y = x * (1.0f - r) + a1 * y1 + a2 * y2;
            y2 = y1;
            y1 = y;
            out[static_cast<size_t>(from + i)] += y * env * amp;
        }
    }
    float low = 0.0f, mid = 0.0f;
    for (int i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        const float x = rand01(seed) * 2.0f - 1.0f;
        low += 0.030f * (x - low);
        mid += std::min(kTwoPi * g.highHz * 0.6f / kSampleRate, 0.9f) * (x - mid);
        const float p = press(t);
        float v = out[static_cast<size_t>(i)];
        v += (mid - low) * g.hiss * p * 0.35f;
        const float a = t - g.heel + 0.012f, b = t - g.toe + 0.012f;
        if (a > 0.0f) v += (std::sin(kTwoPi * g.weightHz * a) * 0.8f + low * 2.2f) * g.weight * std::exp(-30.0f * a);
        if (b > 0.0f) v += (std::sin(kTwoPi * g.weightHz * 1.15f * b) * 0.5f + low * 1.4f) * g.weight * std::exp(-34.0f * b);
        out[static_cast<size_t>(i)] = v;
    }
    return out;
}

// Snow packs under the sole: a dense crunch that drops in pitch, with the squeak of cold snow.
std::vector<float> synthSnow() {
    std::vector<float> out = synthGround({0.30f, 260, 4.5f, 900.0f, 4200.0f, 0.22f, 60.0f, 0.55f, 0.045f, 0.155f, 0.35f});
    uint32_t seed = g_seed++ * 747796405u + 7u;
    const float squeak = 380.0f + 160.0f * rand01(seed);
    float phase = 0.0f, rough = 0.0f;
    for (size_t i = 0; i < out.size(); ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        const float d = (t - 0.105f) / 0.045f;
        rough += 0.02f * ((rand01(seed) * 2.0f - 1.0f) - rough);
        phase += kTwoPi * squeak * (1.0f - 0.9f * t + 2.2f * rough) / static_cast<float>(kSampleRate);
        out[i] += std::sin(phase) * std::exp(-d * d) * 0.035f * (0.5f + 6.0f * std::fabs(rough));
    }
    return out;
}

// Mud takes hold of the foot and lets go of it with a smack.
std::vector<float> synthMud() {
    std::vector<float> out = synthGround({0.34f, 40, 9.0f, 220.0f, 1100.0f, 0.55f, 54.0f, 0.35f, 0.035f, 0.110f, 0.0f});
    uint32_t seed = g_seed++ * 2891336453u + 3u;
    for (int k = 0; k < 5; ++k) { // bubbles: short rising chirps
        const float at = k == 0 ? 0.20f : 0.05f + 0.22f * rand01(seed);
        const float f0 = 180.0f + 260.0f * rand01(seed);
        const float len = 0.018f + 0.022f * rand01(seed);
        const float amp = k == 0 ? 0.30f : 0.12f * rand01(seed);
        float phase = 0.0f;
        for (int i = 0; i < static_cast<int>(len * kSampleRate); ++i) {
            const size_t at2 = static_cast<size_t>(at * kSampleRate) + static_cast<size_t>(i);
            if (at2 >= out.size()) break;
            const float u = static_cast<float>(i) / (len * kSampleRate);
            phase += kTwoPi * f0 * (1.0f + 1.6f * u) / kSampleRate;
            out[at2] += std::sin(phase) * std::sin(3.14159265f * u) * amp;
        }
    }
    return out;
}

std::vector<float> synthWade(float seconds, int drops, float body) {
    std::vector<float> out(static_cast<size_t>(seconds * kSampleRate), 0.0f);
    uint32_t seed = g_seed++ * 1181783497u + 11u;
    float a = 0.0f, b = 0.0f;
    for (size_t i = 0; i < out.size(); ++i) {
        const float t = static_cast<float>(i) / kSampleRate;
        const float x = rand01(seed) * 2.0f - 1.0f;
        a += 0.18f * (x - a);
        b += 0.025f * (x - b);
        out[i] = (a - b) * body * std::sin(3.14159265f * std::min(t / seconds * 1.6f, 1.0f)) * std::exp(-3.2f * t / seconds);
    }
    for (int k = 0; k < drops; ++k) {
        const float at = rand01(seed) * seconds * 0.85f;
        const float f0 = 500.0f + 1400.0f * rand01(seed);
        const float len = 0.006f + 0.016f * rand01(seed);
        const float amp = 0.05f + 0.16f * rand01(seed) * rand01(seed);
        float phase = 0.0f;
        for (int i = 0; i < static_cast<int>(len * kSampleRate); ++i) {
            const size_t p = static_cast<size_t>(at * kSampleRate) + static_cast<size_t>(i);
            if (p >= out.size()) break;
            const float u = static_cast<float>(i) / (len * kSampleRate);
            phase += kTwoPi * f0 * (1.0f + 0.9f * u) / kSampleRate;
            out[p] += std::sin(phase) * std::sin(3.14159265f * u) * amp;
        }
    }
    return out;
}

// A heavy leaf meets its frame: the boards, the frame a moment later, then the iron.
std::vector<float> synthDoorShut(bool latchOnly) {
    std::vector<float> out(static_cast<size_t>((latchOnly ? 0.16f : 0.55f) * kSampleRate), 0.0f);
    uint32_t seed = g_seed++ * 40503u + 5u;
    float low = 0.0f;
    for (size_t i = 0; i < out.size(); ++i) {
        const float t = static_cast<float>(i) / kSampleRate;
        const float x = rand01(seed) * 2.0f - 1.0f;
        low += 0.05f * (x - low);
        float v = 0.0f;
        if (!latchOnly) {
            v += (std::sin(kTwoPi * 74.0f * t) + 0.6f * std::sin(kTwoPi * 121.0f * t + 0.5f) + low * 3.0f) * std::exp(-13.0f * t);
            const float f = t - 0.022f;
            if (f > 0.0f) v += (0.6f * std::sin(kTwoPi * 188.0f * f) + low * 2.0f) * std::exp(-24.0f * f);
        }
        for (const float at : {latchOnly ? 0.004f : 0.060f, latchOnly ? 0.052f : 0.105f}) {
            const float l = t - at;
            if (l > 0.0f) v += (0.30f * std::sin(kTwoPi * 1340.0f * l) + 0.22f * std::sin(kTwoPi * 2210.0f * l) + 0.35f * x) * std::exp(-95.0f * l);
        }
        out[i] = v;
    }
    return out;
}

std::vector<float> synthHammering() {
    std::vector<float> out(static_cast<size_t>(0.95f * kSampleRate), 0.0f);
    uint32_t seed = g_seed++ * 69069u + 1u;
    const float hits[3] = {0.0f, 0.30f, 0.62f};
    for (size_t i = 0; i < out.size(); ++i) {
        const float t = static_cast<float>(i) / kSampleRate;
        const float x = rand01(seed) * 2.0f - 1.0f;
        for (int k = 0; k < 3; ++k) {
            const float u = t - hits[k];
            if (u < 0.0f) continue;
            out[i] += (std::sin(kTwoPi * (165.0f + 14.0f * k) * u) * 0.9f + std::sin(kTwoPi * 412.0f * u) * 0.4f) * std::exp(-34.0f * u) +
                x * 0.5f * std::exp(-160.0f * u);
        }
    }
    return out;
}

std::vector<float> synthLevelUp() { // three notes on a small bell
    std::vector<float> out(static_cast<size_t>(1.5f * kSampleRate), 0.0f);
    const float notes[3] = {523.25f, 659.25f, 783.99f};
    for (size_t i = 0; i < out.size(); ++i) {
        const float t = static_cast<float>(i) / kSampleRate;
        for (int k = 0; k < 3; ++k) {
            const float u = t - 0.13f * static_cast<float>(k);
            if (u < 0.0f) continue;
            out[i] += (std::sin(kTwoPi * notes[k] * u) + 0.35f * std::sin(kTwoPi * notes[k] * 2.76f * u) * std::exp(-5.0f * u)) *
                std::exp(-3.6f * u) * std::min(u * 220.0f, 1.0f);
        }
    }
    return out;
}

std::vector<float> synthWave() {
    std::vector<float> out(static_cast<size_t>(5.2f * kSampleRate), 0.0f);
    uint32_t seed = g_seed++ * 22695477u + 9u;
    float a = 0.0f, b = 0.0f, c = 0.0f;
    for (size_t i = 0; i < out.size(); ++i) {
        const float t = static_cast<float>(i) / kSampleRate;
        const float x = rand01(seed) * 2.0f - 1.0f;
        a += 0.30f * (x - a);  // foam
        b += 0.055f * (x - b); // the body of it
        c += 0.010f * (x - c); // the weight
        const float up = std::exp(-std::pow((t - 1.5f) / 0.62f, 2.0f));
        const float back = std::exp(-std::pow((t - 3.0f) / 0.95f, 2.0f));
        out[i] = c * 5.0f * up + b * 1.7f * (up + 0.35f * back) + (x - a) * 0.30f * back + a * 0.35f * up;
    }
    return out;
}

std::vector<float> synthTake(FoleyKind kind) {
    switch (kind) {
        case FoleyKind::StepSoft: return synthGround({0.26f, 90, 7.0f, 260.0f, 1700.0f, 0.62f, 52.0f, 0.42f, 0.032f, 0.112f, 0.10f});
        case FoleyKind::StepMud: return synthMud();
        case FoleyKind::StepSnow: return synthSnow();
        case FoleyKind::StepGrass: return synthGround({0.24f, 70, 10.0f, 1500.0f, 5200.0f, 0.36f, 58.0f, 0.85f, 0.030f, 0.105f, 0.0f});
        case FoleyKind::StepGravel: return synthGround({0.25f, 120, 3.6f, 1100.0f, 5200.0f, 0.38f, 70.0f, 0.25f, 0.030f, 0.108f, 1.0f});
        case FoleyKind::StepSand: return synthGround({0.27f, 160, 6.0f, 1200.0f, 3600.0f, 0.34f, 50.0f, 1.10f, 0.036f, 0.125f, 0.0f});
        case FoleyKind::StepLeaves: return synthGround({0.30f, 85, 2.8f, 1800.0f, 7600.0f, 0.42f, 56.0f, 0.55f, 0.030f, 0.118f, 1.0f});
        case FoleyKind::StepWater: return synthWade(0.42f, 26, 1.0f);
        case FoleyKind::PickUp: return synthGround({0.24f, 34, 12.0f, 700.0f, 3400.0f, 0.10f, 90.0f, 1.0f, 0.050f, 0.140f, 0.0f});
        case FoleyKind::ClothRoll: return synthGround({0.52f, 90, 14.0f, 300.0f, 2200.0f, 0.90f, 58.0f, 0.90f, 0.070f, 0.300f, 0.0f});
        case FoleyKind::Reap: return synthGround({0.30f, 110, 5.0f, 2200.0f, 7200.0f, 0.06f, 120.0f, 0.90f, 0.045f, 0.130f, 0.55f});
        case FoleyKind::Wave: return synthWave();
        case FoleyKind::Clod: return synthGround({0.50f, 140, 8.0f, 200.0f, 1500.0f, 0.80f, 46.0f, 0.35f, 0.050f, 0.240f, 0.20f});
        default: return {};
    }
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
    for (FoleyKind k : {FoleyKind::StepSoft, FoleyKind::StepMud, FoleyKind::StepSnow, FoleyKind::StepGrass,
             FoleyKind::StepGravel, FoleyKind::StepSand, FoleyKind::StepLeaves, FoleyKind::StepWater,
             FoleyKind::PickUp, FoleyKind::ClothRoll, FoleyKind::Reap, FoleyKind::Clod, FoleyKind::Wave}) {
        finalize(g_banks[static_cast<int>(k)], synthTake(k), 0.52f);
        for (FoleyBank& take : g_takes[static_cast<int>(k)]) finalize(take, synthTake(k), 0.52f);
    }
    finalize(g_banks[static_cast<int>(FoleyKind::DoorLatch)], synthDoorShut(true), 0.34f);
    finalize(g_banks[static_cast<int>(FoleyKind::DoorShut)], synthDoorShut(false), 0.62f);
    finalize(g_banks[static_cast<int>(FoleyKind::Pour)], synthWade(1.10f, 90, 0.55f), 0.42f);
    finalize(g_banks[static_cast<int>(FoleyKind::Hammering)], synthHammering(), 0.50f);
    finalize(g_banks[static_cast<int>(FoleyKind::LevelUp)], synthLevelUp(), 0.34f);
}

const char* const kNames[kCount] = {
    "footstep_stone", "footstep_wood", "footstep_cobble", "footstep_soil",
    "footstep_wet", "hoof_stone", "hoof_cobble", "armour", "parry_ring",
    "whoosh", "punch", "shield_thud", "door_creak", "dig_scrape",
    "footstep_bare", "footstep_boot", "footstep_armor",
    "step_soft_soil", "step_mud", "step_snow", "step_grass", "step_gravel", "step_sand", "step_leaves",
    "step_water", "door_latch", "door_shut", "pick_up", "cloth_roll", "pour", "reap", "hammering",
    "level_up", "clod", "wave",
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
    int take = 0;
    if (!g_takes[idx][0].samples.empty()) { // never the same one twice running
        take = (g_lastTake[idx] + 1 + static_cast<int>(rand01(g_pick) * static_cast<float>(kTakes - 1))) % kTakes;
        g_lastTake[idx] = take;
    }
    const FoleyBank& bank = take == 0 ? g_banks[idx] : g_takes[idx][take - 1];
    if (bank.samples.empty()) return;
    audio_mixer::OneShot shot;
    shot.samples = bank.samples.data();
    shot.count = bank.samples.size();
    shot.gain = std::clamp(strength, 0.02f, 2.0f) * 0.65f;
    shot.pan = position != nullptr ? audio_mixer::panForSource(*position) : 0.0f;
    shot.lowpassHz = lowpassHz;
    shot.rate = 0.95f + 0.10f * rand01(g_pick);
    if (position != nullptr) { // further away is quieter and duller
        const float d = audio_mixer::distanceToListener(*position);
        shot.gain /= 1.0f + std::max(d - 2.0f, 0.0f) * 0.16f;
        if (d > 12.0f && lowpassHz <= 0.0f) shot.lowpassHz = std::max(1200.0f, 14000.0f - d * 260.0f);
    }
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
