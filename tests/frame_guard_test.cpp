#include "../src/frame_guard.h"

#include <cstdio>

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    std::printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) ++failures;
}
// A scene that costs this many ms at full quality; each step saves 15 %. Shown at 60 Hz.
float frame(float ms, int step) {
    for (int i = 0; i < step; ++i) ms *= 0.85f;
    return std::max(ms, 16.67f) / 1000.0f;
}
} // namespace

int main() {
    {
        FrameGuard g;
        for (float t = 0.0f; t < 60.0f;) { const float s = frame(12.0f, g.step()); g.update(s, 60.0f, true); t += s; }
        check(g.step() == 0, "a light scene keeps everything");
    }
    {
        FrameGuard g;
        float t = 0.0f;
        while (t < 15.0f) { const float s = frame(24.0f, g.step()); g.update(s, 60.0f, true); t += s; }
        check(g.step() >= 2 && g.step() <= 3, "a heavy scene gives up just enough");
        int changes = 0;
        int last = g.step();
        while (t < 315.0f) {
            const float s = frame(24.0f, g.step());
            g.update(s, 60.0f, true);
            t += s;
            changes += g.step() != last ? 1 : 0;
            last = g.step();
        }
        check(changes <= 12, "and does not keep hunting");
        t = 0.0f;
        while (t < 600.0f) { const float s = frame(12.0f, g.step()); g.update(s, 60.0f, true); t += s; }
        check(g.step() == 0, "everything comes back when there is room");
    }
    {
        FrameGuard g;
        for (int i = 0; i < 4000; ++i) g.update(i % 200 == 0 ? 0.4f : 0.0166f, 60.0f, true);
        check(g.step() == 0, "single hitches change nothing");
        for (int i = 0; i < 400; ++i) g.update(0.05f, 60.0f, false);
        check(g.step() == 0, "menus and loading do not count");
        for (int i = 0; i < 4000; ++i) g.update(0.05f, 0.0f, true);
        check(g.step() == 0, "off is off");
    }
    std::printf("%s\n", failures == 0 ? "ALL PASS" : "FAILED");
    return failures == 0 ? 0 : 1;
}
