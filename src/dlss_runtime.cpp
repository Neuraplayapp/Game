#ifdef _WIN32
#ifndef VK_USE_PLATFORM_WIN32_KHR
#define VK_USE_PLATFORM_WIN32_KHR
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

#include "dlss_runtime.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#include <vulkan/vulkan.h>
#include <sl.h>
#include <sl_consts.h>
#include <sl_helpers.h>
#include <sl_helpers_vk.h>
#include <sl_dlss.h>
#include <sl_dlss_d.h>
#include <sl_dlss_g.h>
#include <sl_reflex.h>
#include <sl_pcl.h>

namespace {

void slLogCallback(sl::LogType type, const char* msg) {
    if (msg == nullptr) {
        return;
    }
    if (type == sl::LogType::eError) {
        std::printf("[dlss][sl][error] %s\n", msg);
    } else if (type == sl::LogType::eWarn) {
        std::printf("[dlss][sl][warn] %s\n", msg);
    } else if (std::getenv("VK_TRIANGLE_SL_LOG") != nullptr) {
        std::printf("[dlss][sl] %s\n", msg);
    }
}

const char* dlssgStatusText(uint32_t status) {
    using sl::DLSSGStatus;
    if (status == 0u) {
        return "ok";
    }
    static thread_local char buffer[160];
    buffer[0] = '\0';
    auto add = [&](const char* name) {
        const size_t used = std::strlen(buffer);
        if (used != 0 && used + 1 < sizeof(buffer)) {
            std::strncat(buffer, "|", sizeof(buffer) - used - 1);
        }
        const size_t now = std::strlen(buffer);
        if (now + 1 < sizeof(buffer)) {
            std::strncat(buffer, name, sizeof(buffer) - now - 1);
        }
    };
    if (status & static_cast<uint32_t>(DLSSGStatus::eFailResolutionTooLow)) add("resolution-too-low");
    if (status & static_cast<uint32_t>(DLSSGStatus::eFailReflexNotDetectedAtRuntime)) add("reflex-not-detected");
    if (status & static_cast<uint32_t>(DLSSGStatus::eFailHDRFormatNotSupported)) add("hdr-format-not-supported");
    if (status & static_cast<uint32_t>(DLSSGStatus::eFailCommonConstantsInvalid)) add("common-constants-invalid");
    if (status & static_cast<uint32_t>(DLSSGStatus::eFailGetCurrentBackBufferIndexNotCalled)) add("backbuffer-index-not-called");
    if (buffer[0] == '\0') add("unknown-status");
    return buffer;
}

void slDlssgApiErrorCallback(const sl::APIError& error) {
    // Runs on the presenting thread inside the Streamline hook: log and return.
    std::printf("[dlssg] Vulkan present/acquire API error: %d\n", static_cast<int>(error.vkRes));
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

std::string findStreamlineDir(const std::string& hint) {
    namespace fs = std::filesystem;
    std::vector<fs::path> candidates;
    auto addTree = [&](const fs::path& base) {
        if (base.empty()) {
            return;
        }
        candidates.push_back(base);
        candidates.push_back(base / "streamline");
        candidates.push_back(base / "bin" / "x64");
        candidates.push_back(base / "streamline" / "bin" / "x64");
        candidates.push_back(base / "bin");
        candidates.push_back(base / "lib" / "x64");
        candidates.push_back(base / "win64");
    };
    const char* env = std::getenv("STREAMLINE_SDK_DIR");
    if (env != nullptr && *env != '\0') {
        addTree(fs::path(env));
    }
    // Anchor relative hints and the repository layout to the executable dir and
    // its ancestors so launching from Explorer / IDE / any working directory
    // always finds the bundled Streamline DLLs.
    std::vector<fs::path> roots;
    const std::string exeDir = executableDir();
    if (!exeDir.empty()) {
        roots.push_back(fs::path(exeDir));
    }
    {
        std::error_code cwdEc;
        const fs::path cwd = fs::current_path(cwdEc);
        if (!cwdEc && !cwd.empty()) {
            roots.push_back(cwd);
        }
    }
    if (!exeDir.empty()) {
        fs::path up(exeDir);
        for (int i = 0; i < 6 && up.has_parent_path(); ++i) {
            const fs::path parent = up.parent_path();
            if (parent == up) {
                break;
            }
            up = parent;
            roots.push_back(up);
        }
    }
    if (!hint.empty()) {
        const fs::path hintPath(hint);
        if (hintPath.is_absolute()) {
            addTree(hintPath);
        } else {
            for (const fs::path& root : roots) {
                addTree(root / hintPath);
            }
        }
    }
    for (const fs::path& root : roots) {
        addTree(root / "streamline");
        addTree(root / "external" / "streamline");
        addTree(root / "external" / "streamline" / "bin" / "x64");
        addTree(root / "external" / "streamline-sdk");
    }
    for (const fs::path& dir : candidates) {
        std::error_code ec;
        if (fs::exists(dir / "sl.interposer.dll", ec)) {
            std::error_code absEc;
            fs::path abs = fs::absolute(dir, absEc);
            return (absEc ? dir : abs).lexically_normal().string();
        }
    }
    return std::string();
}

sl::DLSSMode dlssModeForPreset(const std::string& preset) {
    if (preset == "quality") {
        return sl::DLSSMode::eMaxQuality;
    }
    if (preset == "balanced") {
        return sl::DLSSMode::eBalanced;
    }
    if (preset == "performance") {
        return sl::DLSSMode::eMaxPerformance;
    }
    if (preset == "ultra") {
        return sl::DLSSMode::eUltraPerformance;
    }
    return sl::DLSSMode::eDLAA;
}

float fallbackRenderScale(const std::string& preset) {
    if (preset == "quality") {
        return 0.67f;
    }
    if (preset == "balanced") {
        return 0.58f;
    }
    if (preset == "performance") {
        return 0.50f;
    }
    if (preset == "ultra") {
        return 0.33f;
    }
    return 1.0f;
}

void appendUnique(std::vector<std::string>& list, const std::string& value) {
    if (value.empty()) {
        return;
    }
    if (std::find(list.begin(), list.end(), value) == list.end()) {
        list.push_back(value);
    }
}

sl::float4x4 toSlMatrix(const glm::mat4& m) {
    // glm is column-major (m[col][row]); Streamline matrices are row-major.
    sl::float4x4 out{};
    for (int row = 0; row < 4; ++row) {
        out.row[row] = sl::float4(m[0][row], m[1][row], m[2][row], m[3][row]);
    }
    return out;
}

sl::float4x4 identitySl() {
    sl::float4x4 out{};
    for (int i = 0; i < 4; ++i) {
        out.row[i] = sl::float4(i == 0 ? 1.0f : 0.0f, i == 1 ? 1.0f : 0.0f,
            i == 2 ? 1.0f : 0.0f, i == 3 ? 1.0f : 0.0f);
    }
    return out;
}

bool setupStreamlineConstants(const DlssCameraParams& camera, const sl::FrameToken& token,
    const sl::ViewportHandle& viewport, void* setConstantsFn, sl::Result& outResult) {
    if (setConstantsFn == nullptr) {
        return false;
    }
    glm::mat4 view(1.0f);
    glm::mat4 prevView(1.0f);
    glm::mat4 proj(1.0f);
    glm::mat4 prevProj(1.0f);
    std::memcpy(&view, camera.view, sizeof(view));
    std::memcpy(&prevView, camera.prevView, sizeof(prevView));
    std::memcpy(&proj, camera.proj, sizeof(proj));
    std::memcpy(&prevProj, camera.prevProj, sizeof(prevProj));
    const glm::mat4 viewProj = proj * view;
    const glm::mat4 prevViewProj = prevProj * prevView;
    const glm::mat4 invViewProj = glm::inverse(viewProj);
    const glm::mat4 clipToPrevClip = invViewProj * prevViewProj;
    const glm::mat4 prevClipToClip = glm::inverse(clipToPrevClip);

    sl::Constants c{};
    c.cameraViewToClip = toSlMatrix(viewProj);
    c.clipToCameraView = toSlMatrix(invViewProj);
    c.clipToLensClip = identitySl();
    c.clipToPrevClip = toSlMatrix(clipToPrevClip);
    c.prevClipToClip = toSlMatrix(prevClipToClip);
    c.jitterOffset = sl::float2(camera.jitterX, camera.jitterY);
    // Engine motion vectors are UV-space deltas (prevUV - currUV); a UV
    // unit equals the render width/height in pixels, so scale = 1.
    c.mvecScale = sl::float2(1.0f, 1.0f);
    c.cameraPinholeOffset = sl::float2(0.0f, 0.0f);
    c.cameraPos = sl::float3(camera.cameraPos[0], camera.cameraPos[1], camera.cameraPos[2]);
    c.cameraUp = sl::float3(camera.cameraUp[0], camera.cameraUp[1], camera.cameraUp[2]);
    c.cameraRight = sl::float3(camera.cameraRight[0], camera.cameraRight[1], camera.cameraRight[2]);
    c.cameraFwd = sl::float3(camera.cameraForward[0], camera.cameraForward[1], camera.cameraForward[2]);
    c.cameraNear = camera.nearZ;
    c.cameraFar = camera.farZ;
    c.cameraFOV = camera.fovY;
    c.cameraAspectRatio = camera.aspect;
    c.depthInverted = sl::Boolean::eFalse;
    c.cameraMotionIncluded = sl::Boolean::eTrue;
    c.motionVectors3D = sl::Boolean::eFalse;
    c.reset = camera.reset ? sl::Boolean::eTrue : sl::Boolean::eFalse;
    c.orthographicProjection = sl::Boolean::eFalse;
    c.motionVectorsDilated = sl::Boolean::eFalse;
    c.motionVectorsJittered = sl::Boolean::eFalse;
    using PFnSetConstants = sl::Result(const sl::Constants&, const sl::FrameToken&, const sl::ViewportHandle&);
    auto constFn = reinterpret_cast<PFnSetConstants*>(setConstantsFn);
    outResult = constFn(c, token, viewport);
    return true;
}

} // namespace

DlssRuntime& dlssRuntime() {
    static DlssRuntime instance;
    return instance;
}

void DlssRuntime::setStatus(const std::string& text) {
    status_ = text;
}

bool DlssRuntime::preInit(const std::string& sdkDirHint) {
    if (slInitialized_) {
        return true;
    }
#ifdef _WIN32
    if (std::getenv("VK_TRIANGLE_DISABLE_STREAMLINE") != nullptr) {
        setStatus("Streamline disabled by fault injection (VK_TRIANGLE_DISABLE_STREAMLINE=1) - native TAA fallback");
        std::printf("[dlss] fault injection: Streamline disabled, native TAA fallback\n");
        return false;
    }
    if (interposerModule_ == nullptr) {
        const std::string dir = findStreamlineDir(sdkDirHint);
        if (dir.empty()) {
            setStatus("Streamline SDK not found - using native TAA fallback");
            return false;
        }
        resolvedDir_ = dir;
        // Make sl.common.dll / sl.dlss.dll / nvngx_dlss.dll resolvable.
        SetDllDirectoryA(dir.c_str());
        const std::string dllPath = (std::filesystem::path(dir) / "sl.interposer.dll").string();
        HMODULE mod = LoadLibraryExA(dllPath.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        if (mod == nullptr) {
            const std::string dllSub = (std::filesystem::path(dir) / "streamline" / "sl.interposer.dll").string();
            mod = LoadLibraryExA(dllSub.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        }
        if (mod == nullptr) {
            setStatus("sl.interposer.dll failed to load from " + dir + " (err " +
                std::to_string(static_cast<unsigned long>(GetLastError())) + ") - native TAA fallback");
            return false;
        }
        interposerModule_ = mod;
        auto resolve = [&](const char* name) -> void* {
            return reinterpret_cast<void*>(GetProcAddress(mod, name));
        };
        fnInit_ = resolve("slInit");
        fnShutdown_ = resolve("slShutdown");
        fnSetVulkanInfo_ = resolve("slSetVulkanInfo");
        fnGetFeatureRequirements_ = resolve("slGetFeatureRequirements");
        fnGetFeatureFunction_ = resolve("slGetFeatureFunction");
        fnGetFeatureVersion_ = resolve("slGetFeatureVersion");
        fnIsFeatureSupported_ = resolve("slIsFeatureSupported");
        fnIsFeatureLoaded_ = resolve("slIsFeatureLoaded");
        fnGetNewFrameToken_ = resolve("slGetNewFrameToken");
        fnSetConstants_ = resolve("slSetConstants");
        fnEvaluateFeature_ = resolve("slEvaluateFeature");
        fnFreeResources_ = resolve("slFreeResources");
        fnSetTagForFrame_ = resolve("slSetTagForFrame");
        slInstanceProcAddr_ = resolve("vkGetInstanceProcAddr");
        slDeviceProcAddr_ = resolve("vkGetDeviceProcAddr");
        const char* required[] = {
            "slInit", "slShutdown", "slSetVulkanInfo", "slGetFeatureRequirements",
            "slGetFeatureFunction", "slGetNewFrameToken", "slSetConstants", "slEvaluateFeature",
            "slIsFeatureSupported", "slIsFeatureLoaded"};
        for (const char* name : required) {
            if (resolve(name) == nullptr) {
                setStatus(std::string("sl.interposer.dll missing export ") + name + " - native TAA fallback");
                FreeLibrary(mod);
                interposerModule_ = nullptr;
                return false;
            }
        }
    }

    std::wstring wideDir(resolvedDir_.begin(), resolvedDir_.end());
    const wchar_t* pluginPaths[1] = {wideDir.c_str()};
    {
        std::error_code nrEc;
        dlssNrPluginPresent_ = std::filesystem::exists(
            std::filesystem::path(resolvedDir_) / "sl.dlss_nr.dll", nrEc);
        dlssRrPluginPresent_ = std::filesystem::exists(
            std::filesystem::path(resolvedDir_) / "sl.dlss_d.dll", nrEc);
        dlssgPluginPresent_ = std::filesystem::exists(
            std::filesystem::path(resolvedDir_) / "sl.dlss_g.dll", nrEc);
        reflexPluginPresent_ = std::filesystem::exists(
            std::filesystem::path(resolvedDir_) / "sl.reflex.dll", nrEc);
        pclPluginPresent_ = std::filesystem::exists(
            std::filesystem::path(resolvedDir_) / "sl.pcl.dll", nrEc);
        if (std::getenv("VK_TRIANGLE_DISABLE_RR") != nullptr) {
            dlssRrPluginPresent_ = false;
            std::printf("[dlss] fault injection: Ray Reconstruction disabled (VK_TRIANGLE_DISABLE_RR=1), expecting NRD + DLSS SR fallback\n");
        }
        // DLSS-G requires a UNORM swapchain; the presenter renders into an SRGB
        // final image and byte-copies into the UNORM back buffer (src/main.cpp).
    }
    sl::Feature features[5] = {sl::kFeatureDLSS, sl::kFeatureDLSS_RR, sl::kFeatureDLSS_NR,
        sl::kFeatureDLSS_G, sl::kFeatureReflex};
    uint32_t featureCount = 1u;
    if (dlssRrPluginPresent_) {
        features[featureCount++] = sl::kFeatureDLSS_RR;
    }
    if (dlssNrPluginPresent_) {
        features[featureCount++] = sl::kFeatureDLSS_NR;
    }
    if (dlssgPluginPresent_) {
        features[featureCount++] = sl::kFeatureDLSS_G;
    }
    if (reflexPluginPresent_) {
        features[featureCount++] = sl::kFeatureReflex;
    }
    sl::Preferences pref{};
    pref.showConsole = false;
    pref.logLevel = (std::getenv("VK_TRIANGLE_SL_LOG") != nullptr)
        ? sl::LogLevel::eVerbose : sl::LogLevel::eDefault;
    pref.pathsToPlugins = pluginPaths;
    pref.numPathsToPlugins = 1;
    pref.pathToLogsAndData = nullptr;
    pref.logMessageCallback = &slLogCallback;
    pref.flags = sl::PreferenceFlags::eUseManualHooking |
        sl::PreferenceFlags::eUseFrameBasedResourceTagging;
    pref.featuresToLoad = features;
    pref.numFeaturesToLoad = featureCount;
    pref.engine = sl::EngineType::eCustom;
    pref.engineVersion = "vk_triangle 1.0";
    // NGX initializes through the project id path when both engine version and
    // project id are set (no NVIDIA-issued applicationId needed for DLSS).
    pref.projectId = "a0f57b54-1daf-4934-90ae-c4035c19df04";
    pref.renderAPI = sl::RenderAPI::eVulkan;

    using PFnInit = sl::Result(const sl::Preferences&, uint64_t);
    auto initFn = reinterpret_cast<PFnInit*>(fnInit_);
    sl::Result res = initFn(pref, sl::kSDKVersion);
    if (res != sl::Result::eOk && featureCount > 1u) {
        // Retry with the base feature only so DLSS SR still works if an optional
        // plugin (RR / NR) refuses to initialize on this driver.
        pref.featuresToLoad = features;
        pref.numFeaturesToLoad = 1u;
        res = initFn(pref, sl::kSDKVersion);
    }
    if (res != sl::Result::eOk) {
        setStatus(std::string("slInit failed: ") + sl::getResultAsStr(res) + " - native TAA fallback");
        return false;
    }
    slInitialized_ = true;

    // Extension requirements: query the plugin, merged with the known NGX set
    // so a partially reported config can never leave the device under-equipped.
    instanceExts_.clear();
    deviceExts_.clear();
    appendUnique(instanceExts_, VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME);
    appendUnique(instanceExts_, VK_KHR_EXTERNAL_MEMORY_CAPABILITIES_EXTENSION_NAME);
    appendUnique(instanceExts_, VK_KHR_EXTERNAL_SEMAPHORE_CAPABILITIES_EXTENSION_NAME);
    appendUnique(deviceExts_, VK_NVX_BINARY_IMPORT_EXTENSION_NAME);
    appendUnique(deviceExts_, VK_NVX_IMAGE_VIEW_HANDLE_EXTENSION_NAME);
    appendUnique(deviceExts_, VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME);

    using PFnRequirements = sl::Result(sl::Feature, sl::FeatureRequirements&);
    auto reqFn = reinterpret_cast<PFnRequirements*>(fnGetFeatureRequirements_);
    auto collectRequirements = [&](sl::Feature feature, std::vector<std::string>* feats12,
                                   std::vector<std::string>* feats13) -> bool {
        sl::FeatureRequirements reqs{};
        const sl::Result reqRes = reqFn(feature, reqs);
        if (reqRes != sl::Result::eOk) {
            return false;
        }
        for (uint32_t i = 0; i < reqs.vkNumInstanceExtensions; ++i) {
            if (reqs.vkInstanceExtensions != nullptr && reqs.vkInstanceExtensions[i] != nullptr) {
                appendUnique(instanceExts_, reqs.vkInstanceExtensions[i]);
            }
        }
        for (uint32_t i = 0; i < reqs.vkNumDeviceExtensions; ++i) {
            if (reqs.vkDeviceExtensions == nullptr || reqs.vkDeviceExtensions[i] == nullptr) {
                continue;
            }
            const std::string name = reqs.vkDeviceExtensions[i];
            // Buffer device address is already enabled through Vulkan 1.2
            // features; enabling the KHR/EXT extension aliases as well would
            // violate VUID-VkDeviceCreateInfo-ppEnabledExtensionNames-03328.
            if (name == "VK_EXT_buffer_device_address" || name == "VK_KHR_buffer_device_address") {
                continue;
            }
            appendUnique(deviceExts_, name);
        }
        if (feats12 != nullptr) {
            for (uint32_t i = 0; i < reqs.vkNumFeatures12; ++i) {
                if (reqs.vkFeatures12 != nullptr && reqs.vkFeatures12[i] != nullptr) {
                    appendUnique(*feats12, reqs.vkFeatures12[i]);
                }
            }
        }
        if (feats13 != nullptr) {
            for (uint32_t i = 0; i < reqs.vkNumFeatures13; ++i) {
                if (reqs.vkFeatures13 != nullptr && reqs.vkFeatures13[i] != nullptr) {
                    appendUnique(*feats13, reqs.vkFeatures13[i]);
                }
            }
        }
        if (feature == sl::kFeatureDLSS_G) {
            dgGraphicsQueues_ = reqs.vkNumGraphicsQueuesRequired;
            dgComputeQueues_ = reqs.vkNumComputeQueuesRequired;
            dgOpticalFlowQueues_ = reqs.vkNumOpticalFlowQueuesRequired;
            dgRequirementFlags_ = static_cast<uint32_t>(reqs.flags);
        }
        return true;
    };
    collectRequirements(sl::kFeatureDLSS, nullptr, nullptr);
    dgFeatures12_.clear();
    dgFeatures13_.clear();
    if (dlssgPluginPresent_ && collectRequirements(sl::kFeatureDLSS_G, &dgFeatures12_, &dgFeatures13_)) {
        std::printf("[dlssg] feature requirements: flags=0x%x graphicsQueues=%u computeQueues=%u opticalFlowQueues=%u features12=%zu features13=%zu\n",
            dgRequirementFlags_, dgGraphicsQueues_, dgComputeQueues_, dgOpticalFlowQueues_,
            dgFeatures12_.size(), dgFeatures13_.size());
    }

    bool loaded = false;
    using PFnIsLoaded = sl::Result(sl::Feature, bool&);
    auto loadedFn = reinterpret_cast<PFnIsLoaded*>(fnIsFeatureLoaded_);
    if (loadedFn != nullptr && loadedFn(sl::kFeatureDLSS, loaded) == sl::Result::eOk) {
        featureLoaded_ = loaded;
    }
    setStatus(std::string("Streamline loaded from ") + resolvedDir_ +
        (featureLoaded_ ? " (DLSS 4.5 SR plugin loaded, waiting for device)"
                        : " (DLSS plugin unavailable on this GPU)") +
        (dlssRrPluginPresent_ ? " [DLSS Ray Reconstruction plugin sl.dlss_d present]"
                              : " [DLSS Ray Reconstruction plugin sl.dlss_d.dll not shipped]") +
        (dlssNrPluginPresent_ ? " [DLSS 5 Neural Rendering plugin present]"
                              : " [DLSS 5 plugin sl.dlss_nr.dll not shipped]") +
        (dlssgPluginPresent_ ? " [DLSS Frame Generation plugin sl.dlss_g present]"
                              : " [DLSS Frame Generation plugin sl.dlss_g.dll not shipped]") +
        (reflexPluginPresent_ ? " [Reflex plugin sl.reflex present]"
                               : " [Reflex plugin sl.reflex.dll not shipped]"));
    return true;
#else
    (void)sdkDirHint;
    setStatus("Streamline manual hooking is Windows-only - native TAA fallback");
    return false;
#endif
}

void DlssRuntime::releaseResources() {
    if (!slInitialized_ || resourcesReleased_ || fnFreeResources_ == nullptr) {
        resourcesReleased_ = true;
        return;
    }
    using PFnFree = sl::Result(sl::Feature, const sl::ViewportHandle&);
    auto freeFn = reinterpret_cast<PFnFree*>(fnFreeResources_);
    const sl::ViewportHandle viewport(0);
    if (evaluateOkCount_ > 0) {
        const sl::Result res = freeFn(sl::kFeatureDLSS, viewport);
        if (res != sl::Result::eOk) {
            std::printf("[dlss] slFreeResources failed: %s\n", sl::getResultAsStr(res));
        }
    }
    if (rrEvaluateOkCount_ > 0) {
        const sl::Result rrRes = freeFn(sl::kFeatureDLSS_RR, viewport);
        if (rrRes != sl::Result::eOk) {
            std::printf("[dlss] slFreeResources(RR) failed: %s\n", sl::getResultAsStr(rrRes));
        }
    }
    if (dgActivatedOnce_) {
        clearFrameGenTags();
        const sl::Result dgRes = freeFn(sl::kFeatureDLSS_G, viewport);
        if (dgRes != sl::Result::eOk) {
            std::printf("[dlssg] slFreeResources(FG) failed: %s\n", sl::getResultAsStr(dgRes));
        }
    }
    frameGenOptionsValid_ = false;
    resourcesReleased_ = true;
}

void DlssRuntime::shutdown() {
    if (slInitialized_ && fnShutdown_ != nullptr) {
        releaseResources();
        using PFnShutdown = sl::Result();
        auto shutdownFn = reinterpret_cast<PFnShutdown*>(fnShutdown_);
        shutdownFn();
    }
    slInitialized_ = false;
    featureLoaded_ = false;
    adapterChecked_ = false;
    adapterSupported_ = false;
    deviceAttached_ = false;
    lastOk_ = false;
    rrLastOk_ = false;
    rrAdapterSupported_ = false;
    rrFeatureLoaded_ = false;
    fnDlssSetOptions_ = nullptr;
    fnDlssOptimalSettings_ = nullptr;
    fnDlssdSetOptions_ = nullptr;
    fnDlssdOptimalSettings_ = nullptr;
    dgAdapterSupported_ = false;
    dgFeatureLoaded_ = false;
    dgActivatedOnce_ = false;
    reflexAdapterSupported_ = false;
    reflexFeatureLoaded_ = false;
    pclAdapterSupported_ = false;
    reflexOptionsSet_ = false;
    fnSetTagForFrame_ = nullptr;
    fnDlssgSetOptions_ = nullptr;
    fnDlssgGetState_ = nullptr;
    fnReflexSetOptions_ = nullptr;
    fnReflexSleep_ = nullptr;
    fnReflexGetState_ = nullptr;
    fnPclSetMarker_ = nullptr;
    slInstanceProcAddr_ = nullptr;
    slDeviceProcAddr_ = nullptr;
    fnCreateWin32Surface_ = nullptr;
    fnDestroySurface_ = nullptr;
    fnCreateSwapchain_ = nullptr;
    fnGetSwapchainImages_ = nullptr;
    fnDestroySwapchain_ = nullptr;
    fnAcquireNextImage_ = nullptr;
    fnQueuePresent_ = nullptr;
    fnDeviceWaitIdleHook_ = nullptr;
    frameGenOptionsValid_ = false;
    frameGenEstimateValid_ = false;
    frameGenTagsSet_ = false;
    frameGenSwapchainWanted_ = false;
    swapchainHooked_ = false;
#ifdef _WIN32
    if (interposerModule_ != nullptr) {
        FreeLibrary(static_cast<HMODULE>(interposerModule_));
        interposerModule_ = nullptr;
    }
#endif
}

bool DlssRuntime::checkAdapter(VkPhysicalDevice physicalDevice) {
    adapterChecked_ = true;
    adapterSupported_ = false;
    if (!slInitialized_) {
        return false;
    }
    using PFnSupported = sl::Result(sl::Feature, const sl::AdapterInfo&);
    auto supportedFn = reinterpret_cast<PFnSupported*>(fnIsFeatureSupported_);
    if (supportedFn == nullptr) {
        setStatus("slIsFeatureSupported unavailable - native TAA fallback");
        return false;
    }
    sl::AdapterInfo info{};
    info.vkPhysicalDevice = reinterpret_cast<void*>(physicalDevice);
    const sl::Result res = supportedFn(sl::kFeatureDLSS, info);
    adapterSupported_ = (res == sl::Result::eOk);
    using PFnIsLoaded = sl::Result(sl::Feature, bool&);
    auto loadedFn = reinterpret_cast<PFnIsLoaded*>(fnIsFeatureLoaded_);
    bool loaded = false;
    if (loadedFn != nullptr && loadedFn(sl::kFeatureDLSS, loaded) == sl::Result::eOk) {
        featureLoaded_ = loaded;
    }
    if (!adapterSupported_) {
        setStatus(std::string("DLSS not supported on this adapter (") + sl::getResultAsStr(res) +
            ") - native TAA fallback");
        return false;
    }
    setStatus("DLSS Super Resolution supported on this GPU (Streamline at " + resolvedDir_ + ")");
    if (dlssRrPluginPresent_) {
        const sl::Result rrRes = supportedFn(sl::kFeatureDLSS_RR, info);
        rrAdapterSupported_ = (rrRes == sl::Result::eOk);
        if (loadedFn != nullptr) {
            bool rrLoaded = false;
            if (loadedFn(sl::kFeatureDLSS_RR, rrLoaded) == sl::Result::eOk) {
                rrFeatureLoaded_ = rrLoaded;
            }
        }
        if (rrAdapterSupported_) {
            rrStatus_ = "DLSS Ray Reconstruction supported on this GPU (sl.dlss_d)";
        } else {
            rrStatus_ = std::string("DLSS Ray Reconstruction unsupported on this adapter (") +
                sl::getResultAsStr(rrRes) + ") - NRD + DLSS SR fallback";
        }
        std::printf("[dlss] %s\n", rrStatus_.c_str());
    } else {
        rrStatus_ = "sl.dlss_d.dll not shipped - NRD + DLSS SR fallback";
        std::printf("[dlss] %s\n", rrStatus_.c_str());
    }
    if (dlssgPluginPresent_) {
        const sl::Result dgRes = supportedFn(sl::kFeatureDLSS_G, info);
        dgAdapterSupported_ = (dgRes == sl::Result::eOk);
        if (loadedFn != nullptr) {
            bool dgLoaded = false;
            if (loadedFn(sl::kFeatureDLSS_G, dgLoaded) == sl::Result::eOk) {
                dgFeatureLoaded_ = dgLoaded;
            }
        }
        if (dgAdapterSupported_) {
            dgStatus_ = "DLSS Frame Generation supported on this GPU (sl.dlss_g)";
        } else {
            dgStatus_ = std::string("DLSS Frame Generation unsupported on this adapter (") +
                sl::getResultAsStr(dgRes) + ") - single-frame present";
        }
        std::printf("[dlssg] %s\n", dgStatus_.c_str());
    } else {
        dgStatus_ = "sl.dlss_g.dll not shipped - frame generation unavailable";
        std::printf("[dlssg] %s\n", dgStatus_.c_str());
    }
    if (reflexPluginPresent_) {
        const sl::Result rxRes = supportedFn(sl::kFeatureReflex, info);
        reflexAdapterSupported_ = (rxRes == sl::Result::eOk);
        if (loadedFn != nullptr) {
            bool rxLoaded = false;
            if (loadedFn(sl::kFeatureReflex, rxLoaded) == sl::Result::eOk) {
                reflexFeatureLoaded_ = rxLoaded;
            }
        }
        const sl::Result pclRes = supportedFn(sl::kFeaturePCL, info);
        pclAdapterSupported_ = (pclRes == sl::Result::eOk);
        if (reflexAdapterSupported_) {
            reflexStatus_ = pclAdapterSupported_
                ? "NVIDIA Reflex supported on this GPU (sl.reflex + sl.pcl)"
                : "NVIDIA Reflex supported on this GPU (sl.reflex; sl.pcl.dll missing - PCL markers off)";
        } else {
            reflexStatus_ = std::string("NVIDIA Reflex unsupported on this adapter (") +
                sl::getResultAsStr(rxRes) + ")";
        }
        std::printf("[reflex] %s\n", reflexStatus_.c_str());
    } else {
        reflexStatus_ = "sl.reflex.dll not shipped - Reflex unavailable";
        std::printf("[reflex] %s\n", reflexStatus_.c_str());
    }
    return true;
}

bool DlssRuntime::attachDevice(VkInstance instance, VkPhysicalDevice physicalDevice, VkDevice device,
                               uint32_t queueFamily, uint32_t queueIndex) {
    if (!slInitialized_ || device == VK_NULL_HANDLE) {
        return false;
    }
    using PFnSetVkInfo = sl::Result(const sl::VulkanInfo&);
    auto setVkFn = reinterpret_cast<PFnSetVkInfo*>(fnSetVulkanInfo_);
    if (setVkFn == nullptr) {
        setStatus("slSetVulkanInfo unavailable - native TAA fallback");
        return false;
    }
    sl::VulkanInfo info{};
    info.device = device;
    info.instance = instance;
    info.physicalDevice = physicalDevice;
    info.computeQueueFamily = queueFamily;
    info.graphicsQueueFamily = queueFamily;
    // Extra queues requested by DLSS-G start after the host queue(s); when a
    // feature needs none the indices keep pointing at the host queue.
    if (dgGraphicsQueues_ + dgComputeQueues_ > 0) {
        info.graphicsQueueIndex = (dgGraphicsQueues_ > 0) ? (queueIndex + 1u) : queueIndex;
        info.computeQueueIndex = (dgComputeQueues_ > 0)
            ? (queueIndex + 1u + dgGraphicsQueues_) : queueIndex;
    } else {
        info.computeQueueIndex = queueIndex;
        info.graphicsQueueIndex = queueIndex;
    }
    const sl::Result res = setVkFn(info);
    if (res != sl::Result::eOk) {
        setStatus(std::string("slSetVulkanInfo failed: ") + sl::getResultAsStr(res) +
            " - native TAA fallback");
        return false;
    }
    deviceAttached_ = true;

    using PFnGetFeatureFn = sl::Result(sl::Feature, const char*, void*&);
    auto getFn = reinterpret_cast<PFnGetFeatureFn*>(fnGetFeatureFunction_);
    if (getFn != nullptr) {
        void* setOptions = nullptr;
        if (getFn(sl::kFeatureDLSS, "slDLSSSetOptions", setOptions) == sl::Result::eOk) {
            fnDlssSetOptions_ = setOptions;
        }
        void* optimal = nullptr;
        if (getFn(sl::kFeatureDLSS, "slDLSSGetOptimalSettings", optimal) == sl::Result::eOk) {
            fnDlssOptimalSettings_ = optimal;
        }
    }
    if (fnDlssSetOptions_ == nullptr) {
        setStatus("DLSS plugin functions unavailable - native TAA fallback");
        return false;
    }
    if (dlssRrPluginPresent_ && getFn != nullptr) {
        void* rrSetOptions = nullptr;
        if (getFn(sl::kFeatureDLSS_RR, "slDLSSDSetOptions", rrSetOptions) == sl::Result::eOk) {
            fnDlssdSetOptions_ = rrSetOptions;
        }
        void* rrOptimal = nullptr;
        if (getFn(sl::kFeatureDLSS_RR, "slDLSSDGetOptimalSettings", rrOptimal) == sl::Result::eOk) {
            fnDlssdOptimalSettings_ = rrOptimal;
        }
        using PFnIsLoadedRr = sl::Result(sl::Feature, bool&);
        auto loadedFn = reinterpret_cast<PFnIsLoadedRr*>(fnIsFeatureLoaded_);
        if (loadedFn != nullptr) {
            bool rrLoaded = false;
            if (loadedFn(sl::kFeatureDLSS_RR, rrLoaded) == sl::Result::eOk) {
                rrFeatureLoaded_ = rrLoaded;
            }
        }
        if (fnDlssdSetOptions_ == nullptr) {
            rrStatus_ = "sl.dlss_d loaded but slDLSSDSetOptions unavailable - NRD + DLSS SR fallback";
        } else if (!rrAdapterSupported_) {
            rrStatus_ = "sl.dlss_d loaded but adapter reports Ray Reconstruction unsupported - NRD + DLSS SR fallback";
        } else {
            rrStatus_ = "DLSS Ray Reconstruction ready (sl.dlss_d)";
        }
        std::printf("[dlss] %s\n", rrStatus_.c_str());
    }

    if (getFn != nullptr && dlssgPluginPresent_) {
        void* dgSet = nullptr;
        if (getFn(sl::kFeatureDLSS_G, "slDLSSGSetOptions", dgSet) == sl::Result::eOk) {
            fnDlssgSetOptions_ = dgSet;
        }
        void* dgState = nullptr;
        if (getFn(sl::kFeatureDLSS_G, "slDLSSGGetState", dgState) == sl::Result::eOk) {
            fnDlssgGetState_ = dgState;
        }
    }
    if (getFn != nullptr && reflexPluginPresent_) {
        void* rxSet = nullptr;
        if (getFn(sl::kFeatureReflex, "slReflexSetOptions", rxSet) == sl::Result::eOk) {
            fnReflexSetOptions_ = rxSet;
        }
        void* rxSleep = nullptr;
        if (getFn(sl::kFeatureReflex, "slReflexSleep", rxSleep) == sl::Result::eOk) {
            fnReflexSleep_ = rxSleep;
        }
        void* rxState = nullptr;
        if (getFn(sl::kFeatureReflex, "slReflexGetState", rxState) == sl::Result::eOk) {
            fnReflexGetState_ = rxState;
        }
    }
    if (getFn != nullptr && pclPluginPresent_) {
        void* pclMarker = nullptr;
        if (getFn(sl::kFeaturePCL, "slPCLSetMarker", pclMarker) == sl::Result::eOk) {
            fnPclSetMarker_ = pclMarker;
        }
    }
    // Manual-hooking Vulkan hooks: the presenter must call the interposer
    // proxies for swapchain create/get-images/destroy, acquire, present and
    // device wait idle so DLSS-G can attach to the swapchain and pace frames.
    if (slDeviceProcAddr_ != nullptr) {
        using PFnGdpa = PFN_vkGetDeviceProcAddr;
        auto gdpa = reinterpret_cast<PFnGdpa>(slDeviceProcAddr_);
        fnCreateSwapchain_ = reinterpret_cast<void*>(gdpa(device, "vkCreateSwapchainKHR"));
        fnGetSwapchainImages_ = reinterpret_cast<void*>(gdpa(device, "vkGetSwapchainImagesKHR"));
        fnDestroySwapchain_ = reinterpret_cast<void*>(gdpa(device, "vkDestroySwapchainKHR"));
        fnAcquireNextImage_ = reinterpret_cast<void*>(gdpa(device, "vkAcquireNextImageKHR"));
        fnQueuePresent_ = reinterpret_cast<void*>(gdpa(device, "vkQueuePresentKHR"));
        fnDeviceWaitIdleHook_ = reinterpret_cast<void*>(gdpa(device, "vkDeviceWaitIdle"));
    }
    const bool hooksReady = fnCreateSwapchain_ != nullptr && fnGetSwapchainImages_ != nullptr &&
        fnDestroySwapchain_ != nullptr && fnAcquireNextImage_ != nullptr &&
        fnQueuePresent_ != nullptr && fnDeviceWaitIdleHook_ != nullptr;
    std::printf("[dlssg] Vulkan hook proxies: createSwapchain=%d getImages=%d destroySwapchain=%d acquire=%d present=%d waitIdle=%d\n",
        fnCreateSwapchain_ ? 1 : 0, fnGetSwapchainImages_ ? 1 : 0, fnDestroySwapchain_ ? 1 : 0,
        fnAcquireNextImage_ ? 1 : 0, fnQueuePresent_ ? 1 : 0, fnDeviceWaitIdleHook_ ? 1 : 0);
#ifdef _WIN32
    {
        auto moduleOf = [](void* fn) -> std::string {
            if (fn == nullptr) {
                return "null";
            }
            HMODULE mod = nullptr;
            if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                    GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                    reinterpret_cast<LPCSTR>(fn), &mod) == 0 || mod == nullptr) {
                return "unknown";
            }
            char path[MAX_PATH] = {};
            const DWORD len = GetModuleFileNameA(mod, path, MAX_PATH);
            std::string name(path, len);
            const size_t slash = name.find_last_of("\\/");
            return slash == std::string::npos ? name : name.substr(slash + 1);
        };
        std::printf("[dlssg] hook modules: createSwapchain=%s getImages=%s destroySwapchain=%s acquire=%s present=%s waitIdle=%s\n",
            moduleOf(fnCreateSwapchain_).c_str(), moduleOf(fnGetSwapchainImages_).c_str(),
            moduleOf(fnDestroySwapchain_).c_str(), moduleOf(fnAcquireNextImage_).c_str(),
            moduleOf(fnQueuePresent_).c_str(), moduleOf(fnDeviceWaitIdleHook_).c_str());
    }
#endif
    if (dlssgPluginPresent_) {
        using PFnIsLoadedDg = sl::Result(sl::Feature, bool&);
        auto loadedFnDg = reinterpret_cast<PFnIsLoadedDg*>(fnIsFeatureLoaded_);
        if (loadedFnDg != nullptr) {
            bool dgLoaded = false;
            if (loadedFnDg(sl::kFeatureDLSS_G, dgLoaded) == sl::Result::eOk) {
                dgFeatureLoaded_ = dgLoaded;
            }
        }
        if (!dgFeatureLoaded_ || !dgAdapterSupported_) {
            dgStatus_ = "DLSS Frame Generation unavailable - single-frame present";
        } else if (fnDlssgSetOptions_ == nullptr || fnDlssgGetState_ == nullptr ||
                   fnSetTagForFrame_ == nullptr || !hooksReady) {
            dgStatus_ = "DLSS Frame Generation functions or Vulkan hooks unavailable - single-frame present";
            std::printf("[dlssg] missing: setOptions=%d getState=%d setTag=%d hooks=%d\n",
                fnDlssgSetOptions_ ? 1 : 0, fnDlssgGetState_ ? 1 : 0,
                fnSetTagForFrame_ ? 1 : 0, hooksReady ? 1 : 0);
        } else {
            dgStatus_ = "DLSS Frame Generation ready (sl.dlss_g)";
        }
        std::printf("[dlssg] %s\n", dgStatus_.c_str());
    }
    if (reflexPluginPresent_) {
        using PFnIsLoadedRx = sl::Result(sl::Feature, bool&);
        auto loadedFnRx = reinterpret_cast<PFnIsLoadedRx*>(fnIsFeatureLoaded_);
        if (loadedFnRx != nullptr) {
            bool rxLoaded = false;
            if (loadedFnRx(sl::kFeatureReflex, rxLoaded) == sl::Result::eOk) {
                reflexFeatureLoaded_ = rxLoaded;
            }
        }
        if (reflexAdapterSupported_ && fnReflexSetOptions_ != nullptr && fnReflexSleep_ != nullptr) {
            reflexStatus_ = (fnPclSetMarker_ != nullptr)
                ? "NVIDIA Reflex ready (sl.reflex + PCL markers)"
                : "NVIDIA Reflex ready (sl.reflex; PCL markers unavailable)";
        } else {
            reflexStatus_ = "NVIDIA Reflex functions unavailable";
        }
        std::printf("[reflex] %s\n", reflexStatus_.c_str());
    }

    if (fnGetFeatureVersion_ != nullptr) {
        using PFnVersion = sl::Result(sl::Feature, sl::FeatureVersion&);
        auto verFn = reinterpret_cast<PFnVersion*>(fnGetFeatureVersion_);
        sl::FeatureVersion ver{};
        if (verFn(sl::kFeatureDLSS, ver) == sl::Result::eOk) {
            versionSummary_ = "Streamline " + ver.versionSL.toStr() + ", NGX " + ver.versionNGX.toStr();
        }
    }

    using PFnIsLoaded = sl::Result(sl::Feature, bool&);
    auto loadedFn = reinterpret_cast<PFnIsLoaded*>(fnIsFeatureLoaded_);
    bool loaded = false;
    if (loadedFn != nullptr && loadedFn(sl::kFeatureDLSS, loaded) == sl::Result::eOk) {
        featureLoaded_ = loaded;
    }
    optionsDirty_ = true;
    resourcesReleased_ = true;
    evaluateFailedLogged_ = false;
    setStatus("DLSS 4.5 Super Resolution ready" +
        (versionSummary_.empty() ? std::string() : " (" + versionSummary_ + ")") +
        (adapterSupported_ ? "" : " [adapter support not confirmed]"));
    return true;
}

bool DlssRuntime::optimalRenderSize(uint32_t outputWidth, uint32_t outputHeight,
    const std::string& preset, uint32_t& renderWidth, uint32_t& renderHeight) const {
    if (outputWidth == 0 || outputHeight == 0) {
        return false;
    }
    if (preset.empty() || preset == "off" || preset == "dlaa") {
        renderWidth = outputWidth;
        renderHeight = outputHeight;
        return true;
    }
    if (fnDlssOptimalSettings_ != nullptr) {
        using PFnOptimal = sl::Result(const sl::DLSSOptions&, sl::DLSSOptimalSettings&);
        auto optimalFn = reinterpret_cast<PFnOptimal*>(fnDlssOptimalSettings_);
        sl::DLSSOptions opts{};
        opts.mode = dlssModeForPreset(preset);
        opts.outputWidth = outputWidth;
        opts.outputHeight = outputHeight;
        sl::DLSSOptimalSettings settings{};
        if (optimalFn(opts, settings) == sl::Result::eOk &&
            settings.optimalRenderWidth > 0 && settings.optimalRenderHeight > 0) {
            renderWidth = std::min(settings.optimalRenderWidth, outputWidth);
            renderHeight = std::min(settings.optimalRenderHeight, outputHeight);
            return true;
        }
    }
    const float scale = fallbackRenderScale(preset);
    renderWidth = std::max(1u, static_cast<uint32_t>(
        std::lround(static_cast<double>(outputWidth) * static_cast<double>(scale))));
    renderHeight = std::max(1u, static_cast<uint32_t>(
        std::lround(static_cast<double>(outputHeight) * static_cast<double>(scale))));
    return true;
}

bool DlssRuntime::rayReconstructionOptimalRenderSize(uint32_t outputWidth, uint32_t outputHeight,
    const std::string& preset, uint32_t& renderWidth, uint32_t& renderHeight) const {
    if (outputWidth == 0 || outputHeight == 0) {
        return false;
    }
    if (preset.empty() || preset == "off" || preset == "dlaa") {
        renderWidth = outputWidth;
        renderHeight = outputHeight;
        return true;
    }
    if (fnDlssdOptimalSettings_ != nullptr) {
        using PFnOptimalRr = PFun_slDLSSDGetOptimalSettings;
        auto optimalFn = reinterpret_cast<PFnOptimalRr*>(fnDlssdOptimalSettings_);
        sl::DLSSDOptions opts{};
        opts.mode = dlssModeForPreset(preset);
        opts.outputWidth = outputWidth;
        opts.outputHeight = outputHeight;
        sl::DLSSDOptimalSettings settings{};
        if (optimalFn(opts, settings) == sl::Result::eOk &&
            settings.optimalRenderWidth > 0 && settings.optimalRenderHeight > 0) {
            renderWidth = std::min(settings.optimalRenderWidth, outputWidth);
            renderHeight = std::min(settings.optimalRenderHeight, outputHeight);
            return true;
        }
    }
    return optimalRenderSize(outputWidth, outputHeight, preset, renderWidth, renderHeight);
}

bool DlssRuntime::ready() const {
    return slInitialized_ && deviceAttached_ && adapterSupported_ && fnDlssSetOptions_ != nullptr;
}

bool DlssRuntime::evaluate(VkCommandBuffer cmd, const DlssFrameResources& res) {
    lastOk_ = false;
    if (!ready() || cmd == VK_NULL_HANDLE || res.renderWidth == 0 || res.renderHeight == 0 ||
        res.outputWidth == 0 || res.outputHeight == 0) {
        return false;
    }
    auto fail = [&](const char* what, sl::Result r) -> bool {
        ++errorCount_;
        if (errorCount_ <= 3 || (errorCount_ % 600) == 0) {
            std::printf("[dlss] %s failed: %s (%d)\n", what, sl::getResultAsStr(r), static_cast<int>(r));
        }
        return false;
    };

    using PFnNewToken = sl::Result(sl::FrameToken*&, const uint32_t*);
    auto tokenFn = reinterpret_cast<PFnNewToken*>(fnGetNewFrameToken_);
    sl::FrameToken* token = nullptr;
    sl::Result r = tokenFn(token, &res.frameIndex);
    if (r != sl::Result::eOk || token == nullptr) {
        return fail("slGetNewFrameToken", r);
    }

    const sl::ViewportHandle viewport(0);
    const bool haveCmdFn = fnEvaluateFeature_ != nullptr && fnSetConstants_ != nullptr;
    if (!haveCmdFn) {
        return false;
    }

    using PFnSetOptions = PFun_slDLSSSetOptions;
    auto setOptionsFn = reinterpret_cast<PFnSetOptions*>(fnDlssSetOptions_);
    const std::string preset = res.preset.empty() ? std::string("dlaa") : res.preset;
    if (optionsDirty_ || optionWidth_ != res.renderWidth || optionHeight_ != res.renderHeight ||
        optionOutputWidth_ != res.outputWidth || optionOutputHeight_ != res.outputHeight ||
        optionPreset_ != preset) {
        sl::DLSSOptions opts{};
        opts.mode = dlssModeForPreset(preset);
        opts.outputWidth = res.outputWidth;
        opts.outputHeight = res.outputHeight;
        opts.colorBuffersHDR = sl::Boolean::eTrue;
        opts.useAutoExposure = sl::Boolean::eTrue;
        opts.preExposure = 1.0f;
        opts.exposureScale = 1.0f;
        // Preset guidance from the DLSS integration guide (Streamline 2.x):
        // transformer preset K for DLAA/Quality/Balanced, M for Performance
        // (second-generation transformer), L for Ultra Performance.
        opts.dlaaPreset = sl::DLSSPreset::ePresetK;
        opts.qualityPreset = sl::DLSSPreset::ePresetK;
        opts.balancedPreset = sl::DLSSPreset::ePresetK;
        opts.performancePreset = sl::DLSSPreset::ePresetM;
        opts.ultraPerformancePreset = sl::DLSSPreset::ePresetL;
        opts.ultraQualityPreset = sl::DLSSPreset::ePresetK;
        opts.alphaUpscalingEnabled = sl::Boolean::eFalse;
        r = setOptionsFn(viewport, opts);
        if (r != sl::Result::eOk) {
            return fail("slDLSSSetOptions", r);
        }
        optionsDirty_ = false;
        optionWidth_ = res.renderWidth;
        optionHeight_ = res.renderHeight;
        optionOutputWidth_ = res.outputWidth;
        optionOutputHeight_ = res.outputHeight;
        optionPreset_ = preset;
    }

    {
        r = sl::Result::eOk;
        if (!setupStreamlineConstants(res.camera, *token, viewport, fnSetConstants_, r) ||
            r != sl::Result::eOk) {
            return fail("slSetConstants", r);
        }
    }

    sl::Extent inputExtent{};
    inputExtent.top = 0;
    inputExtent.left = 0;
    inputExtent.width = res.renderWidth;
    inputExtent.height = res.renderHeight;
    sl::Extent outputExtent{};
    outputExtent.top = 0;
    outputExtent.left = 0;
    outputExtent.width = res.outputWidth;
    outputExtent.height = res.outputHeight;

    sl::Resource colorIn{};
    colorIn.type = sl::ResourceType::eTex2d;
    colorIn.native = reinterpret_cast<void*>(res.colorIn);
    colorIn.view = reinterpret_cast<void*>(res.colorInView);
    colorIn.state = static_cast<uint32_t>(VK_IMAGE_LAYOUT_GENERAL);
    colorIn.width = res.renderWidth;
    colorIn.height = res.renderHeight;
    colorIn.nativeFormat = static_cast<uint32_t>(res.colorInFormat);
    colorIn.mipLevels = 1;
    colorIn.arrayLayers = 1;
    colorIn.usage = res.colorInUsage;

    sl::Resource colorOut{};
    colorOut.type = sl::ResourceType::eTex2d;
    colorOut.native = reinterpret_cast<void*>(res.colorOut);
    colorOut.view = reinterpret_cast<void*>(res.colorOutView);
    colorOut.state = static_cast<uint32_t>(VK_IMAGE_LAYOUT_GENERAL);
    colorOut.width = res.outputWidth;
    colorOut.height = res.outputHeight;
    colorOut.nativeFormat = static_cast<uint32_t>(res.colorOutFormat);
    colorOut.mipLevels = 1;
    colorOut.arrayLayers = 1;
    colorOut.usage = res.colorOutUsage;

    sl::Resource depth{};
    depth.type = sl::ResourceType::eTex2d;
    depth.native = reinterpret_cast<void*>(res.depth);
    depth.view = reinterpret_cast<void*>(res.depthView);
    depth.state = static_cast<uint32_t>(VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    depth.width = res.renderWidth;
    depth.height = res.renderHeight;
    depth.nativeFormat = static_cast<uint32_t>(res.depthFormat);
    depth.mipLevels = 1;
    depth.arrayLayers = 1;
    depth.usage = res.depthUsage;

    sl::Resource mvec{};
    mvec.type = sl::ResourceType::eTex2d;
    mvec.native = reinterpret_cast<void*>(res.mvec);
    mvec.view = reinterpret_cast<void*>(res.mvecView);
    mvec.state = static_cast<uint32_t>(VK_IMAGE_LAYOUT_GENERAL);
    mvec.width = res.renderWidth;
    mvec.height = res.renderHeight;
    mvec.nativeFormat = static_cast<uint32_t>(res.mvecFormat);
    mvec.mipLevels = 1;
    mvec.arrayLayers = 1;
    mvec.usage = res.mvecUsage;

    sl::ResourceTag colorInTag(&colorIn, sl::kBufferTypeScalingInputColor,
        sl::ResourceLifecycle::eOnlyValidNow, &inputExtent);
    sl::ResourceTag colorOutTag(&colorOut, sl::kBufferTypeScalingOutputColor,
        sl::ResourceLifecycle::eOnlyValidNow, &outputExtent);
    sl::ResourceTag depthTag(&depth, sl::kBufferTypeDepth,
        sl::ResourceLifecycle::eOnlyValidNow, &inputExtent);
    sl::ResourceTag mvecTag(&mvec, sl::kBufferTypeMotionVectors,
        sl::ResourceLifecycle::eOnlyValidNow, &inputExtent);

    const sl::BaseStructure* inputs[] = {
        &viewport, &colorInTag, &colorOutTag, &depthTag, &mvecTag};
    using PFnEvaluate = sl::Result(sl::Feature, const sl::FrameToken&, const sl::BaseStructure**,
        uint32_t, sl::CommandBuffer*);
    auto evaluateFn = reinterpret_cast<PFnEvaluate*>(fnEvaluateFeature_);
    r = evaluateFn(sl::kFeatureDLSS, *token, inputs, 5, reinterpret_cast<sl::CommandBuffer*>(cmd));
    if (r != sl::Result::eOk) {
        return fail("slEvaluateFeature(DLSS)", r);
    }
    lastOk_ = true;
    resourcesReleased_ = false;
    if (evaluateOkCount_ == 0) {
        std::printf("[dlss] DLSS Super Resolution first evaluate ok: %ux%u -> %ux%u %s (%s)\n",
            res.renderWidth, res.renderHeight, res.outputWidth, res.outputHeight,
            preset.c_str(), versionSummary_.c_str());
    }
    ++evaluateOkCount_;
    return true;
}

bool DlssRuntime::evaluateRayReconstruction(VkCommandBuffer cmd, const DlssFrameResources& res) {
    rrLastOk_ = false;
    if (!rayReconstructionReady() || cmd == VK_NULL_HANDLE || res.renderWidth == 0 ||
        res.renderHeight == 0 || res.outputWidth == 0 || res.outputHeight == 0 ||
        res.colorIn == VK_NULL_HANDLE || res.colorInView == VK_NULL_HANDLE ||
        res.colorOut == VK_NULL_HANDLE || res.colorOutView == VK_NULL_HANDLE ||
        res.depth == VK_NULL_HANDLE || res.depthView == VK_NULL_HANDLE ||
        res.mvec == VK_NULL_HANDLE || res.mvecView == VK_NULL_HANDLE ||
        res.normalRough == VK_NULL_HANDLE || res.normalRoughView == VK_NULL_HANDLE ||
        res.diffuseAlbedo == VK_NULL_HANDLE || res.diffuseAlbedoView == VK_NULL_HANDLE ||
        res.specularAlbedo == VK_NULL_HANDLE || res.specularAlbedoView == VK_NULL_HANDLE ||
        res.specularHitDistance == VK_NULL_HANDLE || res.specularHitDistanceView == VK_NULL_HANDLE) {
        return false;
    }
    if (std::getenv("VK_TRIANGLE_RR_FAULT_EVAL") != nullptr) {
        static bool faultLogged = false;
        if (!faultLogged) {
            faultLogged = true;
            std::printf("[dlss] fault injection: forcing Ray Reconstruction evaluate failure (VK_TRIANGLE_RR_FAULT_EVAL=1)\n");
        }
        ++rrErrorCount_;
        return false;
    }
    auto fail = [&](const char* what, sl::Result r) -> bool {
        ++rrErrorCount_;
        if (rrErrorCount_ <= 3 || (rrErrorCount_ % 600) == 0) {
            std::printf("[dlss] RR %s failed: %s (%d)\n", what, sl::getResultAsStr(r),
                static_cast<int>(r));
        }
        return false;
    };

    using PFnNewToken = sl::Result(sl::FrameToken*&, const uint32_t*);
    auto tokenFn = reinterpret_cast<PFnNewToken*>(fnGetNewFrameToken_);
    sl::FrameToken* token = nullptr;
    sl::Result r = tokenFn(token, &res.frameIndex);
    if (r != sl::Result::eOk || token == nullptr) {
        return fail("slGetNewFrameToken", r);
    }
    const sl::ViewportHandle viewport(0);
    if (fnEvaluateFeature_ == nullptr || fnSetConstants_ == nullptr) {
        return false;
    }
    const std::string preset = res.preset.empty() ? std::string("dlaa") : res.preset;

    // Base DLSS options must stay in sync with the RR plugin (RR is an
    // extension of DLSS and overrides SR in the same quality mode).
    if (optionsDirty_ || optionWidth_ != res.renderWidth || optionHeight_ != res.renderHeight ||
        optionOutputWidth_ != res.outputWidth || optionOutputHeight_ != res.outputHeight ||
        optionPreset_ != preset) {
        using PFnSetOptions = PFun_slDLSSSetOptions;
        auto setOptionsFn = reinterpret_cast<PFnSetOptions*>(fnDlssSetOptions_);
        sl::DLSSOptions opts{};
        opts.mode = dlssModeForPreset(preset);
        opts.outputWidth = res.outputWidth;
        opts.outputHeight = res.outputHeight;
        opts.colorBuffersHDR = sl::Boolean::eTrue;
        opts.useAutoExposure = sl::Boolean::eTrue;
        opts.preExposure = 1.0f;
        opts.exposureScale = 1.0f;
        opts.dlaaPreset = sl::DLSSPreset::ePresetK;
        opts.qualityPreset = sl::DLSSPreset::ePresetK;
        opts.balancedPreset = sl::DLSSPreset::ePresetK;
        opts.performancePreset = sl::DLSSPreset::ePresetM;
        opts.ultraPerformancePreset = sl::DLSSPreset::ePresetL;
        opts.ultraQualityPreset = sl::DLSSPreset::ePresetK;
        opts.alphaUpscalingEnabled = sl::Boolean::eFalse;
        r = setOptionsFn(viewport, opts);
        if (r != sl::Result::eOk) {
            return fail("slDLSSSetOptions", r);
        }
        optionsDirty_ = false;
        optionWidth_ = res.renderWidth;
        optionHeight_ = res.renderHeight;
        optionOutputWidth_ = res.outputWidth;
        optionOutputHeight_ = res.outputHeight;
        optionPreset_ = preset;
    }

    // RR options carry the world/view matrices for specular hit-distance
    // reconstruction, so refresh them every frame.
    {
        glm::mat4 rrView(1.0f);
        std::memcpy(&rrView, res.camera.view, sizeof(rrView));
        sl::DLSSDOptions rrOpts{};
        rrOpts.mode = dlssModeForPreset(preset);
        rrOpts.outputWidth = res.outputWidth;
        rrOpts.outputHeight = res.outputHeight;
        rrOpts.preExposure = 1.0f;
        rrOpts.exposureScale = 1.0f;
        rrOpts.colorBuffersHDR = sl::Boolean::eTrue;
        rrOpts.normalRoughnessMode = sl::DLSSDNormalRoughnessMode::ePacked;
        rrOpts.worldToCameraView = toSlMatrix(rrView);
        rrOpts.cameraViewToWorld = toSlMatrix(glm::inverse(rrView));
        rrOpts.alphaUpscalingEnabled = sl::Boolean::eFalse;
        using PFnSetRrOptions = PFun_slDLSSDSetOptions;
        auto rrSetOptionsFn = reinterpret_cast<PFnSetRrOptions*>(fnDlssdSetOptions_);
        r = rrSetOptionsFn(viewport, rrOpts);
        if (r != sl::Result::eOk) {
            return fail("slDLSSDSetOptions", r);
        }
    }

    r = sl::Result::eOk;
    if (!setupStreamlineConstants(res.camera, *token, viewport, fnSetConstants_, r) ||
        r != sl::Result::eOk) {
        return fail("slSetConstants", r);
    }

    sl::Extent inputExtent{0, 0, res.renderWidth, res.renderHeight};
    sl::Extent outputExtent{0, 0, res.outputWidth, res.outputHeight};
    auto makeTex = [](VkImage image, VkImageView view, VkFormat format, uint32_t usage,
                       uint32_t w, uint32_t h, VkImageLayout layout) -> sl::Resource {
        sl::Resource resource{};
        resource.type = sl::ResourceType::eTex2d;
        resource.native = reinterpret_cast<void*>(image);
        resource.view = reinterpret_cast<void*>(view);
        resource.state = static_cast<uint32_t>(layout);
        resource.width = w;
        resource.height = h;
        resource.nativeFormat = static_cast<uint32_t>(format);
        resource.mipLevels = 1;
        resource.arrayLayers = 1;
        resource.usage = usage;
        return resource;
    };
    sl::Resource colorIn = makeTex(res.colorIn, res.colorInView, res.colorInFormat,
        res.colorInUsage, res.renderWidth, res.renderHeight, VK_IMAGE_LAYOUT_GENERAL);
    sl::Resource colorOut = makeTex(res.colorOut, res.colorOutView, res.colorOutFormat,
        res.colorOutUsage, res.outputWidth, res.outputHeight, VK_IMAGE_LAYOUT_GENERAL);
    sl::Resource depth = makeTex(res.depth, res.depthView, res.depthFormat, res.depthUsage,
        res.renderWidth, res.renderHeight, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    sl::Resource mvec = makeTex(res.mvec, res.mvecView, res.mvecFormat, res.mvecUsage,
        res.renderWidth, res.renderHeight, VK_IMAGE_LAYOUT_GENERAL);
    sl::Resource normalRough = makeTex(res.normalRough, res.normalRoughView,
        res.normalRoughFormat, res.normalRoughUsage, res.renderWidth, res.renderHeight,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    sl::Resource diffuseAlbedo = makeTex(res.diffuseAlbedo, res.diffuseAlbedoView,
        res.diffuseAlbedoFormat, res.diffuseAlbedoUsage, res.renderWidth, res.renderHeight,
        VK_IMAGE_LAYOUT_GENERAL);
    sl::Resource specularAlbedo = makeTex(res.specularAlbedo, res.specularAlbedoView,
        res.specularAlbedoFormat, res.specularAlbedoUsage, res.renderWidth, res.renderHeight,
        VK_IMAGE_LAYOUT_GENERAL);
    sl::Resource specHitDistance = makeTex(res.specularHitDistance,
        res.specularHitDistanceView, res.specularHitDistanceFormat, res.specularHitDistanceUsage,
        res.renderWidth, res.renderHeight, VK_IMAGE_LAYOUT_GENERAL);

    sl::ResourceTag colorInTag(&colorIn, sl::kBufferTypeScalingInputColor,
        sl::ResourceLifecycle::eOnlyValidNow, &inputExtent);
    sl::ResourceTag colorOutTag(&colorOut, sl::kBufferTypeScalingOutputColor,
        sl::ResourceLifecycle::eOnlyValidNow, &outputExtent);
    sl::ResourceTag depthTag(&depth, sl::kBufferTypeDepth,
        sl::ResourceLifecycle::eOnlyValidNow, &inputExtent);
    sl::ResourceTag mvecTag(&mvec, sl::kBufferTypeMotionVectors,
        sl::ResourceLifecycle::eOnlyValidNow, &inputExtent);
    sl::ResourceTag normalRoughTag(&normalRough, sl::kBufferTypeNormalRoughness,
        sl::ResourceLifecycle::eOnlyValidNow, &inputExtent);
    sl::ResourceTag diffuseAlbedoTag(&diffuseAlbedo, sl::kBufferTypeAlbedo,
        sl::ResourceLifecycle::eOnlyValidNow, &inputExtent);
    sl::ResourceTag specularAlbedoTag(&specularAlbedo, sl::kBufferTypeSpecularAlbedo,
        sl::ResourceLifecycle::eOnlyValidNow, &inputExtent);
    sl::ResourceTag specHitDistanceTag(&specHitDistance, sl::kBufferTypeSpecularHitDistance,
        sl::ResourceLifecycle::eOnlyValidNow, &inputExtent);

    const sl::BaseStructure* inputs[] = {&viewport, &colorInTag, &colorOutTag, &depthTag,
        &mvecTag, &normalRoughTag, &diffuseAlbedoTag, &specularAlbedoTag, &specHitDistanceTag};
    using PFnEvaluate = sl::Result(sl::Feature, const sl::FrameToken&, const sl::BaseStructure**,
        uint32_t, sl::CommandBuffer*);
    auto evaluateFn = reinterpret_cast<PFnEvaluate*>(fnEvaluateFeature_);
    r = evaluateFn(sl::kFeatureDLSS_RR, *token, inputs, 9,
        reinterpret_cast<sl::CommandBuffer*>(cmd));
    if (r != sl::Result::eOk) {
        return fail("slEvaluateFeature(DLSS_RR)", r);
    }
    rrLastOk_ = true;
    resourcesReleased_ = false;
    if (rrEvaluateOkCount_ == 0) {
        std::printf("[dlss] DLSS Ray Reconstruction first evaluate ok: %ux%u -> %ux%u %s (%s)\n",
            res.renderWidth, res.renderHeight, res.outputWidth, res.outputHeight,
            preset.c_str(), versionSummary_.c_str());
    }
    ++rrEvaluateOkCount_;
    return true;
}

void DlssRuntime::printSummary(const char* tag) const {
    std::printf("[dlss] %s: %s\n", tag, status_.c_str());
    std::printf("[dlss] %s: runtime=%s feature=%s adapter=%s device=%s%s%s\n", tag,
        slInitialized_ ? "on" : "off",
        featureLoaded_ ? "loaded" : "not-loaded",
        adapterChecked_ ? (adapterSupported_ ? "supported" : "unsupported") : "unchecked",
        deviceAttached_ ? "attached" : "detached",
        versionSummary_.empty() ? "" : " | ",
        versionSummary_.c_str());
    if (!deviceExts_.empty()) {
        std::string list;
        for (const std::string& e : deviceExts_) {
            if (!list.empty()) {
                list += ", ";
            }
            list += e;
        }
        std::printf("[dlss] %s: device extensions: %s\n", tag, list.c_str());
    }
    std::printf("[dlss] %s: evaluate ok=%u errors=%llu last=%s\n", tag, evaluateOkCount_,
        static_cast<unsigned long long>(errorCount_), lastOk_ ? "ok" : "fallback");
    std::printf("[dlss] %s: RR plugin=%s feature=%s adapter=%s evaluate ok=%u errors=%llu last=%s | %s\n",
        tag, dlssRrPluginPresent_ ? "present" : "absent",
        rrFeatureLoaded_ ? "loaded" : "not-loaded",
        rrAdapterSupported_ ? "supported" : "unsupported",
        rrEvaluateOkCount_, static_cast<unsigned long long>(rrErrorCount_),
        rrLastOk_ ? "ok" : "fallback", rrStatus_.c_str());
    std::printf("[dlssg] %s: plugin=%s feature=%s adapter=%s maxGenerate=%u dynamicMFG=%s | %s\n",
        tag, dlssgPluginPresent_ ? "present" : "absent",
        dgFeatureLoaded_ ? "loaded" : "not-loaded",
        dgAdapterSupported_ ? "supported" : "unsupported",
        frameGenMaxFrames_, frameGenDynamicSupported_ ? "supported" : "unsupported",
        dgStatus_.c_str());
    const double multiplier = frameGenPresentCalls_ > 0
        ? static_cast<double>(frameGenPresentedTotal_) / static_cast<double>(frameGenPresentCalls_)
        : 0.0;
    std::printf("[dlssg] %s: active app frames=%u presents=%u presented=%llu avg multiplier=%.2fx last=%u state=%s\n",
        tag, frameGenActiveFrames_, frameGenPresentCalls_,
        static_cast<unsigned long long>(frameGenPresentedTotal_), multiplier, frameGenLastFrames_,
        frameGenStateText_.empty() ? "-" : frameGenStateText_.c_str());
    std::printf("[reflex] %s: plugin=%s adapter=%s loaded=%s options=%s sleep=%s pcl=%s | %s\n",
        tag, reflexPluginPresent_ ? "present" : "absent",
        reflexAdapterSupported_ ? "supported" : "unsupported",
        reflexFeatureLoaded_ ? "loaded" : "not-loaded",
        fnReflexSetOptions_ ? (reflexOptionsSet_ ? "set" : "resolved") : "missing",
        fnReflexSleep_ ? "resolved" : "missing",
        fnPclSetMarker_ ? "resolved" : "missing", reflexStatus_.c_str());
}

bool DlssRuntime::frameGenerationReady() const {
    return slInitialized_ && deviceAttached_ && dgAdapterSupported_ && dgFeatureLoaded_ &&
           fnDlssgSetOptions_ != nullptr && fnDlssgGetState_ != nullptr &&
           fnSetTagForFrame_ != nullptr && fnCreateSwapchain_ != nullptr &&
           fnGetSwapchainImages_ != nullptr && fnDestroySwapchain_ != nullptr &&
           fnAcquireNextImage_ != nullptr && fnQueuePresent_ != nullptr &&
           fnDeviceWaitIdleHook_ != nullptr;
}

bool DlssRuntime::reflexReady() const {
    return slInitialized_ && deviceAttached_ && reflexAdapterSupported_ &&
           reflexFeatureLoaded_ && fnReflexSetOptions_ != nullptr && fnReflexSleep_ != nullptr;
}

bool DlssRuntime::resolveInstanceHooks(VkInstance instance) {
    if (interposerModule_ == nullptr || slInstanceProcAddr_ == nullptr || instance == VK_NULL_HANDLE) {
        return false;
    }
    using PFnGipa = PFN_vkGetInstanceProcAddr;
    auto gipa = reinterpret_cast<PFnGipa>(slInstanceProcAddr_);
    fnCreateWin32Surface_ = reinterpret_cast<void*>(gipa(instance, "vkCreateWin32SurfaceKHR"));
    fnDestroySurface_ = reinterpret_cast<void*>(gipa(instance, "vkDestroySurfaceKHR"));
    const bool ok = fnCreateWin32Surface_ != nullptr && fnDestroySurface_ != nullptr;
    std::printf("[dlssg] Vulkan instance hook proxies: createWin32Surface=%d destroySurface=%d\n",
        fnCreateWin32Surface_ ? 1 : 0, fnDestroySurface_ ? 1 : 0);
    return ok;
}

VkResult DlssRuntime::createWin32SurfaceKHR(VkInstance instance, void* hinstance, void* hwnd,
    VkSurfaceKHR* out) const {
    if (fnCreateWin32Surface_ == nullptr || hwnd == nullptr) {
        return VK_ERROR_EXTENSION_NOT_PRESENT;
    }
#ifdef _WIN32
    VkWin32SurfaceCreateInfoKHR ci{VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR};
    ci.hinstance = static_cast<HINSTANCE>(hinstance);
    ci.hwnd = static_cast<HWND>(hwnd);
    return reinterpret_cast<PFN_vkCreateWin32SurfaceKHR>(fnCreateWin32Surface_)(
        instance, &ci, nullptr, out);
#else
    (void)instance;
    (void)hinstance;
    (void)out;
    return VK_ERROR_EXTENSION_NOT_PRESENT;
#endif
}

void DlssRuntime::destroySurfaceKHR(VkInstance instance, VkSurfaceKHR surface) const {
    if (fnDestroySurface_ != nullptr) {
        reinterpret_cast<PFN_vkDestroySurfaceKHR>(fnDestroySurface_)(instance, surface, nullptr);
        return;
    }
    ::vkDestroySurfaceKHR(instance, surface, nullptr);
}

VkResult DlssRuntime::createSwapchainKHR(VkDevice device, const VkSwapchainCreateInfoKHR* info,
    VkSwapchainKHR* out) const {
    // DLSS-G attaches to swapchains created through the Streamline interposer
    // proxy (manual hooking). The proxy must be used when frame generation is
    // wanted on this swapchain even though slDLSSGSetOptions only runs later in
    // the frame; the plugin also adjusts the buffer count during creation.
    const bool useProxy = (frameGenSwapchainWanted_ || frameGenOptionsValid_) &&
        fnCreateSwapchain_ != nullptr;
    if (useProxy) {
        const VkResult r = reinterpret_cast<PFN_vkCreateSwapchainKHR>(fnCreateSwapchain_)(device, info, nullptr, out);
        if (r == VK_SUCCESS) {
            swapchainHooked_ = true;
        }
        return r;
    }
    swapchainHooked_ = false;
    return ::vkCreateSwapchainKHR(device, info, nullptr, out);
}

VkResult DlssRuntime::getSwapchainImagesKHR(VkDevice device, VkSwapchainKHR swapchain,
    uint32_t* count, VkImage* images) const {
    if (swapchainHooked_ && fnGetSwapchainImages_ != nullptr) {
        return reinterpret_cast<PFN_vkGetSwapchainImagesKHR>(fnGetSwapchainImages_)(
            device, swapchain, count, images);
    }
    return ::vkGetSwapchainImagesKHR(device, swapchain, count, images);
}

void DlssRuntime::destroySwapchainKHR(VkDevice device, VkSwapchainKHR swapchain) const {
    const bool hooked = swapchainHooked_;
    swapchainHooked_ = false;
    if (hooked && fnDestroySwapchain_ != nullptr) {
        reinterpret_cast<PFN_vkDestroySwapchainKHR>(fnDestroySwapchain_)(device, swapchain, nullptr);
        return;
    }
    ::vkDestroySwapchainKHR(device, swapchain, nullptr);
}

VkResult DlssRuntime::acquireNextImageKHR(VkDevice device, VkSwapchainKHR swapchain,
    uint64_t timeout, VkSemaphore semaphore, VkFence fence, uint32_t* index) const {
    if (swapchainHooked_ && fnAcquireNextImage_ != nullptr) {
        return reinterpret_cast<PFN_vkAcquireNextImageKHR>(fnAcquireNextImage_)(
            device, swapchain, timeout, semaphore, fence, index);
    }
    return ::vkAcquireNextImageKHR(device, swapchain, timeout, semaphore, fence, index);
}

VkResult DlssRuntime::queuePresentKHR(VkQueue queue, const VkPresentInfoKHR* info) const {
    // Always present through the interposer proxy once Streamline is attached:
    // sl.common's presentCommon() must observe every present in manual hooking
    // (ProgrammingGuideManualHooking.md section 2), and SR/RR evaluate reports
    // an error when it never runs. On a native (non-DLSS-G) swapchain the
    // DLSS-G present hook has no attached swapchain and leaves the present to
    // sl.common and the loader.
    if (slInitialized_ && deviceAttached_ && fnQueuePresent_ != nullptr) {
        return reinterpret_cast<PFN_vkQueuePresentKHR>(fnQueuePresent_)(queue, info);
    }
    return ::vkQueuePresentKHR(queue, info);
}

VkResult DlssRuntime::deviceWaitIdle(VkDevice device) const {
    if ((swapchainHooked_ || frameGenOptionsValid_) && fnDeviceWaitIdleHook_ != nullptr) {
        return reinterpret_cast<PFN_vkDeviceWaitIdle>(fnDeviceWaitIdleHook_)(device);
    }
    return ::vkDeviceWaitIdle(device);
}

bool DlssRuntime::submitFrameConstants(const DlssCameraParams& camera, uint32_t frameIndex) {
    if (!slInitialized_ || fnGetNewFrameToken_ == nullptr || fnSetConstants_ == nullptr) {
        return false;
    }
    using PFnNewToken = sl::Result(sl::FrameToken*&, const uint32_t*);
    auto tokenFn = reinterpret_cast<PFnNewToken*>(fnGetNewFrameToken_);
    sl::FrameToken* token = nullptr;
    sl::Result r = tokenFn(token, &frameIndex);
    if (r != sl::Result::eOk || token == nullptr) {
        return false;
    }
    const sl::ViewportHandle viewport(0);
    r = sl::Result::eOk;
    if (!setupStreamlineConstants(camera, *token, viewport, fnSetConstants_, r) ||
        r != sl::Result::eOk) {
        return false;
    }
    return true;
}

void DlssRuntime::maybeQueryFrameGenEstimate(const DlssFrameGenFrame& frame) {
    if (frameGenEstimateValid_ || fnDlssgGetState_ == nullptr) {
        return;
    }
    if (frame.outputWidth == 0 || frame.outputHeight == 0 || frame.renderWidth == 0 ||
        frame.renderHeight == 0 || frame.numBackBuffers == 0) {
        return;
    }
    using PFnGetState = sl::Result(const sl::ViewportHandle&, sl::DLSSGState&, const sl::DLSSGOptions*);
    auto getState = reinterpret_cast<PFnGetState*>(fnDlssgGetState_);
    sl::DLSSGOptions opts{};
    opts.mode = sl::DLSSGMode::eOff;
    opts.numFramesToGenerate = 1;
    opts.flags = sl::DLSSGFlags::eRequestVRAMEstimate;
    opts.numBackBuffers = frame.numBackBuffers;
    opts.mvecDepthWidth = frame.renderWidth;
    opts.mvecDepthHeight = frame.renderHeight;
    opts.colorWidth = frame.outputWidth;
    opts.colorHeight = frame.outputHeight;
    opts.colorBufferFormat = static_cast<uint32_t>(frame.colorFormat);
    opts.mvecBufferFormat = static_cast<uint32_t>(frame.mvecFormat);
    opts.depthBufferFormat = static_cast<uint32_t>(frame.depthFormat);
    if (frame.hudlessFormat != VK_FORMAT_UNDEFINED) {
        opts.hudLessBufferFormat = static_cast<uint32_t>(frame.hudlessFormat);
    }
    if (frame.uiFormat != VK_FORMAT_UNDEFINED) {
        opts.uiBufferFormat = static_cast<uint32_t>(frame.uiFormat);
    }
    sl::DLSSGState st{};
    const sl::ViewportHandle viewport(0);
    const sl::Result r = getState(viewport, st, &opts);
    if (r != sl::Result::eOk) {
        ++dgStateErrors_;
        if (dgStateErrors_ <= 3u) {
            std::printf("[dlssg] startup state query failed: %s (%d)\n",
                sl::getResultAsStr(r), static_cast<int>(r));
        }
        return;
    }
    frameGenEstimateValid_ = true;
    frameGenMaxFrames_ = std::max(1u, st.numFramesToGenerateMax);
    frameGenDynamicSupported_ = (st.bIsDynamicMFGSupported == sl::Boolean::eTrue);
    frameGenMinDim_ = st.minWidthOrHeight;
    frameGenStateText_ = dlssgStatusText(static_cast<uint32_t>(st.status));
    std::printf("[dlssg] state: maxFramesToGenerate=%u (%ux max) dynamicMFG=%s vramEstimate=%.1f MiB minWidthOrHeight=%u status=%s\n",
        frameGenMaxFrames_, frameGenMaxFrames_ + 1u,
        frameGenDynamicSupported_ ? "supported" : "unsupported",
        static_cast<double>(st.estimatedVRAMUsageInBytes) / (1024.0 * 1024.0),
        st.minWidthOrHeight, frameGenStateText_.c_str());
}

void DlssRuntime::clearFrameGenTags() {
    if (!frameGenTagsSet_ || fnSetTagForFrame_ == nullptr || fnGetNewFrameToken_ == nullptr) {
        frameGenTagsSet_ = false;
        return;
    }
    using PFnNewToken = sl::Result(sl::FrameToken*&, const uint32_t*);
    auto tokenFn = reinterpret_cast<PFnNewToken*>(fnGetNewFrameToken_);
    sl::FrameToken* token = nullptr;
    if (tokenFn(token, &frameGenTaggedFrameIndex_) != sl::Result::eOk || token == nullptr) {
        frameGenTagsSet_ = false;
        return;
    }
    sl::ResourceTag nullTags[4] = {
        sl::ResourceTag(nullptr, sl::kBufferTypeDepth, sl::ResourceLifecycle::eValidUntilPresent),
        sl::ResourceTag(nullptr, sl::kBufferTypeMotionVectors, sl::ResourceLifecycle::eValidUntilPresent),
        sl::ResourceTag(nullptr, sl::kBufferTypeHUDLessColor, sl::ResourceLifecycle::eValidUntilPresent),
        sl::ResourceTag(nullptr, sl::kBufferTypeUIColorAndAlpha, sl::ResourceLifecycle::eValidUntilPresent),
    };
    using PFnSetTag = sl::Result(const sl::FrameToken&, const sl::ViewportHandle&, const sl::ResourceTag*, uint32_t, sl::CommandBuffer*);
    auto setTag = reinterpret_cast<PFnSetTag*>(fnSetTagForFrame_);
    const sl::ViewportHandle viewport(0);
    setTag(*token, viewport, nullTags, 4u, nullptr);
    frameGenTagsSet_ = false;
}

bool DlssRuntime::submitFrameGen(const DlssFrameGenFrame& frame) {
    if (!frameGenerationReady()) {
        return false;
    }
    using PFnNewToken = sl::Result(sl::FrameToken*&, const uint32_t*);
    auto tokenFn = reinterpret_cast<PFnNewToken*>(fnGetNewFrameToken_);
    sl::FrameToken* token = nullptr;
    if (tokenFn == nullptr || tokenFn(token, &frame.frameIndex) != sl::Result::eOk || token == nullptr) {
        return false;
    }
    maybeQueryFrameGenEstimate(frame);
    const sl::ViewportHandle viewport(0);
    const bool wantActive = frame.active && frame.depth != VK_NULL_HANDLE &&
        frame.depthView != VK_NULL_HANDLE && frame.mvec != VK_NULL_HANDLE &&
        frame.mvecView != VK_NULL_HANDLE && frame.renderWidth > 0 && frame.renderHeight > 0 &&
        frame.outputWidth > 0 && frame.outputHeight > 0 && frame.numBackBuffers > 0;
    sl::DLSSGMode mode = sl::DLSSGMode::eOff;
    uint32_t n = 1u;
    if (wantActive) {
        if (frame.dynamic && frameGenDynamicSupported_) {
            mode = sl::DLSSGMode::eDynamic;
            n = 1u;
        } else {
            mode = sl::DLSSGMode::eOn;
            n = std::clamp(frame.numFramesToGenerate, 1u, std::max(1u, frameGenMaxFrames_));
        }
    }
    const bool haveHudless = wantActive && frame.hudless != VK_NULL_HANDLE &&
        frame.hudlessView != VK_NULL_HANDLE;
    const bool haveUi = haveHudless && frame.ui != VK_NULL_HANDLE && frame.uiView != VK_NULL_HANDLE;
    const bool haveUiImage = wantActive && frame.ui != VK_NULL_HANDLE && frame.uiView != VK_NULL_HANDLE;

    using PFnSetOpts = sl::Result(const sl::ViewportHandle&, const sl::DLSSGOptions&);
    auto setOpts = reinterpret_cast<PFnSetOpts*>(fnDlssgSetOptions_);
    const bool optionsChanged = !frameGenOptionsValid_ ||
        frameGenOptMode_ != static_cast<uint32_t>(mode) || frameGenOptFrames_ != n ||
        frameGenOptBackBuffers_ != frame.numBackBuffers ||
        frameGenOptRenderW_ != frame.renderWidth || frameGenOptRenderH_ != frame.renderHeight ||
        frameGenOptOutputW_ != frame.outputWidth || frameGenOptOutputH_ != frame.outputHeight ||
        frameGenOptColorFormat_ != static_cast<uint32_t>(frame.colorFormat) ||
        frameGenOptUiRecomp_ != haveUi || frameGenOptHudless_ != haveHudless ||
        frameGenOptUi_ != haveUiImage;
    if (optionsChanged) {
        sl::DLSSGOptions opts{};
        opts.mode = mode;
        opts.numFramesToGenerate = n;
        opts.flags = sl::DLSSGFlags::eRetainResourcesWhenOff;
        opts.numBackBuffers = frame.numBackBuffers;
        opts.mvecDepthWidth = frame.renderWidth;
        opts.mvecDepthHeight = frame.renderHeight;
        opts.colorWidth = frame.outputWidth;
        opts.colorHeight = frame.outputHeight;
        opts.colorBufferFormat = static_cast<uint32_t>(frame.colorFormat);
        opts.mvecBufferFormat = static_cast<uint32_t>(frame.mvecFormat);
        opts.depthBufferFormat = static_cast<uint32_t>(frame.depthFormat);
        if (frame.hudlessFormat != VK_FORMAT_UNDEFINED) {
            opts.hudLessBufferFormat = static_cast<uint32_t>(frame.hudlessFormat);
        }
        if (frame.uiFormat != VK_FORMAT_UNDEFINED) {
            opts.uiBufferFormat = static_cast<uint32_t>(frame.uiFormat);
        }
        opts.queueParallelismMode = sl::DLSSGQueueParallelismMode::eBlockPresentingClientQueue;
        opts.enableUserInterfaceRecomposition = haveUi ? sl::Boolean::eTrue : sl::Boolean::eFalse;
        opts.onErrorCallback = &slDlssgApiErrorCallback;
        const sl::Result r = setOpts(viewport, opts);
        if (r != sl::Result::eOk) {
            ++dgSetOptionsErrors_;
            if (dgSetOptionsErrors_ <= 3u || (dgSetOptionsErrors_ % 120u) == 0u) {
                std::printf("[dlssg] slDLSSGSetOptions(%s, %ux) failed: %s (%d)\n",
                    sl::getDLSSGModeAsStr(mode), n + 1u, sl::getResultAsStr(r), static_cast<int>(r));
            }
            return false;
        }
        frameGenOptionsValid_ = true;
        frameGenOptMode_ = static_cast<uint32_t>(mode);
        frameGenOptFrames_ = n;
        frameGenOptBackBuffers_ = frame.numBackBuffers;
        frameGenOptRenderW_ = frame.renderWidth;
        frameGenOptRenderH_ = frame.renderHeight;
        frameGenOptOutputW_ = frame.outputWidth;
        frameGenOptOutputH_ = frame.outputHeight;
        frameGenOptColorFormat_ = static_cast<uint32_t>(frame.colorFormat);
        frameGenOptUiRecomp_ = haveUi;
        frameGenOptHudless_ = haveHudless;
        frameGenOptUi_ = haveUiImage;
        if (wantActive) {
            std::printf("[dlssg] options: mode=%s numFramesToGenerate=%u (%ux presented) hudless=%d ui=%d recomposition=%d %ux%u -> %ux%u\n",
                sl::getDLSSGModeAsStr(mode), n, n + 1u, haveHudless ? 1 : 0, haveUi ? 1 : 0,
                haveUi ? 1 : 0, frame.renderWidth, frame.renderHeight,
                frame.outputWidth, frame.outputHeight);
        } else {
            std::printf("[dlssg] options: mode=eOff (resources retained)\n");
        }
    }
    if (!wantActive) {
        return false;
    }
    auto makeTex = [](VkImage image, VkImageView view, VkFormat format, uint32_t usage,
                       uint32_t w, uint32_t h, VkImageLayout layout) -> sl::Resource {
        sl::Resource resource{};
        resource.type = sl::ResourceType::eTex2d;
        resource.native = reinterpret_cast<void*>(image);
        resource.view = reinterpret_cast<void*>(view);
        resource.state = static_cast<uint32_t>(layout);
        resource.width = w;
        resource.height = h;
        resource.nativeFormat = static_cast<uint32_t>(format);
        resource.mipLevels = 1;
        resource.arrayLayers = 1;
        resource.usage = usage;
        return resource;
    };
    const sl::Extent inputExtent{0, 0, frame.renderWidth, frame.renderHeight};
    const sl::Extent outputExtent{0, 0, frame.outputWidth, frame.outputHeight};
    sl::Resource depth = makeTex(frame.depth, frame.depthView, frame.depthFormat, frame.depthUsage,
        frame.renderWidth, frame.renderHeight, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    sl::Resource mvec = makeTex(frame.mvec, frame.mvecView, frame.mvecFormat, frame.mvecUsage,
        frame.renderWidth, frame.renderHeight, VK_IMAGE_LAYOUT_GENERAL);
    sl::Resource hudless{};
    sl::Resource ui{};
    if (haveHudless) {
        hudless = makeTex(frame.hudless, frame.hudlessView, frame.hudlessFormat, frame.hudlessUsage,
            frame.outputWidth, frame.outputHeight, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }
    if (haveUi) {
        ui = makeTex(frame.ui, frame.uiView, frame.uiFormat, frame.uiUsage,
            frame.outputWidth, frame.outputHeight, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }
    uint32_t tagCount = 2u;
    if (haveHudless) {
        tagCount = 3u;
    }
    if (haveUi) {
        tagCount = 4u;
    }
    sl::ResourceTag packedTags[4] = {
        sl::ResourceTag(&depth, sl::kBufferTypeDepth, sl::ResourceLifecycle::eValidUntilPresent, &inputExtent),
        sl::ResourceTag(&mvec, sl::kBufferTypeMotionVectors, sl::ResourceLifecycle::eValidUntilPresent, &inputExtent),
        sl::ResourceTag(&hudless, sl::kBufferTypeHUDLessColor, sl::ResourceLifecycle::eValidUntilPresent, &outputExtent),
        sl::ResourceTag(&ui, sl::kBufferTypeUIColorAndAlpha, sl::ResourceLifecycle::eValidUntilPresent, &outputExtent),
    };
    using PFnSetTag = sl::Result(const sl::FrameToken&, const sl::ViewportHandle&, const sl::ResourceTag*, uint32_t, sl::CommandBuffer*);
    auto setTag = reinterpret_cast<PFnSetTag*>(fnSetTagForFrame_);
    const sl::Result tagRes = setTag(*token, viewport, packedTags, tagCount,
        reinterpret_cast<sl::CommandBuffer*>(frame.cmd));
    if (tagRes != sl::Result::eOk) {
        ++dgStateErrors_;
        if (dgStateErrors_ <= 3u || (dgStateErrors_ % 120u) == 0u) {
            std::printf("[dlssg] slSetTagForFrame failed: %s (%d)\n",
                sl::getResultAsStr(tagRes), static_cast<int>(tagRes));
        }
        return false;
    }
    frameGenTagsSet_ = true;
    frameGenTaggedFrameIndex_ = frame.frameIndex;
    dgActivatedOnce_ = true;
    resourcesReleased_ = false;
    ++frameGenActiveFrames_;
    return true;
}

DlssFrameGenStatus DlssRuntime::pollFrameGen(bool submitted) {
    DlssFrameGenStatus out{};
    if (!slInitialized_ || !deviceAttached_ || fnDlssgGetState_ == nullptr || !dgAdapterSupported_) {
        return out;
    }
    // Polling before DLSS-G has ever presented (frame generation off) has no
    // useful counters and the plugin warns that slDLSSGGetState is only valid
    // on its present thread once a hooked swapchain is presenting.
    if (!submitted && !dgActivatedOnce_) {
        return out;
    }
    using PFnGetState = sl::Result(const sl::ViewportHandle&, sl::DLSSGState&, const sl::DLSSGOptions*);
    auto getState = reinterpret_cast<PFnGetState*>(fnDlssgGetState_);
    sl::DLSSGState st{};
    const sl::ViewportHandle viewport(0);
    const sl::Result r = getState(viewport, st, nullptr);
    if (r != sl::Result::eOk) {
        ++dgStateErrors_;
        if (dgStateErrors_ <= 3u || (dgStateErrors_ % 300u) == 0u) {
            std::printf("[dlssg] slDLSSGGetState failed: %s (%d)\n",
                sl::getResultAsStr(r), static_cast<int>(r));
        }
        return out;
    }
    out.queried = true;
    out.ok = true;
    out.status = static_cast<uint32_t>(st.status);
    out.framesPresented = st.numFramesActuallyPresented;
    out.framesToGenerateMax = st.numFramesToGenerateMax;
    out.dynamicSupported = (st.bIsDynamicMFGSupported == sl::Boolean::eTrue);
    out.minWidthOrHeight = st.minWidthOrHeight;
    out.vramBytes = st.estimatedVRAMUsageInBytes;
    frameGenMaxFrames_ = std::max(1u, st.numFramesToGenerateMax);
    frameGenDynamicSupported_ = out.dynamicSupported;
    frameGenMinDim_ = st.minWidthOrHeight;
    frameGenLastFrames_ = st.numFramesActuallyPresented;
    frameGenStateText_ = dlssgStatusText(out.status);
    if (submitted) {
        frameGenPresentedTotal_ += st.numFramesActuallyPresented;
        ++frameGenPresentCalls_;
    }
    if (st.status != sl::DLSSGStatus::eOk) {
        ++dgStatusErrors_;
        if (dgStatusErrors_ <= 3u || (dgStatusErrors_ % 120u) == 0u) {
            std::printf("[dlssg] runtime status=%s (framesPresented=%u)\n",
                frameGenStateText_.c_str(), st.numFramesActuallyPresented);
        }
    }
    return out;
}

bool DlssRuntime::ensureReflexOptions(bool lowLatency) {
    if (!reflexReady() || fnReflexSetOptions_ == nullptr) {
        return false;
    }
    if (reflexOptionsSet_ && reflexLowLatencyWanted_ == lowLatency) {
        return true;
    }
    sl::ReflexOptions opts{};
    opts.mode = lowLatency ? sl::ReflexMode::eLowLatency : sl::ReflexMode::eOff;
    opts.frameLimitUs = 0;
    using PFnSetOpts = sl::Result(const sl::ReflexOptions&);
    auto setOpts = reinterpret_cast<PFnSetOpts*>(fnReflexSetOptions_);
    const sl::Result r = setOpts(opts);
    if (r != sl::Result::eOk) {
        std::printf("[reflex] slReflexSetOptions failed: %s\n", sl::getResultAsStr(r));
        return false;
    }
    reflexOptionsSet_ = true;
    reflexLowLatencyWanted_ = lowLatency;
    std::printf("[reflex] options applied: mode=%s\n", lowLatency ? "low-latency" : "off");
    return true;
}

bool DlssRuntime::reflexSleep(uint32_t frameIndex) {
    if (fnReflexSleep_ == nullptr || fnGetNewFrameToken_ == nullptr) {
        return false;
    }
    using PFnNewToken = sl::Result(sl::FrameToken*&, const uint32_t*);
    auto tokenFn = reinterpret_cast<PFnNewToken*>(fnGetNewFrameToken_);
    sl::FrameToken* token = nullptr;
    if (tokenFn(token, &frameIndex) != sl::Result::eOk || token == nullptr) {
        return false;
    }
    using PFnSleep = sl::Result(const sl::FrameToken&);
    return reinterpret_cast<PFnSleep*>(fnReflexSleep_)(*token) == sl::Result::eOk;
}

bool DlssRuntime::pclMarker(DlssPclMarker marker, uint32_t frameIndex) {
    if (fnPclSetMarker_ == nullptr || fnGetNewFrameToken_ == nullptr) {
        return false;
    }
    using PFnNewToken = sl::Result(sl::FrameToken*&, const uint32_t*);
    auto tokenFn = reinterpret_cast<PFnNewToken*>(fnGetNewFrameToken_);
    sl::FrameToken* token = nullptr;
    if (tokenFn(token, &frameIndex) != sl::Result::eOk || token == nullptr) {
        return false;
    }
    using PFnMarker = sl::Result(sl::PCLMarker, const sl::FrameToken&);
    return reinterpret_cast<PFnMarker*>(fnPclSetMarker_)(
        static_cast<sl::PCLMarker>(marker), *token) == sl::Result::eOk;
}
