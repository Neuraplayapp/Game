// L13b NPC reactions unit test: breaks, smoke, noise, herd panic, yield lines
// and throttled background updates.
#include "npc_reactions.h"

#include <cstdio>
#include <string>

int main() {
    std::string report;
    const bool ok = reactions::System::selfTest(report);
    std::printf("[npc-react-unit] %s\n", report.c_str());
    std::printf("[npc-react-unit] cases=8 failures=%d -> %s\n", ok ? 0 : 1,
        ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
