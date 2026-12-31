#include "destruction.h"

#include <cstdio>
#include <string>

int main() {
    std::string report;
    const bool ok = destruction::selfTest(report);
    std::printf("%s\n", report.c_str());
    return ok ? 0 : 1;
}
