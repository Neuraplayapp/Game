// Contact blending for natural props: rocks seated into a pond and roots
// flaring from a tree trunk into the forest floor.
//
// The placement rules in .rules (DIRECTIONALITY AND GROUNDING) require:
//   - every placed pivot sits at its lowest walkable contact point,
//   - the collider matches the visible base so nothing enters from below,
//   - sloped sites get a sink margin / foundation skirt,
//   - shaders receive a wetline/moss/silt blend band instead of a hard seam.
// This module is the single source for those numbers. The GLSL twin lives in
// shaders/contact_blend.glsl and must keep the same smoothstep bands.
#pragma once

#include <glm/glm.hpp>

#include <cstdint>
#include <vector>

namespace blend {

struct RockPondInput {
    glm::vec3 baseCenter{0.0f}; // footprint centre (world x/z used)
    float height = 1.0f;        // visible rock height
    float radius = 0.5f;        // footprint half extent
    float waterLevel = -0.5f;   // world Y of the pond surface
    float bedHeight = -1.0f;    // lowest terrain sample under the footprint
    float slopeRise = 0.0f;     // terrain rise across the footprint
    float targetEmerge = 0.20f; // target fraction of height above water
    float minEmerge = 0.04f;
    float maxEmerge = 0.65f;
    float wetBand = 0.12f;      // wetline band height in metres
    float mossBias = 0.35f;     // base moss amount 0..1
};

struct RockPondSeat {
    bool inWater = false;
    float bottomY = 0.0f;
    float topY = 0.0f;
    float emerge = 0.0f;            // metres of rock above the waterline
    float emergeFraction = 0.0f;
    float submergedFraction = 0.0f;
    float wetlineLocalY = 0.0f;     // local Y from bottom where water meets rock
    float wetBand = 0.0f;
    float foamRadius = 0.0f;
    float mossBias = 0.0f;
    float sinkMargin = 0.0f;
    glm::vec3 colliderMin{0.0f};
    glm::vec3 colliderMax{0.0f};
};

// Seats one rock: the bottom is always at or below (lowest bed - sinkMargin),
// so the rim never floats on a slope; in water the top emerges near the target
// fraction unless the water is deeper than the rock.
RockPondSeat seatRockInPond(const RockPondInput& in);

struct RootAttachInput {
    glm::vec3 treeBase{0.0f};       // trunk base pivot (lowest contact)
    float trunkRadius = 0.35f;      // visible trunk base radius
    glm::vec3 groundNormal{0.0f, 1.0f, 0.0f};
    int count = 4;                  // 0..8 root prongs
    uint32_t seed = 1;
    float rootLength = 1.2f;        // horizontal run beyond the trunk
    float rootThickness = 0.14f;
    float flareHeight = 0.35f;      // height the root leaves the trunk
    float soilSink = 0.06f;         // depth below ground at the tip
    float slopeDrop = 0.0f;         // extra downhill drop across rootLength
};

struct RootTransform {
    glm::vec3 position{0.0f};   // root start at the trunk surface
    glm::vec3 direction{0.0f};  // outward horizontal unit vector
    glm::vec3 blendStart{0.0f}; // moss/soil blend start (trunk contact)
    glm::vec3 blendEnd{0.0f};   // where the root buries into the soil
    float yawDeg = 0.0f;        // math yaw (atan2(x, z)), world +Z forward
    float pitchDeg = 0.0f;      // negative = diving into the ground
    float length = 0.0f;
    float thickness = 0.0f;
    float embedDepth = 0.0f;
    float blendBand = 0.0f;
    float flareAngleDeg = 0.0f;
};

// Deterministic radial root ring: evenly spaced outward prongs, each leaving
// the trunk above ground and burying below the soil line with a blend band.
std::vector<RootTransform> attachRootsToTree(const RootAttachInput& in);

struct ContactWeights {
    float wet = 0.0f;  // 0..1 waterline wetness
    float moss = 0.0f; // 0..1 moss near trunk/soil contact
    float silt = 0.0f; // 0..1 submerged silt
    float foam = 0.0f; // 0..1 foam ring just above the waterline
};

// Height-based contact blend (same smoothstep bands as contact_blend.glsl).
ContactWeights contactWeights(float heightAboveWater, float wetBand,
                              float heightAboveGround, float contactBand, float noise);

float smoothStep(float edge0, float edge1, float x);

} // namespace blend
