// Standalone self-test for the unified threaded stereo audio mixer (2026-12-25).
#include "audio_mixer.h"

#include <cstdio>
#include <string>

int main() {
    std::string report;
    const bool ok = audio_mixer::selfTest(report);
    std::printf("[audio-mix-test] %s\n", report.c_str());
    const audio_mixer::Telemetry t = audio_mixer::telemetry();
    std::printf("[audio-mix-telemetry] attempted=%d device=%d thread=%d active=%d peak=%d max=%d dropped=%llu blocks=%llu avg=%.3fms max=%.3fms\n",
        t.attempted ? 1 : 0, t.deviceOpen ? 1 : 0, t.threadRunning ? 1 : 0, t.activeVoices,
        t.peakVoices, t.maxVoices, static_cast<unsigned long long>(t.droppedVoices),
        static_cast<unsigned long long>(t.blocks), t.mixMsAvg, t.mixMsMax);
    std::printf("[audio-mix-suite] %s\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
