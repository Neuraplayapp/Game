// Standalone self-test for synthesized foley banks (footsteps, hooves, armour,
// parry ring, whoosh, punch, shield thud, door creak, dig scrape).
#include "foley_audio.h"

#include <cstdio>
#include <string>

int main() {
    foleyAudioInit();
    std::string report;
    const bool ok = foleyAudioSelfTest(report);
    std::printf("[foley-test] %s\n", report.c_str());
    std::printf("[foley-names]");
    for (int i = 0; i < static_cast<int>(FoleyKind::Count); ++i) {
        std::printf(" %s", foleyAudioName(static_cast<FoleyKind>(i)));
    }
    std::printf("\n");
    std::printf("[foley-suite] %s\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
