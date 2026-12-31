// L12 water unit test: floating targets by density, waves, swimmer enter, dive,
// breath, drowning recovery and exit.
#include "water_body.h"

#include <cstdio>
#include <string>

int main() {
    std::string report;
    const bool ok = water::selfTest(report);
    std::printf("[water-unit] %s\n", report.c_str());
    std::printf("[water-unit] cases=5 failures=%d -> %s\n", ok ? 0 : 1, ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
