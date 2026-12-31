// The people of a world: villagers, guards, stewards, bandits. What they decide and what
// happens to them; the renderer draws the result through motion::Body.
//
// Pure rules. The world is reached through a few callbacks, so it can be tested without one.
#pragma once

#include "motion.h"
#include "walk_route.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace people {

enum class Role { Villager, Guard, Steward, Bandit };
enum class Mood { Idle, Walk, Talk, Work, Chase, Circle, Strike, Guarding, Hurt, Flee, Home, Suspect, Search, Chat, Rest, Dead };

const char* roleName(Role r);
const char* moodName(Mood m);
Role roleFrom(const std::string& name);

// As written in a scene file.
struct Decl {
    Role role = Role::Villager;
    std::string model;             // character model; empty or missing = one that fits the role
    std::string name;
    std::string about;             // who a steward is, for the language model
    glm::vec2 at{0.0f};
    float yaw = 0.0f;
    float roam = 6.0f;             // how far from home they wander
    std::vector<glm::vec2> path;   // a guard's round
};

struct Person {
    Decl decl;
    int id = 0;
    glm::vec3 pos{0.0f};
    glm::vec3 home{0.0f};
    float yaw = 0.0f;
    float speed = 0.0f;
    float health = 100.0f;
    float power = 1.0f;     // strike strength
    float skill = 0.5f;     // how well and how often it guards
    Mood mood = Mood::Idle;
    float clock = 0.0f;     // time in this mood
    float wait = 0.0f;
    glm::vec3 goal{0.0f};
    size_t leg = 0;
    int foe = -2;           // person id, -1 = the player, -2 = nobody
    float swing = -1.0f;    // seconds into a blow, < 0 none
    bool struck = false;    // this blow has landed or missed
    float cooldown = 0.0f;
    float hurt = 0.0f;      // 1 right after a hit, fades
    glm::vec3 hurtFrom{0.0f, 0.0f, 1.0f};
    float guard = 0.0f;
    float fall = 0.0f;      // 0 standing .. 1 on the ground
    float fallYaw = 0.0f;
    float angry = 0.0f;     // seconds a guard or villager holds something against the player
    bool looted = false;
    bool follow = false;    // walks with the player
    float dt = 0.0f;
    uint32_t dice = 1u;
    float stuck = 0.0f;
    // What it knows. Nobody knows where the player is without having seen or heard them.
    float aware = 0.0f;             // 0 nothing .. 1 certain
    glm::vec3 lastSeen{0.0f};
    float sinceSeen = 99.0f;
    // The way it is walking.
    std::vector<glm::vec3> way;
    size_t wayAt = 0;
    glm::vec3 wayGoal{1e9f};
    float wayClock = 0.0f;
    // In a fight.
    bool turn = false;              // allowed to strike: at most two at a time close in on one foe
    bool heavy = false;             // this blow is the slow one that breaks a guard
    int blocked = 0;                // blows of its own that a shield has stopped in a row
    float hop = 0.0f;               // seconds left of a jump back
    bool broken = false;            // has had enough
    float courage = 0.5f;
    int partner = -1;               // who it is chatting with
    int spot = -1;                  // where it is working
    bool alive() const { return health > 0.0f; }
    bool armed() const { return decl.role == Role::Guard || decl.role == Role::Bandit; }
};

struct Player {
    glm::vec3 pos{0.0f};
    glm::vec3 forward{0.0f, 0.0f, 1.0f};
    bool alive = true;
    bool striking = false;  // in the first half of a swing
    bool sneaking = false;
    bool blocking = false;
    float noise = 0.0f;     // metres at which steps and blows are heard
};

// Something people have business with: a well, a table, a field, a fire.
struct Spot {
    enum class Kind { Work, Water, Table, Fire, Field } kind = Kind::Work;
    glm::vec3 pos{0.0f};
    float radius = 1.0f; // how close one stands to it
};

struct World {
    // Ground at x/z near height y; false = nowhere to stand.
    std::function<bool(float x, float z, float y, float& ground)> ground;
    // Free way from a to b at body height.
    std::function<bool(const glm::vec3& a, const glm::vec3& b)> clear;
    route::Map* routes = nullptr;   // ways round things; without it people walk straight
    std::vector<Spot> spots;
    float hour = 12.0f;
    float light = 1.0f;             // how far one can see: 1 day .. 0.4 night
};

// What a shout is about (Event::amount).
constexpr float kAttack = 1.0f, kLost = 2.0f, kAlarm = 3.0f, kGivesUp = 4.0f, kHeard = 5.0f;

struct Event {
    enum class Kind { StrikesPlayer, Hit, Died, Shout, Step, Whoosh } kind;
    int who = 0;
    glm::vec3 at{0.0f};
    glm::vec3 dir{0.0f};
    float amount = 0.0f;
    bool heavy = false;
};

constexpr float kBlow = 0.92f;       // seconds for one swing
constexpr float kWindup = 0.40f;     // shares of it: time to see it coming
constexpr float kImpact = 0.55f;
constexpr float kReach = 2.05f;

class Crowd {
public:
    std::vector<Person> all;
    void clear() { all.clear(); }
    void add(const Decl& decl, const glm::vec3& ground);
    std::vector<Event> update(float dt, const Player& player, const World& world);
    // The player's blow. Returns the id of whoever it hit, -1 = nobody. Nothing through walls.
    int playerStrikes(const Player& player, float reach, float damage, const World& world, std::vector<Event>& out);
    const Person* nearestTo(const glm::vec3& p, float radius, bool livingOnly) const;
    Person* find(int id);

private:
    void decide(Person& p, const Player& player, const World& world, std::vector<Event>& out);
    void walk(Person& p, const glm::vec3& to, float pace, const World& world);
    void enter(Person& p, Mood m);
    void sense(Person& p, const Player& player, const World& world, std::vector<Event>& out);
    void fight(Person& p, const Player& player, const World& world, std::vector<Event>& out);
    void live(Person& p, const Player& player, const World& world);
    bool sees(const Person& p, const glm::vec3& at, float range, const World& world) const;
    void alarm(const Person& from, const glm::vec3& where, int foe, float reach);
    int plans_ = 0; // ways that may still be looked for this frame
    bool harm(Person& p, float damage, const glm::vec3& from, int by, std::vector<Event>& out);
    glm::vec3 place(int foe, const Player& player) const;
    bool standing(int foe, const Player& player) const;
    float now_ = 0.0f;
};

// The pose of one person this frame.
motion::Body bodyOf(const Person& p, const Player& player);

} // namespace people
