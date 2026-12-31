// Standalone P5-2 3D swept melee test (multi-target, line of sight, directional block).
#include "combat.h"

#include <cstdio>
#include <string>

int main() {
    std::string report;
    const bool ok = combat::meleeSelfTest(report);
    std::printf("[combat-sweep] %s\n", report.c_str());
    return ok ? 0 : 1;
}
