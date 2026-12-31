// Animals: grazing, taking fright, running, being won over with food, living in a pen, and
// what they leave behind. Pure rules; the kinds and their numbers are in game.json
// ("survival" / "animals"), so any rigged animal can be added there.
#pragma once

#include "walk_route.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace herd {

struct Drop {
    std::string item;
    int least = 1, most = 1;
};

struct Kind {
    std::string id;                    // "deer"
    std::string label;                 // "Deer"
    std::vector<std::string> models;   // parts of model names
    float health = 40.0f;
    float walk = 1.1f, run = 7.0f;     // m/s
    float shy = 14.0f;                 // metres at which a walking person is too close
    float width = 0.5f;                // of the body, for room
    std::vector<std::string> food;     // what it can be won over with; empty = cannot be tamed
    float feeds = 4.0f;                // good meals until it trusts
    int level = 1;                     // taming level needed
    float xp = 10.0f;                  // for each meal
    std::vector<Drop> loot;
    std::string gives;                 // eggs, wool: laid or grown while tame
    float givesEvery = 300.0f;         // seconds
};

enum class Mood { Graze, Walk, Alert, Flee, Come, Follow, Stay, Eat, Hurt, Dead };
const char* moodName(Mood m);

struct Animal {
    int id = 0;
    int kind = 0;
    glm::vec3 pos{0.0f};
    glm::vec3 home{0.0f};
    float yaw = 0.0f;
    float speed = 0.0f;
    float health = 1.0f;
    Mood mood = Mood::Graze;
    float clock = 0.0f, wait = 3.0f;
    glm::vec3 goal{0.0f};
    glm::vec3 fear{0.0f};
    float trust = 0.0f;                // 0 wild .. 1 tame
    bool tame = false;
    bool follow = false;
    std::string name;
    float full = 0.0f;                 // seconds until it eats again
    float gift = 0.0f;                 // seconds toward the next egg
    int ready = 0;                     // eggs waiting
    bool penned = false;
    float fall = 0.0f;
    bool looted = false;
    float dt = 0.0f, stuck = 0.0f;
    uint32_t dice = 1u;
    std::vector<glm::vec3> way;
    size_t wayAt = 0;
    glm::vec3 wayGoal{1e9f};
    float wayClock = 0.0f;
    bool alive() const { return health > 0.0f; }
};

struct Visitor {
    glm::vec3 pos{0.0f};
    float speed = 0.0f;
    bool sneaking = false;
    std::string holds;                 // food in the hand draws them near
    float calm = 1.0f;                 // > 1: a tamer's way with them
};

struct World {
    route::Probe probe;
    route::Map* routes = nullptr;
};

struct Event {
    enum class Kind { Startled, Died, Tamed, Gave, Call } kind;
    int who = 0;
    glm::vec3 at{0.0f};
};

enum class Fed { Yes, NotHungry, WrongFood, NotYet, TooWild };

class Herd {
public:
    std::vector<Kind> kinds;
    std::vector<Animal> all;
    int kindOf(const std::string& model) const;     // -1: nothing known about it
    Animal& add(int kind, const glm::vec3& at, float yaw);
    Animal* find(int id);
    const Kind& of(const Animal& a) const { return kinds[static_cast<size_t>(a.kind)]; }
    std::vector<Event> update(float dt, const Visitor& player, const std::vector<glm::vec3>& others, const World& world);
    // Something loud or violent: everybody within reach runs from it.
    void scare(const glm::vec3& at, float reach, std::vector<Event>& out);
    int strike(const glm::vec3& from, const glm::vec3& forward, float reach, float damage, std::vector<Event>& out);
    Fed feed(int id, const std::string& item, int tamingLevel, float ease, std::vector<Event>& out);
    std::vector<std::pair<std::string, int>> butcher(int id, float luck);
    // Fenced in all round? Looked at now and then, not every frame.
    static bool enclosed(const glm::vec3& at, const route::Probe& probe);

private:
    void walk(Animal& a, const glm::vec3& to, float pace, const World& world);
    void enter(Animal& a, Mood m);
    int plans_ = 0;
    int look_ = 0;
};

} // namespace herd
