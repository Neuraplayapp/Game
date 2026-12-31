// Any sword, dagger, axe, mace or shield model, brought into the one frame the hands expect.
//
// Nothing has to be measured or exported in a special way: the handle, the head and the size are
// found on the mesh itself. Pure geometry, no rendering.
#pragma once

#include "scene.h"

#include <string>
#include <vector>

namespace weapon {

enum class Kind { Blade, Hafted, Shield };
Kind kindFrom(const std::string& name); // "blade", "hafted", "shield"

struct Decl {
    std::string item;                 // as in game.json
    Kind kind = Kind::Blade;
    float length = 1.05f;             // metres from end to end (a shield: its height)
    std::vector<std::string> models;  // first one that is installed is used
};

// Where the fist closes, along +Y, after frame().
constexpr float kGrip = 0.146f;

// Turns, scales and moves the vertices:
//   blade, hafted   +Y from the hand towards the point or the head, fist at kGrip,
//                   the striking edge along x
//   shield          face towards +Z, middle at the origin
// False when the mesh has no usable shape; it is then left as it was.
bool frame(std::vector<Vertex>& vertices, Kind kind, float length);

} // namespace weapon
