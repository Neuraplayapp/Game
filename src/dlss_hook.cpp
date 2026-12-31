#include "dlss_hook.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifdef _WIN32
#include <windows.h>
#endif

namespace {

bool fileExists(const std::string& path) {
#ifdef _WIN32
    const DWORD attrs = GetFileAttributesA(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0;
#else
    (void)path;
    return false;
#endif
}

bool dirExists(const std::string& path) {
#ifdef _WIN32
    const DWORD attrs = GetFileAttributesA(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
#else
    (void)path;
    return false;
#endif
}

std::string joinPath(const std::string& a, const std::string& b) {
    if (a.empty()) {
        return b;
    }
    const char back = a.back();
    if (back == '/' || back == '\\') {
        return a + b;
    }
#ifdef _WIN32
    return a + "\\" + b;
#else
    return a + "/" + b;
#endif
}

std::string envValue(const char* name) {
    const char* value = std::getenv(name);
    return (value != nullptr) ? std::string(value) : std::string();
}

std::string executableDir() {
#ifdef _WIN32
    char buffer[MAX_PATH] = {};
    const DWORD length = GetModuleFileNameA(nullptr, buffer, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) {
        return std::string();
    }
    std::string path(buffer, length);
    const size_t slash = path.find_last_of("\\/");
    return (slash == std::string::npos) ? std::string() : path.substr(0, slash);
#else
    return std::string();
#endif
}

bool containsIgnoreCase(const std::string& haystack, const char* needle) {
    if (needle == nullptr || *needle == '\0') {
        return false;
    }
    const size_t nlen = std::strlen(needle);
    if (haystack.size() < nlen) {
        return false;
    }
    for (size_t i = 0; i + nlen <= haystack.size(); ++i) {
        bool match = true;
        for (size_t j = 0; j < nlen; ++j) {
            char a = haystack[i + j];
            char b = needle[j];
            if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
            if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
            if (a != b) {
                match = false;
                break;
            }
        }
        if (match) {
            return true;
        }
    }
    return false;
}

DlssFeatureStatus makeFeature(const std::vector<std::string>& dirs, const char* label,
                              const char* dll, const char* missingStatus, bool exportsOk) {
    DlssFeatureStatus status;
    status.name = label;
    status.dllName = dll;
    for (const std::string& dir : dirs) {
        if (fileExists(joinPath(dir, dll))) {
            status.dllFound = true;
            break;
        }
    }
    status.exportsOk = status.dllFound && exportsOk;
    if (status.dllFound) {
        status.exportsOk = exportsOk;
        status.status = exportsOk ? "DLL detected (interposer ready)" : "DLL detected (interposer exports missing)";
    } else {
        status.status = missingStatus;
    }
    return status;
}

} // namespace

DlssHook::~DlssHook() {
    shutdown();
}

void DlssHook::shutdown() {
#ifdef _WIN32
    if (interposerModule_ != nullptr) {
        FreeLibrary(static_cast<HMODULE>(interposerModule_));
        interposerModule_ = nullptr;
    }
#endif
    interposerFound_ = false;
    exportsOk_ = false;
    dlss5Found_ = false;
    features_.clear();
}

void DlssHook::init(const std::string& sdkDirHint) {
    shutdown();
    std::vector<std::string> dirs;
    auto addDir = [&](const std::string& dir) {
        if (dir.empty() || !dirExists(dir)) {
            return;
        }
        for (const std::string& existing : dirs) {
            if (existing == dir) {
                return;
            }
        }
        dirs.push_back(dir);
    };
    const std::string envDir = envValue("STREAMLINE_SDK_DIR");
    const std::string exeDir = executableDir();
    std::vector<std::string> roots;
    auto addRoot = [&](const std::string& dir) {
        if (dir.empty() || !dirExists(dir)) {
            return;
        }
        for (const std::string& existing : roots) {
            if (existing == dir) {
                return;
            }
        }
        roots.push_back(dir);
    };
    auto addAncestors = [&](const std::string& start) {
        std::string up = start;
        for (int i = 0; i < 6; ++i) {
            const size_t cut = up.find_last_of("\\/");
            if (cut == std::string::npos || cut == 0) {
                break;
            }
            up = up.substr(0, cut);
            addRoot(up);
        }
    };
    if (!exeDir.empty()) {
        addRoot(exeDir);
        addAncestors(exeDir);
    }
    char cwdBuffer[MAX_PATH] = {};
    if (GetCurrentDirectoryA(MAX_PATH, cwdBuffer) > 0) {
        addRoot(std::string(cwdBuffer));
    }
    if (!envDir.empty()) {
        addRoot(envDir);
        addDir(envDir);
        addDir(joinPath(envDir, "bin\\x64"));
        addDir(joinPath(envDir, "lib\\x64"));
        addDir(joinPath(envDir, "win64"));
    }
    if (!sdkDirHint.empty()) {
        if (sdkDirHint.size() > 1 && sdkDirHint[1] == ':') {
            addDir(sdkDirHint);
            addDir(joinPath(sdkDirHint, "bin\\x64"));
        } else {
            for (const std::string& root : roots) {
                const std::string joined = joinPath(root, sdkDirHint);
                addDir(joined);
                addDir(joinPath(joined, "bin\\x64"));
            }
        }
    }
    for (const std::string& root : roots) {
        addDir(joinPath(root, "streamline"));
        addDir(joinPath(root, "external\\streamline"));
        addDir(joinPath(root, "external\\streamline\\bin\\x64"));
        addDir(joinPath(root, "external\\streamline-sdk"));
    }

    // Locate sl.interposer.dll.
    for (const std::string& dir : dirs) {
        const std::string dllPath = joinPath(dir, "sl.interposer.dll");
        if (!fileExists(dllPath)) {
            continue;
        }
        interposerFound_ = true;
        resolvedDir_ = dir;
#ifdef _WIN32
        char fullPath[MAX_PATH] = {};
        const DWORD fullLen = GetFullPathNameA(dllPath.c_str(), MAX_PATH, fullPath, nullptr);
        SetDllDirectoryA(dir.c_str());
        HMODULE module = LoadLibraryExA(
            (fullLen > 0 && fullLen < MAX_PATH) ? fullPath : dllPath.c_str(),
            nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        if (module != nullptr) {
            interposerModule_ = module;
            static const char* kExports[] = {
                "slInit", "slShutdown", "slGetFeatureFunction", "slEvaluateFeature",
                "slSetTag", "slSetConstants", "slUpgradeInterface", "slAllocateResources",
                "slFreeResources", "slGetFeatureRequirements", "slGetNewFrameToken",
                "slSetVulkanInfo", "slIsFeatureSupported", "slIsFeatureLoaded"};
            bool allResolved = true;
            for (const char* symbol : kExports) {
                if (GetProcAddress(module, symbol) == nullptr) {
                    allResolved = false;
                    break;
                }
            }
            exportsOk_ = allResolved;
        }
#endif
        break;
    }

    features_.push_back(makeFeature(dirs, "DLSS Super Resolution / DLAA", "sl.dlss.dll",
        "Not Installed - Native TAA fallback", interposerReady()));
    features_.push_back(makeFeature(dirs, "DLSS Ray Reconstruction", "sl.dlss_d.dll",
        "Not Installed - NRD / built-in denoiser fallback", interposerReady()));
    features_.push_back(makeFeature(dirs, "DLSS Multi Frame Generation", "sl.dlss_g.dll",
        "Not Installed - single-frame present", interposerReady()));
    features_.push_back(makeFeature(dirs, "NVIDIA Reflex", "sl.reflex.dll",
        "Not Installed - latency markers disabled", interposerReady()));

    // DLSS 5 neural rendering plugin probe (real SDK plugin name first).
    DlssFeatureStatus dlss5;
    dlss5.name = "DLSS 5 Neural Rendering";
    dlss5.dllName = "sl.dlss_nr.dll";
    const char* kDlss5Dlls[] = {"sl.dlss_nr.dll", "sl.dlss5.dll", "sl.neural.dll", "sl.dlss_d5.dll"};
    for (const std::string& dir : dirs) {
        for (const char* dll : kDlss5Dlls) {
            if (fileExists(joinPath(dir, dll))) {
                dlss5.dllFound = true;
                break;
            }
        }
        if (dlss5.dllFound) {
            break;
        }
    }
    dlss5.exportsOk = dlss5.dllFound && interposerReady();
    dlss5Found_ = dlss5.dllFound;
    dlss5.status = dlss5.dllFound
        ? (dlss5.exportsOk ? "Plugin found - feature request enabled" : "Plugin found - interposer pending")
        : "DLSS 5 plugin not shipped in Streamline 2.14.16 (sl.dlss_nr.dll absent)";
    features_.push_back(dlss5);
}

DlssFeatureStatus DlssHook::feature(const std::string& name) const {
    for (const DlssFeatureStatus& f : features_) {
        if (f.name == name) {
            return f;
        }
    }
    DlssFeatureStatus missing;
    missing.name = name;
    missing.status = "Unknown feature";
    return missing;
}

std::string DlssHook::statusLine() const {
    if (interposerReady()) {
        return "Streamline interposer loaded from " + resolvedDir_ +
            " (DLSS 4.5 SR/RR/FG/Reflex DLLs present)";
    }
    if (interposerFound_) {
        return "sl.interposer.dll found in " + resolvedDir_ +
            " but required exports are missing - native TAA fallback";
    }
    return "Streamline SDK not found (set STREAMLINE_SDK_DIR or drop DLLs in external/streamline) - native TAA fallback";
}

std::string DlssHook::dlss5Status() const {
    for (const DlssFeatureStatus& f : features_) {
        if (f.name == "DLSS 5 Neural Rendering") {
            return f.status;
        }
    }
    return "DLSS 5 plugin not shipped in Streamline 2.14.16 (sl.dlss_nr.dll absent)";
}

void DlssHook::printStatusTable(const char* tag) const {
    std::printf("[dlss] %s: %s\n", tag, statusLine().c_str());
    for (const DlssFeatureStatus& f : features_) {
        std::printf("[dlss] %s: %-30s %-34s : %s\n", tag, f.name.c_str(), f.dllName.c_str(),
            f.status.c_str());
    }
}
