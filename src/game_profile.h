#pragma once

// Game content profile ("game pack") loader.
//
// Content that belongs to a GAME - not to the engine - lives in its own folder
// (default projects/the_medieval_experience) described by game.json: the game
// name, its first-person hand sets and their progression, and the asset/texture
// paths those sets use. The engine only knows how to read this profile and draw
// the meshes/textures it names; swapping the folder swaps the game.

#include "stats.h"
#include "survival.h"
#include "weapon_model.h"
#include "herd.h"

#include <string>
#include <vector>

struct GameHandSet {
    std::string id;
    std::string label;
    std::string kind;            // "bare" | "gloves"
    std::string rightMesh;       // OBJ path relative to the game folder
    std::string leftMesh;        // OBJ path relative to the game folder
    std::string sleeveRightMesh; // gloves only: forearm sleeve mesh paths
    std::string sleeveLeftMesh;
    std::string textureSet;      // texture folder relative to the game folder
    std::string sleeveTextureSet;
    float roughness = 0.62f;
    float metallic = 0.0f;
    float sleeveRoughness = 0.88f;
    float sleeveMetallic = 0.0f;
    float scale = 1.0f;
    bool twoHanded = true;
    bool mirroredGlove = false;  // one glove mesh used for both hands
};

// One playable demo entry: a finished scene from the game's world-edited assets.
struct GameDemoScene {
    std::string id;
    std::string title;
    std::string sceneFile;       // scene manifest path from the project root
};

struct GameProfile {
    std::string dir;             // folder the profile was loaded from
    std::string name = "The Medieval Experience";
    int version = 1;
    std::vector<GameHandSet> handSets;
    std::vector<std::string> handProgression; // e.g. bare_hands -> knight_gloves_1
    std::string armorHandSet;                 // hand set shown when armor is equipped
    std::string handSource = "set";           // "set" = the meshes above, "character" = the player model's own arms
    std::vector<std::string> armorItems;      // everything a player can wear (see worn_armor.h)
    // Playable demo creator content: finished scenes + start scene.
    std::string demoTitle;
    std::string demoStartScene;
    std::vector<GameDemoScene> demoScenes;
    survival::Data survival;                  // items, recipes, crops
    std::vector<weapon::Decl> weapons;        // what weapons and shields look like in the hand
    std::string loadingTitle;                 // loading screen; empty = the engine's own
    std::string loadingSubtitle;
    std::string loadingArt;                   // any 16:9 picture
    std::vector<std::string> loadingTips;
    stats::Presets characterStats; // starting values by character
    std::vector<stats::Perk> perks;     // the tree of knacks
    std::vector<herd::Kind> animals;
    const GameDemoScene* findDemoScene(const std::string& id) const;

    const GameHandSet* findHandSet(const std::string& id) const;
    const GameHandSet* defaultHandSet() const;
    const GameHandSet* armorSet() const;
};

// Loads <dir>/game.json. Returns false and fills error when the file or a
// required field is missing (callers then fall back to built-in defaults).
bool loadGameProfile(const std::string& dir, GameProfile& out, std::string& error);
