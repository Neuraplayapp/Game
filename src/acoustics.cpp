#include "acoustics.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace acoustics {

namespace {
constexpr float kTimeEps = 1e-4f;
constexpr float kDirectDecay = 0.10f;

float distancePointToAabb(const glm::vec3& p, const Room& room) {
    const glm::vec3 lo = room.center - room.halfExtent;
    const glm::vec3 hi = room.center + room.halfExtent;
    const glm::vec3 q = glm::clamp(p, lo, hi);
    return glm::distance(p, q);
}

float reverbForRoom(const Room* room) {
    if (room == nullptr) return 0.18f;
    return room->roofBroken ? room->reverbTime * 0.25f : room->reverbTime;
}

// High-frequency transmission per surface: open holes pass highs, thick stone muffles them.
float highFrequencyTransmission(Surface surface) {
    switch (surface) {
    case Surface::Open: return 1.00f;
    case Surface::BrokenHole: return 0.95f;
    case Surface::Door: return 0.30f;
    case Surface::Window: return 0.26f;
    case Surface::Glass: return 0.18f;
    case Surface::ThinTimber: return 0.10f;
    case Surface::ThickStone: return 0.025f;
    }
    return 0.30f;
}
} // namespace

float transmission(Surface surface) {
    switch (surface) {
    case Surface::Open: return 1.00f;
    case Surface::BrokenHole: return 0.85f;
    case Surface::Door: return 0.40f;
    case Surface::Window: return 0.30f;
    case Surface::Glass: return 0.22f;
    case Surface::ThinTimber: return 0.35f;
    case Surface::ThickStone: return 0.08f;
    }
    return 0.50f;
}

const char* surfaceName(Surface surface) {
    switch (surface) {
    case Surface::Open: return "open";
    case Surface::BrokenHole: return "broken_hole";
    case Surface::Door: return "door";
    case Surface::Window: return "window";
    case Surface::ThinTimber: return "thin_timber";
    case Surface::ThickStone: return "thick_stone";
    case Surface::Glass: return "glass";
    }
    return "unknown";
}

int World::addRoom(const std::string& name, const glm::vec3& center,
                   const glm::vec3& halfExtent, float reverbTime) {
    Room room;
    room.name = name;
    room.center = center;
    room.halfExtent = glm::max(halfExtent, glm::vec3(0.1f));
    room.reverbTime = std::max(reverbTime, 0.05f);
    rooms_.push_back(room);
    ++revision_;
    return static_cast<int>(rooms_.size()) - 1;
}

int World::addPortal(int a, int b, const glm::vec3& pos, Surface surface, float area) {
    Portal portal;
    portal.a = a;
    portal.b = b;
    portal.pos = pos;
    portal.surface = surface;
    portal.area = std::max(area, 0.05f);
    portals_.push_back(portal);
    ++revision_;
    return static_cast<int>(portals_.size()) - 1;
}

