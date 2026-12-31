// Deer and hens on an empty field: no assets, no device.
#include "../src/herd.h"

#include <cmath>
#include <cstdio>

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    std::printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) ++failures;
}
} // namespace

int main() {
    using namespace herd;
    Herd h;
    Kind deer;
    deer.id = "deer";
    deer.models = {"deer"};
    deer.food = {"wheat"};
    deer.feeds = 3;
    deer.level = 5;
    deer.loot = {{"venison", 2, 4}, {"hide", 1, 1}};
    Kind hen;
    hen.id = "chicken";
    hen.models = {"chicken", "rooster"};
    hen.shy = 2.0f;
    hen.run = 3.0f;
    hen.width = 0.2f;
    hen.health = 8.0f;
    hen.food = {"wheat_seed"};
    hen.feeds = 2;
    hen.gives = "egg";
    hen.givesEvery = 20.0f;
    hen.loot = {{"chicken_raw", 1, 1}};
    h.kinds = {deer, hen};
    World field;
    field.probe.ground = [](float, float, float, float& g) { g = 0.0f; return true; };
    field.probe.clear = [](const glm::vec3&, const glm::vec3&) { return true; };
    const float dt = 1.0f / 30.0f;
    check(h.kindOf("deer_female") == 0 && h.kindOf("rooster") == 1 && h.kindOf("horse") == -1, "models find their kind");
    h.add(0, {0, 0, 0}, 0.0f);
    h.add(0, {3, 0, 1}, 0.0f);
    Visitor far;
    far.pos = {60, 0, 0};
    for (int i = 0; i < 30 * 60; ++i) h.update(dt, far, {}, field);
    check(glm::length(h.all[0].pos) < 14.0f && h.all[0].mood != Mood::Flee, "left alone they graze about home");
    Visitor me;
    me.pos = h.all[0].pos + glm::vec3(8, 0, 0);
    me.speed = 4.0f;
    h.update(dt, me, {}, field);
    check(h.all[0].mood == Mood::Flee && h.all[1].mood == Mood::Flee, "somebody running up: the whole herd is off");
    for (int i = 0; i < 30 * 6; ++i) h.update(dt, me, {}, field);
    check(glm::length(h.all[0].pos - me.pos) > 20.0f, "far off");
    for (int i = 0; i < 30 * 20; ++i) h.update(dt, far, {}, field);
    me.pos = h.all[0].pos + glm::vec3(5.0f, 0, 0);
    me.speed = 0.8f;
    me.sneaking = true;
    me.holds = "wheat";
    float closest = 99.0f;
    for (int i = 0; i < 30 * 15; ++i) {
        h.update(dt, me, {}, field);
        closest = std::min(closest, glm::length(h.all[0].pos - me.pos));
    }
    check(closest < 1.8f, "a quiet hand with wheat in it brings one close");
    std::vector<Event> ev;
    check(h.feed(h.all[0].id, "wheat", 1, 1.0f, ev) == Fed::NotYet, "a beginner cannot win over a deer");
    int meals = 0;
    for (int k = 0; k < 40 && !h.all[0].tame; ++k) {
        if (h.feed(h.all[0].id, "wheat", 6, 1.0f, ev) == Fed::Yes) ++meals;
        for (int i = 0; i < 30 * 2; ++i) h.update(dt, me, {}, field);
    }
    check(h.all[0].tame && meals == 3, "three meals later it is tame");
    h.all[0].follow = true;
    me.holds.clear();
    me.pos += glm::vec3(15, 0, 0);
    for (int i = 0; i < 30 * 12; ++i) h.update(dt, me, {}, field);
    check(glm::length(h.all[0].pos - me.pos) < 4.0f, "and comes along");
    h.all[0].follow = false;
    // A pen: four walls 3 m away.
    World pen = field;
    pen.probe.clear = [](const glm::vec3& a, const glm::vec3& b) {
        const auto in = [](const glm::vec3& p) { return std::fabs(p.x - 100.0f) < 3.0f && std::fabs(p.z) < 3.0f; };
        return in(a) == in(b);
    };
    check(Herd::enclosed({100, 0, 0}, pen.probe) && !Herd::enclosed({80, 0, 0}, field.probe), "a pen is known as one");
    Animal& c = h.add(1, {100, 0, 0}, 0.0f);
    const int cid = c.id;
    c.tame = true;
    Visitor by;
    by.pos = {106, 0, 0};
    int eggs = 0;
    for (int i = 0; i < 30 * 50; ++i) {
        for (const Event& e : h.update(dt, by, {}, pen)) eggs += e.kind == Event::Kind::Gave ? 1 : 0;
    }
    const Animal& hc = *h.find(cid);
    check(eggs >= 2 && hc.ready == eggs, "a tame hen lays");
    check(std::fabs(hc.pos.x - 100.0f) < 3.0f && std::fabs(hc.pos.z) < 3.0f, "and stays in its pen");
    ev.clear();
    const glm::vec3 dir = glm::normalize(h.all[1].pos - (h.all[1].pos + glm::vec3(1, 0, 0)));
    int blows = 0;
    while (h.all[1].alive() && blows < 10) {
        h.strike(h.all[1].pos + glm::vec3(1, 0, 0), dir, 2.0f, 15.0f, ev);
        ++blows;
    }
    check(!h.all[1].alive() && blows == 3, "a deer falls to three good blows");
    const auto loot = h.butcher(h.all[1].id, 0.0f);
    check(loot.size() == 2 && loot[0].first == "venison" && loot[0].second >= 2 && loot[0].second <= 4, "and leaves venison and a hide");
    check(h.butcher(h.all[1].id, 0.0f).empty(), "once");
    std::printf("%s\n", failures == 0 ? "ALL PASS" : "FAILED");
    return failures == 0 ? 0 : 1;
}
