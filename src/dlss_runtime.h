// NVIDIA Streamline / DLSS Super Resolution runtime (Vulkan, manual hooking).
//
// The engine renders with raw Vulkan and never routes its Vulkan calls through
// the Streamline interposer proxies, so we use Streamline's "manual hooking"
// mode: slInit() before instance creation, slGetFeatureRequirements() to add
// the NGX-required device extensions, slSetVulkanInfo() once the device
// exists, then per-frame slSetConstants + slEvaluateFeature with local
// resource tags. Everything degrades to native TAA if any step fails.
//
// DLSS Frame Generation (DLSS-G, "MFG") and Reflex extend the same manual
// hooking path: the interposer's Vulkan hook proxies for swapchain
// create/get-images/destroy, acquire, present and device-wait-idle are fetched
// from sl.interposer.dll and used by the presenter; per-frame DLSS-G inputs
// (depth, motion vectors, HUD-less scene color, UI color+alpha) are tagged
// with slSetTagForFrame() and DLSS-G runs inside the present hook. Reflex
// options, sleep and PCL markers are driven from the same per-frame path.
#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <string>
#include <vector>

struct DlssCameraParams {
    // glm::mat4 memory layout: m[col * 4 + row] (column-major 16 floats).
    float view[16] = {0};
    float prevView[16] = {0};
    // Unjittered projection in the Vulkan clip convention (RH_ZO, Y-down).
    float proj[16] = {0};
    float prevProj[16] = {0};
    float jitterX = 0.0f; // pixel-space camera jitter applied this frame
    float jitterY = 0.0f;
    float cameraPos[3] = {0.0f, 0.0f, 0.0f};
    float cameraUp[3] = {0.0f, 1.0f, 0.0f};
    float cameraRight[3] = {1.0f, 0.0f, 0.0f};
    float cameraForward[3] = {0.0f, 0.0f, -1.0f};
    float nearZ = 0.1f;
    float farZ = 1000.0f;
    float fovY = 0.8f;
    float aspect = 1.0f;
    bool reset = false;
};

struct DlssFrameResources {
    uint32_t frameIndex = 0;
    // Internal render extent (G-buffer / composite resolution).
    uint32_t renderWidth = 0;
    uint32_t renderHeight = 0;
    // Final output extent (swapchain / DLSS output resolution).
    uint32_t outputWidth = 0;
    uint32_t outputHeight = 0;
    // Preset string: "dlaa" | "quality" | "balanced" | "performance" | "ultra".
    std::string preset = "dlaa";
    VkImage colorIn = VK_NULL_HANDLE;
    VkImageView colorInView = VK_NULL_HANDLE;
    VkFormat colorInFormat = VK_FORMAT_UNDEFINED;
    uint32_t colorInUsage = 0;
    VkImage colorOut = VK_NULL_HANDLE;
    VkImageView colorOutView = VK_NULL_HANDLE;
    VkFormat colorOutFormat = VK_FORMAT_UNDEFINED;
    uint32_t colorOutUsage = 0;
    VkImage depth = VK_NULL_HANDLE;
    VkImageView depthView = VK_NULL_HANDLE;
    VkFormat depthFormat = VK_FORMAT_UNDEFINED;
    uint32_t depthUsage = 0;
    VkImage mvec = VK_NULL_HANDLE;
    VkImageView mvecView = VK_NULL_HANDLE;
    VkFormat mvecFormat = VK_FORMAT_UNDEFINED;
    uint32_t mvecUsage = 0;
    // DLSS Ray Reconstruction guides (render extent). Optional: only read when
    // evaluateRayReconstruction() is called.
    VkImage normalRough = VK_NULL_HANDLE; // xyz = world normal, w = linear roughness
    VkImageView normalRoughView = VK_NULL_HANDLE;
    VkFormat normalRoughFormat = VK_FORMAT_UNDEFINED;
    uint32_t normalRoughUsage = 0;
    VkImage diffuseAlbedo = VK_NULL_HANDLE;
    VkImageView diffuseAlbedoView = VK_NULL_HANDLE;
    VkFormat diffuseAlbedoFormat = VK_FORMAT_UNDEFINED;
    uint32_t diffuseAlbedoUsage = 0;
    VkImage specularAlbedo = VK_NULL_HANDLE;
    VkImageView specularAlbedoView = VK_NULL_HANDLE;
    VkFormat specularAlbedoFormat = VK_FORMAT_UNDEFINED;
    uint32_t specularAlbedoUsage = 0;
    VkImage specularHitDistance = VK_NULL_HANDLE;
    VkImageView specularHitDistanceView = VK_NULL_HANDLE;
    VkFormat specularHitDistanceFormat = VK_FORMAT_UNDEFINED;
    uint32_t specularHitDistanceUsage = 0;
    DlssCameraParams camera{};
};

