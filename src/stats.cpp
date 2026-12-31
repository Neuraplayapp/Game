#include "stats.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <ostream>
#include <sstream>

namespace stats {

namespace {
struct Info {
    const char* key;
    const char* label;
    const char* effect;
};
const Info kInfo[kStats] = {
    {"strength", "Strength", "Harder blows, heavier loads"},
    {"endurance", "Endurance", "Tires later, recovers sooner"},
    {"agility", "Agility", "Runs faster, jumps higher"},
    {"blades", "Weapons", "More from every weapon, better ones"},
    {"defence", "Defence", "Wounds go less deep, a steadier shield"},
    {"woodcutting", "Woodcutting", "Trees fall in fewer blows"},
    {"mining", "Mining", "Stone gives way, ore shows itself"},
    {"smithing", "Smithing", "Bars, tools, blades and shields"},
    {"crafting", "Crafting", "Furniture, buildings, leather"},
    {"farming", "Farming", "More from every harvest"},
    {"cooking", "Cooking", "Better food, less of it burnt"},
    {"taming", "Taming", "Animals trust you sooner"},
    {"riding", "Riding", "Steadier in the saddle"},
};
float value(const Sheet& s, int stat) { return s.level[static_cast<size_t>(stat)]; }
} // namespace

const char* key(int stat) { return kInfo[std::clamp(stat, 0, kStats - 1)].key; }
const char* label(int stat) { return kInfo[std::clamp(stat, 0, kStats - 1)].label; }
const char* effect(int stat) { return kInfo[std::clamp(stat, 0, kStats - 1)].effect; }

int find(const std::string& name) {
    for (int i = 0; i < kStats; ++i) {
        if (name == kInfo[i].key) return i;
    }
    return -1;
}

Sheet::Sheet() {
    level.fill(1.0f);
    talent.fill(1.0f);
}

float Sheet::progress(int stat) const {
    const float v = level[static_cast<size_t>(stat)];
    return v >= static_cast<float>(kMaxLevel) ? 1.0f : v - std::floor(v + 1e-4f);
}

float Sheet::grade(int stat) const {
    return std::clamp((level[static_cast<size_t>(stat)] - 1.0f) / static_cast<float>(kMaxLevel - 1), 0.0f, 1.0f);
}

int Sheet::total() const {
    int n = 0;
    for (int i = 0; i < kStats; ++i) n += whole(i);
    return n;
}

float xpFor(int stat, int level) {
    // Twenty goes for the first level of a skill, one in ten more for each after it: level 10
    // is an afternoon, 50 is a trade. The body itself changes more slowly.
    return (stat < kAttributes ? 42.0f : 20.0f) * std::pow(1.10f, static_cast<float>(level - 1));
}

int practise(Sheet& sheet, int stat, float amount) {
    if (stat < 0 || stat >= kStats || amount <= 0.0f) return 0;
    float& v = sheet.level[static_cast<size_t>(stat)];
    const int before = sheet.whole(stat);
    float left = amount * sheet.talent[static_cast<size_t>(stat)];
    while (left > 0.0f && v < static_cast<float>(kMaxLevel)) { // a big reward may carry over several levels
        const int now = sheet.whole(stat);
        const float need = xpFor(stat, now);
        const float room = (static_cast<float>(now + 1) - v) * need;
        if (left < room) {
            v += left / need;
            break;
        }
        left -= room;
        v = static_cast<float>(now + 1);
    }
    v = std::min(v, static_cast<float>(kMaxLevel));
    return sheet.whole(stat) > before ? sheet.whole(stat) : 0;
}

int pointsEarned(const Sheet& s) {
    int n = 0;
    for (int i = 0; i < kStats; ++i) n += s.whole(i) / kLevelsPerPoint;
    return n;
}

int pointsLeft(const Sheet& s) { return std::max(0, pointsEarned(s) - static_cast<int>(s.perks.size())); }

std::string whyNotLearn(const Sheet& s, const std::vector<Perk>& tree, const Perk& p) {
    if (s.perks.count(p.id) != 0u) return "known";
    if (p.stat >= 0 && s.whole(p.stat) < p.level) return std::string("needs ") + label(p.stat) + " " + std::to_string(p.level);
    for (const std::string& n : p.needs) {
        if (s.perks.count(n) != 0u) continue;
        for (const Perk& q : tree) {
            if (q.id == n) return "needs " + q.label;
        }
    }
    return pointsLeft(s) > 0 ? std::string() : std::string("no points left");
}

float bonus(const Sheet& s, const std::vector<Perk>& tree, const std::string& what) {
    float sum = 0.0f;
    for (const Perk& p : tree) {
        if (s.perks.count(p.id) == 0u) continue;
        for (const auto& [k, v] : p.gives) sum += k == what ? v : 0.0f;
    }
    return sum;
}

float strikePower(const Sheet& s, int skill, float staminaShare) {
    const float arm = 0.62f + 1.08f * s.grade(Strength);
    const float knack = skill >= 0 ? 0.72f + 1.05f * s.grade(skill) : 0.85f;
    const float tired = staminaShare > 0.25f ? 1.0f : 0.45f + 2.2f * std::max(staminaShare, 0.0f);
    return arm * knack * tired;
}

float staminaCost(const Sheet& s, const std::string& tool) {
    float cost = 5.0f;
    if (tool == "sledgehammer" || tool == "demolish") cost = 11.0f;
    else if (tool == "pickaxe") cost = 6.5f;
    else if (tool == "axe") cost = 6.0f;
    else if (tool == "hands" || tool == "stick") cost = 3.0f;
    return cost * (1.30f - 0.75f * s.grade(Endurance));
}

float staminaRegen(const Sheet& s) { return 0.85f + 0.70f * s.grade(Endurance); }
float runSpeed(const Sheet& s) { return 0.94f + 0.24f * s.grade(Agility); }
float jumpSpeed(const Sheet& s) { return 0.96f + 0.14f * s.grade(Agility); }
float maxCarryKg(const Sheet& s) { return 40.0f + 110.0f * s.grade(Strength); }
int harvestBonus(const Sheet& s) { return static_cast<int>(4.9f * s.grade(Farming)); }
float craftSaving(const Sheet& s) { return 0.35f * s.grade(Crafting); }
float saddleGrip(const Sheet& s) { return 1.0f - 0.5f * s.grade(Riding); }
float woundShare(const Sheet& s) { return 1.0f - 0.32f * s.grade(Defence) - 0.18f * s.grade(Endurance); }
float burnChance(int cooking, int needed) { return std::clamp(0.42f - 0.035f * static_cast<float>(cooking - needed), 0.0f, 0.9f); }
float handling(int have, int needed) {
    return have >= needed ? 1.0f : std::clamp(0.75f - 0.05f * static_cast<float>(needed - have), 0.25f, 0.75f);
}

float structureToughness(float longestMetres, bool building) {
    if (!building) return 1.0f;
    return 3.0f + 3.0f * std::clamp((longestMetres - 4.0f) / 16.0f, 0.0f, 1.0f);
}

Sheet presetFor(const Presets& presets, const std::string& character) {
    const Talents* best = nullptr;
    const auto it = presets.find(character);
    if (it != presets.end()) best = &it->second;
    if (best == nullptr) {
        // An imported model called "dwarf_old_miner" is still a dwarf.
        size_t longest = 0;
        std::string name = character;
        for (char& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        for (const auto& [id, t] : presets) {
            if (id.size() > longest && name.find(id) != std::string::npos) {
                best = &t;
                longest = id.size();
            }
        }
    }
    Sheet s;
    for (size_t i = 0; best != nullptr && i < s.talent.size(); ++i) {
        const float v = (*best)[i];
        if (v <= 0.0f) continue;
        // 5 is ordinary for the body; for a trade anything above 1 is a gift.
        s.talent[i] = i < static_cast<size_t>(kAttributes) ? 0.60f + 0.08f * v : 1.0f + 0.10f * (v - 1.0f);
    }
    return s;
}

void write(std::ostream& out, const Sheet& sheet) {
    for (int i = 0; i < kStats; ++i) out << "skill " << key(i) << ' ' << value(sheet, i) << '\n';
    for (const std::string& p : sheet.perks) out << "perk " << p << '\n';
}

bool readLine(const std::string& line, Sheet& sheet) {
    std::istringstream row(line);
    std::string kind, name;
    float v = 0.0f;
    if (!(row >> kind >> name)) return false;
    if (kind == "perk") {
        sheet.perks.insert(name);
        return true;
    }
    if (kind == "stat") return true; // the old scale of ten: everybody starts over at 1
    if (kind != "skill" || !(row >> v)) return false;
    const int i = find(name);
    if (i >= 0) sheet.level[static_cast<size_t>(i)] = std::clamp(v, 1.0f, static_cast<float>(kMaxLevel));
    return true;
}

} // namespace stats
