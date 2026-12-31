// E20 standalone test: rule-based foliage/rock brush generation, masks,
// deterministic seeds, road clearing and moved-road edge regrowth, locks and
// erase overrides, brush strokes and rule-layer serialization.
#include <cstdio>
#include <string>

#include "foliage.h"

int main() {
    std::string report;
    const bool ok = foliage::selfTest(report);
    std::printf("%s\n", report.c_str());
    return ok ? 0 : 1;
}