// Per-frame DLSS Frame Generation inputs, filled by the presenter after the
// scene is rendered and submitted before vkQueueSubmit/present.
struct DlssFrameGenFrame {
    uint32_t frameIndex = 0;
    bool active = false;              // FG should interpolate this frame
    bool dynamic = false;             // request Dynamic MFG (fixed fallback)
    uint32_t numFramesToGenerate = 1; // 1..6x: 2x=1, 3x=2, 4x=3, 6x=5
    uint32_t numBackBuffers = 0;
    uint32_t renderWidth = 0;         // depth + motion vector extent
    uint32_t renderHeight = 0;
    uint32_t outputWidth = 0;         // backbuffer extent
    uint32_t outputHeight = 0;
    VkFormat colorFormat = VK_FORMAT_UNDEFINED;
    VkFormat mvecFormat = VK_FORMAT_UNDEFINED;
    VkFormat depthFormat = VK_FORMAT_UNDEFINED;
    VkFormat hudlessFormat = VK_FORMAT_UNDEFINED;
    VkFormat uiFormat = VK_FORMAT_UNDEFINED;
    VkImage depth = VK_NULL_HANDLE;
    VkImageView depthView = VK_NULL_HANDLE;
    uint32_t depthUsage = 0;
    VkImage mvec = VK_NULL_HANDLE;
    VkImageView mvecView = VK_NULL_HANDLE;
    uint32_t mvecUsage = 0;
    VkImage hudless = VK_NULL_HANDLE; // scene color before UI
    VkImageView hudlessView = VK_NULL_HANDLE;
    uint32_t hudlessUsage = 0;
    VkImage ui = VK_NULL_HANDLE;      // premultiplied UI color + alpha
    VkImageView uiView = VK_NULL_HANDLE;
    uint32_t uiUsage = 0;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
};

struct DlssFrameGenStatus {
    bool queried = false;
    bool ok = false;
    uint32_t status = 0;
    uint32_t framesPresented = 0; // frames presented since previous poll
    uint32_t framesToGenerateMax = 0;
    bool dynamicSupported = false;
    uint32_t minWidthOrHeight = 0;
    uint64_t vramBytes = 0;
};

// PCL latency markers (values match sl::PCLMarker).
enum class DlssPclMarker : uint32_t {
    SimulationStart = 0,
    SimulationEnd = 1,
    RenderSubmitStart = 2,
    RenderSubmitEnd = 3,
    PresentStart = 4,
    PresentEnd = 5,
};

class DlssRuntime {
public:
    // Must be called before Vulkan instance creation. Locates sl.interposer.dll,
    // loads it, calls slInit (manual hooking + DLSS feature) and queries the
    // extension requirements needed before vkCreateInstance / vkCreateDevice.
    bool preInit(const std::string& sdkDirHint);
    void shutdown();

    bool preInitDone() const { return slInitialized_; }
    const std::vector<std::string>& requiredInstanceExtensions() const { return instanceExts_; }
    const std::vector<std::string>& requiredDeviceExtensions() const { return deviceExts_; }

