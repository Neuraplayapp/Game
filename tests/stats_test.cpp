// Attributes and skills: no assets, no device.
#include "../src/stats.h"

#include <cmath>
#include <cstdio>
#include <sstream>

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    std::printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) ++failures;
}
} // namespace

int main() {
    using namespace stats;
    Sheet man;
    check(man.whole(Strength) == 1 && man.total() == kStats, "everybody starts at 1 in everything");
    const float first = strikePower(man, Mining, 1.0f);
    check(first < 0.5f, "a beginner's blow is worth less than half");
    Presets presets;
    presets["dwarf"][Strength] = 8;
    presets["dwarf"][Mining] = 4;
    Sheet dwarf = presetFor(presets, "Dwarf_Miner");
    check(dwarf.whole(Mining) == 1 && dwarf.talent[Mining] > 1.2f, "a dwarf starts at 1 too, and learns mining faster");
    check(presetFor(presets, "robot").talent[Mining] == 1.0f, "an unknown character is ordinary");
    int man2 = 0, dwarf2 = 0;
    while (man.whole(Mining) < 5) { practise(man, Mining, 1.0f); ++man2; }
    while (dwarf.whole(Mining) < 5) { practise(dwarf, Mining, 1.0f); ++dwarf2; }
    check(man2 > 70 && man2 < 120 && dwarf2 < man2, "level 5 of a trade is about ninety goes, fewer for the gifted");
    check(xpFor(Mining, 20) > 5.0f * xpFor(Mining, 1), "and each level is further off");
    check(practise(man, Mining, 400.0f) > 6, "a big reward carries over several levels");
    for (int i = 0; i < 200000; ++i) practise(man, Mining, 1.0f);
    for (int i = 0; i < 200000; ++i) practise(man, Strength, 1.0f);
    check(man.whole(Mining) == kMaxLevel && man.progress(Mining) == 1.0f, "fifty is the top");
    check(strikePower(man, Mining, 1.0f) > 5.0f * first, "a master's blow is worth several of a beginner's");
    check(strikePower(man, Mining, 0.02f) < 0.6f * strikePower(man, Mining, 1.0f), "but not when worn out");
    check(handling(3, 10) < 0.5f && handling(10, 10) == 1.0f, "a tool for better hands is clumsy");
    check(burnChance(1, 1) > 0.3f && burnChance(20, 1) == 0.0f, "cooks stop burning things");
    check(structureToughness(12.0f, true) > 4.0f && structureToughness(12.0f, false) == 1.0f, "a house takes several times what a crate does");
    // The tree.
    Perk a, b;
    a.id = "a"; a.label = "A"; a.stat = Woodcutting; a.level = 5; a.gives = {{"x", 0.25f}};
    b.id = "b"; b.label = "B"; b.stat = Woodcutting; b.level = 5; b.needs = {"a"}; b.gives = {{"x", 0.5f}};
    const std::vector<Perk> tree{a, b};
    Sheet s;
    check(pointsLeft(s) == 0 && !whyNotLearn(s, tree, a).empty(), "no points, nothing to learn");
    s.level[Woodcutting] = 10.0f;
    check(pointsLeft(s) == 2 && whyNotLearn(s, tree, a).empty() && whyNotLearn(s, tree, b) == "needs A", "one after the other");
    s.perks.insert("a");
    check(pointsLeft(s) == 1 && whyNotLearn(s, tree, b).empty() && bonus(s, tree, "x") == 0.25f, "it counts, and opens the next");
    std::ostringstream out;
    write(out, s);
    std::istringstream in(out.str());
    Sheet back;
    std::string line;
    int read = 0;
    while (std::getline(in, line)) read += readLine(line, back) ? 1 : 0;
    check(read == kStats + 1 && back.whole(Woodcutting) == 10 && back.perks.count("a") == 1u, "saved and read back");
    check(readLine("stat strength 8", back) && back.whole(Strength) == 1, "the old scale of ten is not carried over");
    check(!readLine("item pickaxe 1", back), "other lines are left alone");
    std::printf("%s\n", failures == 0 ? "ALL PASS" : "FAILED");
    return failures == 0 ? 0 : 1;
}
