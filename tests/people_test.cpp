// Guards, bandits and villagers on an empty field: no assets, no device.
#include "../src/people.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    std::printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) ++failures;
}
people::Decl who(people::Role r, float x, float z) {
    people::Decl d;
    d.role = r;
    d.at = {x, z};
    return d;
}
} // namespace

int main() {
    using namespace people;
    World field;
    field.ground = [](float, float, float, float& g) { g = 0.0f; return true; };
    field.clear = [](const glm::vec3&, const glm::vec3&) { return true; };
    const float dt = 1.0f / 60.0f;
    {
        Crowd c;
        c.add(who(Role::Bandit, 0, 8), {0, 0, 8});
        c.all[0].yaw = 3.14159f; // looking this way
        c.all[0].courage = 1.0f; // fights to the end
        Player me;
        int blows = 0;
        float first = -1.0f;
        for (int i = 0; i < 60 * 12; ++i) {
            for (const Event& e : c.update(dt, me, field)) {
                if (e.kind != Event::Kind::StrikesPlayer) continue;
                ++blows;
                if (first < 0.0f) first = static_cast<float>(i) * dt;
            }
        }
        check(blows >= 3 && blows <= 10, "a bandit comes and strikes, with pauses between");
        check(first > 1.5f, "not at once");
        check(glm::length(c.all[0].pos - me.pos) < 3.5f, "it stays close");
        std::vector<Event> out;
        int swings = 0;
        while (c.all[0].alive() && swings < 40) {
            me.forward = glm::normalize(c.all[0].pos - me.pos + glm::vec3(0, 0, 1e-4f));
            c.playerStrikes(me, 2.3f, 28.0f, field, out);
            ++swings;
            for (int i = 0; i < 40; ++i) c.update(dt, me, field);
        }
        check(!c.all[0].alive() && swings >= 3 && swings < 25, "it can be beaten, not by one blow");
        for (int i = 0; i < 80; ++i) c.update(dt, me, field);
        check(c.all[0].mood == Mood::Dead && c.all[0].fall == 1.0f, "and lies where it fell");
    }
    {
        Crowd c;
        c.add(who(Role::Guard, 0, 0), {0, 0, 0});
        c.add(who(Role::Bandit, 6, 0), {6, 0, 0});
        c.add(who(Role::Villager, 3, 6), {3, 0, 6});
        Player far;
        far.pos = {40, 0, 40};
        bool fled = false;
        int died = 0;
        for (int i = 0; i < 60 * 60 && died == 0; ++i) {
            for (const Event& e : c.update(dt, far, field)) died += e.kind == Event::Kind::Died ? 1 : 0;
            fled = fled || c.all[2].mood == Mood::Flee;
        }
        check(died >= 1, "guards and bandits fight it out by themselves");
        check(fled || c.all[2].alive(), "villagers keep out of it");
    }
    {
        Crowd c;
        c.add(who(Role::Guard, 0, 2), {0, 0, 2});
        Player me;
        for (int i = 0; i < 300; ++i) c.update(dt, me, field);
        check(c.all[0].foe == -2, "a guard leaves a peaceful player alone");
        std::vector<Event> out;
        me.forward = {0, 0, 1};
        me.pos = c.all[0].pos - glm::vec3(0, 0, 1.2f);
        c.playerStrikes(me, 2.3f, 10.0f, field, out);
        for (int i = 0; i < 60; ++i) c.update(dt, me, field);
        check(c.all[0].foe == -1, "but not one who hits it");
    }
    {
        Crowd c;
        c.add(who(Role::Villager, 0, 0), {0, 0, 0});
        Player far;
        far.pos = {30, 0, 0};
        float reach = 0.0f, moved = 0.0f;
        glm::vec3 last = c.all[0].pos;
        for (int i = 0; i < 60 * 90; ++i) {
            c.update(dt, far, field);
            moved += glm::length(c.all[0].pos - last);
            last = c.all[0].pos;
            reach = std::max(reach, glm::length(c.all[0].pos));
        }
        check(moved > 8.0f && reach < 7.5f, "a villager wanders about, near home");
    }
    {
        World wall = field; // a wall at z = 3
        wall.clear = [](const glm::vec3& a, const glm::vec3& b) { return !((a.z < 3.0f) != (b.z < 3.0f)) || a.x > 4.0f; };
        Crowd c;
        c.add(who(Role::Bandit, 0, 6), {0, 0, 6});
        Player me;
        int hits = 0;
        for (int i = 0; i < 60 * 4; ++i) {
            for (const Event& e : c.update(dt, me, wall)) hits += e.kind == Event::Kind::StrikesPlayer ? 1 : 0;
        }
        check(hits == 0, "nobody strikes through a wall");
    }
    {
        Crowd c; // its back is turned
        c.add(who(Role::Bandit, 0, 8), {0, 0, 8});
        c.all[0].wait = 100.0f;
        Player me;
        me.sneaking = true;
        for (int i = 0; i < 60 * 8; ++i) c.update(dt, me, field);
        check(c.all[0].foe == -2 && c.all[0].aware < 0.1f, "who comes from behind, quietly, is not noticed");
        me.noise = 12.0f;
        c.update(dt, me, field);
        check(c.all[0].aware > 0.5f && c.all[0].foe == -2, "a noise makes it look, not attack");
        me.noise = 0.0f;
        me.sneaking = false;
        for (int i = 0; i < 60 * 4; ++i) c.update(dt, me, field);
        check(c.all[0].foe == -1, "then it sees who it was");
        // Out of sight: it goes where it last saw the player, looks about and gives up.
        World fog = field;
        fog.clear = [](const glm::vec3& a, const glm::vec3& b) { return a.y < 1.5f || glm::length(a - b) < 1.0f; };
        me.pos = {40, 0, 0};
        bool searched = false, lost = false;
        for (int i = 0; i < 60 * 40; ++i) {
            for (const Event& e : c.update(dt, me, fog)) lost = lost || (e.kind == Event::Kind::Shout && e.amount == kLost);
            searched = searched || c.all[0].mood == Mood::Search;
        }
        check(searched && lost && c.all[0].foe == -2, "it loses a player it cannot see, after searching");
    }
    {
        Crowd c;
        for (int k = 0; k < 5; ++k) c.add(who(Role::Bandit, -4.0f + 2.0f * static_cast<float>(k), 7), {-4.0f + 2.0f * static_cast<float>(k), 0, 7});
        for (Person& p : c.all) p.yaw = 3.14159f;
        Player me;
        int most = 0;
        float widest = 0.0f;
        for (int i = 0; i < 60 * 20; ++i) {
            c.update(dt, me, field);
            int now = 0;
            for (const Person& p : c.all) now += p.swing >= 0.0f ? 1 : 0;
            most = std::max(most, now);
            for (const Person& a : c.all) {
                for (const Person& b : c.all) widest = std::max(widest, std::acos(std::clamp(glm::dot(glm::normalize(a.pos), glm::normalize(b.pos)), -1.0f, 1.0f)));
            }
        }
        check(most >= 1 && most <= 2, "five bandits: never more than two strike at once");
        check(widest > 2.2f, "and the others get round to the sides");
        me.blocking = true;
        bool heavy = false;
        for (int i = 0; i < 60 * 25; ++i) {
            for (const Event& e : c.update(dt, me, field)) heavy = heavy || (e.kind == Event::Kind::StrikesPlayer && e.heavy);
        }
        check(heavy, "hiding behind the shield brings the heavy blow");
    }
    {
        // A wall from x = -6 to 6 at z = 4 with the target behind it: round the end of it.
        World wall = field;
        wall.clear = [](const glm::vec3& a, const glm::vec3& b) {
            if ((a.z < 4.0f) == (b.z < 4.0f)) return true;
            const float t = (4.0f - a.z) / (b.z - a.z);
            return std::fabs(a.x + (b.x - a.x) * t) > 6.0f;
        };
        route::Map map;
        map.refill(100000);
        std::vector<glm::vec3> way;
        const bool ok = map.find({0, 0, 0}, {0, 0, 8}, {wall.ground, wall.clear}, way);
        float x = 0.0f;
        for (const glm::vec3& q : way) x = std::max(x, std::fabs(q.x));
        check(ok && x > 6.0f && x < 9.0f, "the way leads round the wall");
        check(way.size() <= 6u, "without zigzag");
        World steps = field; // a table: 0.8 m up between x 2 and 3
        steps.ground = [](float gx, float, float, float& g) { g = gx > 2.0f && gx < 3.0f ? 0.8f : 0.0f; return true; };
        check(!route::Map::straight({0, 0, 0}, {5, 0, 0}, {steps.ground, steps.clear}), "nobody walks over a table");
        Crowd c;
        wall.routes = &map;
        Decl d = who(Role::Guard, 0, 0);
        d.path = {{0, 0}, {0, 8}};
        c.add(d, {0, 0, 0});
        Player far;
        far.pos = {30, 0, 30};
        bool there = false;
        for (int i = 0; i < 60 * 60 && !there; ++i) {
            c.update(dt, far, wall);
            there = glm::length(c.all[0].pos - glm::vec3(0, 0, 8)) < 0.8f;
        }
        check(there, "a guard walks its round past the wall");
    }
    {
        Crowd c;
        c.add(who(Role::Villager, 0, 0), {0, 0, 0});
        c.add(who(Role::Villager, 5, 0), {5, 0, 0});
        World town = field;
        town.spots = {{Spot::Kind::Water, {4, 0, 4}, 0.8f}, {Spot::Kind::Table, {-3, 0, 2}, 0.7f}};
        Player far;
        far.pos = {40, 0, 0};
        bool worked = false, talked = false, rested = false;
        for (int i = 0; i < 60 * 240; ++i) {
            c.update(1.0f / 30.0f, far, town);
            for (const Person& p : c.all) {
                worked = worked || (p.mood == Mood::Work && p.spot >= 0);
                talked = talked || p.mood == Mood::Chat;
            }
        }
        town.hour = 23.0f;
        for (int i = 0; i < 60 * 60; ++i) c.update(1.0f / 30.0f, far, town);
        rested = c.all[0].mood == Mood::Rest && c.all[1].mood == Mood::Rest;
        check(worked && talked, "villagers work at things and talk to each other");
        check(rested, "and are at home at night");
    }
    std::printf("%s\n", failures == 0 ? "ALL PASS" : "FAILED");
    return failures == 0 ? 0 : 1;
}
