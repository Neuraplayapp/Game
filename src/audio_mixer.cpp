#include "audio_mixer.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <thread>
#include <vector>

namespace audio_mixer {
namespace {

constexpr int kChannels = 2;
constexpr int kBlockFrames = 480; // 10 ms at 48 kHz
constexpr double kTwoPi = 6.283185307179586;

struct Voice {
    bool active = false;
    bool loop = false;
    const float* samples = nullptr;
    size_t count = 0;
    double cursor = 0.0;
    int delay = 0;
    float gain = 1.0f;
    float pan = 0.0f;
    float lowpassHz = 0.0f;
    int bus = BusEffects;
    VoiceHandle id = 0;
    uint64_t serial = 0;
    float lpState = 0.0f;
    float gainL = 0.0f;
    float gainR = 0.0f;
    float lpCoef = 1.0f;
    float rate = 1.0f;
};

std::mutex g_mutex;
Voice g_voices[kMaxVoices];
VoiceHandle g_nextId = 1;
uint64_t g_serial = 0;
float g_busVolume[BusCount] = {1.0f, 1.0f, 1.0f, 1.0f};
float g_duck = 1.0f;
glm::vec3 g_listenerPos{0.0f};
glm::vec3 g_listenerRight{1.0f, 0.0f, 0.0f};
Telemetry g_tele;
double g_mixMsSum = 0.0;
uint64_t g_mixMsCount = 0;

SDL_AudioStream* g_stream = nullptr;
std::thread g_thread;
std::atomic<bool> g_running{false};
bool g_attempted = false;

int activeVoiceCount() {
    int n = 0;
    for (const Voice& v : g_voices) {
        if (v.active) ++n;
    }
    return n;
}

void refreshVoiceParams(Voice& v) {
    const float pan = std::clamp(v.pan, -1.0f, 1.0f);
    const double angle = (static_cast<double>(pan) + 1.0) * 0.25 * kTwoPi * 0.5;
    const float gl = static_cast<float>(std::cos(angle));
    const float gr = static_cast<float>(std::sin(angle));
    v.gainL = v.gain * gl;
    v.gainR = v.gain * gr;
    if (v.lowpassHz <= 0.0f || v.lowpassHz >= 18000.0f) {
        v.lpCoef = 1.0f;
    } else {
        const float f = std::clamp(v.lowpassHz, 20.0f, 18000.0f);
        v.lpCoef = 1.0f - std::exp(-2.0f * 3.14159265f * f / static_cast<float>(kSampleRate));
    }
}

Voice* findVoice(VoiceHandle handle) {
    if (handle == 0) return nullptr;
    for (Voice& v : g_voices) {
        if (v.active && v.id == handle) return &v;
    }
    return nullptr;
}

Voice* allocateVoice() {
    for (Voice& v : g_voices) {
        if (!v.active) return &v;
    }
    return nullptr;
}

// Caller holds g_mutex.
void mixLocked(float* out, int frames) {
    std::fill(out, out + static_cast<size_t>(frames) * kChannels, 0.0f);
    float busGain[BusCount];
    for (int b = 0; b < BusCount; ++b) {
        const bool ducked = (b != BusEffects);
        busGain[b] = g_busVolume[b] * (ducked ? g_duck : 1.0f);
    }
    for (Voice& v : g_voices) {
        if (!v.active || v.samples == nullptr || v.count == 0) continue;
        const float bus = busGain[std::clamp(v.bus, 0, BusCount - 1)];
        const float gl = v.gainL * bus;
        const float gr = v.gainR * bus;
        if (gl == 0.0f && gr == 0.0f) {
            // Still advance the cursor so timing stays deterministic.
            v.cursor += static_cast<double>(frames) * static_cast<double>(v.rate);
            if (v.cursor >= static_cast<double>(v.count)) {
                if (v.loop) v.cursor = std::fmod(v.cursor, static_cast<double>(v.count));
                else v.active = false;
            }
            continue;
        }
        int i = 0;
        if (v.delay > 0) {
            const int skip = std::min(v.delay, frames);
            v.delay -= skip;
            i = skip;
        }
        const float coef = v.lpCoef;
        for (; i < frames; ++i) {
            if (v.cursor >= static_cast<double>(v.count)) {
                if (v.loop) {
                    v.cursor = std::fmod(v.cursor, static_cast<double>(v.count));
                } else {
                    v.active = false;
                    break;
                }
            }
            const size_t idx = static_cast<size_t>(v.cursor);
            float s = v.samples[idx];
            v.cursor += static_cast<double>(v.rate);
            if (coef < 1.0f) {
                v.lpState += coef * (s - v.lpState);
                s = v.lpState;
            }
            out[static_cast<size_t>(i) * kChannels + 0] += s * gl;
            out[static_cast<size_t>(i) * kChannels + 1] += s * gr;
        }
    }
    const size_t total = static_cast<size_t>(frames) * kChannels;
    for (size_t i = 0; i < total; ++i) {
        out[i] = std::clamp(out[i], -0.95f, 0.95f);
    }
    const int active = activeVoiceCount();
    g_tele.activeVoices = active;
    g_tele.peakVoices = std::max(g_tele.peakVoices, active);
}

void mixThreadLoop() {
    std::vector<float> block(static_cast<size_t>(kBlockFrames) * kChannels, 0.0f);
    const int blockBytes = static_cast<int>(block.size() * sizeof(float));
    while (g_running.load()) {
        int queuedFrames = 0;
        if (g_stream != nullptr) {
            queuedFrames = SDL_GetAudioStreamQueued(g_stream) /
                static_cast<int>(sizeof(float) * kChannels);
        }
        if (g_stream != nullptr && queuedFrames < kBlockFrames * 4) {
            const auto t0 = std::chrono::steady_clock::now();
            {
                std::lock_guard<std::mutex> lock(g_mutex);
                mixLocked(block.data(), kBlockFrames);
            }
            SDL_PutAudioStreamData(g_stream, block.data(), blockBytes);
            const auto t1 = std::chrono::steady_clock::now();
            const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
            std::lock_guard<std::mutex> lock(g_mutex);
            g_tele.blocks += 1;
            g_mixMsSum += ms;
            ++g_mixMsCount;
            g_tele.mixMsAvg = g_mixMsSum / static_cast<double>(g_mixMsCount);
            g_tele.mixMsMax = std::max(g_tele.mixMsMax, ms);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
}

} // namespace

void init() {
    if (g_attempted) return;
    g_attempted = true;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_tele = Telemetry();
        g_tele.attempted = true;
    }
    if (!SDL_WasInit(SDL_INIT_AUDIO) && !SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        std::printf("[audio-mix] audio subsystem unavailable: %s (headless; offline mix only)\n",
            SDL_GetError());
        return;
    }
    SDL_AudioSpec spec{};
    spec.format = SDL_AUDIO_F32;
    spec.channels = kChannels;
    spec.freq = kSampleRate;
    g_stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
    if (g_stream == nullptr) {
        std::printf("[audio-mix] no output device: %s (headless; offline mix only)\n",
            SDL_GetError());
        return;
    }
    SDL_ResumeAudioStreamDevice(g_stream);
    g_running.store(true);
    g_thread = std::thread(mixThreadLoop);
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_tele.deviceOpen = true;
        g_tele.threadRunning = true;
    }
    std::printf("[audio-mix] stereo mixer ready: %d Hz, voices=%d, thread=1 (effects/ambience/music/voice buses)\n",
        kSampleRate, kMaxVoices);
}

void shutdown() {
    g_running.store(false);
    if (g_thread.joinable()) g_thread.join();
    if (g_stream != nullptr) {
        SDL_DestroyAudioStream(g_stream);
        g_stream = nullptr;
    }
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_tele.threadRunning = false;
        g_tele.deviceOpen = false;
    }
}

