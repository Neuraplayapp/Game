// Standalone L16c flooding test: rising level, drain, fast-water damage and push.
#include "flood.h"

#include <cstdio>
#include <string>

int main() {
    std::string report;
    const bool ok = flood::selfTest(report);
    std::printf("[flood-pure] %s -> %s\n", report.c_str(), ok ? "PASS" : "FAIL");
    std::printf("[flood-pure] cases=4 failures=%d -> %s\n", ok ? 0 : 1, ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
