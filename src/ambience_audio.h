// Phase 5 L11c: procedural ambience beds, point sounds, music layers and a
// ducked mix. Everything is synthesized once at init (SDL3 audio stream, no
// assets) and also runs headless so scripted runs can verify the blend.
#pragma once

#include <string>

#include <glm/glm.hpp>

enum class AmbiencePointKind {
    Birds = 0,
    SignCreak = 1,
    RunningWater = 2,
    Animal = 3,
};

// Snapshot of the world around the listener for one update step.
struct AmbienceContext {
    float timeOfDay = 10.0f; // hours 0..24
    float rain = 0.0f;       // 0..1 weather rain intensity
    float wind = 0.0f;       // m/s weather wind speed (0..15)
    bool indoors = false;
    float fire = 0.0f;       // 0..1 burning proximity
    float tavern = 0.0f;     // 0..1 tavern interior proximity
    float crowd = 0.0f;      // 0..1 crowd proximity
    float cave = 0.0f;       // 0..1 underground / cave proximity
    float forest = 0.0f;     // 0..1 vegetation / forest proximity
    float danger = 0.0f;     // 0..1 combat danger driving the music layers
    glm::vec3 listener{0.0f};
    float dt = 0.0f;
};

struct AmbienceReport {
    bool running = false;
    float bedGain[7] = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f}; // wind, forest, rain, fire, tavern, crowd, cave
    float musicGain[3] = {0.0f, 0.0f, 0.0f}; // calm, tension, danger
    float duckGain = 1.0f;
    float volumes[4] = {1.0f, 1.0f, 1.0f, 1.0f}; // ambience, music, voice, effects
    int activeBeds = 0;
    int activeMusic = 0;
    int pointVoices = 0;
    int activeVoices = 0;
    int maxVoices = 16;
    float birdSilence = 0.0f;
    int birdsEmitted = 0;
    int birdsSuppressed = 0;
    int pointEvents = 0;
};

void ambienceAudioInit();
void ambienceAudioShutdown();
void ambienceAudioUpdate(const AmbienceContext& context);
void ambienceAudioSetVolumes(float ambience, float music, float voice, float effects);
// Loud events briefly lower the rest of the mix (ducking).
void ambienceAudioNotifyLoudEvent(float strength);
// Explosions silence the birds for several seconds and duck the mix.
void ambienceAudioExplosion(const glm::vec3& position, float strength);
void ambienceAudioEmitPoint(AmbiencePointKind kind, const glm::vec3& position, float strength);

const char* ambienceBedName(int index);        // 0..6
const char* ambienceMusicLayerName(int index); // 0..2
const char* ambiencePointName(AmbiencePointKind kind);

// Tempo map shared by the three music layers (72 BPM, 4/4, 8 bars, 5 stems each).
struct AmbienceMusicInfo {
    float bpm = 72.0f;
    int beatsPerBar = 4;
    int bars = 8;
    int stems = 5;
    float loopSeconds = 26.6667f;
};
AmbienceMusicInfo ambienceMusicInfo();

AmbienceReport ambienceAudioReport();
bool ambienceAudioSelfTest(std::string& report);
// Wind bed loop quality (length, seam continuity, envelope smoothness).
bool ambienceWindLoopCheck(std::string& report);
// All seven ambience beds: loop length >= 6 s, seamless wrap, smooth envelope.
bool ambienceBedLoopsCheck(std::string& report);
