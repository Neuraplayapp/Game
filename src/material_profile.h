// Material break profiles for destruction: chunk/debris scale, impulse and
// interior-material hints used by runtime breaking and cook v1 metadata.
#pragma once

#include <string>

enum class BreakMaterial {
    Generic,
    AshlarBlock,
    Brick,
    CobblePaving,
    TimberBeam,
    PlankDoor,
    PlasterInfill,
    Thatch,
    SlateTile,
    Glass,
    Iron,
    Foliage, // leaves, ferns, grass, crops
    Earth,   // the ground itself
};
constexpr int kLastBreakMaterial = static_cast<int>(BreakMaterial::Earth);

struct BreakProfile {
    BreakMaterial material = BreakMaterial::Generic;
    const char* name = "generic";
    int chipCount = 3;
    float chipScale = 0.08f;
    float impulseScale = 1.0f;
    float massScale = 0.5f;
    const char* interiorMaterial = "dark_brick_wall";
    bool shatters = true;
    bool bends = false;
};

BreakMaterial classifyBreakMaterial(const std::string& assetName,
                                    const std::string& supportTag = std::string());
const BreakProfile& breakProfileFor(BreakMaterial material);
const char* breakMaterialName(BreakMaterial material);
