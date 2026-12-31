// The way round houses, wells and fences for anybody who walks: A* over what is really there.
//
// Nothing is baked. A cell is looked at the first time somebody wants to cross it (floor, room
// for a body) and remembered; breaking a wall forgets the cells around it, and the next person
// goes through the hole. Works on terrain, floors and stairs alike, since a cell knows its height.
#pragma once

#include <glm/glm.hpp>

#include <cstdint>
#include <functional>
#include <unordered_map>
#include <vector>

namespace route {

struct Probe {
    // Floor at x/z near height y; false = nowhere to stand.
    std::function<bool(float x, float z, float y, float& ground)> ground;
    // Free way from a to b at body height.
    std::function<bool(const glm::vec3& a, const glm::vec3& b)> clear;
};

constexpr float kCell = 0.5f;
constexpr float kStep = 0.45f; // higher than this is climbing: a bench, a table, a wall

class Map {
public:
    void clear() { cells_.clear(); }
    void forget(const glm::vec3& at, float radius);
    // Cells that may be looked at for the first time until the next refill(): keeps a frame short.
    void refill(int looks) { looks_ = looks; }
    // Way points from a to b, without the start. False: no way (or not yet, when looks ran out);
    // the points then lead to the nearest place that was reached.
    bool find(const glm::vec3& a, const glm::vec3& b, const Probe& probe, std::vector<glm::vec3>& out, int maxCells = 5000);
    // Straight line without a step up, a hole or a wall.
    static bool straight(const glm::vec3& a, const glm::vec3& b, const Probe& probe);
    size_t known() const { return cells_.size(); }
    bool ranOut() const { return looks_ <= 0; }

private:
    struct Cell {
        float y = 0.0f;
        bool open = false;
        bool tight = false; // something within an arm's length: passable, not preferred
    };
    static uint64_t key(int x, int z, float y);
    const Cell* look(int x, int z, float y, const Probe& probe);
    std::unordered_map<uint64_t, Cell> cells_;
    int looks_ = 600;
};

} // namespace route
