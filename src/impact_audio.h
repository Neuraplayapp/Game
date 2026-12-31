// Procedural impact audio for destruction events (SDL3 audio stream, no assets).
// Sounds are synthesized once at init: a short filtered-noise body plus a low thump,
// varied by break material (stone, timber, slate, cobble/soil), plus the phase 5
// material-pair banks and live acoustic attenuation / reverb tail.
#pragma once

#include <string>

#include <glm/glm.hpp>

namespace acoustics {
class World;
}

enum ImpactToolMaterial {
    kToolIron = 1,
    kToolWood = 2,
    kToolStone = 3,
    kToolWater = 4,
};

void impactAudioInit();
void impactAudioShutdown();
void playImpactSound(int materialId, float strength);
void playCollapseSound(int materialId, float strength, float sizeScale = 1.0f);

// Phase 5 L11b: material-pair impacts (tool material x target material x
// light/medium/heavy energy) and live acoustic trace attenuation + reverb.
void playImpactSoundAt(int materialId, float strength, const glm::vec3& position);
void playImpactPair(int toolMaterial, int targetMaterial, float energy,
                    const glm::vec3* position = nullptr);
const char* impactPairBankName(int toolMaterial, int targetMaterial, float energy);

// Listener + room graph used by the live attenuation path. The default world
// has a keep hall and courtyard separated by a door portal; wall breaks upgrade
// it through impactAudioBreakWall.
void impactAudioSetListener(const glm::vec3& position);
void impactAudioClearListener();
int impactAudioBreakWall(const glm::vec3& position, float radius);
acoustics::World& impactAudioAcousticWorld();
// L11c: shared mixer controls. The ambience mixer registers its ducking hook so
// loud impacts briefly lower the rest; the effects bus scales all impact banks.
void impactAudioSetLoudCallback(void (*callback)(float strength));
void impactAudioSetEffectsGain(float gain);
float impactAudioEffectsGain();
bool impactAudioSelfTest(std::string& report);
