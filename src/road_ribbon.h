// Continuous roads draped over the terrain.
//
// A road is a path in the scene file plus any floor asset; the ribbon borrows that asset's
// material (cobble, planks, flagstone, mud ...). One mesh follows the ground, so there are
// no tile joints for dirt or shadows to break through, UVs run on along the path and the
// edges dip under the soil. It is rebuilt from the terrain, never stored in the scene.
#pragma once

#include "asset_contract.h"

#include <functional>
#include <vector>

namespace road {

using HeightFn = std::function<float(float x, float z)>;

struct Ribbon {
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    glm::vec3 boundsMin{0.0f};
    glm::vec3 boundsMax{0.0f};
    float length = 0.0f;
};

// Catmull-Rom through the control points, resampled to even steps.
std::vector<glm::vec2> samplePath(const std::vector<glm::vec2>& control, float step);

// World-space ribbon. Empty when the declaration has fewer than two points.
Ribbon buildRibbon(const RoadDecl& decl, const HeightFn& height);

} // namespace road
