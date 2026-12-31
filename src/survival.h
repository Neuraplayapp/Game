// Crafting, held items and farming. Pure rules: no rendering, no input.
//
// Everything a game wants to change (items, their models, recipes, crops) is in its game.json
// under "survival". A model that is not installed only means its item cannot be placed.
#pragma once

#include <glm/glm.hpp>

#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace survival {

struct Item {
    std::string id;
    std::string label;
    std::string use;    // tool:<break tool>, weapon, shield, seed, bucket, place; empty = material
    std::string model;  // for "place": asset name
    std::string crop;   // for "seed"
    std::string icon;   // part of the name of a model to picture it with; empty = drawn
    std::string group;  // tools, arms, materials, home, build
    std::string about;  // one line for the player
    float height = 0.0f; // > 0: size of the placed model in metres
    std::string skill;     // what handling it well takes, and how much of it
    int level = 0;
    float power = 1.0f;    // tools: against ordinary stone and wood
    float damage = 0.0f;   // weapons
    float heal = 0.0f;     // food
    float stamina = 0.0f;
};

struct Recipe {
    std::string makes;
    int count = 1;
    std::vector<std::pair<std::string, int>> needs;
    std::string station; // must stand near something with this in its name
    std::string skill;   // empty: crafting
    int level = 1;
    float xp = 5.0f;
    float seconds = 1.6f;
    std::string burns;   // cooking: what is left when it goes wrong
};

struct Find {
    std::string item;
    int least = 1, most = 1;
    float chance = 1.0f;
};

// Something that can be opened: chests, barrels, crates, or somebody who lies there.
struct Container {
    std::vector<std::string> match; // parts of model names, or "body:bandit"
    std::string label;
    int slots = 20;
    std::vector<Find> loot;
};

// Work that asks for skill: below the level a blow does next to nothing.
struct Gate {
    std::string match;   // part of the model name
    std::string skill;
    int level = 1;
};

// What a miner sees that others do not: from rock (not walls), one roll per blow that breaks it.
struct Vein {
    std::string item;
    int level = 1;
    float chance = 0.1f;
    float xp = 4.0f;
};

struct Crop {
    std::string id;
    std::string model;
    std::string seed;       // item sown and given back
    std::string yields;
    int amount = 3;
    int seedsBack = 2;
    float height = 0.9f;    // when ripe
    float seconds = 600.0f; // from seed to ripe, watered
};

struct Data {
    std::vector<Item> items;
    std::vector<Recipe> recipes;
    std::vector<Crop> crops;
    std::vector<Container> containers;
    std::vector<Gate> gates;
    std::vector<Vein> veins;
    std::vector<std::pair<std::string, int>> start; // what a new player carries
    const Item* item(const std::string& id) const;
    const Crop* crop(const std::string& id) const;
};

using CountFn = std::function<int(const std::string&)>;
bool canCraft(const Recipe& recipe, const CountFn& have);

struct Plot {
    glm::vec3 pos{0.0f};
    std::string crop;      // empty: tilled, nothing sown
    float growth = 0.0f;   // 0..1
    float water = 0.0f;    // 0..1
    int stage = -1;        // what is standing there now
    uint64_t body = 0;
};

constexpr int kStages = 4;
int stageOf(float growth);
float stageHeight(const Crop& crop, int stage);

class Farm {
public:
    std::vector<Plot> plots;
    int nearest(const glm::vec3& p, float radius) const;
    int till(const glm::vec3& p);                       // -1 when a plot is already that close
    bool sow(int plot, const Crop& crop);
    void water(const glm::vec3& p, float radius);
    // Lets time pass; returns the plots whose plants need another size.
    std::vector<int> grow(float seconds, const Data& data);
    bool ripe(int plot) const;
    void clear(int plot);
};

} // namespace survival
