// Standalone self-test for acoustic occlusion filtering (2026-12-25):
// a thick wall must muffle highs (low cut-off), a broken hole must pass them.
#include "acoustics.h"

#include <cstdio>
#include <string>

int main() {
    acoustics::World world;
    const int hall = world.addRoom("hall", glm::vec3(0.0f, 1.5f, 0.0f),
        glm::vec3(4.0f, 1.5f, 4.0f), 0.90f);
    const int court = world.addRoom("court", glm::vec3(10.0f, 1.5f, 0.0f),
        glm::vec3(4.0f, 1.5f, 4.0f), 0.40f);
    world.addPortal(hall, court, glm::vec3(5.0f, 1.5f, 0.0f),
        acoustics::Surface::ThickStone, 2.0f);
    const glm::vec3 src(0.0f, 1.5f, 0.0f);
    const glm::vec3 lis(10.0f, 1.5f, 0.0f);
    const acoustics::PathResult thick = world.trace(src, lis);
    const acoustics::PathResult sameRoom = world.trace(src, glm::vec3(2.0f, 1.5f, 0.0f));
    const int changes = world.breakWall(glm::vec3(5.0f, 1.5f, 0.0f), 1.2f,
        acoustics::Surface::ThickStone);
    const acoustics::PathResult hole = world.trace(src, lis);

    const bool thickOk = thick.ok && thick.lowpassHz > 100.0f && thick.lowpassHz < 1500.0f;
    const bool sameOk = sameRoom.ok && sameRoom.lowpassHz > 19000.0f;
    const bool holeOk = changes >= 1 && hole.ok && hole.lowpassHz > 8000.0f &&
        hole.lowpassHz > thick.lowpassHz * 4.0f;
    const bool gainOk = hole.gain > thick.gain * 5.0f;
    const bool pass = thickOk && sameOk && holeOk && gainOk;

    std::string report;
    char buf[256];
    std::snprintf(buf, sizeof(buf),
        "thick_cut=%.0fHz hole_cut=%.0fHz same_cut=%.0fHz gain=%.3f->%.3f ratio=%.1f -> %s",
        static_cast<double>(thick.lowpassHz), static_cast<double>(hole.lowpassHz),
        static_cast<double>(sameRoom.lowpassHz), static_cast<double>(thick.gain),
        static_cast<double>(hole.gain),
        static_cast<double>(thick.gain > 1e-5f ? hole.gain / thick.gain : 0.0),
        pass ? "PASS" : "FAIL");
    report = buf;
    std::printf("[acoustics-lowpass] %s\n", report.c_str());
    return pass ? 0 : 1;
}