    // After physical device selection: checks slIsFeatureSupported on this GPU.
    bool checkAdapter(VkPhysicalDevice physicalDevice);
    // After device creation: slSetVulkanInfo + feature function resolution.
    bool attachDevice(VkInstance instance, VkPhysicalDevice physicalDevice, VkDevice device,
                      uint32_t queueFamily, uint32_t queueIndex);

    bool ready() const;
    bool featureSupported() const { return adapterSupported_; }
    bool deviceAttached() const { return deviceAttached_; }
    bool featureLoaded() const { return featureLoaded_; }
    const std::string& resolvedDir() const { return resolvedDir_; }

    // Queries Streamline (slDLSSGetOptimalSettings) for the exact internal
    // render extent of the given preset at the given output resolution.
    // Falls back to the documented DLSS render-scale ratios when the query is
    // unavailable. Returns false (and leaves outputs untouched) when DLSS is off.
    bool optimalRenderSize(uint32_t outputWidth, uint32_t outputHeight,
        const std::string& preset, uint32_t& renderWidth, uint32_t& renderHeight) const;
    // True when the DLSS 5 Neural Rendering plugin (sl.dlss_nr.dll) was found.
    bool dlssNrPluginPresent() const { return dlssNrPluginPresent_; }
    // True when the DLSS Ray Reconstruction plugin (sl.dlss_d.dll) was found.
    bool dlssRrPluginPresent() const { return dlssRrPluginPresent_; }
    // Ray Reconstruction is usable when the plugin loaded, the adapter reports
    // support and slDLSSDSetOptions resolved.
    bool rayReconstructionReady() const {
        return slInitialized_ && deviceAttached_ && rrAdapterSupported_ && rrFeatureLoaded_ &&
               fnDlssdSetOptions_ != nullptr;
    }
    bool rayReconstructionSupported() const { return rrAdapterSupported_; }
    bool rayReconstructionFeatureLoaded() const { return rrFeatureLoaded_; }
    const std::string& rayReconstructionStatus() const { return rrStatus_; }
    // Queries slDLSSDGetOptimalSettings for the render extent of the preset.
    // Falls back to optimalRenderSize() when the RR query is unavailable.
    bool rayReconstructionOptimalRenderSize(uint32_t outputWidth, uint32_t outputHeight,
        const std::string& preset, uint32_t& renderWidth, uint32_t& renderHeight) const;

    // Per-frame DLSS Super Resolution evaluation. colorIn/depth/mvec are at the
    // render extent; colorOut is at the output extent. Returns true when DLSS
    // wrote colorOut this frame; on any failure the caller must fall back.
    bool evaluate(VkCommandBuffer cmd, const DlssFrameResources& res);
    // Per-frame DLSS Ray Reconstruction evaluation. Requires the guide
    // resources in res (normal+roughness packed, diffuse albedo, specular
    // albedo, specular hit distance) at render extent. Returns true when RR
    // wrote colorOut this frame; the caller must fall back on false.
    bool evaluateRayReconstruction(VkCommandBuffer cmd, const DlssFrameResources& res);
    bool rayReconstructionLastOk() const { return rrLastOk_; }
    uint32_t rrEvaluateCount() const { return rrEvaluateOkCount_; }
    uint64_t rayReconstructionErrorCount() const { return rrErrorCount_; }
    // Releases the per-viewport DLSS feature resources (slFreeResources). Must be
    // called before render targets are destroyed (resize / scale change) while
    // the Vulkan device is still idle, and before slShutdown.
    void releaseResources();
    void invalidateOptions() { optionsDirty_ = true; }
    bool lastEvaluateOk() const { return lastOk_; }
    uint32_t evaluateCount() const { return evaluateOkCount_; }
    uint64_t lastErrorCount() const { return errorCount_; }

