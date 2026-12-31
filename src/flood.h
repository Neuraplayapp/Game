#pragma once

// L16c flooding: rising water level over a flat pool volume, fast-water damage
// and current push on a wading/swimming body, foam factor for the surface and
// level change steps that log and fire Lua flood events. Headless and
// deterministic; unit-tested by flood_test.

#include <glm/glm.hpp>

#include <string>

namespace flood {

constexpr float kDamageSpeed = 2.2f;       // flow speed (m/s) where fast water starts hurting
constexpr float kDamagePerExcess = 26.0f;  // health per second per m/s above kDamageSpeed
constexpr float kPushScale = 0.55f;        // fraction of flow speed carried by a floating body
constexpr float kMinPushDepth = 0.35f;     // deeper than this the current carries / drags
constexpr float kLogStep = 0.25f;          // level step that logs and fires a flood event

struct State {
    bool enabled = false;
    float level = 0.0f;        // current water surface level (m)
    float targetLevel = 0.0f;  // level the flood rises/falls toward
    float riseRate = 0.5f;     // m/s toward a higher target
    float drainRate = 0.5f;    // m/s toward a lower target
    float flowSpeed = 0.0f;    // m/s surface current
    float flowDirX = 1.0f;     // unit XZ flow direction
    float flowDirZ = 0.0f;
    float elapsed = 0.0f;
    bool reached = false;
};

void start(State& s, float startLevel, float targetLevel, float riseRate, float flowSpeed = 0.0f,
           float dirX = 1.0f, float dirZ = 0.0f);
void stop(State& s);
void setTarget(State& s, float targetLevel, float riseRate = -1.0f);

// Advances the level toward the target at rise/drain rate; returns true when
// the level changed this step.
bool advance(State& s, float dt);

float depthAt(const State& s, float groundY);          // water depth over terrain
float damagePerSecond(float flowSpeed);                // 0 at/below kDamageSpeed
glm::vec3 pushVelocity(const State& s, float depth);   // current velocity (x, 0, z), 0 when shallow
float foam(const State& s, float x, float z, float groundY); // 0..1 whitewater factor
int levelStep(float level);                            // floor(level / kLogStep)

bool selfTest(std::string& report);

} // namespace flood