int World::roomAt(const glm::vec3& p) const {
    for (size_t i = 0; i < rooms_.size(); ++i) {
        const Room& r = rooms_[i];
        const glm::vec3 lo = r.center - r.halfExtent;
        const glm::vec3 hi = r.center + r.halfExtent;
        if (p.x >= lo.x && p.x <= hi.x && p.y >= lo.y && p.y <= hi.y &&
            p.z >= lo.z && p.z <= hi.z) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

int World::breakWall(const glm::vec3& pos, float radius, Surface material) {
    (void)material;
    const float r = std::max(radius, 0.01f);
    std::vector<int> near;
    for (size_t i = 0; i < rooms_.size(); ++i) {
        if (distancePointToAabb(pos, rooms_[i]) <= r + 0.05f) {
            near.push_back(static_cast<int>(i));
        }
    }
    int changed = 0;
    // Broken roof: near or above the top of a room.
    for (int idx : near) {
        Room& room = rooms_[static_cast<size_t>(idx)];
        if (room.roofBroken) continue;
        const bool horizontalNear = std::fabs(pos.x - room.center.x) <=
                room.halfExtent.x + r &&
            std::fabs(pos.z - room.center.z) <= room.halfExtent.z + r;
        if (horizontalNear && pos.y >= room.center.y + room.halfExtent.y * 0.60f) {
            room.roofBroken = true;
            ++changed;
        }
    }
    // Opening between two nearby rooms: upgrade an existing wall portal to a
    // broken hole, or add a new portal when the wall had no opening.
    for (size_t i = 0; i < near.size(); ++i) {
        for (size_t j = i + 1; j < near.size(); ++j) {
            const int a = near[i];
            const int b = near[j];
            int existing = -1;
            for (size_t p = 0; p < portals_.size(); ++p) {
                const Portal& q = portals_[p];
                if ((q.a == a && q.b == b) || (q.a == b && q.b == a)) {
                    existing = static_cast<int>(p);
                    break;
                }
            }
            if (existing >= 0) {
                Portal& q = portals_[static_cast<size_t>(existing)];
                if (transmission(q.surface) < transmission(Surface::BrokenHole)) {
                    q.surface = Surface::BrokenHole;
                    q.pos = pos;
                    q.area = std::max(q.area, 3.14159265f * r * r);
                    ++changed;
                }
            } else {
                addPortal(a, b, pos, Surface::BrokenHole, 3.14159265f * r * r);
                ++changed;
            }
        }
    }
    // External wall hole when a single room break lies near one of its sides
    // and is not a roof break.
    if (near.size() == 1) {
        const int roomIdx = near.front();
        Room& room = rooms_[static_cast<size_t>(roomIdx)];
        const bool roofBreak = pos.y >= room.center.y + room.halfExtent.y * 0.60f;
        if (!roofBreak) {
            const float sideDist = std::min({
                std::fabs(pos.x - (room.center.x - room.halfExtent.x)),
                std::fabs(pos.x - (room.center.x + room.halfExtent.x)),
                std::fabs(pos.z - (room.center.z - room.halfExtent.z)),
                std::fabs(pos.z - (room.center.z + room.halfExtent.z))});
            const bool withinSpan =
                std::fabs(pos.x - room.center.x) <= room.halfExtent.x + r &&
                std::fabs(pos.z - room.center.z) <= room.halfExtent.z + r &&
                pos.y >= room.center.y - room.halfExtent.y &&
                pos.y <= room.center.y + room.halfExtent.y;
            if (withinSpan && sideDist <= r + 0.05f) {
                int existing = -1;
                for (size_t p = 0; p < portals_.size(); ++p) {
                    const Portal& q = portals_[p];
                    const bool connectsOutside = (q.a == roomIdx && q.b == -1) ||
                        (q.a == -1 && q.b == roomIdx);
                    if (connectsOutside) {
                        existing = static_cast<int>(p);
                        break;
                    }
                }
                if (existing >= 0) {
                    Portal& q = portals_[static_cast<size_t>(existing)];
                    if (transmission(q.surface) < transmission(Surface::BrokenHole)) {
                        q.surface = Surface::BrokenHole;
                        q.pos = pos;
                        q.area = std::max(q.area, 3.14159265f * r * r);
                        ++changed;
                    }
                } else {
                    addPortal(roomIdx, -1, pos, Surface::BrokenHole,
                        3.14159265f * r * r);
                    ++changed;
                }
            }
        }
    }
    if (changed > 0) ++revision_;
    return changed;
}

PathResult World::trace(const glm::vec3& listener, const glm::vec3& source) const {
    PathResult out;
    out.sourceRoom = roomAt(source);
    out.listenerRoom = roomAt(listener);
    out.directDistance = glm::distance(listener, source);
    const float directAtten = 1.0f / (1.0f + kDirectDecay * out.directDistance);
    const Room* listenerRoomPtr = out.listenerRoom >= 0
        ? &rooms_[static_cast<size_t>(out.listenerRoom)] : nullptr;
    out.reverbTime = reverbForRoom(listenerRoomPtr);

    if (out.sourceRoom >= 0 && out.sourceRoom == out.listenerRoom) {
        out.ok = true;
        out.sameRoom = true;
        out.roomsCrossed = 0;
        out.portalsUsed = 0;
        out.gain = directAtten * 0.92f;
        out.wet = std::clamp(0.35f * out.reverbTime / (1.0f + 0.25f * out.directDistance),
            0.0f, 1.0f);
        if (listenerRoomPtr != nullptr) {
            if (listenerRoomPtr->roofBroken) out.wet *= 0.35f;
            out.route = listenerRoomPtr->name;
        }
        return out;
    }
    if (out.sourceRoom < 0 && out.listenerRoom < 0) {
        out.ok = true;
        out.sameRoom = false;
        out.gain = directAtten;
        out.wet = std::clamp(0.05f / (1.0f + 0.10f * out.directDistance), 0.0f, 1.0f);
        out.reverbTime = 0.18f;
        out.route = "outdoor";
        return out;
    }

    const int outdoor = static_cast<int>(rooms_.size());
    const int nodeCount = outdoor + 1;
    auto nodeFor = [outdoor](int room) { return room < 0 ? outdoor : room; };
    const int start = nodeFor(out.sourceRoom);
    const int goal = nodeFor(out.listenerRoom);
    std::vector<float> best(static_cast<size_t>(nodeCount), 0.0f);
    std::vector<float> parentHf(static_cast<size_t>(nodeCount), 1.0f);
    std::vector<int> parent(static_cast<size_t>(nodeCount), -1);
    std::vector<bool> visited(static_cast<size_t>(nodeCount), false);
    best[static_cast<size_t>(start)] = 1.0f;
    for (int iter = 0; iter < nodeCount; ++iter) {
        int cur = -1;
        float curBest = 0.0f;
        for (int i = 0; i < nodeCount; ++i) {
            if (!visited[static_cast<size_t>(i)] &&
                best[static_cast<size_t>(i)] > curBest) {
                curBest = best[static_cast<size_t>(i)];
                cur = i;
            }
        }
        if (cur < 0) break;
        visited[static_cast<size_t>(cur)] = true;
        if (cur == goal) break;
        for (const Portal& p : portals_) {
            const int na = nodeFor(p.a);
            const int nb = nodeFor(p.b);
            int next = -1;
            if (na == cur) next = nb;
            else if (nb == cur) next = na;
            if (next < 0 || next == cur || visited[static_cast<size_t>(next)]) continue;
            const float areaScale = std::clamp(
                std::sqrt(std::max(p.area, 0.1f) / 2.0f), 0.25f, 1.0f);
            const float edge = transmission(p.surface) * areaScale;
            const float candidate = best[static_cast<size_t>(cur)] * edge;
            if (candidate > best[static_cast<size_t>(next)] + kTimeEps) {
                best[static_cast<size_t>(next)] = candidate;
                parent[static_cast<size_t>(next)] = cur;
                parentHf[static_cast<size_t>(next)] = highFrequencyTransmission(p.surface) * areaScale;
            }
        }
    }

    const float product = best[static_cast<size_t>(goal)];
    if (product <= 1e-5f) {
        out.ok = false;
        out.gain = 0.0f;
        out.wet = 0.0f;
        out.lowpassHz = 400.0f;
        out.route = "blocked";
        return out;
    }
    out.ok = true;
    out.portalsUsed = 0;
    std::vector<std::string> names;
    float hf = 1.0f;
    int cur = goal;
    while (cur >= 0) {
        if (cur == outdoor) names.push_back("outdoor");
        else names.push_back(rooms_[static_cast<size_t>(cur)].name);
        if (cur == start) break;
        ++out.portalsUsed;
        hf *= parentHf[static_cast<size_t>(cur)];
        cur = parent[static_cast<size_t>(cur)];
    }
    out.roomsCrossed = static_cast<int>(names.size()) - 1;
    out.lowpassHz = std::clamp(20000.0f * hf, 300.0f, 20000.0f);
    out.gain = directAtten * product;
    out.wet = std::clamp(0.35f * out.reverbTime * product /
        (1.0f + 0.25f * out.directDistance), 0.0f, 1.0f);
    if (listenerRoomPtr != nullptr && listenerRoomPtr->roofBroken) out.wet *= 0.35f;
    for (size_t i = 0; i < names.size(); ++i) {
        if (i > 0) out.route += "->";
        out.route += names[names.size() - 1 - i];
    }
    return out;
}

bool World::selfTest(std::string& report) {
    World world;
    const int hall = world.addRoom("hall", glm::vec3(0.0f, 1.5f, 0.0f),
        glm::vec3(4.0f, 1.5f, 4.0f), 0.90f);
    const int cellar = world.addRoom("cellar", glm::vec3(10.0f, 1.5f, 0.0f),
        glm::vec3(4.0f, 1.5f, 4.0f), 0.60f);
    const int thickPortal = world.addPortal(hall, cellar, glm::vec3(5.0f, 1.5f, 0.0f),
        Surface::ThickStone, 2.0f);
    const PathResult throughThick = world.trace(glm::vec3(10.0f, 1.5f, 0.0f),
        glm::vec3(0.0f, 1.5f, 0.0f));
    const bool thickOk = thickPortal >= 0 && throughThick.ok && !throughThick.sameRoom &&
        throughThick.roomsCrossed == 1 && throughThick.portalsUsed == 1 &&
        std::fabs(throughThick.reverbTime - 0.60f) < 1e-3f &&
        throughThick.gain > 0.02f && throughThick.gain < 0.08f;

    const PathResult same = world.trace(glm::vec3(0.0f, 1.5f, 0.0f),
        glm::vec3(2.0f, 1.5f, 0.0f));
    const bool sameOk = same.ok && same.sameRoom && same.gain > 0.50f &&
        same.wet > 0.10f && std::fabs(same.reverbTime - 0.90f) < 1e-3f;

    const bool materialsOk = transmission(Surface::ThickStone) <
            transmission(Surface::ThinTimber) &&
        transmission(Surface::ThinTimber) < transmission(Surface::BrokenHole) &&
        transmission(Surface::Window) > transmission(Surface::ThickStone) &&
        transmission(Surface::Open) > transmission(Surface::BrokenHole);

    const uint64_t revBefore = world.revision();
    const int breakChanges = world.breakWall(glm::vec3(5.0f, 1.5f, 0.0f), 1.2f,
        Surface::ThickStone);
    const PathResult throughHole = world.trace(glm::vec3(10.0f, 1.5f, 0.0f),
        glm::vec3(0.0f, 1.5f, 0.0f));
    const bool holeOk = breakChanges >= 1 && world.revision() > revBefore &&
        world.portals().size() == 1 &&
        world.portals()[0].surface == Surface::BrokenHole &&
        throughHole.ok && throughHole.gain > throughThick.gain * 5.0f &&
        throughHole.route == "hall->cellar";

    const int roofChanges = world.breakWall(glm::vec3(0.0f, 3.5f, 0.0f), 0.6f,
        Surface::ThickStone);
    const PathResult afterRoof = world.trace(glm::vec3(0.0f, 1.5f, 0.0f),
        glm::vec3(2.0f, 1.5f, 0.0f));
    const bool roofOk = roofChanges >= 1 && world.rooms()[0].roofBroken &&
        afterRoof.ok && afterRoof.reverbTime < 0.90f * 0.5f &&
        afterRoof.wet < same.wet * 0.6f;

    World external;
    const int room = external.addRoom("shed", glm::vec3(0.0f, 1.5f, 0.0f),
        glm::vec3(4.0f, 1.5f, 4.0f), 0.50f);
    const int wallHole = external.breakWall(glm::vec3(4.0f, 1.5f, 0.0f), 0.9f,
        Surface::ThickStone);
    const PathResult outsideIn = external.trace(glm::vec3(6.0f, 1.5f, 0.0f),
        glm::vec3(0.0f, 1.5f, 0.0f));
    const bool externalOk = room >= 0 && wallHole >= 1 &&
        external.portals().size() == 1 && outsideIn.ok && !outsideIn.sameRoom &&
        outsideIn.portalsUsed == 1 && outsideIn.gain > 0.0f;

    const bool lowpassOk = throughThick.lowpassHz > 100.0f &&
        throughThick.lowpassHz < 1500.0f && same.lowpassHz >= 19000.0f &&
        throughHole.lowpassHz > throughThick.lowpassHz * 4.0f &&
        throughHole.lowpassHz > 8000.0f;
    const bool pass = thickOk && sameOk && materialsOk && holeOk && roofOk && externalOk &&
        lowpassOk;
    char buf[512];
    std::snprintf(buf, sizeof(buf),
        "thick=%.3f same=%.3f hole=%.3f reverb=%.2f->%.2f roof=%d ratio=%.1f "
        "materials=%d external=%d -> %s",
        static_cast<double>(throughThick.gain), static_cast<double>(same.gain),
        static_cast<double>(throughHole.gain), static_cast<double>(same.reverbTime),
        static_cast<double>(afterRoof.reverbTime), roofOk ? 1 : 0,
        throughThick.gain > 1e-5f
            ? static_cast<double>(throughHole.gain / throughThick.gain) : 0.0,
        materialsOk ? 1 : 0, externalOk ? 1 : 0, pass ? "PASS" : "FAIL");
    report = buf;
    return pass;
}

} // namespace acoustics