void setBusVolume(int bus, float gain) {
    if (bus < 0 || bus >= BusCount) return;
    std::lock_guard<std::mutex> lock(g_mutex);
    g_busVolume[bus] = std::clamp(gain, 0.0f, 2.0f);
}

float busVolume(int bus) {
    if (bus < 0 || bus >= BusCount) return 0.0f;
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_busVolume[bus];
}

void setDuckGain(float gain) {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_duck = std::clamp(gain, 0.0f, 1.0f);
}

float duckGain() {
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_duck;
}

void setListener(const glm::vec3& position, const glm::vec3& right) {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_listenerPos = position;
    const float len = glm::length(right);
    g_listenerRight = len > 1e-5f ? right / len : glm::vec3(1.0f, 0.0f, 0.0f);
}

void setListenerPosition(const glm::vec3& position) {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_listenerPos = position;
}

float panForSource(const glm::vec3& source) {
    std::lock_guard<std::mutex> lock(g_mutex);
    const glm::vec3 d = source - g_listenerPos;
    const float len = glm::length(d);
    if (len < 1e-4f) return 0.0f;
    const float p = glm::dot(d / len, g_listenerRight);
    return std::clamp(p, -1.0f, 1.0f);
}

float distanceToListener(const glm::vec3& source) {
    std::lock_guard<std::mutex> lock(g_mutex);
    return glm::length(source - g_listenerPos);
}

