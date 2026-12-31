// What a character is good at, and how it gets better at it. Pure rules: no rendering, no input.
//
// Everybody starts at 1 in everything and gets better by doing it, up to 50, each level a little
// further off than the last. Who the character is decides how fast it learns what (game.json,
// "characterStats": 1 slow .. 10 gifted). Every fifth level of anything gives a point for the
// tree of knacks (game.json, "perks").
#pragma once

#include <array>
#include <iosfwd>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace stats {

enum Stat {
    Strength, Endurance, Agility,
    Blades, Defence,
    Woodcutting, Mining, Smithing, Crafting,
    Farming, Cooking, Taming, Riding,
    kStats
};
constexpr int kAttributes = 3;
constexpr int kMaxLevel = 50;
constexpr int kLevelsPerPoint = 5;

const char* key(int stat);   // for files
const char* label(int stat); // for people
const char* effect(int stat);
int find(const std::string& key); // -1 unknown

struct Sheet {
    Sheet();
    std::array<float, kStats> level;  // whole part = level, rest = progress
    std::array<float, kStats> talent; // how fast it is learned, 1 = like anybody
    std::set<std::string> perks;
    int whole(int stat) const { return static_cast<int>(level[static_cast<size_t>(stat)] + 1e-4f); }
    float progress(int stat) const;
    float grade(int stat) const;      // 0 beginner .. 1 master
    int total() const;
};

float xpFor(int stat, int level);     // practice it takes from this level to the next
// Practice. Returns the new level when one was gained, else 0.
int practise(Sheet& sheet, int stat, float amount);

// ---- the tree
struct Perk {
    std::string id, label, about;
    std::string branch;                // body, arms, woods, stone, land
    int stat = -1;
    int level = 1;
    std::vector<std::string> needs;    // other perks
    std::vector<std::pair<std::string, float>> gives;
};
int pointsEarned(const Sheet& s);
int pointsLeft(const Sheet& s);
std::string whyNotLearn(const Sheet& s, const std::vector<Perk>& tree, const Perk& p); // empty: can be learned
float bonus(const Sheet& s, const std::vector<Perk>& tree, const std::string& what);   // sum of what the learned ones give

// ---- what it does; 1.0 for somebody halfway
float strikePower(const Sheet& s, int skill, float staminaShare);
float staminaCost(const Sheet& s, const std::string& tool);
float staminaRegen(const Sheet& s);
float runSpeed(const Sheet& s);
float jumpSpeed(const Sheet& s);
float maxCarryKg(const Sheet& s);
int harvestBonus(const Sheet& s);          // extra items per harvest
float craftSaving(const Sheet& s);         // chance to keep one of each ingredient
float saddleGrip(const Sheet& s);          // less sway and stagger
float woundShare(const Sheet& s);          // of a blow that gets through
float burnChance(int cooking, int needed); // of spoiling a dish
// Handling something meant for better hands: 1 = fine, less = clumsy.
float handling(int have, int needed);

// Blows a body takes before it gives, by how big and how solidly built it is.
float structureToughness(float longestMetres, bool building);

using Talents = std::array<float, kStats>;           // 1..10, 0 = not said
using Presets = std::map<std::string, Talents>;      // by character id
Sheet presetFor(const Presets& presets, const std::string& character);

void write(std::ostream& out, const Sheet& sheet);    // "skill <key> <value>" and "perk <id>" lines
bool readLine(const std::string& line, Sheet& sheet); // false when it is something else

} // namespace stats
