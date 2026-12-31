#include "material_profile.h"

#include <cctype>

namespace {

std::string lowerCopy(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool has(const std::string& s, const char* token) {
    return s.find(token) != std::string::npos;
}

} // namespace

const char* breakMaterialName(BreakMaterial material) {
    switch (material) {
        case BreakMaterial::AshlarBlock: return "ashlar_block";
        case BreakMaterial::Brick: return "brick";
        case BreakMaterial::CobblePaving: return "cobble_paving";
        case BreakMaterial::TimberBeam: return "timber_beam";
        case BreakMaterial::PlankDoor: return "plank_door";
        case BreakMaterial::PlasterInfill: return "plaster_infill";
        case BreakMaterial::Thatch: return "thatch";
        case BreakMaterial::SlateTile: return "slate_tile";
        case BreakMaterial::Glass: return "glass";
        case BreakMaterial::Iron: return "iron";
        case BreakMaterial::Foliage: return "foliage";
        case BreakMaterial::Earth: return "earth";
        case BreakMaterial::Generic: return "generic";
    }
    return "generic";
}

BreakMaterial classifyBreakMaterial(const std::string& assetName,
                                    const std::string& supportTag) {
    const std::string n = lowerCopy(assetName);
    const std::string tag = lowerCopy(supportTag);
    if (has(n, "ground_plate")) return BreakMaterial::Earth;
    if (has(n, "glass")) return BreakMaterial::Glass;
    if (has(n, "thatch") || has(n, "reed_roof") || has(n, "banner") || has(n, "cloth")) {
        return BreakMaterial::Thatch;
    }
    if (has(n, "iron") || has(n, "lantern") || has(n, "candle") ||
        has(n, "brass") || has(n, "goblet") || has(n, "cannon")) return BreakMaterial::Iron;
    // Wood first: texture sets name their sheets "tile_wood" and "roof_planks", and those are boards.
    if ((has(n, "wood") || has(n, "plank") || has(n, "timber") || has(n, "oak")) && !has(n, "stone") && !has(n, "brick")) {
        return has(n, "timber") || has(n, "beam") || has(n, "log") ? BreakMaterial::TimberBeam : BreakMaterial::PlankDoor;
    }
    if (has(n, "slate") || has(n, "roof") || has(n, "tile")) return BreakMaterial::SlateTile;
    if (has(n, "cobble") || has(n, "pathway") || has(n, "paving")) return BreakMaterial::CobblePaving;
    if (has(n, "brick")) return BreakMaterial::Brick;
    if (has(n, "plaster") || has(n, "infill")) return BreakMaterial::PlasterInfill;
    if (has(n, "timber") || has(n, "beam") || has(n, "trunk") || has(n, "bark") || has(n, "log") ||
        has(n, "stump") || has(n, "tree")) return BreakMaterial::TimberBeam;
    if (has(n, "stone") || has(n, "ashlar") || has(n, "battlement") || has(n, "rock") || has(n, "boulder") ||
        has(n, "marble")) return BreakMaterial::AshlarBlock;
    if (has(n, "door") || has(n, "plank") || has(n, "shutter") || has(n, "floor") || has(n, "stool") ||
        has(n, "barrel") || has(n, "chest") || has(n, "banquet") || has(n, "rope") ||
        has(n, "wood") || has(n, "stairs") || has(n, "oak") || has(n, "crate") || has(n, "cart") ||
        has(n, "bench") || has(n, "table") || has(n, "fence") || has(n, "bucket") || has(n, "wheel")) return BreakMaterial::PlankDoor;
    if (has(n, "window")) return BreakMaterial::Glass;
    if (has(n, "fern") || has(n, "grass") || has(n, "leaf") || has(n, "leaves") || has(n, "clover") ||
        has(n, "flower") || has(n, "plant") || has(n, "nettle") || has(n, "poppy") || has(n, "dandelion") ||
        has(n, "celandine") || has(n, "violet") || has(n, "vibirnum") || has(n, "bush") || has(n, "seedling") ||
        has(n, "needle") || has(n, "lily") || has(n, "wheat") || has(n, "crop") || has(n, "banana") ||
        has(n, "ivy") || has(n, "hay")) return BreakMaterial::Foliage;
    if (has(n, "root") || has(n, "branch") || has(n, "hemlock") || has(n, "_fir") || has(n, "pier") ||
        has(n, "firewood") || has(n, "shelter") || has(n, "signpost") || has(n, "well") || has(n, "axe") ||
        has(n, "house")) return BreakMaterial::TimberBeam;
    if (has(n, "lamppost") || has(n, "lamp_post")) return BreakMaterial::TimberBeam;
    if (has(n, "lamp") || has(n, "sword") || has(n, "spade") || has(n, "picke") || has(n, "chain")) return BreakMaterial::Iron;
    if (has(n, "keep") || has(n, "fort") || has(n, "castle") ||
        (has(n, "wall") && !has(n, "wood"))) return BreakMaterial::AshlarBlock;
    if (tag == "structure" || tag == "foundation") return BreakMaterial::AshlarBlock;
    return BreakMaterial::Generic;
}

const BreakProfile& breakProfileFor(BreakMaterial material) {
    static const BreakProfile kGeneric{BreakMaterial::Generic, "generic", 3, 0.08f, 1.0f, 0.5f,
        "dark_brick_wall", true, false};
    static const BreakProfile kAshlar{BreakMaterial::AshlarBlock, "ashlar_block", 6, 0.10f, 1.1f,
        0.55f, "dark_brick_wall", true, false};
    static const BreakProfile kBrick{BreakMaterial::Brick, "brick", 8, 0.075f, 1.0f, 0.5f,
        "dark_brick_wall", true, false};
    static const BreakProfile kCobble{BreakMaterial::CobblePaving, "cobble_paving", 5, 0.06f,
        0.9f, 0.5f, "forrest_ground_01", true, false};
    static const BreakProfile kTimber{BreakMaterial::TimberBeam, "timber_beam", 4, 0.11f, 1.2f,
        0.55f, "aged_oak", true, false};
    static const BreakProfile kPlank{BreakMaterial::PlankDoor, "plank_door", 4, 0.085f, 1.0f,
        0.5f, "aged_oak", true, false};
    static const BreakProfile kPlaster{BreakMaterial::PlasterInfill, "plaster_infill", 5, 0.07f,
        0.8f, 0.4f, "aged_oak", true, false};
    static const BreakProfile kThatch{BreakMaterial::Thatch, "thatch", 4, 0.09f, 0.7f, 0.35f,
        "aged_oak", true, false};
    static const BreakProfile kSlate{BreakMaterial::SlateTile, "slate_tile", 4, 0.065f, 0.9f,
        0.4f, "aged_oak", true, false};
    static const BreakProfile kGlass{BreakMaterial::Glass, "glass", 6, 0.045f, 0.7f, 0.25f,
        "ashlar_stone", true, false};
    static const BreakProfile kIron{BreakMaterial::Iron, "iron", 2, 0.05f, 0.8f, 0.8f,
        "dark_brick_wall", true, true};
    static const BreakProfile kFoliage{BreakMaterial::Foliage, "foliage", 0, 0.03f, 0.4f, 0.1f,
        "forrest_ground_01", true, false};
    static const BreakProfile kEarth{BreakMaterial::Earth, "earth", 3, 0.06f, 0.6f, 0.3f,
        "brown_mud_03", true, false};
    switch (material) {
        case BreakMaterial::AshlarBlock: return kAshlar;
        case BreakMaterial::Brick: return kBrick;
        case BreakMaterial::CobblePaving: return kCobble;
        case BreakMaterial::TimberBeam: return kTimber;
        case BreakMaterial::PlankDoor: return kPlank;
        case BreakMaterial::PlasterInfill: return kPlaster;
        case BreakMaterial::Thatch: return kThatch;
        case BreakMaterial::SlateTile: return kSlate;
        case BreakMaterial::Glass: return kGlass;
        case BreakMaterial::Iron: return kIron;
        case BreakMaterial::Foliage: return kFoliage;
        case BreakMaterial::Earth: return kEarth;
        case BreakMaterial::Generic: return kGeneric;
    }
    return kGeneric;
}