VoiceHandle playLoop(const float* samples, size_t count, float gain, float pan,
                     float lowpassHz, int bus) {
    if (samples == nullptr || count == 0) return 0;
    std::lock_guard<std::mutex> lock(g_mutex);
    Voice* v = allocateVoice();
    if (v == nullptr) {
        g_tele.droppedVoices += 1;
        return 0;
    }
    *v = Voice();
    v->active = true;
    v->loop = true;
    v->samples = samples;
    v->count = count;
    v->gain = std::max(gain, 0.0f);
    v->pan = pan;
    v->lowpassHz = lowpassHz;
    v->bus = std::clamp(bus, 0, BusCount - 1);
    v->id = g_nextId++;
    v->serial = ++g_serial;
    refreshVoiceParams(*v);
    g_tele.activeVoices = activeVoiceCount();
    g_tele.peakVoices = std::max(g_tele.peakVoices, g_tele.activeVoices);
    return v->id;
}

VoiceHandle playOneShot(const OneShot& shot) {
    if (shot.samples == nullptr || shot.count == 0) return 0;
    std::lock_guard<std::mutex> lock(g_mutex);
    Voice* v = allocateVoice();
    if (v == nullptr) {
        g_tele.droppedVoices += 1;
        return 0;
    }
    *v = Voice();
    v->active = true;
    v->loop = false;
    v->samples = shot.samples;
    v->count = shot.count;
    v->delay = std::max(shot.delayFrames, 0);
    v->rate = std::clamp(shot.rate, 0.25f, 4.0f);
    v->gain = std::max(shot.gain, 0.0f);
    v->pan = shot.pan;
    v->lowpassHz = shot.lowpassHz;
    v->bus = std::clamp(shot.bus, 0, BusCount - 1);
    v->id = g_nextId++;
    v->serial = ++g_serial;
    refreshVoiceParams(*v);
    g_tele.activeVoices = activeVoiceCount();
    g_tele.peakVoices = std::max(g_tele.peakVoices, g_tele.activeVoices);
    return v->id;
}

void updateVoice(VoiceHandle handle, float gain, float pan, float lowpassHz) {
    std::lock_guard<std::mutex> lock(g_mutex);
    Voice* v = findVoice(handle);
    if (v == nullptr) return;
    v->gain = std::max(gain, 0.0f);
    v->pan = pan;
    v->lowpassHz = lowpassHz;
    refreshVoiceParams(*v);
}

void stopVoice(VoiceHandle handle) {
    std::lock_guard<std::mutex> lock(g_mutex);
    Voice* v = findVoice(handle);
    if (v != nullptr) v->active = false;
}

void stopAll() {
    std::lock_guard<std::mutex> lock(g_mutex);
    for (Voice& v : g_voices) v.active = false;
}

