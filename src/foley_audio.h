// Procedural movement / combat foley banks (2026-12-25). No recorded audio
// library exists on disk, so every bank is synthesized once at init and played
// through the shared stereo mixer effects bus (pan + low-pass + 64-voice cap).
#pragma once

#include <string>

#include <glm/glm.hpp>

enum class FoleyKind {
    FootstepStone = 0,
    FootstepWood,
    FootstepCobble,
    FootstepSoil,
    FootstepWet,
    HoofStone,
    HoofCobble,
    Armour,
    ParryRing,
    Whoosh,
    Punch,
    ShieldThud,
    DoorCreak,
    DigScrape,
    FootstepBare,  // nude / barefoot pad on hard ground
    FootstepBoot,  // booted step thump on hard ground
    FootstepArmor, // heavy armoured footfall thump with plate/chain rattle
    StepSoft,      // loose, tilled or damp soil
    StepMud,
    StepSnow,
    StepGrass,
    StepGravel,
    StepSand,
    StepLeaves,    // forest litter
    StepWater,     // wading
    DoorLatch,
    DoorShut,
    PickUp,
    ClothRoll,     // a body going over on the ground
    Pour,
    Reap,          // cutting stalks
    Hammering,     // at the workbench
    LevelUp,
    Clod,          // earth coming loose
    Wave,          // running up a beach and back
    Count,
};

void foleyAudioInit();
void foleyAudioPlay(FoleyKind kind, float strength, const glm::vec3* position = nullptr,
                    float lowpassHz = 0.0f);
// Explicit disclosure: returns false because no recording library is present on disk.
bool foleyAudioRecordingsFound();
const char* foleyAudioName(FoleyKind kind);
bool foleyAudioSelfTest(std::string& report);
