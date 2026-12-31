// Standalone L10a test: sandboxed Lua VM, triggers, editor command bridge,
// script:line error reporting, broken-script stop and per-frame time limit.
#include "script_runtime.h"

#include <cstdio>
#include <string>

int main() {
    std::string report;
    const bool ok = script::Runtime::selfTest(report);
    std::printf("[script-test] %s -> %s\n", report.c_str(), ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
