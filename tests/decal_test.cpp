// Standalone E21 test: manual decal textures, tile patches, frames and eviction.
#include "decal.h"

#include <cstdio>
#include <string>

int main() {
    std::string report;
    const bool ok = decal::selfTest(report);
    std::printf("[decal-pure] %s -> %s\n", report.c_str(), ok ? "PASS" : "FAIL");
    std::printf("[decal-pure] cases=5 failures=%d -> %s\n", ok ? 0 : 1, ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
