// Unified threaded stereo audio mixer (2026-12-25).
// One SDL3 float stereo stream, one dedicated mixing thread, hard 64-voice cap,
// four buses (effects, ambience, music, voice), equal-power stereo panning and
// per-voice one-pole low-pass filtering for occluded/broken-wall paths.
// Mixing logic also runs offline (mixBlock) for deterministic self-tests.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include <glm/glm.hpp>

namespace audio_mixer {

constexpr int kSampleRate = 48000;
constexpr int kMaxVoices = 64;

enum Bus {
    BusEffects = 0,
    BusAmbience = 1,
    BusMusic = 2,
    BusVoice = 3,
    BusCount = 4,
};

using VoiceHandle = uint32_t;

struct OneShot {
    const float* samples = nullptr; // mono PCM at kSampleRate, must outlive the voice
    size_t count = 0;
    float gain = 1.0f;
    float pan = 0.0f;       // -1 left .. +1 right
    float lowpassHz = 0.0f; // 0 or >= 18000 = bypass
    int bus = BusEffects;
    int delayFrames = 0;
    float rate = 1.0f; // playback rate (pitch/size scaling), 1.0 = authored pitch
};

struct Telemetry {
    bool attempted = false;
    bool deviceOpen = false;
    bool threadRunning = false;
    int activeVoices = 0;
    int peakVoices = 0;
    int maxVoices = kMaxVoices;
    uint64_t droppedVoices = 0;
    uint64_t blocks = 0;
    double mixMsAvg = 0.0;
    double mixMsMax = 0.0;
};

void init();
void shutdown();

// Bus volumes (set from config/UI). Effects is not lowered by ducking.
void setBusVolume(int bus, float gain);
float busVolume(int bus);
// Loud events briefly lower ambience, music and voice buses.
void setDuckGain(float gain);
float duckGain();

// Listener frame used for source panning. right should be the camera right vector.
void setListener(const glm::vec3& position, const glm::vec3& right);
void setListenerPosition(const glm::vec3& position);
float panForSource(const glm::vec3& source);
float distanceToListener(const glm::vec3& source);

// Looping source (beds/music). Samples must stay alive until stopVoice.
VoiceHandle playLoop(const float* samples, size_t count, float gain, float pan,
                     float lowpassHz, int bus);
// One-shot source. Returns 0 when dropped (invalid input or 64-voice cap hit).
VoiceHandle playOneShot(const OneShot& shot);
void updateVoice(VoiceHandle handle, float gain, float pan, float lowpassHz);
void stopVoice(VoiceHandle handle);
void stopAll();

// Offline mixing: fills `frames` interleaved stereo samples (overwrites).
// Not safe to call while the device thread is running; used by self-tests.
void mixBlock(float* stereoInterleaved, int frames);
void resetForTest();

Telemetry telemetry();
bool selfTest(std::string& report);

} // namespace audio_mixer
