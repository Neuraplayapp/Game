// Standalone character creation profile test: loads the real dwarf/roster data
// asset and checks the labels, slots and availability flags the UI and the
// equip systems rely on.
#include "character_creation.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

int gCases = 0;
int gFailures = 0;

void check(bool ok, const std::string& what) {
    ++gCases;
    if (!ok) {
        ++gFailures;
        std::printf("  FAIL %s\n", what.c_str());
    }
}

std::string findProfile(const char* argv1) {
    std::vector<std::string> candidates;
    if (argv1 != nullptr && argv1[0] != '\0') candidates.push_back(argv1);
    candidates.push_back("projects/the_medieval_experience/character_creation.json");
    candidates.push_back("../../projects/the_medieval_experience/character_creation.json");
    candidates.push_back("../projects/the_medieval_experience/character_creation.json");
    for (const std::string& c : candidates) {
        std::error_code ec;
        if (std::filesystem::is_regular_file(c, ec)) return c;
    }
    return std::string();
}

} // namespace

int main(int argc, char** argv) {
    const std::string path = findProfile(argc > 1 ? argv[1] : nullptr);
    if (path.empty()) {
        std::printf("[charcreate-pure] profile not found (cwd=%s) -> FAIL\n",
            std::filesystem::current_path().generic_string().c_str());
        return 1;
    }
    CharacterCreationProfile prof;
    std::string error;
    const bool loaded = loadCharacterCreationProfile(path, prof, error);
    check(loaded, "load " + path + " (" + error + ")");
    if (!loaded) {
        std::printf("[charcreate-pure] cases=%d failures=%d -> FAIL\n", gCases, gFailures);
        return 1;
    }
    std::printf("[charcreate-pure] profile '%s' characters=%zu options=%zu\n",
        prof.title.c_str(), prof.characters.size(), prof.optionCount());
    check(prof.characters.size() == 9, "nine characters (dwarf + eight humanoids)");
    const CharacterCreationCharacter* dwarf = prof.findCharacter("dwarf");
    check(dwarf != nullptr, "dwarf character present");
    if (dwarf != nullptr) {
        const CharacterCreationCategory* body = dwarf->findCategory("body");
        check(body != nullptr && !body->options.empty() &&
            body->options[0].asset == "dwarf" && body->options[0].kind == "model",
            "dwarf body option maps to the dwarf model asset");
        const CharacterCreationCategory* hair = dwarf->findCategory("hair");
        check(hair != nullptr && hair->options.size() == 2,
            "hair category has two options (beard+long hair / bald)");
        if (hair != nullptr && hair->options.size() == 2) {
            check(hair->options[0].item == "dwarf_hair" && hair->options[0].slot == "head" &&
                hair->options[0].kind == "part" && hair->options[0].isDefault,
                "hair default = dwarf_hair part on head slot");
            check(hair->options[1].kind == "none" && hair->options[1].slot == "head",
                "bald option clears the head slot");
        }
        const CharacterCreationCategory* armor = dwarf->findCategory("armor");
        const struct { const char* item; const char* slot; } want[] = {
            {"dwarf_belt", "waist"}, {"dwarf_boots", "feet"},
            {"dwarf_bracelet_1", "shoulders"}, {"dwarf_bracelet_2", "hands"},
            {"dwarf_bag", "back"}, {"dwarf_fabric", "chest"}, {"dwarf_pants", "legs"},
        };
        for (const auto& w : want) {
            bool found = false;
            if (armor != nullptr) {
                for (const CharacterCreationOption& o : armor->options) {
                    if (o.item == w.item && o.slot == w.slot && o.kind == "part") found = true;
                }
            }
            check(found, std::string("armor option ") + w.item + " -> slot " + w.slot);
        }
        const CharacterCreationCategory* weapons = dwarf->findCategory("weapons");
        check(weapons != nullptr && weapons->options.size() == 2 &&
            weapons->options[1].kind == "weapon" && weapons->options[1].item == "longsword_round_shield",
            "weapon option maps to the game longsword + shield");
        const CharacterCreationCategory* tattoos = dwarf->findCategory("tattoos");
        check(tattoos != nullptr && tattoos->available && tattoos->options.size() == 3,
            "tattoos category available with body tattoos + war paint + none options");
        if (tattoos != nullptr && tattoos->options.size() == 3) {
            check(tattoos->options[0].item == "dwarf_tattoos" &&
                tattoos->options[0].asset == "dwarf_tattoos" &&
                tattoos->options[0].kind == "paint" && tattoos->options[0].isDefault &&
                tattoos->options[0].available,
                "body tattoos option is the default paint part (dwarf_tattoos)");
            check(tattoos->options[1].item == "dwarf_warpaint" &&
                tattoos->options[1].asset == "dwarf_warpaint" &&
                tattoos->options[1].kind == "paint" && tattoos->options[1].available,
                "war paint option maps to the dwarf_warpaint paint part");
            check(tattoos->options[2].item == "none_tattoo" && tattoos->options[2].kind == "none" &&
                !tattoos->options[2].isDefault && tattoos->options[2].available,
                "'None' option clears the paint layer");
        }
    }
    for (const char* id : {"knight_templar", "viking_warrior", "archer_forester", "wizard",
             "monk", "noblewoman", "peasant_woman", "townsman_blacksmith"}) {
        const CharacterCreationCharacter* ch = prof.findCharacter(id);
        check(ch != nullptr && ch->findCategory("body") != nullptr &&
            ch->findCategory("body")->options[0].asset == id,
            std::string("roster character ") + id + " body option maps to its model");
    }
    // Malformed input must be rejected cleanly (error message, no crash).
    {
        const std::string tmp = "build_charcreate_bad.json";
        {
            std::ofstream out(tmp);
            out << "{\"characters\": 5}";
        }
        CharacterCreationProfile bad;
        std::string badErr;
        const bool ok = loadCharacterCreationProfile(tmp, bad, badErr);
        check(!ok && !badErr.empty(), "malformed profile rejected with an error");
        std::error_code ec;
        std::filesystem::remove(tmp, ec);
    }
    std::printf("[charcreate-pure] cases=%d failures=%d -> %s\n", gCases, gFailures,
        gFailures == 0 ? "PASS" : "FAIL");
    return gFailures == 0 ? 0 : 1;
}