    // ---- DLSS Frame Generation (DLSS-G) + Reflex ----
    bool dlssGPluginPresent() const { return dlssgPluginPresent_; }
    bool reflexPluginPresent() const { return reflexPluginPresent_; }
    bool frameGenerationSupported() const { return dgAdapterSupported_; }
    bool frameGenerationFeatureLoaded() const { return dgFeatureLoaded_; }
    // Frame generation is usable when the plugin loaded, the adapter reported
    // support, the SL functions resolved and all Vulkan swapchain hook proxies
    // are available.
    bool frameGenerationReady() const;
    const std::string& frameGenerationStatus() const { return dgStatus_; }
    bool reflexReady() const;
    bool reflexSupported() const { return reflexAdapterSupported_; }
    const std::string& reflexStatus() const { return reflexStatus_; }
    uint32_t frameGenMaxFramesToGenerate() const { return frameGenMaxFrames_; }
    bool frameGenDynamicSupported() const { return frameGenDynamicSupported_; }
    // Device-creation requirements reported by slGetFeatureRequirements for
    // DLSS-G (Vulkan feature names that must be enabled before device creation).
    const std::vector<std::string>& frameGenFeatureNames12() const { return dgFeatures12_; }
    const std::vector<std::string>& frameGenFeatureNames13() const { return dgFeatures13_; }
    uint32_t frameGenGraphicsQueuesRequired() const { return dgGraphicsQueues_; }
    uint32_t frameGenComputeQueuesRequired() const { return dgComputeQueues_; }
    uint32_t frameGenOpticalFlowQueuesRequired() const { return dgOpticalFlowQueues_; }

    // Vulkan hook proxies from sl.interposer.dll (manual hooking). Instance
    // hooks resolve right after instance creation; device hooks resolve inside
    // attachDevice(). Every wrapper falls back to the loader entry point when
    // the corresponding proxy is unavailable.
    bool resolveInstanceHooks(VkInstance instance);
    bool instanceHooksReady() const {
        return fnCreateWin32Surface_ != nullptr && fnDestroySurface_ != nullptr;
    }
    void* createWin32SurfaceFn() const { return fnCreateWin32Surface_; }
    void* destroySurfaceFn() const { return fnDestroySurface_; }
    // The interposer records surface-to-HWND when the surface is created via
    // its vkCreateWin32SurfaceKHR proxy, which DLSS-G needs to find the window
    // (focus checks and swapchain attachment). Only valid after attachDevice().
    bool surfaceHookReady() const {
        return fnCreateWin32Surface_ != nullptr && fnDestroySurface_ != nullptr;
    }
    VkResult createWin32SurfaceKHR(VkInstance instance, void* hinstance, void* hwnd,
        VkSurfaceKHR* out) const;
    void destroySurfaceKHR(VkInstance instance, VkSurfaceKHR surface) const;
    // Manual hooking: DLSS-G only attaches to a swapchain created through its
    // proxy. The host announces whether the next swapchain should be hooked so
    // the proxy is used on the first creation after frame generation is turned
    // on, before slDLSSGSetOptions has run for that swapchain.
    void setFrameGenSwapchainWanted(bool wanted) const { frameGenSwapchainWanted_ = wanted; }
    bool swapchainHooked() const { return swapchainHooked_; }
    VkResult createSwapchainKHR(VkDevice device, const VkSwapchainCreateInfoKHR* info,
        VkSwapchainKHR* out) const;
    VkResult getSwapchainImagesKHR(VkDevice device, VkSwapchainKHR swapchain,
        uint32_t* count, VkImage* images) const;
    void destroySwapchainKHR(VkDevice device, VkSwapchainKHR swapchain) const;
    VkResult acquireNextImageKHR(VkDevice device, VkSwapchainKHR swapchain, uint64_t timeout,
        VkSemaphore semaphore, VkFence fence, uint32_t* index) const;
    VkResult queuePresentKHR(VkQueue queue, const VkPresentInfoKHR* info) const;
    VkResult deviceWaitIdle(VkDevice device) const;

