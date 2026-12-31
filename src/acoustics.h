// Phase 5 L11a: acoustic openings and room graph. Models rooms, wall / door /
// window portals, broken-wall openings, material transmission and reverb,
// with no audio-device or renderer dependency.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <glm/glm.hpp>

namespace acoustics {

enum class Surface {
    Open,
    BrokenHole,
    Door,
    Window,
    ThinTimber,
    ThickStone,
    Glass,
};

float transmission(Surface surface);
const char* surfaceName(Surface surface);

struct Room {
    std::string name;
    glm::vec3 center{0.0f};
    glm::vec3 halfExtent{1.0f};
    float reverbTime = 0.80f;
    bool roofBroken = false;
};

struct Portal {
    int a = -1; // room index, -1 = outside
    int b = -1;
    glm::vec3 pos{0.0f};
    Surface surface = Surface::Open;
    float area = 1.0f;
};

struct PathResult {
    bool ok = false;
    bool sameRoom = false;
    int sourceRoom = -1;
    int listenerRoom = -1;
    int roomsCrossed = 0;
    int portalsUsed = 0;
    float directDistance = 0.0f;
    float gain = 0.0f;
    float wet = 0.0f;
    float reverbTime = 0.0f;
    float lowpassHz = 20000.0f; // occlusion brightness cutoff (Hz); 20000 = open/unfiltered
    std::string route;
};

class World {
public:
    int addRoom(const std::string& name, const glm::vec3& center,
                const glm::vec3& halfExtent, float reverbTime = 0.80f);
    int addPortal(int a, int b, const glm::vec3& pos, Surface surface, float area = 1.0f);

    // A wall break at `pos`: upgrades/creates openings between rooms within
    // `radius`, or marks a roof broken when the break is near the room top.
    // Returns the number of portals or roofs changed.
    int breakWall(const glm::vec3& pos, float radius,
                  Surface material = Surface::ThickStone);

    int roomAt(const glm::vec3& p) const;
    PathResult trace(const glm::vec3& listener, const glm::vec3& source) const;

    size_t roomCount() const { return rooms_.size(); }
    size_t portalCount() const { return portals_.size(); }
    const std::vector<Room>& rooms() const { return rooms_; }
    const std::vector<Portal>& portals() const { return portals_; }
    uint64_t revision() const { return revision_; }

    static bool selfTest(std::string& report);

private:
    std::vector<Room> rooms_;
    std::vector<Portal> portals_;
    uint64_t revision_ = 0;
};

} // namespace acoustics
