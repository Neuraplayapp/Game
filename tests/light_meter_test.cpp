// E22 standalone test: calibrated photographic light meter (EV100 / lux /
// luminance conversions, engine light scale, inverse square, cosine falloff,
// spot cone smoothstep, room lighting grid check and its failure clauses).
#include <cstdio>
#include <string>

#include "light_meter.h"

int main() {
    std::string report;
    const bool ok = light_meter::selfTest(report);
    std::printf("%s\n", report.c_str());
    return ok ? 0 : 1;
}