    // Per-frame camera constants when frame generation is active without a
    // DLSS Super Resolution / Ray Reconstruction evaluate call this frame.
    bool submitFrameConstants(const DlssCameraParams& camera, uint32_t frameIndex);

    // Frame generation control: called on the presenting thread before
    // vkQueueSubmit. Applies options on change and tags the frame's depth,
    // motion-vector, HUD-less and UI resources. Returns true when frame
    // generation is active for this frame.
    bool submitFrameGen(const DlssFrameGenFrame& frame);
    // Called on the presenting thread after vkQueuePresentKHR. `submitted`
    // says whether the present just issued had frame generation active.
    DlssFrameGenStatus pollFrameGen(bool submitted);
    uint32_t frameGenLastNumFrames() const { return frameGenLastFrames_; }
    uint64_t frameGenPresentedTotal() const { return frameGenPresentedTotal_; }
    uint32_t frameGenPresentCalls() const { return frameGenPresentCalls_; }
    uint32_t frameGenActiveFrames() const { return frameGenActiveFrames_; }
    const std::string& lastFrameGenStateText() const { return frameGenStateText_; }

    // Reflex: applies low-latency options (idempotent), sleeps once per frame
    // where the renderer would block, and posts PCL latency markers.
    bool ensureReflexOptions(bool lowLatency);
    bool reflexSleep(uint32_t frameIndex);
    bool pclMarker(DlssPclMarker marker, uint32_t frameIndex);

    const std::string& statusLine() const { return status_; }
    std::string versionSummary() const { return versionSummary_; }
    void printSummary(const char* tag) const;

private:
    void setStatus(const std::string& text);
    void clearFrameGenTags();
    void maybeQueryFrameGenEstimate(const DlssFrameGenFrame& frame);

    void* interposerModule_ = nullptr;
    bool slInitialized_ = false;
    bool featureLoaded_ = false;
    bool adapterChecked_ = false;
    bool adapterSupported_ = false;
    bool deviceAttached_ = false;
    bool optionsDirty_ = true;
    bool lastOk_ = false;
    bool evaluateFailedLogged_ = false;
    uint32_t evaluateOkCount_ = 0;
    uint64_t errorCount_ = 0;
    uint32_t optionWidth_ = 0;
    uint32_t optionHeight_ = 0;
    uint32_t optionOutputWidth_ = 0;
    uint32_t optionOutputHeight_ = 0;
    std::string optionPreset_;
    bool dlssNrPluginPresent_ = false;
    bool dlssRrPluginPresent_ = false;
    bool dlssgPluginPresent_ = false;
    bool reflexPluginPresent_ = false;
    bool pclPluginPresent_ = false;
    bool rrAdapterSupported_ = false;
    bool rrFeatureLoaded_ = false;
    bool rrLastOk_ = false;
    uint32_t rrEvaluateOkCount_ = 0;
    uint64_t rrErrorCount_ = 0;
    std::string rrStatus_ = "DLSS Ray Reconstruction not checked";
    bool dgAdapterSupported_ = false;
    bool dgFeatureLoaded_ = false;
    bool dgActivatedOnce_ = false;
    std::string dgStatus_ = "DLSS Frame Generation not checked";
    std::vector<std::string> dgFeatures12_;
    std::vector<std::string> dgFeatures13_;
    uint32_t dgGraphicsQueues_ = 0;
    uint32_t dgComputeQueues_ = 0;
    uint32_t dgOpticalFlowQueues_ = 0;
    uint32_t dgRequirementFlags_ = 0;
    bool reflexAdapterSupported_ = false;
    bool reflexFeatureLoaded_ = false;
    bool pclAdapterSupported_ = false;
    std::string reflexStatus_ = "NVIDIA Reflex not checked";
    bool reflexOptionsSet_ = false;
    bool reflexLowLatencyWanted_ = false;
    std::string resolvedDir_;
    std::string status_ = "DLSS runtime not started";
    std::string versionSummary_;

