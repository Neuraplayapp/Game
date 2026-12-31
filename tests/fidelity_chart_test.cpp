// Standalone E22 fidelity test: reference props, frame sampling, checklist.
#include "fidelity_chart.h"

#include <cstdio>
#include <string>

int main() {
    std::string report;
    const bool ok = fidelity_chart::selfTest(report);
    std::printf("[fidelity-chart-pure] %s -> %s\n", report.c_str(), ok ? "PASS" : "FAIL");
    std::printf("[fidelity-chart-pure] cases=6 failures=%d -> %s\n", ok ? 0 : 1,
        ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
