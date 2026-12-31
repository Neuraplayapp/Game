    // Included inside class App (main.cpp): what each step of the frame guard gives up.
    // renderSettings_ stays as the player set it; only the copy for the renderer is changed.

    FrameGuard frameGuard_;
    int guardShown_ = 0;

    RenderSettings guardedSettings(float dt) {
        const bool steady = maxFrames_ == 0 && !launcherOpen_ && !imguiMenuOpen_ && !imguiOpen_ && !imguiInventoryOpen_ &&
            !renderSettings_.photoMode && isSandboxMode() && worldEntered_;
        // A rate the player capped the game to is not a rate it fails to reach.
        const float cap = uiSettings_.frameLimit > 0 ? static_cast<float>(uiSettings_.frameLimit) : 1000.0f;
        const int step = maxFrames_ != 0 ? 0 : frameGuard_.update(dt, std::min(renderSettings_.frameGuardFps, cap), steady);
        if (step != guardShown_) {
            std::printf("[guard] step %d of %d to hold %.0f fps\n", step, FrameGuard::kSteps, static_cast<double>(renderSettings_.frameGuardFps));
            guardShown_ = step;
        }
        RenderSettings s = renderSettings_;
        if (step <= 0) return s;
        s.volumetricSteps = std::min(s.volumetricSteps, step >= 5 ? 8 : 16);
        const int finer = step >= 3 ? 2 : step >= 2 ? 1 : 0; // resolution steps
        if (finer > 0) {
            const bool dlss = (s.dlssEnabled || (!s.dlssPreset.empty() && s.dlssPreset != "off")) && dlssRuntime().ready();
            if (dlss) {
                static const char* const kLadder[] = {"dlaa", "quality", "balanced", "performance"};
                int at = 0;
                while (at < 3 && s.dlssPreset != kLadder[at]) ++at;
                if (s.dlssPreset != "ultra") s.dlssPreset = kLadder[std::min(at + finer, 3)];
            } else {
                // Relative to what is being rendered now without the guard.
                const double px = static_cast<double>(swapchainExtent_.width) * swapchainExtent_.height;
                const double budget = static_cast<double>(s.spatialPixelBudgetMp) * 1.0e6;
                float scale = s.spatialRenderScale;
                if (!(scale > 0.0f)) scale = budget > 0.0 && px > budget ? static_cast<float>(std::sqrt(budget / px)) : 1.0f;
                s.spatialRenderScale = std::max(scale * (finer == 1 ? 0.86f : 0.74f), 0.40f);
            }
        }
        if (step >= 4) s.pointLightShadows = false;
        return s;
    }