    // Resolved Streamline entry points (kept as void* so this header does not
    // depend on the Streamline SDK headers).
    void* fnInit_ = nullptr;
    void* fnShutdown_ = nullptr;
    void* fnSetVulkanInfo_ = nullptr;
    void* fnGetFeatureRequirements_ = nullptr;
    void* fnGetFeatureFunction_ = nullptr;
    void* fnGetFeatureVersion_ = nullptr;
    void* fnIsFeatureSupported_ = nullptr;
    void* fnIsFeatureLoaded_ = nullptr;
    void* fnGetNewFrameToken_ = nullptr;
    void* fnSetConstants_ = nullptr;
    void* fnEvaluateFeature_ = nullptr;
    void* fnDlssSetOptions_ = nullptr;
    void* fnDlssOptimalSettings_ = nullptr;
    void* fnFreeResources_ = nullptr;
    void* fnDlssdSetOptions_ = nullptr;
    void* fnDlssdOptimalSettings_ = nullptr;
    void* fnSetTagForFrame_ = nullptr;
    void* fnDlssgSetOptions_ = nullptr;
    void* fnDlssgGetState_ = nullptr;
    void* fnReflexSetOptions_ = nullptr;
    void* fnReflexSleep_ = nullptr;
    void* fnReflexGetState_ = nullptr;
    void* fnPclSetMarker_ = nullptr;
    bool resourcesReleased_ = true;

    // sl.interposer.dll proc-address exports + Vulkan hook proxies.
    void* slInstanceProcAddr_ = nullptr;
    void* slDeviceProcAddr_ = nullptr;
    void* fnCreateWin32Surface_ = nullptr;
    void* fnDestroySurface_ = nullptr;
    void* fnCreateSwapchain_ = nullptr;
    void* fnGetSwapchainImages_ = nullptr;
    void* fnDestroySwapchain_ = nullptr;
    void* fnAcquireNextImage_ = nullptr;
    void* fnQueuePresent_ = nullptr;
    void* fnDeviceWaitIdleHook_ = nullptr;

    // Frame generation option cache + statistics.
    bool frameGenOptionsValid_ = false;
    mutable bool frameGenSwapchainWanted_ = false;
    mutable bool swapchainHooked_ = false;
    uint32_t frameGenOptMode_ = 0;
    uint32_t frameGenOptFrames_ = 0;
    uint32_t frameGenOptBackBuffers_ = 0;
    uint32_t frameGenOptRenderW_ = 0;
    uint32_t frameGenOptRenderH_ = 0;
    uint32_t frameGenOptOutputW_ = 0;
    uint32_t frameGenOptOutputH_ = 0;
    uint32_t frameGenOptColorFormat_ = 0;
    bool frameGenOptUiRecomp_ = false;
    bool frameGenOptHudless_ = false;
    bool frameGenOptUi_ = false;
    bool frameGenTagsSet_ = false;
    uint32_t frameGenTaggedFrameIndex_ = 0;
    bool frameGenEstimateValid_ = false;
    uint32_t frameGenMaxFrames_ = 1;
    bool frameGenDynamicSupported_ = false;
    uint32_t frameGenMinDim_ = 0;
    uint32_t frameGenLastFrames_ = 0;
    uint64_t frameGenPresentedTotal_ = 0;
    uint32_t frameGenPresentCalls_ = 0;
    uint32_t frameGenActiveFrames_ = 0;
    uint32_t dgSetOptionsErrors_ = 0;
    uint32_t dgStateErrors_ = 0;
    uint32_t dgStatusErrors_ = 0;
    std::string frameGenStateText_;

    std::vector<std::string> instanceExts_;
    std::vector<std::string> deviceExts_;
};

DlssRuntime& dlssRuntime();
