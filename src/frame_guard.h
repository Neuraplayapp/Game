// Keeps the frame rate by giving up the least visible things first, and takes them back when
// there is room. Pure logic: the caller measures frames and applies the step.
#pragma once

#include <algorithm>

class FrameGuard {
public:
    static constexpr int kSteps = 5;

    // seconds: length of the last frame. steady: false in menus, while loading, right after a
    // spawn: those frames say nothing. Returns the step in force: 0 = as set by the player.
    int update(float seconds, float targetFps, bool steady) {
        if (targetFps <= 0.0f) {
            reset();
            return 0;
        }
        if (!steady || seconds <= 0.0f || seconds > 0.25f) { // a hitch is not a slow scene
            pause_ = std::max(pause_, 1.5f);
            return step_;
        }
        if (pause_ > 0.0f) { // let the last change settle
            pause_ -= seconds;
            slow_ = 0.0f;
            good_ = 0.0f;
            average_ = seconds;
            return step_;
        }
        const float budget = 1.0f / targetFps;
        average_ += (seconds - average_) * std::min(1.0f, seconds * 3.0f);
        if (average_ > budget * 1.12f) {
            slow_ += seconds;
            good_ = 0.0f;
        } else {
            slow_ = std::max(0.0f, slow_ - seconds);
            if (average_ < budget * 1.05f) good_ += seconds;
        }
        if (slow_ > 1.2f && step_ < kSteps) {
            if (tried_) wait_ = std::min(wait_ * 2.0f, 240.0f); // that was one too many: ask less often
            tried_ = false;
            change(+1);
        } else if (good_ > wait_ && step_ > 0) {
            change(-1);
            tried_ = true;
        } else if (tried_ && good_ > 10.0f) {
            tried_ = false; // it holds
            wait_ = 15.0f;
        }
        return step_;
    }

    void reset() { *this = FrameGuard{}; }
    int step() const { return step_; }

private:
    void change(int by) {
        step_ = std::clamp(step_ + by, 0, kSteps);
        slow_ = good_ = 0.0f;
        pause_ = 1.5f;
    }

    int step_ = 0;
    float average_ = 0.0f;
    float slow_ = 0.0f;
    float good_ = 0.0f;
    float pause_ = 3.0f;
    float wait_ = 15.0f;
    bool tried_ = false;
};
