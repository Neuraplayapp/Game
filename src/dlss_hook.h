// Slice 5: NVIDIA Streamline / DLSS 4.5 / DLSS 5 runtime detection hook.
// The engine keeps a native TAA + built-in/NRD denoiser fallback so builds run
// unchanged when Streamline DLLs are absent. When the official SDK runtime is
// dropped into external/streamline (or STREAMLINE_SDK_DIR) this module detects
// the DLLs and resolves the exported entry points so the dispatch layer can be
// wired without rebuilding.
#pragma once

#include <string>
#include <vector>

struct DlssFeatureStatus {
    std::string name;
    std::string dllName;
    bool dllFound = false;
    bool exportsOk = false;
    std::string status;
};

class DlssHook {
public:
    DlssHook() = default;
    ~DlssHook();
    DlssHook(const DlssHook&) = delete;
    DlssHook& operator=(const DlssHook&) = delete;

    void init(const std::string& sdkDirHint);
    void shutdown();

    // True when sl.interposer.dll was located and its exported entry points
    // could be resolved. Actual DLSS dispatch additionally requires the
    // official SDK headers/plugins at build time; the renderer falls back to
    // native TAA + NRD whenever this is false.
    bool interposerReady() const { return interposerFound_ && exportsOk_; }
    bool interposerFound() const { return interposerFound_; }
    bool dlss5PluginFound() const { return dlss5Found_; }
    const std::string& resolvedDir() const { return resolvedDir_; }
    const std::vector<DlssFeatureStatus>& features() const { return features_; }

    DlssFeatureStatus feature(const std::string& name) const;
    std::string statusLine() const;
    std::string dlss5Status() const;
    void printStatusTable(const char* tag) const;

private:
    bool interposerFound_ = false;
    bool exportsOk_ = false;
    bool dlss5Found_ = false;
    std::string resolvedDir_;
    std::vector<DlssFeatureStatus> features_;
    void* interposerModule_ = nullptr;
};