void mixBlock(float* stereoInterleaved, int frames) {
    if (stereoInterleaved == nullptr || frames <= 0) return;
    std::lock_guard<std::mutex> lock(g_mutex);
    mixLocked(stereoInterleaved, frames);
}

void resetForTest() {
    std::lock_guard<std::mutex> lock(g_mutex);
    for (Voice& v : g_voices) v = Voice();
    g_nextId = 1;
    g_serial = 0;
    for (int b = 0; b < BusCount; ++b) g_busVolume[b] = 1.0f;
    g_duck = 1.0f;
    g_listenerPos = glm::vec3(0.0f);
    g_listenerRight = glm::vec3(1.0f, 0.0f, 0.0f);
    g_tele = Telemetry();
    g_mixMsSum = 0.0;
    g_mixMsCount = 0;
}

Telemetry telemetry() {
    std::lock_guard<std::mutex> lock(g_mutex);
    Telemetry t = g_tele;
    t.activeVoices = activeVoiceCount();
    return t;
}

bool selfTest(std::string& report) {
    resetForTest();
    // 1. Hard voice cap: 70 one-shots fit 64, drop 6.
    std::vector<float> tone(480, 0.25f);
    int played = 0;
    for (int i = 0; i < 70; ++i) {
        OneShot s;
        s.samples = tone.data();
        s.count = tone.size();
        s.gain = 0.2f;
        if (playOneShot(s) != 0) ++played;
    }
    const Telemetry capTele = telemetry();
    const bool capOk = played == kMaxVoices && capTele.activeVoices == kMaxVoices &&
        capTele.droppedVoices == 6 && capTele.maxVoices == kMaxVoices;

    // 2. Stereo pan: left-only vs right-only constant tone.
    resetForTest();
    std::vector<float> block(256 * 2, 0.0f);
    OneShot sl;
    sl.samples = tone.data();
    sl.count = tone.size();
    sl.gain = 1.0f;
    sl.pan = -1.0f;
    playOneShot(sl);
    mixBlock(block.data(), 256);
    double eL = 0.0, eR = 0.0;
    for (int i = 0; i < 256; ++i) {
        eL += block[static_cast<size_t>(i) * 2] * block[static_cast<size_t>(i) * 2];
        eR += block[static_cast<size_t>(i) * 2 + 1] * block[static_cast<size_t>(i) * 2 + 1];
    }
    const bool panLeftOk = eL > 1.0 && eR < 1e-6;
    resetForTest();
    sl.pan = 1.0f;
    playOneShot(sl);
    std::fill(block.begin(), block.end(), 0.0f);
    mixBlock(block.data(), 256);
    eL = 0.0;
    eR = 0.0;
    for (int i = 0; i < 256; ++i) {
        eL += block[static_cast<size_t>(i) * 2] * block[static_cast<size_t>(i) * 2];
        eR += block[static_cast<size_t>(i) * 2 + 1] * block[static_cast<size_t>(i) * 2 + 1];
    }
    const bool panRightOk = eR > 1.0 && eL < 1e-6;
    const bool panOk = panLeftOk && panRightOk;

    // 3. Low-pass: Nyquist alternation (+1/-1) must be strongly attenuated by a 400 Hz filter.
    resetForTest();
    std::vector<float> nyq(4800);
    for (size_t i = 0; i < nyq.size(); ++i) nyq[i] = (i % 2 == 0) ? 0.8f : -0.8f;
    OneShot lp;
    lp.samples = nyq.data();
    lp.count = nyq.size();
    lp.gain = 1.0f;
    lp.pan = 0.0f;
    lp.lowpassHz = 400.0f;
    playOneShot(lp);
    std::vector<float> out(960 * 2, 0.0f);
    mixBlock(out.data(), 960);
    double lpEnergy = 0.0;
    for (float s : out) lpEnergy += static_cast<double>(s) * s;
    resetForTest();
    lp.lowpassHz = 20000.0f;
    playOneShot(lp);
    std::fill(out.begin(), out.end(), 0.0f);
    mixBlock(out.data(), 960);
    double dryEnergy = 0.0;
    for (float s : out) dryEnergy += static_cast<double>(s) * s;
    const bool lowpassOk = dryEnergy > 10.0 && lpEnergy < dryEnergy * 0.05;

    // 4. Bus volumes + ducking: effects ignores duck, music/voice obey it.
    resetForTest();
    setBusVolume(BusEffects, 0.5f);
    setBusVolume(BusMusic, 1.0f);
    setDuckGain(0.5f);
    OneShot eff;
    eff.samples = tone.data();
    eff.count = tone.size();
    eff.gain = 1.0f;
    eff.pan = -1.0f;
    eff.bus = BusEffects;
    playOneShot(eff);
    OneShot mus = eff;
    mus.bus = BusMusic;
    playOneShot(mus);
    std::fill(block.begin(), block.end(), 0.0f);
    mixBlock(block.data(), 64);
    const float leftSum = block[0];
    // Left channel (pan -1 -> L gain 1.0): effects 0.25*0.5 = 0.125, music 0.25*1.0*0.5(duck) = 0.125.
    const float expected = 0.25f * 0.5f + 0.25f * 1.0f * 0.5f;
    const bool busOk = std::fabs(leftSum - expected) < 0.01f;
    resetForTest();
    setBusVolume(BusEffects, 0.5f);
    setDuckGain(0.5f);
    playOneShot(eff);
    std::fill(block.begin(), block.end(), 0.0f);
    mixBlock(block.data(), 64);
    const float effOnly = block[0];
    const bool duckIgnoreOk = std::fabs(effOnly - 0.25f * 0.5f) < 0.01f;

    // 5. Loop voices keep running across blocks and stop cleanly.
    resetForTest();
    const VoiceHandle loop = playLoop(tone.data(), tone.size(), 0.4f, 0.0f, 0.0f, BusAmbience);
    std::fill(block.begin(), block.end(), 0.0f);
    mixBlock(block.data(), 256);
    mixBlock(block.data(), 256);
    const Telemetry loopTele = telemetry();
    const bool loopOk = loop != 0 && loopTele.activeVoices == 1;
    stopVoice(loop);
    const bool stopOk = telemetry().activeVoices == 0;

    // 6. Mixing cost: 100 blocks (1 s of audio) with 64 active voices.
    resetForTest();
    std::vector<float> warm(480 * 100, 0.1f);
    for (int i = 0; i < kMaxVoices; ++i) {
        OneShot s;
        s.samples = warm.data();
        s.count = warm.size();
        s.gain = 0.05f;
        s.pan = (i % 2 == 0) ? -0.5f : 0.5f;
        s.lowpassHz = 1200.0f;
        playOneShot(s);
    }
    std::vector<float> bench(480 * 2, 0.0f);
    const auto t0 = std::chrono::steady_clock::now();
    for (int b = 0; b < 100; ++b) {
        mixBlock(bench.data(), 480);
    }
    const auto t1 = std::chrono::steady_clock::now();
    const double avgMs = std::chrono::duration<double, std::milli>(t1 - t0).count() / 100.0;
    const bool perfOk = avgMs < 1.0;

    const bool pass = capOk && panOk && lowpassOk && busOk && duckIgnoreOk && loopOk &&
        stopOk && perfOk;
    char buf[256];
    std::snprintf(buf, sizeof(buf),
        "cap=%d pan=%d lowpass=%d bus=%d duck=%d loop=%d perf=%d mix=%.3fms avg (target <1.000) -> %s",
        capOk ? 1 : 0, panOk ? 1 : 0, lowpassOk ? 1 : 0, busOk && duckIgnoreOk ? 1 : 0,
        duckIgnoreOk ? 1 : 0, loopOk && stopOk ? 1 : 0, perfOk ? 1 : 0, avgMs,
        pass ? "PASS" : "FAIL");
    report = buf;
    resetForTest();
    return pass;
}

} // namespace audio_mixer
