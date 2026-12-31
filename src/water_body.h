// L12: height-based water surface, floating-body targets and a swimmer state
// machine (surface swim, dive, breath, underwater view factor). Headlessly
// testable, no renderer or SDL dependencies.
#pragma once

#include <string>

#include <glm/glm.hpp>

namespace water {

constexpr float kWaterDensity = 1000.0f; // kg/m^3

struct Surface {
    bool enabled = false;
    float level = 0.0f;   // mean water height (m)
    float halfX = 12.0f;  // pool half extents; <= 0 means unbounded
    float halfZ = 12.0f;
    float waveAmplitude = 0.02f;
    float waveLength = 4.0f;
    float waveSpeed = 1.2f;

    bool inside(float x, float z) const;
    float heightAt(float x, float z, float time) const;
};

// Density (kg/m^3) of a palette asset: wood floats, stone and iron sink.
float densityForAsset(const std::string& assetName);
bool floatable(const std::string& assetName);

struct FloatTarget {
    bool floats = false;   // body density below water density
    float fraction = 0.0f; // submerged volume fraction at rest (density / water)
    float height = 0.0f;   // body vertical extent used for the estimate
    float centerY = 0.0f;  // target centre height (waves + bob included)
};

// Equilibrium float height for a box-like body of `bodyHeight` and `density`.
FloatTarget floatTarget(const Surface& surface, float bodyHeight, float density,
                        float time, float phase = 0.0f);

struct SwimmerConfig {
    float draft = 0.55f;          // feet below the surface while surface swimming
    float maxDiveDepth = 4.0f;    // deepest feet depth below the surface
    float eyeHeight = 1.62f;      // camera/eye height above the feet
    float swimSpeed = 1.45f;      // m/s horizontal swim speed
    float verticalSpeed = 1.10f;  // m/s dive/ascend speed
    float breathSeconds = 20.0f;  // submerged time before breath runs out
    float recoverSeconds = 6.0f;  // breathing recovery at the surface
};

struct Swimmer {
    bool inWater = false;
    bool submerged = false;  // head (eye) under the surface
    bool drowning = false;
    float footY = 0.0f;      // world foot height while swimming
    float breath = 1.0f;     // 1 full .. 0 empty
    float underwater = 0.0f; // 0..1 underwater view factor from head depth
    bool justEntered = false;
    bool justExited = false;
    bool justSubmerged = false;
    bool justSurfaced = false;
    bool justDrowned = false;

    void reset();
    // Returns true while swimming. foot: current foot position, terrainY: ground
    // under the foot, verticalInput: +1 ascend, -1 dive, 0 neutral.
    bool update(const Surface& surface, float dt, const glm::vec3& foot, float terrainY,
                float verticalInput, const SwimmerConfig& cfg = SwimmerConfig{});
};

bool selfTest(std::string& report);

} // namespace water
