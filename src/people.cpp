#include "people.h"

#include <algorithm>
#include <cmath>

namespace people {

namespace {

float roll(Person& p) {
    p.dice = p.dice * 1664525u + 1013904223u;
    return static_cast<float>(p.dice >> 8u) / 16777216.0f;
}

glm::vec3 flat(const glm::vec3& v) { return {v.x, 0.0f, v.z}; }

glm::vec3 unit(const glm::vec3& v, const glm::vec3& fallback) {
    const float l = glm::length(v);
    return l > 1e-4f ? v / l : fallback;
}

glm::vec3 facing(float yaw) { return {std::sin(yaw), 0.0f, std::cos(yaw)}; }

void turnTo(Person& p, const glm::vec3& at, float rate) {
    const glm::vec3 d = flat(at - p.pos);
    if (glm::length(d) < 0.05f) return;
    const float want = std::atan2(d.x, d.z);
    p.yaw += std::remainder(want - p.yaw, 6.2831853f) * (1.0f - std::exp(-rate * p.dt));
}

} // namespace

const char* roleName(Role r) {
    static const char* const n[] = {"villager", "guard", "steward", "bandit"};
    return n[static_cast<int>(r)];
}

const char* moodName(Mood m) {
    static const char* const n[] = {"idle", "walk", "talk", "work", "chase", "circle", "strike", "guarding", "hurt",
        "flee", "home", "suspect", "search", "chat", "rest", "dead"};
    return n[static_cast<int>(m)];
}

Role roleFrom(const std::string& name) {
    for (Role r : {Role::Guard, Role::Steward, Role::Bandit}) {
        if (name == roleName(r)) return r;
    }
    return Role::Villager;
}

void Crowd::add(const Decl& decl, const glm::vec3& ground) {
    Person p;
    p.decl = decl;
    p.id = all.empty() ? 0 : all.back().id + 1;
    p.pos = p.home = p.goal = ground;
    p.yaw = decl.yaw;
    p.dice = 2654435761u * static_cast<uint32_t>(p.id + 1) + 17u;
    p.wait = roll(p) * 4.0f;
    p.courage = 0.25f + 0.65f * roll(p);
    if (decl.role == Role::Guard) {
        p.health = 130.0f;
        p.skill = 0.65f;
        p.power = 1.1f;
    } else if (decl.role == Role::Bandit) {
        p.health = 80.0f + 30.0f * roll(p);
        p.skill = 0.30f + 0.25f * roll(p);
        p.power = 0.85f + 0.3f * roll(p);
    } else {
        p.health = 60.0f;
    }
    all.push_back(p);
}

Person* Crowd::find(int id) {
    for (Person& p : all) {
        if (p.id == id) return &p;
    }
    return nullptr;
}

const Person* Crowd::nearestTo(const glm::vec3& at, float radius, bool livingOnly) const {
    const Person* best = nullptr;
    float bestD = radius;
    for (const Person& p : all) {
        if (livingOnly && !p.alive()) continue;
        const float d = glm::length(flat(p.pos - at));
        if (d > bestD || std::fabs(p.pos.y - at.y) > 2.5f) continue;
        bestD = d;
        best = &p;
    }
    return best;
}

glm::vec3 Crowd::place(int foe, const Player& player) const {
    if (foe == -1) return player.pos;
    for (const Person& p : all) {
        if (p.id == foe) return p.pos;
    }
    return glm::vec3(1e6f);
}

bool Crowd::standing(int foe, const Player& player) const {
    if (foe == -1) return player.alive;
    for (const Person& p : all) {
        if (p.id == foe) return p.alive();
    }
    return false;
}

void Crowd::enter(Person& p, Mood m) {
    if (p.mood == m) return;
    p.mood = m;
    p.clock = 0.0f;
    if (m != Mood::Chat) p.partner = -1;
}

// Eyes: in front, near enough, and nothing in between.
bool Crowd::sees(const Person& p, const glm::vec3& at, float range, const World& world) const {
    const glm::vec3 d = at - p.pos;
    const float l = glm::length(flat(d));
    if (l > range || std::fabs(d.y) > 7.0f) return false;
    if (l > 2.2f && glm::dot(unit(flat(d), facing(p.yaw)), facing(p.yaw)) < 0.10f) return false;
    return !world.clear || world.clear(p.pos + glm::vec3(0.0f, 1.55f, 0.0f), at + glm::vec3(0.0f, 1.15f, 0.0f));
}

// Word travels as far as a voice does. Those who hear it know where, not more.
void Crowd::alarm(const Person& from, const glm::vec3& where, int foe, float reach) {
    for (Person& o : all) {
        if (o.id == from.id || !o.alive() || !o.armed() || o.foe != -2 || o.broken) continue;
        if ((o.decl.role == Role::Bandit) != (from.decl.role == Role::Bandit)) continue;
        if (glm::length(flat(o.pos - from.pos)) > reach) continue;
        o.foe = foe;
        o.lastSeen = where;
        o.sinceSeen = 1.5f;
        o.aware = 1.0f;
        if (foe == -1 && o.decl.role != Role::Bandit) o.angry = std::max(o.angry, 40.0f);
        enter(o, Mood::Chase);
    }
}

// There by the way that exists: along the planned points, sliding round what moves.
void Crowd::walk(Person& p, const glm::vec3& to, float pace, const World& world) {
    glm::vec3 d = flat(to - p.pos);
    float left = glm::length(d);
    if (left < 0.25f) {
        p.speed = 0.0f;
        p.way.clear();
        return;
    }
    p.wayClock -= p.dt;
    if (world.routes != nullptr && left > 1.3f) {
        const bool moved = glm::length(flat(to - p.wayGoal)) > std::max(0.8f, left * 0.12f);
        if ((moved || p.wayClock <= 0.0f) && plans_ > 0 && (p.wayClock <= 0.0f || p.way.empty() || moved)) {
            --plans_;
            const route::Probe probe{world.ground, world.clear};
            p.wayGoal = to;
            p.wayClock = 1.4f + 0.8f * roll(p);
            p.wayAt = 0;
            p.way.clear();
            if (left > 14.0f || !route::Map::straight(p.pos, to, probe)) world.routes->find(p.pos, to, probe, p.way);
        }
        while (p.wayAt < p.way.size() && glm::length(flat(p.way[p.wayAt] - p.pos)) < 0.45f) ++p.wayAt;
        if (p.wayAt < p.way.size()) {
            d = flat(p.way[p.wayAt] - p.pos);
            left = std::max(glm::length(d), 0.25f);
        }
    }
    glm::vec3 way = d / left;
    // Room for others.
    for (const Person& o : all) {
        if (o.id == p.id || !o.alive()) continue;
        const glm::vec3 a = flat(p.pos - o.pos);
        const float l = glm::length(a);
        if (l < 0.95f && l > 1e-3f) way += a / l * (0.95f - l) * 1.6f;
    }
    way = unit(way, d / left);
    const float look = 0.55f + pace * 0.14f;
    const auto open = [&](const glm::vec3& w) {
        if (world.clear) { // knees and chest: a bench is in the way too
            for (float h : {0.5f, 1.1f}) {
                const glm::vec3 from = p.pos + glm::vec3(0.0f, h, 0.0f);
                if (!world.clear(from, from + w * look)) return false;
            }
        }
        float g = p.pos.y;
        const glm::vec3 next = p.pos + w * 0.45f;
        return !world.ground || (world.ground(next.x, next.z, p.pos.y, g) && std::fabs(g - p.pos.y) < route::kStep + 0.05f);
    };
    glm::vec3 go(0.0f);
    bool found = false;
    const float side = (p.id & 1) != 0 ? 1.0f : -1.0f;
    for (float a : {0.0f, 0.4f, -0.4f, 0.8f, -0.8f, 1.3f, -1.3f, 1.9f, -1.9f, 2.6f, -2.6f}) {
        const float c = std::cos(a * side), s = std::sin(a * side);
        const glm::vec3 w(way.x * c + way.z * s, 0.0f, way.z * c - way.x * s);
        if (!open(w)) continue;
        go = w;
        found = true;
        break;
    }
    const float want = found ? std::min(pace, left / std::max(p.dt, 1e-3f)) : 0.0f;
    p.speed += (want - p.speed) * (1.0f - std::exp(-7.0f * p.dt));
    if (!found) {
        p.stuck += p.dt;
        if (p.stuck > 0.6f) p.wayClock = 0.0f; // look for another way
        return;
    }
    const glm::vec3 next = p.pos + go * p.speed * p.dt;
    float g = p.pos.y;
    if (!world.ground || (world.ground(next.x, next.z, p.pos.y, g) && std::fabs(g - p.pos.y) < route::kStep + 0.05f)) {
        const bool closer = glm::dot(go, way) > 0.3f;
        p.pos = {next.x, p.pos.y + (g - p.pos.y) * (1.0f - std::exp(-14.0f * p.dt)), next.z};
        p.stuck = closer ? std::max(0.0f, p.stuck - p.dt) : p.stuck + 0.5f * p.dt;
    }
    if (p.mood != Mood::Circle && p.hop <= 0.0f) turnTo(p, p.pos + go, 8.0f);
}

bool Crowd::harm(Person& p, float damage, const glm::vec3& from, int by, std::vector<Event>& out) {
    if (!p.alive()) return false;
    const glm::vec3 to = unit(flat(from - p.pos), facing(p.yaw));
    const bool front = glm::dot(to, facing(p.yaw)) > 0.25f;
    const bool blocked = p.guard > 0.6f && front;
    p.health -= blocked ? damage * 0.25f : damage;
    p.hurt = blocked ? 0.35f : 1.0f;
    p.hurtFrom = to;
    if (!blocked && !(p.heavy && p.swing > kBlow * 0.3f)) p.swing = -1.0f; // knocked out of its own blow, unless all its weight is in it
    p.sinceSeen = 0.0f;
    p.lastSeen = from;
    p.aware = 1.0f;
    if (by == -1 && p.decl.role != Role::Bandit) p.angry = 40.0f;
    if (p.foe == -2 || roll(p) < 0.4f) p.foe = by;
    out.push_back({Event::Kind::Hit, p.id, p.pos + glm::vec3(0.0f, 1.15f, 0.0f), -to, blocked ? 0.0f : damage});
    if (p.health <= 0.0f) {
        p.health = 0.0f;
        p.fallYaw = std::atan2(-to.x, -to.z);
        p.foe = -2;
        enter(p, Mood::Dead);
        out.push_back({Event::Kind::Died, p.id, p.pos, -to, 0.0f});
        return true;
    }
    if (!blocked) enter(p, Mood::Hurt);
    // Neighbours see it.
    for (Person& o : all) {
        if (o.id == p.id || !o.alive() || glm::length(flat(o.pos - p.pos)) > 16.0f) continue;
        const bool same = (o.decl.role == Role::Bandit) == (p.decl.role == Role::Bandit);
        if (!same) continue;
        if (o.armed()) {
            if (o.foe == -2 && !o.broken) {
                o.foe = by;
                o.lastSeen = from;
                o.sinceSeen = 0.8f;
            }
            if (by == -1 && o.decl.role != Role::Bandit) o.angry = 40.0f;
        } else if (o.mood != Mood::Flee) {
            o.lastSeen = from; // away from there, toward the guards
            enter(o, Mood::Flee);
        }
    }
    return true;
}

// Eyes and ears. Certainty grows with nearness and light, and fades.
void Crowd::sense(Person& p, const Player& player, const World& world, std::vector<Event>& out) {
    p.sinceSeen += p.dt;
    const bool bandit = p.decl.role == Role::Bandit;
    const bool minds = player.alive && (bandit || p.angry > 0.0f) && !p.broken;
    if (minds) {
        const float range = 21.0f * world.light * (player.sneaking ? 0.42f : 1.0f);
        const float d = glm::length(flat(player.pos - p.pos));
        if (sees(p, player.pos, p.foe == -1 ? std::max(range, 26.0f * world.light) : range, world)) {
            p.aware = std::min(1.0f, p.aware + p.dt * (0.30f + 3.0f * std::max(0.0f, 1.0f - d / std::max(range, 1.0f))));
            p.lastSeen = player.pos;
            p.sinceSeen = 0.0f;
        } else if (player.noise > 0.0f && d < player.noise) {
            if (p.aware < 0.35f) out.push_back({Event::Kind::Shout, p.id, p.pos + glm::vec3(0.0f, 1.6f, 0.0f), facing(p.yaw), kHeard});
            p.aware = std::max(p.aware, 0.62f);
            p.lastSeen = player.pos;
        } else {
            p.aware = std::max(0.0f, p.aware - 0.10f * p.dt);
        }
        if (p.foe == -2 && p.aware >= 1.0f) {
            p.foe = -1;
            out.push_back({Event::Kind::Shout, p.id, p.pos + glm::vec3(0.0f, 1.6f, 0.0f), facing(p.yaw), kAttack});
            enter(p, Mood::Chase);
            alarm(p, player.pos, -1, 16.0f);
        }
    } else if (p.foe == -1) {
        p.foe = -2;
        p.aware = 0.0f;
    }
    if (p.foe != -2 || p.broken) return;
    // Each other: guards and bandits know the enemy when they see one.
    float best = 19.0f * world.light;
    int found = -2;
    for (const Person& o : all) {
        if (!o.alive() || (o.decl.role == Role::Bandit) == bandit || o.broken) continue;
        const float d = glm::length(flat(o.pos - p.pos)) * (o.armed() ? 1.0f : 1.6f);
        if (d >= best || !(d < 5.0f || sees(p, o.pos, 19.0f, world))) continue;
        best = d;
        found = o.id;
    }
    if (found == -2) return;
    p.foe = found;
    p.lastSeen = place(found, player);
    p.sinceSeen = 0.0f;
    out.push_back({Event::Kind::Shout, p.id, p.pos + glm::vec3(0.0f, 1.6f, 0.0f), facing(p.yaw), kAttack});
    enter(p, Mood::Chase);
    alarm(p, p.lastSeen, found, 14.0f);
}

void Crowd::fight(Person& p, const Player& player, const World& world, std::vector<Event>& out) {
    const glm::vec3 real = place(p.foe, player);
    if (p.foe >= 0 && sees(p, real, 24.0f, world)) {
        p.lastSeen = real;
        p.sinceSeen = 0.0f;
    }
    // Follows what it saw; a moment later it only knows where that was.
    const bool sure = p.sinceSeen < 1.0f;
    const glm::vec3 at = sure ? real : p.lastSeen;
    if (sure) p.lastSeen = real;
    const float d = glm::length(flat(at - p.pos));
    p.cooldown -= p.dt;
    if (p.hop > 0.0f) { // out of the way of a blow, then straight back in
        p.hop -= p.dt;
        const glm::vec3 away = unit(flat(p.pos - at), -facing(p.yaw));
        const glm::vec3 next = p.pos + away * 4.2f * p.dt;
        const glm::vec3 knee = p.pos + glm::vec3(0.0f, 0.6f, 0.0f);
        float g = p.pos.y;
        if ((!world.clear || world.clear(knee, knee + away * 0.6f)) && (!world.ground || (world.ground(next.x, next.z, p.pos.y, g) && std::fabs(g - p.pos.y) < route::kStep))) {
            p.pos = {next.x, g, next.z};
        }
        p.speed = 2.0f;
        turnTo(p, at, 9.0f);
        if (p.hop <= 0.0f) p.cooldown = std::min(p.cooldown, 0.1f);
        return;
    }
    const float blow = p.heavy ? kBlow * 1.45f : kBlow;
    if (p.swing >= 0.0f) {
        p.speed *= std::exp(-9.0f * p.dt);
        if (p.swing < blow * kImpact) turnTo(p, at, p.heavy ? 2.6f : 5.0f);
        p.swing += p.dt;
        if (!p.struck && p.swing >= blow * kImpact) {
            p.struck = true;
            out.push_back({Event::Kind::Whoosh, p.id, p.pos + glm::vec3(0.0f, 1.2f, 0.0f), facing(p.yaw), 1.0f});
            const float now = glm::length(flat(real - p.pos));
            const glm::vec3 to = unit(flat(real - p.pos), facing(p.yaw));
            const glm::vec3 chest = p.pos + glm::vec3(0.0f, 1.1f, 0.0f);
            const bool reaches = now < kReach + 0.25f && glm::dot(to, facing(p.yaw)) > 0.55f && std::fabs(real.y - p.pos.y) < 1.6f &&
                (!world.clear || world.clear(chest, chest + to * std::max(now - 0.4f, 0.1f)));
            if (reaches) {
                const float damage = 15.0f * p.power * (p.heavy ? 1.8f : 1.0f) * (0.85f + 0.3f * roll(p));
                if (p.foe == -1) {
                    out.push_back({Event::Kind::StrikesPlayer, p.id, chest, to, damage, p.heavy});
                    p.blocked = player.blocking && !p.heavy ? p.blocked + 1 : 0;
                } else if (Person* o = find(p.foe)) {
                    harm(*o, damage, p.pos, p.id, out);
                }
            }
        }
        if (p.swing >= blow) {
            p.swing = -1.0f;
            p.heavy = false;
            p.turn = false; // somebody else's go
            p.cooldown = 0.45f + 1.2f * roll(p);
            enter(p, Mood::Circle);
        }
        return;
    }
    if (!sure) { // out of sight: to the last place, then look about there
        if (p.mood != Mood::Search) {
            enter(p, Mood::Chase);
            walk(p, at, 3.4f, world);
            if (d < 1.4f || p.stuck > 2.5f || p.clock > 14.0f) {
                enter(p, Mood::Search);
                p.goal = p.pos;
                p.wait = 1.2f;
                p.stuck = 0.0f;
            }
            return;
        }
        if (p.clock > 15.0f) {
            out.push_back({Event::Kind::Shout, p.id, p.pos + glm::vec3(0.0f, 1.6f, 0.0f), facing(p.yaw), kLost});
            p.foe = -2;
            p.aware = 0.3f;
            p.goal = p.home;
            enter(p, Mood::Home);
            return;
        }
        if (glm::length(flat(p.goal - p.pos)) < 0.7f || p.stuck > 1.0f) {
            p.speed *= std::exp(-7.0f * p.dt);
            p.yaw += std::sin(p.clock * 1.9f + static_cast<float>(p.id)) * 1.3f * p.dt;
            p.wait -= p.dt;
            if (p.wait <= 0.0f) {
                const float a = 6.2831853f * roll(p), r = 3.0f + 5.0f * roll(p);
                p.goal = p.lastSeen + glm::vec3(std::cos(a) * r, 0.0f, std::sin(a) * r);
                p.wait = 0.8f + 1.2f * roll(p);
                p.stuck = 0.0f;
            }
            return;
        }
        walk(p, p.goal, 1.9f, world);
        return;
    }
    // Sees the other's blow coming, sometimes: shield up, or a jump back.
    bool threatened = p.foe == -1 && player.striking && d < 3.0f;
    if (const Person* o = p.foe >= 0 ? find(p.foe) : nullptr) threatened = o->swing >= 0.0f && !o->struck && d < 3.0f;
    if (threatened && p.mood != Mood::Guarding && roll(p) < p.skill * p.dt * 14.0f) {
        if (p.decl.role == Role::Bandit && roll(p) < 0.45f) {
            p.hop = 0.26f;
            return;
        }
        enter(p, Mood::Guarding);
    }
    if (p.mood == Mood::Guarding) {
        turnTo(p, at, 9.0f);
        p.speed *= std::exp(-9.0f * p.dt);
        if (p.clock > 0.75f && !threatened) enter(p, Mood::Circle);
        return;
    }
    // The others on the same foe: two strike, the rest stand round and get behind.
    int company = 0, rank = 0, striking = 0;
    glm::vec3 middle(0.0f);
    for (const Person& o : all) {
        if (!o.alive() || o.foe != p.foe || (o.decl.role == Role::Bandit) != (p.decl.role == Role::Bandit)) continue;
        if (o.id != p.id && glm::length(flat(o.pos - at)) > 12.0f) continue;
        ++company;
        middle += flat(o.pos - at);
        rank += o.id < p.id ? 1 : 0;
        striking += o.turn && o.id != p.id ? 1 : 0;
    }
    if (d > 7.0f) p.turn = false;
    else if (!p.turn && p.cooldown <= 0.35f && striking < 2) p.turn = true;
    if (d > 6.0f) {
        enter(p, Mood::Chase);
        walk(p, at, d > 9.0f ? 3.7f : 3.0f, world);
        return;
    }
    if (p.turn && p.cooldown <= 0.0f && d < kReach) {
        enter(p, Mood::Strike);
        p.swing = 0.0f;
        p.struck = false;
        // Against a raised shield the slow blow, with everything behind it.
        p.heavy = p.blocked >= 2 || (p.foe == -1 && player.blocking && roll(p) < 0.25f) || roll(p) < 0.08f;
        if (p.heavy) p.blocked = 0;
        return;
    }
    enter(p, Mood::Circle);
    const glm::vec3 to = unit(flat(at - p.pos), facing(p.yaw));
    const float base = company > 1 ? std::atan2(middle.x, middle.z) : std::atan2(-to.x, -to.z);
    const float spread = company > 1 ? std::min(4.6f / static_cast<float>(company), 1.5f) : 0.0f;
    float angle = base + (static_cast<float>(rank) - 0.5f * static_cast<float>(company - 1)) * spread;
    angle += 0.35f * std::sin(now_ * 0.5f + static_cast<float>(p.id) * 2.1f); // never quite still
    const float far = p.turn ? (p.cooldown <= 0.2f ? 1.45f : 2.2f) : 3.5f;
    const glm::vec3 slot = at + glm::vec3(std::sin(angle), 0.0f, std::cos(angle)) * far;
    const glm::vec3 step = flat(slot - p.pos);
    const float off = glm::length(step);
    if (off > 0.35f) walk(p, p.pos + step / off * std::min(off, 1.2f), off > 2.5f ? 2.4f : 1.4f, world);
    else p.speed *= std::exp(-8.0f * p.dt);
    turnTo(p, at, 9.0f);
}

void Crowd::decide(Person& p, const Player& player, const World& world, std::vector<Event>& out) {
    const bool bandit = p.decl.role == Role::Bandit;
    p.angry = std::max(0.0f, p.angry - p.dt);
    if (p.mood == Mood::Hurt) {
        p.speed *= std::exp(-10.0f * p.dt);
        if (p.clock > 0.42f) enter(p, p.armed() ? Mood::Circle : Mood::Flee);
        return;
    }
    if (p.armed()) {
        if (p.foe != -2 && (!standing(p.foe, player) || glm::length(flat(place(p.foe, player) - p.pos)) > 45.0f)) {
            p.foe = -2;
            p.turn = false;
            p.aware = 0.0f;
        }
        sense(p, player, world, out);
        if (p.foe != -2) {
            // Enough is enough: badly hurt, or the last one standing.
            if (bandit && !p.broken) {
                int with = 0, fallen = 0;
                for (const Person& o : all) {
                    if (o.id == p.id || o.decl.role != Role::Bandit || glm::length(flat(o.pos - p.pos)) > 20.0f) continue;
                    ++(o.alive() ? with : fallen);
                }
                const bool hurt = p.health < 30.0f && p.courage < 0.75f;
                if (hurt || (fallen >= 2 && with == 0 && p.courage < 0.55f)) {
                    p.broken = true;
                    p.turn = false;
                    p.swing = -1.0f;
                    p.lastSeen = place(p.foe, player);
                    p.foe = -2;
                    enter(p, Mood::Flee);
                    out.push_back({Event::Kind::Shout, p.id, p.pos + glm::vec3(0.0f, 1.6f, 0.0f), facing(p.yaw), kGivesUp});
                    return;
                }
            }
            fight(p, player, world, out);
            return;
        }
        p.turn = false;
        if (p.aware > 0.30f && p.mood != Mood::Flee) { // something was there
            enter(p, Mood::Suspect);
            if (p.aware > 0.55f && glm::length(flat(p.lastSeen - p.pos)) > 2.0f && p.stuck < 2.0f) {
                walk(p, p.lastSeen, 1.4f, world);
            } else {
                p.speed *= std::exp(-7.0f * p.dt);
                turnTo(p, p.lastSeen, 3.0f);
            }
            return;
        }
        if (p.mood == Mood::Suspect) {
            p.goal = p.home;
            p.stuck = 0.0f;
            enter(p, Mood::Home);
        }
    }
    if (p.mood == Mood::Flee) {
        // To the nearest guard if there is one, else home, else simply away.
        glm::vec3 to = p.pos + unit(flat(p.pos - p.lastSeen), facing(p.yaw)) * 8.0f;
        if (!bandit) {
            float best = 45.0f;
            for (const Person& o : all) {
                if (!o.alive() || o.decl.role != Role::Guard) continue;
                const float d = glm::length(flat(o.pos - p.pos));
                if (d < best && glm::length(flat(o.pos - p.lastSeen)) > 3.0f) {
                    best = d;
                    to = o.pos;
                }
                if (d < 7.0f && o.foe == -2) {
                    out.push_back({Event::Kind::Shout, p.id, p.pos + glm::vec3(0.0f, 1.6f, 0.0f), facing(p.yaw), kAlarm});
                    for (Person& g : all) {
                        if (g.id != o.id) continue;
                        g.lastSeen = p.lastSeen;
                        g.goal = p.lastSeen;
                        g.aware = 0.9f;
                    }
                }
            }
        } else if (glm::length(flat(p.home - p.lastSeen)) > 25.0f) {
            to = p.home;
        }
        walk(p, to, 3.7f, world);
        if (p.clock > (bandit ? 11.0f : 7.0f)) {
            p.goal = p.home;
            enter(p, Mood::Home);
        }
        return;
    }
    if (p.broken && (p.health += 2.0f * p.dt) > 60.0f) p.broken = false; // licks its wounds and comes back
    if (!p.armed()) {
        const float close = glm::length(flat(player.pos - p.pos));
        if (p.mood != Mood::Home && close < 2.6f && p.angry <= 0.0f && player.alive && !p.follow) { // turns to whoever comes up
            enter(p, Mood::Talk);
            p.speed *= std::exp(-8.0f * p.dt);
            turnTo(p, player.pos, 4.0f);
            return;
        }
        if (p.mood == Mood::Talk && close > 3.4f) enter(p, Mood::Idle);
    }
    if (p.follow && player.alive) {
        const float d = glm::length(flat(player.pos - p.pos));
        if (d > 2.6f) {
            enter(p, Mood::Walk);
            walk(p, player.pos, d > 7.0f ? 3.6f : 1.8f, world);
        } else {
            enter(p, Mood::Idle);
            p.speed *= std::exp(-8.0f * p.dt);
            turnTo(p, player.pos, 3.0f);
        }
        p.wait = 2.0f;
        return;
    }
    live(p, player, world);
}

// Nothing going on: work by day, company at noon and in the evening, home at night.
void Crowd::live(Person& p, const Player& player, const World& world) {
    (void)player;
    const bool bandit = p.decl.role == Role::Bandit;
    const bool villager = p.decl.role == Role::Villager;
    const bool night = world.hour < 6.0f || world.hour >= 21.5f;
    const bool meal = (world.hour >= 12.0f && world.hour < 13.5f) || (world.hour >= 18.0f && world.hour < 21.5f);
    if (p.mood == Mood::Rest) {
        p.speed *= std::exp(-6.0f * p.dt);
        if (night) return;
        enter(p, Mood::Idle);
        p.wait = 4.0f * roll(p);
    }
    if (p.mood == Mood::Chat) {
        p.speed *= std::exp(-8.0f * p.dt);
        const Person* o = find(p.partner);
        if (o == nullptr || !o->alive() || glm::length(flat(o->pos - p.pos)) > 3.0f || p.clock > p.wait) {
            enter(p, Mood::Idle);
            p.wait = 1.0f + 3.0f * roll(p);
            return;
        }
        turnTo(p, o->pos, 4.0f);
        return;
    }
    if (p.mood != Mood::Idle && p.mood != Mood::Walk && p.mood != Mood::Home && p.mood != Mood::Work) {
        p.goal = p.home;
        p.stuck = 0.0f;
        enter(p, Mood::Home);
    }
    if (p.mood == Mood::Idle || p.mood == Mood::Work) {
        p.speed *= std::exp(-6.0f * p.dt);
        if (p.mood == Mood::Work && p.spot >= 0 && p.spot < static_cast<int>(world.spots.size())) turnTo(p, world.spots[static_cast<size_t>(p.spot)].pos, 5.0f);
        if (p.clock < p.wait || p.decl.role == Role::Steward) return;
        p.spot = -1;
        p.stuck = 0.0f;
        if (!p.decl.path.empty()) {
            p.leg = (p.leg + 1u) % p.decl.path.size();
            p.goal = {p.decl.path[p.leg].x, p.pos.y, p.decl.path[p.leg].y};
            enter(p, Mood::Walk);
            return;
        }
        if (villager && night) {
            p.goal = p.home;
            enter(p, Mood::Home);
            return;
        }
        if (villager && roll(p) < (meal ? 0.45f : 0.22f)) { // a word with a neighbour
            for (Person& o : all) {
                if (o.id == p.id || !o.alive() || o.decl.role != Role::Villager || o.follow || (o.mood != Mood::Idle && o.mood != Mood::Work)) continue;
                const float d = glm::length(flat(o.pos - p.pos));
                if (d > 18.0f || std::fabs(o.pos.y - p.pos.y) > 3.0f) continue;
                p.partner = o.id;
                p.goal = o.pos + unit(flat(p.pos - o.pos), facing(o.yaw)) * 1.15f;
                p.mood = Mood::Walk;
                p.clock = 0.0f;
                o.wait = std::max(o.wait, o.clock + 14.0f); // waits for the visitor
                return;
            }
        }
        if (villager && !world.spots.empty() && roll(p) < 0.6f) {
            float best = 1e9f;
            for (size_t i = 0; i < world.spots.size(); ++i) {
                const Spot& s = world.spots[i];
                const float d = glm::length(flat(s.pos - p.home));
                if (d > std::max(p.decl.roam * 2.5f, 22.0f) || std::fabs(s.pos.y - p.home.y) > 4.0f) continue;
                const bool wanted = meal ? s.kind == Spot::Kind::Table || s.kind == Spot::Kind::Fire : s.kind != Spot::Kind::Table;
                bool busy = false;
                for (const Person& o : all) busy = busy || (o.id != p.id && o.spot == static_cast<int>(i));
                const float score = roll(p) * 20.0f + d * 0.4f + (wanted ? 0.0f : 15.0f) + (busy ? 25.0f : 0.0f);
                if (score < best) {
                    best = score;
                    p.spot = static_cast<int>(i);
                }
            }
            if (p.spot >= 0) {
                const Spot& s = world.spots[static_cast<size_t>(p.spot)];
                p.goal = s.pos + unit(flat(p.pos - s.pos), facing(p.yaw)) * (s.radius + 0.55f);
                enter(p, Mood::Walk);
                return;
            }
        }
        const float a = 6.2831853f * roll(p), r = p.decl.roam * (bandit && night ? 2.2f : 1.0f) * std::sqrt(roll(p));
        p.goal = p.home + glm::vec3(std::cos(a) * r, 0.0f, std::sin(a) * r);
        enter(p, Mood::Walk);
        return;
    }
    const int friendId = p.partner;
    walk(p, p.goal, p.mood == Mood::Home ? 1.7f : 1.25f, world);
    if (glm::length(flat(p.goal - p.pos)) < 0.5f || p.stuck > 2.4f || p.clock > 60.0f) {
        const bool there = p.stuck <= 2.4f && p.clock <= 60.0f;
        p.wait = p.decl.path.empty() ? 4.0f + 9.0f * roll(p) : 1.0f + 3.0f * roll(p);
        p.stuck = 0.0f;
        if (p.mood == Mood::Home) {
            p.yaw = there ? p.decl.yaw : p.yaw;
            enter(p, villager && night && there ? Mood::Rest : Mood::Idle);
            return;
        }
        if (Person* o = friendId >= 0 ? find(friendId) : nullptr; o != nullptr && there && glm::length(flat(o->pos - p.pos)) < 2.2f) {
            const float words = 6.0f + 9.0f * roll(p);
            for (Person* q : {&p, o}) {
                enter(*q, Mood::Chat);
                q->wait = words;
            }
            p.partner = o->id;
            o->partner = p.id;
            return;
        }
        if (!there) p.spot = -1;
        enter(p, villager && (p.spot >= 0 || roll(p) < 0.25f) ? Mood::Work : Mood::Idle);
    }
}

std::vector<Event> Crowd::update(float dt, const Player& player, const World& world) {
    std::vector<Event> out;
    now_ += dt;
    plans_ = 2;
    if (world.routes != nullptr) world.routes->refill(350);
    for (size_t i = 0; i < all.size(); ++i) {
        Person& p = all[i];
        p.dt = std::clamp(dt, 0.0f, 0.1f);
        p.clock += p.dt;
        p.hurt = std::max(0.0f, p.hurt - p.dt * 2.6f);
        const float up = p.mood == Mood::Guarding ? 1.0f : 0.0f;
        p.guard += (up - p.guard) * (1.0f - std::exp(-16.0f * p.dt));
        if (!p.alive()) {
            p.speed = 0.0f;
            p.fall = std::min(1.0f, p.fall + p.dt / 0.85f);
            continue;
        }
        // Far away nobody is watching: they wait where they are.
        if (glm::length(flat(p.pos - player.pos)) > 90.0f && p.foe < 0) {
            p.speed = 0.0f;
            continue;
        }
        decide(p, player, world, out);
    }
    return out;
}

int Crowd::playerStrikes(const Player& player, float reach, float damage, const World& world, std::vector<Event>& out) {
    Person* best = nullptr;
    float bestD = reach;
    for (Person& p : all) {
        if (!p.alive() || std::fabs(p.pos.y - player.pos.y) > 1.8f) continue;
        const glm::vec3 d = flat(p.pos - player.pos);
        const float l = glm::length(d);
        if (l > bestD || (l > 0.5f && glm::dot(d / l, player.forward) < 0.62f)) continue;
        const glm::vec3 chest = player.pos + glm::vec3(0.0f, 1.2f, 0.0f);
        if (l > 0.7f && world.clear && !world.clear(chest, chest + d / l * (l - 0.45f))) continue;
        bestD = l;
        best = &p;
    }
    if (best == nullptr) return -1;
    const int id = best->id;
    harm(*best, damage, player.pos, -1, out);
    return id;
}

motion::Body bodyOf(const Person& p, const Player& player) {
    motion::Body b;
    b.windup = kWindup;
    b.strike = kImpact;
    b.settle = kImpact + 0.12f;
    if (p.swing >= 0.0f) b.swing = std::clamp(p.swing / (p.heavy ? kBlow * 1.45f : kBlow), 0.0f, 1.0f);
    if (p.heavy) b.windup = 0.30f; // the arm goes back early and stays there: that is the warning
    b.guard = p.guard > 0.4f;
    // Knocked back on the heels, then low and ready.
    b.knees = 0.75f * p.hurt;
    b.crouch = p.mood == Mood::Circle || p.mood == Mood::Guarding || p.mood == Mood::Strike ? 0.16f
        : p.mood == Mood::Search || p.mood == Mood::Suspect ? 0.10f : 0.0f;
    if (p.mood == Mood::Work) { // stoops to something on the ground now and then
        const float s = std::max(0.0f, std::sin(p.clock * 1.1f));
        const glm::vec3 f = facing(p.yaw);
        b.bend = s;
        b.reach = s;
        b.reachAt = p.pos + f * 0.45f + glm::vec3(0.0f, 0.35f, 0.0f);
    }
    if (p.mood == Mood::Talk || p.mood == Mood::Chat) { // the free hand speaks along
        const glm::vec3 to = p.mood == Mood::Chat ? facing(p.yaw) : unit(flat(player.pos - p.pos), facing(p.yaw));
        const float s = 0.5f + 0.5f * std::sin(p.clock * 1.7f + static_cast<float>(p.id));
        b.reach = 0.30f * s * s;
        b.reachAt = p.pos + to * 0.5f + glm::vec3(0.0f, 1.15f + 0.12f * std::sin(p.clock * 2.9f), 0.0f);
    }
    return b;
}

} // namespace people
