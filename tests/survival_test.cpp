// Crafting and farming rules.
#include "survival.h"
#include "stash.h"

#include <cmath>
#include <cstdio>
#include <map>
#include <string>

int main() {
    int failed = 0;
    const auto check = [&](bool ok, const char* what) {
        std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
        failed += ok ? 0 : 1;
    };
    survival::Data d;
    survival::Crop wheat;
    wheat.id = "wheat";
    wheat.seconds = 300.0f;
    d.crops.push_back(wheat);
    std::map<std::string, int> bag{{"wood", 2}, {"stone", 3}};
    const auto have = [&](const std::string& n) { return bag.count(n) != 0u ? bag[n] : 0; };
    survival::Recipe axe;
    axe.needs = {{"wood", 2}, {"stone", 2}};
    check(survival::canCraft(axe, have), "enough material");
    axe.needs.push_back({"iron", 1});
    check(!survival::canCraft(axe, have), "missing material");

    survival::Farm f;
    const int p = f.till({0, 0, 0});
    check(p == 0 && f.till({0.3f, 0, 0}) < 0 && f.till({1.0f, 0, 0}) == 1, "plots keep their distance");
    check(f.sow(0, wheat) && !f.sow(0, wheat), "a plot takes one crop");
    f.sow(1, wheat);
    check(f.grow(1.0f, d).size() == 2u, "the seedling appears");
    f.water({0, 0, 0}, 0.5f);
    f.grow(100.0f, d);
    check(f.plots[0].growth > f.plots[1].growth * 2.5f, "watered crops grow faster");
    for (int i = 0; i < 6; ++i) {
        f.water({0, 0, 0}, 0.5f);
        f.grow(60.0f, d);
    }
    check(f.ripe(0) && !f.ripe(1), "ripe when watered, not yet when dry");
    check(f.plots[0].stage == survival::kStages - 1, "ripe plants are full size");
    f.clear(0);
    check(!f.ripe(0) && f.sow(0, wheat), "the plot can be sown again");
    survival::Farm once, steps;
    for (survival::Farm* g : {&once, &steps}) {
        g->till({0, 0, 0});
        g->sow(0, wheat);
        g->water({0, 0, 0}, 1.0f);
    }
    once.grow(150.0f, d);
    for (int i = 0; i < 150; ++i) steps.grow(1.0f, d);
    check(std::abs(once.plots[0].growth - steps.plots[0].growth) < 0.01f, "sleeping equals waiting");
    survival::Container rule;
    rule.match = {"chest"};
    rule.label = "Chest";
    rule.slots = 3;
    rule.loot = {{"bread", 1, 2, 1.0f}, {"iron", 1, 3, 0.5f}};
    check(stash::ruleFor({rule}, "my_treasure_chest") == 0 && stash::ruleFor({rule}, "table") == -1, "boxes are known by name");
    stash::Box box = stash::fill(rule, 77u, 0.0f);
    check(stash::write(box.things) == stash::write(stash::fill(rule, 77u, 0.0f).things) && stash::count(box.things, "bread") >= 1, "the same box holds the same things");
    box.things = {{"bread", 2}};
    check(stash::put(box, "a", 1) && stash::put(box, "b", 5) && !stash::put(box, "c", 1) && stash::put(box, "bread", 1), "it can be full");
    check(stash::take(box, "b", 2) == 2 && stash::take(box, "b", 9) == 3 && stash::count(box.things, "b") == 0, "one takes what is there");
    check(stash::read(stash::write(box.things)) == box.things, "contents survive saving");
    std::printf("%s\n", failed == 0 ? "survival: PASS" : "survival: FAIL");
    return failed == 0 ? 0 : 1;
}
