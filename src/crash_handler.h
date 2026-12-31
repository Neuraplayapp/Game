#pragma once
#include <cstdint>

namespace CrashHandler {

// Installs the unhandled exception filter that writes a CPU minidump and a
// GPU diagnostics text file under build/crash/.
void install();

// Records the active device identity for the GPU diagnostics dump.
void setDeviceInfo(const char* gpuName, const char* apiVersion, const char* driverName,
                   const char* driverInfo, uint32_t driverVersion);

// Records the latest frame timing state written into the GPU dump on a crash.
void setFrameState(uint64_t frame, double gpuTotalMs, double resolveMs, double giMs,
                   double denoiseMs, double volumetricMs, const char* note);

// Forces a crash after the given presented frame (0 disables). The crash still
// goes through the unhandled exception filter so the dump path is exercised.
void setForcedCrashFrame(uint64_t frame);
uint64_t forcedCrashFrame();

// Raises a structured exception with the given reason recorded in the GPU dump.
[[noreturn]] void raiseNow(const char* reason);

} // namespace CrashHandler
