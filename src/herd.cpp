#include "herd.h"

#include <algorithm>
#include <cmath>

namespace herd {

namespace {
float roll(Animal& a) {
    a.dice = a.dice * 1664525u + 1013904223u;
    return static_cast<float>(a.dice >> 8u) / 16777216.0f;
}
glm::vec3 flat(const glm::vec3& v) { return {v.x, 0.0f, v.z}; }
glm::vec3 unit(const glm::vec3& v, const glm::vec3& fallback) {
    const float l = glm::length(v);
    return l > 1e-4f ? v / l : fallback;
}
glm::vec3 facing(float yaw) { return {std::sin(yaw), 0.0f, std::cos(yaw)}; }
void turnTo(Animal& a, const glm::vec3& at, float rate) {
    const glm::vec3 d = flat(at - a.pos);
    if (glm::length(d) < 0.05f) return;
    a.yaw += std::remainder(std::atan2(d.x, d.z) - a.yaw, 6.2831853f) * (1.0f - std::exp(-rate * a.dt));
}
} // namespace

const char* moodName(Mood m) {
    static const char* const n[] = {"graze", "walk", "alert", "flee", "come", "follow", "stay", "eat", "hurt", "dead"};
    return n[static_cast<int>(m)];
}

int Herd::kindOf(const std::string& model) const {
    for (size_t k = 0; k < kinds.size(); ++k) {
        for (const std::string& part : kinds[k].models) {
            if (!part.empty() && model.find(part) != std::string::npos) return static_cast<int>(k);
        }
    }
    return -1;
}

Animal& Herd::add(int kind, const glm::vec3& at, float yaw) {
    Animal a;
    a.id = all.empty() ? 0 : all.back().id + 1;
    a.kind = kind;
    a.pos = a.home = a.goal = at;
    a.yaw = yaw;
    a.dice = 2654435761u * static_cast<uint32_t>(a.id + 3) + 101u;
    a.health = kinds[static_cast<size_t>(kind)].health;
    a.wait = 1.0f + 5.0f * roll(a);
    all.push_back(a);
    return all.back();
}

Animal* Herd::find(int id) {
    for (Animal& a : all) {
        if (a.id == id) return &a;
    }
    return nullptr;
}

void Herd::enter(Animal& a, Mood m) {
    if (a.mood == m) return;
    a.mood = m;
    a.clock = 0.0f;
    a.stuck = 0.0f;
}

bool Herd::enclosed(const glm::vec3& at, const route::Probe& probe) {
    if (!probe.clear) return false;
    int stopped = 0;
    const int rays = 16;
    for (int i = 0; i < rays; ++i) {
        const float a = 6.2831853f * static_cast<float>(i) / static_cast<float>(rays);
        const glm::vec3 d(std::cos(a), 0.0f, std::sin(a));
        // A fence has gaps between its rails: any of three heights will do.
        for (float h : {0.35f, 0.6f, 0.9f}) {
            const glm::vec3 from = at + glm::vec3(0.0f, h, 0.0f);
            if (!probe.clear(from, from + d * 13.0f)) {
                ++stopped;
                break;
            }
        }
    }
    return stopped >= rays - 2; // the gate may stand open
}

void Herd::walk(Animal& a, const glm::vec3& to, float pace, const World& world) {
    const Kind& kind = of(a);
    glm::vec3 d = flat(to - a.pos);
    float left = glm::length(d);
    if (left < 0.3f) {
        a.speed *= std::exp(-8.0f * a.dt);
        return;
    }
    a.wayClock -= a.dt;
    if (world.routes != nullptr && a.mood != Mood::Flee && left > 1.5f) {
        const bool moved = glm::length(flat(to - a.wayGoal)) > std::max(1.0f, 0.15f * left);
        if ((moved || a.wayClock <= 0.0f) && plans_ > 0) {
            --plans_;
            a.wayGoal = to;
            a.wayClock = 2.0f + roll(a);
            a.wayAt = 0;
            a.way.clear();
            if (left > 14.0f || !route::Map::straight(a.pos, to, world.probe)) world.routes->find(a.pos, to, world.probe, a.way, 2500);
        }
        while (a.wayAt < a.way.size() && glm::length(flat(a.way[a.wayAt] - a.pos)) < 0.5f) ++a.wayAt;
        if (a.wayAt < a.way.size()) {
            d = flat(a.way[a.wayAt] - a.pos);
            left = std::max(glm::length(d), 0.3f);
        }
    }
    glm::vec3 way = d / left;
    for (const Animal& o : all) {
        if (o.id == a.id || !o.alive()) continue;
        const glm::vec3 b = flat(a.pos - o.pos);
        const float l = glm::length(b), room = kind.width + of(o).width + 0.15f;
        if (l < room && l > 1e-3f) way += b / l * (room - l) * 1.5f;
    }
    way = unit(way, d / left);
    const float look = kind.width + 0.35f + pace * 0.22f;
    const auto open = [&](const glm::vec3& w) {
        if (world.probe.clear) {
            for (float h : {0.35f, 0.75f}) { // fences are for animals
                const glm::vec3 from = a.pos + glm::vec3(0.0f, h, 0.0f);
                if (!world.probe.clear(from, from + w * look)) return false;
            }
        }
        float g = a.pos.y;
        const glm::vec3 next = a.pos + w * 0.6f;
        return !world.probe.ground || (world.probe.ground(next.x, next.z, a.pos.y, g) && std::fabs(g - a.pos.y) < 0.55f);
    };
    glm::vec3 go(0.0f);
    bool found = false;
    const float side = (a.id & 1) != 0 ? 1.0f : -1.0f;
    for (float t : {0.0f, 0.4f, -0.4f, 0.8f, -0.8f, 1.3f, -1.3f, 1.9f, -1.9f, 2.6f, -2.6f, 3.1f}) {
        const float c = std::cos(t * side), s = std::sin(t * side);
        const glm::vec3 w(way.x * c + way.z * s, 0.0f, way.z * c - way.x * s);
        if (!open(w)) continue;
        go = w;
        found = true;
        break;
    }
    a.speed += ((found ? pace : 0.0f) - a.speed) * (1.0f - std::exp(-(pace > 3.0f ? 5.0f : 3.5f) * a.dt));
    if (!found) {
        a.stuck += a.dt;
        return;
    }
    // The body turns first and goes where it points.
    turnTo(a, a.pos + go, pace > 3.0f ? 7.0f : 3.0f);
    const float along = std::max(glm::dot(facing(a.yaw), go), 0.15f);
    const glm::vec3 next = a.pos + glm::normalize(facing(a.yaw) * 0.5f + go) * a.speed * along * a.dt;
    float g = a.pos.y;
    if (!world.probe.ground || (world.probe.ground(next.x, next.z, a.pos.y, g) && std::fabs(g - a.pos.y) < 0.55f)) {
        a.pos = {next.x, a.pos.y + (g - a.pos.y) * (1.0f - std::exp(-12.0f * a.dt)), next.z};
        a.stuck = std::max(0.0f, a.stuck - 0.5f * a.dt);
    } else {
        a.stuck += a.dt;
    }
}

void Herd::scare(const glm::vec3& at, float reach, std::vector<Event>& out) {
    for (Animal& a : all) {
        if (!a.alive() || a.mood == Mood::Flee || glm::length(flat(a.pos - at)) > reach * (a.tame ? 0.35f : 1.0f)) continue;
        a.fear = at;
        enter(a, Mood::Flee);
        out.push_back({Event::Kind::Startled, a.id, a.pos});
    }
}

int Herd::strike(const glm::vec3& from, const glm::vec3& forward, float reach, float damage, std::vector<Event>& out) {
    Animal* best = nullptr;
    float bestD = 1e9f;
    for (Animal& a : all) {
        if (!a.alive() || std::fabs(a.pos.y - from.y) > 1.8f) continue;
        const glm::vec3 d = flat(a.pos - from);
        const float l = glm::length(d);
        if (l > reach + of(a).width || (l > 0.5f && glm::dot(d / l, forward) < 0.6f) || l > bestD) continue;
        bestD = l;
        best = &a;
    }
    if (best == nullptr) return -1;
    const int id = best->id;
    best->health -= damage;
    best->trust = 0.0f;
    best->tame = best->follow = false;
    best->fear = from;
    if (best->health <= 0.0f) {
        best->health = 0.0f;
        enter(*best, Mood::Dead);
        out.push_back({Event::Kind::Died, id, best->pos});
    } else {
        best->mood = Mood::Hurt;
        best->clock = 0.0f;
        out.push_back({Event::Kind::Call, id, best->pos});
    }
    scare(from, 16.0f, out);
    return id;
}

Fed Herd::feed(int id, const std::string& item, int tamingLevel, float ease, std::vector<Event>& out) {
    Animal* a = find(id);
    if (a == nullptr || !a->alive()) return Fed::WrongFood;
    const Kind& kind = of(*a);
    if (std::find(kind.food.begin(), kind.food.end(), item) == kind.food.end()) return Fed::WrongFood;
    if (!a->tame && tamingLevel < kind.level) return Fed::NotYet;
    if (a->mood == Mood::Flee || a->mood == Mood::Alert) return Fed::TooWild;
    if (a->full > 0.0f) return Fed::NotHungry;
    a->full = a->tame ? 240.0f : 6.0f;
    enter(*a, Mood::Eat);
    if (!a->tame) {
        a->trust = std::min(1.0f, a->trust + ease / std::max(kind.feeds, 1.0f));
        if (a->trust >= 0.999f) {
            a->tame = true;
            a->home = a->pos;
            out.push_back({Event::Kind::Tamed, id, a->pos});
        }
    } else {
        a->gift += kind.givesEvery * 0.25f;
        a->health = std::min(kind.health, a->health + 10.0f);
    }
    return Fed::Yes;
}

std::vector<std::pair<std::string, int>> Herd::butcher(int id, float luck) {
    std::vector<std::pair<std::string, int>> out;
    Animal* a = find(id);
    if (a == nullptr || a->alive() || a->looted) return out;
    a->looted = true;
    for (const Drop& d : of(*a).loot) {
        const int n = d.least + static_cast<int>(std::floor((roll(*a) * (1.0f + luck)) * static_cast<float>(d.most - d.least + 1)));
        if (n > 0) out.emplace_back(d.item, std::min(n, d.most + static_cast<int>(luck * 2.0f)));
    }
    return out;
}

std::vector<Event> Herd::update(float dt, const Visitor& player, const std::vector<glm::vec3>& others, const World& world) {
    std::vector<Event> out;
    plans_ = 1;
    if (!all.empty()) { // one of them looks round for its fence
        Animal& a = all[static_cast<size_t>(++look_) % all.size()];
        if (a.alive() && (a.tame || a.trust > 0.0f) && (look_ & 15) == 0) a.penned = enclosed(a.pos, world.probe);
    }
    for (Animal& a : all) {
        a.dt = std::clamp(dt, 0.0f, 0.1f);
        a.clock += a.dt;
        if (!a.alive()) {
            a.speed = 0.0f;
            a.fall = std::min(1.0f, a.fall + a.dt / 0.7f);
            continue;
        }
        const Kind& kind = of(a);
        a.full = std::max(0.0f, a.full - dt);
        if (a.tame && !kind.gives.empty() && a.ready < 3) {
            a.gift += dt * (a.penned ? 1.5f : 1.0f);
            if (a.gift >= kind.givesEvery) {
                a.gift = 0.0f;
                ++a.ready;
                out.push_back({Event::Kind::Gave, a.id, a.pos});
            }
        }
        const float d = glm::length(flat(player.pos - a.pos));
        if (d > 85.0f && !a.follow) {
            a.speed = 0.0f;
            continue;
        }
        const bool tempted = !player.holds.empty() && a.full <= 0.0f &&
            std::find(kind.food.begin(), kind.food.end(), player.holds) != kind.food.end();
        if (a.mood == Mood::Hurt) {
            a.speed *= std::exp(-10.0f * a.dt);
            if (a.clock > 0.25f) enter(a, Mood::Flee);
            continue;
        }
        if (a.mood == Mood::Flee) {
            const glm::vec3 away = unit(flat(a.pos - a.fear), facing(a.yaw));
            const float swerve = 0.5f * std::sin(a.clock * 1.7f + static_cast<float>(a.id));
            const glm::vec3 way(away.x + away.z * swerve, 0.0f, away.z - away.x * swerve);
            walk(a, a.pos + way * 8.0f, kind.run, world);
            if (a.clock > 4.0f + 0.3f * static_cast<float>(a.id % 5) && glm::length(flat(a.pos - a.fear)) > kind.shy * 1.3f) {
                enter(a, Mood::Alert);
                a.wait = 3.0f + 3.0f * roll(a);
            }
            if (a.clock > 9.0f) enter(a, Mood::Alert);
            continue;
        }
        // How close is too close: running scares, sneaking and the right food do not.
        if (!a.tame) {
            float bubble = kind.shy * (player.sneaking ? 0.35f : player.speed > 3.0f ? 1.35f : player.speed > 0.4f ? 0.85f : 0.55f);
            bubble *= (1.0f - 0.75f * a.trust) / std::max(player.calm, 0.5f);
            if ((tempted || a.full > 0.0f) && player.speed < 3.0f) bubble *= 0.18f; // or has just eaten from it
            if (d < bubble) {
                a.fear = player.pos;
                enter(a, Mood::Flee);
                out.push_back({Event::Kind::Startled, a.id, a.pos});
                for (Animal& o : all) { // one runs, all run
                    if (o.id == a.id || !o.alive() || o.tame || o.kind != a.kind || o.mood == Mood::Flee || glm::length(flat(o.pos - a.pos)) > 12.0f) continue;
                    o.fear = player.pos;
                    enter(o, Mood::Flee);
                }
                continue;
            }
            for (const glm::vec3& q : others) {
                if (glm::length(flat(q - a.pos)) > kind.shy * 0.45f) continue;
                a.fear = q;
                enter(a, Mood::Flee);
                break;
            }
            if (a.mood == Mood::Flee) continue;
            if (d < bubble * 1.6f && !tempted && a.full <= 0.0f) {
                enter(a, Mood::Alert);
                a.wait = 2.0f;
                turnTo(a, player.pos, 5.0f);
                a.speed *= std::exp(-6.0f * a.dt);
                continue;
            }
        }
        if (a.mood == Mood::Eat) {
            a.speed *= std::exp(-7.0f * a.dt);
            if (a.clock > 2.6f) enter(a, Mood::Graze);
            continue;
        }
        if (tempted && d < 9.0f) { // comes for what is in the hand
            enter(a, Mood::Come);
            if (d > kind.width + 1.0f) walk(a, player.pos, kind.walk * (a.tame ? 1.6f : 0.9f), world);
            else a.speed *= std::exp(-8.0f * a.dt);
            turnTo(a, player.pos, 3.0f);
            continue;
        }
        if (a.tame && a.follow) {
            enter(a, Mood::Follow);
            const float near = kind.width + 1.7f;
            if (d > near) walk(a, player.pos, d > 6.0f ? std::min(kind.run, 5.0f) : kind.walk * 1.5f, world);
            else a.speed *= std::exp(-7.0f * a.dt);
            a.home = a.pos;
            continue;
        }
        if (a.mood == Mood::Alert || a.mood == Mood::Come || a.mood == Mood::Follow) {
            a.speed *= std::exp(-6.0f * a.dt);
            if (a.clock > a.wait) enter(a, Mood::Graze);
            continue;
        }
        if (a.mood == Mood::Graze) {
            a.speed *= std::exp(-5.0f * a.dt);
            if (a.clock < a.wait) continue;
            const float t = 6.2831853f * roll(a), r = (a.tame ? 4.5f : 9.0f) * std::sqrt(roll(a));
            glm::vec3 centre = a.home;
            for (const Animal& o : all) { // stays with its own
                if (!a.tame && o.id < a.id && o.kind == a.kind && o.alive() && glm::length(flat(o.pos - a.pos)) < 30.0f) {
                    centre = o.pos;
                    break;
                }
            }
            a.goal = centre + glm::vec3(std::cos(t) * r, 0.0f, std::sin(t) * r);
            enter(a, Mood::Walk);
            continue;
        }
        enter(a, Mood::Walk);
        walk(a, a.goal, kind.walk, world);
        if (glm::length(flat(a.goal - a.pos)) < 0.7f || a.stuck > 1.5f || a.clock > 25.0f) {
            a.wait = 4.0f + 9.0f * roll(a);
            enter(a, Mood::Graze);
        }
    }
    return out;
}

} // namespace herd
