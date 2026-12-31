#pragma once

// Character creation content profile.
//
// A data asset that lives beside the game profile
// (projects/<game>/character_creation.json) and describes every playable
// character plus its pick-and-choose options: body, hair/beard, armor pieces,
// weapons and war paint / tattoos. Options name real assets so the engine can
// apply them through the existing systems:
//   kind "model"  -> player model (setPlayerModel)
//   kind "part"   -> labelled modular part (supportTag "character_part"),
//                    equipped through the inventory/armor-slot system
//   kind "weapon" -> game weapon state (longsword + shield drawn / unarmed)
//   kind "paint"  -> skinned war-paint shell part (character_part, partCategory "paint")
//   kind "none"   -> explicitly empty choice (bald head, no armor piece)
// `available: false` marks options whose art is not shipped in the source
// pack (e.g. the dwarf war-paint / tattoo maps); the UI shows the reason and
// keeps the slot so the maps can be dropped in later without code changes.

#include <string>
#include <vector>

struct CharacterCreationOption {
    std::string item;   // inventory / equip item id (empty for body or "none")
    std::string label;
    std::string asset;  // registered rigged asset name (part or player model)
    std::string slot;   // armor slot id (head, shoulders, chest, hands, legs, feet, waist, back)
    std::string kind;   // "model" | "part" | "weapon" | "none"
    bool isDefault = false;
    bool available = true;
    std::string reason; // why the option is unavailable
};

struct CharacterCreationCategory {
    std::string id;     // body | hair | armor | weapons | tattoos
    std::string label;
    bool available = true;
    std::string reason;
    std::vector<CharacterCreationOption> options;
};

struct CharacterCreationCharacter {
    std::string id;     // matches the rigged asset / player model name
    std::string name;
    std::string description;
    std::vector<CharacterCreationCategory> categories;
    const CharacterCreationCategory* findCategory(const std::string& id) const;
};

struct CharacterCreationProfile {
    std::string title = "Character Creation";
    int version = 1;
    std::vector<CharacterCreationCharacter> characters;
    const CharacterCreationCharacter* findCharacter(const std::string& id) const;
    // Count of options across all characters (status/log line).
    size_t optionCount() const;
};

bool loadCharacterCreationProfile(const std::string& path, CharacterCreationProfile& out,
                                  std::string& error);
