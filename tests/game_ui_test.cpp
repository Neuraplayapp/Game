// Standalone L10b game interface test: strings EN/SV, prompts, conflicts, settings.
#include "game_ui.h"

#include <cstdio>
#include <string>

int main() {
    std::string report;
    const bool ok = game_ui::selfTest(report);
    std::printf("[game-ui-pure] %s -> %s\n", report.c_str(), ok ? "PASS" : "FAIL");
    std::printf("[game-ui-pure] cases=5 failures=%d -> %s\n", ok ? 0 : 1, ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
