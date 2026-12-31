#include "meshlet.h"
#include "first_person_hands.h"
#include "hitch_log.h"
#include "mesh_simplify.h"
#include "road_ribbon.h"
#include "material_profile.h"
#include "impact_audio.h"
#include "combat.h"
#include "traversal.h"
#include "decal.h"
#include "fidelity_chart.h"

#include "dlss_runtime.h"

#include <meshoptimizer.h>
#include <filesystem>

#include <glm/gtc/matrix_transform.hpp>

#include <stb_image.h>

#include <algorithm>
#include <functional>
#include <string_view>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstddef>
#include <cstring>
#include <fstream>
#include <future>
#include <limits>
#include <map>
#include <memory>
#include <stdexcept>
#include <vector>

static bool appendObjMesh(const std::string& path, const glm::mat4& xf, bool mirrorX,
                          std::vector<Vertex>& outVerts, std::vector<uint32_t>& outIndices,
                          float fingerCurlDeg = 0.0f);

namespace {

struct ToolFace {
    int axis = 0;       // the head runs along local x (0) or z (2)
    float sign = 1.0f;  // toward its working end
};

// A pick strikes with its narrower end, an axe or hammer with the one that reaches further out.
ToolFace toolFaceOf(const std::vector<Vertex>& vertices, bool pick) {
    float top = -1e9f;
    glm::vec2 lo(1e9f), hi(-1e9f);
    for (const Vertex& v : vertices) top = std::max(top, v.position[1]);
    for (const Vertex& v : vertices) {
        if (v.position[1] < top - 0.30f) continue;
        const glm::vec2 p(v.position[0], v.position[2]);
        lo = glm::min(lo, p);
        hi = glm::max(hi, p);
    }
    ToolFace out;
    const int axis = hi.x - lo.x >= hi.y - lo.y ? 0 : 1;
    out.axis = axis == 0 ? 0 : 2;
    const float reach[2] = {-lo[axis], hi[axis]};
    float endLo[2] = {1e9f, 1e9f};
    float endHi[2] = {-1e9f, -1e9f};
    for (const Vertex& v : vertices) {
        const float a = v.position[axis == 0 ? 0 : 2];
        for (int e = 0; e < 2; ++e) {
            if (v.position[1] < top - 0.45f || (e == 0 ? -a : a) < reach[e] * 0.88f) continue;
            const float d = v.position[axis == 0 ? 2 : 0] + v.position[1];
            endLo[e] = std::min(endLo[e], d);
            endHi[e] = std::max(endHi[e], d);
        }
    }
    const bool front = pick ? endHi[1] - endLo[1] <= endHi[0] - endLo[0] : reach[1] >= reach[0];
    out.sign = front ? 1.0f : -1.0f;
    return out;
}

} // namespace

namespace {

constexpr VkFormat kDepthFormat = VK_FORMAT_D32_SFLOAT;
constexpr VkFormat kVisibilityFormat = VK_FORMAT_R32G32_UINT;
constexpr VkFormat kHdrFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
constexpr VkFormat kMotionFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
constexpr VkFormat kDlssMvecFormat = VK_FORMAT_R16G16_SFLOAT;
constexpr VkFormat kViewZFormat = VK_FORMAT_R32_SFLOAT;
constexpr VkFormat kNormalRoughFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
constexpr VkFormat kAlbedoMetalFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
constexpr VkFormat kGiDiffuseFormat = VK_FORMAT_R32G32B32A32_SFLOAT;
constexpr VkFormat kGiSpecularFormat = VK_FORMAT_R32G32B32A32_SFLOAT;
constexpr VkFormat kSunShadowFormat = VK_FORMAT_R32G32_SFLOAT;
constexpr VkFormat kCompositeFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
constexpr VkFormat kNrdNormalRoughFormat = VK_FORMAT_A2B10G10R10_UNORM_PACK32;
constexpr VkFormat kNrdPackFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
constexpr VkFormat kNrdPenumbraFormat = VK_FORMAT_R16_SFLOAT;
constexpr VkFormat kNrdShadowFormat = VK_FORMAT_R16_SFLOAT;
constexpr VkFormat kVolFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
constexpr VkFormat kNeuralMaskFormat = VK_FORMAT_R8_UNORM;
constexpr VkFormat kRrAlbedoFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
constexpr VkFormat kRrHitDistanceFormat = VK_FORMAT_R32_SFLOAT;
constexpr uint32_t kMaxHiZMips = 16;
constexpr uint32_t kPrevSkinnedPositionCapacity = 786432u; // bodies plus everything they wear
constexpr uint32_t kCullGroupSize = 64;
constexpr uint32_t kHiZGroupSize = 8;
constexpr uint32_t kGridSize = 9;
constexpr uint32_t kTimestampCount = 20;
constexpr uint32_t kLutSize = 32;
constexpr size_t kMaxSandboxBodies = 16000;
constexpr uint32_t kMaxPointLights = 64;

struct GpuPointLight {
    float posRadius[4];
    float colorIntensity[4];
    float dirCone[4]; // xyz direction (spot/fire), w = cos outer cone
    float params[4];  // x = cos inner cone, y = type (0 point, 1 spot, 2 fire),
                      // z reserved, w = cast shadow (1 yes)
};
static_assert(sizeof(GpuPointLight) == 64, "GpuPointLight layout mismatch");

struct GpuPointLightBlock {
    float header[4]; // x = count, y = shadows enabled, z/w reserved
    GpuPointLight lights[kMaxPointLights];
};
static_assert(sizeof(GpuPointLightBlock) == 4112, "GpuPointLightBlock layout mismatch");

glm::vec3 kelvinToRgb(float kelvin) {
    const float t = std::clamp(kelvin, 1000.0f, 12000.0f) / 100.0f;
    float r = 1.0f;
    float g = 1.0f;
    float b = 1.0f;
    if (t <= 66.0f) {
        r = 255.0f;
        g = 99.4708025861f * std::log(t) - 161.1195681661f;
        b = (t <= 19.0f) ? 0.0f : 138.5177312231f * std::log(t - 10.0f) - 305.0447927307f;
    } else {
        r = 329.698727446f * std::pow(t - 60.0f, -0.1332047592f);
        g = 288.1221695283f * std::pow(t - 60.0f, -0.0755148492f);
        b = 255.0f;
    }
    glm::vec3 c(std::clamp(r, 0.0f, 255.0f), std::clamp(g, 0.0f, 255.0f),
        std::clamp(b, 0.0f, 255.0f));
    c /= 255.0f;
    const float m = std::max(c.r, std::max(c.g, c.b));
    return m > 1e-4f ? c / m : glm::vec3(1.0f);
}

bool isLightAssetLower(const std::string& lower) {
    if (lower.rfind("editor_light", 0) == 0) return true;
    return lower.find("lantern") != std::string::npos ||
        lower.find("candle") != std::string::npos ||
        lower.find("candelabra") != std::string::npos ||
        lower.find("brazier") != std::string::npos ||
        lower.find("torch") != std::string::npos ||
        lower.find("lamp") != std::string::npos;
}

struct GpuMeshlet {
    glm::vec4 centerRadius;
    uint32_t triangleStart;
    uint32_t triangleCount;
    uint32_t pad0;
    uint32_t pad1;
};
static_assert(sizeof(GpuMeshlet) == 32, "GpuMeshlet layout mismatch");


struct GpuVisibleDraw {
    uint32_t meshletIndex;
    uint32_t instanceIndex;
};
static_assert(sizeof(GpuVisibleDraw) == 8, "GpuVisibleDraw layout mismatch");

struct CullPush {
    uint32_t instanceCount;
    uint32_t meshletCount;
    uint32_t maxMip;
    uint32_t flags;
};

struct HiZPush {
    int32_t srcMip;
    int32_t dstMip;
    int32_t dstW;
    int32_t dstH;
    int32_t srcW;
    int32_t srcH;
};

struct MeshletDiskHeader {
    char magic[8];
    uint32_t version;
    uint32_t vertexCount;
    uint32_t indexCount;
    uint32_t meshletCount;
    uint32_t triangleCount;
    uint32_t flatIndexCount;
};

struct MeshletDiskRecord {
    float center[4];
    uint32_t triangleStart;
    uint32_t triangleCount;
    uint32_t materialIndex;
};

struct IblPush {
    int32_t face;
    int32_t pad0;
    float roughness;
    float outSize;
};

struct GpuExposureState {
    float exposure;
    float avgLuminance;
    float time;
    float pad0;
};
static_assert(sizeof(GpuExposureState) == 16, "GpuExposureState layout mismatch");

struct GpuOpticsParams {
    float exposureKey;
    float adaptBrightSpeed;
    float adaptDarkSpeed;
    float exposureBias;
    float distortionK1;
    float distortionK2;
    float chromaticAberration;
    float motionBlurStrength;
    float grainStrength;
    float vignetteStrength;
    float histMinLog;
    float histMaxLog;
    int32_t motionBlurSamples;
    uint32_t flags;
    float pad0;
    float pad1;
    float bloomStrength;
    float gradeGainR;
    float gradeGainG;
    float gradeGainB;
    float gradeSaturation;
    float gradeContrast;
    float gradeLift;
    float gradePad;
};
static_assert(sizeof(GpuOpticsParams) == 96, "GpuOpticsParams layout mismatch");

struct GpuLightingParams {
    float sunDirectionX;
    float sunDirectionY;
    float sunDirectionZ;
    float sunIntensity;
    float sunColorR;
    float sunColorG;
    float sunColorB;
    float sunAngularRadius;
    float iblIntensity;
    float skyRotation;
    float giIntensity;
    float rtMaxDistance;
    int32_t giSamplesPerPixel;
    uint32_t flags;
    float temporalHistoryWeight;
    float debugView;
    float skyBlend;
    float skySunDirX;
    float skySunDirY;
    float skySunDirZ;
    float foliageTranslucency;
    float fabricSheen;
    float giShadowSampleCount;
    float skyMultiScatter;
    float skyDiscIntensity;
    float denoiserBlend;
};
static_assert(sizeof(GpuLightingParams) == 104, "GpuLightingParams layout mismatch");

struct GpuSharcParams {
    float cameraPos[4];
    float cameraPosPrev[4];
    float logarithmBase;
    float sceneScale;
    float levelBias;
    float radianceScale;
    uint32_t enableAntiFirefly;
    uint32_t capacity;
    uint32_t staleFrameNumMax;
    uint32_t accumulationFrameNum;
    uint32_t frameIndex;
    uint32_t sharcEnabled;
    uint64_t hashEntriesAddress;
    uint64_t accumulationAddress;
    uint64_t resolvedAddress;
    uint64_t lockAddress;
    float specularRoughnessGate;
    float subSampleGi;
    uint32_t updateTileSize;
    uint32_t pad0;
};
static_assert(sizeof(GpuSharcParams) == 120, "GpuSharcParams layout mismatch");
static_assert(offsetof(GpuSharcParams, hashEntriesAddress) == 72, "GpuSharcParams address offset mismatch");
static_assert(offsetof(GpuSharcParams, specularRoughnessGate) == 104, "GpuSharcParams tail offset mismatch");

enum OpticsFlags : uint32_t {
    kOpticsAutoExposure = 1u << 0u,
    kOpticsAgx = 1u << 1u,
    kOpticsMotionBlur = 1u << 2u,
    kOpticsDistortion = 1u << 3u,
    kOpticsChromatic = 1u << 4u,
    kOpticsGrain = 1u << 5u,
    kOpticsVignette = 1u << 6u,
    kOpticsDof = 1u << 11u,
    kOpticsPhotoMode = 1u << 12u,
    kOpticsGradeShift = 13u,
    kOpticsBloom = 1u << 16u,
    kOpticsGrade = 1u << 17u,
};

uint16_t floatToHalf(float value) {
    // Hardened: never emit +/-Inf (or NaN) into half-float textures.
    if (!std::isfinite(value)) {
        value = 0.0f;
    }
    value = std::clamp(value, -65504.0f, 65504.0f);
    uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    const uint32_t sign = (bits >> 16) & 0x8000u;
    const uint32_t rawExp = (bits >> 23) & 0xFFu;
    const uint32_t mantissa = bits & 0x007FFFFFu;
    if (rawExp == 0xFFu) {
        return static_cast<uint16_t>(sign | 0x7C00u | (mantissa ? 0x0200u : 0u));
    }
    const int32_t exponent = static_cast<int32_t>(rawExp) - 127 + 15;
    if (exponent <= 0) {
        if (exponent < -10) {
            return static_cast<uint16_t>(sign);
        }
        const uint32_t shiftedMantissa = mantissa | 0x00800000u;
        const uint32_t shift = static_cast<uint32_t>(14 - exponent);
        return static_cast<uint16_t>(sign | (shiftedMantissa >> shift));
    }
    if (exponent >= 31) {
        return static_cast<uint16_t>(sign | 0x7C00u);
    }
    return static_cast<uint16_t>(sign | (static_cast<uint32_t>(exponent) << 10) | (mantissa >> 13));
}

[[noreturn]] void fail(const std::string& message) {
    throw std::runtime_error(message);
}

void checkVk(VkResult result, const char* what) {
    if (result != VK_SUCCESS) {
        fail(std::string(what) + " failed (VkResult = " +
             std::to_string(static_cast<int>(result)) + ")");
    }
}

std::vector<uint32_t> readSpirvFile(const std::string& path) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        fail("Could not open shader file: " + path);
    }
    const std::streamsize size = file.tellg();
    if (size <= 0 || (size % 4) != 0) {
        fail("Shader file is empty or not a valid SPIR-V module: " + path);
    }
    std::vector<uint32_t> words(static_cast<size_t>(size) / sizeof(uint32_t));
    file.seekg(0, std::ios::beg);
    if (!file.read(reinterpret_cast<char*>(words.data()), size)) {
        fail("Could not read shader file: " + path);
    }
    return words;
}

VkShaderModule createShaderModule(VkDevice device, const std::string& path) {
    const std::vector<uint32_t> words = readSpirvFile(path);
    VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    info.codeSize = words.size() * sizeof(uint32_t);
    info.pCode = words.data();
    VkShaderModule module = VK_NULL_HANDLE;
    checkVk(vkCreateShaderModule(device, &info, nullptr, &module), "vkCreateShaderModule");
    return module;
}

void createImage(VmaAllocator allocator, VkFormat format, VkImageUsageFlags usage,
                 VkExtent2D extent, uint32_t mipLevels, VkImage& image, VmaAllocation& allocation,
                 uint32_t arrayLayers = 1, VkImageCreateFlags flags = 0) {
    VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    info.flags = flags;
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = format;
    info.extent = {extent.width, extent.height, 1};
    info.mipLevels = mipLevels;
    info.arrayLayers = arrayLayers;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = usage;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    VmaAllocationCreateInfo allocInfo{};
    allocInfo.usage = VMA_MEMORY_USAGE_AUTO;
    checkVk(vmaCreateImage(allocator, &info, &allocInfo, &image, &allocation, nullptr),
        "vmaCreateImage (meshlet target)");
}

VkImageView createImageView(VkDevice device, VkImage image, VkFormat format, VkImageAspectFlags aspect,
                            uint32_t baseMip, uint32_t levelCount) {
    VkImageViewCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    info.image = image;
    info.viewType = VK_IMAGE_VIEW_TYPE_2D;
    info.format = format;
    info.subresourceRange.aspectMask = aspect;
    info.subresourceRange.baseMipLevel = baseMip;
    info.subresourceRange.levelCount = levelCount;
    info.subresourceRange.baseArrayLayer = 0;
    info.subresourceRange.layerCount = 1;
    VkImageView view = VK_NULL_HANDLE;
    checkVk(vkCreateImageView(device, &info, nullptr, &view), "vkCreateImageView (meshlet target)");
    return view;
}

VkImageView createFaceView(VkDevice device, VkImage image, VkFormat format,
                           uint32_t mip, uint32_t layer) {
    VkImageViewCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    info.image = image;
    info.viewType = VK_IMAGE_VIEW_TYPE_2D;
    info.format = format;
    info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    info.subresourceRange.baseMipLevel = mip;
    info.subresourceRange.levelCount = 1;
    info.subresourceRange.baseArrayLayer = layer;
    info.subresourceRange.layerCount = 1;
    VkImageView view = VK_NULL_HANDLE;
    checkVk(vkCreateImageView(device, &info, nullptr, &view), "vkCreateImageView (cube face)");
    return view;
}

VkImageView createCubeView(VkDevice device, VkImage image, VkFormat format, uint32_t mipLevels) {
    VkImageViewCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    info.image = image;
    info.viewType = VK_IMAGE_VIEW_TYPE_CUBE;
    info.format = format;
    info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    info.subresourceRange.baseMipLevel = 0;
    info.subresourceRange.levelCount = mipLevels;
    info.subresourceRange.baseArrayLayer = 0;
    info.subresourceRange.layerCount = 6;
    VkImageView view = VK_NULL_HANDLE;
    checkVk(vkCreateImageView(device, &info, nullptr, &view), "vkCreateImageView (cube)");
    return view;
}

void memoryBarrier(VkCommandBuffer cmd, VkPipelineStageFlags srcStage, VkPipelineStageFlags dstStage,
                   VkAccessFlags srcAccess, VkAccessFlags dstAccess) {
    VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    barrier.srcAccessMask = srcAccess;
    barrier.dstAccessMask = dstAccess;
    vkCmdPipelineBarrier(cmd, srcStage, dstStage, 0, 1, &barrier, 0, nullptr, 0, nullptr);
}

void imageBarrier(VkCommandBuffer cmd, VkImage image, VkImageAspectFlags aspect,
                  VkImageLayout oldLayout, VkImageLayout newLayout,
                  VkPipelineStageFlags srcStage, VkPipelineStageFlags dstStage,
                  VkAccessFlags srcAccess, VkAccessFlags dstAccess,
                  uint32_t baseMip = 0, uint32_t levelCount = 1,
                  uint32_t baseLayer = 0, uint32_t arrayLayerCount = 1) {
    VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    barrier.srcAccessMask = srcAccess;
    barrier.dstAccessMask = dstAccess;
    barrier.oldLayout = oldLayout;
    barrier.newLayout = newLayout;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange = {aspect, baseMip, levelCount, baseLayer, arrayLayerCount};
    vkCmdPipelineBarrier(cmd, srcStage, dstStage, 0, 0, nullptr, 0, nullptr, 1, &barrier);
}

}  // namespace

void MeshletRenderer::init(VkDevice device, VmaAllocator allocator, VkQueue queue, uint32_t queueFamily,
                           VkPhysicalDevice physicalDevice, VkDescriptorSetLayout bindlessLayout,
                           VkDescriptorSet bindlessSet, VkBuffer vertexBuffer, const SceneData& scene,
                           VkImage depthImage, VkImageView depthView, VkExtent2D extent,
                           VkFormat swapchainFormat, const std::string& shaderDir,
                           const std::string& skyPath, const std::string& meshletCachePath) {
    device_ = device;
    allocator_ = allocator;
    queue_ = queue;
    queueFamily_ = queueFamily;
    physicalDevice_ = physicalDevice;
    bindlessLayout_ = bindlessLayout;
    bindlessSet_ = bindlessSet;
    vertexBuffer_ = vertexBuffer;
    depthImage_ = depthImage;
    depthView_ = depthView;
    shaderDir_ = shaderDir;
    meshletCachePath_ = meshletCachePath;

    VkPhysicalDeviceProperties props{};
    vkGetPhysicalDeviceProperties(physicalDevice_, &props);
    timestampPeriod_ = static_cast<double>(props.limits.timestampPeriod);

    uint32_t familyCount = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(physicalDevice_, &familyCount, nullptr);
    std::vector<VkQueueFamilyProperties> families(familyCount);
    vkGetPhysicalDeviceQueueFamilyProperties(physicalDevice_, &familyCount, families.data());
    timestampValidBits_ = (queueFamily_ < families.size()) ? families[queueFamily_].timestampValidBits : 0;
    timingSupported_ = timestampValidBits_ > 0 && timestampPeriod_ > 0.0;

    if (timingSupported_) {
        VkQueryPoolCreateInfo queryInfo{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        queryInfo.queryType = VK_QUERY_TYPE_TIMESTAMP;
        queryInfo.queryCount = kTimestampCount;
        checkVk(vkCreateQueryPool(device_, &queryInfo, nullptr, &queryPool_), "vkCreateQueryPool");
    }

    VkSamplerCreateInfo samplerInfo{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    samplerInfo.magFilter = VK_FILTER_NEAREST;
    samplerInfo.minFilter = VK_FILTER_NEAREST;
    samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.minLod = 0.0f;
    samplerInfo.maxLod = VK_LOD_CLAMP_NONE;
    checkVk(vkCreateSampler(device_, &samplerInfo, nullptr, &nearestSampler_), "vkCreateSampler (meshlet)");

    VkSamplerCreateInfo lutSamplerInfo{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    lutSamplerInfo.magFilter = VK_FILTER_LINEAR;
    lutSamplerInfo.minFilter = VK_FILTER_LINEAR;
    lutSamplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    lutSamplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    lutSamplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    lutSamplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    lutSamplerInfo.minLod = 0.0f;
    lutSamplerInfo.maxLod = 0.0f;
    checkVk(vkCreateSampler(device_, &lutSamplerInfo, nullptr, &lut3DSampler_),
        "vkCreateSampler (lut3d)");

    if (!weatherInitialized_) {
        weatherLive_ = settings_.weather;
        weatherTarget_ = weatherLive_;
        weatherInitialized_ = true;
    }

    rainMapResolution_ = static_cast<uint32_t>(std::clamp(settings_.weather.rainMapResolution, 64, 2048));
    rainParticleCount_ = static_cast<uint32_t>(std::clamp(settings_.weather.rainParticleCount, 1, 262144));

    createSetLayout();
    buildSceneGeometry(scene);
    createIblResources(skyPath);
    if (!sandboxActive_) {
        createAccelerationStructures(scene);
    }
    nrd_.init(device_, allocator_, queue_, queueFamily_, physicalDevice_);
    createSharcResources();
    createWeatherResources();
    createTargets(extent, swapchainFormat);
    if (sandboxActive_) {
        // Shader warming: queue one off-screen dust particle so the dust
        // pipeline is first used on frame 1 instead of on the first break.
        DustParticleCpu warm;
        warm.pos = glm::vec3(0.0f, -200.0f, 0.0f);
        warm.vel = glm::vec3(0.0f);
        warm.age = 0.0f;
        warm.life = 0.04f;
        warm.size = 0.02f;
        warm.alpha = 0.02f;
        warm.tint = 0.0f;
        warm.settleY = -1000.0f;
        warm.settled = false;
        dustParticles_.push_back(warm);
        std::printf("[warm] dust pipeline warm particle queued; all render pipelines, NRD, audio banks, dust buffer and fracture pools created at startup\n");
    }

    std::printf(
        "[meshlet] %zu instances x %u triangles = %llu triangles, %zu meshlets (%.1f tris/meshlet), "
        "max %llu indirect draws\n",
        static_cast<size_t>(instanceCount_), triangleCount_,
        static_cast<unsigned long long>(triangleCount_) * instanceCount_,
        meshlets_.size(),
        meshlets_.empty() ? 0.0
                          : static_cast<double>(triangleCount_) / static_cast<double>(meshlets_.size()),
        static_cast<unsigned long long>(maxDraws_));
}

void MeshletRenderer::recreateTargets(VkExtent2D extent, VkFormat swapchainFormat,
                                      VkImage depthImage, VkImageView depthView) {
    if (device_ == VK_NULL_HANDLE) {
        return;
    }
    destroyTargets();
    depthImage_ = depthImage;
    depthView_ = depthView;
    createTargets(extent, swapchainFormat);
    frameCounter_ = 0;
    sharcNeedsClear_ = true;
    sharcFrameIndex_ = 0;
}

void MeshletRenderer::shutdown() {
    if (device_ == VK_NULL_HANDLE) {
        return;
    }
    printStats();
    destroyTargets();
    nrd_.shutdown();
    destroySharcResources();
    destroyWeatherResources();
    destroySandboxResources();
    destroyAccelerationStructures();
    destroyIblResources();
    destroyBuffers();
    if (queryPool_ != VK_NULL_HANDLE) {
        vkDestroyQueryPool(device_, queryPool_, nullptr);
        queryPool_ = VK_NULL_HANDLE;
    }
    if (nearestSampler_ != VK_NULL_HANDLE) {
        vkDestroySampler(device_, nearestSampler_, nullptr);
        nearestSampler_ = VK_NULL_HANDLE;
    }
    if (setLayout_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorSetLayout(device_, setLayout_, nullptr);
        setLayout_ = VK_NULL_HANDLE;
    }
    device_ = VK_NULL_HANDLE;
}

void MeshletRenderer::createSetLayout() {
    std::array<VkDescriptorSetLayoutBinding, 72> bindings{};
    const VkShaderStageFlags stages =
        VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT;
    auto setBinding = [&](uint32_t index, uint32_t binding, VkDescriptorType type, uint32_t count) {
        bindings[index].binding = binding;
        bindings[index].descriptorType = type;
        bindings[index].descriptorCount = count;
        bindings[index].stageFlags = stages;
    };
    for (uint32_t i = 0; i < 7; ++i) {
        setBinding(i, i, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1);
    }
    setBinding(7, 8, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1);
    setBinding(8, 9, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, kMaxHiZMips);
    setBinding(9, 10, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1);
    setBinding(10, 11, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1);
    setBinding(11, 12, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1);
    setBinding(12, 13, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1);
    setBinding(13, 14, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1);
    setBinding(14, 15, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1);
    setBinding(15, 16, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1);
    setBinding(16, 17, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1);
    setBinding(17, 18, VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1);
    setBinding(18, 19, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1);
    setBinding(19, 20, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1);
    setBinding(20, 21, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1);
    setBinding(21, 22, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1);
    setBinding(22, 23, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1);
    setBinding(23, 24, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1);
    setBinding(24, 25, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1);
    setBinding(25, 26, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1);
    setBinding(26, 27, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1);
    setBinding(27, 28, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1);
    setBinding(28, 29, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1);
    setBinding(29, 30, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1);
    // Slice 2B-1: GI / composite inputs and outputs.
    setBinding(30, 31, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1);
    setBinding(31, 32, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1);
    setBinding(32, 33, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1);
    setBinding(33, 34, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1);
    setBinding(34, 36, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1);
    setBinding(35, 37, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1);
    setBinding(36, 38, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1);
    setBinding(37, 39, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1);
    // Slice 2B-2: NRD outputs and GI-pack outputs.
    setBinding(38, 40, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1);
    setBinding(39, 41, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1);
    setBinding(40, 44, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1);
    setBinding(41, 45, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1);
    setBinding(42, 46, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1);
    // Slice 3: SHaRC parameter block (buffer device addresses + settings).
    setBinding(43, 47, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1);
    // Dynamic weather: overhead rain-depth map, rain particles, rain HDR, 3D LUT.
    setBinding(44, 48, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1);
    setBinding(45, 49, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1);
    setBinding(46, 50, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1);
    setBinding(47, 51, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1);
    setBinding(48, 52, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1);
    // Slice 3: flat draw candidate list for heterogeneous mesh/instance pairs.
    setBinding(49, 53, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1);
    // Slice 5: point lights, volumetric raw/history chain and neural mask.
    setBinding(50, 54, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1);
    setBinding(51, 55, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1);
    setBinding(52, 56, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1);
    setBinding(53, 57, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1);
    setBinding(54, 58, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1);
    setBinding(55, 59, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1);
    setBinding(56, 60, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1);
    setBinding(57, 61, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1);
    // Full-resolution HDRI equirect backdrop (sampled directly for the visible sky).
    setBinding(58, 62, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1);
    // Step 10: second HDRI sky slot (dual-slot VRAM-safe weather crossfade).
    setBinding(59, 63, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1);
    setBinding(60, 64, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1);
    setBinding(61, 65, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1);
    setBinding(62, 66, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1);
    // Break dust particle buffer.
    setBinding(63, 67, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1);
    // Previous-frame skinned actor positions for rigged motion vectors.
    setBinding(64, 7, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1);
    // DLSS Ray Reconstruction guide outputs (written by the GI pass).
    setBinding(65, 68, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1);
    setBinding(66, 69, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1);
    setBinding(67, 70, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1);
    // Bloom chain outputs (quarter-res A/B) and sampled result for tonemap.
    setBinding(68, 71, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1);
    setBinding(69, 72, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1);
    setBinding(70, 73, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1);
    // E12: IES photometric web table for local lights.
    setBinding(71, 74, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1);

    VkDescriptorSetLayoutCreateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    info.bindingCount = static_cast<uint32_t>(bindings.size());
    info.pBindings = bindings.data();
    checkVk(vkCreateDescriptorSetLayout(device_, &info, nullptr, &setLayout_),
        "vkCreateDescriptorSetLayout (meshlet)");
}

void MeshletRenderer::buildSceneGeometry(const SceneData& scene) {
    if (settings_.sceneMode == "sandbox" || settings_.sandboxEnabled) {
        buildSandboxGeometry(scene);
        return;
    }
    if (scene.indices.empty() || scene.vertices.empty()) {
        fail("meshlet build: scene has no geometry");
    }

    std::vector<uint32_t> flatIndices;
    flatIndices.reserve(scene.indices.size());
    triangleCount_ = 0;
    meshlets_.clear();

    bool loadedFromCache = false;
    {
        std::ifstream in(meshletCachePath_, std::ios::binary);
        if (in) {
            MeshletDiskHeader header{};
            in.read(reinterpret_cast<char*>(&header), sizeof(header));
            const bool validMagic = std::memcmp(header.magic, "VMESHLT2", 8) == 0;
            if (in && validMagic && header.version == 2 &&
                header.vertexCount == scene.vertices.size() &&
                header.indexCount == scene.indices.size() &&
                header.flatIndexCount == scene.indices.size() &&
                header.triangleCount * 3u == header.flatIndexCount &&
                header.meshletCount > 0 && header.meshletCount <= header.triangleCount) {
                std::vector<MeshletDiskRecord> records(header.meshletCount);
                in.read(reinterpret_cast<char*>(records.data()),
                    static_cast<std::streamsize>(records.size() * sizeof(MeshletDiskRecord)));
                flatIndices.resize(header.flatIndexCount);
                in.read(reinterpret_cast<char*>(flatIndices.data()),
                    static_cast<std::streamsize>(flatIndices.size() * sizeof(uint32_t)));
                if (in) {
                    meshlets_.resize(header.meshletCount);
                    for (uint32_t i = 0; i < header.meshletCount; ++i) {
                        GpuMeshletCpu gpu{};
                        gpu.centerRadius = glm::vec4(records[i].center[0], records[i].center[1],
                            records[i].center[2], records[i].center[3]);
                        gpu.triangleStart = records[i].triangleStart;
                        gpu.triangleCount = records[i].triangleCount;
                        gpu.materialIndex = records[i].materialIndex;
                        meshlets_[i] = gpu;
                    }
                    triangleCount_ = header.triangleCount;
                    loadedFromCache = true;
                    std::printf("[meshlet] loaded %zu meshlets from cache %s\n",
                        meshlets_.size(), meshletCachePath_.c_str());
                }
            }
        }
    }

    if (!loadedFromCache) {
        constexpr size_t kMaxVertices = 64;
        constexpr size_t kMaxTriangles = 124;
        const float* positions = &scene.vertices[0].position[0];
        flatIndices.clear();
        flatIndices.reserve(scene.indices.size());
        meshlets_.reserve(scene.indices.size() / 60 + 1);
        triangleCount_ = 0;

        for (const ScenePrimitive& primitive : scene.primitives) {
            if (primitive.indexCount < 3) {
                continue;
            }
            const size_t firstIndex = static_cast<size_t>(primitive.firstIndex);
            const size_t indexCount = static_cast<size_t>(primitive.indexCount);
            if (firstIndex + indexCount > scene.indices.size()) {
                continue;
            }
            const uint32_t* primitiveIndices = scene.indices.data() + firstIndex;
            const size_t maxMeshlets = meshopt_buildMeshletsBound(indexCount, kMaxVertices, kMaxTriangles);
            if (maxMeshlets == 0) {
                continue;
            }
            std::vector<meshopt_Meshlet> rawMeshlets(maxMeshlets);
            std::vector<unsigned int> meshletVertices(maxMeshlets * kMaxVertices);
            std::vector<unsigned char> meshletTriangles(maxMeshlets * kMaxTriangles * 3);
            const size_t meshletCount = meshopt_buildMeshlets(
                rawMeshlets.data(), meshletVertices.data(), meshletTriangles.data(),
                primitiveIndices, indexCount, positions, scene.vertices.size(),
                sizeof(Vertex), kMaxVertices, kMaxTriangles, 0.0f);

            for (size_t i = 0; i < meshletCount; ++i) {
                meshopt_Meshlet& m = rawMeshlets[i];
                meshopt_optimizeMeshlet(meshletVertices.data() + m.vertex_offset,
                    meshletTriangles.data() + m.triangle_offset, m.triangle_count, m.vertex_count);

                glm::vec3 mn(std::numeric_limits<float>::max());
                glm::vec3 mx(std::numeric_limits<float>::lowest());
                for (unsigned int v = 0; v < m.vertex_count; ++v) {
                    const unsigned int index = meshletVertices[m.vertex_offset + v];
                    const Vertex& vertex = scene.vertices[index];
                    const glm::vec3 p(vertex.position[0], vertex.position[1], vertex.position[2]);
                    mn = glm::min(mn, p);
                    mx = glm::max(mx, p);
                }
                const glm::vec3 center = (mn + mx) * 0.5f;
                float radius = 0.0f;
                for (unsigned int v = 0; v < m.vertex_count; ++v) {
                    const unsigned int index = meshletVertices[m.vertex_offset + v];
                    const Vertex& vertex = scene.vertices[index];
                    const glm::vec3 p(vertex.position[0], vertex.position[1], vertex.position[2]);
                    radius = std::max(radius, glm::length(p - center));
                }
                radius = std::max(radius, 1e-3f);

                GpuMeshletCpu gpu{};
                gpu.centerRadius = glm::vec4(center, radius);
                gpu.triangleStart = triangleCount_;
                gpu.triangleCount = m.triangle_count;
                gpu.materialIndex = primitive.materialIndex;

                for (unsigned int t = 0; t < m.triangle_count; ++t) {
                    for (int k = 0; k < 3; ++k) {
                        const unsigned char local = meshletTriangles[m.triangle_offset + t * 3 + k];
                        flatIndices.push_back(meshletVertices[m.vertex_offset + local]);
                    }
                }
                triangleCount_ += m.triangle_count;
                meshlets_.push_back(gpu);
            }
        }

        if (!meshletCachePath_.empty()) {
            std::ofstream out(meshletCachePath_, std::ios::binary | std::ios::trunc);
            if (out) {
                MeshletDiskHeader header{};
                std::memcpy(header.magic, "VMESHLT2", 8);
                header.version = 2;
                header.vertexCount = static_cast<uint32_t>(scene.vertices.size());
                header.indexCount = static_cast<uint32_t>(scene.indices.size());
                header.meshletCount = static_cast<uint32_t>(meshlets_.size());
                header.triangleCount = triangleCount_;
                header.flatIndexCount = static_cast<uint32_t>(flatIndices.size());
                std::vector<MeshletDiskRecord> records(meshlets_.size());
                for (size_t i = 0; i < meshlets_.size(); ++i) {
                    records[i].center[0] = meshlets_[i].centerRadius.x;
                    records[i].center[1] = meshlets_[i].centerRadius.y;
                    records[i].center[2] = meshlets_[i].centerRadius.z;
                    records[i].center[3] = meshlets_[i].centerRadius.w;
                    records[i].triangleStart = meshlets_[i].triangleStart;
                    records[i].triangleCount = meshlets_[i].triangleCount;
                    records[i].materialIndex = meshlets_[i].materialIndex;
                }
                out.write(reinterpret_cast<const char*>(&header), sizeof(header));
                out.write(reinterpret_cast<const char*>(records.data()),
                    static_cast<std::streamsize>(records.size() * sizeof(MeshletDiskRecord)));
                out.write(reinterpret_cast<const char*>(flatIndices.data()),
                    static_cast<std::streamsize>(flatIndices.size() * sizeof(uint32_t)));
                if (out) {
                    std::printf("[meshlet] wrote meshlet cache %s\n", meshletCachePath_.c_str());
                } else {
                    std::fprintf(stderr, "[meshlet] failed to write cache %s\n", meshletCachePath_.c_str());
                }
            }
        }
    }

    const uint32_t grid = (instanceGridSize_ > 0)
        ? static_cast<uint32_t>(instanceGridSize_)
        : ((scene.materials.size() > 1 || scene.primitives.size() > 1) ? 1u : kGridSize);
    const uint32_t materialIndex =
        scene.primitives.empty() ? 0u : scene.primitives[0].materialIndex;

    std::vector<GpuInstance> instances;
    instances.reserve(static_cast<size_t>(grid) * grid);
    instanceModels_.clear();
    instanceModels_.reserve(static_cast<size_t>(grid) * grid);
    boundsMin_ = glm::vec3(std::numeric_limits<float>::max());
    boundsMax_ = glm::vec3(std::numeric_limits<float>::lowest());

    if (grid <= 1) {
        GpuInstance instance{};
        instance.model = glm::mat4(1.0f);
        instance.materialIndex = 0;
        instance.meshletStart = 0;
        instance.meshletCount = static_cast<uint32_t>(meshlets_.size());
        instance.triangleBase = 0;
        instance.lodParams = glm::vec4(0.0f, 0.0f, 0.0f, 3.0f);
        instances.push_back(instance);
        instanceModels_.push_back(glm::mat4(1.0f));
        boundsMin_ = scene.boundsMin;
        boundsMax_ = scene.boundsMax;
    } else {
        const glm::vec3 baseCenter = (scene.boundsMin + scene.boundsMax) * 0.5f;
        const float baseRadius = std::max(glm::length(scene.boundsMax - scene.boundsMin) * 0.5f, 1e-3f);
        const float spacing = baseRadius * 2.4f;
        for (uint32_t z = 0; z < grid; ++z) {
            for (uint32_t x = 0; x < grid; ++x) {
                const float px = (static_cast<float>(x) - (grid - 1) * 0.5f) * spacing;
                const float pz = (static_cast<float>(z) - (grid - 1) * 0.5f) * spacing;
                const float angle = static_cast<float>(instances.size()) * 0.37f;
                const glm::mat4 model = glm::translate(glm::mat4(1.0f), glm::vec3(px, 0.0f, pz)) *
                    glm::rotate(glm::mat4(1.0f), angle, glm::vec3(0.0f, 1.0f, 0.0f)) *
                    glm::translate(glm::mat4(1.0f), -baseCenter);
                GpuInstance instance{};
                instance.model = model;
                instance.materialIndex = materialIndex;
                instance.meshletStart = 0;
                instance.meshletCount = static_cast<uint32_t>(meshlets_.size());
                instance.triangleBase = 0;
                instance.lodParams = glm::vec4(0.0f, 0.0f, 0.0f, 3.0f);
                instances.push_back(instance);
                instanceModels_.push_back(model);

                for (int corner = 0; corner < 8; ++corner) {
                    const glm::vec3 p(
                        (corner & 1) ? scene.boundsMax.x : scene.boundsMin.x,
                        (corner & 2) ? scene.boundsMax.y : scene.boundsMin.y,
                        (corner & 4) ? scene.boundsMax.z : scene.boundsMin.z);
                    const glm::vec3 world = glm::vec3(model * glm::vec4(p, 1.0f));
                    boundsMin_ = glm::min(boundsMin_, world);
                    boundsMax_ = glm::max(boundsMax_, world);
                }
            }
        }
    }
    instanceCount_ = static_cast<uint32_t>(instances.size());
    maxDraws_ = static_cast<VkDeviceSize>(instanceCount_) * meshlets_.size();
    std::vector<GpuDrawCandidate> drawCandidates;
    drawCandidates.reserve(static_cast<size_t>(maxDraws_));
    for (uint32_t ii = 0; ii < instanceCount_; ++ii) {
        for (uint32_t mi = 0; mi < static_cast<uint32_t>(meshlets_.size()); ++mi) {
            drawCandidates.push_back(GpuDrawCandidate{ii, mi});
        }
    }
    activeCandidateCount_ = static_cast<uint32_t>(drawCandidates.size());

    std::vector<uint32_t> triangleMaterials;
    triangleMaterials.reserve(triangleCount_);
    for (const GpuMeshletCpu& meshlet : meshlets_) {
        for (uint32_t t = 0; t < meshlet.triangleCount; ++t) {
            triangleMaterials.push_back(meshlet.materialIndex);
        }
    }

    // CPU-side meshlet metadata -> GPU layout.
    std::vector<GpuMeshlet> gpuMeshlets(meshlets_.size());
    for (size_t i = 0; i < meshlets_.size(); ++i) {
        gpuMeshlets[i].centerRadius = meshlets_[i].centerRadius;
        gpuMeshlets[i].triangleStart = meshlets_[i].triangleStart;
        gpuMeshlets[i].triangleCount = meshlets_[i].triangleCount;
        gpuMeshlets[i].pad0 = 0;
        gpuMeshlets[i].pad1 = 0;
    }

    uploadBuffer(flatIndices.data(),
        static_cast<VkDeviceSize>(flatIndices.size() * sizeof(uint32_t)),
        VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
            VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT |
            VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR,
        meshletIndexBuffer_, meshletIndexAllocation_);
    uploadBuffer(gpuMeshlets.data(),
        static_cast<VkDeviceSize>(gpuMeshlets.size() * sizeof(GpuMeshlet)),
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, meshletBuffer_, meshletAllocation_);
    uploadBuffer(instances.data(),
        static_cast<VkDeviceSize>(instances.size() * sizeof(GpuInstance)),
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, instanceBuffer_, instanceAllocation_);
    uploadBuffer(triangleMaterials.data(),
        static_cast<VkDeviceSize>(triangleMaterials.size() * sizeof(uint32_t)),
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
        triangleMaterialBuffer_, triangleMaterialAllocation_);
    {
        // Previous-frame instance transforms (identity == current on frame 0).
        std::vector<glm::mat4> prevModels = instanceModels_;
        uploadBuffer(prevModels.data(),
            static_cast<VkDeviceSize>(prevModels.size() * sizeof(glm::mat4)),
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
            prevInstanceBuffer_, prevInstanceAllocation_);
    }
    uploadBuffer(drawCandidates.data(),
        static_cast<VkDeviceSize>(drawCandidates.size() * sizeof(GpuDrawCandidate)),
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, candidateBuffer_, candidateAllocation_);

    createCommonBuffers();
}

void MeshletRenderer::createCommonBuffers() {
    createEmptyBuffer(std::max<VkDeviceSize>(maxDraws_, 1u) * sizeof(GpuVisibleDraw),
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, visibleDrawsBuffer_, visibleDrawsAllocation_);
    createEmptyBuffer(std::max<VkDeviceSize>(maxDraws_, 1u) * sizeof(VkDrawIndexedIndirectCommand),
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT,
        drawCommandsBuffer_, drawCommandsAllocation_);
    VmaAllocationInfo countInfo{};
    createEmptyBuffer(sizeof(uint32_t),
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT |
            VK_BUFFER_USAGE_TRANSFER_DST_BIT,
        drawCountBuffer_, drawCountAllocation_, &countInfo,
        VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT);
    drawCountMapped_ = countInfo.pMappedData;

    createEmptyBuffer(256 * sizeof(uint32_t),
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
        histogramBuffer_, histogramAllocation_);
    VmaAllocationInfo exposureInfo{};
    createEmptyBuffer(sizeof(GpuExposureState),
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
        exposureBuffer_, exposureAllocation_, &exposureInfo,
        VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT);
    exposureMapped_ = exposureInfo.pMappedData;
    const GpuExposureState initialExposure{1.0f, 0.0f, 0.0f, 0.0f};
    std::memcpy(exposureMapped_, &initialExposure, sizeof(initialExposure));
    checkVk(vmaFlushAllocation(allocator_, exposureAllocation_, 0, VK_WHOLE_SIZE),
        "vmaFlushAllocation (exposure)");
    VmaAllocationInfo opticsInfo{};
    createEmptyBuffer(sizeof(GpuOpticsParams),
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
        opticsBuffer_, opticsAllocation_, &opticsInfo,
        VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT);
    opticsMapped_ = opticsInfo.pMappedData;
    updateOpticsBuffer();
    VmaAllocationInfo lightingInfo{};
    createEmptyBuffer(sizeof(GpuLightingParams),
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
        lightingBuffer_, lightingAllocation_, &lightingInfo,
        VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT);
    lightingMapped_ = lightingInfo.pMappedData;
    updateLightingBuffer();
    VmaAllocationInfo pointLightInfo{};
    createEmptyBuffer(sizeof(GpuPointLightBlock),
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
        pointLightBuffer_, pointLightAllocation_, &pointLightInfo,
        VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT);
    pointLightMapped_ = pointLightInfo.pMappedData;
    if (pointLightMapped_ != nullptr) {
        std::memset(pointLightMapped_, 0, sizeof(GpuPointLightBlock));
        checkVk(vmaFlushAllocation(allocator_, pointLightAllocation_, 0, VK_WHOLE_SIZE),
            "vmaFlushAllocation (point lights)");
    }
    pointLightActiveCount_ = 0;
    VmaAllocationInfo iesInfo{};
    createEmptyBuffer(ies::kGpuBlockBytes,
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
        iesProfileBuffer_, iesProfileAllocation_, &iesInfo,
        VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT);
    iesProfileMapped_ = iesInfo.pMappedData;
    if (iesProfileMapped_ != nullptr) {
        std::memset(iesProfileMapped_, 0, ies::kGpuBlockBytes);
        checkVk(vmaFlushAllocation(allocator_, iesProfileAllocation_, 0, VK_WHOLE_SIZE),
            "vmaFlushAllocation (IES profiles)");
    }
    iesProfilesDirty_ = true;
}

void MeshletRenderer::writeBufferImmediate(VkBuffer dst, const void* data, VkDeviceSize bytes) {
    const BufferRegion region{dst, 0, data, bytes};
    writeBufferRegions(&region, 1u);
}

// Copies several regions through one staging buffer and one submit.
void MeshletRenderer::writeBufferRegions(const BufferRegion* regions, size_t count) {
    VkDeviceSize bytes = 0;
    for (size_t i = 0; i < count; ++i) {
        if (regions[i].dst != VK_NULL_HANDLE && regions[i].data != nullptr) bytes += regions[i].bytes;
    }
    if (bytes == 0) return;
    VkBufferCreateInfo stagingInfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    stagingInfo.size = bytes;
    stagingInfo.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    stagingInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VmaAllocationCreateInfo stagingAlloc{};
    stagingAlloc.usage = VMA_MEMORY_USAGE_AUTO;
    stagingAlloc.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
                         VMA_ALLOCATION_CREATE_MAPPED_BIT;
    VmaAllocationInfo stagingOut{};
    VkBuffer staging = VK_NULL_HANDLE;
    VmaAllocation stagingAllocation = VK_NULL_HANDLE;
    checkVk(vmaCreateBuffer(allocator_, &stagingInfo, &stagingAlloc, &staging,
        &stagingAllocation, &stagingOut), "vmaCreateBuffer (sandbox staging)");
    {
        size_t at = 0;
        for (size_t i = 0; i < count; ++i) {
            if (regions[i].dst == VK_NULL_HANDLE || regions[i].data == nullptr) continue;
            std::memcpy(static_cast<char*>(stagingOut.pMappedData) + at, regions[i].data,
                static_cast<size_t>(regions[i].bytes));
            at += static_cast<size_t>(regions[i].bytes);
        }
    }
    checkVk(vmaFlushAllocation(allocator_, stagingAllocation, 0, VK_WHOLE_SIZE),
        "vmaFlushAllocation (sandbox staging)");

    VkCommandPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    poolInfo.queueFamilyIndex = queueFamily_;
    VkCommandPool pool = VK_NULL_HANDLE;
    checkVk(vkCreateCommandPool(device_, &poolInfo, nullptr, &pool), "vkCreateCommandPool (sandbox)");
    VkCommandBufferAllocateInfo cmdInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    cmdInfo.commandPool = pool;
    cmdInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cmdInfo.commandBufferCount = 1;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    checkVk(vkAllocateCommandBuffers(device_, &cmdInfo, &cmd), "vkAllocateCommandBuffers (sandbox)");
    VkCommandBufferBeginInfo beginInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    checkVk(vkBeginCommandBuffer(cmd, &beginInfo), "vkBeginCommandBuffer (sandbox)");
    VkDeviceSize srcOffset = 0;
    for (size_t i = 0; i < count; ++i) {
        if (regions[i].dst == VK_NULL_HANDLE || regions[i].data == nullptr) continue;
        if (regions[i].bytes == 0) continue;
        VkBufferCopy copy{};
        copy.srcOffset = srcOffset;
        copy.dstOffset = regions[i].offset;
        copy.size = regions[i].bytes;
        vkCmdCopyBuffer(cmd, staging, regions[i].dst, 1, &copy);
        srcOffset += regions[i].bytes;
    }
    VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_INDEX_READ_BIT |
        VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_PIPELINE_STAGE_VERTEX_INPUT_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT |
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        0, 1, &barrier, 0, nullptr, 0, nullptr);
    checkVk(vkEndCommandBuffer(cmd), "vkEndCommandBuffer (sandbox)");
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &cmd;
    checkVk(vkQueueSubmit(queue_, 1, &submit, VK_NULL_HANDLE), "vkQueueSubmit (sandbox)");
    checkVk(vkQueueWaitIdle(queue_), "vkQueueWaitIdle (sandbox)");
    vkFreeCommandBuffers(device_, pool, 1, &cmd);
    vkDestroyCommandPool(device_, pool, nullptr);
    vmaDestroyBuffer(allocator_, staging, stagingAllocation);
}

void MeshletRenderer::writeMappedBuffer(VkBuffer buffer, VmaAllocation allocation, void* mapped,
                                        const void* data, VkDeviceSize bytes) {
    if (buffer == VK_NULL_HANDLE || mapped == nullptr || bytes == 0 || data == nullptr) {
        return;
    }
    std::memcpy(mapped, data, static_cast<size_t>(bytes));
    checkVk(vmaFlushAllocation(allocator_, allocation, 0, VK_WHOLE_SIZE),
        "vmaFlushAllocation (sandbox mapped)");
}

static std::string lowerStr(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// Scene dressing: "put this model about here". Position, height and spacing come from the
// model's real size and the real ground, so nothing depends on how big an asset is, and a
// model that is not installed is simply left out (and kept in the scene file for later).
void MeshletRenderer::placeDressing(const std::vector<DressingDecl>& decls) {
    pendingDressing_.clear();
    pendingActors_.clear();
    struct Footprint { glm::vec2 lo, hi; };
    std::vector<Footprint> taken;
    std::unordered_map<std::string, const AssetRecord*> byName;
    for (const AssetRecord& rec : assets_.assets()) {
        if (!rec.runtime) byName.emplace(rec.name, &rec);
    }
    const auto footprint = [&](const glm::mat4& xf, const MeshAsset& mesh) {
        const glm::vec3 c(xf * glm::vec4(0.5f * (mesh.boundsMin + mesh.boundsMax), 1.0f));
        const glm::vec3 e = 0.5f * (mesh.boundsMax - mesh.boundsMin);
        const glm::vec2 h(std::fabs(xf[0].x) * e.x + std::fabs(xf[1].x) * e.y + std::fabs(xf[2].x) * e.z,
            std::fabs(xf[0].z) * e.x + std::fabs(xf[1].z) * e.y + std::fabs(xf[2].z) * e.z);
        return Footprint{glm::vec2(c.x, c.z) - h, glm::vec2(c.x, c.z) + h};
    };
    for (const SandboxBody& b : sandboxBodies_) {
        const AssetRecord* rec = assets_.findAsset(b.assetId);
        const MeshAsset* mesh = rec != nullptr ? assets_.findMesh(rec->mesh) : nullptr;
        if (mesh == nullptr || b.missingAsset != kInvalidAssetId || b.decalOwnerPid != 0) continue;
        const std::string n = lowerStr(rec->name);
        // Plants, crowns and floors may be overlapped; trunks and solid things may not.
        if (n.find("water") != std::string::npos || n.find("road_") == 0 || n.find("floor") != std::string::npos ||
            n.find("ue_sm_") != std::string::npos || n.find("grass") != std::string::npos ||
            n.find("fern") != std::string::npos || n.find("tree") != std::string::npos ||
            n.find("pebbles") != std::string::npos) continue;
        taken.push_back(footprint(b.current, *mesh));
    }
    int placed = 0;
    int blocked = 0;
    int moved = 0;
    std::unordered_map<std::string, int> noRoom;
    int absent = 0;
    uint32_t order = 0;
    for (const DressingDecl& d : decls) {
        // Even thinning: the golden ratio sequence never leaves clumps or gaps.
        const float turn = static_cast<float>(++order) * 0.61803399f;
        if (!d.solid && turn - std::floor(turn) >= settings_.dressingDensity) {
            pendingDressing_.push_back(d);
            continue;
        }
        const auto found = byName.find(d.asset);
        const AssetRecord* rec = found != byName.end() ? found->second : nullptr;
        if (rec != nullptr && rec->meta.supportTag == "fauna") { // alive: spawned with the characters
            pendingActors_.push_back(d);
            continue;
        }
        const MeshAsset* mesh = rec != nullptr ? assets_.findMesh(rec->mesh) : nullptr;
        if (mesh == nullptr) {
            pendingDressing_.push_back(d);
            ++absent;
            continue;
        }
        const glm::vec3 ext = glm::max(mesh->boundsMax - mesh->boundsMin, glm::vec3(1e-3f));
        float scale = d.scale;
        if (d.height > 0.0f) scale = d.height / ext.y; // sources disagree about units
        // One piece, or a run of pieces laid end to end toward "to".
        const glm::vec2 run = d.to - d.at;
        const float length = glm::length(run);
        const bool alongX = ext.x >= ext.z;
        const float step = std::max((alongX ? ext.x : ext.z) * scale, 0.05f);
        int count = d.line ? std::clamp(static_cast<int>(length / step), 1, 80) : 1;
        // A bridge or a pier reaches all the way: its pieces are drawn out or pushed together a little.
        float stretch = 1.0f;
        if (d.line && d.middle > -1e5f) {
            count = std::clamp(static_cast<int>(std::lround(length / step)), 1, 80);
            stretch = std::clamp(length / (static_cast<float>(count) * step), 0.7f, 1.45f);
        }
        // Real models can be larger than the layout expected. Something solid whose spot is taken
        // steps aside to the nearest free one, in rings around where it was meant to be.
        const bool tree = assetIsTreeFlora(rec->name);
        const int tries = d.solid && !d.line && (d.above > -0.5f || d.above < -10.0f) && d.middle < -1e5f ? 1 + 8 * 12 : 1;
        for (int i = 0; i < count; ++i) {
        const char* why = nullptr;
        for (int attempt = 0; attempt < tries; ++attempt) {
            glm::vec2 p = d.at;
            if (attempt > 0) {
                const float reach = std::clamp(0.12f * std::max(ext.x, ext.z) * scale, 0.6f, 2.0f);
                const float ring = reach * static_cast<float>((attempt - 1) / 12 + 1);
                const float angle = 0.5235988f * static_cast<float>((attempt - 1) % 12);
                p += ring * glm::vec2(std::cos(angle), std::sin(angle));
            }
            why = nullptr;
            float yaw = d.yaw;
            if (d.line) {
                const glm::vec2 dir = run / std::max(length, 1e-3f);
                p = d.at + dir * (step * stretch * (static_cast<float>(i) + 0.5f));
                yaw = glm::degrees(std::atan2(-dir.y, dir.x)) + (alongX ? 0.0f : 90.0f);
            }
            const glm::mat4 turn = glm::rotate(glm::mat4(1.0f), glm::radians(yaw), glm::vec3(0.0f, 1.0f, 0.0f)) *
                glm::rotate(glm::mat4(1.0f), glm::radians(d.pitch), alongX ? glm::vec3(0.0f, 0.0f, 1.0f)
                                                                          : glm::vec3(1.0f, 0.0f, 0.0f));
            const glm::vec3 half = 0.5f * ext * scale;
            // Lowest ground under the corners: nothing floats on a slope.
            float low = sdfWorld_.heightAt(p.x, p.y);
            float high = low;
            for (const glm::vec2& c : {glm::vec2(-1, -1), glm::vec2(1, -1), glm::vec2(-1, 1), glm::vec2(1, 1)}) {
                // A tree stands on its trunk, whatever its crown hangs over.
                const float footX = tree ? std::min(half.x * 0.8f, 0.5f) : half.x * 0.8f;
                const float footZ = tree ? std::min(half.z * 0.8f, 0.5f) : half.z * 0.8f;
                const glm::vec3 o(turn * glm::vec4(c.x * footX, 0.0f, c.y * footZ, 0.0f));
                const float h = sdfWorld_.heightAt(p.x + o.x, p.y + o.z);
                low = std::min(low, h);
                high = std::max(high, h);
            }
            const bool level = d.middle > -1e5f;
            if (!level && low < d.above) { why = "low ground"; continue; }              // in the river
            if (!level && d.solid && high - low > std::max(0.6f * ext.y * scale, 0.25f)) { why = "steep ground"; continue; }
            const float base = d.solid ? low : glm::mix(low, high, 0.5f);
            const glm::vec3 centre = 0.5f * (mesh->boundsMin + mesh->boundsMax);
            const glm::mat4 xf = glm::translate(glm::mat4(1.0f),
                    glm::vec3(p.x, level ? d.middle : base + d.lift - d.sink * ext.y * scale + half.y, p.y)) * turn *
                glm::scale(glm::mat4(1.0f), scale * (alongX ? glm::vec3(stretch, 1.0f, 1.0f) : glm::vec3(1.0f, 1.0f, stretch))) *
                glm::translate(glm::mat4(1.0f), -centre);
            const Footprint f = footprint(xf, *mesh);
            bool hit = false;
            if (d.solid) {
                for (const Footprint& t : taken) {
                    hit = hit || (f.lo.x < t.hi.x && f.hi.x > t.lo.x && f.lo.y < t.hi.y && f.hi.y > t.lo.y);
                }
            }
            // Keep the street clear; plants may lean over its edge.
            for (const RoadRuntime& r : roads_) {
                if (level) break; // a bridge belongs on it
                const float clear = d.solid ? r.decl.width * 0.5f + 0.15f : r.decl.width * 0.5f - 0.1f;
                for (size_t k = 0; k + 1u < r.decl.points.size(); ++k) {
                    for (int s = 0; s <= 8; ++s) {
                        const glm::vec2 q = glm::mix(r.decl.points[k], r.decl.points[k + 1u], static_cast<float>(s) / 8.0f);
                        const glm::vec2 nearby = d.solid ? glm::clamp(q, f.lo, f.hi) : p;
                        hit = hit || glm::distance(nearby, q) < clear;
                    }
                }
            }
            if (hit) { why = "no room"; continue; }
            if (attempt > 0) ++moved;
            SandboxBody b;
            b.assetId = rec->id;
            b.mesh = rec->mesh;
            b.blasKey = mesh->blasKey;
            b.current = xf;
            b.previous = xf;
            b.anchored = true;
            b.awake = false;
            b.sleeping = true;
            b.halfExtents = glm::max(ext * 0.5f, glm::vec3(0.05f));
            sandboxBodies_.push_back(b);
            if (d.solid && !d.line) taken.push_back(f);
            ++placed;
            for (const DressingPart& q : d.parts) {
                const auto partOf = byName.find(q.asset);
                const AssetRecord* prec = partOf != byName.end() ? partOf->second : nullptr;
                const MeshAsset* pmesh = prec != nullptr ? assets_.findMesh(prec->mesh) : nullptr;
                if (pmesh == nullptr) continue;
                SandboxBody p = b;
                p.assetId = prec->id;
                p.mesh = prec->mesh;
                p.blasKey = pmesh->blasKey;
                p.current = xf * glm::translate(glm::mat4(1.0f), centre + q.offset) *
                    glm::rotate(glm::mat4(1.0f), glm::radians(q.yaw), glm::vec3(0.0f, 1.0f, 0.0f)) *
                    glm::translate(glm::mat4(1.0f), -0.5f * (pmesh->boundsMin + pmesh->boundsMax));
                p.previous = p.current;
                p.halfExtents = glm::max((pmesh->boundsMax - pmesh->boundsMin) * 0.5f, glm::vec3(0.02f));
                sandboxBodies_.push_back(p);
            }
            break;
        }
        if (why != nullptr) {
            ++blocked;
            ++noRoom[d.asset + " (" + why + ")"];
        }
        }
    }
    if (!decls.empty()) {
        std::printf("[dressing] %d placed, %d had no room, %d models not installed\n", placed, blocked, absent);
        if (moved > 0) std::printf("[dressing] %d stepped aside to a free spot\n", moved);
        for (const auto& [name, n] : noRoom) std::printf("[dressing] left out: %s x%d\n", name.c_str(), n);
    }
}

void MeshletRenderer::createRoads(const std::vector<RoadDecl>& decls) {
    roads_.clear();
    constexpr AssetID kFirstRoadAsset = 1700u;
    for (const RoadDecl& decl : decls) {
        const AssetRecord* surface = nullptr;
        for (const AssetRecord& rec : assets_.assets()) {
            if (!decl.surface.empty() && rec.name == decl.surface) surface = &rec;
        }
        if (surface == nullptr) surface = assets_.findAsset(decl.surfaceAsset);
        const MeshAsset* surfaceMesh = surface != nullptr ? assets_.findMesh(surface->mesh) : nullptr;
        // Without the surface model the road still exists, in the built-in cobble material.
        uint32_t material = 7u;
        if (surfaceMesh == nullptr) {
            std::printf("[road] '%s': surface asset %u is not installed; using built-in cobble\n",
                decl.name.c_str(), decl.surfaceAsset);
        } else {
            material = surfaceMesh->triangleMaterials.empty()
                ? surfaceMesh->materialIndex : surfaceMesh->triangleMaterials.front();
        }
        road::Ribbon ribbon = road::buildRibbon(decl,
            [this](float x, float z) { return sdfWorld_.heightAt(x, z); });
        if (ribbon.indices.empty()) continue;
        // Copies: registering the ribbon may reallocate the asset tables.
        const std::string surfaceName = surface != nullptr ? surface->name : std::string("built-in cobble");
        const float friction = surface != nullptr ? surface->meta.friction : 0.75f;
        const float restitution = surface != nullptr ? surface->meta.restitution : 0.02f;
        RoadRuntime rt;
        rt.decl = decl;
        rt.bmin = ribbon.boundsMin;
        rt.bmax = ribbon.boundsMax;
        const std::string name = "road_" + decl.name;
        const size_t verts = ribbon.vertices.size();
        rt.mesh = assets_.addMesh(name, std::move(ribbon.vertices), std::move(ribbon.indices),
            material, "generated:road");
        if (MeshAsset* mesh = assets_.findMeshMutable(rt.mesh)) {
            mesh->boundsMin = rt.bmin;
            mesh->boundsMax = rt.bmax;
        }
        AssetMeta meta;
        meta.colliderType = ColliderType::Box;
        meta.mass = 0.0f;
        meta.friction = friction;
        meta.restitution = restitution;
        meta.destructible = false;
        meta.supportTag = "foundation";
        rt.asset = assets_.addAsset(kFirstRoadAsset + static_cast<AssetID>(roads_.size()), name,
            rt.mesh, meta, std::string());
        SandboxBody body;
        body.assetId = rt.asset;
        body.mesh = rt.mesh;
        body.blasKey = rt.mesh;
        body.current = glm::mat4(1.0f);
        body.previous = glm::mat4(1.0f);
        body.anchored = true;
        body.awake = false;
        body.sleeping = true;
        body.locked = true; // dig the ground to change it; the ribbon follows
        body.roadGenerated = true;
        body.physicsIndex = -1;
        body.staticIndex = -1;
        body.halfExtents = glm::max((rt.bmax - rt.bmin) * 0.5f, glm::vec3(0.05f));
        sandboxBodies_.push_back(body);
        std::printf("[road] '%s': %.1f m draped, %zu verts, surface %s\n", decl.name.c_str(),
            static_cast<double>(ribbon.length), verts, surfaceName.c_str());
        roads_.push_back(rt);
    }
}

void MeshletRenderer::refreshRoads() {
    for (RoadRuntime& rt : roads_) {
        if (!rt.dirty) continue;
        rt.dirty = false;
        HITCH_SCOPE("road.redrape");
        road::Ribbon ribbon = road::buildRibbon(rt.decl,
            [this](float x, float z) { return sdfWorld_.heightAt(x, z); });
        MeshAsset* mesh = assets_.findMeshMutable(rt.mesh);
        if (mesh == nullptr || ribbon.indices.empty()) continue;
        rt.bmin = ribbon.boundsMin;
        rt.bmax = ribbon.boundsMax;
        mesh->vertices = std::move(ribbon.vertices);
        mesh->indices = std::move(ribbon.indices);
        mesh->boundsMin = rt.bmin;
        mesh->boundsMax = rt.bmax;
        std::string err;
        if (!accelManager_.createOrUpdateBlas(mesh->handle, mesh->vertices.data(),
                static_cast<uint32_t>(mesh->vertices.size()), mesh->indices.data(),
                static_cast<uint32_t>(mesh->indices.size()), true, err)) {
            std::fprintf(stderr, "[road] BLAS rebuild failed: %s\n", err.c_str());
        }
        for (SandboxBody& body : sandboxBodies_) {
            if (body.mesh != rt.mesh || !physicsActive_) continue;
            if (body.staticIndex >= 0) physics_.removeStaticBodyByIndex(body.staticIndex);
            physics_.forgetStaticShape(mesh->handle);
            physics_.registerStaticShape(mesh->handle, mesh->vertices.data(),
                static_cast<uint32_t>(mesh->vertices.size()), mesh->indices.data(),
                static_cast<uint32_t>(mesh->indices.size()));
            body.staticIndex = physics_.addStaticBody(mesh->handle, body.current, 0.75f, 0.02f, err);
        }
        geometryListDirty_ = true;
    }
}

void MeshletRenderer::onChunkDirty(const glm::vec3& bmin, const glm::vec3& bmax) {
    for (RoadRuntime& rt : roads_) {
        if (rt.bmin.x <= bmax.x && rt.bmax.x >= bmin.x && rt.bmin.z <= bmax.z && rt.bmax.z >= bmin.z) {
            rt.dirty = true;
        }
    }
    invalidateWorldAABB(bmin, bmax);
    rainDepthDirty_ = true;
}

void MeshletRenderer::buildSandboxGeometry(const SceneData& scene) {
    (void)scene;
    loading(0.0f, "Unrolling the map");
    sandboxActive_ = true;
    geometryResident_ = false;
    geometryListDirty_ = false;
    roads_.clear();
    pendingDressing_.clear();
    contactKind_.clear();
    breakJobs_.clear();
    breakSpots_.clear();
    freeBrokenAssets_.clear();
    sandboxNeedsRebuild_ = false;
    scriptedCarveDone_ = false;
    scriptedCollapseDone_ = false;
    scriptedManifestSaved_ = false;
    rainDepthDirty_ = true;
    assets_ = AssetRegistry{};
    sandboxChunks_.clear();
    sandboxBodies_.clear();
    looseGroups_.clear();
    groundSpots_.clear();
    destructGraphs_.clear();
    destructGraphNames_.clear();
    destructGraphRest_.clear();
    destructGraphDynamic_.clear();
    destructGraphGroupIds_.clear();
    physicsBalls_.clear();
    destructDirty_ = true;
    sandboxInstanceModels_.clear();
    sandboxPrevModels_.clear();
    destroySkinnedResources();
    skinnedModels_.clear();
    people_.clear();
    actors_.clear();
    actorInstance_.clear();
    npcSkinnedIndex_ = -1;
    npcWeaponBodyIndex_ = -1;
    npcShieldBodyIndex_ = -1;
    longswordMeshHandle_ = kInvalidMeshHandle;
    shieldMeshHandle_ = kInvalidMeshHandle;
    longswordAssetId_ = kInvalidAssetId;
    shieldAssetId_ = kInvalidAssetId;

    SceneManifest manifest;
    bool loadedManifest = false;
    if (!settings_.sceneManifestPath.empty()) {
        std::string manifestError;
        if (loadSceneManifest(settings_.sceneManifestPath, manifest, manifestError)) {
            loadedManifest = true;
            std::printf("[scene] loaded manifest %s: ops=%zu instances=%zu hash=%016llx\n",
                settings_.sceneManifestPath.c_str(), manifest.csgOps.size(), manifest.instances.size(),
                static_cast<unsigned long long>(sceneManifestHash(manifest)));
        } else {
            std::fprintf(stderr, "[scene] failed to load manifest %s: %s\n",
                settings_.sceneManifestPath.c_str(), manifestError.c_str());
        }
    }

    SdfGridConfig grid;
    if (loadedManifest) {
        grid.gridX = manifest.chunkGridSize.x;
        grid.gridY = manifest.chunkGridSize.y;
        grid.gridZ = manifest.chunkGridSize.z;
        grid.chunkSize = manifest.chunkSize;
        grid.voxelSize = manifest.voxelSize;
        grid.terrainPreset = manifest.terrainPreset;
    } else {
        grid.gridX = settings_.chunkGridX;
        grid.gridY = settings_.chunkGridY;
        grid.gridZ = settings_.chunkGridZ;
        grid.chunkSize = settings_.chunkSize;
        grid.voxelSize = settings_.voxelSize;
        grid.terrainPreset = settings_.terrainPreset;
    }
    grid.gridX = std::clamp(grid.gridX, 1, 16);
    grid.gridY = std::clamp(grid.gridY, 1, 8);
    grid.gridZ = std::clamp(grid.gridZ, 1, 16);
    grid.chunkSize = std::clamp(grid.chunkSize, 8, 64);
    grid.voxelSize = std::clamp(grid.voxelSize, 0.1f, 4.0f);
    if (grid.terrainPreset != "flat" && grid.terrainPreset != "rolling" &&
        grid.terrainPreset != "cliffside" && grid.terrainPreset != "valley_ridge") {
        grid.terrainPreset = "valley_ridge";
    }
    const int terrainSeed = loadedManifest ? manifest.terrainSeed : settings_.terrainSeed;
    builtGridX_ = grid.gridX;
    builtGridY_ = grid.gridY;
    builtGridZ_ = grid.gridZ;
    builtChunkSize_ = grid.chunkSize;
    builtVoxelSize_ = grid.voxelSize;
    builtTerrainSeed_ = terrainSeed;
    builtTerrainPreset_ = grid.terrainPreset;
    builtBodyCount_ = settings_.sandboxBodyCount;
    builtManifestPath_ = settings_.sceneManifestPath;
    redoCsgOps_.clear();

    std::vector<CsgOp> initialOps = loadedManifest ? manifest.csgOps : std::vector<CsgOp>{};
    if (!loadedManifest && grid.terrainPreset == "valley_ridge") {
        CsgOp tunnel;
        tunnel.type = CsgOpType::CarveBox;
        tunnel.bmin = glm::vec3(15.5f, 4.8f, -20.0f);
        tunnel.bmax = glm::vec3(20.5f, 7.6f, 20.0f);
        initialOps.push_back(tunnel);
    }
    sdfWorld_.init(grid, terrainSeed, initialOps);
    const bool skipHeightmap = clearHeightmapOnRebuild_;
    clearHeightmapOnRebuild_ = false;
    if (loadedManifest && !manifest.heightmapPath.empty() && !skipHeightmap) {
        int hmW = 0;
        int hmH = 0;
        int hmComp = 0;
        // 16 bit keeps slopes smooth; 8-bit files are widened by the loader.
        stbi_us* hmData = stbi_load_16(manifest.heightmapPath.c_str(), &hmW, &hmH, &hmComp, 1);
        if (hmData != nullptr && hmW >= 2 && hmH >= 2) {
            const float hmMin = manifest.heightmapMinY;
            const float hmMax = (manifest.heightmapMaxY > hmMin) ? manifest.heightmapMaxY : hmMin + 1.0f;
            const float hmScale = (hmMax - hmMin) / 65535.0f;
            std::vector<float> hmHeights(static_cast<size_t>(hmW) * static_cast<size_t>(hmH));
            for (size_t i = 0; i < hmHeights.size(); ++i) {
                hmHeights[i] = hmMin + static_cast<float>(hmData[i]) * hmScale;
            }
            stbi_image_free(hmData);
            const glm::vec3 hmBMin = sdfWorld_.boundsMin();
            const glm::vec3 hmBMax = sdfWorld_.boundsMax();
            const std::vector<CsgOp> replayOps = sdfWorld_.csgOps();
            sdfWorld_.applyHeightField(hmW, hmH, hmHeights, hmBMin.x, hmBMax.x, hmBMin.z, hmBMax.z);
            for (const CsgOp& op : replayOps) sdfWorld_.applyOp(op);
            std::printf("[terrain] manifest heightmap applied: %s %dx%d range %.2f..%.2f m (replayed %zu op(s))\n",
                manifest.heightmapPath.c_str(), hmW, hmH, static_cast<double>(hmMin),
                static_cast<double>(hmMax), replayOps.size());
        } else {
            if (hmData != nullptr) stbi_image_free(hmData);
            std::fprintf(stderr, "[terrain] manifest heightmap failed to load: %s\n",
                manifest.heightmapPath.c_str());
        }
    }
    activeManifest_.terrainSeed = terrainSeed;
    activeManifest_.terrainPreset = grid.terrainPreset;
    activeManifest_.chunkGridSize = glm::ivec3(grid.gridX, grid.gridY, grid.gridZ);
    activeManifest_.chunkSize = grid.chunkSize;
    activeManifest_.voxelSize = grid.voxelSize;
    activeManifest_.csgOps = sdfWorld_.csgOps();
    activeManifest_.heightmapPath = (loadedManifest && !skipHeightmap) ? manifest.heightmapPath : std::string();
    activeManifest_.heightmapMinY = (loadedManifest && !skipHeightmap) ? manifest.heightmapMinY : -32.0f;
    activeManifest_.heightmapMaxY = (loadedManifest && !skipHeightmap) ? manifest.heightmapMaxY : 32.0f;
    csgUndoFloor_ = sdfWorld_.csgOps().size();
    activeManifest_.instances.clear();
    if (loadedManifest) {
        customAssets_ = manifest.customAssets;
        customTextures_ = manifest.customTextures;
        materialOverrides_ = manifest.materialOverrides;
        playerPose_ = manifest.playerPose;
        if (manifest.hasEnvironment) {
            pendingEnvManifest_ = manifest;
            pendingEnvValid_ = true;
        }
    } else {
        customAssets_.clear();
        customTextures_.clear();
        materialOverrides_.clear();
        MaterialOverride ov;
        ov.target = "cobble_slab";
        ov.pomScale = settings_.parallax.pomScale;
        ov.porosity = 0.14f;
        ov.triplanarScale = settings_.triplanarScale;
        materialOverrides_.push_back(ov);
        playerPose_ = PlayerPose{};
    }

    // ---- Thin Asset & Scene Data Contract: prop sidecars + shared meshes ----
    auto loadMetaOrDefault = [&](const char* name, ColliderType fallbackType, float mass,
                                 float friction, float restitution, const std::string& path) {
        (void)name;
        AssetMeta meta;
        meta.colliderType = fallbackType;
        meta.mass = mass;
        meta.friction = friction;
        meta.restitution = restitution;
        std::string err;
        if (!path.empty() && loadAssetMeta(path, meta, err)) {
            std::printf("[asset] meta %s: collider=%s mass=%.2f friction=%.2f restitution=%.2f "
                "porosity=%.2f pomOverride=%.2f foliageFabric=%d\n",
                path.c_str(), colliderTypeName(meta.colliderType), meta.mass, meta.friction,
                meta.restitution, meta.porosity, meta.pomScaleOverride,
                meta.isFoliageOrFabric ? 1 : 0);
        } else {
            std::printf("[asset] sidecar missing %s (%s); using defaults\n", path.c_str(),
                err.c_str());
        }
        return meta;
    };
    const std::string sidecarDir = settings_.assetSrcDir + "/sandbox/";
    const std::string boxMetaPath = sidecarDir + "box.meta.json";
    const std::string sphereMetaPath = sidecarDir + "sphere.meta.json";
    const std::string capsuleMetaPath = sidecarDir + "capsule.meta.json";
    const AssetMeta boxMeta = loadMetaOrDefault("box", ColliderType::Box, 4.0f, 0.55f, 0.12f, boxMetaPath);
    const AssetMeta sphereMeta = loadMetaOrDefault("sphere", ColliderType::Convex, 3.0f, 0.30f, 0.35f, sphereMetaPath);
    const AssetMeta capsuleMeta = loadMetaOrDefault("capsule", ColliderType::Capsule, 2.0f, 0.40f, 0.20f, capsuleMetaPath);

    MeshAsset boxTmp = makeBoxMesh(1);
    const MeshHandle boxHandle = assets_.addMesh(boxTmp.name, std::move(boxTmp.vertices),
        std::move(boxTmp.indices), 1, boxMetaPath);
    MeshAsset sphereTmp = makeSphereMesh(2);
    const MeshHandle sphereHandle = assets_.addMesh(sphereTmp.name, std::move(sphereTmp.vertices),
        std::move(sphereTmp.indices), 2, sphereMetaPath);
    MeshAsset capsuleTmp = makeCapsuleMesh(3);
    const MeshHandle capsuleHandle = assets_.addMesh(capsuleTmp.name, std::move(capsuleTmp.vertices),
        std::move(capsuleTmp.indices), 3, capsuleMetaPath);
    const AssetID boxAssetId = assets_.addAsset(1001u, "sandbox_box", boxHandle, boxMeta, boxMetaPath);
    const AssetID sphereAssetId = assets_.addAsset(1002u, "sandbox_sphere", sphereHandle, sphereMeta, sphereMetaPath);
    const AssetID capsuleAssetId = assets_.addAsset(1003u, "sandbox_capsule", capsuleHandle, capsuleMeta, capsuleMetaPath);

    // ---- Slice 4: procedural medieval kit (one shared BLAS per unique piece) ----
    struct MedievalDecl {
        const char* name;
        AssetID assetId;
        uint32_t materialIndex;
        ColliderType fallbackCollider;
        float mass;
        const char* supportTag;
    };
    const MedievalDecl medievalDecls[] = {
        {"stone_foundation", 3001u, 4u, ColliderType::Box, 30.0f, "foundation"},
        {"stone_wall", 3002u, 4u, ColliderType::Box, 18.0f, "structure"},
        {"stone_wall_door", 3003u, 4u, ColliderType::Box, 16.0f, "structure"},
        {"stone_wall_window", 3004u, 4u, ColliderType::Box, 16.0f, "structure"},
        {"stone_pillar", 3005u, 4u, ColliderType::Box, 12.0f, "structure"},
        {"wood_floor", 3006u, 5u, ColliderType::Box, 8.0f, "structure"},
        {"timber_beam", 3007u, 5u, ColliderType::Box, 6.0f, "structure"},
        {"wood_stairs", 3008u, 5u, ColliderType::Box, 14.0f, "structure"},
        {"roof_slope", 3009u, 6u, ColliderType::Box, 10.0f, "roof"},
        {"battlement", 3010u, 4u, ColliderType::Box, 10.0f, "roof"},
        {"cobble_slab", 3011u, 7u, ColliderType::Box, 40.0f, "foundation"},
        {"stone_kerb", 3012u, 4u, ColliderType::Box, 28.0f, "foundation"},
        {"wooden_door", 3013u, 5u, ColliderType::Box, 12.0f, "structure"},
        {"wooden_ladder", 3014u, 5u, ColliderType::Box, 9.0f, "structure"},
        {"window_shutters", 3015u, 5u, ColliderType::Box, 8.0f, "structure"},
        {"brick_wall", 3016u, 18u, ColliderType::Box, 20.0f, "structure"},
        {"thatch_roof", 3017u, 19u, ColliderType::Box, 6.0f, "roof"},
        {"plaster_wall", 3018u, 20u, ColliderType::Box, 7.0f, "structure"},
        {"glass_pane", 3019u, 21u, ColliderType::Box, 4.0f, "structure"},
        {"timber_fence", 3020u, 5u, ColliderType::Box, 5.0f, "structure"},
        {"banner_cloth", 3021u, 24u, ColliderType::Box, 4.0f, "structure"},
        {"climbing_rope", 3022u, 25u, ColliderType::Box, 2.5f, "structure"},
    };
    sandboxPalette_.clear();
    const std::string medievalDir = settings_.assetSrcDir + "/medieval/";
    for (const MedievalDecl& decl : medievalDecls) {
        const std::string metaPath = medievalDir + decl.name + ".meta.json";
        AssetMeta meta = loadMetaOrDefault(decl.name, decl.fallbackCollider, decl.mass,
            0.65f, 0.05f, metaPath);
        meta.supportTag = decl.supportTag;
        MeshAsset piece = makeMedievalPieceMesh(decl.name, decl.materialIndex);
        const MeshHandle handle = assets_.addMesh(decl.name, std::move(piece.vertices),
            std::move(piece.indices), decl.materialIndex, metaPath);
        if (!piece.triangleMaterials.empty()) {
            // L6b banner: per-triangle materials keep the oak pole separate from the
            // cloth panel inside one mesh (sandbox render path consumes them directly).
            if (MeshAsset* ma = assets_.findMeshMutable(handle)) {
                ma->triangleMaterials = std::move(piece.triangleMaterials);
            }
        }
        const AssetID aid = assets_.addAsset(decl.assetId, decl.name, handle, meta, metaPath);
        sandboxPalette_.emplace_back(decl.name, aid);
    }

    // Phase 2: fracturing chunk primitives (one box mesh per break material) with
    // planar world-scale UVs so broken faces sample the kit PBR at true density.
    for (AssetID& id : fractureChunkAssetByMat_) id = kInvalidAssetId;
    struct FractureChunkDecl {
        uint32_t materialIndex;
        float sx, sy, sz;
        const char* name;
        AssetID assetId;
    };
    const FractureChunkDecl chunkDecls[] = {
        {4u, 0.44f, 0.28f, 0.36f, "chunk_ashlar_block", 3504u},
        {5u, 0.55f, 0.14f, 0.14f, "chunk_timber_splinter", 3505u},
        {6u, 0.50f, 0.30f, 0.50f, "chunk_slate_tile", 3506u},
        {7u, 0.45f, 0.12f, 0.45f, "chunk_cobble_stone", 3507u},
    };
    for (const FractureChunkDecl& cd : chunkDecls) {
        const uint32_t interiorMat = (cd.materialIndex == 5u) ? 13u
            : (cd.materialIndex == 7u) ? 14u : 12u;
        MeshAsset cm = makeChunkBoxMesh(cd.materialIndex, cd.sx, cd.sy, cd.sz, interiorMat);
        const MeshHandle handle = assets_.addMesh(cd.name, std::move(cm.vertices),
            std::move(cm.indices), cd.materialIndex, "");
        AssetMeta chunkMeta = boxMeta;
        chunkMeta.supportTag = "fragment";
        const AssetID cid = assets_.addAsset(cd.assetId, cd.name, handle, chunkMeta, "");
        fractureChunkAssetByMat_[cd.materialIndex] = cid;
        std::printf("[fracture] chunk asset %s id=%u mat=%u size=(%.2f %.2f %.2f)\n",
            cd.name, cid, cd.materialIndex, static_cast<double>(cd.sx),
            static_cast<double>(cd.sy), static_cast<double>(cd.sz));
    }

    // Phase 3: editor light sources (emissive bulb bodies; point lights attach in updatePointLights).
    {
        MeshAsset bulb = makeSphereMesh(15);
        bulb.name = "editor_light_core";
        for (Vertex& v : bulb.vertices) {
            v.position[0] *= 0.16f;
            v.position[1] *= 0.16f;
            v.position[2] *= 0.16f;
        }
        const MeshHandle bulbHandle = assets_.addMesh("editor_light_core",
            std::move(bulb.vertices), std::move(bulb.indices), 15, "");
        AssetMeta bulbMeta = boxMeta;
        bulbMeta.colliderType = ColliderType::Convex;
        bulbMeta.mass = 0.4f;
        bulbMeta.friction = 0.2f;
        bulbMeta.restitution = 0.1f;
        bulbMeta.supportTag = "prop";
        const AssetID warmId = assets_.addAsset(3101u, "editor_light_warm", bulbHandle, bulbMeta, "");
        sandboxPalette_.emplace_back("editor_light_warm", warmId);
        const AssetID coolId = assets_.addAsset(3102u, "editor_light_cool", bulbHandle, bulbMeta, "");
        sandboxPalette_.emplace_back("editor_light_cool", coolId);
        const AssetID spotId = assets_.addAsset(3104u, "editor_light_spot", bulbHandle, bulbMeta, "");
        sandboxPalette_.emplace_back("editor_light_spot", spotId);
        const AssetID fireId = assets_.addAsset(3105u, "editor_light_fire", bulbHandle, bulbMeta, "");
        sandboxPalette_.emplace_back("editor_light_fire", fireId);
        std::printf("[editor] light assets: editor_light_warm=%u editor_light_cool=%u editor_light_spot=%u editor_light_fire=%u\n",
            warmId, coolId, spotId, fireId);
    }

    // Phase 3 E16: placeable water plane (thin 24 m glossy slab, persisted as a body).
    {
        MeshAsset plane = makeBoxMesh(17u);
        plane.name = "water_plane";
        for (Vertex& v : plane.vertices) {
            v.position[0] *= 24.0f;
            v.position[1] *= 0.04f;
            v.position[2] *= 24.0f;
            v.uv[0] *= 8.0f;
            v.uv[1] *= 8.0f;
        }
        plane.boundsMin = glm::vec3(-12.0f, -0.02f, -12.0f);
        plane.boundsMax = glm::vec3(12.0f, 0.02f, 12.0f);
        const MeshHandle waterHandle = assets_.addMesh("water_plane",
            std::move(plane.vertices), std::move(plane.indices), 17u, "");
        AssetMeta waterMeta = boxMeta;
        waterMeta.colliderType = ColliderType::Box;
        waterMeta.mass = 80.0f;
        waterMeta.friction = 0.9f;
        waterMeta.restitution = 0.0f;
        waterMeta.supportTag = "prop";
        const AssetID waterId = assets_.addAsset(3103u, "water_plane", waterHandle, waterMeta, "");
        sandboxPalette_.emplace_back("water_plane", waterId);
        std::printf("[water] plane asset id=%u\n", waterId);
    }

    // Waterfall curtain: 1 m high, 0.34 m wide, bowing outward as it falls. Scaled in place;
    // shaders/waterfall.glsl turns it into strands.
    if (waterfallMaterial_ != 0u) {
        MeshAsset sheet;
        constexpr int kX = 10;
        constexpr int kY = 40;
        for (int layer = 0; layer < 2; ++layer) {
            const uint32_t base = static_cast<uint32_t>(sheet.vertices.size());
            for (int y = 0; y <= kY; ++y) {
                for (int x = 0; x <= kX; ++x) {
                    const float u = static_cast<float>(x) / static_cast<float>(kX);
                    const float t = static_cast<float>(y) / static_cast<float>(kY);
                    Vertex v{};
                    v.position[0] = (u - 0.5f) * 0.34f * (1.0f + 0.22f * t);
                    v.position[1] = 0.5f - t;
                    v.position[2] = 0.13f * std::sqrt(t) - 0.035f * static_cast<float>(layer) - 0.05f -
                        0.05f * (u - 0.5f) * (u - 0.5f) * 4.0f;
                    v.normal[2] = 1.0f;
                    v.uv[0] = std::min(u, 0.999f) + (layer == 0 ? 0.0f : 1.0f);
                    v.uv[1] = std::min(t, 0.999f);
                    sheet.vertices.push_back(v);
                }
            }
            for (int y = 0; y < kY; ++y) {
                for (int x = 0; x < kX; ++x) {
                    const uint32_t a = base + static_cast<uint32_t>(y * (kX + 1) + x);
                    const uint32_t below = a + static_cast<uint32_t>(kX + 1);
                    for (uint32_t k : {a, below, a + 1u, a + 1u, below, below + 1u}) sheet.indices.push_back(k);
                }
            }
        }
        const MeshHandle h = assets_.addMesh("waterfall_sheet", std::move(sheet.vertices),
            std::move(sheet.indices), waterfallMaterial_, "");
        AssetMeta meta = boxMeta;
        meta.supportTag = "prop";
        meta.destructible = false;
        sandboxPalette_.emplace_back("waterfall_sheet", assets_.addAsset(3106u, "waterfall_sheet", h, meta, ""));
    }

    // E21 manual decals: 6 types x 3 wrap variants x 4 tile patches = 72 tiny
    // mesh assets (ids 3110..3181). Each type owns its material (scene indices
    // 26..31) in the tile mesh itself so shading and the visibility alpha cutout
    // use the right decal texture without per-body material overrides.
    for (int dt = 0; dt < decal::kTypeCount; ++dt) {
        for (int w = 0; w < decal::kWrapVariants; ++w) {
            for (int t = 0; t < decal::kTiles; ++t) {
                std::vector<decal::PatchVertex> pv;
                std::vector<uint32_t> pi;
                decal::buildTilePatch(w, t, pv, pi);
                std::vector<Vertex> verts;
                verts.reserve(pv.size());
                for (const decal::PatchVertex& p : pv) {
                    Vertex v{};
                    v.position[0] = p.px;
                    v.position[1] = p.py;
                    v.position[2] = p.pz;
                    v.normal[0] = p.nx;
                    v.normal[1] = p.ny;
                    v.normal[2] = p.nz;
                    v.uv[0] = p.u;
                    v.uv[1] = p.v;
                    verts.push_back(v);
                }
                char nameBuf[64];
                std::snprintf(nameBuf, sizeof(nameBuf), "decal_tile_%s_w%d_t%d",
                    decal::typeName(static_cast<decal::Type>(dt)), w, t);
                const MeshHandle mh = assets_.addMesh(nameBuf, std::move(verts), std::move(pi),
                    static_cast<uint32_t>(decal::kFirstMaterial + dt), "");
                AssetMeta decalMeta = boxMeta;
                decalMeta.colliderType = ColliderType::Box;
                decalMeta.mass = 0.05f;
                decalMeta.friction = 0.9f;
                decalMeta.restitution = 0.0f;
                decalMeta.supportTag = "decal";
                const AssetID aid = assets_.addAsset(decal::kFirstAssetId +
                    static_cast<uint32_t>((dt * decal::kWrapVariants + w) * decal::kTiles + t),
                    nameBuf, mh, decalMeta, "");
                decalTileMesh_[dt][w][t] = mh;
                decalTileAsset_[dt][w][t] = aid;
            }
        }
    }

    // E22 fidelity reference props: grey card (3200), chrome ball (3201), colour chart (3202).
    for (int pi = 0; pi < fidelity_chart::kPropCount; ++pi) {
        const fidelity_chart::Prop prop = static_cast<fidelity_chart::Prop>(pi);
        std::vector<fidelity_chart::Vert> pv;
        std::vector<uint32_t> pidx;
        fidelity_chart::buildPropMesh(prop, pv, pidx);
        std::vector<Vertex> verts;
        verts.reserve(pv.size());
        for (const fidelity_chart::Vert& p : pv) {
            Vertex v{};
            v.position[0] = p.px;
            v.position[1] = p.py;
            v.position[2] = p.pz;
            v.normal[0] = p.nx;
            v.normal[1] = p.ny;
            v.normal[2] = p.nz;
            v.uv[0] = p.u;
            v.uv[1] = p.v;
            verts.push_back(v);
        }
        const uint32_t mat = static_cast<uint32_t>(fidelity_chart::kFirstMaterial + pi);
        const std::string propName = std::string("fidelity_") + fidelity_chart::propName(prop);
        const MeshHandle propMesh = assets_.addMesh(propName, std::move(verts), std::move(pidx), mat, "");
        AssetMeta propMeta = boxMeta;
        propMeta.colliderType = prop == fidelity_chart::Prop::ChromeBall ? ColliderType::Convex
                                                                         : ColliderType::Box;
        propMeta.mass = 0.5f;
        propMeta.friction = 0.8f;
        propMeta.restitution = 0.05f;
        propMeta.supportTag = "prop";
        const AssetID propId = assets_.addAsset(fidelity_chart::kFirstAssetId + static_cast<uint32_t>(pi),
            propName, propMesh, propMeta, "");
        fidelityPropMesh_[pi] = propMesh;
        fidelityPropAsset_[pi] = propId;
    }

    // ---- Real CC0 4K glTF props from assets_src/models/ (one shared BLAS each) ----
    auto sameAssetPath = [](const std::string& a, const std::string& b) {
        if (a.size() != b.size()) return false;
        for (size_t i = 0; i < a.size(); ++i) {
            char ca = a[i];
            char cb = b[i];
            if (ca == '\\') ca = '/';
            if (cb == '\\') cb = '/';
            if (ca != cb) return false;
        }
        return true;
    };
    // Packaged builds cook glTF sources into <root>/<folder>/<folder>.glb, so the
    // declared source path differs from the registered one while the folder name
    // (the stable content id) stays the same. Match on that folder as well.
    auto assetFolder = [](const std::string& p) {
        const size_t end = p.find_last_of("/\\");
        if (end == std::string::npos || end == 0) return std::string();
        const size_t start = p.find_last_of("/\\", end - 1);
        const size_t from = (start == std::string::npos) ? 0 : start + 1;
        return p.substr(from, end - from);
    };
    auto sameAssetFolder = [&](const std::string& a, const std::string& b) {
        const std::string fa = assetFolder(a);
        const std::string fb = assetFolder(b);
        return !fa.empty() && fa == fb;
    };
    for (size_t mi = 0; mi < importedModels_.size(); ++mi) {
        const SandboxImportedModel& model = importedModels_[mi];
        if (model.vertices.empty() || model.indices.empty()) continue;
        AssetID aid = (model.assetIdHint != kInvalidAssetId)
            ? model.assetIdHint : (4000u + static_cast<AssetID>(mi));
        for (const CustomAssetDecl& decl : customAssets_) {
            if (sameAssetPath(decl.sourcePath, model.sourcePath) ||
                sameAssetFolder(decl.sourcePath, model.sourcePath)) {
                aid = decl.assetId;
                break;
            }
        }
        AssetMeta meta = model.meta;
        MeshAsset mesh;
        mesh.name = model.name;
        mesh.sourcePath = model.sourcePath;
        const MeshHandle handle = assets_.addMesh(model.name, model.vertices, model.indices,
            model.materialIndex, model.sourcePath);
        MeshAsset* ma = assets_.findMeshMutable(handle);
        if (ma != nullptr) {
            ma->boundsMin = model.boundsMin;
            ma->boundsMax = model.boundsMax;
            ma->centerOffset = model.centerOffset;
            ma->triangleMaterials = model.triangleMaterials;
        }
        const AssetID added = assets_.addAsset(aid, model.name, handle, meta, model.metaPath);
        sandboxPalette_.emplace_back(model.name, added);
        bool declared = false;
        for (const CustomAssetDecl& decl : customAssets_) {
            if (decl.assetId == added) {
                declared = true;
                break;
            }
        }
        if (!declared) {
            CustomAssetDecl decl;
            decl.assetId = added;
            decl.sourcePath = model.sourcePath;
            decl.metaPath = model.metaPath;
            decl.unitScale = 1.0f;
            customAssets_.push_back(std::move(decl));
        }
        std::printf("[asset] model %s: assetId=%u tris=%zu bounds=(%.2f %.2f %.2f)..(%.2f %.2f %.2f) collider=%s\n",
            model.name.c_str(), added, model.indices.size() / 3u,
            model.boundsMin.x, model.boundsMin.y, model.boundsMin.z,
            model.boundsMax.x, model.boundsMax.y, model.boundsMax.z,
            colliderTypeName(meta.colliderType));
        if (model.rig && model.rig->hasRig) {
            SkinnedModelEntry sm;
            sm.name = model.name;
            sm.rig = model.rig;
            sm.assetId = added;
            sm.paletteMesh = handle;
            sm.bindVertices = model.vertices;
            sm.indices = model.indices;
            sm.triangleMaterials = model.triangleMaterials;
            sm.materialIndex = model.materialIndex;
            sm.boundsMin = model.boundsMin;
            sm.boundsMax = model.boundsMax;
            sm.proceduralHumanoid = model.meta.proceduralHumanoid || sm.rig->proceduralHumanoid;
            sm.skipAnimLibrary = !model.meta.animLibrary;
            sm.animal = model.meta.supportTag == "fauna";
            // Character creation part labels (supportTag "character_part").
            sm.isCharacterPart = model.meta.isCharacterPart();
            sm.characterOwner = model.meta.character;
            sm.partCategory = model.meta.partCategory;
            sm.equipSlot = model.meta.equipSlot;
            sm.itemId = model.meta.itemId;
            sm.displayName = model.meta.displayName;
            sm.defaultEquipped = model.meta.defaultEquipped;
            RiggedModel& rig = *sm.rig;
            if (sm.proceduralHumanoid) rig.proceduralHumanoid = true;
            if (!model.meta.animIdle.empty()) {
                const int c = rig.findClip(model.meta.animIdle);
                if (c >= 0) rig.idleClip = c;
            }
            if (!model.meta.animWalk.empty()) {
                const int c = rig.findClip(model.meta.animWalk);
                if (c >= 0) rig.walkClip = c;
            }
            if (!model.meta.animRun.empty()) {
                const int c = rig.findClip(model.meta.animRun);
                if (c >= 0) rig.runClip = c;
            }
            if (!model.meta.animEat.empty()) {
                const int c = rig.findClip(model.meta.animEat);
                if (c >= 0) rig.eatClip = c;
            }
            if (!sm.proceduralHumanoid) {
                // Clip-driven rigs (creatures, exported characters): map the game's
                // animation keys onto the clips the model ships with.
                auto mapKey = [&](const char* key, const char* clipName) {
                    if (sm.clipKeys.count(key) != 0) return;
                    const int ci = rig.findClip(clipName);
                    if (ci >= 0) sm.clipKeys[key] = ci;
                };
                mapKey("idle", "Idle");
                mapKey("walk", "Walk");
                mapKey("run", "Run");
                mapKey("swordIdle", "Idle");
                mapKey("combatIdle", "Idle");
                mapKey("slash1", "Slash");
                mapKey("attack1", "Attack");
                mapKey("hit", "Hit");
                mapKey("swordDeath", "Death");
                mapKey("death", "Death");
            }
            rig.finalize();
            std::printf("[rig] model %s: joints=%zu clips=%zu procedural=%d animal=%d idle=%d walk=%d run=%d eat=%d influences=%zu verts=%zu\n",
                sm.name.c_str(), rig.jointNames.size(), rig.clips.size(),
                sm.proceduralHumanoid ? 1 : 0, sm.animal ? 1 : 0, rig.idleClip, rig.walkClip,
                rig.runClip, rig.eatClip, rig.influences.size(), sm.bindVertices.size());
            skinnedModels_.push_back(std::move(sm));
        }
    }

    // ---- Step 11: retargeted animation clip library -> humanoid rigs ----
    {
        RigClipLibrary lib;
        std::string libError;
        const std::string libPath = settings_.assetSrcDir + "/rigged/anim_library.glb";
        if (loadRigClipLibrary(libPath, lib, libError)) {
            std::printf("[anim] clip library loaded: %zu clips, %zu nodes from %s\n",
                lib.clips.size(), lib.jointNames.size(), libPath.c_str());
            struct KeyDef { const char* key; const char* clip; };
            static const KeyDef kKeyDefs[] = {
                {"idle", "sword_and_shield_idle"},
                // Unarmed walk: the retargeted Mixamo Walking clip (upright, relaxed
                // arms). The sword-and-shield walk is kept for the armed swordWalk.
                {"walk", "walking"},
                {"run", "running"},
                {"runStop", "run_to_stop"},
                {"combatIdle", "fighting_idle"},
                {"combatIntro", "standing_idle_to_fight_idle"},
                {"punch1", "fist_fight_a"},
                {"punch2", "hook_punch"},
                {"punch3", "punching_bag"},
                {"block", "center_block"},
                {"dodge", "sword_and_shield_crouch"},
                {"crouchIdle", "sword_and_shield_crouch_idle"},
                {"hit", "reaction"},
                {"shove", "shoved_reaction_with_spin"},
                {"fall", "falling_to_roll"},
                {"roll", "stand_to_roll"},
                {"getup", "standing_up"},
                {"crouchStand", "crouch_to_stand"},
                {"jump", "jump"},
                {"jumpForward", "forward_jump"},
                {"jumpDown", "jumping_down"},
                {"equip", "sheathing_sword"},
                {"unequip", "sheath_sword_1"},
                {"swordIdle", "sword_and_shield_idle"},
                {"swordWalk", "sword_and_shield_walk"},
                {"swordRun", "sword_and_shield_run"},
                {"slash1", "sword_and_shield_slash"},
                {"slash2", "sword_and_shield_slash_2"},
                {"slash3", "sword_and_shield_slash_3"},
                {"slash4", "sword_and_shield_slash_4"},
                {"slash5", "sword_and_shield_slash_5"},
                {"attack1", "sword_and_shield_attack"},
                {"attack2", "sword_and_shield_attack_2"},
                {"swordBlock", "sword_and_shield_block"},
                {"swordBlockIdle", "sword_and_shield_block_idle"},
                {"swordCrouchBlock", "sword_and_shield_crouch_block"},
                {"swordImpact", "sword_and_shield_impact"},
                {"swordKick", "sword_and_shield_kick"},
                {"swordDeath", "sword_and_shield_death"},
                {"swordCast", "sword_and_shield_casting"},
                {"swordPowerUp", "sword_and_shield_power_up"},
                {"swordTurn", "sword_and_shield_180_turn"},
                {"swordStrafe", "sword_and_shield_strafe"},
                {"taunt", "taunt"},
                {"battlecry", "standing_taunt_battlecry"},
                {"pray", "praying"},
                {"shootArrow", "shooting_arrow"},
                // Door / interaction clips: inwards = pull toward the player,
                // outwards = push away, opening = generic reach/open (pickup).
                {"openDoor", "opening_door_inwards"},
                {"openDoorOut", "open_door_outwards"},
                {"opening", "opening"},
                {"oldIdle", "old_man_idle"},
                {"bowIdle", "bow_standing_idle_01"},
                {"bowWalk", "bow_standing_walk_forward"},
                {"bowRun", "bow_standing_run_forward"},
            };
            for (SkinnedModelEntry& sm : skinnedModels_) {
                if (!sm.rig || !sm.proceduralHumanoid || sm.hasAnimLibrary || sm.skipAnimLibrary) continue;
                rigAppendClipLibrary(*sm.rig, lib);
                sm.hasAnimLibrary = true;
                auto resolve = [&](const char* clipName) -> int {
                    const std::string want(clipName);
                    for (size_t ci = 0; ci < sm.rig->clips.size(); ++ci) {
                        if (sm.rig->clips[ci].name == want) return static_cast<int>(ci);
                    }
                    return sm.rig->findClip(want);
                };
                for (const KeyDef& kd : kKeyDefs) {
                    const int ci = resolve(kd.clip);
                    if (ci >= 0) sm.clipKeys[kd.key] = ci;
                }
                std::printf("[anim] %s: clips=%zu keys=%zu idle=%d walk=%d slash=%d block=%d\n",
                    sm.name.c_str(), sm.rig->clips.size(), sm.clipKeys.size(),
                    sm.clipKeys.count("idle") ? sm.clipKeys["idle"] : -1,
                    sm.clipKeys.count("walk") ? sm.clipKeys["walk"] : -1,
                    sm.clipKeys.count("slash1") ? sm.clipKeys["slash1"] : -1,
                    sm.clipKeys.count("block") ? sm.clipKeys["block"] : -1);
            }
        } else {
            std::fprintf(stderr, "[anim] clip library unavailable: %s\n", libError.c_str());
        }
    }

    // ---- Step 11: procedural equipment meshes (longsword + round shield) ----
    // Phase 1: PBR brushed steel (material 10) + aged oak (material 11).
    {
        const uint32_t steelMat = 10u;
        const uint32_t oakMat = 11u;
        auto appendPart = [](std::vector<Vertex>& dstV, std::vector<uint32_t>& dstI,
                             const MeshAsset& part, const glm::mat4& xf) {
            const uint32_t base = static_cast<uint32_t>(dstV.size());
            const glm::mat3 nrm = glm::transpose(glm::inverse(glm::mat3(xf)));
            for (const Vertex& src : part.vertices) {
                Vertex vt = src;
                const glm::vec4 p = xf * glm::vec4(src.position[0], src.position[1], src.position[2], 1.0f);
                vt.position[0] = p.x;
                vt.position[1] = p.y;
                vt.position[2] = p.z;
                glm::vec3 n = nrm * glm::vec3(src.normal[0], src.normal[1], src.normal[2]);
                const float len = glm::length(n);
                if (len > 1e-6f) n /= len;
                vt.normal[0] = n.x;
                vt.normal[1] = n.y;
                vt.normal[2] = n.z;
                dstV.push_back(vt);
            }
            for (uint32_t i : part.indices) dstI.push_back(base + i);
        };
        const MeshAsset box = makeBoxMesh(steelMat);
        {
            std::vector<Vertex> sv;
            std::vector<uint32_t> si;
            // Hand-built longsword: tapered diamond-section blade with a central
            // ridge, crossguard, wrapped grip and pommel. Vertex normals are flat
            // per facet so the ridge catches light instead of reading as a slab.
            auto addTri = [&](glm::vec3 a, glm::vec3 b, glm::vec3 c,
                              const glm::vec3& hint) {
                glm::vec3 n = glm::cross(b - a, c - a);
                if (glm::dot(n, n) < 1e-12f) return;
                n = glm::normalize(n);
                glm::vec3 outDir = (a + b + c) / 3.0f - hint;
                if (glm::dot(n, outDir) < 0.0f) {
                    std::swap(b, c);
                    n = -n;
                }
                for (const glm::vec3& p : {a, b, c}) {
                    Vertex v{};
                    v.position[0] = p.x; v.position[1] = p.y; v.position[2] = p.z;
                    v.normal[0] = n.x; v.normal[1] = n.y; v.normal[2] = n.z;
                    sv.push_back(v);
                    si.push_back(static_cast<uint32_t>(sv.size() - 1u));
                }
            };
            auto addQuad = [&](const glm::vec3& a, const glm::vec3& b, const glm::vec3& c,
                               const glm::vec3& d, const glm::vec3& hint) {
                addTri(a, b, c, hint);
                addTri(a, c, d, hint);
            };
            struct BladeStation { float y, w, t; };
            // Slightly exaggerated blade thickness: the bevels and central fuller
            // need enough normal break angled away from the flat to catch key and
            // environment light when the blade is seen from the first person.
            static const BladeStation kStations[] = {
                {0.245f, 0.0290f, 0.0086f}, {0.42f, 0.0280f, 0.0082f},
                {0.62f, 0.0255f, 0.0072f},  {0.80f, 0.0220f, 0.0058f},
                {0.91f, 0.0180f, 0.0044f},  {0.975f, 0.0112f, 0.0026f},
                {1.000f, 0.0020f, 0.0007f},
            };
            // Fullered double-edged section: cutting bevel, ridge, recessed fuller,
            // mirrored underneath. Flat facets give the blade visible structure.
            constexpr int kBladePts = 14;
            auto stationPts = [](const BladeStation& s) {
                const float y = s.y, w = s.w, t = s.t;
                return std::array<glm::vec3, kBladePts>{
                    glm::vec3(-w, y, 0.0f), glm::vec3(-w * 0.86f, y, t * 0.60f),
                    glm::vec3(-w * 0.42f, y, t), glm::vec3(-w * 0.18f, y, t * 0.55f),
                    glm::vec3(w * 0.18f, y, t * 0.55f), glm::vec3(w * 0.42f, y, t),
                    glm::vec3(w * 0.86f, y, t * 0.60f), glm::vec3(w, y, 0.0f),
                    glm::vec3(w * 0.86f, y, -t * 0.60f), glm::vec3(w * 0.42f, y, -t),
                    glm::vec3(w * 0.18f, y, -t * 0.55f), glm::vec3(-w * 0.18f, y, -t * 0.55f),
                    glm::vec3(-w * 0.42f, y, -t), glm::vec3(-w * 0.86f, y, -t * 0.60f)};
            };
            const int nStations = static_cast<int>(sizeof(kStations) / sizeof(kStations[0]));
            for (int i = 0; i + 1 < nStations; ++i) {
                const auto a = stationPts(kStations[i]);
                const auto b = stationPts(kStations[i + 1]);
                const float yMid = (kStations[i].y + kStations[i + 1].y) * 0.5f;
                const glm::vec3 centre(0.0f, yMid, 0.0f);
                for (int k = 0; k < kBladePts; ++k) {
                    const int k2 = (k + 1) % kBladePts;
                    addQuad(a[k], b[k], b[k2], a[k2], centre);
                }
            }
            {
                const auto a = stationPts(kStations[nStations - 1]);
                const glm::vec3 tip(0.0f, 1.012f, 0.0f);
                const glm::vec3 centre(0.0f, 1.0f, 0.0f);
                for (int k = 0; k < kBladePts; ++k) {
                    const int k2 = (k + 1) % kBladePts;
                    addTri(a[k], tip, a[k2], centre);
                }
            }
            // Crossguard bar with gently flared end blocks: keep the quillons
            // slim so the guard reads as a bar across the blade, not a cube.
            appendPart(sv, si, box, glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.226f, 0.0f)) *
                glm::scale(glm::mat4(1.0f), glm::vec3(0.186f, 0.026f, 0.030f)));
            for (float sx : {-0.088f, 0.088f}) {
                appendPart(sv, si, box, glm::translate(glm::mat4(1.0f), glm::vec3(sx, 0.226f, 0.0f)) *
                    glm::scale(glm::mat4(1.0f), glm::vec3(0.024f, 0.034f, 0.034f)));
            }
            const MeshAsset sphere = makeSphereMesh(steelMat);
            appendPart(sv, si, sphere, glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.032f, 0.0f)) *
                glm::scale(glm::mat4(1.0f), glm::vec3(0.064f, 0.056f, 0.064f)));
            // Leather-wrapped grip appended last so the viewmodel can draw it in
            // the sleeve material while the body keeps one steel material.
            longswordGripIndexStart_ = static_cast<uint32_t>(si.size());
            const int gripSides = 8;
            auto addGripBand = [&](float y0, float y1, float radius) {
                for (int s = 0; s < gripSides; ++s) {
                    const float a0 = 6.2831853f * static_cast<float>(s) / gripSides;
                    const float a1 = 6.2831853f * static_cast<float>(s + 1) / gripSides;
                    const glm::vec3 p00(std::cos(a0) * radius, y0, std::sin(a0) * radius);
                    const glm::vec3 p10(std::cos(a1) * radius, y0, std::sin(a1) * radius);
                    const glm::vec3 p01(std::cos(a0) * radius, y1, std::sin(a0) * radius);
                    const glm::vec3 p11(std::cos(a1) * radius, y1, std::sin(a1) * radius);
                    const glm::vec3 c(0.0f, (y0 + y1) * 0.5f, 0.0f);
                    addQuad(p00, p10, p11, p01, c);
                }
            };
            addGripBand(0.052f, 0.208f, 0.0175f);
            for (float ry : {0.075f, 0.115f, 0.155f, 0.195f}) {
                addGripBand(ry - 0.008f, ry + 0.008f, 0.0208f);
            }
            longswordMeshHandle_ = assets_.addMesh("longsword", std::move(sv), std::move(si),
                steelMat, "procedural:longsword");
            MeshAsset* m = assets_.findMeshMutable(longswordMeshHandle_);
            if (m != nullptr) {
                m->boundsMin = glm::vec3(-0.125f, 0.0f, -0.035f);
                m->boundsMax = glm::vec3(0.125f, 1.012f, 0.035f);
            }
            AssetMeta weaponMeta;
            weaponMeta.colliderType = ColliderType::Box;
            weaponMeta.mass = 2.5f;
            weaponMeta.friction = 0.5f;
            weaponMeta.restitution = 0.1f;
            weaponMeta.supportTag = "weapon";
            longswordAssetId_ = assets_.addAsset(1960u, "longsword", longswordMeshHandle_,
                weaponMeta, "");
            sandboxPalette_.emplace_back("longsword", longswordAssetId_);
        }
        {
            const MeshAsset sphere = makeSphereMesh(oakMat);
            std::vector<Vertex> sv;
            std::vector<uint32_t> si;
            appendPart(sv, si, sphere, glm::scale(glm::mat4(1.0f), glm::vec3(0.64f, 0.64f, 0.10f)));
            appendPart(sv, si, sphere, glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, 0.055f)) *
                glm::scale(glm::mat4(1.0f), glm::vec3(0.16f, 0.16f, 0.12f)));
            shieldMeshHandle_ = assets_.addMesh("round_shield", std::move(sv), std::move(si),
                oakMat, "procedural:round_shield");
            MeshAsset* m = assets_.findMeshMutable(shieldMeshHandle_);
            if (m != nullptr) {
                m->boundsMin = glm::vec3(-0.34f, -0.34f, -0.10f);
                m->boundsMax = glm::vec3(0.34f, 0.34f, 0.16f);
            }
            AssetMeta shieldMeta;
            shieldMeta.colliderType = ColliderType::Box;
            shieldMeta.mass = 4.0f;
            shieldMeta.friction = 0.5f;
            shieldMeta.restitution = 0.1f;
            shieldMeta.supportTag = "weapon";
            shieldAssetId_ = assets_.addAsset(1961u, "round_shield", shieldMeshHandle_,
                shieldMeta, "");
            sandboxPalette_.emplace_back("round_shield", shieldAssetId_);
        }
        // Things to craft that have no model of their own. An installed model with the same name
        // in its folder can take their place in game.json.
        const auto addMade = [&](AssetID id, const char* name, uint32_t material, float mass, auto&& build) {
            std::vector<Vertex> sv;
            std::vector<uint32_t> si;
            std::vector<uint32_t> tm;
            build([&](const MeshAsset& part, const glm::mat4& xf, uint32_t mat) {
                appendPart(sv, si, part, xf);
                tm.resize(si.size() / 3u, mat);
            });
            const MeshHandle handle = assets_.addMesh(name, std::move(sv), std::move(si), material,
                std::string("procedural:") + name);
            if (MeshAsset* mesh = assets_.findMeshMutable(handle)) mesh->triangleMaterials = std::move(tm);
            AssetMeta made;
            made.colliderType = ColliderType::Box;
            made.mass = mass;
            made.friction = 0.7f;
            made.restitution = 0.05f;
            sandboxPalette_.emplace_back(name, assets_.addAsset(id, name, handle, made, ""));
        };
        const auto at = [](glm::vec3 centre, glm::vec3 size) {
            return glm::translate(glm::mat4(1.0f), centre) * glm::scale(glm::mat4(1.0f), size);
        };
        glm::vec3 boxSize(1.0f);
        if (!box.vertices.empty()) {
            glm::vec3 lo(1e9f), hi(-1e9f);
            for (const Vertex& v : box.vertices) {
                const glm::vec3 p(v.position[0], v.position[1], v.position[2]);
                lo = glm::min(lo, p);
                hi = glm::max(hi, p);
            }
            boxSize = glm::max(hi - lo, glm::vec3(1e-3f));
        }
        addMade(1984u, "wood_stick", 13u, 0.8f, [&](auto&& part) {
            for (int k = 0; k < 6; ++k) { // slightly crooked and tapered
                const float y = -0.40f + 0.16f * static_cast<float>(k);
                const float w = 0.034f - 0.0022f * static_cast<float>(k);
                part(box, at({0.006f * std::sin(static_cast<float>(k) * 1.7f), y, 0.005f * std::cos(static_cast<float>(k) * 2.3f)},
                    glm::vec3(w, 0.17f, w) / boxSize) * glm::rotate(glm::mat4(1.0f), 0.5f * static_cast<float>(k), glm::vec3(0, 1, 0)), 13u);
            }
        });
        addMade(1985u, "straw_bed", oakMat, 45.0f, [&](auto&& part) {
            const auto plank = [&](glm::vec3 c, glm::vec3 s, uint32_t mat) { part(box, at(c, s / boxSize), mat); };
            for (float x : {-0.46f, 0.46f}) {
                plank({x, 0.24f, 0.0f}, {0.07f, 0.16f, 2.0f}, oakMat);
                plank({x, 0.42f, -1.0f}, {0.09f, 0.84f, 0.09f}, oakMat);
                plank({x, 0.27f, 1.0f}, {0.09f, 0.54f, 0.09f}, oakMat);
            }
            plank({0.0f, 0.55f, -1.0f}, {0.84f, 0.34f, 0.05f}, oakMat);
            plank({0.0f, 0.34f, 1.0f}, {0.84f, 0.20f, 0.05f}, oakMat);
            for (int k = 0; k < 7; ++k) plank({0.0f, 0.22f, -0.84f + 0.28f * static_cast<float>(k)}, {0.86f, 0.03f, 0.14f}, 13u);
            plank({0.0f, 0.33f, 0.0f}, {0.84f, 0.20f, 1.90f}, 19u);          // straw
            plank({0.0f, 0.41f, 0.30f}, {0.90f, 0.09f, 1.28f}, 22u);         // blanket
            plank({0.0f, 0.45f, -0.70f}, {0.62f, 0.12f, 0.32f}, 22u);        // pillow
        });
        // A plate of ground: flat on top, deepest in the middle, with an uneven rim.
        const auto addPlate = [&](AssetID id, const char* name, bool road) {
            std::vector<Vertex> pv;
            std::vector<uint32_t> pi;
            const int around = 20;
            const float rings[4] = {0.0f, 0.24f, 0.44f, 0.60f};
            const auto put = [&](glm::vec3 p, glm::vec3 n) {
                Vertex v{};
                for (int c = 0; c < 3; ++c) {
                    v.position[c] = p[c];
                    v.normal[c] = n[c];
                }
                // Terrain reads u as openness; a road tiles by the metre.
                v.uv[0] = road ? p.x * 0.5f : 1.0f;
                v.uv[1] = road ? p.z * 0.5f : 0.0f;
                pv.push_back(v);
                return static_cast<uint32_t>(pv.size() - 1u);
            };
            for (int layer = 0; layer < 2; ++layer) { // top, then underside
                const float s = layer == 0 ? 1.0f : -1.0f;
                std::vector<uint32_t> last;
                for (int r = 0; r < 4; ++r) {
                    std::vector<uint32_t> ring;
                    for (int k = 0; k < (r == 0 ? 1 : around); ++k) {
                        const float a = 6.2831853f * static_cast<float>(k) / static_cast<float>(around);
                        const float wob = r == 0 ? 1.0f : 1.0f + 0.10f * std::sin(a * 3.0f + 1.0f) + 0.07f * std::sin(a * 7.0f + 2.0f);
                        const float x = std::cos(a) * rings[r] * wob, z = std::sin(a) * rings[r] * wob;
                        const float t = rings[r] / rings[3];
                        const float y = layer == 0 ? 0.0f : -(0.05f + 0.19f * (1.0f - t * t));
                        ring.push_back(put({x, y, z}, layer == 0 ? glm::vec3(0, 1, 0)
                            : glm::normalize(glm::vec3(x * 1.2f, -1.0f, z * 1.2f))));
                    }
                    for (int k = 0; r > 0 && k < around; ++k) {
                        const uint32_t a = ring[static_cast<size_t>(k)], b = ring[static_cast<size_t>((k + 1) % around)];
                        const uint32_t c = last[r == 1 ? 0u : static_cast<size_t>(k)];
                        const uint32_t d = last[r == 1 ? 0u : static_cast<size_t>((k + 1) % around)];
                        const auto tri = [&](uint32_t x, uint32_t y, uint32_t z) {
                            pi.push_back(x);
                            pi.push_back(s > 0.0f ? y : z);
                            pi.push_back(s > 0.0f ? z : y);
                        };
                        tri(c, b, a);
                        if (r > 1) tri(c, d, b);
                    }
                    last = std::move(ring);
                }
                if (layer == 1) { // the rim joins both; same order of points on either side
                    const uint32_t top = static_cast<uint32_t>(1 + around * 2);
                    const uint32_t bottom = static_cast<uint32_t>(1 + around * 3) + top;
                    for (uint32_t k = 0; k < static_cast<uint32_t>(around); ++k) {
                        const uint32_t n = (k + 1u) % static_cast<uint32_t>(around);
                        for (uint32_t q : {top + k, top + n, bottom + k, top + n, bottom + n, bottom + k}) pi.push_back(q);
                    }
                }
            }
            const MeshHandle handle = assets_.addMesh(name, std::move(pv), std::move(pi), road ? 7u : 0u,
                std::string("procedural:") + name);
            AssetMeta made;
            made.colliderType = ColliderType::Mesh;
            made.mass = 80.0f;
            made.friction = 0.9f;
            made.restitution = 0.0f;
            return assets_.addAsset(id, name, handle, made, "");
        };
        groundPlateAssetId_ = addPlate(1986u, "ground_plate", false);
        roadPlateAssetId_ = addPlate(1987u, "cobble_plate", true);
        std::printf("[anim] equipment meshes built: longsword + round_shield + wood_stick + straw_bed\n");
    }

    // ---- Phase 1B: pooled cobblestone rubble chunk asset (cobblestone PBR) ----
    {
        MeshAsset chunk = makeBoxMesh(7u);
        for (Vertex& v : chunk.vertices) {
            v.position[0] *= 0.24f;
            v.position[1] *= 0.14f;
            v.position[2] *= 0.20f;
        }
        cobbleChunkMeshHandle_ = assets_.addMesh("cobble_chunk", std::move(chunk.vertices),
            std::move(chunk.indices), 7u, "procedural:cobble_chunk");
        MeshAsset* cm = assets_.findMeshMutable(cobbleChunkMeshHandle_);
        if (cm != nullptr) {
            cm->boundsMin = glm::vec3(-0.12f, -0.07f, -0.10f);
            cm->boundsMax = glm::vec3(0.12f, 0.07f, 0.10f);
        }
        AssetMeta chunkMeta;
        chunkMeta.colliderType = ColliderType::Box;
        chunkMeta.mass = 2.0f;
        chunkMeta.friction = 0.7f;
        chunkMeta.restitution = 0.15f;
        chunkMeta.supportTag = "rubble";
        cobbleChunkAssetId_ = assets_.addAsset(1962u, "cobble_chunk", cobbleChunkMeshHandle_,
            chunkMeta, "");
    }

    loading(0.08f, "Raising the hills");
    // ---- Procedural SDF chunks registered as assets ----
    const int chunkCount = sdfWorld_.chunkCount();
    sandboxChunks_.resize(static_cast<size_t>(chunkCount));
    AssetMeta terrainMeta;
    terrainMeta.colliderType = ColliderType::Mesh;
    terrainMeta.mass = 0.0f;
    terrainMeta.friction = 0.8f;
    terrainMeta.restitution = 0.05f;
    terrainMeta.supportTag = "terrain";
    terrainMeta.snapGridMeters = grid.voxelSize;
    std::vector<Vertex> chunkVerts;
    std::vector<uint32_t> chunkIndices;
    for (int i = 0; i < chunkCount; ++i) {
        const glm::ivec3 c = sdfWorld_.chunkCoord(i);
        char name[64];
        std::snprintf(name, sizeof(name), "sdf_chunk_%d_%d_%d", c.x, c.y, c.z);
        SandboxChunkRender& cr = sandboxChunks_[static_cast<size_t>(i)];
        cr.assetId = 2000u + static_cast<AssetID>(i);
        cr.meshHandle = assets_.addMesh(name, {}, {}, 0, "procedural:sdf");
        assets_.addAsset(cr.assetId, name, cr.meshHandle, terrainMeta, "");
        glm::vec3 cbmin, cbmax;
        sdfWorld_.chunkWorldAabb(i, cbmin, cbmax);
        glm::vec3 mbmin(0.0f), mbmax(0.0f);
        if (sdfWorld_.meshChunk(i, chunkVerts, chunkIndices, mbmin, mbmax)) {
            MeshAsset* ma = assets_.findMeshMutable(cr.meshHandle);
            ma->vertices = chunkVerts;
            ma->indices = chunkIndices;
            ma->boundsMin = mbmin;
            ma->boundsMax = mbmax;
            ma->materialIndex = 0u;
            cr.hasMesh = true;
            cr.bmin = mbmin;
            cr.bmax = mbmax;
        } else {
            cr.hasMesh = false;
            cr.bmin = cbmin;
            cr.bmax = cbmax;
        }
    }

    loading(0.30f, "Planting the forest");
    // ---- Spawn bodies from manifest or deterministic defaults ----
    auto findAssetId = [&](AssetID id) -> const AssetRecord* { return assets_.findAsset(id); };
    auto appendBody = [&](AssetID id, const glm::mat4& transform, const glm::vec3& linVel,
                          const glm::vec3& angVel, bool awake, bool anchored = false,
                          bool sleeping = false, int materialOverrideId = -1,
                          uint64_t persistentId = 0, float damage = 0.0f, int health = -1,
                          bool lightExtinguished = false, const std::string& customName = std::string(),
                          bool locked = false, const std::string& group = std::string(),
                          uint64_t prefabSourceId = 0, int lightType = 0, float lightLumens = 0.0f,
                          float lightKelvin = 0.0f, float lightRadius = 0.0f,
                          float lightConeDeg = 0.0f, float lightFlicker = -1.0f,
                          bool lightCastShadow = true, int fractureMaterial = -1,
                          float fractureDensity = 1.0f, uint32_t fractureSeed = 0,
                          uint64_t fractureLockBits = 0,
                          const std::string& fractureStrongMask = std::string(),
                          const std::string& fractureDenseMask = std::string(),
                          int lightIesProfile = 0,
                          const std::string& destructBonds = std::string(),
                          uint64_t decalOwnerPid = 0) {
        const AssetRecord* rec = findAssetId(id);
        if (rec == nullptr) {
            rec = findAssetId(boxAssetId);
        }
        if (rec == nullptr) return;
        const MeshAsset* mesh = assets_.findMesh(rec->mesh);
        if (mesh == nullptr) return;
        SandboxBody body;
        body.persistentId = persistentId;
        body.assetId = rec->id;
        // Placeholder box for a model that is not installed here: saving keeps the real id.
        if (rec->id != id) body.missingAsset = id;
        body.mesh = rec->mesh;
        body.blasKey = mesh->blasKey;
        body.current = transform;
        body.previous = transform;
        body.linearVelocity = linVel;
        body.angularVelocity = angVel;
        body.awake = awake;
        body.sleeping = sleeping || !awake;
        body.anchored = anchored;
        body.materialOverrideId = materialOverrideId;
        body.fractureMaterial = fractureMaterial;
        body.fractureDensity = fractureDensity;
        body.fractureSeed = fractureSeed;
        body.fractureLockBits = fractureLockBits;
        for (char c : fractureStrongMask) body.fractureStrong.push_back(c == '1' ? 1u : 0u);
        for (char c : fractureDenseMask) body.fractureDense.push_back(c == '1' ? 1u : 0u);
        body.customName = customName;
        body.group = group;
        body.prefabSourceId = prefabSourceId;
        body.locked = locked;
        body.damage = damage;
        body.health = health;
        body.lightExtinguished = lightExtinguished;
        body.lightType = lightType;
        body.lightLumens = lightLumens;
        body.lightKelvin = lightKelvin;
        body.lightRadius = lightRadius;
        body.lightConeDeg = lightConeDeg;
        body.lightFlicker = lightFlicker;
        body.lightCastShadow = lightCastShadow;
        body.lightIesProfile = std::clamp(lightIesProfile, 0, ies::kMaxProfiles);
        body.destructBonds = destructBonds;
        body.decalOwnerPid = decalOwnerPid;
        body.physicsIndex = -1;
        const glm::vec3 ext = mesh->boundsMax - mesh->boundsMin;
        body.halfExtents = glm::max(ext * 0.5f, glm::vec3(0.05f));
        sandboxBodies_.push_back(body);
    };
    if (loadedManifest) {
        for (const ManifestInstance& inst : manifest.instances) {
            appendBody(inst.assetId, inst.transform, inst.linearVelocity,
                inst.angularVelocity, inst.awake, inst.anchored, inst.sleeping,
                inst.materialOverrideId, inst.persistentId, inst.damage, inst.health,
                inst.lightExtinguished, inst.customName, inst.locked, inst.group,
                inst.prefabSourceId, inst.lightType, inst.lightLumens, inst.lightKelvin,
                inst.lightRadius, inst.lightConeDeg, inst.lightFlicker, inst.lightCastShadow,
                inst.fractureMaterial, inst.fractureDensity, inst.fractureSeed,
                inst.fractureLockBits, inst.fractureStrongHex, inst.fractureDenseHex,
                inst.lightIesProfile, inst.destructBondsHex, inst.decalOwnerPid);
            if (!inst.breakRecipe.empty() && !sandboxBodies_.empty() &&
                sandboxBodies_.back().missingAsset != kInvalidAssetId) {
                sandboxBodies_.back().breakRecipe = inst.breakRecipe; // kept for when the model is back
            } else if (!inst.breakRecipe.empty() && !sandboxBodies_.empty() &&
                !applyBreakRecipe(sandboxBodies_.back(), inst.breakRecipe)) {
                sandboxBodies_.pop_back(); // the asset changed too much for this piece to exist
            }
        }
        createRoads(manifest.roads);
        placeDressing(manifest.dressing);
        people_ = manifest.people;
        personGone_.assign(people_.size(), false);
        // E21 decal tiles restored from the manifest: resolve owner-local frames and
        // keep them out of physics (pure visual patches following their owners).
        for (SandboxBody& d : sandboxBodies_) {
            if (d.decalOwnerPid == 0) continue;
            d.anchored = true;
            d.awake = false;
            d.sleeping = true;
            d.physicsIndex = -1;
            d.staticIndex = -1;
            d.health = -1;
            d.decalStartPos = glm::vec3(d.current[3]);
            if (d.decalOwnerPid == decal::kWorldOwner) {
                d.decalLocal = d.current; // terrain/world decal: local equals world
            } else {
                const int ownerIdx = findBodyIndexByPersistentId(d.decalOwnerPid);
                if (ownerIdx >= 0) {
                    const glm::mat4 ownerWorld =
                        sandboxBodies_[static_cast<size_t>(ownerIdx)].current;
                    d.decalLocal = glm::inverse(ownerWorld) * d.current;
                    d.current = ownerWorld * d.decalLocal;
                    d.previous = d.current;
                } else {
                    d.decalLocal = d.current;
                }
            }
            const float det = std::fabs(glm::determinant(glm::mat3(d.decalLocal)));
            d.decalSize = std::clamp(std::cbrt(std::max(det, 1e-6f)), 0.2f, 8.0f);
        }
        // Re-group restored tiles into placements: siblings share owner and local frame.
        for (size_t i = 0; i < sandboxBodies_.size(); ++i) {
            SandboxBody& d = sandboxBodies_[i];
            if (d.decalOwnerPid == 0 || d.decalPlacementId != 0) continue;
            d.decalPlacementId = d.persistentId;
            for (size_t j = i + 1; j < sandboxBodies_.size(); ++j) {
                SandboxBody& o = sandboxBodies_[j];
                if (o.decalOwnerPid != d.decalOwnerPid || o.decalPlacementId != 0) continue;
                bool same = true;
                for (int c = 0; c < 4 && same; ++c) {
                    for (int r = 0; r < 4; ++r) {
                        if (std::fabs(o.decalLocal[c][r] - d.decalLocal[c][r]) > 1e-5f) {
                            same = false;
                            break;
                        }
                    }
                }
                if (same) o.decalPlacementId = d.decalPlacementId;
            }
        }
    } else {
        // Starter showcase: courtyard cobble pad + 2-story medieval keep + carved ridge tunnel.
        auto findPaletteAsset = [&](const char* name) -> AssetID {
            for (const auto& entry : sandboxPalette_) {
                if (entry.first == name) return entry.second;
            }
            return kInvalidAssetId;
        };
        auto placeAnchor = [&](const char* name, const glm::vec3& pos, float yawDeg = 0.0f) {
            const AssetID aid = findPaletteAsset(name);
            if (aid == kInvalidAssetId) return;
            const glm::mat4 model = glm::translate(glm::mat4(1.0f), pos) *
                glm::rotate(glm::mat4(1.0f), glm::radians(yawDeg), glm::vec3(0.0f, 1.0f, 0.0f));
            appendBody(aid, model, glm::vec3(0.0f), glm::vec3(0.0f), false, true, true, -1);
        };
        const float kx0 = -6.0f;
        const float kx1 = -4.0f;
        const float kz0 = -3.0f;
        const float kz1 = -1.0f;
        // Foundations (top flush with y=0 ground).
        for (float fx : {kx0, kx1}) {
            for (float fz : {kz0, kz1}) {
                placeAnchor("stone_foundation", {fx, -0.5f, fz});
            }
        }
        // Ground story walls (front z=0, back z=-4, left x=-7, right x=-3).
        placeAnchor("stone_wall_window", {kx0, 1.5f, 0.0f});
        placeAnchor("stone_wall_door", {kx1, 1.5f, 0.0f});
        placeAnchor("stone_wall_window", {kx0, 1.5f, -4.0f});
        placeAnchor("stone_wall", {kx1, 1.5f, -4.0f});
        placeAnchor("stone_wall_window", {-7.0f, 1.5f, kz0}, 90.0f);
        placeAnchor("stone_wall", {-7.0f, 1.5f, kz1}, 90.0f);
        placeAnchor("stone_wall", {-3.0f, 1.5f, kz0}, 90.0f);
        placeAnchor("stone_wall_window", {-3.0f, 1.5f, kz1}, 90.0f);
        // Upper story walls (center y=4.5, top y=6).
        placeAnchor("stone_wall_window", {kx0, 4.5f, 0.0f});
        placeAnchor("stone_wall_window", {kx1, 4.5f, 0.0f});
        placeAnchor("stone_wall", {kx0, 4.5f, -4.0f});
        placeAnchor("stone_wall_window", {kx1, 4.5f, -4.0f});
        placeAnchor("stone_wall", {-7.0f, 4.5f, kz0}, 90.0f);
        placeAnchor("stone_wall_window", {-7.0f, 4.5f, kz1}, 90.0f);
        placeAnchor("stone_wall_window", {-3.0f, 4.5f, kz0}, 90.0f);
        placeAnchor("stone_wall", {-3.0f, 4.5f, kz1}, 90.0f);
        // Mezzanine floor (right half), wood stairs, covered roof + battlement terrace.
        placeAnchor("wood_floor", {kx1, 2.875f, kz0});
        placeAnchor("wood_floor", {kx1, 2.875f, kz1});
        placeAnchor("wood_stairs", {kx0, 1.5f, -2.0f});
        placeAnchor("roof_slope", {kx0, 6.75f, kz0});
        placeAnchor("roof_slope", {kx1, 6.75f, kz0});
        placeAnchor("wood_floor", {kx0, 5.875f, kz1});
        placeAnchor("wood_floor", {kx1, 5.875f, kz1});
        placeAnchor("battlement", {kx0, 6.5f, 0.0f});
        placeAnchor("battlement", {kx1, 6.5f, 0.0f});
        placeAnchor("battlement", {-7.0f, 6.5f, kz1}, 90.0f);
        placeAnchor("battlement", {-3.0f, 6.5f, kz1}, 90.0f);
        // Courtyard POM cobble slabs: raised 5 cm proud of the SDF pad so
        // brown_mud_leaves_01 cannot poke through the slab gaps.
        for (float sx : {-6.0f, -4.0f, -2.0f, 0.0f, 2.0f, 4.0f}) {
            for (float sz : {1.0f, 3.0f, 5.0f, 7.0f}) {
                // Outer ring sinks 1.5 cm so the perimeter melts into the terrain.
                const bool border = (sx <= -6.0f || sx >= 4.0f || sz <= 1.0f || sz >= 7.0f);
                placeAnchor("cobble_slab", {sx, border ? 0.035f : 0.05f, sz});
            }
        }
        // Phase 1B: 3D stone curb edging around the courtyard + keep threshold.
        for (float sx : {-6.0f, -4.0f, -2.0f, 0.0f, 2.0f, 4.0f}) {
            placeAnchor("stone_kerb", {sx, 0.02f, 8.08f});
        }
        for (float sz : {1.0f, 3.0f, 5.0f, 7.0f}) {
            placeAnchor("stone_kerb", {5.08f, 0.02f, sz}, 90.0f);
            placeAnchor("stone_kerb", {-7.08f, 0.02f, sz}, 90.0f);
        }
        for (float sx : {0.0f, 2.0f, 4.0f}) {
            placeAnchor("stone_kerb", {sx, 0.02f, -0.08f});
        }
        // Plinth transition along the keep facade: aligned door threshold + base
        // kerbs that hide wall-to-wall and wall-to-courtyard seams.
        placeAnchor("stone_kerb", {kx1, 0.02f, 0.28f});
        placeAnchor("stone_kerb", {kx0, 0.02f, 0.12f});
        for (float pz : {-3.0f, -1.0f}) {
            placeAnchor("stone_kerb", {-7.08f, 0.02f, pz}, 90.0f);
            placeAnchor("stone_kerb", {-2.92f, 0.02f, pz}, 90.0f);
        }
        for (float px : {kx0, kx1}) {
            placeAnchor("stone_kerb", {px, 0.02f, -4.08f});
        }
        auto groundYAt = [&](float gx, float gz) -> float {
            float lo = -6.0f;
            float hi = 32.0f;
            for (int i = 0; i < 44; ++i) {
                const float mid = 0.5f * (lo + hi);
                if (sdfWorld_.sdfGlobal(glm::vec3(gx, mid, gz)) < 0.0f) {
                    lo = mid;
                } else {
                    hi = mid;
                }
            }
            return lo;
        };
        // Real CC0 4K glTF props from assets_src/models/: each unique model is
        // registered once (one shared BLAS) and placed via TLAS transforms.
        auto findModelRecord = [&](const char* name) -> const AssetRecord* {
            for (const auto& entry : sandboxPalette_) {
                if (entry.first == name) return assets_.findAsset(entry.second);
            }
            // Imported scans register as scan_<folder>; allow the starter layout
            // to reference either bare or prefixed names.
            const std::string prefixed = std::string("scan_") + name;
            for (const auto& entry : sandboxPalette_) {
                if (entry.first == prefixed) return assets_.findAsset(entry.second);
            }
            return nullptr;
        };
        auto placeModel = [&](const char* name, const glm::vec3& groundPos, float yawDeg,
                              float scale, bool anchored, float sink = 0.0f) {
            const AssetRecord* rec = findModelRecord(name);
            if (rec == nullptr) {
                std::fprintf(stderr, "[sandbox] imported model %s missing; skipping placement\n", name);
                return;
            }
            const MeshAsset* mesh = assets_.findMesh(rec->mesh);
            const float halfY = (mesh != nullptr)
                ? 0.5f * (mesh->boundsMax.y - mesh->boundsMin.y) : 0.5f;
            // Phase 1B: sink photogrammetry scan ground skirts below the courtyard.
            const float sinkEff = sink + ((std::string(name).rfind("scan_", 0) == 0) ? 0.18f : 0.0f);
            const glm::vec3 pos(groundPos.x, groundPos.y + halfY * scale - sinkEff * scale, groundPos.z);
            const glm::mat4 model = glm::translate(glm::mat4(1.0f), pos) *
                glm::rotate(glm::mat4(1.0f), glm::radians(yawDeg), glm::vec3(0.0f, 1.0f, 0.0f)) *
                glm::scale(glm::mat4(1.0f), glm::vec3(scale));
            appendBody(rec->id, model, glm::vec3(0.0f), glm::vec3(0.0f),
                !anchored, anchored, anchored, -1);
        };
        const float kCourt = 0.12f;     // top of the courtyard POM cobble slabs (raised)
        const float kKeepFloor = 0.0f;  // foundation tops flush with ground
        // Wooden barrels: courtyard cluster + keep interior.
        placeModel("wine_barrel_01", {-1.30f, kCourt, 1.90f}, 15.0f, 1.0f, false, 0.005f);
        placeModel("wine_barrel_01", {2.95f, kCourt, 5.30f}, 40.0f, 1.0f, false, 0.005f);
        placeModel("wine_barrel_01", {-4.55f, kKeepFloor, -2.45f}, 70.0f, 1.0f, false, 0.005f);
        // Chests: courtyard supply cluster + keep interior.
        placeModel("treasure_chest", {1.35f, kCourt, 6.15f}, -25.0f, 1.0f, false, 0.005f);
        placeModel("treasure_chest", {-0.55f, kCourt, 6.65f}, 12.0f, 1.0f, false, 0.005f);
        placeModel("treasure_chest", {-3.55f, kKeepFloor, -3.35f}, 0.0f, 1.0f, false, 0.005f);
        // Iron lanterns flank the keep doorway; a third warms the keep interior
        // (Slice 5 point light auto-attach).
        placeModel("Lantern_01", {-5.15f, kKeepFloor, 0.52f}, 20.0f, 1.6f, true);
        placeModel("Lantern_01", {-2.85f, kKeepFloor, 0.52f}, -15.0f, 1.6f, true);
        placeModel("Lantern_01", {-4.35f, kKeepFloor, -1.55f}, 25.0f, 1.4f, true);
        // Slice 5 banquet dressing: imported Poly Haven food + brassware.
        placeModel("zz_brass_candleholders", {-3.55f, kKeepFloor, -0.80f}, 15.0f, 1.0f, true);
        placeModel("zz_brass_goblets", {-4.15f, kKeepFloor, -0.72f}, -20.0f, 1.0f, true);
        placeModel("zz_wooden_bowl_01", {-4.75f, kKeepFloor, -0.82f}, 30.0f, 1.0f, true);
        placeModel("zz_bananas", {-5.20f, kKeepFloor, -0.95f}, 10.0f, 1.0f, true);
        // Banquet props (converted from medieval_banquet_high.zip via
        // tools/fbx_to_glb.py): placed inside the keep when loaded
        // (--preload-scans on or a scene manifest that references them).
        placeModel("zzz_banquet_wjojcfp", {-4.25f, kKeepFloor, -0.85f}, 20.0f, 1.0f, false, 0.004f);
        placeModel("zzz_banquet_wd5ffbnaa", {-5.15f, kKeepFloor, -2.95f}, -35.0f, 1.0f, false, 0.004f);
        placeModel("zzz_banquet_ukqocheaw", {-3.65f, kKeepFloor, -2.65f}, 110.0f, 1.0f, false, 0.004f);
        // Wooden stools: keep interior + courtyard.
        placeModel("folding_wooden_stool", {-3.65f, kKeepFloor, -1.55f}, 30.0f, 1.0f, false, 0.005f);
        placeModel("folding_wooden_stool", {3.55f, kCourt, 3.20f}, -50.0f, 1.0f, false, 0.005f);
        // Boulder cluster framing the ridge cave mouth.
        struct BoulderPlace { float x; float z; float yaw; float scale; float sink; };
        const BoulderPlace boulders[] = {
            {14.10f, 21.05f, 20.0f, 1.55f, 0.10f},
            {21.90f, 21.35f, 130.0f, 1.80f, 0.12f},
            {16.20f, 22.55f, 75.0f, 1.15f, 0.08f},
            {20.35f, 22.85f, 210.0f, 1.30f, 0.10f},
        };
        for (const BoulderPlace& bp : boulders) {
            placeModel("boulder_01", {bp.x, groundYAt(bp.x, bp.z), bp.z}, bp.yaw, bp.scale, true, bp.sink);
        }
        // Fern clumps break up stone edges and the cave mouth.
        struct FernPlace { float x; float z; float yaw; float scale; };
        const FernPlace ferns[] = {
            {-7.65f, 0.85f, 20.0f, 1.35f},
            {-2.35f, -4.65f, 140.0f, 1.25f},
            {12.60f, 19.55f, 55.0f, 1.45f},
            {22.85f, 17.45f, 200.0f, 1.55f},
            {18.35f, 23.65f, 280.0f, 1.30f},
        };
        for (const FernPlace& fp : ferns) {
            placeModel("fern_02", {fp.x, groundYAt(fp.x, fp.z), fp.z}, fp.yaw, fp.scale, true, 0.02f);
        }
        // Phase 1B: perimeter dressing — mossy rocks, grass/dandelion tufts poking
        // through seams, bark/leaf debris in corners (breaks the slab rectangle).
        struct DressingPlace { const char* name; float x; float z; float yaw; float scale; float sink; };
        const DressingPlace courtyardDressing[] = {
            {"zz_rock_moss_set_01", -7.35f, 8.28f, 20.0f, 0.80f, 0.05f},
            {"zz_rock_moss_set_02", 5.35f, 8.32f, 140.0f, 0.75f, 0.05f},
            {"zz_rock_moss_set_01", 5.42f, 0.42f, 250.0f, 0.60f, 0.04f},
            {"zz_rock_moss_set_02", -7.42f, 1.15f, 60.0f, 0.70f, 0.05f},
            {"zz_rock_moss_set_01", -3.10f, 8.36f, 310.0f, 0.55f, 0.04f},
            {"zz_rock_moss_set_02", 1.90f, -0.14f, 15.0f, 0.50f, 0.04f},
            {"zz_grass_bermuda_01", -7.25f, 3.10f, 15.0f, 1.00f, 0.02f},
            {"zz_grass_bermuda_01", 5.25f, 3.90f, 95.0f, 1.10f, 0.02f},
            {"zz_grass_bermuda_01", -1.00f, 8.32f, 200.0f, 0.95f, 0.02f},
            {"zz_grass_medium_01", 5.28f, 6.40f, 40.0f, 0.85f, 0.02f},
            {"zz_grass_medium_01", -7.28f, 6.65f, 175.0f, 0.90f, 0.02f},
            {"zz_dandelion_01", -7.20f, 4.65f, 0.0f, 0.90f, 0.01f},
            {"zz_dandelion_01", 5.22f, 2.35f, 130.0f, 0.85f, 0.01f},
            {"zz_dandelion_01", 1.45f, 8.30f, 70.0f, 0.80f, 0.01f},
            {"zz_bark_debris_01", -7.15f, 7.55f, 25.0f, 0.55f, 0.01f},
            {"zz_bark_debris_01", 5.15f, 7.55f, 290.0f, 0.50f, 0.01f},
            {"zz_bark_debris_01", 3.40f, 8.28f, 140.0f, 0.45f, 0.01f},
        };
        for (const DressingPlace& dp : courtyardDressing) {
            placeModel(dp.name, {dp.x, groundYAt(dp.x, dp.z), dp.z}, dp.yaw, dp.scale, true, dp.sink);
        }

        const int bodyCount = std::clamp(settings_.sandboxBodyCount, 0, 512);
        uint32_t rng = 0xC0FFEE11u ^ static_cast<uint32_t>(terrainSeed);
        auto nextRand = [&]() -> float {
            rng = rng * 1664525u + 1013904223u;
            return static_cast<float>((rng >> 8u) & 0xFFFFFFu) / 16777216.0f;
        };
        const AssetID propIds[3] = {boxAssetId, sphereAssetId, capsuleAssetId};
        for (int i = 0; i < bodyCount; ++i) {
            const AssetID id = propIds[i % 3];
            const bool onRidge = (i % 4) == 0;
            glm::vec3 pos;
            if (onRidge) {
                pos = glm::vec3(14.0f + 7.0f * nextRand(), 13.4f + 1.4f * nextRand(),
                    -9.0f + 18.0f * nextRand());
            } else {
                // Open ground east/north of the keep and behind the courtyard:
                // clear of walls, doorways and cobbles so settling bodies pile
                // on the pad instead of jamming into the starter buildings.
                pos = glm::vec3(-1.5f + 12.0f * nextRand(), 0.9f + 1.4f * nextRand(),
                    -9.5f + 9.0f * nextRand());
            }
            const float yaw = nextRand() * 6.2831853f;
            const float tiltX = (nextRand() - 0.5f) * 0.35f;
            const float tiltZ = (nextRand() - 0.5f) * 0.35f;
            const float scale = 0.65f + 0.85f * nextRand();
            glm::mat4 model = glm::translate(glm::mat4(1.0f), pos) *
                glm::rotate(glm::mat4(1.0f), yaw, glm::vec3(0.0f, 1.0f, 0.0f)) *
                glm::rotate(glm::mat4(1.0f), tiltX, glm::vec3(1.0f, 0.0f, 0.0f)) *
                glm::rotate(glm::mat4(1.0f), tiltZ, glm::vec3(0.0f, 0.0f, 1.0f)) *
                glm::scale(glm::mat4(1.0f), glm::vec3(scale));
            appendBody(id, model, glm::vec3(0.0f), glm::vec3(0.0f), true);
        }
    }

    loading(0.42f, "Laying stone and timber");
    // ---- Jolt physics: static chunk MeshShapes + dynamic AssetMeta bodies ----
    if (settings_.joltEnabled) {
        std::string physError;
        const bool deterministicPhysics = headlessCapture_ && settings_.physicsThreads <= 0;
        if (physics_.init("sandbox", settings_.physicsThreads, deterministicPhysics, physError)) {
            physicsActive_ = true;
            // Only anchored bodies use static MeshShapes; dynamic props use
            // Box/Capsule/Sphere colliders from their .meta.json sidecars, so
            // skip the expensive MeshShape build for purely dynamic meshes.
            std::vector<char> meshNeedsStatic(assets_.meshCount() + 2u, 0);
            for (const SandboxBody& body : sandboxBodies_) {
                if (body.anchored && body.decalOwnerPid == 0 && body.mesh < meshNeedsStatic.size()) {
                    meshNeedsStatic[body.mesh] = 1;
                }
            }
            for (const MeshAsset& mesh : assets_.meshes()) {
                if (mesh.indices.empty() || mesh.vertices.empty()) continue;
                if (mesh.handle < meshNeedsStatic.size() && !meshNeedsStatic[mesh.handle]) continue;
                physics_.registerStaticShape(mesh.handle, mesh.vertices.data(),
                    static_cast<uint32_t>(mesh.vertices.size()), mesh.indices.data(),
                    static_cast<uint32_t>(mesh.indices.size()));
            }
            for (int i = 0; i < chunkCount; ++i) {
                SandboxChunkRender& cr = sandboxChunks_[static_cast<size_t>(i)];
                const MeshAsset* mesh = assets_.findMesh(cr.meshHandle);
                glm::vec3 cbmin, cbmax;
                sdfWorld_.chunkWorldAabb(i, cbmin, cbmax);
                if (cr.hasMesh && mesh != nullptr && !mesh->indices.empty()) {
                    physics_.updateChunk(i, mesh->vertices.data(),
                        static_cast<uint32_t>(mesh->vertices.size()), mesh->indices.data(),
                        static_cast<uint32_t>(mesh->indices.size()), cbmin, cbmax);
                }
            }
            for (size_t bi = 0; bi < sandboxBodies_.size();) {
                SandboxBody& body = sandboxBodies_[bi];
                const AssetRecord* rec = assets_.findAsset(body.assetId);
                if (rec == nullptr) {
                    sandboxBodies_.erase(sandboxBodies_.begin() + static_cast<std::ptrdiff_t>(bi));
                    continue;
                }
                std::string bodyError;
                if (body.anchored) {
                    if (body.decalOwnerPid != 0 || body.assetId == 3106u) { // decals, waterfalls
                        // E21 decal tiles have no collider and never block picks/rays.
                        body.physicsIndex = -1;
                        body.staticIndex = -1;
                        ++bi;
                        continue;
                    }
                    const MeshAsset* mesh = assets_.findMesh(body.mesh);
                    const int staticIdx = (mesh != nullptr)
                        ? physics_.addStaticBody(mesh->handle, body.current,
                            rec->meta.friction, rec->meta.restitution, bodyError)
                        : -1;
                    if (staticIdx < 0) {
                        std::fprintf(stderr, "[jolt] anchored body %zu add failed: %s\n", bi,
                            bodyError.c_str());
                    }
                    // Static bodies never move: leave physicsIndex at -1 so the
                    // per-frame dynamic state pull never overwrites the render
                    // transform (staticIdx indexes staticBodies, not bodies).
                    body.physicsIndex = -1;
                    body.staticIndex = staticIdx;
                    ++bi;
                    continue;
                }
                SandboxPhysicsBodyDesc desc;
                desc.assetId = body.assetId;
                desc.colliderType = rec->meta.colliderType;
                desc.mass = rec->meta.mass;
                desc.friction = rec->meta.friction;
                desc.restitution = rec->meta.restitution;
                desc.transform = body.current;
                desc.linearVelocity = body.linearVelocity;
                desc.angularVelocity = body.angularVelocity;
                desc.sleeping = body.sleeping;
                desc.halfExtents = body.halfExtents;
                std::vector<glm::vec3> hull;
                if (body.breakSource != kInvalidAssetId) {
                    if (const MeshAsset* mesh = assets_.findMesh(body.mesh)) {
                        for (const Vertex& v : mesh->vertices) {
                            hull.emplace_back(v.position[0], v.position[1], v.position[2]);
                        }
                    }
                    desc.hullPoints = &hull;
                    desc.colliderType = ColliderType::Box;
                }
                const int pidx = physics_.addBody(desc, bodyError);
                if (pidx < 0) {
                    std::fprintf(stderr, "[jolt] body %zu add failed: %s\n", bi, bodyError.c_str());
                    sandboxBodies_.erase(sandboxBodies_.begin() + static_cast<std::ptrdiff_t>(bi));
                    continue;
                }
                body.physicsIndex = pidx;
                ++bi;
            }
            std::vector<SandboxPhysicsBodyState> statesTmp;
            physics_.getBodyStates(statesTmp);
            for (size_t bi = 0; bi < sandboxBodies_.size(); ++bi) {
                SandboxBody& body = sandboxBodies_[bi];
                if (!body.anchored && body.physicsIndex >= 0 &&
                    static_cast<size_t>(body.physicsIndex) < statesTmp.size()) {
                    body.current = statesTmp[static_cast<size_t>(body.physicsIndex)].transform;
                    body.previous = body.current;
                }
            }
            std::printf("[jolt] %zu dynamic bodies, %zu static chunk shapes, substep %.5f s\n",
                physics_.bodyCount(), physics_.staticChunkCount(), settings_.physicsSubstepDt);
        } else {
            std::fprintf(stderr, "[jolt] init failed: %s\n", physError.c_str());
        }
    }
    if (settings_.debrisStressAwake > 0 || settings_.debrisStressAsleep > 0) {
        spawnDebrisStress(settings_.debrisStressAwake, settings_.debrisStressAsleep);
    }

    loading(0.62f, "Waking the village");
    // ---- Step 4: procedural rigged humanoid NPC asset + pre-spawned avatar ----
    if (!npcRigBuilt_) {
        npcRig_.build();
        npcRigBuilt_ = true;
    }
    {
        std::vector<Vertex> npcVerts;
        std::vector<uint32_t> npcIndices;
        npcRig_.createMesh(npcVerts, npcIndices);
        const std::string npcMetaPath = settings_.assetSrcDir + "/sandbox/npc_humanoid.meta.json";
        npcMeshHandle_ = assets_.addMesh("npc_humanoid", npcVerts, npcIndices, 9u, npcMetaPath);
        MeshAsset* npcMeshPtr = assets_.findMeshMutable(npcMeshHandle_);
        if (npcMeshPtr != nullptr) {
            npcMeshPtr->boundsMin = npcRig_.boundsMin();
            npcMeshPtr->boundsMax = npcRig_.boundsMax();
        }
        AssetMeta npcMeta;
        npcMeta.colliderType = ColliderType::Capsule;
        npcMeta.mass = 72.0f;
        npcMeta.friction = 0.6f;
        npcMeta.restitution = 0.05f;
        npcMeta.supportTag = "npc";
        npcAssetId_ = assets_.addAsset(1900u, "npc_humanoid", npcMeshHandle_, npcMeta, npcMetaPath);
        // npc_humanoid removed from the project palette/roster (procedural fallback mesh only).
        const AssetRecord* npcRec = assets_.findAsset(npcAssetId_);
        const MeshAsset* npcMesh = assets_.findMesh(npcMeshHandle_);
        if (npcRec != nullptr && npcMesh != nullptr) {
            // Keeper guard: stand just to the right of the scene's spawn point
            // facing the player, so it never blocks the entry view or spawns
            // inside a newly built interior (used to sit at a fixed -5, 2.8).
            float npcSpawnX = -5.0f;
            float npcSpawnZ = 2.8f;
            float npcSpawnYaw = 0.0f;
            if (playerPose_.present) {
                const float cy = std::cos(playerPose_.yaw);
                const float sy = std::sin(playerPose_.yaw);
                npcSpawnX = playerPose_.position.x + 2.8f * cy;
                npcSpawnZ = playerPose_.position.z + 2.8f * sy;
                npcSpawnYaw = std::atan2(-cy, -sy);
            }
            const float ground = sandboxTerrainHeightAt(npcSpawnX, npcSpawnZ);
            npcPos_ = glm::vec3(npcSpawnX, ground, npcSpawnZ);
            npcYaw_ = npcSpawnYaw; // facing the player's spawn point
            npcYawTarget_ = npcYaw_;
            const glm::mat4 npcXform = glm::translate(glm::mat4(1.0f), npcPos_) *
                glm::rotate(glm::mat4(1.0f), npcYaw_, glm::vec3(0.0f, 1.0f, 0.0f));
            npcSkinnedIndex_ = -1;
            // Step 11: prefer a rigged MakeHuman character for the keeper NPC.
            // A scene with people of its own has no use for the lone keeper.
            if (!people_.empty()) npcActive_ = false;
            int charModel = -1;
            const std::string wantModel = !pendingPlayerModel_.empty()
                ? pendingPlayerModel_ : settings_.playerModel;
            if (people_.empty() && wantModel != "npc_humanoid") {
                for (size_t si = 0; si < skinnedModels_.size(); ++si) {
                    if (skinnedModels_[si].name == wantModel) {
                        charModel = static_cast<int>(si);
                        break;
                    }
                }
                if (charModel < 0) {
                    for (size_t si = 0; si < skinnedModels_.size(); ++si) {
                        if (skinnedModels_[si].proceduralHumanoid &&
                            skinnedModels_[si].name == "knight_templar") {
                            charModel = static_cast<int>(si);
                            break;
                        }
                    }
                }
                if (charModel < 0) {
                    for (size_t si = 0; si < skinnedModels_.size(); ++si) {
                        if (skinnedModels_[si].proceduralHumanoid) {
                            charModel = static_cast<int>(si);
                            break;
                        }
                    }
                }
            }
            if (charModel >= 0) {
                const int skIdx = spawnSkinnedInstance(charModel, true);
                if (skIdx >= 0) {
                    const SkinnedModelEntry& sm = skinnedModels_[static_cast<size_t>(charModel)];
                    // Feet-on-cobbles offset: the courtyard slabs sit ~6 cm proud of
                    // the SDF ground, so lift the skinned body to rest boots on top.
                    const float footLift = 0.06f - sm.boundsMin.y;
                    npcPos_.y += footLift;
                    const glm::mat4 npcBodyXform = glm::translate(glm::mat4(1.0f),
                        glm::vec3(0.0f, footLift, 0.0f)) * npcXform;
                    SandboxBody npcBody;
                    npcBody.assetId = sm.assetId;
                    npcBody.mesh = skinnedInstances_[static_cast<size_t>(skIdx)].meshHandle;
                    npcBody.blasKey = skinnedInstances_[static_cast<size_t>(skIdx)].meshHandle;
                    npcBody.current = npcBodyXform;
                    npcBody.previous = npcBodyXform;
                    npcBody.anchored = false;
                    npcBody.awake = true;
                    npcBody.sleeping = false;
                    npcBody.noTlas = false; // skinned body is refitted into the TLAS each frame
                    npcBody.runtimeActor = true;
                    npcBody.halfExtents = glm::max((sm.boundsMax - sm.boundsMin) * 0.5f,
                        glm::vec3(0.1f));
                    npcBodyIndex_ = static_cast<uint32_t>(sandboxBodies_.size());
                    sandboxBodies_.push_back(npcBody);
                    skinnedInstances_[static_cast<size_t>(skIdx)].bodyIndex = npcBodyIndex_;
                    npcSkinnedIndex_ = skIdx;
                    // The baked model sword is stripped at load; arm the NPC with the
                    // game longsword body so the sword-guard idle/walk hold a real blade.
                    skinnedInstances_[static_cast<size_t>(skIdx)].swordEquipped =
                        skinnedModels_[static_cast<size_t>(charModel)].proceduralHumanoid;
                    npcActive_ = true;
                    npcNavCsgCount_ = 0;
                    navGrid_.markDirty();
                    std::printf("[npc] rigged character '%s' pre-spawned at (%.2f %.2f %.2f): "
                        "%zu verts, joints=%zu\n", sm.name.c_str(),
                        static_cast<double>(npcPos_.x), static_cast<double>(npcPos_.y),
                        static_cast<double>(npcPos_.z), sm.bindVertices.size(),
                        sm.rig ? sm.rig->jointNames.size() : 0u);
                    // Equipped weapon/shield bodies: parked underground until drawn.
                    if (longswordAssetId_ != kInvalidAssetId && shieldAssetId_ != kInvalidAssetId) {
                        auto addGearBody = [&](AssetID aid, MeshHandle mh) -> int {
                            SandboxBody gb;
                            gb.assetId = aid;
                            gb.mesh = mh;
                            gb.blasKey = 0u;
                            gb.current = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, -1000.0f, 0.0f));
                            gb.previous = gb.current;
                            gb.anchored = true;
                            gb.awake = false;
                            gb.sleeping = true;
                            gb.noTlas = true;
                            gb.runtimeActor = true;
                            gb.halfExtents = glm::vec3(0.30f, 0.55f, 0.10f);
                            gb.physicsIndex = -1;
                            gb.staticIndex = -1;
                            const int idx = static_cast<int>(sandboxBodies_.size());
                            sandboxBodies_.push_back(gb);
                            return idx;
                        };
                        npcWeaponBodyIndex_ = addGearBody(longswordAssetId_, longswordMeshHandle_);
                        npcShieldBodyIndex_ = addGearBody(shieldAssetId_, shieldMeshHandle_);
                    }
                }
            }
            // Dedicated controllable player avatar (renderer-owned, excluded from NPC/LLM logic).
            if (playerSkinnedIndex_ < 0 && !skinnedModels_.empty()) {
                int playerModelIdx = -1;
                const std::string wantPlayer = !pendingPlayerModel_.empty()
                    ? pendingPlayerModel_ : settings_.playerModel;
                for (size_t si = 0; si < skinnedModels_.size(); ++si) {
                    if (skinnedModels_[si].name == wantPlayer) {
                        playerModelIdx = static_cast<int>(si);
                        break;
                    }
                }
                if (playerModelIdx < 0) {
                    for (size_t si = 0; si < skinnedModels_.size(); ++si) {
                        if (skinnedModels_[si].proceduralHumanoid) {
                            playerModelIdx = static_cast<int>(si);
                            break;
                        }
                    }
                }
                if (playerModelIdx >= 0) {
                    formWornArmor(playerModelIdx); // before any reference into skinnedModels_
                    const int pIdx = spawnSkinnedInstance(playerModelIdx, false);
                    if (pIdx >= 0) {
                        SkinnedInstance& pinst = skinnedInstances_[static_cast<size_t>(pIdx)];
                        pinst.isPlayer = true;
                        const SkinnedModelEntry& psm = skinnedModels_[static_cast<size_t>(playerModelIdx)];
                        const float pground = sandboxTerrainHeightAt(-2.6f, 4.4f);
                        playerFootPos_ = glm::vec3(-2.6f, pground, 4.4f);
                        playerYaw_ = 3.14159265f;
                        SandboxBody pbody;
                        pbody.assetId = psm.assetId;
                        pbody.mesh = pinst.meshHandle;
                        pbody.blasKey = pinst.meshHandle;
                        const float plift = 0.06f - psm.boundsMin.y;
                        const glm::mat4 pxform = glm::translate(glm::mat4(1.0f),
                            playerFootPos_ + glm::vec3(0.0f, plift, 0.0f)) *
                            glm::rotate(glm::mat4(1.0f), playerYaw_, glm::vec3(0.0f, 1.0f, 0.0f));
                        pbody.current = pxform;
                        pbody.previous = pxform;
                        pbody.anchored = false;
                        pbody.awake = false;
                        pbody.sleeping = true;
                        pbody.noTlas = false;
                        pbody.runtimeActor = true;
                        pbody.halfExtents = glm::max((psm.boundsMax - psm.boundsMin) * 0.5f,
                            glm::vec3(0.1f));
                        playerBodyIndex_ = static_cast<uint32_t>(sandboxBodies_.size());
                        sandboxBodies_.push_back(pbody);
                        pinst.bodyIndex = playerBodyIndex_;
                        playerSkinnedIndex_ = pIdx;
                        // Player sword/shield bodies (hidden until equipped with H).
                        if (longswordAssetId_ != kInvalidAssetId && shieldAssetId_ != kInvalidAssetId) {
                            auto addPlayerGear = [&](AssetID aid, MeshHandle mh) -> int {
                                SandboxBody gb;
                                gb.assetId = aid;
                                gb.mesh = mh;
                                gb.blasKey = mh;
                                gb.current = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, -1000.0f, 0.0f));
                                gb.previous = gb.current;
                                gb.anchored = true;
                                gb.awake = false;
                                gb.sleeping = true;
                                gb.noTlas = true;
                                gb.runtimeActor = true;
                                gb.halfExtents = glm::vec3(0.30f, 0.55f, 0.10f);
                                const int idx = static_cast<int>(sandboxBodies_.size());
                                sandboxBodies_.push_back(gb);
                                return idx;
                            };
                            playerWeaponBodyIndex_ = addPlayerGear(longswordAssetId_, longswordMeshHandle_);
                            playerShieldBodyIndex_ = addPlayerGear(shieldAssetId_, shieldMeshHandle_);
                        }
                        // Held-tool bodies (attached to hand_r when the matching tool is active).
                        auto lowerPal = [](std::string s) {
                            for (char& sc : s) sc = static_cast<char>(std::tolower(static_cast<unsigned char>(sc)));
                            return s;
                        };
                        auto findToolAsset = [&](std::initializer_list<const char*> toks)
                            -> std::pair<AssetID, MeshHandle> {
                            for (const auto& entry : sandboxPalette_) {
                                const std::string n = lowerPal(entry.first);
                                for (const char* tk : toks) {
                                    if (n.find(tk) == std::string::npos) continue;
                                    const AssetRecord* rec = assets_.findAsset(entry.second);
                                    if (rec != nullptr && assets_.findMesh(rec->mesh) != nullptr) {
                                        return {rec->id, rec->mesh};
                                    }
                                }
                            }
                            return {kInvalidAssetId, kInvalidMeshHandle};
                        };
                        const std::pair<AssetID, MeshHandle> toolSpecs[kPlayerTools] = {
                            findToolAsset({"picke", "pickaxe"}),
                            findToolAsset({"spade", "shovel"}),
                            findToolAsset({"wooden_axe", "axe"}),
                            findToolAsset({"ornate_war_hammer", "cross_pein_hammer", "hammer"}),
                            findToolAsset({"wood_stick"}),
                            findToolAsset({"bucket"}),
                        };
                        for (int ti = 0; ti < kPlayerTools; ++ti) {
                            playerToolBodyIndices_[ti] = -1;
                            if (toolSpecs[ti].first == kInvalidAssetId) continue;
                            // The same grips as in first person (setupViewmodelMesh).
                            const std::vector<Vertex>& tv = assets_.findMesh(toolSpecs[ti].second)->vertices;
                            motion::Held& held = playerToolHeld_[ti];
                            held = motion::Held{};
                            held.hold = ti <= 3 ? motion::Hold::TwoHanded : motion::Hold::OneHanded;
                            const float grips[kPlayerTools][2] = {{-0.187f, 0.173f}, {0.520f, 0.060f},
                                {-0.123f, 0.130f}, {-0.150f, 0.120f}, {-0.260f, 0.0f}, {0.0f, 0.0f}};
                            held.rightGrip = grips[ti][0];
                            held.leftGrip = grips[ti][1];
                            float lowY = 1e9f, highY = -1e9f;
                            for (const Vertex& v : tv) {
                                lowY = std::min(lowY, v.position[1]);
                                highY = std::max(highY, v.position[1]);
                            }
                            if (ti == 1) held.headSign = -1.0f;
                            if (ti == 5) held.rightGrip = highY - 0.02f;
                            // A model made to another size still has its hands on the shaft.
                            held.rightGrip = std::clamp(held.rightGrip, lowY + 0.04f, highY - 0.02f);
                            held.leftGrip = std::clamp(held.leftGrip, lowY + 0.04f, highY - 0.02f);
                            if (ti != 1 && ti < 4) {
                                const ToolFace face = toolFaceOf(tv, ti == 0);
                                held.faceAxis = face.axis;
                                held.faceSign = face.sign;
                            }
                            SandboxBody tb;
                            tb.assetId = toolSpecs[ti].first;
                            tb.mesh = toolSpecs[ti].second;
                            tb.blasKey = toolSpecs[ti].second;
                            tb.current = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, -1000.0f, 0.0f));
                            tb.previous = tb.current;
                            tb.anchored = true;
                            tb.awake = false;
                            tb.sleeping = true;
                            tb.noTlas = true;
                            tb.runtimeActor = true;
                            tb.halfExtents = glm::vec3(0.10f, 0.45f, 0.10f);
                            playerToolBodyIndices_[ti] = static_cast<int>(sandboxBodies_.size());
                            sandboxBodies_.push_back(tb);
                        }
                        std::printf("[player] rigged avatar '%s' spawned at (%.2f, %.2f, %.2f)\n",
                            psm.name.c_str(), static_cast<double>(playerFootPos_.x),
                            static_cast<double>(playerFootPos_.y), static_cast<double>(playerFootPos_.z));
                        // Character parts: skinned pieces owned by this character
                        // (supportTag "character_part", meta.character == model name).
                        // Spawned as attached skinned instances driven by the player's
                        // pose matrices, so equipped pieces follow the avatar exactly.
                        if (psm.rig) {
                            const glm::mat4 partHidden = glm::translate(glm::mat4(1.0f),
                                glm::vec3(0.0f, -1000.0f, 0.0f));
                            for (size_t mi = 0; mi < skinnedModels_.size(); ++mi) {
                                SkinnedModelEntry& part = skinnedModels_[mi];
                                if (!part.isCharacterPart || part.characterOwner != psm.name) continue;
                                if (!part.rig || part.rig->jointNames != psm.rig->jointNames) {
                                    std::printf("[part] SKIP %s: joint order differs from %s\n",
                                        part.name.c_str(), psm.name.c_str());
                                    continue;
                                }
                                part.partMasterOk = true;
                                const int partIdx = spawnSkinnedInstance(static_cast<int>(mi), false);
                                if (partIdx < 0) continue;
                                SkinnedInstance& pi = skinnedInstances_[static_cast<size_t>(partIdx)];
                                pi.isPlayerPart = true;
                                pi.partVisible = std::find(playerPartsVisible_.begin(),
                                    playerPartsVisible_.end(), part.itemId) != playerPartsVisible_.end();
                                SandboxBody pb;
                                pb.assetId = part.assetId;
                                pb.mesh = pi.meshHandle;
                                pb.blasKey = pi.meshHandle;
                                pb.current = pi.partVisible ? sandboxBodies_[playerBodyIndex_].current
                                    : partHidden;
                                pb.previous = pb.current;
                                pb.anchored = false;
                                pb.awake = false;
                                pb.sleeping = true;
                                pb.noTlas = false;
                                pb.runtimeActor = true;
                                pb.halfExtents = glm::max((part.boundsMax - part.boundsMin) * 0.5f,
                                    glm::vec3(0.08f));
                                const uint32_t pbi = static_cast<uint32_t>(sandboxBodies_.size());
                                sandboxBodies_.push_back(pb);
                                pi.bodyIndex = pbi;
                                std::printf("[part] attached %s -> %s slot=%s item=%s visible=%d tris=%zu\n",
                                    part.name.c_str(), psm.name.c_str(), part.equipSlot.c_str(),
                                    part.itemId.c_str(), pi.partVisible ? 1 : 0,
                                    part.indices.size() / 3u);
                            }
                        }
                    }
                }
            }
            // Showcase: realistic animated 4K horse standing beside the courtyard.
            // Only for the legacy open sandbox (no manifest spawn); demo scenes
            // would otherwise get a horse parked inside their interiors.
            // A scene that wants one says so in its dressing list.
            glm::vec2 horseAt(1.6f, 5.2f);
            float horseYawDeg = -70.0f;
            bool wantsHorse = !playerPose_.present;
            for (size_t k = 0; k < pendingActors_.size(); ++k) {
                if (pendingActors_[k].asset != "horse_realistic") continue;
                horseAt = pendingActors_[k].at;
                horseYawDeg = pendingActors_[k].yaw;
                wantsHorse = true;
                pendingActors_.erase(pendingActors_.begin() + static_cast<std::ptrdiff_t>(k));
                break;
            }
            if (wantsHorse) {
                int horseModelIdx = -1;
                for (size_t si = 0; si < skinnedModels_.size(); ++si) {
                    if (skinnedModels_[si].name == "horse_realistic" && skinnedModels_[si].animal) {
                        horseModelIdx = static_cast<int>(si);
                        break;
                    }
                }
                if (horseModelIdx >= 0) {
                    const int hIdx = spawnSkinnedInstance(horseModelIdx, false);
                    if (hIdx >= 0) {
                        SkinnedInstance& hinst = skinnedInstances_[static_cast<size_t>(hIdx)];
                        const SkinnedModelEntry& hsm = skinnedModels_[static_cast<size_t>(horseModelIdx)];
                        const float hg = sandboxTerrainHeightAt(horseAt.x, horseAt.y);
                        // Rigged horse origin is already at the ground-contact
                        // plane (boundsMin.y == 0 after groundOrigin recentre),
                        // so put the root exactly on the terrain instead of
                        // floating 6 cm above it.
                        const glm::mat4 hx = glm::translate(glm::mat4(1.0f),
                            glm::vec3(horseAt.x, hg - hsm.boundsMin.y, horseAt.y)) *
                            glm::rotate(glm::mat4(1.0f), glm::radians(horseYawDeg), glm::vec3(0.0f, 1.0f, 0.0f));
                        SandboxBody hb;
                        hb.assetId = hsm.assetId;
                        hb.mesh = hinst.meshHandle;
                        hb.blasKey = hinst.meshHandle;
                        hb.current = hx;
                        hb.previous = hx;
                        hb.anchored = false;
                        hb.awake = false;
                        hb.sleeping = true;
                        hb.noTlas = false;
                        hb.runtimeActor = true;
                        hb.halfExtents = glm::max((hsm.boundsMax - hsm.boundsMin) * 0.5f,
                            glm::vec3(0.2f));
                        const uint32_t hbi = static_cast<uint32_t>(sandboxBodies_.size());
                        sandboxBodies_.push_back(hb);
                        hinst.bodyIndex = hbi;
                        horseSkinnedIndex_ = hIdx;
                        horseBodyIndex_ = hbi;
                        horsePos_ = glm::vec3(horseAt.x, hg - hsm.boundsMin.y, horseAt.y);
                        horseYaw_ = glm::radians(horseYawDeg);
                        std::printf("[horse] showcase horse_realistic spawned at (%.1f, %.2f, %.1f)\n",
                            static_cast<double>(horseAt.x), static_cast<double>(hg), static_cast<double>(horseAt.y));
                    }
                }
            }
            sceneLoading_ = true;
            for (const DressingDecl& a : pendingActors_) {
                const glm::vec3 at(a.at.x, sandboxTerrainHeightAt(a.at.x, a.at.y), a.at.y);
                const bool ok = sandboxPlaceExact(a.asset, at, a.yaw, 0.0f, 0.0f, a.scale);
                std::printf("[animals] %s at (%.1f %.1f): %s\n", a.asset.c_str(), static_cast<double>(at.x),
                    static_cast<double>(at.z), ok ? "ok" : "could not be placed");
            }
            pendingActors_.clear();
            spawnPeople();
            sceneLoading_ = false;
            if (npcSkinnedIndex_ < 0 && people_.empty()) {
            SandboxBody npcBody;
            npcBody.assetId = npcRec->id;
            npcBody.mesh = npcRec->mesh;
            npcBody.blasKey = npcMesh->blasKey;
            npcBody.current = npcXform;
            npcBody.previous = npcBody.current;
            npcBody.anchored = false;
            npcBody.awake = true;
            npcBody.sleeping = false;
            npcBody.noTlas = true;
            npcBody.runtimeActor = true;
            npcBody.halfExtents = glm::max((npcMesh->boundsMax - npcMesh->boundsMin) * 0.5f,
                glm::vec3(0.1f));
            npcBodyIndex_ = static_cast<uint32_t>(sandboxBodies_.size());
            sandboxBodies_.push_back(npcBody);
            npcActive_ = true;
            npcSkinnedVerts_.assign(npcMesh->vertices.size(), Vertex{});
            VkBufferCreateInfo stagingInfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
            stagingInfo.size = npcMesh->vertices.size() * sizeof(Vertex);
            stagingInfo.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
            VmaAllocationCreateInfo stagingAlloc{};
            stagingAlloc.usage = VMA_MEMORY_USAGE_AUTO;
            stagingAlloc.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
                                 VMA_ALLOCATION_CREATE_MAPPED_BIT;
            VmaAllocationInfo stagingInfoOut{};
            if (npcSkinStaging_ != VK_NULL_HANDLE) {
                vmaDestroyBuffer(allocator_, npcSkinStaging_, npcSkinStagingAlloc_);
                npcSkinStaging_ = VK_NULL_HANDLE;
                npcSkinStagingAlloc_ = VK_NULL_HANDLE;
            }
            checkVk(vmaCreateBuffer(allocator_, &stagingInfo, &stagingAlloc, &npcSkinStaging_,
                &npcSkinStagingAlloc_, &stagingInfoOut), "vmaCreateBuffer (npc skin staging)");
            npcSkinStagingMapped_ = stagingInfoOut.pMappedData;
            npcNavCsgCount_ = 0;
            navGrid_.markDirty();
            std::printf("[npc] rigged humanoid pre-spawned at (%.2f %.2f %.2f): %zu verts, %zu tris, "
                "%d bones, skinned staging %.1f KiB\n",
                static_cast<double>(npcPos_.x), static_cast<double>(npcPos_.y),
                static_cast<double>(npcPos_.z), npcMesh->vertices.size(),
                npcMesh->indices.size() / 3u, NpcRig::kBoneCount,
                static_cast<double>(stagingInfo.size) / 1024.0);
            }
        }
    }

    // ---- Step 7: scenic distant horizon skirt (radial ridge/mountain ring) ----
    {
        const glm::vec3 mapMin = sdfWorld_.boundsMin();
        const glm::vec3 mapMax = sdfWorld_.boundsMax();
        const float mapCx = (mapMin.x + mapMax.x) * 0.5f;
        const float mapCz = (mapMin.z + mapMax.z) * 0.5f;
        const float halfX = std::max((mapMax.x - mapMin.x) * 0.5f, 16.0f);
        const float halfZ = std::max((mapMax.z - mapMin.z) * 0.5f, 16.0f);
        const float outerRadius = 2500.0f;
        const int segs = 96;
        const int rows = 14;
        auto hash2 = [](float x, float y) {
            const float h = std::sin(x * 127.1f + y * 311.7f) * 43758.5453f;
            return h - std::floor(h);
        };
        auto vnoise = [&](float x, float y) {
            const float xi = std::floor(x);
            const float yi = std::floor(y);
            float fx = x - xi;
            float fy = y - yi;
            fx = fx * fx * (3.0f - 2.0f * fx);
            fy = fy * fy * (3.0f - 2.0f * fy);
            const float a = hash2(xi, yi);
            const float b = hash2(xi + 1.0f, yi);
            const float c = hash2(xi, yi + 1.0f);
            const float d = hash2(xi + 1.0f, yi + 1.0f);
            return a + (b - a) * fx + (c - a) * fy + (a - b - c + d) * fx * fy;
        };
        auto fbm = [&](float x, float y) {
            float sum = 0.0f;
            float amp = 0.5f;
            float freq = 1.0f;
            for (int o = 0; o < 4; ++o) {
                sum += amp * vnoise(x * freq, y * freq);
                freq *= 2.07f;
                amp *= 0.5f;
            }
            return sum;
        };
        const size_t gridCount = static_cast<size_t>(segs + 1) * static_cast<size_t>(rows);
        std::vector<glm::vec3> gridPos(gridCount);
        std::vector<glm::vec3> gridNrm(gridCount);
        for (int i = 0; i <= segs; ++i) {
            const float ang = (static_cast<float>(i % segs) / static_cast<float>(segs)) * 6.2831853f;
            const float dx = std::cos(ang);
            const float dz = std::sin(ang);
            const float tx = std::fabs(dx) > 1e-4f ? halfX / std::fabs(dx) : 1e9f;
            const float tz = std::fabs(dz) > 1e-4f ? halfZ / std::fabs(dz) : 1e9f;
            const float edge = std::min(tx, tz);
            const float rimH = sandboxTerrainHeightAt(mapCx + dx * edge * 0.94f,
                mapCz + dz * edge * 0.94f) - 0.35f;
            // Where the map ends in water the sea goes on to the horizon.
            const float sea = glm::smoothstep(-0.8f, -3.0f, rimH);
            for (int k = 0; k < rows; ++k) {
                const float t = static_cast<float>(k) / static_cast<float>(rows - 1);
                const float rt = std::pow(t, 1.55f);
                const float r = glm::mix(std::max(halfX, halfZ), outerRadius, rt);
                const float innerBlend = 1.0f - std::pow(t, 0.55f);
                const float px = glm::mix(dx * r, dx * edge, innerBlend);
                const float pz = glm::mix(dz * r, dz * edge, innerBlend);
                const float ridge = fbm(dx * 2.6f + 11.3f, dz * 2.6f + 4.7f);
                const float detail = fbm(dx * 9.0f + 3.1f, dz * 9.0f + 17.9f);
                const float rise = t * t * (3.0f - 2.0f * t);
                const float ridgeH = (30.0f + 150.0f * ridge * ridge + 45.0f * detail) *
                    rise * (0.35f + 0.65f * t);
                const float h = glm::mix(glm::mix(rimH, rimH * 0.35f + 18.0f, rise) + ridgeH, std::min(rimH, -6.0f), sea);
                gridPos[static_cast<size_t>(i) * rows + k] =
                    glm::vec3(mapCx + px, h, mapCz + pz);
            }
        }
        for (int i = 0; i <= segs; ++i) {
            const int ip = (i + 1) % segs;
            const int im = (i - 1 + segs) % segs;
            for (int k = 0; k < rows; ++k) {
                const int kp = std::min(k + 1, rows - 1);
                const int km = std::max(k - 1, 0);
                const glm::vec3 dAng = gridPos[static_cast<size_t>(ip) * rows + k] -
                    gridPos[static_cast<size_t>(im) * rows + k];
                const glm::vec3 dRad = gridPos[static_cast<size_t>(i) * rows + kp] -
                    gridPos[static_cast<size_t>(i) * rows + km];
                glm::vec3 n = glm::cross(dRad, dAng);
                if (n.y < 0.0f) n = -n;
                const float len = glm::length(n);
                n = len > 1e-6f ? n / len : glm::vec3(0.0f, 1.0f, 0.0f);
                gridNrm[static_cast<size_t>(i) * rows + k] = n;
            }
        }
        std::vector<Vertex> ringVerts(gridCount);
        for (size_t vi = 0; vi < gridCount; ++vi) {
            Vertex& v = ringVerts[vi];
            v.position[0] = gridPos[vi].x;
            v.position[1] = gridPos[vi].y;
            v.position[2] = gridPos[vi].z;
            v.normal[0] = gridNrm[vi].x;
            v.normal[1] = gridNrm[vi].y;
            v.normal[2] = gridNrm[vi].z;
            v.uv[0] = 1.0f; // cavity weight: full albedo (matches terrain chunk convention)
            v.uv[1] = 0.0f;
        }
        std::vector<uint32_t> ringIndices;
        ringIndices.reserve(static_cast<size_t>(segs) * static_cast<size_t>(rows - 1) * 6u);
        for (int i = 0; i < segs; ++i) {
            for (int k = 0; k < rows - 1; ++k) {
                const uint32_t a = static_cast<uint32_t>(i * rows + k);
                const uint32_t b = static_cast<uint32_t>((i + 1) * rows + k);
                const uint32_t c = static_cast<uint32_t>(i * rows + k + 1);
                const uint32_t d = static_cast<uint32_t>((i + 1) * rows + k + 1);
                ringIndices.push_back(a);
                ringIndices.push_back(b);
                ringIndices.push_back(c);
                ringIndices.push_back(b);
                ringIndices.push_back(d);
                ringIndices.push_back(c);
            }
        }
        const std::string ringMetaPath = settings_.assetSrcDir + "/sandbox/horizon_ring.meta.json";
        horizonRingMeshHandle_ = assets_.addMesh("horizon_ring", std::move(ringVerts),
            std::move(ringIndices), 0u, ringMetaPath);
        MeshAsset* ringMeshPtr = assets_.findMeshMutable(horizonRingMeshHandle_);
        const size_t ringVertCount = ringMeshPtr != nullptr ? ringMeshPtr->vertices.size() : 0u;
        const size_t ringTriCount = ringMeshPtr != nullptr ? ringMeshPtr->indices.size() / 3u : 0u;
        if (ringMeshPtr != nullptr) {
            ringMeshPtr->boundsMin = glm::vec3(mapMin.x - outerRadius, mapMin.y - 20.0f,
                mapMin.z - outerRadius);
            ringMeshPtr->boundsMax = glm::vec3(mapMax.x + outerRadius, mapMax.y + 260.0f,
                mapMax.z + outerRadius);
        }
        AssetMeta ringMeta;
        ringMeta.colliderType = ColliderType::Mesh;
        ringMeta.mass = 0.0f;
        ringMeta.friction = 0.5f;
        ringMeta.restitution = 0.0f;
        ringMeta.supportTag = "terrain";
        horizonRingAssetId_ = assets_.addAsset(1950u, "horizon_ring", horizonRingMeshHandle_,
            ringMeta, ringMetaPath);
        const AssetRecord* ringRec = assets_.findAsset(horizonRingAssetId_);
        if (ringRec != nullptr) {
            SandboxBody ringBody;
            ringBody.assetId = ringRec->id;
            ringBody.mesh = ringRec->mesh;
            ringBody.blasKey = 0u;
            ringBody.current = glm::mat4(1.0f);
            ringBody.previous = glm::mat4(1.0f);
            ringBody.anchored = false;
            ringBody.noTlas = true;
            ringBody.runtimeActor = true;
            ringBody.physicsIndex = -1;
            ringBody.staticIndex = -1;
            ringBody.halfExtents = glm::vec3(outerRadius, 60.0f, outerRadius);
            sandboxBodies_.push_back(ringBody);
            std::printf("[horizon] distant skirt built: %zu verts, %zu tris, ring to %.0f m\n",
                ringVertCount, ringTriCount, static_cast<double>(outerRadius));
        }
    }

    // ---- Render buffers (fixed capacities; render geometry rebuilds in place) ----
    size_t totalVerts = 0;
    size_t totalIndices = 0;
    for (const MeshAsset& mesh : assets_.meshes()) {
        totalVerts += mesh.vertices.size();
        totalIndices += mesh.indices.size();
    }
    const VkDeviceSize vertexCap = std::max<VkDeviceSize>(totalVerts * 2u + 8192u, 65536u);
    const VkDeviceSize indexCap = std::max<VkDeviceSize>(totalIndices * 2u + 16384u, 131072u);
    const VkDeviceSize maxMeshlets = static_cast<VkDeviceSize>(chunkCount) +
        static_cast<VkDeviceSize>(assets_.meshCount()) * 2u + sandboxBodies_.size() * 2u + 256u;
    const VkDeviceSize maxInstances = static_cast<VkDeviceSize>(chunkCount) +
        kMaxSandboxBodies * 3u + 1024u;
    const VkDeviceSize maxCandidates = maxInstances;
    sandboxVertexCapacity_ = vertexCap * sizeof(Vertex);
    sandboxIndexCapacity_ = indexCap * sizeof(uint32_t);
    sandboxMeshletCapacity_ = maxMeshlets * sizeof(GpuMeshlet);
    sandboxInstanceCapacity_ = maxInstances * sizeof(GpuInstance);
    sandboxCandidateCapacity_ = maxCandidates * sizeof(GpuDrawCandidate);
    sandboxTriangleMaterialCapacity_ = (indexCap / 3u) * sizeof(uint32_t);
    maxDraws_ = maxCandidates;

    createEmptyBuffer(sandboxVertexCapacity_,
        VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
            VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
        sandboxVertexBuffer_, sandboxVertexAllocation_);
    vertexBuffer_ = sandboxVertexBuffer_;
    createEmptyBuffer(sandboxIndexCapacity_,
        VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
            VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
        meshletIndexBuffer_, meshletIndexAllocation_);

    VmaAllocationInfo meshletInfo{};
    createEmptyBuffer(sandboxMeshletCapacity_, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
        meshletBuffer_, meshletAllocation_, &meshletInfo,
        VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT);
    meshletMapped_ = meshletInfo.pMappedData;
    VmaAllocationInfo instanceInfo{};
    createEmptyBuffer(sandboxInstanceCapacity_, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
        instanceBuffer_, instanceAllocation_, &instanceInfo,
        VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT);
    instanceMapped_ = instanceInfo.pMappedData;
    VmaAllocationInfo prevInfo{};
    createEmptyBuffer(sandboxInstanceCapacity_, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
        prevInstanceBuffer_, prevInstanceAllocation_, &prevInfo,
        VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT);
    prevInstanceMapped_ = prevInfo.pMappedData;
    VmaAllocationInfo triMatInfo{};
    createEmptyBuffer(sandboxTriangleMaterialCapacity_, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
        triangleMaterialBuffer_, triangleMaterialAllocation_, &triMatInfo,
        VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT);
    triangleMaterialMapped_ = triMatInfo.pMappedData;
    VmaAllocationInfo candidateInfo{};
    createEmptyBuffer(sandboxCandidateCapacity_, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
        candidateBuffer_, candidateAllocation_, &candidateInfo,
        VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT);
    candidateMapped_ = candidateInfo.pMappedData;

    createCommonBuffers();

    // ---- Live BLAS/TLAS manager ----
    std::string accelError;
    accelManagerReady_ = accelManager_.init(device_, allocator_, queue_, queueFamily_, physicalDevice_,
        static_cast<uint32_t>(maxInstances), accelError);
    if (!accelManagerReady_) {
        fail("AccelStructManager init failed: " + accelError);
    }
    size_t meshesDone = 0;
    for (const MeshAsset& mesh : assets_.meshes()) {
        loading(0.74f + 0.22f * static_cast<float>(meshesDone++) / static_cast<float>(std::max<size_t>(assets_.meshCount(), 1u)),
            "Letting in the light");
        if (mesh.indices.empty() || mesh.vertices.empty()) continue;
        std::string blasError;
        const bool allowUpdate = isSkinnedMeshHandle(mesh.handle);
        if (!accelManager_.createOrUpdateBlas(mesh.handle, mesh.vertices.data(),
                static_cast<uint32_t>(mesh.vertices.size()), mesh.indices.data(),
                static_cast<uint32_t>(mesh.indices.size()), true, blasError, allowUpdate)) {
            fail("sandbox BLAS build failed: " + blasError);
        }
    }

    loading(0.97f, "Opening the gate");
    restoreDestructionState();
    rebuildSandboxRenderGeometry();
    sandboxPrevModels_.assign(instanceCount_, glm::mat4(1.0f));
    for (size_t bi = 0; bi < sandboxBodies_.size(); ++bi) {
        const SandboxBody& body = sandboxBodies_[bi];
        if (body.renderInstanceIndex < sandboxPrevModels_.size()) {
            sandboxPrevModels_[body.renderInstanceIndex] = body.previous;
        }
    }
    updateSandboxInstancesAndTlas();
    setupViewmodelMesh();

    const uint32_t activeChunks = sandboxActiveChunkCount();
    std::printf("[sandbox] active chunks %u/%d, instances %u (%zu bodies), unique meshes %zu, "
        "BLAS %u (builds %llu), TLAS instances %u, VRAM %.2f MB\n",
        activeChunks, chunkCount, instanceCount_, sandboxBodies_.size(), assets_.meshCount(),
        accelManager_.blasCount(), static_cast<unsigned long long>(accelManager_.blasBuildCount()),
        accelManager_.tlasInstanceCount(),
        static_cast<double>(accelManager_.vramBytes()) / (1024.0 * 1024.0));
}

namespace {

struct LodMeshData {
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    std::vector<uint32_t> triangleMaterials;
    std::vector<uint32_t> source; // which vertex of the original each one is
    glm::vec3 boundsMin{0.0f};
    glm::vec3 boundsMax{0.0f};
};

// Simplify a mesh to `ratio` of its triangle count with meshoptimizer, keeping
// per-material groups separate so per-triangle material indices stay valid,
// then compact vertices to only those referenced by the simplified index list.
// isCutout(material): alpha-tested leaf cards thin out by dropping whole cards; everything
// else is solid and must not deviate more than maxErrorMeters from the source surface.
bool simplifyMeshToRatio(const MeshAsset& src, float ratio, float maxErrorMeters,
                         const std::function<bool(uint32_t)>& isCutout, LodMeshData& out) {
    const size_t triCount = src.indices.size() / 3u;
    if (triCount < 200u || src.vertices.empty()) return false;
    std::vector<uint32_t> newIndices;
    newIndices.reserve(triCount * 3u);
    out.triangleMaterials.clear();
    out.triangleMaterials.reserve(triCount);
    auto simplifyGroup = [&](const std::vector<uint32_t>& groupIdx, uint32_t mat) {
        const size_t groupTris = groupIdx.size() / 3u;
        if (groupTris <= 4u) {
            newIndices.insert(newIndices.end(), groupIdx.begin(), groupIdx.end());
            out.triangleMaterials.insert(out.triangleMaterials.end(), groupTris, mat);
            return;
        }
        const size_t groupTarget = std::max<size_t>(4u,
            static_cast<size_t>(std::llround(static_cast<double>(groupTris) * ratio)));
        if (groupTarget >= groupTris) {
            newIndices.insert(newIndices.end(), groupIdx.begin(), groupIdx.end());
            out.triangleMaterials.insert(out.triangleMaterials.end(), groupTris, mat);
            return;
        }
        std::vector<uint32_t> simplified(groupIdx.size());
        const size_t n = !isCutout(mat)
            ? meshsimplify::simplifySolid(simplified, groupIdx, src.vertices, groupTarget * 3u,
                maxErrorMeters)
            : meshopt_simplify(simplified.data(), groupIdx.data(), groupIdx.size(),
            &src.vertices[0].position[0], src.vertices.size(), sizeof(Vertex),
            groupTarget * 3u, 0.01f, 0u);
        if (n >= 3u && n < groupIdx.size()) {
            simplified.resize(n);
            newIndices.insert(newIndices.end(), simplified.begin(), simplified.end());
            out.triangleMaterials.insert(out.triangleMaterials.end(), n / 3u, mat);
        } else {
            newIndices.insert(newIndices.end(), groupIdx.begin(), groupIdx.end());
            out.triangleMaterials.insert(out.triangleMaterials.end(), groupTris, mat);
        }
    };
    if (src.triangleMaterials.size() == triCount) {
        std::map<uint32_t, std::vector<uint32_t>> groups;
        for (size_t t = 0; t < triCount; ++t) {
            std::vector<uint32_t>& g = groups[src.triangleMaterials[t]];
            g.push_back(src.indices[t * 3u + 0u]);
            g.push_back(src.indices[t * 3u + 1u]);
            g.push_back(src.indices[t * 3u + 2u]);
        }
        for (const auto& entry : groups) simplifyGroup(entry.second, entry.first);
    } else {
        simplifyGroup(src.indices, src.materialIndex);
    }
    if (newIndices.empty()) return false;
    std::vector<uint32_t> remap(src.vertices.size(), UINT32_MAX);
    out.vertices.clear();
    out.source.clear();
    out.vertices.reserve(newIndices.size());
    for (uint32_t& idx : newIndices) {
        if (idx >= src.vertices.size()) return false;
        uint32_t& r = remap[idx];
        if (r == UINT32_MAX) {
            r = static_cast<uint32_t>(out.vertices.size());
            out.vertices.push_back(src.vertices[idx]);
            out.source.push_back(idx);
        }
        idx = r;
    }
    out.indices = std::move(newIndices);
    out.boundsMin = glm::vec3(1e30f);
    out.boundsMax = glm::vec3(-1e30f);
    for (const Vertex& v : out.vertices) {
        const glm::vec3 p(v.position[0], v.position[1], v.position[2]);
        out.boundsMin = glm::min(out.boundsMin, p);
        out.boundsMax = glm::max(out.boundsMax, p);
    }
    return !out.indices.empty();
}

} // namespace

const MeshletRenderer::SandboxMeshLodSet& MeshletRenderer::ensureSandboxLodChain(
    MeshHandle baseMesh) {
    for (const SandboxMeshLodSet& existing : sandboxMeshLods_) {
        if (existing.base == baseMesh) return existing;
    }
    SandboxMeshLodSet set;
    set.base = baseMesh;
    set.mesh[0] = baseMesh;
    const MeshAsset* base = assets_.findMesh(baseMesh);
    if (base != nullptr && base->indices.size() / 3u >= 400u) {
        const float ratios[2] = {0.35f, 0.10f};
        // About one pixel at the distance where each level takes over (30 m and 80 m).
        const float errors[2] = {0.015f, 0.045f};
        const auto isCutout = [&](uint32_t mat) {
            return mat < materialRtFlags_.size() && (materialRtFlags_[mat] & kMatRtAlpha) != 0u;
        };
        for (int level = 1; level <= 2; ++level) {
            LodMeshData lod;
            if (!simplifyMeshToRatio(*base, ratios[level - 1], errors[level - 1], isCutout, lod)) break;
            const size_t lodTris = lod.indices.size() / 3u;
            if (lodTris >= base->indices.size() / 3u || lodTris < 24u) break;
            char name[160];
            std::snprintf(name, sizeof(name), "%s_lod%d", base->name.c_str(), level);
            const MeshHandle handle = assets_.addMesh(name, std::move(lod.vertices),
                std::move(lod.indices), base->materialIndex, base->sourcePath + ":lod");
            MeshAsset* registered = assets_.findMeshMutable(handle);
            if (registered != nullptr) {
                registered->boundsMin = lod.boundsMin;
                registered->boundsMax = lod.boundsMax;
                registered->triangleMaterials = std::move(lod.triangleMaterials);
                if (accelManagerReady_ && !registered->indices.empty()) {
                    std::string blasError;
                    if (!accelManager_.createOrUpdateBlas(registered->handle,
                            registered->vertices.data(),
                            static_cast<uint32_t>(registered->vertices.size()),
                            registered->indices.data(),
                            static_cast<uint32_t>(registered->indices.size()), true, blasError)) {
                        std::fprintf(stderr, "[lod] BLAS build failed for %s: %s\n",
                            registered->name.c_str(), blasError.c_str());
                    }
                }
            }
            set.mesh[level] = handle;
            if (level == 1 && lodTris < 80u) break; // already coarse enough, skip LOD2
        }
    }
    sandboxMeshLods_.push_back(set);
    return sandboxMeshLods_.back();
}

// Game code calls these three freely (often several times for one hit). They only record
// that something changed; commitSandboxFrame() does the work once per frame.
void MeshletRenderer::rebuildSandboxRenderGeometry() {
    if (!sandboxActive_ || sceneLoading_) return;
    assignPersistentIds();
    if (!geometryResident_) {
        rebuildSandboxGeometryFull();
        return;
    }
    geometryListDirty_ = true;
}

bool MeshletRenderer::refreshSandboxRenderGeometry() {
    if (!sandboxActive_ || !geometryResident_) return false;
    assignPersistentIds();
    geometryListDirty_ = true;
    return true;
}

void MeshletRenderer::updateSandboxInstancesAndTlas() {
    // The instance and TLAS lists are rebuilt once per frame in commitSandboxFrame().
}

void MeshletRenderer::commitSandboxFrame() {
    if (!sandboxActive_) return;
    if (!geometryResident_) {
        rebuildSandboxGeometryFull();
    } else if (geometryListDirty_) {
        HITCH_SCOPE("geometry.commit");
        if (!appendSandboxGeometry() || !commitSandboxInstanceList()) {
            rebuildSandboxGeometryFull();
        }
    }
    geometryListDirty_ = false;
    buildSandboxInstancesAndTlas();
}

void MeshletRenderer::assignPersistentIds() {
    // Stable object IDs: preserve loaded IDs, assign fresh IDs to new bodies.
    uint64_t maxId = (nextPersistentId_ > 0) ? (nextPersistentId_ - 1) : 0;
    bool missing = false;
    for (const SandboxBody& body : sandboxBodies_) {
        if (body.persistentId > maxId) maxId = body.persistentId;
        missing = missing || body.persistentId == 0;
    }
    if (missing) {
        for (SandboxBody& body : sandboxBodies_) {
            if (body.persistentId == 0) body.persistentId = ++maxId;
        }
    }
    nextPersistentId_ = maxId + 1;
}

// Private mesh of a broken body: changes while playing, has no LOD chain.
static bool isBrokenMesh(const MeshAsset& mesh) {
    return mesh.sourcePath == "runtime:broken";
}

// Adds new or edited meshes to the resident buffers. Returns false when they no longer
// fit, in which case the caller compacts with a full rebuild.
bool MeshletRenderer::appendSandboxGeometry() {
    std::vector<Vertex> verts;
    std::vector<uint32_t> indices;
    std::vector<uint32_t> triMats;
    std::vector<GpuMeshletCpu> added;
    uint32_t vertexEnd = geoVertexEnd_;
    uint32_t triEnd = geoIndexEnd_ / 3u;
    auto append = [&](const MeshAsset& mesh, const glm::vec3& bmin, const glm::vec3& bmax,
                      uint32_t& outMeshlet, uint32_t& outTriStart) {
        const uint32_t triCount = static_cast<uint32_t>(mesh.indices.size() / 3u);
        verts.insert(verts.end(), mesh.vertices.begin(), mesh.vertices.end());
        indices.reserve(indices.size() + mesh.indices.size());
        for (uint32_t index : mesh.indices) indices.push_back(vertexEnd + index);
        if (mesh.triangleMaterials.size() == triCount) {
            triMats.insert(triMats.end(), mesh.triangleMaterials.begin(), mesh.triangleMaterials.end());
        } else {
            triMats.insert(triMats.end(), triCount, mesh.materialIndex);
        }
        GpuMeshletCpu meshlet{};
        meshlet.centerRadius = glm::vec4((bmin + bmax) * 0.5f,
            std::max(glm::length(bmax - bmin) * 0.5f, 1e-3f));
        meshlet.triangleStart = triEnd;
        meshlet.triangleCount = triCount;
        meshlet.materialIndex = mesh.materialIndex;
        outMeshlet = geoMeshletEnd_ + static_cast<uint32_t>(added.size());
        outTriStart = triEnd;
        added.push_back(meshlet);
        vertexEnd += static_cast<uint32_t>(mesh.vertices.size());
        triEnd += triCount;
    };

    struct PendingChunk {
        size_t index;
        uint32_t meshlet;
        uint32_t triStart;
        uint32_t revision;
    };
    std::vector<PendingChunk> chunks;
    for (size_t ci = 0; ci < sandboxChunks_.size(); ++ci) {
        SandboxChunkRender& cr = sandboxChunks_[ci];
        const MeshAsset* mesh = assets_.findMesh(cr.meshHandle);
        cr.hasMesh = mesh != nullptr && !mesh->indices.empty();
        if (!cr.hasMesh) {
            cr.triangleCount = 0;
            cr.residentRevision = 0;
            continue;
        }
        if (cr.residentRevision == mesh->revision) continue;
        PendingChunk p{ci, 0u, 0u, mesh->revision};
        append(*mesh, cr.bmin, cr.bmax, p.meshlet, p.triStart);
        chunks.push_back(p);
    }

    std::vector<CachedBodyMeshInfo> meshes;
    std::vector<size_t> inPlace;
    std::unordered_map<MeshHandle, bool> visited;
    auto addMesh = [&](MeshHandle handle) {
        if (!visited.emplace(handle, true).second) return;
        const MeshAsset* base = assets_.findMesh(handle);
        if (base == nullptr || base->indices.empty()) return;
        const auto it = bodyMeshCacheIndex_.find(handle);
        if (it != bodyMeshCacheIndex_.end() &&
            bodyMeshCache_[it->second].revision == base->revision) return;
        const bool broken = isBrokenMesh(*base);
        const bool single = broken || handle == npcMeshHandle_ || handle == horizonRingMeshHandle_ ||
            isSkinnedMeshHandle(handle);
        if (broken && it != bodyMeshCacheIndex_.end()) {
            // Broken bodies change often. Overwrite the old slot when the new mesh fits.
            CachedBodyMeshInfo& slot = bodyMeshCache_[it->second];
            const uint32_t tris = static_cast<uint32_t>(base->indices.size() / 3u);
            if (base->vertices.size() <= slot.vertexRoom && tris <= slot.triangleRoom) {
                slot.revision = base->revision;
                slot.materialIndex = base->materialIndex;
                slot.vertexCount = static_cast<uint32_t>(base->vertices.size());
                if (accelManagerReady_ && accelManager_.hasBlas(handle)) slot.blasKey[0] = handle;
                inPlace.push_back(it->second);
                return;
            }
        }
        SandboxMeshLodSet lods;
        lods.base = handle;
        lods.mesh[0] = handle;
        if (!single) lods = ensureSandboxLodChain(handle); // may grow the mesh registry
        base = assets_.findMesh(handle);
        CachedBodyMeshInfo info;
        info.handle = handle;
        info.revision = base->revision;
        info.materialIndex = base->materialIndex;
        info.vertexOffset = vertexEnd;
        info.vertexCount = static_cast<uint32_t>(base->vertices.size());
        for (int level = 0; level < 3; ++level) {
            const MeshAsset* mesh = assets_.findMesh(lods.mesh[level]);
            if (mesh == nullptr || mesh->indices.empty()) {
                if (level == 0) return;
                break;
            }
            append(*mesh, mesh->boundsMin, mesh->boundsMax, info.meshletIndex[level],
                info.triangleStart[level]);
            if (accelManagerReady_ && accelManager_.hasBlas(mesh->handle)) {
                info.blasKey[level] = mesh->handle;
            }
            info.lodCount = level + 1;
        }
        if (broken) { // room to grow
            const uint32_t tris = static_cast<uint32_t>(base->indices.size() / 3u);
            const uint32_t spareTris = tris / 4u + 200u;
            const uint32_t spareVerts = info.vertexCount / 4u + 400u;
            verts.resize(verts.size() + spareVerts);
            indices.resize(indices.size() + static_cast<size_t>(spareTris) * 3u, info.vertexOffset);
            triMats.resize(triMats.size() + spareTris, base->materialIndex);
            vertexEnd += spareVerts;
            triEnd += spareTris;
            info.vertexRoom = info.vertexCount + spareVerts;
            info.triangleRoom = tris + spareTris;
        }
        if (handle == npcMeshHandle_) {
            npcVertexOffset_ = info.vertexOffset;
            npcVertexCount_ = info.vertexCount;
        }
        meshes.push_back(info);
    };
    for (const SandboxBody& body : sandboxBodies_) {
        if (body.assetId >= 2000u &&
            body.assetId < 2000u + static_cast<AssetID>(sdfWorld_.chunkCount())) continue;
        addMesh(body.mesh);
    }
    for (const size_t slotIndex : inPlace) {
        const CachedBodyMeshInfo& slot = bodyMeshCache_[slotIndex];
        const MeshAsset* mesh = assets_.findMesh(slot.handle);
        const uint32_t tris = static_cast<uint32_t>(mesh->indices.size() / 3u);
        std::vector<uint32_t> shifted(mesh->indices.size());
        for (size_t i = 0; i < shifted.size(); ++i) shifted[i] = slot.vertexOffset + mesh->indices[i];
        const BufferRegion regions[2] = {
            {sandboxVertexBuffer_, static_cast<VkDeviceSize>(slot.vertexOffset) * sizeof(Vertex),
                mesh->vertices.data(), mesh->vertices.size() * sizeof(Vertex)},
            {meshletIndexBuffer_, static_cast<VkDeviceSize>(slot.triangleStart[0]) * 3u * sizeof(uint32_t),
                shifted.data(), shifted.size() * sizeof(uint32_t)},
        };
        writeBufferRegions(regions, 2u);
        GpuMeshletCpu& cpu = meshlets_[slot.meshletIndex[0]];
        cpu.centerRadius = glm::vec4((mesh->boundsMin + mesh->boundsMax) * 0.5f,
            std::max(glm::length(mesh->boundsMax - mesh->boundsMin) * 0.5f, 1e-3f));
        cpu.triangleCount = tris;
        cpu.materialIndex = mesh->materialIndex;
        GpuMeshlet gpu{};
        gpu.centerRadius = cpu.centerRadius;
        gpu.triangleStart = cpu.triangleStart;
        gpu.triangleCount = cpu.triangleCount;
        const size_t meshletOffset = slot.meshletIndex[0] * sizeof(GpuMeshlet);
        std::memcpy(static_cast<char*>(meshletMapped_) + meshletOffset, &gpu, sizeof(gpu));
        checkVk(vmaFlushAllocation(allocator_, meshletAllocation_, meshletOffset, sizeof(gpu)),
            "vmaFlushAllocation (broken mesh)");
        std::vector<uint32_t> mats = mesh->triangleMaterials;
        if (mats.size() != tris) mats.assign(tris, mesh->materialIndex);
        const size_t matOffset = static_cast<size_t>(slot.triangleStart[0]) * sizeof(uint32_t);
        std::memcpy(static_cast<char*>(triangleMaterialMapped_) + matOffset, mats.data(),
            mats.size() * sizeof(uint32_t));
        checkVk(vmaFlushAllocation(allocator_, triangleMaterialAllocation_, matOffset,
            mats.size() * sizeof(uint32_t)), "vmaFlushAllocation (broken mesh)");
    }
    if (added.empty()) return true;

    if (static_cast<VkDeviceSize>(vertexEnd) * sizeof(Vertex) > sandboxVertexCapacity_ ||
        static_cast<VkDeviceSize>(triEnd) * 3u * sizeof(uint32_t) > sandboxIndexCapacity_ ||
        static_cast<VkDeviceSize>(triEnd) * sizeof(uint32_t) > sandboxTriangleMaterialCapacity_ ||
        static_cast<VkDeviceSize>(geoMeshletEnd_ + added.size()) * sizeof(GpuMeshlet) >
            sandboxMeshletCapacity_) {
        return false;
    }

    const BufferRegion regions[2] = {
        {sandboxVertexBuffer_, static_cast<VkDeviceSize>(geoVertexEnd_) * sizeof(Vertex),
            verts.data(), verts.size() * sizeof(Vertex)},
        {meshletIndexBuffer_, static_cast<VkDeviceSize>(geoIndexEnd_) * sizeof(uint32_t),
            indices.data(), indices.size() * sizeof(uint32_t)},
    };
    writeBufferRegions(regions, 2u);
    std::vector<GpuMeshlet> gpu(added.size());
    for (size_t i = 0; i < added.size(); ++i) {
        gpu[i].centerRadius = added[i].centerRadius;
        gpu[i].triangleStart = added[i].triangleStart;
        gpu[i].triangleCount = added[i].triangleCount;
        gpu[i].pad0 = 0;
        gpu[i].pad1 = 0;
    }
    auto writeMappedAt = [&](VmaAllocation allocation, void* mapped, size_t offset,
                             const void* data, size_t bytes) {
        std::memcpy(static_cast<char*>(mapped) + offset, data, bytes);
        checkVk(vmaFlushAllocation(allocator_, allocation, offset, bytes),
            "vmaFlushAllocation (geometry append)");
    };
    writeMappedAt(meshletAllocation_, meshletMapped_, geoMeshletEnd_ * sizeof(GpuMeshlet),
        gpu.data(), gpu.size() * sizeof(GpuMeshlet));
    writeMappedAt(triangleMaterialAllocation_, triangleMaterialMapped_,
        static_cast<size_t>(geoIndexEnd_ / 3u) * sizeof(uint32_t), triMats.data(),
        triMats.size() * sizeof(uint32_t));

    for (const PendingChunk& p : chunks) {
        SandboxChunkRender& cr = sandboxChunks_[p.index];
        cr.meshletIndex = p.meshlet;
        cr.triangleStart = p.triStart;
        cr.triangleCount = added[p.meshlet - geoMeshletEnd_].triangleCount;
        cr.residentRevision = p.revision;
    }
    for (const CachedBodyMeshInfo& info : meshes) {
        const auto [it, inserted] = bodyMeshCacheIndex_.emplace(info.handle, bodyMeshCache_.size());
        if (inserted) bodyMeshCache_.push_back(info);
        else bodyMeshCache_[it->second] = info;
    }
    meshlets_.insert(meshlets_.end(), added.begin(), added.end());
    geoVertexEnd_ = vertexEnd;
    geoIndexEnd_ = triEnd * 3u;
    geoMeshletEnd_ += static_cast<uint32_t>(added.size());
    triangleCount_ = triEnd;
    sandboxRenderVertexCount_ = vertexEnd;
    ++geoAppends_;
    return true;
}

void MeshletRenderer::rebuildSandboxGeometryFull() {
    if (!sandboxActive_) return;
    HITCH_SCOPE("geometry.fullRebuild");
    ++geoFullRebuilds_;
    const auto rebuildStart = std::chrono::steady_clock::now();
    auto msFrom = [](std::chrono::steady_clock::time_point a) {
        return std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - a).count();
    };
    assignPersistentIds();
    std::vector<Vertex> renderVerts;
    std::vector<uint32_t> renderIndices;
    std::vector<GpuMeshletCpu> newMeshlets;
    std::vector<GpuInstance> newInstances;
    std::vector<glm::mat4> newInstanceModels;
    std::vector<glm::mat4> newPrevModels;
    std::vector<GpuDrawCandidate> newCandidates;
    std::vector<uint32_t> triMaterials;
    uint32_t globalTriOffset = 0;

    // Terrain chunks first.
    for (size_t ci = 0; ci < sandboxChunks_.size(); ++ci) {
        SandboxChunkRender& cr = sandboxChunks_[ci];
        const MeshAsset* mesh = assets_.findMesh(cr.meshHandle);
        cr.hasMesh = mesh != nullptr && !mesh->indices.empty();
        if (!cr.hasMesh) {
            cr.triangleCount = 0;
            continue;
        }
        const uint32_t baseVertex = static_cast<uint32_t>(renderVerts.size());
        renderVerts.insert(renderVerts.end(), mesh->vertices.begin(), mesh->vertices.end());
        for (uint32_t index : mesh->indices) {
            renderIndices.push_back(baseVertex + index);
        }
        const uint32_t triCount = static_cast<uint32_t>(mesh->indices.size() / 3u);
        GpuMeshletCpu meshlet{};
        const glm::vec3 center = (cr.bmin + cr.bmax) * 0.5f;
        const float radius = std::max(glm::length(cr.bmax - cr.bmin) * 0.5f, 1e-3f);
        meshlet.centerRadius = glm::vec4(center, radius);
        meshlet.triangleStart = globalTriOffset;
        meshlet.triangleCount = triCount;
        meshlet.materialIndex = 0u;
        const uint32_t meshletIndex = static_cast<uint32_t>(newMeshlets.size());
        newMeshlets.push_back(meshlet);
        triMaterials.insert(triMaterials.end(), triCount, 0u);
        GpuInstance inst{};
        inst.model = glm::mat4(1.0f);
        inst.materialIndex = 0u;
        inst.meshletStart = meshletIndex;
        inst.meshletCount = 1u;
        inst.triangleBase = globalTriOffset;
        inst.lodParams = glm::vec4(0.0f, 0.0f, 0.0f, 3.0f);
        const uint32_t instanceIndex = static_cast<uint32_t>(newInstances.size());
        newInstances.push_back(inst);
        newInstanceModels.push_back(glm::mat4(1.0f));
        newPrevModels.push_back(glm::mat4(1.0f));
        newCandidates.push_back(GpuDrawCandidate{instanceIndex, meshletIndex});
        cr.meshletIndex = meshletIndex;
        cr.triangleStart = globalTriOffset;
        cr.triangleCount = triCount;
        cr.renderInstanceIndex = instanceIndex;
        cr.residentRevision = mesh->revision;
        globalTriOffset += triCount;
    }

    const double msTerrain = msFrom(rebuildStart);
    // Unique body meshes appended once and shared through instance transforms.
    // Covers the sandbox primitive props, the medieval kit pieces and props, and
    // any imported models; each unique mesh already owns exactly one BLAS.
    struct BodyMeshInfo {
        MeshHandle handle = 0;
        uint32_t meshletIndex[3] = {0u, 0u, 0u};
        uint32_t triangleStart[3] = {0u, 0u, 0u};
        uint32_t blasKey[3] = {0u, 0u, 0u};
        uint32_t vertexOffset = 0;
        uint32_t vertexCount = 0;
        uint32_t materialIndex = 0;
        int lodCount = 0;
    };
    std::vector<BodyMeshInfo> bodyMeshes;
    auto findBodyMesh = [&](MeshHandle handle) -> const BodyMeshInfo* {
        for (const BodyMeshInfo& info : bodyMeshes) {
            if (info.handle == handle) return &info;
        }
        return nullptr;
    };
    auto addBodyMesh = [&](MeshHandle handle) {
        if (findBodyMesh(handle) != nullptr) return;
        const MeshAsset* baseMesh = assets_.findMesh(handle);
        if (baseMesh == nullptr || baseMesh->indices.empty()) return;
        const bool isNpcMesh = (handle == npcMeshHandle_);
        const bool isSingleMesh = isNpcMesh || handle == horizonRingMeshHandle_ ||
            isSkinnedMeshHandle(handle) || isBrokenMesh(*baseMesh);
        SandboxMeshLodSet npcLodSet;
        npcLodSet.base = handle;
        npcLodSet.mesh[0] = handle;
        const SandboxMeshLodSet& lodSet = isSingleMesh ? npcLodSet : ensureSandboxLodChain(handle);
        BodyMeshInfo info;
        info.handle = handle;
        info.materialIndex = baseMesh->materialIndex;
        for (int level = 0; level < 3; ++level) {
            const MeshAsset* mesh = assets_.findMesh(lodSet.mesh[level]);
            if (mesh == nullptr || mesh->indices.empty()) continue;
            if (level > 0 && info.lodCount != level) break; // chain must be contiguous
            const uint32_t baseVertex = static_cast<uint32_t>(renderVerts.size());
            renderVerts.insert(renderVerts.end(), mesh->vertices.begin(), mesh->vertices.end());
            if (level == 0) {
                info.vertexOffset = baseVertex;
                info.vertexCount = static_cast<uint32_t>(mesh->vertices.size());
            }
            if (isNpcMesh && level == 0) {
                npcVertexOffset_ = baseVertex;
                npcVertexCount_ = static_cast<uint32_t>(mesh->vertices.size());
            }
            for (uint32_t index : mesh->indices) {
                renderIndices.push_back(baseVertex + index);
            }
            const uint32_t triCount = static_cast<uint32_t>(mesh->indices.size() / 3u);
            GpuMeshletCpu meshlet{};
            const glm::vec3 center = (mesh->boundsMin + mesh->boundsMax) * 0.5f;
            const float radius = std::max(glm::length(mesh->boundsMax - mesh->boundsMin) * 0.5f, 1e-3f);
            meshlet.centerRadius = glm::vec4(center, radius);
            meshlet.triangleStart = globalTriOffset;
            meshlet.triangleCount = triCount;
            meshlet.materialIndex = mesh->materialIndex;
            info.meshletIndex[level] = static_cast<uint32_t>(newMeshlets.size());
            info.triangleStart[level] = globalTriOffset;
            if (accelManagerReady_ && accelManager_.hasBlas(mesh->handle)) {
                info.blasKey[level] = mesh->handle;
            }
            newMeshlets.push_back(meshlet);
            if (mesh->triangleMaterials.size() == triCount) {
                triMaterials.insert(triMaterials.end(), mesh->triangleMaterials.begin(),
                    mesh->triangleMaterials.end());
            } else {
                triMaterials.insert(triMaterials.end(), triCount, mesh->materialIndex);
            }
            info.lodCount = level + 1;
            globalTriOffset += triCount;
        }
        if (info.lodCount > 0) bodyMeshes.push_back(info);
    };
    for (const SandboxBody& body : sandboxBodies_) {
        if (body.assetId >= 2000u &&
            body.assetId < 2000u + static_cast<AssetID>(sdfWorld_.chunkCount())) {
            continue; // SDF chunk meshes are emitted as terrain meshlets above.
        }
        addBodyMesh(body.mesh);
    }
    // Runtime break meshes (fracture chunks + impact chips) are resident before
    // the first hit so a break only refreshes instances instead of rebuilding.
    for (uint32_t mat = 4u; mat <= 7u; ++mat) {
        const AssetRecord* crec = assets_.findAsset(fractureChunkAssetByMat_[mat]);
        if (crec != nullptr) addBodyMesh(crec->mesh);
    }
    if (const AssetRecord* srec = assets_.findAsset(1002u)) addBodyMesh(srec->mesh);
    if (const AssetRecord* brec = assets_.findAsset(1001u)) addBodyMesh(brec->mesh);
    bodyMeshCache_.clear();
    bodyMeshCacheIndex_.clear();
    bodyMeshCache_.reserve(bodyMeshes.size());
    for (const BodyMeshInfo& info : bodyMeshes) {
        CachedBodyMeshInfo c;
        c.handle = info.handle;
        c.vertexOffset = info.vertexOffset;
        c.vertexCount = info.vertexCount;
        c.materialIndex = info.materialIndex;
        c.lodCount = info.lodCount;
        for (int l = 0; l < 3; ++l) {
            c.meshletIndex[l] = info.meshletIndex[l];
            c.triangleStart[l] = info.triangleStart[l];
            c.blasKey[l] = info.blasKey[l];
        }
        if (const MeshAsset* resident = assets_.findMesh(info.handle)) c.revision = resident->revision;
        bodyMeshCacheIndex_.emplace(c.handle, bodyMeshCache_.size());
        bodyMeshCache_.push_back(c);
    }

    const double msBodyMeshes = msFrom(rebuildStart) - msTerrain;
    const float lodScale = std::clamp(settings_.lodDistanceScale, 0.15f, 10.0f);
    for (SandboxBody& body : sandboxBodies_) {
        body.inInstanceList = false;
        if (body.hiddenByFracturePreview) {
            body.lodInstanceCount = 0u;
            continue;
        }
        const BodyMeshInfo* info = findBodyMesh(body.mesh);
        if (info == nullptr) continue;
        if (body.mesh == horizonRingMeshHandle_ && !settings_.horizonRing) continue;
        if (isSkinnedMeshHandle(body.mesh)) {
            for (SkinnedInstance& sk : skinnedInstances_) {
                if (sk.meshHandle == body.mesh) {
                    sk.vertexOffset = info->vertexOffset;
                    sk.vertexCount = info->vertexCount;
                    break;
                }
            }
        }
        const AssetRecord* rec = assets_.findAsset(body.assetId);
        const MeshAsset* baseMesh = assets_.findMesh(body.mesh);
        float maxExt = 1.0f;
        if (baseMesh != nullptr) {
            const glm::vec3 ext = baseMesh->boundsMax - baseMesh->boundsMin;
            maxExt = std::max(ext.x, std::max(ext.y, ext.z));
        }
        float cullDist = std::max(settings_.lodFarDistance, 120.0f) * lodScale;
        float tlasDist = 0.0f;
        float d1 = 30.0f * lodScale;
        float d2 = 80.0f * lodScale;
        if (body.mesh == horizonRingMeshHandle_ ||
            (rec != nullptr && rec->meta.supportTag == "landmark")) {
            cullDist = 0.0f; // horizon skirt and horizon landmarks never distance-cull
            tlasDist = 0.0f;
        } else if (rec != nullptr) {
            const AssetPlacementClass cls = classifyAssetForWorldgen(rec->name, rec->meta);
            const bool tree = assetIsTreeFlora(rec->name);
            if (cls == AssetPlacementClass::Fauna || cls == AssetPlacementClass::Character) {
                cullDist = std::max(settings_.lodFarDistance, 260.0f) * lodScale;
                // Skinned actors cast RT shadows/GI within 80 m of the camera.
                tlasDist = isSkinnedMeshHandle(body.mesh) ? 80.0f : 0.0f;
            } else if (cls == AssetPlacementClass::Flora && !tree && maxExt <= 3.0f) {
                // Small plants are low-poly and tiny: keep them visible across the
                // full draw distance and hold detail far out before stepping down.
                cullDist = std::max(settings_.lodFarDistance, 300.0f) * lodScale;
                tlasDist = 160.0f * lodScale;
                d1 = std::min(std::max(d1, 150.0f * lodScale), cullDist * 0.45f);
                d2 = std::min(std::max(d2, 330.0f * lodScale), cullDist * 0.85f);
            } else if (cls == AssetPlacementClass::Flora) {
                // Trees keep full geometry and the first simplification much longer.
                d1 = std::max(d1, 90.0f * lodScale);
                d2 = std::max(d2, 220.0f * lodScale);
            } else if ((cls == AssetPlacementClass::OutdoorProp ||
                        cls == AssetPlacementClass::IndoorProp ||
                        cls == AssetPlacementClass::Unclassified) && maxExt <= 2.0f) {
                cullDist = 65.0f * lodScale;
                tlasDist = 35.0f * lodScale;
                d1 = std::min(d1, cullDist * 0.40f);
                d2 = std::min(d2, cullDist * 0.70f);
            }
            if ((meshRtFlags(body.mesh) & kMatRtRoad) != 0u) {
                // The road-edge fade in resolve queries neighbouring road pieces up to
                // 120 m away, so small pieces must stay in the TLAS that far.
                cullDist = std::max(cullDist, 140.0f * lodScale);
                if (tlasDist > 0.0f) tlasDist = std::max(tlasDist, 140.0f); // 0 = never culled
            }
        }
        const int instanceLods = (settings_.lodEnabled && info->lodCount > 1 &&
            body.mesh != npcMeshHandle_ && body.mesh != horizonRingMeshHandle_ &&
            !(rec != nullptr && rec->meta.supportTag == "landmark") &&
            !isSkinnedMeshHandle(body.mesh))
            ? info->lodCount : 1;
        const float maxHealthF = static_cast<float>(std::max(1, settings_.pickaxeHitsToBreak));
        body.damage = (settings_.crackOverlay && body.health >= 0 &&
            static_cast<float>(body.health) < maxHealthF)
            ? std::clamp(1.0f - static_cast<float>(body.health) / maxHealthF, 0.0f, 1.0f) : 0.0f;
        body.lodInstanceCount = static_cast<uint32_t>(instanceLods);
        body.inInstanceList = true;
        body.drawCullDistance = cullDist;
        body.tlasCullDistance = tlasDist;
        if (instanceLods > 1) {
            body.lodParams = glm::vec4(d1, instanceLods >= 3 ? d2 : 0.0f, cullDist, 0.0f);
        } else {
            body.lodParams = glm::vec4(0.0f, 0.0f, cullDist, 3.0f);
        }
        float skinnedVoff = 0.0f;
        float skinnedPrevBase = -1.0f;
        for (const SkinnedInstance& sk : skinnedInstances_) {
            if (sk.meshHandle == body.mesh && sk.prevBaseValid) {
                skinnedVoff = static_cast<float>(sk.vertexOffset);
                skinnedPrevBase = static_cast<float>(sk.prevBase);
                break;
            }
        }
        for (int level = 0; level < instanceLods; ++level) {
            GpuInstance inst{};
            inst.model = body.current;
            inst.materialIndex = body.materialOverrideId >= 0 ? static_cast<uint32_t>(body.materialOverrideId) : info->materialIndex;
            inst.meshletStart = info->meshletIndex[level];
            inst.meshletCount = 1u;
            inst.triangleBase = info->triangleStart[level];
            glm::vec4 lp = body.lodParams;
            if (instanceLods > 1) lp.w = static_cast<float>(level);
            inst.lodParams = lp;
            inst.damageParams = glm::vec4(body.damage, body.lightExtinguished ? 1.0f : 0.0f,
                skinnedVoff, skinnedPrevBase);
            fillCrackParams(body, inst);
            const uint32_t instanceIndex = static_cast<uint32_t>(newInstances.size());
            newInstances.push_back(inst);
            newInstanceModels.push_back(body.current);
            newPrevModels.push_back(body.previous);
            newCandidates.push_back(GpuDrawCandidate{instanceIndex, info->meshletIndex[level]});
            body.lodMeshletStart[level] = info->meshletIndex[level];
            body.lodTriangleBase[level] = info->triangleStart[level];
            body.lodBlasKey[level] = info->blasKey[level];
            if (level == 0) {
                body.renderInstanceIndex = instanceIndex;
                body.meshletIndex = info->meshletIndex[0];
                body.triangleBase = info->triangleStart[0];
                body.materialIndex = body.materialOverrideId >= 0 ? static_cast<uint32_t>(body.materialOverrideId) : info->materialIndex;
                body.blasKey = info->blasKey[0];
            }
        }
    }

    const double msInstances = msFrom(rebuildStart) - msTerrain - msBodyMeshes;
    if (renderVerts.size() * sizeof(Vertex) > sandboxVertexCapacity_ ||
        renderIndices.size() * sizeof(uint32_t) > sandboxIndexCapacity_ ||
        newMeshlets.size() * sizeof(GpuMeshlet) > sandboxMeshletCapacity_ ||
        newInstances.size() * sizeof(GpuInstance) > sandboxInstanceCapacity_ ||
        triMaterials.size() * sizeof(uint32_t) > sandboxTriangleMaterialCapacity_ ||
        newCandidates.size() * sizeof(GpuDrawCandidate) > sandboxCandidateCapacity_) {
        // Years of breaking can outgrow the buffers: the oldest rubble makes room.
        std::vector<uint64_t> rubble;
        for (const SandboxBody& b : sandboxBodies_) {
            if (b.isRubble) rubble.push_back(b.rubbleSeq);
        }
        if (!rubble.empty()) {
            std::nth_element(rubble.begin(), rubble.begin() + static_cast<std::ptrdiff_t>(rubble.size() / 2u), rubble.end());
            const uint64_t newest = rubble[rubble.size() / 2u];
            for (size_t i = sandboxBodies_.size(); i-- > 0;) {
                if (i < sandboxBodies_.size() && sandboxBodies_[i].isRubble && sandboxBodies_[i].rubbleSeq <= newest) {
                    removeSandboxBodyAt(i);
                }
            }
            std::printf("[geometry] buffers full: cleared the older half of %zu rubble pieces\n", rubble.size());
            rebuildSandboxGeometryFull();
            return;
        }
        std::fprintf(stderr, "[geometry] over capacity: verts %zu/%zu indices %zu/%zu meshlets %zu/%zu instances %zu/%zu "
            "materials %zu/%zu candidates %zu/%zu\n", renderVerts.size(), static_cast<size_t>(sandboxVertexCapacity_ / sizeof(Vertex)),
            renderIndices.size(), static_cast<size_t>(sandboxIndexCapacity_ / sizeof(uint32_t)), newMeshlets.size(),
            static_cast<size_t>(sandboxMeshletCapacity_ / sizeof(GpuMeshlet)), newInstances.size(),
            static_cast<size_t>(sandboxInstanceCapacity_ / sizeof(GpuInstance)), triMaterials.size(),
            static_cast<size_t>(sandboxTriangleMaterialCapacity_ / sizeof(uint32_t)), newCandidates.size(),
            static_cast<size_t>(sandboxCandidateCapacity_ / sizeof(GpuDrawCandidate)));
        fail("sandbox render geometry exceeded fixed buffer capacity");
    }

    writeBufferImmediate(sandboxVertexBuffer_, renderVerts.data(),
        renderVerts.size() * sizeof(Vertex));
    writeBufferImmediate(meshletIndexBuffer_, renderIndices.data(),
        renderIndices.size() * sizeof(uint32_t));

    std::vector<GpuMeshlet> gpuMeshlets(newMeshlets.size());
    for (size_t i = 0; i < newMeshlets.size(); ++i) {
        gpuMeshlets[i].centerRadius = newMeshlets[i].centerRadius;
        gpuMeshlets[i].triangleStart = newMeshlets[i].triangleStart;
        gpuMeshlets[i].triangleCount = newMeshlets[i].triangleCount;
        gpuMeshlets[i].pad0 = 0;
        gpuMeshlets[i].pad1 = 0;
    }
    writeMappedBuffer(meshletBuffer_, meshletAllocation_, meshletMapped_, gpuMeshlets.data(),
        gpuMeshlets.size() * sizeof(GpuMeshlet));
    writeMappedBuffer(instanceBuffer_, instanceAllocation_, instanceMapped_, newInstances.data(),
        newInstances.size() * sizeof(GpuInstance));
    writeMappedBuffer(prevInstanceBuffer_, prevInstanceAllocation_, prevInstanceMapped_,
        newPrevModels.data(), newPrevModels.size() * sizeof(glm::mat4));
    writeMappedBuffer(triangleMaterialBuffer_, triangleMaterialAllocation_, triangleMaterialMapped_,
        triMaterials.data(), triMaterials.size() * sizeof(uint32_t));
    writeMappedBuffer(candidateBuffer_, candidateAllocation_, candidateMapped_, newCandidates.data(),
        newCandidates.size() * sizeof(GpuDrawCandidate));

    meshlets_ = std::move(newMeshlets);
    instanceModels_ = std::move(newInstanceModels);
    sandboxInstanceModels_ = instanceModels_;
    sandboxPrevModels_ = std::move(newPrevModels);
    instanceCount_ = static_cast<uint32_t>(instanceModels_.size());
    triangleCount_ = globalTriOffset;
    sandboxRenderVertexCount_ = static_cast<uint32_t>(renderVerts.size());
    activeCandidateCount_ = static_cast<uint32_t>(newCandidates.size());
    geoVertexEnd_ = static_cast<uint32_t>(renderVerts.size());
    geoIndexEnd_ = static_cast<uint32_t>(renderIndices.size());
    geoMeshletEnd_ = static_cast<uint32_t>(meshlets_.size());
    geometryResident_ = true;
    geometryListDirty_ = false;

    boundsMin_ = sdfWorld_.boundsMin();
    boundsMax_ = sdfWorld_.boundsMax();
    for (const SandboxBody& body : sandboxBodies_) {
        const glm::vec3 p = glm::vec3(body.current[3]);
        boundsMin_ = glm::min(boundsMin_, p - glm::vec3(3.0f));
        boundsMax_ = glm::max(boundsMax_, p + glm::vec3(3.0f));
    }
    const double msTotal = msFrom(rebuildStart);
    if (msTotal > 8.0) {
        std::printf("[perf] rebuild geometry %.2f ms (terrain %.2f bodyMeshes %.2f instances %.2f upload/rest %.2f) verts=%zu tris=%u instances=%u chunks=%zu bodies=%zu\n",
            msTotal, msTerrain, msBodyMeshes, msInstances,
            msTotal - msTerrain - msBodyMeshes - msInstances, renderVerts.size(),
            globalTriOffset, static_cast<unsigned>(newInstances.size()), sandboxChunks_.size(),
            sandboxBodies_.size());
    }
}

uint8_t MeshletRenderer::meshRtFlags(MeshHandle handle) {
    if (auto it = meshRtFlags_.find(handle); it != meshRtFlags_.end()) return it->second;
    uint8_t flags = 0u;
    const MeshAsset* mesh = assets_.findMesh(handle);
    if (mesh == nullptr) return flags;
    auto add = [&](uint32_t mat) {
        if (mat < materialRtFlags_.size()) flags |= materialRtFlags_[mat];
    };
    if (mesh->triangleMaterials.empty()) {
        add(mesh->materialIndex);
    } else {
        for (uint32_t mat : mesh->triangleMaterials) add(mat);
    }
    meshRtFlags_.emplace(handle, flags);
    return flags;
}

bool MeshletRenderer::buildSandboxInstanceList(std::vector<GpuInstance>& newInstances,
    std::vector<GpuDrawCandidate>& newCandidates, std::vector<glm::mat4>& newPrevModels) {
    newInstances.clear();
    newCandidates.clear();
    newPrevModels.clear();
    const size_t reserveCount = sandboxBodies_.size() * 2u + sandboxChunks_.size() + 32u;
    newInstances.reserve(reserveCount);
    newCandidates.reserve(reserveCount);
    newPrevModels.reserve(reserveCount);
    // Terrain chunk instances must come first, matching full geometry rebuild order.
    for (SandboxChunkRender& cr : sandboxChunks_) {
        if (!cr.hasMesh) continue;
        GpuInstance inst{};
        inst.model = glm::mat4(1.0f);
        inst.materialIndex = 0u;
        inst.meshletStart = cr.meshletIndex;
        inst.meshletCount = 1u;
        inst.triangleBase = cr.triangleStart;
        inst.lodParams = glm::vec4(0.0f, 0.0f, 0.0f, 3.0f);
        const uint32_t instanceIndex = static_cast<uint32_t>(newInstances.size());
        newInstances.push_back(inst);
        newPrevModels.push_back(glm::mat4(1.0f));
        newCandidates.push_back(GpuDrawCandidate{instanceIndex, cr.meshletIndex});
        cr.renderInstanceIndex = instanceIndex;
    }
    const float lodScale = std::clamp(settings_.lodDistanceScale, 0.15f, 10.0f);
    for (SandboxBody& body : sandboxBodies_) {
        body.inInstanceList = false;
        if (body.hiddenByFracturePreview) continue;
        const CachedBodyMeshInfo* info = nullptr;
        if (const auto it = bodyMeshCacheIndex_.find(body.mesh); it != bodyMeshCacheIndex_.end()) {
            info = &bodyMeshCache_[it->second];
        }
        if (info == nullptr) {
            if (body.mesh == horizonRingMeshHandle_ && !settings_.horizonRing) continue;
            if (body.assetId >= 2000u &&
                body.assetId < 2000u + static_cast<AssetID>(sdfWorld_.chunkCount())) {
                continue;
            }
            const MeshAsset* m = assets_.findMesh(body.mesh);
            if (m != nullptr && !m->indices.empty()) return false; // new unique mesh
            continue;
        }
        if (body.mesh == horizonRingMeshHandle_ && !settings_.horizonRing) continue;
        if (isSkinnedMeshHandle(body.mesh)) {
            for (SkinnedInstance& sk : skinnedInstances_) {
                if (sk.meshHandle == body.mesh) {
                    sk.vertexOffset = info->vertexOffset;
                    sk.vertexCount = info->vertexCount;
                    break;
                }
            }
        }
        const AssetRecord* rec = assets_.findAsset(body.assetId);
        const MeshAsset* baseMesh = assets_.findMesh(body.mesh);
        float maxExt = 1.0f;
        if (baseMesh != nullptr) {
            const glm::vec3 ext = baseMesh->boundsMax - baseMesh->boundsMin;
            maxExt = std::max(ext.x, std::max(ext.y, ext.z));
        }
        float cullDist = std::max(settings_.lodFarDistance, 120.0f) * lodScale;
        float tlasDist = 0.0f;
        float d1 = 30.0f * lodScale;
        float d2 = 80.0f * lodScale;
        if (body.mesh == horizonRingMeshHandle_ ||
            (rec != nullptr && rec->meta.supportTag == "landmark")) {
            cullDist = 0.0f;
            tlasDist = 0.0f;
        } else if (rec != nullptr) {
            const AssetPlacementClass cls = classifyAssetForWorldgen(rec->name, rec->meta);
            const bool tree = assetIsTreeFlora(rec->name);
            if (cls == AssetPlacementClass::Fauna || cls == AssetPlacementClass::Character) {
                cullDist = std::max(settings_.lodFarDistance, 260.0f) * lodScale;
                tlasDist = isSkinnedMeshHandle(body.mesh) ? 80.0f : 0.0f;
            } else if (cls == AssetPlacementClass::Flora && !tree && maxExt <= 3.0f) {
                // Small plants are low-poly and tiny: keep them visible across the
                // full draw distance and hold detail far out before stepping down.
                cullDist = std::max(settings_.lodFarDistance, 300.0f) * lodScale;
                tlasDist = 160.0f * lodScale;
                d1 = std::min(std::max(d1, 150.0f * lodScale), cullDist * 0.45f);
                d2 = std::min(std::max(d2, 330.0f * lodScale), cullDist * 0.85f);
            } else if (cls == AssetPlacementClass::Flora) {
                // Trees keep full geometry and the first simplification much longer.
                d1 = std::max(d1, 90.0f * lodScale);
                d2 = std::max(d2, 220.0f * lodScale);
            } else if ((cls == AssetPlacementClass::OutdoorProp ||
                        cls == AssetPlacementClass::IndoorProp ||
                        cls == AssetPlacementClass::Unclassified) && maxExt <= 2.0f) {
                cullDist = 65.0f * lodScale;
                tlasDist = 35.0f * lodScale;
                d1 = std::min(d1, cullDist * 0.40f);
                d2 = std::min(d2, cullDist * 0.70f);
            }
            if ((meshRtFlags(body.mesh) & kMatRtRoad) != 0u) {
                // The road-edge fade in resolve queries neighbouring road pieces up to
                // 120 m away, so small pieces must stay in the TLAS that far.
                cullDist = std::max(cullDist, 140.0f * lodScale);
                if (tlasDist > 0.0f) tlasDist = std::max(tlasDist, 140.0f); // 0 = never culled
            }
        }
        const int instanceLods = (settings_.lodEnabled && info->lodCount > 1 &&
            body.mesh != npcMeshHandle_ && body.mesh != horizonRingMeshHandle_ &&
            !isSkinnedMeshHandle(body.mesh)) ? info->lodCount : 1;
        const float maxHealthF = static_cast<float>(std::max(1, settings_.pickaxeHitsToBreak));
        body.damage = (settings_.crackOverlay && body.health >= 0 &&
            static_cast<float>(body.health) < maxHealthF)
            ? std::clamp(1.0f - static_cast<float>(body.health) / maxHealthF, 0.0f, 1.0f) : 0.0f;
        body.lodInstanceCount = static_cast<uint32_t>(instanceLods);
        body.inInstanceList = true;
        body.drawCullDistance = cullDist;
        body.tlasCullDistance = tlasDist;
        if (instanceLods > 1) {
            body.lodParams = glm::vec4(d1, instanceLods >= 3 ? d2 : 0.0f, cullDist, 0.0f);
        } else {
            body.lodParams = glm::vec4(0.0f, 0.0f, cullDist, 3.0f);
        }
        float skinnedVoff = 0.0f;
        float skinnedPrevBase = -1.0f;
        for (const SkinnedInstance& sk : skinnedInstances_) {
            if (sk.meshHandle == body.mesh && sk.prevBaseValid) {
                skinnedVoff = static_cast<float>(sk.vertexOffset);
                skinnedPrevBase = static_cast<float>(sk.prevBase);
                break;
            }
        }
        for (int level = 0; level < instanceLods; ++level) {
            GpuInstance inst{};
            inst.model = body.current;
            inst.materialIndex = body.materialOverrideId >= 0 ? static_cast<uint32_t>(body.materialOverrideId) : info->materialIndex;
            inst.meshletStart = info->meshletIndex[level];
            inst.meshletCount = 1u;
            inst.triangleBase = info->triangleStart[level];
            glm::vec4 lp = body.lodParams;
            if (instanceLods > 1) lp.w = static_cast<float>(level);
            inst.lodParams = lp;
            inst.damageParams = glm::vec4(body.damage, body.lightExtinguished ? 1.0f : 0.0f,
                skinnedVoff, skinnedPrevBase);
            fillCrackParams(body, inst);
            const uint32_t instanceIndex = static_cast<uint32_t>(newInstances.size());
            newInstances.push_back(inst);
            newPrevModels.push_back(body.previous);
            newCandidates.push_back(GpuDrawCandidate{instanceIndex, info->meshletIndex[level]});
            body.lodMeshletStart[level] = info->meshletIndex[level];
            body.lodTriangleBase[level] = info->triangleStart[level];
            body.lodBlasKey[level] = info->blasKey[level];
            if (level == 0) {
                body.renderInstanceIndex = instanceIndex;
                body.meshletIndex = info->meshletIndex[0];
                body.triangleBase = info->triangleStart[0];
                body.materialIndex = body.materialOverrideId >= 0 ? static_cast<uint32_t>(body.materialOverrideId) : info->materialIndex;
                body.blasKey = info->blasKey[0];
            }
        }
    }
    return true;
}

bool MeshletRenderer::commitSandboxInstanceList() {
    if (!sandboxActive_ || bodyMeshCache_.empty()) return false;
    std::vector<GpuInstance> instances;
    std::vector<GpuDrawCandidate> candidates;
    std::vector<glm::mat4> prevModels;
    if (!buildSandboxInstanceList(instances, candidates, prevModels)) return false;
    if (instances.size() * sizeof(GpuInstance) > sandboxInstanceCapacity_ ||
        candidates.size() * sizeof(GpuDrawCandidate) > sandboxCandidateCapacity_) {
        return false;
    }
    writeMappedBuffer(instanceBuffer_, instanceAllocation_, instanceMapped_, instances.data(),
        instances.size() * sizeof(GpuInstance));
    writeMappedBuffer(prevInstanceBuffer_, prevInstanceAllocation_, prevInstanceMapped_,
        prevModels.data(), prevModels.size() * sizeof(glm::mat4));
    writeMappedBuffer(candidateBuffer_, candidateAllocation_, candidateMapped_, candidates.data(),
        candidates.size() * sizeof(GpuDrawCandidate));
    instanceModels_.resize(instances.size());
    for (size_t i = 0; i < instances.size(); ++i) instanceModels_[i] = instances[i].model;
    sandboxInstanceModels_ = instanceModels_;
    sandboxPrevModels_ = std::move(prevModels);
    instanceCount_ = static_cast<uint32_t>(instances.size());
    activeCandidateCount_ = static_cast<uint32_t>(candidates.size());
    boundsMin_ = sdfWorld_.boundsMin();
    boundsMax_ = sdfWorld_.boundsMax();
    for (const SandboxBody& body : sandboxBodies_) {
        const glm::vec3 p = glm::vec3(body.current[3]);
        boundsMin_ = glm::min(boundsMin_, p - glm::vec3(3.0f));
        boundsMax_ = glm::max(boundsMax_, p + glm::vec3(3.0f));
    }
    return true;
}

void MeshletRenderer::buildSandboxInstancesAndTlas() {
    HITCH_SCOPE("instances+tlasList");
    if (!sandboxActive_ || !accelManagerReady_) return;
    syncDecalBodies();
    std::vector<GpuInstance> instances;
    std::vector<glm::mat4> prevModels;
    std::vector<AccelTlasInstance> tlasInstances;
    instances.reserve(static_cast<size_t>(instanceCount_) + 32u);
    prevModels.reserve(static_cast<size_t>(instanceCount_) + 32u);
    tlasInstances.reserve(sandboxBodies_.size() + sandboxChunks_.size());
    const glm::vec3 cameraPos = nrdCameraValid_
        ? glm::vec3(glm::inverse(nrdView_)[3]) : glm::vec3(0.0f);

    for (const SandboxChunkRender& cr : sandboxChunks_) {
        if (!cr.hasMesh) continue;
        GpuInstance inst{};
        inst.model = glm::mat4(1.0f);
        inst.materialIndex = 0u;
        inst.meshletStart = cr.meshletIndex;
        inst.meshletCount = 1u;
        inst.triangleBase = cr.triangleStart;
        inst.lodParams = glm::vec4(0.0f, 0.0f, 0.0f, 3.0f);
        instances.push_back(inst);
        prevModels.push_back(glm::mat4(1.0f));
        AccelTlasInstance tlas;
        tlas.transform = glm::mat4(1.0f);
        tlas.blasKey = cr.meshHandle;
        tlas.instanceCustomIndex = cr.renderInstanceIndex;
        tlas.mask = static_cast<uint8_t>(kRtMaskDefault | kRtMaskTerrain);
        tlasInstances.push_back(tlas);
    }
    for (const SandboxBody& body : sandboxBodies_) {
        if (!body.inInstanceList || body.hiddenByFracturePreview) continue;
        bool cracked = false;
        const int count = std::clamp<int>(static_cast<int>(body.lodInstanceCount), 1, 3);
        for (int level = 0; level < count; ++level) {
            GpuInstance inst{};
            inst.model = body.current;
            inst.materialIndex = body.materialIndex;
            inst.meshletStart = body.lodMeshletStart[level];
            inst.meshletCount = 1u;
            inst.triangleBase = body.lodTriangleBase[level];
            glm::vec4 lp = body.lodParams;
            if (count > 1) lp.w = static_cast<float>(level);
            inst.lodParams = lp;
            float skinnedVoff = 0.0f;
            float skinnedPrevBase = -1.0f;
            for (const SkinnedInstance& sk : skinnedInstances_) {
                if (sk.meshHandle == body.mesh && sk.prevBaseValid) {
                    skinnedVoff = static_cast<float>(sk.vertexOffset);
                    skinnedPrevBase = static_cast<float>(sk.prevBase);
                    break;
                }
            }
            inst.damageParams = glm::vec4(body.damage, body.lightExtinguished ? 1.0f : 0.0f,
                skinnedVoff, skinnedPrevBase);
            fillCrackParams(body, inst);
            cracked = cracked || inst.crackB.w > 0.5f || inst.crackD.w > 0.5f;
            instances.push_back(inst);
            prevModels.push_back(body.previous);
        }
        // Distance-culled TLAS membership for small layers (flora > 160 m,
        // small props > 35 m by default, scaled by the LOD distance multiplier).
        if (nrdCameraValid_ && body.tlasCullDistance > 0.0f) {
            const glm::vec3 p(body.current[3]);
            if (glm::distance(p, cameraPos) > body.tlasCullDistance) {
                continue;
            }
        }
        if (body.noTlas) {
            continue; // dynamic skinned NPC: rasterized only, no stale rest-pose BLAS in TLAS
        }
        // Step 7: beyond 60 m (scaled) use the simplified LOD2 proxy BLAS in the
        // TLAS so ray-query traversal stays fast on dense distant meshes.
        uint32_t tlasBlasKey = body.blasKey;
        uint32_t tlasInstanceIndex = body.renderInstanceIndex;
        if (settings_.lodEnabled && body.lodInstanceCount >= 3u && body.lodBlasKey[2] != 0u &&
            nrdCameraValid_) {
            const glm::vec3 p(body.current[3]);
            const float switchDist = 60.0f * std::clamp(settings_.lodDistanceScale, 0.15f, 10.0f);
            if (glm::distance(p, cameraPos) > switchDist) {
                tlasBlasKey = body.lodBlasKey[2];
                // LOD instances are consecutive. Hits on the LOD2 BLAS must index the LOD2
                // triangle range; with LOD0's they fetched unrelated triangles and materials.
                tlasInstanceIndex = body.renderInstanceIndex + 2u;
            }
        }
        AccelTlasInstance tlas;
        tlas.transform = body.current;
        tlas.blasKey = tlasBlasKey;
        tlas.instanceCustomIndex = tlasInstanceIndex;
        const uint8_t rtFlags = meshRtFlags(body.mesh);
        tlas.nonOpaque = cracked || (settings_.rtAlphaTest && (rtFlags & kMatRtAlpha) != 0u);
        tlas.mask = (rtFlags & kMatRtWater) != 0u ? static_cast<uint8_t>(kRtMaskWater)
            : static_cast<uint8_t>(kRtMaskDefault |
                ((rtFlags & kMatRtRoad) != 0u ? kRtMaskRoad : 0u));
        tlasInstances.push_back(tlas);
    }
    if (instances.size() * sizeof(GpuInstance) <= sandboxInstanceCapacity_) {
        writeMappedBuffer(instanceBuffer_, instanceAllocation_, instanceMapped_, instances.data(),
            instances.size() * sizeof(GpuInstance));
        writeMappedBuffer(prevInstanceBuffer_, prevInstanceAllocation_, prevInstanceMapped_,
            prevModels.data(), prevModels.size() * sizeof(glm::mat4));
    }
    instanceModels_.resize(instances.size());
    for (size_t i = 0; i < instances.size(); ++i) {
        instanceModels_[i] = instances[i].model;
    }
    sandboxPrevModels_ = std::move(prevModels);

    accelManager_.setFrame(frameCounter_);
    // The TLAS build is recorded inside the main frame command buffer after the
    // batched skinned BLAS refits (recordFrame), avoiding per-frame queue waits.
    pendingTlasInstances_ = std::move(tlasInstances);
    accelManager_.flushDeferred(frameCounter_);
}

void MeshletRenderer::processSandboxDirtyChunks() {
    if (!sandboxActive_) return;
    const int maxDirty = std::clamp(settings_.maxDirtyChunksPerFrame, 1, 16);
    int processed = 0;
    uint64_t blasBuilt = 0;
    std::vector<Vertex> verts;
    std::vector<uint32_t> indices;
    glm::vec3 bmin(0.0f), bmax(0.0f);
    using Clock = std::chrono::steady_clock;
    while (processed < maxDirty && !sdfWorld_.dirtyChunks().empty()) {
        const int chunkIndexValue = sdfWorld_.dirtyChunks().front();
        sdfWorld_.resampleChunk(chunkIndexValue);
        const auto meshStart = Clock::now();
        const bool hasSurface = sdfWorld_.meshChunk(chunkIndexValue, verts, indices, bmin, bmax);
        cpuMeshMs_ += std::chrono::duration<double, std::milli>(Clock::now() - meshStart).count();
        ++sandboxMeshChunksBuilt_;
        SandboxChunkRender& cr = sandboxChunks_[static_cast<size_t>(chunkIndexValue)];
        MeshAsset* mesh = assets_.findMeshMutable(cr.meshHandle);
        if (mesh != nullptr) {
            mesh->vertices = verts;
            mesh->indices = indices;
            mesh->boundsMin = bmin;
            mesh->boundsMax = bmax;
            mesh->materialIndex = 0u;
        }
        cr.hasMesh = hasSurface;
        if (cr.streamReload) {
            cr.streamReload = false;
            const uint32_t tris = static_cast<uint32_t>(indices.size() / 3u);
            if (tris == cr.streamExpectedTris) {
                ++sandboxChunksReloadSame_;
            } else {
                ++sandboxChunksReloadDiff_;
            }
        }
        glm::vec3 cbmin, cbmax;
        sdfWorld_.chunkWorldAabb(chunkIndexValue, cbmin, cbmax);
        if (hasSurface) {
            cr.bmin = bmin;
            cr.bmax = bmax;
            std::string blasError;
            const auto blasStart = Clock::now();
            const bool blasOk = accelManager_.createOrUpdateBlas(cr.meshHandle, verts.data(),
                static_cast<uint32_t>(verts.size()), indices.data(),
                static_cast<uint32_t>(indices.size()), true, blasError);
            cpuBlasBuildMs_ += std::chrono::duration<double, std::milli>(
                Clock::now() - blasStart).count();
            if (!blasOk) {
                std::fprintf(stderr, "[rt] chunk BLAS build failed: %s\n", blasError.c_str());
            } else {
                ++blasBuilt;
            }
        } else {
            cr.bmin = cbmin;
            cr.bmax = cbmax;
            accelManager_.removeBlas(cr.meshHandle);
        }
        if (physicsActive_) {
            const auto swapStart = Clock::now();
            physics_.updateChunk(chunkIndexValue,
                hasSurface ? verts.data() : nullptr,
                hasSurface ? static_cast<uint32_t>(verts.size()) : 0u,
                hasSurface ? indices.data() : nullptr,
                hasSurface ? static_cast<uint32_t>(indices.size()) : 0u,
                cbmin, cbmax);
            cpuMeshShapeSwapMs_ += std::chrono::duration<double, std::milli>(
                Clock::now() - swapStart).count();
        }
        onChunkDirty(cbmin, cbmax);
        sdfWorld_.clearDirty(chunkIndexValue);
        ++processed;
    }
    sandboxBlasBuildsThisFrame_ = blasBuilt;
    if (blasBuilt > sandboxMaxBlasBuildsPerFrame_) {
        sandboxMaxBlasBuildsPerFrame_ = blasBuilt;
    }
    if (processed > 0) {
        ++sandboxDirtyProcessedFrames_;
    }
    if (processed > 0 && sdfWorld_.dirtyChunks().empty()) refreshRoads();
    if (processed > 0 || sandboxStreamGeometryDirty_) {
        sandboxStreamGeometryDirty_ = false;
        rebuildSandboxRenderGeometry();
    }
}

void MeshletRenderer::streamSandboxChunks(const glm::vec3& cameraPos) {
    if (!sandboxActive_ || sandboxChunks_.empty()) return;
    // L15 cell streaming: unload terrain render cells beyond the stream radius and queue
    // them for re-meshing on approach. Edits live in SdfWorld's stored samples and CSG ops,
    // so a reloaded chunk is re-meshed with its damage intact. Work per frame is budgeted
    // (a few cells each way) so large camera jumps never stall the frame.
    const float radius = settings_.chunkStreamRadius;
    if (radius <= 0.0f && sandboxChunksOutCount_ == 0u) return;
    const float unloadDist = radius * 1.25f + 8.0f;
    const float reloadDist = radius > 0.0f ? radius + 4.0f : 1e9f;
    constexpr int kMaxReloadsPerFrame = 2;
    constexpr int kMaxUnloadsPerFrame = 4;
    int reloads = 0;
    int unloads = 0;
    for (size_t ci = 0; ci < sandboxChunks_.size(); ++ci) {
        SandboxChunkRender& cr = sandboxChunks_[ci];
        glm::vec3 cbmin, cbmax;
        sdfWorld_.chunkWorldAabb(static_cast<int>(ci), cbmin, cbmax);
        const glm::vec3 center = (cbmin + cbmax) * 0.5f;
        const float dist = glm::length(center - cameraPos);
        if (radius > 0.0f && dist > unloadDist) {
            if (cr.hasMesh || !cr.streamedOut) {
                if (unloads >= kMaxUnloadsPerFrame) continue;
                MeshAsset* mesh = assets_.findMeshMutable(cr.meshHandle);
                if (mesh != nullptr) {
                    std::vector<Vertex>().swap(mesh->vertices);
                    std::vector<uint32_t>().swap(mesh->indices);
                }
                cr.streamExpectedTris = cr.hasMesh ? cr.triangleCount : 0u;
                cr.hasMesh = false;
                cr.triangleCount = 0;
                cr.streamedOut = true;
                accelManager_.removeBlas(cr.meshHandle);
                if (physicsActive_) {
                    physics_.updateChunk(static_cast<int>(ci), nullptr, 0u, nullptr, 0u,
                        cbmin, cbmax);
                }
                sandboxStreamGeometryDirty_ = true;
                ++unloads;
                ++sandboxChunksStreamedOut_;
                ++sandboxChunksOutCount_;
            }
        } else if (cr.streamedOut && dist < reloadDist) {
            if (reloads < kMaxReloadsPerFrame &&
                !sdfWorld_.isChunkDirty(static_cast<int>(ci))) {
                cr.streamedOut = false;
                cr.streamReload = true;
                sdfWorld_.requestChunkRemesh(static_cast<int>(ci));
                ++reloads;
                ++sandboxChunksStreamedIn_;
                if (sandboxChunksOutCount_ > 0u) --sandboxChunksOutCount_;
            }
        }
    }
}

void MeshletRenderer::rebuildSandboxIfRequested() {
    if (!sandboxActive_ || !sandboxNeedsRebuild_) return;
    {
        sandboxNeedsRebuild_ = false;
        vkQueueWaitIdle(queue_);
        destroySandboxResources();
        destroyBuffers();
        if (descriptorPool_ != VK_NULL_HANDLE) {
            vkDestroyDescriptorPool(device_, descriptorPool_, nullptr);
            descriptorPool_ = VK_NULL_HANDLE;
            descriptorSet_ = VK_NULL_HANDLE;
        }
        buildSandboxGeometry(SceneData{});
        createDescriptorSet();
        std::printf("[sandbox] rebuilt resources for changed config\n");
    }
}

void MeshletRenderer::updateSandboxWorld(float dt, const glm::vec3& cameraPos) {
    if (!sandboxActive_) return;
    const auto cpuWorldStart = std::chrono::steady_clock::now();
    rebuildSandboxIfRequested();
    ++sandboxCpuFrames_;
    updateSandboxFire(dt);
    if (destructDirty_) {
        HITCH_SCOPE("destruction.rebuildGraph");
        rebuildDestructibleStructures();
    }
    accelManager_.setFrame(frameCounter_);
    if (settings_.sandboxScriptedDemo && !scriptedCarveDone_ && frameCounter_ == 60u) {
        sdfWorld_.carveSphere(glm::vec3(0.0f, -2.5f, 0.0f), 5.5f);
        sdfWorld_.carveBox(glm::vec3(15.5f, 4.8f, -20.0f), glm::vec3(20.5f, 7.6f, 20.0f));
        activeManifest_.csgOps = sdfWorld_.csgOps();
        scriptedCarveDone_ = true;
        std::printf("[sandbox] frame 60 scripted CSG: carveSphere crater + carveBox tunnel "
            "(dirty chunks %zu)\n", sdfWorld_.dirtyChunks().size());
    }
    if (settings_.sandboxScriptedDemo && settings_.sandboxScriptedCollapse &&
        !scriptedCollapseDone_ && frameCounter_ == 60u) {
        scriptedCollapseKeep();
        scriptedCollapseDone_ = true;
    }
    {
        HITCH_SCOPE("terrain.stream+remesh");
        streamSandboxChunks(cameraPos);
        processSandboxDirtyChunks();
    }
    if (settings_.chunkStreamRadius > 0.0f && frameCounter_ != 0u &&
        (frameCounter_ % 120u) == 0u) {
        std::printf("[stream] frame=%llu radius=%.0f activeChunks=%u streamedOut=%llu streamedIn=%llu reloadSame=%llu reloadDiff=%llu\n",
            static_cast<unsigned long long>(frameCounter_),
            static_cast<double>(settings_.chunkStreamRadius),
            sandboxActiveChunkCount(),
            static_cast<unsigned long long>(sandboxChunksStreamedOut_),
            static_cast<unsigned long long>(sandboxChunksStreamedIn_),
            static_cast<unsigned long long>(sandboxChunksReloadSame_),
            static_cast<unsigned long long>(sandboxChunksReloadDiff_));
    }
    if (sandboxLodGeometryDirty_) {
        sandboxLodGeometryDirty_ = false;
        rebuildSandboxRenderGeometry();
    }
    for (SandboxBody& body : sandboxBodies_) {
        // Skinned actors record their own previous transform when their body
        // transform is written (setPlayerState / NPC update / setHorseState).
        // Overwriting it here erased the previous-frame transform of the player
        // avatar (set before this point), which broke its motion vectors and made
        // temporal filters smear the character when the camera turned quickly.
        if (isSkinnedMeshHandle(body.mesh)) continue;
        body.previous = body.current;
    }
    if (physicsActive_) {
        const auto physicsStart = std::chrono::steady_clock::now();
        // Load solver: unsupported pieces fail over several frames, nearest first.
        int failedUnderLoad = 0;
        const float loadDt = std::clamp(dt, 0.0f, 0.05f);
        for (size_t pi = 0; pi < sandboxBodies_.size(); ++pi) {
            SandboxBody& pb = sandboxBodies_[pi];
            if (!pb.anchored || !pb.pendingCollapse) continue;
            pb.collapseDelay -= loadDt;
            if (pb.collapseDelay > 0.0f) continue;
            const uint64_t pid = pb.persistentId;
            const AssetID paid = pb.assetId;
            if (convertAnchoredBodyToDynamic(pi)) {
                ++failedUnderLoad;
                const AssetRecord* prec = assets_.findAsset(paid);
                std::printf("[load] piece id=%llu (%s) failed under load -> dynamic gravity=1\n",
                    static_cast<unsigned long long>(pid), prec ? prec->name.c_str() : "?");
            }
        }
        if (failedUnderLoad > 0) {
            if (!refreshSandboxRenderGeometry()) rebuildSandboxRenderGeometry();
            updateSandboxInstancesAndTlas();
        }
        const float fixed = settings_.physicsSubstepDt > 0.0f
            ? settings_.physicsSubstepDt : settings_.physicsFixedStep;
        {
            HITCH_SCOPE("physics.step");
            physics_.step(std::clamp(dt, 0.0f, 0.05f), fixed);
        }
        std::vector<SandboxPhysicsBodyState> states;
        physics_.getBodyStates(states);
        struct LandingImpact { glm::vec3 pos; glm::vec3 dir; AssetID assetId; float speed; };
        std::vector<LandingImpact> landingImpacts;
        for (SandboxBody& body : sandboxBodies_) {
            if (body.anchored || body.physicsIndex < 0 ||
                static_cast<size_t>(body.physicsIndex) >= states.size()) {
                if (body.anchored) {
                    body.awake = false;
                    body.sleeping = true;
                }
                continue;
            }
            const SandboxPhysicsBodyState& state = states[static_cast<size_t>(body.physicsIndex)];
            body.current = state.transform;
            body.linearVelocity = state.linearVelocity;
            body.angularVelocity = state.angularVelocity;
            body.awake = state.awake;
            body.sleeping = !state.awake;
            if (body.isRubble && !body.anchored) {
                const float prevVy = body.prevLinearVelY;
                const float curVy = body.linearVelocity.y;
                if (prevVy < -1.8f && curVy > prevVy + 0.8f) {
                    glm::vec3 d(body.linearVelocity.x, 0.1f, body.linearVelocity.z);
                    if (glm::dot(d, d) < 1e-4f) d = glm::vec3(0.0f, 1.0f, 0.0f);
                    landingImpacts.push_back({body.current[3], glm::normalize(d),
                        body.assetId, -prevVy});
                }
                body.prevLinearVelY = curVy;
            } else {
                body.prevLinearVelY = 0.0f;
            }
        }
        {
            HITCH_SCOPE("destruction.update");
            updateDestruction(std::clamp(dt, 0.0f, 0.05f));
        }
        // Resting debris settles, then merges into static diggable rubble.
        for (size_t bi = 0; bi < sandboxBodies_.size(); ++bi) {
            SandboxBody& body = sandboxBodies_[bi];
            if (!body.isRubble || body.anchored || body.physicsIndex < 0) continue;
            const float rubbleSpeed = glm::length(body.linearVelocity);
            if (body.sleeping || rubbleSpeed < 0.08f) {
                body.rubbleRestTime += std::clamp(dt, 0.0f, 0.05f);
                if (body.rubbleRestTime >= 3.0f) {
                    const AssetRecord* rec = assets_.findAsset(body.assetId);
                    const MeshAsset* mesh = (rec != nullptr) ? assets_.findMesh(rec->mesh) : nullptr;
                    const int removedPhys = body.physicsIndex;
                    if (physics_.removeDynamicBodyByIndex(static_cast<size_t>(removedPhys))) {
                        for (SandboxBody& other : sandboxBodies_) {
                            if (other.physicsIndex > removedPhys) --other.physicsIndex;
                        }
                        body.physicsIndex = -1;
                    }
                    body.anchored = true;
                    body.awake = false;
                    body.sleeping = true;
                    if (rec != nullptr && mesh != nullptr) {
                        std::string err;
                        physics_.registerStaticShape(mesh->handle, mesh->vertices.data(),
                            static_cast<uint32_t>(mesh->vertices.size()), mesh->indices.data(),
                            static_cast<uint32_t>(mesh->indices.size()));
                        body.staticIndex = physics_.addStaticBody(mesh->handle, body.current,
                            rec->meta.friction, rec->meta.restitution, err);
                        if (body.staticIndex < 0) {
                            std::fprintf(stderr, "[rubble] static merge failed: %s\n", err.c_str());
                        }
                    }
                    std::printf("[rubble] merged sleeping body %llu (%s) into static rubble\n",
                        static_cast<unsigned long long>(body.persistentId),
                        (rec != nullptr) ? rec->name.c_str() : "?");
                }
            } else {
                body.rubbleRestTime = 0.0f;
            }
        }
        if (!landingImpacts.empty()) {
            int spawnedChips = 0;
            for (const LandingImpact& imp : landingImpacts) {
                if (imp.speed < 1.8f) continue;
                const AssetRecord* irec = assets_.findAsset(imp.assetId);
                const BreakProfile& iprofile = breakProfileFor(classifyBreakMaterial(
                    (irec != nullptr) ? irec->name : std::string(),
                    (irec != nullptr) ? irec->meta.supportTag : std::string()));
                const int chipCount = std::max(1, iprofile.chipCount / 2);
                uint32_t chipMat = 4u;
                switch (iprofile.material) {
                    case BreakMaterial::TimberBeam:
                    case BreakMaterial::PlankDoor:
                    case BreakMaterial::Thatch: chipMat = 5u; break;
                    case BreakMaterial::SlateTile: chipMat = 6u; break;
                    case BreakMaterial::CobblePaving: chipMat = 7u; break;
                    default: break;
                }
                if (iprofile.material == BreakMaterial::Generic) {
                    spawnDebrisChips(imp.pos, imp.dir, chipCount, iprofile.chipScale * 0.8f);
                } else {
                    spawnFractureChips(imp.pos, imp.dir, chipCount, iprofile.chipScale * 0.8f, chipMat);
                }
                playImpactSoundAt(static_cast<int>(chipMat), 0.25f + 0.08f * imp.speed, imp.pos);
                spawnedChips += chipCount;
                std::printf("[fracture] landing impact speed=%.2f profile=%s chips=%d\n",
                    static_cast<double>(imp.speed), iprofile.name, chipCount);
            }
            if (spawnedChips > 0) {
                rebuildSandboxRenderGeometry();
                updateSandboxInstancesAndTlas();
            }
        }
        cpuPhysicsStepMs_ += std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - physicsStart).count();
        if (settings_.physicsBubble && nrdCameraValid_) {
            const glm::vec3 bubbleCam = glm::vec3(glm::inverse(nrdView_)[3]);
            physics_.updateActiveBubble(bubbleCam,
                std::clamp(settings_.physicsBubbleRadius, 10.0f, 500.0f));
        }
        if (frameCounter_ == 10u) {
            size_t anchoredCount = 0;
            size_t dynamicCount = 0;
            size_t anchoredMoved = 0;
            float maxDynamicMove = 0.0f;
            for (const SandboxBody& body : sandboxBodies_) {
                if (body.anchored) {
                    ++anchoredCount;
                    const glm::vec3 d = glm::vec3(body.current[3] - body.previous[3]);
                    if (glm::length(d) > 1e-3f) ++anchoredMoved;
                } else if (body.physicsIndex >= 0) {
                    ++dynamicCount;
                    const glm::vec3 d = glm::vec3(body.current[3] - body.previous[3]);
                    maxDynamicMove = std::max(maxDynamicMove, glm::length(d));
                }
            }
            std::printf("[sandbox] frame 10 body check: anchored=%zu dynamic=%zu "
                "anchoredMoved=%zu maxDynamicStep=%.4f m\n",
                anchoredCount, dynamicCount, anchoredMoved,
                static_cast<double>(maxDynamicMove));
        }
    }
    if (settings_.sandboxScriptedDemo && scriptedCarveDone_ && !scriptedManifestSaved_ &&
        frameCounter_ >= 61u && !settings_.sceneManifestSavePath.empty()) {
        if (saveSandboxManifest(settings_.sceneManifestSavePath)) {
            scriptedManifestSaved_ = true;
        }
    }
    const auto cpuNpcStart = std::chrono::steady_clock::now();
    {
        HITCH_SCOPE("npc");
        updateNpc(dt);
    }
    const auto cpuSkinStart = std::chrono::steady_clock::now();
    {
        HITCH_SCOPE("skinning");
        updateSkinnedBodies(dt);
    }
    const auto cpuTlasStart = std::chrono::steady_clock::now();
    commitSandboxFrame();
    const auto cpuWorldEnd = std::chrono::steady_clock::now();
    auto cpuMs = [](const auto& a, const auto& b) {
        return std::chrono::duration<double, std::milli>(b - a).count();
    };
    sumCpuWorldMs_ += cpuMs(cpuWorldStart, cpuWorldEnd);
    sumCpuNpcMs_ += cpuMs(cpuNpcStart, cpuSkinStart);
    sumCpuSkinMs_ += cpuMs(cpuSkinStart, cpuTlasStart);
    sumCpuTlasMs_ += cpuMs(cpuTlasStart, cpuWorldEnd);
    ++cpuProfileFrames_;
}

bool MeshletRenderer::captureSandboxManifest(SceneManifest& manifest) const {
    if (!sandboxActive_) return false;
    manifest = SceneManifest{};
    manifest.terrainSeed = sdfWorld_.terrainSeed();
    manifest.chunkGridSize = glm::ivec3(sdfWorld_.config().gridX, sdfWorld_.config().gridY,
        sdfWorld_.config().gridZ);
    manifest.chunkSize = sdfWorld_.config().chunkSize;
    manifest.voxelSize = sdfWorld_.config().voxelSize;
    manifest.terrainPreset = sdfWorld_.terrainPreset();
    manifest.heightmapPath = activeManifest_.heightmapPath;
    manifest.heightmapMinY = activeManifest_.heightmapMinY;
    manifest.heightmapMaxY = activeManifest_.heightmapMaxY;
    manifest.csgOps = sdfWorld_.csgOps();
    manifest.customAssets = customAssets_;
    manifest.customTextures = customTextures_;
    for (const RoadRuntime& r : roads_) manifest.roads.push_back(r.decl);
    manifest.dressing = pendingDressing_;
    for (size_t i = 0; i < people_.size(); ++i) {
        if (i >= personGone_.size() || !personGone_[i]) manifest.people.push_back(people_[i]);
    }
    manifest.materialOverrides = materialOverrides_;
    manifest.playerPose = playerPose_;
    manifest.instances.reserve(sandboxBodies_.size());
    for (const SandboxBody& body : sandboxBodies_) {
        if (body.runtimeActor) continue; // auto-spawned showcase actors respawn on rebuild
        if (body.fracturePreviewGhost) continue; // E13 on-screen chunk preview bodies are never saved
        if (body.foliageGenerated) continue; // E20 brush plants regenerate from their rules
        if (body.roadGenerated) continue; // roads are stored as paths, see manifest.roads
        ManifestInstance inst;
        inst.persistentId = body.persistentId;
        inst.assetId = body.missingAsset != kInvalidAssetId ? body.missingAsset
            : body.breakSource != kInvalidAssetId ? body.breakSource : body.assetId;
        inst.breakRecipe = body.breakRecipe;
        inst.transform = body.current;
        inst.linearVelocity = body.linearVelocity;
        inst.angularVelocity = body.angularVelocity;
        inst.awake = body.awake;
        inst.sleeping = body.sleeping || !body.awake;
        inst.anchored = body.anchored;
        inst.materialOverrideId = body.materialOverrideId;
        inst.fractureMaterial = body.fractureMaterial;
        inst.fractureDensity = body.fractureDensity;
        inst.fractureSeed = body.fractureSeed;
        inst.fractureLockBits = body.fractureLockBits;
        inst.fractureStrongHex.clear();
        for (uint8_t b : body.fractureStrong) inst.fractureStrongHex.push_back(b != 0 ? '1' : '0');
        inst.fractureDenseHex.clear();
        for (uint8_t b : body.fractureDense) inst.fractureDenseHex.push_back(b != 0 ? '1' : '0');
        inst.damage = body.damage;
        inst.health = body.health;
        inst.lightExtinguished = body.lightExtinguished;
        inst.customName = body.customName;
        inst.group = body.group;
        inst.prefabSourceId = body.prefabSourceId;
        inst.locked = body.locked;
        inst.lightType = body.lightType;
        inst.lightLumens = body.lightLumens;
        inst.lightKelvin = body.lightKelvin;
        inst.lightRadius = body.lightRadius;
        inst.lightConeDeg = body.lightConeDeg;
        inst.lightFlicker = body.lightFlicker;
        inst.lightCastShadow = body.lightCastShadow;
        inst.lightIesProfile = body.lightIesProfile;
        inst.decalOwnerPid = body.decalOwnerPid;
        // Localized destruction bond state: only non-default bonds are written,
        // keyed by the neighbour's stable persistent id under the lower endpoint.
        inst.destructBondsHex.clear();
        if (!destructDirty_ && body.destructEntity >= 0 &&
            body.destructEntity < static_cast<int>(destructGraphs_.size()) &&
            destructGraphDynamic_[static_cast<size_t>(body.destructEntity)] == 0) {
            const destruction::Graph& g = destructGraphs_[static_cast<size_t>(body.destructEntity)];
            const int ci = body.destructChunk;
            if (ci >= 0 && ci < static_cast<int>(g.chunks.size()) &&
                g.chunks[static_cast<size_t>(ci)].persistentId == body.persistentId) {
                for (const destruction::Bond& bond : g.bonds) {
                    int other = -1;
                    if (bond.a == ci) other = bond.b;
                    else if (bond.b == ci) other = bond.a;
                    else continue;
                    if (other < 0 || other >= static_cast<int>(g.chunks.size())) continue;
                    const uint64_t otherId = g.chunks[static_cast<size_t>(other)].persistentId;
                    if (otherId >= body.persistentId) continue; // lower endpoint owns the bond
                    unsigned pct = 255u;
                    if (bond.broken || bond.hp <= 0.0f) {
                        pct = 0u;
                    } else if (bond.maxHp > 0.0f) {
                        const int p = static_cast<int>(std::lround(
                            std::clamp(bond.hp / bond.maxHp, 0.0f, 1.0f) * 255.0f));
                        pct = static_cast<unsigned>(std::clamp(p, 1, 255));
                    }
                    if (pct == 255u) continue; // untouched bond omitted
                    char entry[64];
                    std::snprintf(entry, sizeof(entry), "%llx:%02x",
                        static_cast<unsigned long long>(otherId), pct);
                    if (!inst.destructBondsHex.empty()) inst.destructBondsHex.push_back(',');
                    inst.destructBondsHex += entry;
                }
            }
        }
        manifest.instances.push_back(inst);
    }
    manifest.hasEnvironment = true;
    manifest.skyPath = settings_.skyPath;
    manifest.shoreTexture = settings_.shoreTexture;
    manifest.sunElevation = settings_.weather.sunElevation;
    manifest.sunAzimuth = settings_.weather.sunAzimuth;
    manifest.wetness = settings_.weather.wetness;
    manifest.rainIntensity = settings_.weather.rainIntensity;
    manifest.puddleAmount = settings_.weather.puddleAmount;
    manifest.cloudCoverage = settings_.weather.cloudCoverage;
    manifest.cloudDensity = settings_.weather.cloudDensity;
    manifest.fogDensity = settings_.weather.fogDensity;
    manifest.physicalSky = settings_.physicalSky;
    manifest.fogStartDist = settings_.weather.fogStartDist;
    manifest.sunIntensity = settings_.sunIntensity;
    manifest.volumetricDensity = settings_.volumetricDensity;
    manifest.primaryGroundTexture = settings_.primaryGroundTexture;
    manifest.exposureKey = settings_.exposureKey;
    return true;
}

bool MeshletRenderer::consumeLoadedManifestEnvironment(RenderSettings& out) {
    if (!pendingEnvValid_) return false;
    pendingEnvValid_ = false;
    const SceneManifest& m = pendingEnvManifest_;
    out.shoreTexture = m.shoreTexture;
    out.horizonRing = true;
    if (!m.skyPath.empty()) out.skyPath = m.skyPath;
    out.sunElevation = m.sunElevation;
    out.sunAzimuth = m.sunAzimuth;
    out.weather.sunElevation = m.sunElevation;
    out.weather.sunAzimuth = m.sunAzimuth;
    out.weather.wetness = m.wetness;
    out.weather.rainIntensity = m.rainIntensity;
    out.weather.puddleAmount = m.puddleAmount;
    out.weather.cloudCoverage = m.cloudCoverage;
    out.weather.cloudDensity = m.cloudDensity;
    out.weather.fogDensity = m.fogDensity;
    out.physicalSky = m.physicalSky;
    out.weather.fogStartDist = m.fogStartDist;
    if (m.sunIntensity > 0.0f) out.sunIntensity = m.sunIntensity;
    if (m.volumetricDensity > 0.0f) out.volumetricDensity = m.volumetricDensity;
    if (!m.primaryGroundTexture.empty()) out.primaryGroundTexture = m.primaryGroundTexture;
    if (m.exposureKey > 0.0f) out.exposureKey = m.exposureKey;
    if (!m.physicalSky && !m.skyPath.empty()) {
        // A photographed place all round: its own sun, and no made-up hills in front of it.
        // When the picture is not installed the calculated sky takes over.
        std::error_code ec;
        SkyMeta sky;
        if (!std::filesystem::exists(m.skyPath, ec) &&
            !std::filesystem::exists(std::filesystem::path(m.skyPath).replace_extension(".vkasset"), ec)) {
            std::printf("[sky] %s is not installed, using the calculated sky\n", m.skyPath.c_str());
            out.physicalSky = true;
            out.skyPath = "assets/sky.hdr";
        } else {
            out.horizonRing = m.skyPath.find("puresky") != std::string::npos || m.skyPath.find("skies/") == std::string::npos;
            if (skyMetaForPath(m.skyPath, sky) && sky.valid) {
                out.sunElevation = out.weather.sunElevation = sky.sunElevation;
                out.sunAzimuth = out.weather.sunAzimuth = sky.sunAzimuth;
            }
        }
    }
    return true;
}

bool MeshletRenderer::saveSandboxManifest(const std::string& path) {
    SceneManifest manifest;
    if (!captureSandboxManifest(manifest)) return false;
    std::string error;
    if (!saveSceneManifest(path, manifest, error)) {
        std::fprintf(stderr, "[scene] manifest save failed: %s\n", error.c_str());
        return false;
    }
    std::printf("[scene] saved manifest %s: ops=%zu instances=%zu hash=%016llx\n",
        path.c_str(), manifest.csgOps.size(), manifest.instances.size(),
        static_cast<unsigned long long>(sceneManifestHash(manifest)));
    return true;
}

uint32_t MeshletRenderer::sandboxActiveChunkCount() const {
    uint32_t count = 0;
    for (const SandboxChunkRender& cr : sandboxChunks_) {
        if (cr.hasMesh) ++count;
    }
    return count;
}

void MeshletRenderer::destroySandboxResources() {
    physics_.shutdown();
    physicsActive_ = false;
    destroyViewmodelMesh();
    destroyNpcResources();
    destroySkinnedResources();
    if (accelManagerReady_) {
        accelManager_.shutdown();
        accelManagerReady_ = false;
    }
    if (vertexBuffer_ == sandboxVertexBuffer_) {
        vertexBuffer_ = VK_NULL_HANDLE;
    }
    if (allocator_ != VK_NULL_HANDLE && sandboxVertexBuffer_ != VK_NULL_HANDLE) {
        vmaDestroyBuffer(allocator_, sandboxVertexBuffer_, sandboxVertexAllocation_);
    }
    sandboxVertexBuffer_ = VK_NULL_HANDLE;
    sandboxVertexAllocation_ = VK_NULL_HANDLE;
    sandboxChunks_.clear();
    sandboxBodies_.clear();
    looseGroups_.clear();
    groundSpots_.clear();
    sandboxInstanceModels_.clear();
    sandboxPrevModels_.clear();
    sandboxActive_ = false;
}

static bool appendObjMesh(const std::string& path, const glm::mat4& xf, bool mirrorX,
                          std::vector<Vertex>& outVerts, std::vector<uint32_t>& outIndices,
                          float fingerCurlDeg) {
    std::ifstream in(path);
    if (!in) return false;
    const glm::mat3 nrmMat = glm::transpose(glm::inverse(glm::mat3(xf)));
    std::vector<glm::vec3> vp;
    std::vector<glm::vec3> vn;
    std::vector<glm::vec2> vt;
    std::string line;
    while (std::getline(in, line)) {
        if (line.size() < 2) continue;
        if (line[0] == 'v' && line[1] == ' ') {
            glm::vec3 p(0.0f);
            if (std::sscanf(line.c_str() + 2, "%f %f %f", &p.x, &p.y, &p.z) == 3) vp.push_back(p);
        } else if (line[0] == 'v' && line[1] == 't') {
            glm::vec2 t(0.0f);
            if (std::sscanf(line.c_str() + 2, "%f %f", &t.x, &t.y) == 2) vt.push_back(t);
        } else if (line[0] == 'v' && line[1] == 'n') {
            glm::vec3 n(0.0f);
            if (std::sscanf(line.c_str() + 3, "%f %f %f", &n.x, &n.y, &n.z) == 3) vn.push_back(n);
        } else if (line[0] == 'f' && line[1] == ' ') {
            std::vector<std::array<int, 3>> corners;
            size_t pos = 2;
            while (pos < line.size()) {
                while (pos < line.size() && line[pos] == ' ') ++pos;
                if (pos >= line.size()) break;
                size_t end = line.find(' ', pos);
                if (end == std::string::npos) end = line.size();
                const std::string tok = line.substr(pos, end - pos);
                pos = end;
                std::array<int, 3> idx{-1, -1, -1};
                int comp = 0;
                size_t s0 = 0;
                while (comp < 3) {
                    const size_t slash = tok.find('/', s0);
                    const std::string part = (slash == std::string::npos)
                        ? tok.substr(s0) : tok.substr(s0, slash - s0);
                    if (!part.empty()) idx[comp] = std::atoi(part.c_str()) - 1;
                    ++comp;
                    if (slash == std::string::npos) break;
                    s0 = slash + 1;
                }
                corners.push_back(idx);
            }
            for (size_t i = 1; i + 1 < corners.size(); ++i) {
                std::array<int, 3> tri = {corners[0][0], corners[i][0], corners[i + 1][0]};
                std::array<int, 3> triT = {corners[0][1], corners[i][1], corners[i + 1][1]};
                std::array<int, 3> triN = {corners[0][2], corners[i][2], corners[i + 1][2]};
                if (tri[0] < 0 || tri[1] < 0 || tri[2] < 0) continue;
                if (mirrorX) { std::swap(tri[1], tri[2]); std::swap(triT[1], triT[2]); std::swap(triN[1], triN[2]); }
                for (int k = 0; k < 3; ++k) {
                    if (tri[k] >= static_cast<int>(vp.size())) continue;
                    glm::vec3 p = vp[static_cast<size_t>(tri[k])];
                    glm::vec3 n = (triN[k] >= 0 && triN[k] < static_cast<int>(vn.size()))
                        ? vn[static_cast<size_t>(triN[k])]
                        : glm::vec3(0.0f, 1.0f, 0.0f);
                    if (fingerCurlDeg > 0.001f) {
                        // Static bare-hand OBJ is exported from an open rest pose:
                        // curl finger vertices around the handle (canonical palm
                        // frame: +X toward shoulder, +Z out of the palm).
                        const float pivotX = -0.022f;
                        const float t = std::clamp((pivotX - p.x) / 0.085f, 0.0f, 1.0f);
                        if (t > 0.0f) {
                            const float ang = glm::radians(fingerCurlDeg) * t * (0.72f + 0.28f * t);
                            const float c = std::cos(ang);
                            const float s = std::sin(ang);
                            const float dx = p.x - pivotX;
                            p.x = pivotX + dx * c + p.z * s;
                            p.z = -dx * s + p.z * c;
                            const float nx = n.x * c + n.z * s;
                            const float nz = -n.x * s + n.z * c;
                            n.x = nx;
                            n.z = nz;
                        }
                    }
                    const glm::vec4 wp = xf * glm::vec4(p, 1.0f);
                    glm::vec3 q(wp.x, wp.y, wp.z);
                    if (mirrorX) q.x = -q.x;
                    glm::vec3 nq = nrmMat * n;
                    if (mirrorX) nq.x = -nq.x;
                    if (glm::dot(nq, nq) > 1e-6f) nq = glm::normalize(nq);
                    else nq = glm::vec3(0.0f, 1.0f, 0.0f);
                    glm::vec2 uv = (triT[k] >= 0 && triT[k] < static_cast<int>(vt.size()))
                        ? vt[static_cast<size_t>(triT[k])] : glm::vec2(0.0f);
                    Vertex v{};
                    v.position[0] = q.x; v.position[1] = q.y; v.position[2] = q.z;
                    v.normal[0] = nq.x; v.normal[1] = nq.y; v.normal[2] = nq.z;
                    v.uv[0] = uv.x; v.uv[1] = uv.y;
                    outIndices.push_back(static_cast<uint32_t>(outVerts.size()));
                    outVerts.push_back(v);
                }
            }
        }
    }
    return !outVerts.empty();
}

void MeshletRenderer::setupViewmodelMesh() {
    destroyViewmodelMesh();
    if (!sandboxActive_) return;
    auto lower = [](std::string s) {
        for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s;
    };
    auto findMeshByToken = [&](const char* token) -> std::pair<const AssetRecord*, const MeshAsset*> {
        const std::string needle = lower(token);
        for (const auto& entry : sandboxPalette_) {
            if (lower(entry.first).find(needle) == std::string::npos) continue;
            const AssetRecord* rec = assets_.findAsset(entry.second);
            if (rec == nullptr) continue;
            const MeshAsset* mesh = assets_.findMesh(rec->mesh);
            if (mesh == nullptr || mesh->vertices.empty() || mesh->indices.empty()) continue;
            return {rec, mesh};
        }
        return {nullptr, nullptr};
    };
    const bool swordMode = playerSwordEquipped();
    const AssetRecord* pick = nullptr;
    const MeshAsset* pickMesh = nullptr;
    uint32_t toolMaterial = viewmodelArmMaterialIndex_;
    std::string toolKey = "pickaxe";
    if (swordMode) {
        pickMesh = assets_.findMesh(longswordMeshHandle_);
        pick = assets_.findAsset(longswordAssetId_);
        toolMaterial = 10u;
        toolKey = "sword";
    } else {
        std::vector<std::string> tokens;
        if (settings_.breakTool == "hands") {
            toolKey = "axe"; // both hands free
        } else if (settings_.breakTool == "bucket") {
            tokens = {"wooden_bucket", "bucket"};
            toolKey = "bucket";
        } else if (settings_.breakTool == "stick") {
            tokens = {"wood_stick"};
            toolKey = "axe";
        } else if (settings_.breakTool == "hoe") {
            tokens = {"garden_hoe", "spade", "shovel"};
            toolKey = "spade";
        } else if (settings_.toolMode == "terrain") {
            tokens = {"spade", "shovel", "picke", "pickaxe"};
            toolKey = "spade";
        } else if (settings_.breakTool == "sledgehammer") {
            tokens = {"cross_pein_hammer", "ornate_war_hammer", "hammer", "picke", "pickaxe"};
            toolKey = "hammer";
        } else if (settings_.breakTool == "demolish") {
            tokens = {"ornate_war_hammer", "cross_pein_hammer", "hammer", "picke", "pickaxe"};
            toolKey = "hammer";
        } else if (settings_.breakTool == "spade") {
            tokens = {"spade", "shovel", "picke", "pickaxe"};
            toolKey = "spade";
        } else if (settings_.breakTool == "axe") {
            tokens = {"wooden_axe", "axe", "picke", "pickaxe"};
            toolKey = "axe";
        } else {
            tokens = {"picke", "pickaxe"};
            toolKey = "pickaxe";
        }
        for (const std::string& token : tokens) {
            const auto found = findMeshByToken(token.c_str());
            if (found.second != nullptr) {
                pick = found.first;
                pickMesh = found.second;
                break;
            }
        }
        if (pickMesh != nullptr) {
            toolMaterial = pickMesh->materialIndex;
            const std::string picked = lower((pick != nullptr) ? pick->name : std::string());
            // If a special tool mesh is missing we fall back to the pickaxe;
            // report the pickaxe layout so hands and framing stay consistent.
            if (toolKey == "spade" && picked.find("spade") == std::string::npos &&
                picked.find("shovel") == std::string::npos) toolKey = "pickaxe";
            else if (toolKey == "axe" && picked.find("axe") == std::string::npos &&
                picked.find("stick") == std::string::npos) toolKey = "pickaxe";
            else if (toolKey == "hammer" && picked.find("hammer") == std::string::npos) toolKey = "pickaxe";
        }
    }
    float rightGripY = -0.187f;
    float leftGripY = 0.173f;
    bool twoHanded = true;
    if (toolKey == "spade") {
        // D-handle sits at mesh +Y (0.49..0.60), blade at -Y: the right hand
        // takes the D-grip, the left hand a hand-span of shaft lower.
        rightGripY = 0.520f;
        leftGripY = 0.060f;
        twoHanded = true;
    } else if (toolKey == "axe") {
        rightGripY = -0.123f;
        twoHanded = false;
    } else if (toolKey == "hammer") {
        rightGripY = -0.050f;
        twoHanded = false;
    } else if (toolKey == "bucket") { // hangs from its handle
        float top = 0.0f;
        for (const Vertex& v : pickMesh != nullptr ? pickMesh->vertices : std::vector<Vertex>{}) top = std::max(top, v.position[1]);
        rightGripY = top - 0.02f;
        twoHanded = false;
    } else if (toolKey == "sword") {
        // Longsword is held two-handed: right hand below the guard, left hand
        // near the pommel, both gauntlets visible on the leather grip.
        rightGripY = 0.146f;
        leftGripY = 0.076f;
        twoHanded = true;
    }
    viewmodelToolKey_ = toolKey;
    viewmodelToolBuilt_ = settings_.toolMode + "/" + settings_.breakTool +
        (swordMode ? "/sword" : "");
    std::vector<Vertex> vmVertices;
    std::vector<uint32_t> vmIndices;
    viewmodelParts_.clear();
    viewmodelToolMeshHandle_ = (pickMesh != nullptr) ? pickMesh->handle : kInvalidMeshHandle;
    viewmodelToolAssetId_ = (pick != nullptr) ? pick->id : kInvalidAssetId;
    if (pickMesh != nullptr) {
        vmVertices = pickMesh->vertices;
        vmIndices = pickMesh->indices;
        // Normalise every tool to one canonical local frame: right-hand grip at
        // the origin, +Y along the handle toward the head, native metre scale.
        for (Vertex& v : vmVertices) v.position[1] -= rightGripY;
        // The working end faces the swing, whichever way round the model was made.
        if (toolKey == "pickaxe" || toolKey == "axe" || toolKey == "hammer") {
            const ToolFace face = toolFaceOf(pickMesh->vertices, toolKey == "pickaxe");
            const int axis = face.axis == 0 ? 0 : 1;
            const int front = face.sign > 0.0f ? 1 : 0;
            // Turn that end to -Z, away from the player, and a little inward so its shape still shows.
            const float from = axis == 0 ? (front == 1 ? 90.0f : -90.0f) : (front == 1 ? 180.0f : 0.0f);
            // The framing of some tools carries a roll of its own; the end still points forward.
            const float turn = glm::radians(from - 16.0f - fph::toolSpec(toolKey).rollDeg);
            const float cs = std::cos(turn);
            const float sn = std::sin(turn);
            for (Vertex& v : vmVertices) {
                const float px = v.position[0], pz = v.position[2];
                v.position[0] = cs * px + sn * pz;
                v.position[2] = -sn * px + cs * pz;
                const float nx = v.normal[0], nz = v.normal[2];
                v.normal[0] = cs * nx + sn * nz;
                v.normal[2] = -sn * nx + cs * nz;
            }
        }
    }
    const uint32_t viewmodelToolIndexCount = static_cast<uint32_t>(vmIndices.size());
    if (viewmodelToolIndexCount > 0u) {
        if (swordMode && longswordGripIndexStart_ > 0u &&
            longswordGripIndexStart_ < viewmodelToolIndexCount) {
            // Steel blade/guard/pommel, then the leather-wrapped grip.
            viewmodelParts_.push_back({0u, longswordGripIndexStart_, toolMaterial});
            viewmodelParts_.push_back({longswordGripIndexStart_,
                viewmodelToolIndexCount - longswordGripIndexStart_,
                viewmodelSleeveMaterialIndex_});
        } else {
            viewmodelParts_.push_back({0u, viewmodelToolIndexCount, toolMaterial});
        }
    }
    const uint32_t pickIndexCount = viewmodelToolIndexCount;
    auto pushVertex = [&](const glm::vec3& p, const glm::vec3& n, const glm::vec2& uv) {
        Vertex v{};
        v.position[0] = p.x;
        v.position[1] = p.y;
        v.position[2] = p.z;
        v.normal[0] = n.x;
        v.normal[1] = n.y;
        v.normal[2] = n.z;
        v.uv[0] = uv.x;
        v.uv[1] = uv.y;
        vmVertices.push_back(v);
        return static_cast<uint32_t>(vmVertices.size() - 1u);
    };
    // Procedural gripping hands + forearm sleeves in the tool's local space so
    // first-person view always reads as held by visible arms (both hands).
    const uint32_t armIndexStart = static_cast<uint32_t>(vmIndices.size());
    const int segU = 14;
    const int segV = 9;
    const int sides = 12;
    const int rings = 6;
    auto addHandAndArm = [&](const glm::vec3& handCenter, const glm::vec3& handR,
                             const glm::vec3& armDelta) {
        const uint32_t sphereBase = static_cast<uint32_t>(vmVertices.size());
        for (int j = 0; j <= segV; ++j) {
            const float theta = 3.14159265f * static_cast<float>(j) / static_cast<float>(segV);
            const float st = std::sin(theta);
            const float ct = std::cos(theta);
            for (int i = 0; i <= segU; ++i) {
                const float phi = 6.2831853f * static_cast<float>(i) / static_cast<float>(segU);
                const glm::vec3 unit(st * std::cos(phi), ct, st * std::sin(phi));
                pushVertex(handCenter + unit * handR, glm::normalize(unit / handR),
                    glm::vec2(static_cast<float>(i) / static_cast<float>(segU),
                        static_cast<float>(j) / static_cast<float>(segV)));
            }
        }
        for (int j = 0; j < segV; ++j) {
            for (int i = 0; i < segU; ++i) {
                const uint32_t a = sphereBase + static_cast<uint32_t>(j * (segU + 1) + i);
                const uint32_t b = a + 1u;
                const uint32_t c = a + static_cast<uint32_t>(segU + 1);
                const uint32_t d = c + 1u;
                vmIndices.push_back(a); vmIndices.push_back(b); vmIndices.push_back(c);
                vmIndices.push_back(b); vmIndices.push_back(d); vmIndices.push_back(c);
            }
        }
        const glm::vec3 armStart = handCenter + glm::vec3(0.02f, -0.03f, 0.0f);
        const glm::vec3 armEnd = handCenter + armDelta;
        const glm::vec3 armDir = glm::normalize(armEnd - armStart);
        glm::vec3 armRight = glm::cross(armDir, glm::vec3(0.0f, 0.0f, 1.0f));
        if (glm::dot(armRight, armRight) < 1e-5f) armRight = glm::vec3(1.0f, 0.0f, 0.0f);
        armRight = glm::normalize(armRight);
        const glm::vec3 armUp2 = glm::normalize(glm::cross(armDir, armRight));
        const uint32_t tubeBase = static_cast<uint32_t>(vmVertices.size());
        for (int r = 0; r <= rings; ++r) {
            const float t = static_cast<float>(r) / static_cast<float>(rings);
            const glm::vec3 c = glm::mix(armStart, armEnd, t);
            const float rad = 0.12f + 0.06f * t;
            for (int s = 0; s <= sides; ++s) {
                const float a = 6.2831853f * static_cast<float>(s) / static_cast<float>(sides);
                const glm::vec3 nrm = armRight * std::cos(a) + armUp2 * std::sin(a);
                pushVertex(c + nrm * rad, nrm,
                    glm::vec2(static_cast<float>(s) / static_cast<float>(sides), t));
            }
        }
        for (int r = 0; r < rings; ++r) {
            for (int s = 0; s < sides; ++s) {
                const uint32_t a = tubeBase + static_cast<uint32_t>(r * (sides + 1) + s);
                const uint32_t b = a + 1u;
                const uint32_t c = a + static_cast<uint32_t>(sides + 1);
                const uint32_t d = c + 1u;
                vmIndices.push_back(a); vmIndices.push_back(b); vmIndices.push_back(c);
                vmIndices.push_back(b); vmIndices.push_back(d); vmIndices.push_back(c);
            }
        }
    };
    // The first-person hand set comes from the game profile: bare hands (the
    // malehand arms) by default, or "Knight gloves 1" (cgtrader gauntlets plus
    // the knight tunic sleeves) when armor is equipped.
    const float leftOffset = leftGripY - rightGripY;
    const glm::vec3 armDirR = glm::normalize(viewmodelArmDirR_);
    const glm::vec3 armDirL = glm::normalize(viewmodelArmDirL_);
    auto armXf = [](const glm::vec3& origin, const glm::vec3& dir) {
        const glm::vec3 x = glm::normalize(dir);
        glm::vec3 y = glm::vec3(0.0f, 1.0f, 0.0f) - x * x.y;
        if (glm::dot(y, y) < 1e-5f) y = glm::vec3(0.0f, 0.0f, 1.0f) - x * x.z;
        y = glm::normalize(y);
        const glm::vec3 z = glm::cross(x, y);
        glm::mat4 m(1.0f);
        m[0] = glm::vec4(x, 0.0f);
        m[1] = glm::vec4(y, 0.0f);
        m[2] = glm::vec4(z, 0.0f);
        m[3] = glm::vec4(origin, 1.0f);
        return m;
    };
    // Cloth-sleeve fallback (used only when the game asset OBJs are missing).
    auto addSleeve = [&](const glm::vec3& from, const glm::vec3& to, float r0, float r1) {
        const glm::vec3 d = glm::normalize(to - from);
        glm::vec3 right = glm::cross(d, glm::vec3(0.0f, 0.0f, 1.0f));
        if (glm::dot(right, right) < 1e-5f) right = glm::vec3(1.0f, 0.0f, 0.0f);
        right = glm::normalize(right);
        const glm::vec3 up = glm::normalize(glm::cross(d, right));
        const int sides = 14;
        const int rings = 9;
        const uint32_t base = static_cast<uint32_t>(vmVertices.size());
        for (int r = 0; r <= rings; ++r) {
            const float t = static_cast<float>(r) / static_cast<float>(rings);
            const glm::vec3 c = glm::mix(from, to, t);
            const float fold = 1.0f + 0.055f * std::sin(t * 21.0f) * t;
            for (int s = 0; s <= sides; ++s) {
                const float a = 6.2831853f * static_cast<float>(s) / static_cast<float>(sides);
                const float rad = (r0 + (r1 - r0) * t) * fold *
                    (1.0f + 0.05f * std::sin(3.0f * a + t * 9.0f));
                const glm::vec3 n = right * std::cos(a) + up * std::sin(a);
                pushVertex(c + n * rad, n,
                    glm::vec2(static_cast<float>(s) / static_cast<float>(sides), t));
            }
        }
        for (int r = 0; r < rings; ++r) {
            for (int s = 0; s < sides; ++s) {
                const uint32_t a = base + static_cast<uint32_t>(r * (sides + 1) + s);
                const uint32_t b = a + 1u;
                const uint32_t c = a + static_cast<uint32_t>(sides + 1);
                const uint32_t d2 = c + 1u;
                vmIndices.push_back(a); vmIndices.push_back(b); vmIndices.push_back(c);
                vmIndices.push_back(b); vmIndices.push_back(d2); vmIndices.push_back(c);
            }
        }
    };
    viewmodelArms_.clear();
    viewmodelLeftIdle_ = !twoHanded;
    const fph::ToolSpec& leftSpec = fph::toolSpec(toolKey);
    if (setupPosableArms(true, twoHanded ? leftOffset : leftSpec.leftGripY - leftSpec.rightGripY,
            std::vector<Vertex>(vmVertices.begin(), vmVertices.end()), vmVertices, vmIndices)) {
        // Posable hands placed; parts were added per material.
    } else if (!playerArmorEquipped_) {
        // ---- Game: bare hands (malehand_low.fbx arms, skin material) ----
        // Canonical frame: palm centre at origin, +X toward the shoulder, +Z out
        // of the palm. Roll about the arm axis seats the palm against the handle.
        auto palmXf = [&](const glm::vec3& origin, const glm::vec3& dir, float rollDeg) {
            return armXf(origin, dir) *
                glm::rotate(glm::mat4(1.0f), glm::radians(rollDeg), glm::vec3(1.0f, 0.0f, 0.0f)) *
                glm::scale(glm::mat4(1.0f), glm::vec3(gameBareScale_));
        };
        const size_t bareBefore = vmVertices.size();
        bool bareLoaded = appendObjMesh(gameBareRightObj_,
            palmXf(glm::vec3(0.0f), armDirR, gameBareRollDeg_), false, vmVertices, vmIndices, 112.0f);
        if (twoHanded) {
            bareLoaded = appendObjMesh(gameBareLeftObj_,
                palmXf(glm::vec3(0.0f, leftOffset, 0.0f), armDirL, gameBareRollDeg_ * -1.0f), false,
                vmVertices, vmIndices, 112.0f) && bareLoaded;
        }
        if (bareLoaded) {
            const uint32_t bareCount = static_cast<uint32_t>(vmIndices.size()) - armIndexStart;
            if (bareCount > 0u) {
                viewmodelParts_.push_back({armIndexStart, bareCount, viewmodelSkinMaterialIndex_});
            }
            std::printf("[viewmodel] bare hands: %s %zu verts (skin material %u)\n",
                twoHanded ? "R+L" : "R", vmVertices.size() - bareBefore,
                viewmodelSkinMaterialIndex_);
        } else {
            addHandAndArm(glm::vec3(0.0f), glm::vec3(0.11f, 0.13f, 0.10f),
                glm::vec3(0.46f, -0.30f, 0.30f));
            if (twoHanded) {
                addHandAndArm(glm::vec3(0.0f, leftOffset, 0.0f), glm::vec3(0.10f, 0.12f, 0.10f),
                    glm::vec3(-0.46f, -0.30f, 0.30f));
            }
            const uint32_t fbCount = static_cast<uint32_t>(vmIndices.size()) - armIndexStart;
            if (fbCount > 0u) {
                viewmodelParts_.push_back({armIndexStart, fbCount, viewmodelSkinMaterialIndex_});
            }
        }
    } else {
        // ---- Game: "Knight gloves 1" (gauntlet mesh + knight tunic sleeves) ----
        // The gauntlet OBJ is a closed hand with its grip channel at
        // (0.0196, 0.0083, -0.0021) and the cuff at -X; place that channel on
        // the handle at each grip point (right hand yawed 180).
        const float handScale = 7.4f;
        const glm::vec3 handGripCenter(0.01964f, 0.00826f, -0.00206f);
        const glm::vec3 handCuffCenter(-0.00850f, 0.00874f, 0.00387f);
        auto handXf = [&](const glm::vec3& target, float yawDeg) {
            return glm::translate(glm::mat4(1.0f), target) *
                glm::rotate(glm::mat4(1.0f), glm::radians(yawDeg), glm::vec3(0.0f, 1.0f, 0.0f)) *
                glm::scale(glm::mat4(1.0f), glm::vec3(handScale)) *
                glm::translate(glm::mat4(1.0f), -handGripCenter);
        };
        const glm::mat4 xfR = handXf(glm::vec3(0.0f, 0.0f, 0.0f), 180.0f);
        const glm::mat4 xfL = handXf(glm::vec3(0.0f, leftOffset, 0.0f), 0.0f);
        const size_t handsBefore = vmVertices.size();
        bool handsLoaded = appendObjMesh(gameGloveObj_, xfR, false, vmVertices, vmIndices);
        if (twoHanded) {
            handsLoaded = appendObjMesh(gameGloveObj_, xfL, false, vmVertices, vmIndices) && handsLoaded;
        }
        if (!handsLoaded) {
            addHandAndArm(glm::vec3(0.0f), glm::vec3(0.11f, 0.13f, 0.10f),
                glm::vec3(0.46f, -0.30f, 0.30f));
            if (twoHanded) {
                addHandAndArm(glm::vec3(0.0f, leftOffset, 0.0f), glm::vec3(0.10f, 0.12f, 0.10f),
                    glm::vec3(-0.46f, -0.30f, 0.30f));
            }
        } else {
            std::printf("[viewmodel] hands %s: %s %zu verts (knight gloves, grip aligned)\n",
                gameGloveObj_.c_str(), twoHanded ? "R+L" : "R", vmVertices.size() - handsBefore);
        }
        const uint32_t handsIndexEnd = static_cast<uint32_t>(vmIndices.size());
        const uint32_t handsIndexCount = handsIndexEnd - armIndexStart;
        if (handsIndexCount > 0u) {
            viewmodelParts_.push_back({armIndexStart, handsIndexCount, viewmodelArmMaterialIndex_});
        }
        const glm::vec3 cuffR = glm::vec3(xfR * glm::vec4(handCuffCenter, 1.0f));
        const glm::vec3 cuffL = glm::vec3(xfL * glm::vec4(handCuffCenter, 1.0f));
        // Real modelled forearms: the knight tunic sleeves (wrist at origin, +X
        // toward the elbow, real UVs), tucked 6 cm into the gauntlet cuff.
        bool sleevesLoaded = appendObjMesh(gameSleeveRightObj_,
            armXf(cuffR - armDirR * 0.06f, armDirR), false, vmVertices, vmIndices);
        if (twoHanded) {
            sleevesLoaded = appendObjMesh(gameSleeveLeftObj_,
                armXf(cuffL - armDirL * 0.06f, armDirL), false, vmVertices, vmIndices) &&
                sleevesLoaded;
        }
        if (sleevesLoaded) {
            std::printf("[viewmodel] forearms: knight tunic sleeves (%s)\n",
                twoHanded ? "R+L" : "R");
        } else {
            addSleeve(cuffR - armDirR * 0.015f, cuffR + armDirR * 0.62f, 0.027f, 0.040f);
            if (twoHanded) {
                addSleeve(cuffL - armDirL * 0.015f, cuffL + armDirL * 0.62f, 0.027f, 0.040f);
            }
        }
        const uint32_t sleeveIndexCount = static_cast<uint32_t>(vmIndices.size()) - handsIndexEnd;
        if (sleeveIndexCount > 0u) {
            viewmodelParts_.push_back({handsIndexEnd, sleeveIndexCount, viewmodelSleeveMaterialIndex_});
        }
    }
    {
        // Host visible: posable arms are re-skinned into it every frame.
        VmaAllocationInfo info{};
        createEmptyBuffer(vmVertices.size() * sizeof(Vertex), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
            viewmodelVertexBuffer_, viewmodelVertexAllocation_, &info,
            VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT);
        viewmodelVertexMapped_ = info.pMappedData;
        writeMappedBuffer(viewmodelVertexBuffer_, viewmodelVertexAllocation_, viewmodelVertexMapped_,
            vmVertices.data(), vmVertices.size() * sizeof(Vertex));
    }
    uploadBuffer(vmIndices.data(), vmIndices.size() * sizeof(uint32_t),
        VK_BUFFER_USAGE_INDEX_BUFFER_BIT, viewmodelIndexBuffer_, viewmodelIndexAllocation_);
    viewmodelPickIndexCount_ = pickIndexCount;
    viewmodelArmIndexCount_ = static_cast<uint32_t>(vmIndices.size()) - pickIndexCount;
    viewmodelIndexCount_ = static_cast<uint32_t>(vmIndices.size());
    viewmodelMaterialIndex_ = (pickMesh != nullptr) ? pickMesh->materialIndex
        : viewmodelArmMaterialIndex_;
    viewmodelArmBuiltR_ = armDirR;
    viewmodelArmBuiltL_ = armDirL;
    viewmodelMeshReady_ = true;
    std::printf("[viewmodel] %s (%s) + hands/forearms: %zu verts, %u parts, %u tool tris, "
        "%u arm tris\n",
        (pick != nullptr) ? pick->name.c_str() : "unarmed", viewmodelToolBuilt_.c_str(),
        vmVertices.size(), static_cast<unsigned>(viewmodelParts_.size()),
        viewmodelPickIndexCount_ / 3u, viewmodelArmIndexCount_ / 3u);
}

void MeshletRenderer::setViewmodelHandSource(const std::string& source) {
    if (source == viewmodelHandSource_) return;
    viewmodelHandSource_ = source;
    if (sandboxActive_ && device_ != VK_NULL_HANDLE && viewmodelMeshReady_) setupViewmodelMesh();
}

bool MeshletRenderer::characterArm(bool right, handrig::ArmMesh& out, std::string& reason) const {
    if (playerSkinnedIndex_ < 0 || playerSkinnedIndex_ >= static_cast<int>(skinnedInstances_.size())) {
        reason = "no rigged player model";
        return false;
    }
    std::vector<const SkinnedModelEntry*> models;
    const auto modelOf = [&](const SkinnedInstance& inst) -> const SkinnedModelEntry* {
        if (inst.modelIndex < 0 || inst.modelIndex >= static_cast<int>(skinnedModels_.size())) return nullptr;
        return &skinnedModels_[static_cast<size_t>(inst.modelIndex)];
    };
    models.push_back(modelOf(skinnedInstances_[static_cast<size_t>(playerSkinnedIndex_)]));
    for (const SkinnedInstance& inst : skinnedInstances_) {
        const SkinnedModelEntry* part = inst.isPlayerPart && inst.partVisible ? modelOf(inst) : nullptr;
        if (part != nullptr && part->partMasterOk) models.push_back(part);
    }
    if (models.front() == nullptr || !models.front()->rig) {
        reason = "player model has no skeleton";
        return false;
    }
    const RiggedModel& master = *models.front()->rig;
    handrig::SkeletonSource skeleton;
    skeleton.jointNames = &master.jointNames;
    skeleton.parents = &master.parent;
    for (const glm::mat4& g : master.restGlobal) {
        skeleton.jointPositions.push_back(glm::vec3(g[3]) - master.centerOffset);
    }
    std::vector<handrig::SkinnedPart> parts;
    for (const SkinnedModelEntry* sm : models) {
        if (sm == nullptr || !sm->rig || sm->rig->influences.size() < sm->bindVertices.size()) continue;
        handrig::SkinnedPart part;
        part.vertices = &sm->bindVertices;
        part.indices = &sm->indices;
        part.triangleMaterials = &sm->triangleMaterials;
        part.materialIndex = sm->materialIndex;
        // Parts may list the shared joints in another order: match them by name.
        std::vector<uint16_t> toMaster(sm->rig->jointNames.size(), 0xFFFFu);
        for (size_t j = 0; j < toMaster.size(); ++j) {
            const int k = rigFindJoint(master, sm->rig->jointNames[j].c_str());
            if (k >= 0) toMaster[j] = static_cast<uint16_t>(k);
        }
        part.joints.resize(sm->bindVertices.size());
        part.weights.resize(sm->bindVertices.size());
        for (size_t v = 0; v < sm->bindVertices.size(); ++v) {
            const RigInfluence& inf = sm->rig->influences[v];
            for (size_t k = 0; k < 4; ++k) {
                part.joints[v][k] = inf.joint[k] < toMaster.size() ? toMaster[inf.joint[k]] : 0xFFFFu;
                part.weights[v][k] = inf.weight[k];
            }
        }
        parts.push_back(std::move(part));
    }
    return !parts.empty() && handrig::armFromSkeleton(skeleton, parts, right, out, reason);
}

// Builds hands that really close around the tool. Works with any open hand mesh and any
// character skeleton; returns false when neither yields a rig (closed gauntlets).
bool MeshletRenderer::setupPosableArms(bool twoHanded, float leftOffset,
                                       const std::vector<Vertex>& toolVerts,
                                       std::vector<Vertex>& verts, std::vector<uint32_t>& indices) {
    const int count = twoHanded ? 2 : 1;
    std::vector<handrig::ArmMesh> arms(static_cast<size_t>(count));
    std::string reason;
    bool ok = viewmodelHandSource_ == "character";
    for (int i = 0; i < count && ok; ++i) ok = characterArm(i == 0, arms[static_cast<size_t>(i)], reason);
    if (viewmodelHandSource_ == "character" && !ok) {
        std::printf("[viewmodel] character arms unavailable (%s); using the hand set\n", reason.c_str());
    }
    if (!ok) {
        // With armour on, the glove mesh of the set is used for both sides.
        const std::string paths[2] = {playerArmorEquipped_ ? gameGloveObj_ : gameBareRightObj_,
            playerArmorEquipped_ ? gameGloveObj_ : gameBareLeftObj_};
        ok = true;
        for (int i = 0; i < count && ok; ++i) {
            std::vector<Vertex> soup;
            std::vector<uint32_t> soupIndices;
            const bool mirror = i == 1 && paths[0] == paths[1];
            if (!appendObjMesh(paths[i], glm::scale(glm::mat4(1.0f), glm::vec3(gameBareScale_)), mirror,
                    soup, soupIndices)) return false;
            // The loader emits one vertex per corner; share them so posing stays cheap.
            handrig::ArmMesh& arm = arms[static_cast<size_t>(i)];
            std::unordered_map<std::string_view, uint32_t> seen;
            seen.reserve(soup.size());
            for (uint32_t index : soupIndices) {
                const std::string_view key(reinterpret_cast<const char*>(&soup[index]), sizeof(Vertex));
                const auto [it, fresh] = seen.emplace(key, static_cast<uint32_t>(arm.vertices.size()));
                if (fresh) arm.vertices.push_back(soup[index]);
                arm.indices.push_back(it->second);
            }
            arm.triangleMaterials.assign(arm.indices.size() / 3u,
                playerArmorEquipped_ ? viewmodelArmMaterialIndex_ : viewmodelSkinMaterialIndex_);
            arm.rig = handrig::rigFromMesh(arm.vertices, arm.indices, reason);
            ok = arm.rig.valid;
        }
        if (!ok) {
            std::printf("[viewmodel] hands stay rigid: %s\n", reason.c_str());
            return false;
        }
    }
    for (int i = 0; i < count; ++i) {
        handrig::ArmMesh& arm = arms[static_cast<size_t>(i)];
        const float gripY = i == 0 ? 0.0f : leftOffset;
        handrig::Handle handle;
        if (!handrig::measureHandle(toolVerts, gripY, handle)) {
            handle.center = glm::vec3(0.0f, gripY, 0.0f);
            handle.radius = 0.018f;
        }
        ViewmodelArm va;
        va.pose = handrig::solveGrip(arm.rig, arm.vertices, handle,
            i == 0 ? viewmodelArmDirR_ : viewmodelArmDirL_, 1.0f);
        va.firstVertex = verts.size();
        const uint32_t base = static_cast<uint32_t>(verts.size());
        handrig::skin(arm.rig, va.pose, arm.vertices, verts, va.firstVertex);
        // One draw per material run.
        for (size_t t = 0; t < arm.triangleMaterials.size();) {
            size_t e = t;
            const uint32_t first = static_cast<uint32_t>(indices.size());
            while (e < arm.triangleMaterials.size() && arm.triangleMaterials[e] == arm.triangleMaterials[t]) {
                for (size_t k = 0; k < 3; ++k) indices.push_back(base + arm.indices[e * 3u + k]);
                ++e;
            }
            // The first material of a character is its body.
            const bool body = arm.rig.source == "skeleton" && t == 0u;
            viewmodelParts_.push_back({first, static_cast<uint32_t>((e - t) * 3u), arm.triangleMaterials[t], body});
            t = e;
        }
        std::printf("[viewmodel] %s hand from %s: %zu verts, handle radius %.1f mm, finger gap %.1f mm, "
            "overlap %.1f mm\n", i == 0 ? "right" : "left", arm.rig.source.c_str(), arm.vertices.size(),
            static_cast<double>(handle.radius * 1000.0f), static_cast<double>(va.pose.worstGap * 1000.0f),
            static_cast<double>(va.pose.worstPenetration * 1000.0f));
        if (i == 1) { // the same hand, opened: for letting go of the handle
            handrig::Handle wide = handle;
            wide.radius = std::max(handle.radius, 0.040f);
            va.open = handrig::solveGrip(arm.rig, arm.vertices, wide, viewmodelArmDirL_, 1.0f);
        }
        va.rest = std::move(arm.vertices);
        va.rig = std::move(arm.rig);
        viewmodelArms_.push_back(std::move(va));
    }
    return true;
}

bool MeshletRenderer::poseViewmodelArms(const glm::vec3& foreRight, const glm::vec3& upperRight,
                                        const glm::vec3& foreLeft, const glm::vec3& upperLeft,
                                        float leftFree, const glm::mat4& leftFreeLocal) {
    if (viewmodelArms_.empty()) {
        // A hand set can still become posable on the next rebuild; remember the directions.
        return false;
    }
    if (!viewmodelMeshReady_ || viewmodelVertexMapped_ == nullptr) return true;
    for (size_t i = 0; i < viewmodelArms_.size(); ++i) {
        ViewmodelArm& arm = viewmodelArms_[i];
        const bool free = i == 1 && leftFree > 0.0f;
        handrig::Pose& pose = free && leftFree > 0.25f ? arm.open : arm.pose;
        handrig::aimArm(arm.rig, pose, i == 0 ? foreRight : foreLeft, i == 0 ? upperRight : upperLeft);
        handrig::skin(arm.rig, pose, arm.rest, viewmodelPosed_, 0u);
        if (free) {
            const glm::mat3 turn(leftFreeLocal);
            for (size_t k = 0; k < arm.rest.size(); ++k) {
                Vertex& v = viewmodelPosed_[k];
                const glm::vec3 p(leftFreeLocal * glm::vec4(v.position[0], v.position[1], v.position[2], 1.0f));
                const glm::vec3 n = glm::normalize(turn * glm::vec3(v.normal[0], v.normal[1], v.normal[2]));
                for (int c = 0; c < 3; ++c) {
                    v.position[c] = p[c];
                    v.normal[c] = n[c];
                }
            }
        }
        const size_t offset = arm.firstVertex * sizeof(Vertex);
        const size_t bytes = arm.rest.size() * sizeof(Vertex);
        std::memcpy(static_cast<char*>(viewmodelVertexMapped_) + offset, viewmodelPosed_.data(), bytes);
        checkVk(vmaFlushAllocation(allocator_, viewmodelVertexAllocation_, offset, bytes),
            "vmaFlushAllocation (viewmodel arms)");
    }
    return true;
}

void MeshletRenderer::setGameHandAssets(std::string bareRight, std::string bareLeft,
                                        float bareScale, std::string gloveMesh,
                                        std::string sleeveRight, std::string sleeveLeft) {
    const bool changed = bareRight != gameBareRightObj_ || bareLeft != gameBareLeftObj_ ||
        bareScale != gameBareScale_ || gloveMesh != gameGloveObj_ ||
        sleeveRight != gameSleeveRightObj_ || sleeveLeft != gameSleeveLeftObj_;
    gameBareRightObj_ = std::move(bareRight);
    gameBareLeftObj_ = std::move(bareLeft);
    gameBareScale_ = bareScale;
    gameGloveObj_ = std::move(gloveMesh);
    gameSleeveRightObj_ = std::move(sleeveRight);
    gameSleeveLeftObj_ = std::move(sleeveLeft);
    if (changed && sandboxActive_ && device_ != VK_NULL_HANDLE && viewmodelMeshReady_) {
        setupViewmodelMesh();
    }
}

void MeshletRenderer::setPlayerArmorEquipped(bool equipped) {
    if (playerArmorEquipped_ == equipped) return;
    playerArmorEquipped_ = equipped;
    if (sandboxActive_ && device_ != VK_NULL_HANDLE && viewmodelMeshReady_) {
        setupViewmodelMesh();
    }
}

void MeshletRenderer::setViewmodelArmDirs(const glm::vec3& localRight,
                                           const glm::vec3& localLeft) {
    const glm::vec3 r = glm::normalize(localRight);
    const glm::vec3 l = glm::normalize(localLeft);
    const bool changed = !viewmodelArmDirsValid_ ||
        glm::dot(r, viewmodelArmDirR_) < 0.999f || glm::dot(l, viewmodelArmDirL_) < 0.999f;
    if (!changed) return;
    viewmodelArmDirR_ = r;
    viewmodelArmDirL_ = l;
    viewmodelArmDirsValid_ = true;
    if (sandboxActive_ && device_ != VK_NULL_HANDLE &&
        (viewmodelMeshReady_ || viewmodelToolBuilt_ != "")) {
        setupViewmodelMesh();
    }
}

void MeshletRenderer::destroyViewmodelMesh() {
    // Equipping a different tool/sword mid-session rebuilds the viewmodel, so
    // the previous buffers can still be referenced by an in-flight frame.
    if (device_ != VK_NULL_HANDLE && allocator_ != VK_NULL_HANDLE) {
        dlssRuntime().deviceWaitIdle(device_);
    }
    if (allocator_ != VK_NULL_HANDLE) {
        if (viewmodelVertexBuffer_ != VK_NULL_HANDLE) {
            vmaDestroyBuffer(allocator_, viewmodelVertexBuffer_, viewmodelVertexAllocation_);
        }
        if (viewmodelIndexBuffer_ != VK_NULL_HANDLE) {
            vmaDestroyBuffer(allocator_, viewmodelIndexBuffer_, viewmodelIndexAllocation_);
        }
    }
    viewmodelVertexBuffer_ = VK_NULL_HANDLE;
    viewmodelVertexAllocation_ = VK_NULL_HANDLE;
    viewmodelVertexMapped_ = nullptr;
    viewmodelIndexBuffer_ = VK_NULL_HANDLE;
    viewmodelIndexAllocation_ = VK_NULL_HANDLE;
    viewmodelIndexCount_ = 0;
    viewmodelPickIndexCount_ = 0;
    viewmodelArmIndexCount_ = 0;
    viewmodelParts_.clear();
    viewmodelMeshReady_ = false;
}

void MeshletRenderer::destroyNpcResources() {
    if (allocator_ != VK_NULL_HANDLE && npcSkinStaging_ != VK_NULL_HANDLE) {
        vmaDestroyBuffer(allocator_, npcSkinStaging_, npcSkinStagingAlloc_);
    }
    npcSkinStaging_ = VK_NULL_HANDLE;
    npcSkinStagingAlloc_ = VK_NULL_HANDLE;
    npcSkinStagingMapped_ = nullptr;
    npcSkinnedVerts_.clear();
    npcSkinUploadPending_ = false;
    npcActive_ = false;
    npcPath_.clear();
    npcPathIndex_ = 0;
    npcNavCsgCount_ = 0;
    npcVertexCount_ = 0;
    npcVertexOffset_ = 0;
    npcSkinnedIndex_ = -1;
    navGrid_.markDirty();
}

bool MeshletRenderer::isSkinnedMeshHandle(MeshHandle handle) const {
    for (const SkinnedInstance& inst : skinnedInstances_) {
        if (inst.meshHandle == handle) return true;
    }
    return false;
}

int MeshletRenderer::riggedModelIndexForAsset(const std::string& assetName) const {
    for (size_t i = 0; i < skinnedModels_.size(); ++i) {
        if (skinnedModels_[i].name == assetName) return static_cast<int>(i);
    }
    return -1;
}

int MeshletRenderer::spawnSkinnedInstance(int modelIndex, bool isNpc) {
    if (modelIndex < 0 || modelIndex >= static_cast<int>(skinnedModels_.size())) return -1;
    const SkinnedModelEntry& sm = skinnedModels_[static_cast<size_t>(modelIndex)];
    if (!sm.rig || sm.bindVertices.empty() || sm.indices.empty()) return -1;
    char nameBuf[160];
    std::snprintf(nameBuf, sizeof(nameBuf), "%s#skin%zu", sm.name.c_str(), skinnedInstances_.size());
    const MeshHandle meshHandle = assets_.addMesh(nameBuf, sm.bindVertices, sm.indices,
        sm.materialIndex, "rigged:" + sm.name);
    MeshAsset* ma = assets_.findMeshMutable(meshHandle);
    if (ma != nullptr) {
        ma->boundsMin = sm.boundsMin;
        ma->boundsMax = sm.boundsMax;
        ma->triangleMaterials = sm.triangleMaterials;
    }
    SkinnedInstance inst;
    inst.modelIndex = modelIndex;
    inst.meshHandle = meshHandle;
    inst.isNpc = isNpc;
    inst.vertexCount = static_cast<uint32_t>(sm.bindVertices.size());
    inst.phaseOffset = static_cast<float>(skinnedInstances_.size()) * 1.37f;
    inst.behaviorTimer = 1.0f + 0.7f * static_cast<float>((skinnedInstances_.size() * 7u) % 5u);
    if (sm.proceduralHumanoid || sm.rig->proceduralHumanoid) {
        inst.activeClip = -1;
    } else {
        inst.activeClip = sm.rig->idleClip;
    }
    inst.previousClip = inst.activeClip;
    inst.clipBlend = 1.0f;
    VkBufferCreateInfo stagingInfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    stagingInfo.size = sm.bindVertices.size() * sizeof(Vertex);
    stagingInfo.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    VmaAllocationCreateInfo alloc{};
    alloc.usage = VMA_MEMORY_USAGE_AUTO;
    alloc.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
                  VMA_ALLOCATION_CREATE_MAPPED_BIT;
    VmaAllocationInfo info{};
    checkVk(vmaCreateBuffer(allocator_, &stagingInfo, &alloc, &inst.staging, &inst.stagingAlloc,
        &info), "vmaCreateBuffer (skinned staging)");
    inst.stagingMapped = info.pMappedData;
    std::memcpy(inst.stagingMapped, sm.bindVertices.data(), stagingInfo.size);
    checkVk(vmaFlushAllocation(allocator_, inst.stagingAlloc, 0, VK_WHOLE_SIZE),
        "vmaFlushAllocation (skinned staging)");
    inst.poseVerts = sm.bindVertices;
    inst.uploadPending = true;
    {
        if (prevSkinnedPositionsBuffer_ == VK_NULL_HANDLE) {
            VmaAllocationInfo prevPosInfo{};
            createEmptyBuffer(
                static_cast<VkDeviceSize>(kPrevSkinnedPositionCapacity) * sizeof(glm::vec4),
                VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                prevSkinnedPositionsBuffer_, prevSkinnedPositionsAllocation_, &prevPosInfo,
                VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
                    VMA_ALLOCATION_CREATE_MAPPED_BIT);
            prevSkinnedPositionsMapped_ = prevPosInfo.pMappedData;
            nextPrevSkinnedBase_ = 0;
        }
        if (prevSkinnedPositionsMapped_ != nullptr &&
            nextPrevSkinnedBase_ + inst.vertexCount <= kPrevSkinnedPositionCapacity) {
            inst.prevBase = nextPrevSkinnedBase_;
            inst.prevBaseValid = true;
            nextPrevSkinnedBase_ += inst.vertexCount;
            glm::vec4* dst = static_cast<glm::vec4*>(prevSkinnedPositionsMapped_) + inst.prevBase;
            const size_t count = std::min(sm.bindVertices.size(), static_cast<size_t>(inst.vertexCount));
            for (size_t k = 0; k < count; ++k) {
                dst[k] = glm::vec4(sm.bindVertices[k].position[0], sm.bindVertices[k].position[1],
                    sm.bindVertices[k].position[2], 0.0f);
            }
            checkVk(vmaFlushAllocation(allocator_, prevSkinnedPositionsAllocation_, 0, VK_WHOLE_SIZE),
                "vmaFlushAllocation (prev skinned positions)");
        }
    }
    skinnedInstances_.push_back(std::move(inst));
    if (accelManagerReady_) {
        std::string blasError;
        if (!accelManager_.createOrUpdateBlas(meshHandle, sm.bindVertices.data(),
                static_cast<uint32_t>(sm.bindVertices.size()), sm.indices.data(),
                static_cast<uint32_t>(sm.indices.size()), true, blasError, true)) {
            std::fprintf(stderr, "[rt] skinned BLAS build failed: %s\n", blasError.c_str());
        }
    }
    return static_cast<int>(skinnedInstances_.size() - 1);
}

void MeshletRenderer::destroySkinnedResources() {
    if (allocator_ != VK_NULL_HANDLE) {
        for (SkinnedInstance& inst : skinnedInstances_) {
            if (inst.staging != VK_NULL_HANDLE) {
                vmaDestroyBuffer(allocator_, inst.staging, inst.stagingAlloc);
                inst.staging = VK_NULL_HANDLE;
                inst.stagingAlloc = VK_NULL_HANDLE;
            }
        }
    }
    skinnedInstances_.clear();
    nextPrevSkinnedBase_ = 0;
    npcSkinnedIndex_ = -1;
    playerSkinnedIndex_ = -1;
}

int MeshletRenderer::rigClipIndexForKey(const SkinnedModelEntry& entry,
                                        const std::string& key) const {
    auto it = entry.clipKeys.find(key);
    return (it == entry.clipKeys.end()) ? -1 : it->second;
}

void MeshletRenderer::setSkinnedClip(SkinnedInstance& inst, const SkinnedModelEntry& entry,
                                     const std::string& key, bool loop) {
    int target = rigClipIndexForKey(entry, key);
    if (target < 0) target = rigClipIndexForKey(entry, "idle");
    if (target < 0 && entry.rig && !entry.rig->clips.empty()) target = 0;
    inst.loopCurrent = loop;
    if (target < 0) {
        inst.currentKey = key;
        return;
    }
    if (target == inst.activeClip && inst.currentKey == key) return;
    auto isLocoKey = [](const std::string& k) {
        return k == "walk" || k == "run" || k == "swordWalk" || k == "swordRun";
    };
    float nextClipTime = 0.0f;
    if (inst.activeClip >= 0 && entry.rig && isLocoKey(inst.currentKey) && isLocoKey(key)) {
        const float oldDur = (inst.activeClip < static_cast<int>(entry.rig->clips.size()))
            ? entry.rig->clips[static_cast<size_t>(inst.activeClip)].duration : 0.0f;
        const float newDur = (target < static_cast<int>(entry.rig->clips.size()))
            ? entry.rig->clips[static_cast<size_t>(target)].duration : 0.0f;
        if (oldDur > 0.05f && newDur > 0.05f) {
            const float phase = std::fmod(std::max(inst.clipTime, 0.0f), oldDur) / oldDur;
            nextClipTime = phase * newDur;
        }
    }
    inst.previousClip = inst.activeClip;
    inst.previousClipTime = inst.clipTime;
    inst.activeClip = target;
    inst.clipTime = nextClipTime;
    inst.clipBlend = 0.0f;
    inst.currentKey = key;
}

std::vector<MeshletRenderer::SkinnedAnimStep> MeshletRenderer::buildScenario(
    const SkinnedModelEntry& entry, const std::string& name) const {
    std::vector<SkinnedAnimStep> steps;
    auto add = [&](const char* key, float hold, bool loop, bool equip = false,
                   bool unequip = false) {
        if (entry.clipKeys.find(key) == entry.clipKeys.end()) return;
        SkinnedAnimStep st;
        st.key = key;
        st.hold = hold;
        st.loop = loop;
        st.equip = equip;
        st.unequip = unequip;
        steps.push_back(std::move(st));
    };
    if (name == "duel") {
        add("idle", 0.7f, true);
        add("equip", 0.0f, false, true, false);
        add("swordIdle", 0.9f, true);
        add("swordWalk", 1.5f, true);
        add("slash1", 0.0f, false);
        add("slash2", 0.0f, false);
        add("swordBlock", 1.0f, true);
        add("slash3", 0.0f, false);
        add("swordBlock", 0.7f, true);
        add("swordImpact", 0.0f, false);
        add("dodge", 0.9f, true);
        add("slash4", 0.0f, false);
        add("swordKick", 0.0f, false);
        add("swordBlockIdle", 0.9f, true);
        add("slash5", 0.0f, false);
        add("swordDeath", 1.4f, false);
        add("getup", 1.3f, false);
        add("swordIdle", 0.7f, true);
        add("unequip", 1.1f, false, false, true);
        add("idle", 0.7f, true);
    } else if (name == "brawl") {
        add("combatIntro", 0.0f, false);
        add("combatIdle", 0.9f, true);
        add("punch1", 0.0f, false);
        add("punch2", 0.0f, false);
        add("punch3", 0.0f, false);
        add("block", 0.7f, true);
        add("dodge", 0.9f, true);
        add("punch1", 0.0f, false);
        add("hit", 0.8f, false);
        add("shove", 1.1f, false);
        add("fall", 1.5f, false);
        add("roll", 1.2f, false);
        add("combatIdle", 0.9f, true);
        add("idle", 0.8f, true);
    } else if (name == "locomotion") {
        add("idle", 0.6f, true);
        add("walk", 2.0f, true);
        add("run", 2.0f, true);
        add("runStop", 0.8f, false);
        add("idle", 0.6f, true);
    } else if (name == "sit") {
        add("idle", 0.5f, true);
        add("dodge", 0.9f, false);
        add("crouchIdle", 3.0f, true);
        add("crouchStand", 1.1f, false);
        add("idle", 0.6f, true);
    } else if (name == "archer") {
        add("bowIdle", 1.0f, true);
        add("shootArrow", 0.0f, false);
        add("bowIdle", 0.6f, true);
        add("bowWalk", 1.6f, true);
        add("idle", 0.6f, true);
    } else if (name == "emote") {
        add("taunt", 1.3f, false);
        add("battlecry", 1.7f, false);
        add("pray", 1.8f, true);
        add("taunt", 1.1f, false);
        add("idle", 0.7f, true);
    } else if (name == "jump") {
        add("idle", 0.4f, true);
        add("jump", 0.0f, false);
        add("jumpForward", 0.0f, false);
        add("jumpDown", 0.0f, false);
        add("fall", 1.3f, false);
        add("getup", 1.2f, false);
        add("idle", 0.6f, true);
    }
    return steps;
}

bool MeshletRenderer::npcStartScenario(const std::string& name) {
    if (!sandboxActive_ || npcSkinnedIndex_ < 0 ||
        npcSkinnedIndex_ >= static_cast<int>(skinnedInstances_.size())) {
        std::printf("[anim] scenario '%s' needs a rigged character NPC\n", name.c_str());
        return false;
    }
    SkinnedInstance& inst = skinnedInstances_[static_cast<size_t>(npcSkinnedIndex_)];
    if (inst.modelIndex < 0 || inst.modelIndex >= static_cast<int>(skinnedModels_.size())) {
        return false;
    }
    const SkinnedModelEntry& entry = skinnedModels_[static_cast<size_t>(inst.modelIndex)];
    std::vector<SkinnedAnimStep> steps = buildScenario(entry, name);
    if (steps.empty()) {
        std::printf("[anim] scenario '%s' unknown or no matching clips on %s\n", name.c_str(),
            entry.name.c_str());
        return false;
    }
    inst.scenario = std::move(steps);
    inst.scenarioIndex = 0;
    inst.stepStarted = false;
    inst.stepTime = 0.0f;
    inst.scenarioActive = true;
    inst.scenarioName = name;
    std::printf("[anim] scenario '%s' started on %s (%zu steps)\n", name.c_str(),
        entry.name.c_str(), inst.scenario.size());
    return true;
}

bool MeshletRenderer::npcPlayClip(const std::string& key, bool loop) {
    if (!sandboxActive_ || npcSkinnedIndex_ < 0 ||
        npcSkinnedIndex_ >= static_cast<int>(skinnedInstances_.size())) {
        return false;
    }
    SkinnedInstance& inst = skinnedInstances_[static_cast<size_t>(npcSkinnedIndex_)];
    if (inst.modelIndex < 0 || inst.modelIndex >= static_cast<int>(skinnedModels_.size())) {
        return false;
    }
    const SkinnedModelEntry& entry = skinnedModels_[static_cast<size_t>(inst.modelIndex)];
    if (rigClipIndexForKey(entry, key) < 0) {
        std::printf("[anim] clip key '%s' not found on %s\n", key.c_str(), entry.name.c_str());
        return false;
    }
    inst.scenarioActive = false;
    inst.scenario.clear();
    inst.scenarioIndex = 0;
    inst.stepStarted = false;
    inst.stepTime = 0.0f;
    setSkinnedClip(inst, entry, key, loop);
    std::printf("[anim] clip '%s' (%s)\n", key.c_str(), loop ? "loop" : "one-shot");
    return true;
}

bool MeshletRenderer::npcSwordEquipped() const {
    if (npcSkinnedIndex_ < 0 || npcSkinnedIndex_ >= static_cast<int>(skinnedInstances_.size())) {
        return false;
    }
    return skinnedInstances_[static_cast<size_t>(npcSkinnedIndex_)].swordEquipped;
}

void MeshletRenderer::npcSetSword(bool equipped) {
    if (npcSkinnedIndex_ < 0 || npcSkinnedIndex_ >= static_cast<int>(skinnedInstances_.size())) {
        return;
    }
    skinnedInstances_[static_cast<size_t>(npcSkinnedIndex_)].swordEquipped = equipped;
}

float MeshletRenderer::playerModelHeight() const {
    if (playerSkinnedIndex_ < 0 || playerSkinnedIndex_ >= static_cast<int>(skinnedInstances_.size())) return 0.0f;
    const int model = skinnedInstances_[static_cast<size_t>(playerSkinnedIndex_)].modelIndex;
    if (model < 0 || model >= static_cast<int>(skinnedModels_.size())) return 0.0f;
    const SkinnedModelEntry& m = skinnedModels_[static_cast<size_t>(model)];
    return m.boundsMax.y - m.boundsMin.y;
}

int MeshletRenderer::playerActiveTool() const {
    if (settings_.toolMode == "terrain") return 1;
    if (settings_.toolMode != "pickaxe") return -1;
    const std::string& t = settings_.breakTool;
    if (t == "hands") return -1;
    if (t == "spade" || t == "hoe") return 1;
    if (t == "axe") return 2;
    if (t == "sledgehammer" || t == "demolish") return 3;
    if (t == "stick") return 4;
    if (t == "bucket") return 5;
    return 0;
}

void MeshletRenderer::setPlayerSwordEquipped(bool equipped) {
    if (playerSkinnedIndex_ < 0 ||
        playerSkinnedIndex_ >= static_cast<int>(skinnedInstances_.size())) {
        return;
    }
    const bool changed = skinnedInstances_[static_cast<size_t>(playerSkinnedIndex_)].swordEquipped != equipped;
    skinnedInstances_[static_cast<size_t>(playerSkinnedIndex_)].swordEquipped = equipped;
    if (changed && sandboxActive_ && device_ != VK_NULL_HANDLE) {
        setupViewmodelMesh();
    }
}

void MeshletRenderer::setPlayerShield(bool equipped, const glm::mat4* view) {
    playerShield_ = equipped;
    playerShieldInView_ = equipped && view != nullptr;
    if (!playerShieldInView_ || playerShieldBodyIndex_ < 0 ||
        playerShieldBodyIndex_ >= static_cast<int>(sandboxBodies_.size())) return;
    sandboxBodies_[static_cast<size_t>(playerShieldBodyIndex_)].current = *view;
}

bool MeshletRenderer::sandboxDigScoop(const glm::vec3& at, float radius, bool putBack) {
    CsgOp op;
    op.type = putBack ? CsgOpType::AddSphere : CsgOpType::CarveSphere;
    op.radius = radius;
    op.center = at + glm::vec3(0.0f, putBack ? -radius * 0.45f : radius * 0.4f, 0.0f);
    if (!applyCsgOpRecorded(op)) return false;
    spawnDustCloud(at, 0.4f, 6, 2u);
    return true;
}

void MeshletRenderer::sandboxTillSoil(const glm::vec3& at, float radius) {
    CsgOp op;
    op.type = CsgOpType::PaintLayer;
    op.center = at;
    op.radius = radius;
    op.layer = 3;
    op.strength = 1.6f;
    applyCsgOpRecorded(op);
    spawnDustCloud(at, 0.35f, 5, 2u);
}

float MeshletRenderer::sandboxAssetHeight(const std::string& name) const {
    AssetID id = kInvalidAssetId;
    const AssetRecord* rec = nullptr;
    const MeshAsset* mesh = nullptr;
    return resolvePaletteAsset(name, id, rec, mesh) ? mesh->boundsMax.y - mesh->boundsMin.y : 0.0f;
}

bool MeshletRenderer::sandboxNamedBodyNear(const glm::vec3& at, float radius, const std::string& part) const {
    for (const SandboxBody& b : sandboxBodies_) {
        if (glm::distance(glm::vec3(b.current[3]), at) > radius) continue;
        const AssetRecord* rec = assets_.findAsset(b.assetId);
        if (rec != nullptr && rec->name.find(part) != std::string::npos) return true;
    }
    return false;
}

bool MeshletRenderer::playerSwordEquipped() const {
    if (playerSkinnedIndex_ < 0 ||
        playerSkinnedIndex_ >= static_cast<int>(skinnedInstances_.size())) {
        return false;
    }
    return skinnedInstances_[static_cast<size_t>(playerSkinnedIndex_)].swordEquipped;
}

void MeshletRenderer::setPlayerPartsVisible(std::vector<std::string> itemIds) {
    playerPartsVisible_ = std::move(itemIds);
    const glm::mat4 partHidden = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, -1000.0f, 0.0f));
    const bool haveOwner = playerSkinnedIndex_ >= 0 &&
        playerSkinnedIndex_ < static_cast<int>(skinnedInstances_.size());
    const uint32_t ownerBody = haveOwner
        ? skinnedInstances_[static_cast<size_t>(playerSkinnedIndex_)].bodyIndex : 0u;
    int shown = 0;
    int total = 0;
    for (SkinnedInstance& inst : skinnedInstances_) {
        if (!inst.isPlayerPart) continue;
        ++total;
        if (inst.modelIndex < 0 || inst.modelIndex >= static_cast<int>(skinnedModels_.size())) continue;
        const SkinnedModelEntry& part = skinnedModels_[static_cast<size_t>(inst.modelIndex)];
        const bool want = std::find(playerPartsVisible_.begin(), playerPartsVisible_.end(),
            part.itemId) != playerPartsVisible_.end();
        inst.partVisible = want;
        if (inst.bodyIndex < sandboxBodies_.size()) {
            SandboxBody& pb = sandboxBodies_[inst.bodyIndex];
            pb.previous = pb.current;
            // Sync immediately so the per-frame 90 m cull never skips a part that
            // was just re-shown from its parked position.
            pb.current = (want && haveOwner && ownerBody < sandboxBodies_.size())
                ? sandboxBodies_[ownerBody].current : partHidden;
        }
        if (want) ++shown;
    }
    if (total > 0) {
        std::printf("[parts] player parts visible=%d/%d items=%zu\n", shown, total,
            playerPartsVisible_.size());
    }
}

bool MeshletRenderer::playerPartVisible(const std::string& itemId) const {
    return std::find(playerPartsVisible_.begin(), playerPartsVisible_.end(), itemId) !=
        playerPartsVisible_.end();
}

std::vector<std::string> MeshletRenderer::playerPartItems() const {
    std::vector<std::string> out;
    for (const SkinnedInstance& inst : skinnedInstances_) {
        if (!inst.isPlayerPart) continue;
        if (inst.modelIndex < 0 || inst.modelIndex >= static_cast<int>(skinnedModels_.size())) continue;
        out.push_back(skinnedModels_[static_cast<size_t>(inst.modelIndex)].itemId);
    }
    return out;
}

bool MeshletRenderer::playerHasParts() const {
    for (const SkinnedInstance& inst : skinnedInstances_) {
        if (inst.isPlayerPart) return true;
    }
    return false;
}

namespace {

// Interaction clips come from full Mixamo takes that include walking up to the
// prop and walking away again. Play only the active reach/push/pull window at
// a responsive speed so a stationary player does not march in place for six
// seconds. Fractions are of the clip's own duration so re-imports stay valid.
struct InteractionClipWindow {
    float startFrac = 0.0f;
    float endFrac = 1.0f;
    float actionSeconds = 0.0f;
};

bool interactionClipWindow(const std::string& key, InteractionClipWindow& out) {
    if (key == "openDoor") {        // Opening Door Inwards: pull the leaf toward the player
        out.startFrac = 0.56f;
        out.endFrac = 0.94f;
        out.actionSeconds = 1.35f;
        return true;
    }
    if (key == "openDoorOut") {     // Open Door Outwards: push the leaf away
        out.startFrac = 0.00f;
        out.endFrac = 0.34f;
        out.actionSeconds = 1.10f;
        return true;
    }
    if (key == "opening") {         // Generic reach/open: ground pickups
        out.startFrac = 0.25f;
        out.endFrac = 0.80f;
        out.actionSeconds = 1.40f;
        return true;
    }
    return false;
}

} // namespace

bool MeshletRenderer::playerPlayClip(const std::string& key, bool loop) {
    if (!sandboxActive_ || playerSkinnedIndex_ < 0 ||
        playerSkinnedIndex_ >= static_cast<int>(skinnedInstances_.size())) {
        return false;
    }
    SkinnedInstance& inst = skinnedInstances_[static_cast<size_t>(playerSkinnedIndex_)];
    if (inst.modelIndex < 0 || inst.modelIndex >= static_cast<int>(skinnedModels_.size())) {
        return false;
    }
    const SkinnedModelEntry& entry = skinnedModels_[static_cast<size_t>(inst.modelIndex)];
    const int clipIdx = rigClipIndexForKey(entry, key);
    if (clipIdx < 0) {
        return false;
    }
    inst.scenarioActive = false;
    inst.scenario.clear();
    setSkinnedClip(inst, entry, key, loop);
    if (!loop) {
        const float dur = (entry.rig && clipIdx < static_cast<int>(entry.rig->clips.size()))
            ? entry.rig->clips[clipIdx].duration : 0.6f;
        // The roll clip is a 2.37 s stand-to-roll; the dodge action lasts 0.5 s
        // and its clip window is remapped in updateSkinnedBodies, so hold the
        // override for the action length instead of the raw clip length.
        InteractionClipWindow iw;
        if (key == "roll") {
            playerActionTimer_ = 0.50f;
        } else if (interactionClipWindow(key, iw)) {
            inst.clipTime = dur * iw.startFrac;
            playerActionTimer_ = std::max(iw.actionSeconds, 0.35f);
        } else {
            playerActionTimer_ = std::max(dur, 0.35f);
        }
    }
    return true;
}

size_t MeshletRenderer::npcClipCount() const {
    if (npcSkinnedIndex_ < 0 || npcSkinnedIndex_ >= static_cast<int>(skinnedInstances_.size())) {
        return 0;
    }
    const SkinnedInstance& inst = skinnedInstances_[static_cast<size_t>(npcSkinnedIndex_)];
    if (inst.modelIndex < 0 || inst.modelIndex >= static_cast<int>(skinnedModels_.size())) {
        return 0;
    }
    const SkinnedModelEntry& entry = skinnedModels_[static_cast<size_t>(inst.modelIndex)];
    return entry.rig ? entry.rig->clips.size() : 0u;
}

void MeshletRenderer::setPlayerState(const glm::vec3& footPos, float yaw, float speed,
                                     bool grounded) {
    playerFootPos_ = footPos;
    playerYaw_ = yaw;
    playerSpeed_ = speed;
    playerGrounded_ = grounded;
    if (playerSkinnedIndex_ < 0 ||
        playerSkinnedIndex_ >= static_cast<int>(skinnedInstances_.size()) ||
        playerBodyIndex_ >= sandboxBodies_.size()) {
        return;
    }
    const SkinnedInstance& inst = skinnedInstances_[static_cast<size_t>(playerSkinnedIndex_)];
    if (inst.modelIndex < 0 || inst.modelIndex >= static_cast<int>(skinnedModels_.size())) {
        return;
    }
    const SkinnedModelEntry& sm = skinnedModels_[static_cast<size_t>(inst.modelIndex)];
    glm::vec3 p = footPos;
    p.y += 0.06f - sm.boundsMin.y;
    if (playerHidden_) {
        p.y -= 600.0f; // first-person: park avatar out of the camera
    }
    SandboxBody& body = sandboxBodies_[playerBodyIndex_];
    body.previous = body.current;
    // Mounted riders are scaled to a real-world ~1.75 m human against the
    // 1.57 m horse rather than the oversized bind-pose knight.
    const float bodyScale = playerMounted_ ? 0.92f : 1.0f;
    body.current = glm::translate(glm::mat4(1.0f), p) *
        glm::rotate(glm::mat4(1.0f), yaw, glm::vec3(0.0f, 1.0f, 0.0f)) *
        glm::scale(glm::mat4(1.0f), glm::vec3(bodyScale));
}

void MeshletRenderer::setHorseState(const glm::vec3& pos, float yaw, float speed, float pitch,
                                    bool airborne) {
    horsePos_ = pos;
    horseYaw_ = yaw;
    horseSpeed_ = speed;
    horseAirborne_ = airborne;
    if (horseBodyIndex_ >= sandboxBodies_.size()) {
        return;
    }
    SandboxBody& body = sandboxBodies_[horseBodyIndex_];
    body.previous = body.current;
    body.current = glm::translate(glm::mat4(1.0f), pos) *
        glm::rotate(glm::mat4(1.0f), yaw, glm::vec3(0.0f, 1.0f, 0.0f)) *
        glm::rotate(glm::mat4(1.0f), -pitch, glm::vec3(1.0f, 0.0f, 0.0f));
}

namespace {
float measureClipStanceSpeed(const RiggedModel& rig, int clipIndex) {
    if (clipIndex < 0 || clipIndex >= static_cast<int>(rig.clips.size())) return 0.0f;
    const int fl = rigFindJoint(rig, "foot_l");
    const int fr = rigFindJoint(rig, "foot_r");
    if (fl < 0 || fr < 0) return 0.0f;
    const float dur = rig.clips[static_cast<size_t>(clipIndex)].duration;
    if (dur < 0.10f) return 0.0f;
    const RigPoseWeights none{0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    const int n = 32;
    float backSum = 0.0f;
    int backCount = 0;
    float fwdSum = 0.0f;
    int fwdCount = 0;
    std::vector<glm::mat4> p0;
    std::vector<glm::mat4> p1;
    for (int i = 0; i < n; ++i) {
        const float t0 = dur * static_cast<float>(i) / static_cast<float>(n);
        const float t1 = dur * static_cast<float>(i + 1) / static_cast<float>(n);
        rigEvaluatePose(rig, clipIndex, t0, none, 0.0f, p0);
        rigEvaluatePose(rig, clipIndex, t1, none, 0.0f, p1);
        for (int joint : {fl, fr}) {
            const float vz = (traversal::rigJointModelPosition(rig, p1, joint).z -
                traversal::rigJointModelPosition(rig, p0, joint).z) / (t1 - t0);
            if (vz < -0.25f) {
                backSum += -vz;
                ++backCount;
            } else if (vz > 0.25f) {
                fwdSum += vz;
                ++fwdCount;
            }
        }
    }
    if (backCount >= fwdCount && backCount > 0) {
        return backSum / static_cast<float>(backCount);
    }
    return fwdCount > 0 ? fwdSum / static_cast<float>(fwdCount) : 0.0f;
}

// Player traversal clip timing, expressed as fractions of each clip's own duration so
// re-imported animations with a different length keep the same foot timing. The
// fallbacks are the crudesword jump (1.40 s) and stand_to_roll (2.17 s) clips.
constexpr float kJumpClipLandTailFraction = 0.84f;
constexpr float kJumpClipAirStartFraction = 0.56f;
constexpr float kJumpClipAirEndFraction = 0.84f;
constexpr float kRollClipGroundStartFraction = 0.38f;
constexpr float kRollClipGroundEndFraction = 0.94f;
constexpr float kFallbackJumpClipDuration = 1.40f;
constexpr float kFallbackRollClipDuration = 2.17f;

float jumpClipDuration(float clipDur) {
    return clipDur > 0.05f ? clipDur : kFallbackJumpClipDuration;
}

float rollClipDuration(float clipDur) {
    return clipDur > 0.05f ? clipDur : kFallbackRollClipDuration;
}

} // namespace

void MeshletRenderer::updateSkinnedBodies(float dt) {
    if (skinnedInstances_.empty()) return;
    uint64_t frameSkinnedVerts = 0u;
    uint64_t frameSkinnedInstances = 0u;
    const float clampedDt = std::clamp(dt, 0.0f, 0.1f);
    if (playerActionTimer_ > 0.0f) {
        playerActionTimer_ = std::max(0.0f, playerActionTimer_ - clampedDt);
    }
    const bool playerJustJumped = !playerGrounded_ && playerGroundedPrev_;
    const bool playerJustLanded = playerGrounded_ && !playerGroundedPrev_;
    if (playerJustJumped) {
        playerAirTime_ = 0.0f;
        std::printf("[player] jump takeoff (speed %.2f)\n", static_cast<double>(playerSpeed_));
    }
    if (playerJustLanded) {
        std::printf("[player] landed (air %.2fs, speed %.2f)\n",
            static_cast<double>(playerAirTime_), static_cast<double>(playerSpeed_));
        playerAirTime_ = 0.0f;
    } else if (!playerGrounded_) {
        playerAirTime_ += clampedDt;
    }
    playerGroundedPrev_ = playerGrounded_;
    const bool haveCam = nrdCameraValid_;
    const glm::vec3 camPos = haveCam ? glm::vec3(glm::inverse(nrdView_)[3]) : glm::vec3(0.0f);
    for (size_t si = 0; si < skinnedInstances_.size();) {
        const auto skT0 = std::chrono::steady_clock::now();
        auto skT1 = skT0;
        auto skT2 = skT0;
        SkinnedInstance& inst = skinnedInstances_[si];
        if (inst.isNpc) {
            inst.bodyIndex = npcBodyIndex_;
        }
        bool bodyOk = inst.bodyIndex < sandboxBodies_.size() &&
            sandboxBodies_[inst.bodyIndex].mesh == inst.meshHandle;
        if (!bodyOk && !inst.isNpc) {
            for (size_t bi = 0; bi < sandboxBodies_.size(); ++bi) {
                if (sandboxBodies_[bi].mesh == inst.meshHandle) {
                    inst.bodyIndex = static_cast<uint32_t>(bi);
                    bodyOk = true;
                    break;
                }
            }
        }
        if (!bodyOk || inst.modelIndex < 0 ||
            inst.modelIndex >= static_cast<int>(skinnedModels_.size())) {
            if (allocator_ != VK_NULL_HANDLE && inst.staging != VK_NULL_HANDLE) {
                vmaDestroyBuffer(allocator_, inst.staging, inst.stagingAlloc);
            }
            skinnedInstances_.erase(skinnedInstances_.begin() + static_cast<std::ptrdiff_t>(si));
            if (npcSkinnedIndex_ > static_cast<int>(si)) --npcSkinnedIndex_;
            else if (npcSkinnedIndex_ == static_cast<int>(si)) npcSkinnedIndex_ = -1;
            if (playerSkinnedIndex_ > static_cast<int>(si)) --playerSkinnedIndex_;
            else if (playerSkinnedIndex_ == static_cast<int>(si)) playerSkinnedIndex_ = -1;
            continue;
        }
        const SkinnedModelEntry& sm = skinnedModels_[static_cast<size_t>(inst.modelIndex)];
        const RiggedModel& rig = *sm.rig;
        const glm::vec3 bodyPos(sandboxBodies_[inst.bodyIndex].current[3]);
        if (haveCam && glm::distance(bodyPos, camPos) > 90.0f) {
            ++si;
            continue;
        }
        if (inst.actor >= 0 && inst.actor < static_cast<int>(actors_.size())) {
            // The body goes where the person is every frame; the pose of somebody far off, or
            // of the dead, changes less often.
            const ActorDraw& a = actors_[static_cast<size_t>(inst.actor)];
            SandboxBody& b = sandboxBodies_[inst.bodyIndex];
            b.previous = b.current;
            glm::mat4 xf = glm::translate(glm::mat4(1.0f), a.pos);
            if (a.fall > 0.0f && rigClipIndexForKey(sm, "swordDeath") < 0) {
                // No clip for it: over backwards from the feet, then flat on the ground.
                const float t = a.fall * a.fall * (3.0f - 2.0f * a.fall);
                const glm::vec3 way(std::sin(a.fallYaw), 0.0f, std::cos(a.fallYaw));
                xf = xf * glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.13f * t, 0.0f)) *
                    glm::rotate(glm::mat4(1.0f), 1.52f * t, glm::cross(glm::vec3(0.0f, 1.0f, 0.0f), way));
            }
            b.current = xf * glm::rotate(glm::mat4(1.0f), a.yaw, glm::vec3(0.0f, 1.0f, 0.0f)) *
                glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.02f - sm.boundsMin.y, 0.0f));
            inst.waited += clampedDt;
            const float away = haveCam ? glm::distance(bodyPos, camPos) : 0.0f;
            const float step = a.fall >= 1.0f ? 0.5f : away < 18.0f ? 0.0f : away < 34.0f ? 0.030f : away < 60.0f ? 0.065f : 0.13f;
            if (inst.waited < step && !inst.poseOut.empty()) {
                if (inst.lagged && inst.prevBaseValid && prevSkinnedPositionsMapped_ != nullptr) {
                    glm::vec4* dst = static_cast<glm::vec4*>(prevSkinnedPositionsMapped_) + inst.prevBase;
                    for (size_t k = 0; k < inst.poseVerts.size() && k < inst.vertexCount; ++k) {
                        dst[k] = glm::vec4(inst.poseVerts[k].position[0], inst.poseVerts[k].position[1],
                            inst.poseVerts[k].position[2], 0.0f);
                    }
                    checkVk(vmaFlushAllocation(allocator_, prevSkinnedPositionsAllocation_,
                        static_cast<VkDeviceSize>(inst.prevBase) * sizeof(glm::vec4),
                        static_cast<VkDeviceSize>(inst.vertexCount) * sizeof(glm::vec4)),
                        "vmaFlushAllocation (prev skinned positions, resting)");
                    inst.lagged = false;
                }
                ++si;
                continue;
            }
            inst.lagged = true;
        }
        const bool procedural = sm.proceduralHumanoid || rig.proceduralHumanoid;
        const bool horseInstance = horseSkinnedIndex_ >= 0 && static_cast<int>(si) == horseSkinnedIndex_;
        float animRate = 1.0f;
        if (horseInstance && horseSpeed_ > 0.15f) {
            // Hoof cadence follows ground speed. Nominal clip speeds: walk 1.6, run 7.0 m/s
            // (tune per horse asset; the skeleton has no foot_l/foot_r to measure from).
            animRate = horseSpeed_ > 4.0f ? std::clamp(horseSpeed_ / 7.0f, 0.65f, 1.5f)
                                          : std::clamp(horseSpeed_ / 1.6f, 0.5f, 1.8f);
        }
        inst.animTime += clampedDt * animRate;
        auto clipDurationOf = [&](int idx) -> float {
            return (idx >= 0 && idx < static_cast<int>(rig.clips.size()))
                ? rig.clips[idx].duration : 0.0f;
        };
        // What the body does on top of its walk or clip: crouching, reaching, rolling, swinging.
        motion::Placed held;
        const auto layBody = [&](bool clips) {
            if (!inst.isPlayer || playerMounted_ || playerClimbing_ || inst.bodyIndex >= sandboxBodies_.size()) return;
            motion::Body b = playerBody_;
            playerAirBlend_ += ((playerGrounded_ ? 0.0f : 1.0f) - playerAirBlend_) *
                (1.0f - std::exp(-clampedDt * 14.0f));
            b.phase = inst.walkPhase;
            b.air = playerAirBlend_;
            if (clips && inst.currentKey == "roll") b.roll = -1.0f; // the character has its own
            if (clips && (inst.currentKey == "jump" || inst.currentKey == "jumpForward")) b.air = 0.0f;
            b.shield = playerShield_ && !playerShieldInView_;
            if (inst.swordEquipped) {
                // Characters with sword clips fight with those.
                if (!clips || !sm.hasAnimLibrary) {
                    b.held = motion::Held{};
                    b.held.hold = motion::Hold::Blade;
                    b.held.rightGrip = 0.146f;
                    b.held.leftGrip = 0.076f;
                } else {
                    b.held = motion::Held{};
                    b.shield = false;
                }
            } else {
                const int t = playerActiveTool();
                if (t >= 0 && playerToolBodyIndices_[t] >= 0) b.held = playerToolHeld_[t];
            }
            held = motion::pose(rig, inst.poseOut, sandboxBodies_[inst.bodyIndex].current, b);
        };
        const auto placeFeet = [&]() {
            // L8 foot placement: keep both feet on the ground/slope/stairs.
            if (inst.actor >= 0 || ((inst.isPlayer || inst.isNpc) && !playerClimbing_ && !playerMounted_ &&
                (inst.isPlayer ? playerGrounded_ && playerBody_.roll < 0.0f : true))) {
                const int footL = rigFindJoint(rig, "foot_l");
                const int footR = rigFindJoint(rig, "foot_r");
                const glm::mat4 footBodyXf = (inst.bodyIndex < sandboxBodies_.size())
                    ? sandboxBodies_[inst.bodyIndex].current
                    : glm::translate(glm::mat4(1.0f), npcPos_) *
                      glm::rotate(glm::mat4(1.0f), npcYaw_, glm::vec3(0.0f, 1.0f, 0.0f));
                if (footL >= 0 && footR >= 0) {
                    const glm::vec3 fL(footBodyXf * glm::vec4(
                        traversal::rigJointModelPosition(rig, inst.poseOut, footL), 1.0f));
                    const glm::vec3 fR(footBodyXf * glm::vec4(
                        traversal::rigJointModelPosition(rig, inst.poseOut, footR), 1.0f));
                    auto groundAt = [&](const glm::vec3& foot) -> float {
                        float g = sandboxTerrainHeightAt(foot.x, foot.z);
                        glm::vec3 hp(0.0f);
                        glm::vec3 hn(0.0f);
                        if (sandboxRaycast(foot + glm::vec3(0.0f, 0.55f, 0.0f),
                                glm::vec3(0.0f, -1.0f, 0.0f), 2.4f, hp, hn)) {
                            if (hp.y <= foot.y + 0.55f && hp.y > g) g = hp.y;
                        }
                        return g;
                    };
                    const float soleLift = 0.075f;
                    const float gL = groundAt(fL);
                    const float gR = groundAt(fR);
                    const bool nearL = (fL.y - soleLift - gL) <= 0.11f;
                    const bool nearR = (fR.y - soleLift - gR) <= 0.11f;
                    // Contact weight: full while planted, fading out as the foot lifts. A hard
                    // near/far switch pulled the swinging foot down by up to 11 cm in one frame.
                    auto contactWeight = [](float h) {
                        const float x = std::clamp((h - 0.03f) / (0.11f - 0.03f), 0.0f, 1.0f);
                        return 1.0f - x * x * (3.0f - 2.0f * x);
                    };
                    const float hL = fL.y - soleLift - gL;
                    const float hR = fR.y - soleLift - gR;
                    const float wL = contactWeight(hL);
                    const float wR = contactWeight(hR);
                    glm::vec3 deltaL(0.0f);
                    glm::vec3 deltaR(0.0f);
                    if (nearL || nearR) {
                        const traversal::FootPlacementResult fp =
                            traversal::computeFootPlacement(gL + wL * hL, gR + wR * hR,
                                gL, gR, 0.22f, 0.34f);
                        if (std::fabs(fp.rootDeltaY) > 1e-4f) {
                            for (glm::mat4& m : inst.poseOut) m[3].y += fp.rootDeltaY;
                        }
                        deltaL.y = fp.leftDeltaY;
                        deltaR.y = fp.rightDeltaY;
                    }
                    traversal::FootPlantLock& lockL = inst.footLockL;
                    traversal::FootPlantLock& lockR = inst.footLockR;
                    const glm::mat3 bodyRot(footBodyXf);
                    auto lockDelta = [&](traversal::FootPlantLock& lock, bool nearby, float weight,
                                         const glm::vec3& rawFoot, float g) -> glm::vec3 {
                        if (!nearby) {
                            lock.reset();
                            return glm::vec3(0.0f);
                        }
                        const traversal::FootPlantLock::Result lr =
                            lock.update(rawFoot, g, soleLift, 0.11f, 0.26f);
                        return glm::transpose(bodyRot) * (lr.delta * weight);
                    };
                    deltaL += lockDelta(lockL, nearL, wL, fL, gL);
                    deltaR += lockDelta(lockR, nearR, wR, fR, gR);
                    // Bend hip and knee instead of sliding the foot off the shin.
                    traversal::applyFootIk(rig, inst.poseOut, footL, deltaL);
                    traversal::applyFootIk(rig, inst.poseOut, footR, deltaR);
                }
            }
        };
        const auto carryGear = [&]() {
            if (inst.isNpc || inst.isPlayer) {
                const glm::mat4 bodyXf = (inst.bodyIndex < sandboxBodies_.size())
                    ? sandboxBodies_[inst.bodyIndex].current
                    : glm::translate(glm::mat4(1.0f), npcPos_) *
                      glm::rotate(glm::mat4(1.0f), npcYaw_, glm::vec3(0.0f, 1.0f, 0.0f));
                const glm::mat4 hidden = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, -1000.0f, 0.0f));
                const int weaponBody = inst.isPlayer ? playerWeaponBodyIndex_ : npcWeaponBodyIndex_;
                const int shieldBody = inst.isPlayer ? playerShieldBodyIndex_ : npcShieldBodyIndex_;
                RigSocket weaponSocket;
                RigSocket shieldSocket;
                RigSocket toolSocket;
                rigFindSocket(rig, "hand_r.weapon", weaponSocket);
                rigFindSocket(rig, "hand_l.shield", shieldSocket);
                rigFindSocket(rig, "hand_r.tool", toolSocket);
                if (weaponBody >= 0 &&
                    weaponBody < static_cast<int>(sandboxBodies_.size())) {
                    SandboxBody& wb = sandboxBodies_[static_cast<size_t>(weaponBody)];
                    if (inst.isPlayer && playerHidden_) {
                        wb.current = hidden; // the first-person view shows its own
                    } else if (inst.swordEquipped && inst.isPlayer && held.tool) {
                        wb.current = bodyXf * held.toolModel;
                    } else if (inst.swordEquipped && weaponSocket.valid()) {
                        // Sword origin is the pommel; put the grip (y = 0.125) in the palm.
                        wb.current = rigSocketWorld(rig, inst.poseOut, bodyXf, weaponSocket,
                            glm::vec3(0.0f, -0.125f, 0.0f));
                    } else {
                        wb.current = hidden;
                    }
                }
                if (shieldBody >= 0 &&
                    shieldBody < static_cast<int>(sandboxBodies_.size())) {
                    SandboxBody& sb = sandboxBodies_[static_cast<size_t>(shieldBody)];
                    if (inst.isPlayer && playerShieldInView_) {
                        // placed by the first-person view
                    } else if (playerShield_ && inst.isPlayer && held.shield) {
                        sb.current = bodyXf * held.shieldModel;
                    } else if (playerShield_ && shieldSocket.valid() && inst.isPlayer) {
                        sb.current = rigSocketWorld(rig, inst.poseOut, bodyXf, shieldSocket);
                    } else {
                        sb.current = hidden;
                    }
                }
                if (inst.isPlayer) {
                    const int activeTool = inst.swordEquipped ? -1 : playerActiveTool();
                    for (int ti = 0; ti < kPlayerTools; ++ti) {
                        const int tbi = playerToolBodyIndices_[ti];
                        if (tbi < 0 || tbi >= static_cast<int>(sandboxBodies_.size())) continue;
                        SandboxBody& tb = sandboxBodies_[static_cast<size_t>(tbi)];
                        tb.current = ti == activeTool && held.tool && !playerHidden_ ? bodyXf * held.toolModel
                            : ti == activeTool && toolSocket.valid() && !playerHidden_
                                ? rigSocketWorld(rig, inst.poseOut, bodyXf, toolSocket,
                                    glm::vec3(0.0f, -playerToolHeld_[ti].rightGrip, 0.0f))
                                : hidden;
                    }
                }
            }
        };
        if (inst.isPlayerPart) {
            // Attached character part: reuse the player avatar's skin matrices and
            // body transform (joints validated to match at attach time). Hidden
            // parts park underground like the sheathed sword.
            const int ownerIdx = playerSkinnedIndex_;
            if (ownerIdx >= 0 && ownerIdx < static_cast<int>(skinnedInstances_.size()) &&
                ownerIdx != static_cast<int>(si)) {
                const SkinnedInstance& owner = skinnedInstances_[static_cast<size_t>(ownerIdx)];
                inst.poseOut = owner.poseOut;
                if (inst.bodyIndex < sandboxBodies_.size() &&
                    owner.bodyIndex < sandboxBodies_.size()) {
                    SandboxBody& pb = sandboxBodies_[inst.bodyIndex];
                    pb.previous = pb.current;
                    pb.current = inst.partVisible
                        ? sandboxBodies_[owner.bodyIndex].current
                        : glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, -1000.0f, 0.0f));
                }
            }
        } else if (inst.actor >= 0 && inst.actor < static_cast<int>(actors_.size())) {
            const ActorDraw& a = actors_[static_cast<size_t>(inst.actor)];
            const float step = std::max(inst.waited, 1e-4f);
            inst.waited = 0.0f;
            RigPoseWeights w;
            const float run = std::clamp((a.speed - 2.0f) / 1.3f, 0.0f, 1.0f);
            const float walk = a.speed > 0.12f ? std::clamp(a.speed / 1.2f, 0.3f, 1.0f) * (1.0f - run) : 0.0f;
            w.run = run;
            w.walk = walk;
            w.idle = 1.0f - 0.65f * walk - 0.85f * run;
            w.talk = 0.0f;
            RigPoseWeights& pw = inst.procWeights;
            const float k = inst.procWeightsValid ? 1.0f - std::exp(-10.0f * step) : 1.0f;
            inst.procWeightsValid = true;
            pw.idle += (w.idle - pw.idle) * k;
            pw.walk += (w.walk - pw.walk) * k;
            pw.run += (w.run - pw.run) * k;
            pw.talk += (w.talk - pw.talk) * k;
            if (a.speed > 0.05f) {
                const float leg = std::max(0.35f, (sm.boundsMax.y - sm.boundsMin.y) * 0.45f);
                const float stride = std::max(0.45f, 4.0f * leg * std::sin(0.50f * pw.walk + 0.85f * pw.run));
                inst.walkPhase += step * 6.2831853f * a.speed / stride;
            }
            const glm::mat4 bodyXf = sandboxBodies_[inst.bodyIndex].current;
            const glm::mat4 hidden = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, -1000.0f, 0.0f));
            rigEvaluatePose(rig, -1, inst.animTime + inst.phaseOffset, pw, inst.walkPhase, inst.poseOut);
            glm::mat4 weapon = hidden;
            glm::mat4 shield = hidden;
            if (a.fall <= 0.0f) {
                motion::Body b = a.body;
                b.phase = inst.walkPhase;
                b.run = pw.run;
                b.shield = a.shield && inst.shieldBody >= 0;
                if (a.blade && inst.weaponBody >= 0) {
                    b.held.hold = motion::Hold::Blade;
                    b.held.rightGrip = 0.146f;
                    b.held.leftGrip = 0.076f;
                }
                const motion::Placed at = motion::pose(rig, inst.poseOut, bodyXf, b);
                if (at.tool) weapon = bodyXf * at.toolModel;
                if (at.shield) shield = bodyXf * at.shieldModel;
                placeFeet();
            } else {
                const int clip = rigClipIndexForKey(sm, "swordDeath");
                if (clip >= 0) { // the character's own way of dying
                    const RigPoseWeights none{0.0f, 0.0f, 0.0f, 0.0f};
                    const std::vector<glm::mat4> stood = inst.poseOut;
                    rigEvaluatePose(rig, clip, std::min(a.fall, 0.98f) * clipDurationOf(clip), none, 0.0f, inst.poseA);
                    rigBlendPoses(rig, stood, inst.poseA, std::min(1.0f, a.fall * 6.0f), inst.poseOut);
                }
                // What was in the hands lies beside it.
                const glm::vec3 side(std::cos(a.yaw), 0.0f, -std::sin(a.yaw));
                const auto lying = [&](const glm::vec3& at) {
                    return glm::translate(glm::mat4(1.0f), a.pos + at) * glm::rotate(glm::mat4(1.0f), a.yaw + 0.7f, glm::vec3(0.0f, 1.0f, 0.0f)) *
                        glm::rotate(glm::mat4(1.0f), 1.5f, glm::vec3(1.0f, 0.0f, 0.0f));
                };
                if (a.blade) weapon = lying(side * 0.75f + glm::vec3(0.0f, 0.05f, 0.0f));
                if (a.shield) shield = lying(side * -0.80f + glm::vec3(0.0f, 0.07f, 0.0f));
            }
            for (const auto& [body, xf] : {std::pair<int, glm::mat4>{inst.weaponBody, weapon}, {inst.shieldBody, shield}}) {
                if (body < 0 || body >= static_cast<int>(sandboxBodies_.size())) continue;
                SandboxBody& g = sandboxBodies_[static_cast<size_t>(body)];
                g.previous = g.current;
                g.current = xf;
            }
        } else if (procedural && sm.hasAnimLibrary) {
            inst.posePrev = inst.poseOut; // last displayed pose, source for cross-fades
            int poseSource = 0; // 0 clip, 1 procedural walk, 2 procedural idle, 3 climb, 4 ride
            if (inst.isPlayer && playerMounted_) {
                // Seated astride the horse: procedural ride pose (hips flexed and
                // abducted over the barrel, knees down the flanks) instead of a
                // standing clip that puts boots on the rump/neck. The gear
                // attachment below still runs so held tools follow hand_r.
                RigPoseWeights rideW;
                rideW.idle = 0.0f;
                rideW.walk = 0.0f;
                rideW.run = 0.0f;
                rideW.talk = 0.0f;
                rideW.climb = 0.0f;
                rideW.ride = 1.0f;
                inst.activeClip = -1;
                inst.previousClip = -1;
                rigEvaluatePose(rig, -1, 0.0f, rideW, 0.0f, inst.poseOut);
                inst.poseSource = 4;
                inst.poseSourceBlend = 1.0f;
            } else {
            const bool playerClimbPose = inst.isPlayer && playerClimbing_;
            if (playerClimbPose) {
                inst.scenarioActive = false;
                inst.scenario.clear();
                inst.activeClip = -1;
                inst.previousClip = -1;
            }
            // ---- Scenario step runner ----
            if (!playerClimbPose && inst.scenarioActive) {
                if (inst.scenarioIndex >= inst.scenario.size()) {
                    inst.scenarioActive = false;
                    inst.scenario.clear();
                    std::printf("[anim] scenario '%s' finished\n", inst.scenarioName.c_str());
                } else {
                    const SkinnedAnimStep& step = inst.scenario[inst.scenarioIndex];
                    if (!inst.stepStarted) {
                        inst.stepStarted = true;
                        inst.stepTime = 0.0f;
                        if (step.equip) inst.swordEquipped = true;
                        if (step.unequip) inst.swordEquipped = false;
                        setSkinnedClip(inst, sm, step.key, step.loop);
                        const int ci = rigClipIndexForKey(sm, step.key);
                        std::printf("[anim] step %zu/%zu %s%s%s (dur %.2fs)\n",
                            inst.scenarioIndex + 1, inst.scenario.size(), step.key.c_str(),
                            step.loop ? " [loop]" : "",
                            step.equip ? " [equip]" : (step.unequip ? " [unequip]" : ""),
                            static_cast<double>(clipDurationOf(ci)));
                    } else {
                        inst.stepTime += clampedDt;
                        float hold = step.hold;
                        if (hold <= 0.0f) {
                            hold = std::max(clipDurationOf(rigClipIndexForKey(sm, step.key)), 0.45f);
                        }
                        if (inst.stepTime >= hold) {
                            ++inst.scenarioIndex;
                            inst.stepStarted = false;
                            inst.stepTime = 0.0f;
                        }
                    }
                }
            }
            if (!playerClimbPose && !inst.scenarioActive) {
                // One-shot override finished -> return to default idle/locomotion.
                if (inst.activeClip >= 0 && sm.hasAnimLibrary) {
                    const float dur = clipDurationOf(inst.activeClip);
                    if (!inst.loopCurrent && dur > 0.05f && inst.clipTime >= dur + 0.05f) {
                        inst.currentKey.clear();
                    }
                }
                if (inst.isPlayer && playerJustLanded &&
                    (inst.currentKey == "jump" || inst.currentKey == "jumpForward")) {
                    // Land into the recovery tail of the jump clip instead of
                    // snapping from the mid-air pose straight to locomotion.
                    const float jumpDur = jumpClipDuration(clipDurationOf(inst.activeClip));
                    inst.clipTime = jumpDur * kJumpClipLandTailFraction;
                    inst.loopCurrent = false;
                    playerActionTimer_ = std::max(jumpDur * (1.0f - kJumpClipLandTailFraction),
                        0.12f);
                }
                std::string desired = inst.swordEquipped ? "swordIdle" : "idle";
                if (inst.isPlayer) {
                    if (playerActionTimer_ > 0.01f && !inst.currentKey.empty()) {
                        desired = inst.currentKey;
                    } else if (!playerGrounded_) {
                        // Airborne: forward_jump while moving, jump in place. The
                        // air window of the clip is driven by physics progress
                        // below; never auto-roll on a normal jump.
                        desired = (playerSpeed_ > 1.5f) ? "jumpForward" : "jump";
                    } else if (playerCrouching_ && playerBlocking_ && inst.swordEquipped && playerSpeed_ < 0.15f) {
                        desired = "swordCrouchBlock";
                    } else if (playerBlocking_ && inst.swordEquipped) {
                        desired = "swordBlockIdle";
                    } else {
                        const bool wasRun = inst.currentKey == "run" || inst.currentKey == "swordRun";
                        const float runThreshold = wasRun ? 2.15f : 3.0f;
                        if (playerSpeed_ > runThreshold) {
                            desired = inst.swordEquipped ? "swordRun" : "run";
                        } else if (playerSpeed_ > 0.15f) {
                            desired = inst.swordEquipped ? "swordWalk" : "walk";
                        } else if (inst.swordEquipped) {
                            desired = "swordIdle";
                        }
                    }
                } else if (inst.isNpc) {
                    const bool moving = npcPathIndex_ < npcPath_.size() && npcWalkBlend_ > 0.25f;
                    if (moving) {
                        const bool running = npcPathSpeed_ > 2.2f;
                        if (inst.swordEquipped) desired = running ? "swordRun" : "swordWalk";
                        else desired = running ? "run" : "walk";
                    }
                }
                if (desired != inst.currentKey) {
                    const bool desiredLoop = desired != "jump" && desired != "jumpForward" &&
                        desired != "jumpDown";
                    setSkinnedClip(inst, sm, desired, desiredLoop);
                    if (inst.isPlayer) {
                        std::printf("[player] anim -> %s (speed %.2f%s)\n", desired.c_str(),
                            static_cast<double>(playerSpeed_), playerCrouching_ ? ", sneak" : "");
                    }
                }
            }
            if (playerClimbPose) {
                inst.walkPhase += clampedDt * 5.2f;
                RigPoseWeights climbW;
                climbW.idle = 0.0f;
                climbW.walk = 0.0f;
                climbW.run = 0.0f;
                climbW.climb = 1.0f;
                rigEvaluatePose(rig, -1, inst.animTime, climbW, inst.walkPhase, inst.poseOut);
                poseSource = 3;
            } else {
                float clipDt = clampedDt;
                const float moveSpeed = inst.isPlayer ? playerSpeed_
                    : (inst.isNpc ? npcPathSpeed_ : 0.0f);
                if (inst.activeClip >= 0 && moveSpeed > 0.15f && !inst.currentKey.empty()) {
                    const bool running = inst.currentKey.find("run") != std::string::npos;
                    const bool walking = inst.currentKey.find("walk") != std::string::npos;
                    if (running || walking) {
                        auto it = sm.clipStanceSpeed.find(inst.activeClip);
                        if (it == sm.clipStanceSpeed.end()) {
                            const float measured = measureClipStanceSpeed(rig, inst.activeClip);
                            it = sm.clipStanceSpeed.emplace(inst.activeClip, measured).first;
                            std::printf("[anim] stance speed clip=%d key=%s = %.2f m/s\n",
                                inst.activeClip, inst.currentKey.c_str(),
                                static_cast<double>(measured));
                        }
                        const float stance = it->second;
                        if (stance > 0.25f) {
                            clipDt *= std::clamp(moveSpeed / stance,
                                running ? 0.70f : 0.60f, running ? 1.60f : 1.90f);
                        } else {
                            const float stride = running ? 2.45f : 1.55f;
                            clipDt *= traversal::clipPlaybackRate(moveSpeed,
                                clipDurationOf(inst.activeClip), stride, 0.55f, 2.2f);
                        }
                    }
                }
                inst.clipTime += clipDt;
                if (inst.isPlayer && inst.currentKey == "roll" && playerActionTimer_ > 0.01f) {
                    // Fit the stand_to_roll ground roll across the dodge duration so the
                    // body is tucked while the player travels and rises as the action ends.
                    const float rollDur = rollClipDuration(clipDurationOf(inst.activeClip));
                    const float prog = std::clamp(1.0f - playerActionTimer_ /
                        combat::kDodgeActionTime, 0.0f, 1.0f);
                    inst.clipTime = rollDur * (kRollClipGroundStartFraction +
                        prog * (kRollClipGroundEndFraction - kRollClipGroundStartFraction));
                }
                InteractionClipWindow iw;
                if (inst.isPlayer && playerActionTimer_ > 0.01f &&
                    interactionClipWindow(inst.currentKey, iw)) {
                    // Door / pickup one-shots play only their reach window across
                    // the action time (mirrors the roll/jump window remapping).
                    const float dur = clipDurationOf(inst.activeClip);
                    const float prog = std::clamp(1.0f - playerActionTimer_ /
                        std::max(iw.actionSeconds, 0.05f), 0.0f, 1.0f);
                    inst.clipTime = dur * (iw.startFrac + prog * (iw.endFrac - iw.startFrac));
                }
                if (inst.isPlayer && !playerGrounded_ && playerActionTimer_ <= 0.01f &&
                    (inst.currentKey == "jump" || inst.currentKey == "jumpForward")) {
                    // Map the clip's airborne window across the physics arc so takeoff,
                    // apex and descent line up.
                    const float jumpDur = jumpClipDuration(clipDurationOf(inst.activeClip));
                    const float jumpSpeed = std::max(settings_.jumpSpeed, 2.0f);
                    const float totalAir = std::max(2.0f * jumpSpeed / 9.81f, 0.45f);
                    const float prog = std::clamp(playerAirTime_ / totalAir, 0.0f, 1.0f);
                    inst.clipTime = jumpDur * (kJumpClipAirStartFraction +
                        prog * (kJumpClipAirEndFraction - kJumpClipAirStartFraction));
                }
                const RigPoseWeights none{0.0f, 0.0f, 0.0f, 0.0f};
                // Walking on procedural humanoids uses the procedural stride cycle
                // instead of the short-shuffling retargeted 'walking' clip: stride
                // length and cadence are derived from ground speed so the feet
                // plant naturally. Running and every other clip are untouched.
                // Only the player's own avatar depends on playerGrounded_: NPCs used to swap
                // gait whenever the player jumped.
                const bool procWalk = rig.proceduralHumanoid && inst.currentKey == "walk" &&
                    moveSpeed > 0.15f && (!inst.isPlayer || playerGrounded_);
                // Unarmed standing idle: the retargeted sword-and-shield idle clip
                // is a crouched bent-knee combat stance, which looked wrong on every
                // unarmed character. Use the procedural standing pose (arms relaxed
                // at the sides, straight legs, gentle breathing) for the 'idle' key;
                // armed characters keep the sword idle clip.
                const bool procIdle = rig.proceduralHumanoid && inst.currentKey == "idle" &&
                    !inst.swordEquipped && !inst.scenarioActive;
                poseSource = procWalk ? 1 : (procIdle ? 2 : 0);
                if (procWalk) {
                    const float spd = std::max(moveSpeed, 0.2f);
                    const float legLen = std::max(0.45f,
                        (sm.boundsMax.y - sm.boundsMin.y) * 0.45f);
                    RigPoseWeights pw;
                    const float walkW = std::clamp(spd / 1.75f, 0.30f, 1.0f);
                    pw.walk = walkW;
                    pw.idle = 1.0f - 0.65f * std::min(walkW, 1.0f);
                    const float stride = std::max(0.6f,
                        4.0f * legLen * std::sin(0.5f * walkW));
                    inst.walkPhase += clampedDt * 6.2831853f * spd / stride;
                    rigEvaluatePose(rig, -1, inst.animTime + inst.phaseOffset, pw,
                        inst.walkPhase, inst.poseOut);
                } else if (procIdle) {
                    RigPoseWeights iw;
                    iw.idle = 1.0f;
                    inst.walkPhase = 0.0f;
                    rigEvaluatePose(rig, -1, inst.animTime + inst.phaseOffset, iw, 0.0f,
                        inst.poseOut);
                } else if (inst.activeClip >= 0) {
                    rigEvaluatePose(rig, inst.activeClip, inst.clipTime, none, 0.0f, inst.poseA);
                    if (inst.clipBlend < 1.0f && inst.previousClip >= 0) {
                        inst.clipBlend = std::min(1.0f, inst.clipBlend + clampedDt * 5.5f);
                        inst.previousClipTime += clipDt;
                        rigEvaluatePose(rig, inst.previousClip, inst.previousClipTime, none, 0.0f,
                            inst.poseB);
                        rigBlendPoses(rig, inst.poseB, inst.poseA, inst.clipBlend, inst.poseOut);
                    } else {
                        inst.poseOut = inst.poseA;
                    }
                } else {
                    rigEvaluatePose(rig, -1, 0.0f, none, 0.0f, inst.poseOut);
                }
            }
            if (inst.poseSource != poseSource) {
                const bool havePrev = inst.poseSource >= 0 &&
                    inst.posePrev.size() == inst.poseOut.size() && !inst.posePrev.empty();
                inst.poseSource = poseSource;
                inst.poseSourceBlend = havePrev ? 0.0f : 1.0f;
                if (havePrev) inst.poseFrom = inst.posePrev;
            }
            if (inst.poseSourceBlend < 1.0f) {
                inst.poseSourceBlend = std::min(1.0f, inst.poseSourceBlend + clampedDt / 0.18f);
                const float k = inst.poseSourceBlend;
                rigBlendPoses(rig, inst.poseFrom, inst.poseOut, k * k * (3.0f - 2.0f * k),
                    inst.poseOut);
            }
            skT1 = std::chrono::steady_clock::now();
            layBody(true);
            placeFeet();
            } // end non-mounted pose branch
            skT2 = std::chrono::steady_clock::now();
            carryGear();
        } else if (procedural) {
            RigPoseWeights w;
            float phase = inst.walkPhase;
            if (inst.isNpc) {
                w.idle = 1.0f - 0.75f * npcWalkBlend_;
                if (npcPathSpeed_ > 2.2f) w.run = npcWalkBlend_;
                else w.walk = npcWalkBlend_;
                w.talk = npcSpeakTimer_ > 0.0f ? 1.0f : 0.0f;
            } else if (inst.isPlayer) {
                // Player-controlled procedural humanoid (no clip library, e.g. the
                // dwarf): drive the procedural walk/run cycle from ground speed
                // with stride-matched cadence instead of standing in idle.
                const float sp = playerSpeed_;
                const bool moving = sp > 0.15f && playerGrounded_;
                if (moving && sp > 2.15f) {
                    const float runBlend = std::clamp((sp - 2.15f) / 1.4f, 0.0f, 1.0f);
                    w.run = runBlend;
                    w.walk = 1.0f - runBlend;
                    w.idle = 1.0f - 0.85f * runBlend;
                } else if (moving) {
                    const float walkBlend = std::clamp(sp / 1.2f, 0.3f, 1.0f);
                    w.walk = walkBlend;
                    w.idle = 1.0f - 0.65f * walkBlend;
                } else {
                    w.idle = 1.0f;
                }
            } else {
                w.idle = 1.0f;
            }
            // Ease the weights so starting, stopping and walk<->run never snap.
            RigPoseWeights& pw = inst.procWeights;
            if (!inst.procWeightsValid) {
                pw = w;
                inst.procWeightsValid = true;
            } else {
                const float k = 1.0f - std::exp(-10.0f * clampedDt);
                pw.idle += (w.idle - pw.idle) * k;
                pw.walk += (w.walk - pw.walk) * k;
                pw.run += (w.run - pw.run) * k;
                pw.talk += (w.talk - pw.talk) * k;
            }
            // Cadence from ground speed and the stride this pose really makes: a swing of
            // +/-amp radians covers 4 * leg * sin(amp) per cycle. The leg swing in
            // rigEvaluatePose is 0.50 * walk + 0.85 * run.
            {
                const float speed = inst.isPlayer ? (playerGrounded_ ? playerSpeed_ : 0.0f)
                    : (inst.isNpc ? npcPathSpeed_ * npcWalkBlend_ : 0.0f);
                if (speed > 0.05f) {
                    const float legLen = std::max(0.35f,
                        (sm.boundsMax.y - sm.boundsMin.y) * 0.45f);
                    const float swing = 0.50f * pw.walk + 0.85f * pw.run;
                    const float stride = std::max(0.45f, 4.0f * legLen * std::sin(swing));
                    phase += clampedDt * 6.2831853f * speed / stride;
                }
            }
            inst.walkPhase = phase;
            if (inst.isPlayer && playerMounted_) {
                RigPoseWeights ride;
                ride.idle = ride.walk = ride.run = ride.talk = ride.climb = 0.0f;
                ride.ride = 1.0f;
                rigEvaluatePose(rig, -1, 0.0f, ride, 0.0f, inst.poseOut);
            } else if (inst.isPlayer && playerClimbing_) {
                inst.walkPhase += clampedDt * 5.2f;
                RigPoseWeights climb;
                climb.idle = climb.walk = climb.run = climb.talk = climb.ride = 0.0f;
                climb.climb = 1.0f;
                rigEvaluatePose(rig, -1, inst.animTime, climb, inst.walkPhase, inst.poseOut);
            } else {
                rigEvaluatePose(rig, -1, inst.animTime + inst.phaseOffset, pw, phase, inst.poseOut);
                layBody(false);
                placeFeet();
            }
            carryGear();
        } else {
            if (sm.animal) {
                const bool isHorse = horseSkinnedIndex_ >= 0 &&
                    static_cast<int>(si) == horseSkinnedIndex_;
                int horseDesired = -1;
                if (isHorse) {
                    if (horseSpeed_ > 4.0f && rig.runClip >= 0) horseDesired = rig.runClip;
                    else if (horseSpeed_ > 0.15f && rig.walkClip >= 0) horseDesired = rig.walkClip;
                    else if (rig.idleClip >= 0) horseDesired = rig.idleClip;
                }
                if (isHorse && horseDesired >= 0) {
                    if (horseDesired != inst.activeClip) {
                        inst.previousClip = inst.activeClip;
                        inst.previousClipTime = inst.animTime + inst.phaseOffset;
                        inst.activeClip = horseDesired;
                        inst.clipBlend = 0.0f;
                    }
                } else {
                    inst.behaviorTimer -= clampedDt;
                    if (inst.behaviorTimer <= 0.0f) {
                        inst.behaviorTimer = 2.8f + 2.4f * std::fabs(std::sin(
                            inst.animTime * 0.73f + static_cast<float>(si) * 1.9f));
                        int next = inst.activeClip;
                        if (rig.eatClip >= 0) {
                            next = (inst.activeClip == rig.eatClip) ? rig.idleClip : rig.eatClip;
                        }
                        if (next >= 0 && next != inst.activeClip) {
                            inst.previousClip = inst.activeClip;
                            inst.previousClipTime = inst.animTime + inst.phaseOffset;
                            inst.activeClip = next;
                            inst.clipBlend = 0.0f;
                        }
                    }
                }
            }
            const RigPoseWeights none{0.0f, 0.0f, 0.0f, 0.0f};
            if (inst.activeClip >= 0) {
                rigEvaluatePose(rig, inst.activeClip, inst.animTime + inst.phaseOffset, none, 0.0f,
                    inst.poseA);
                if (inst.clipBlend < 1.0f) {
                    inst.clipBlend = std::min(1.0f, inst.clipBlend + clampedDt * 2.2f);
                    inst.previousClipTime += clampedDt;
                    if (inst.previousClip >= 0) {
                        rigEvaluatePose(rig, inst.previousClip, inst.previousClipTime, none, 0.0f,
                            inst.poseB);
                        rigBlendPoses(rig, inst.poseB, inst.poseA, inst.clipBlend, inst.poseOut);
                    } else {
                        inst.poseOut = inst.poseA;
                    }
                } else {
                    inst.poseOut = inst.poseA;
                }
            } else {
                rigEvaluatePose(rig, -1, 0.0f, none, 0.0f, inst.poseOut);
            }
        }
        const auto skT3 = std::chrono::steady_clock::now();
        auto skT3b = skT3;
        auto skT3c = skT3;
        auto skT3d = skT3;
        // Save the previous skinned pose for temporal motion vectors before the
        // new pose overwrites poseVerts (consumed by resolve.frag motion output).
        if (inst.prevBaseValid && prevSkinnedPositionsMapped_ != nullptr) {
            const size_t count = std::min(inst.poseVerts.size(),
                static_cast<size_t>(inst.vertexCount));
            glm::vec4* dst = static_cast<glm::vec4*>(prevSkinnedPositionsMapped_) + inst.prevBase;
            for (size_t k = 0; k < count; ++k) {
                dst[k] = glm::vec4(inst.poseVerts[k].position[0], inst.poseVerts[k].position[1],
                    inst.poseVerts[k].position[2], 0.0f);
            }
            checkVk(vmaFlushAllocation(allocator_, prevSkinnedPositionsAllocation_,
                static_cast<VkDeviceSize>(inst.prevBase) * sizeof(glm::vec4),
                static_cast<VkDeviceSize>(count) * sizeof(glm::vec4)),
                "vmaFlushAllocation (prev skinned positions update)");
        }
        skT3b = std::chrono::steady_clock::now();
        rigSkinVertices(rig, sm.bindVertices, inst.poseOut, inst.poseVerts);
        // Ground the horse from the skinned vertices (hoof bottoms), not the
        // hoof joints: the mesh hoof extends ~7 cm below the fetlock joint, so
        // a joint-only fix leaves the visible hooves buried in the terrain.
        if (horseInstance && !horseAirborne_ && inst.bodyIndex < sandboxBodies_.size() &&
            !inst.poseVerts.empty()) {
            float minLocalY = 1e9f;
            for (const Vertex& v : inst.poseVerts) minLocalY = std::min(minLocalY, v.position[1]);
            const float bodyY = sandboxBodies_[inst.bodyIndex].current[3].y;
            const float bodyX = sandboxBodies_[inst.bodyIndex].current[3].x;
            const float bodyZ = sandboxBodies_[inst.bodyIndex].current[3].z;
            const float ground = sandboxTerrainHeightAt(bodyX, bodyZ);
            const float delta = std::clamp(ground - (bodyY + minLocalY), -0.22f, 0.22f);
            if (std::fabs(delta) > 0.001f) {
                sandboxBodies_[inst.bodyIndex].current[3].y += delta;
                if (static_cast<int>(inst.bodyIndex) == static_cast<int>(horseBodyIndex_)) {
                    horsePos_.y += delta;
                }
            }
        }
        skT3c = std::chrono::steady_clock::now();
        if (inst.prevBaseValid && prevSkinnedPositionsMapped_ != nullptr) {
            const size_t count = std::min(inst.poseVerts.size(),
                static_cast<size_t>(inst.vertexCount));
            float maxMove = 0.0f;
            if (inst.prevPoseCpu.size() == count) {
                for (size_t k = 0; k < count; ++k) {
                    const float dx = inst.poseVerts[k].position[0] - inst.prevPoseCpu[k].x;
                    const float dy = inst.poseVerts[k].position[1] - inst.prevPoseCpu[k].y;
                    const float dz = inst.poseVerts[k].position[2] - inst.prevPoseCpu[k].z;
                    maxMove = std::max(maxMove, std::sqrt(dx * dx + dy * dy + dz * dz));
                }
                inst.lastPoseMotion = maxMove;
            } else {
                inst.lastPoseMotion = 0.0f;
            }
            inst.prevPoseCpu.resize(count);
            for (size_t k = 0; k < count; ++k) {
                inst.prevPoseCpu[k] = glm::vec4(inst.poseVerts[k].position[0],
                    inst.poseVerts[k].position[1], inst.poseVerts[k].position[2], 0.0f);
            }
        } else {
            inst.lastPoseMotion = 0.0f;
            inst.prevPoseCpu.clear();
        }
        if (inst.stagingMapped != nullptr && inst.vertexCount > 0u) {
            const size_t count = std::min(inst.poseVerts.size(),
                static_cast<size_t>(inst.vertexCount));
            std::memcpy(inst.stagingMapped, inst.poseVerts.data(), count * sizeof(Vertex));
            checkVk(vmaFlushAllocation(allocator_, inst.stagingAlloc, 0, VK_WHOLE_SIZE),
                "vmaFlushAllocation (skinned staging)");
            inst.uploadPending = true;
        }
        skT3d = std::chrono::steady_clock::now();
        ++frameSkinnedInstances;
        frameSkinnedVerts += inst.vertexCount;
        ++si;
        {
            const auto skT4 = std::chrono::steady_clock::now();
            auto ms = [](const auto& a, const auto& b) {
                return std::chrono::duration<double, std::milli>(b - a).count();
            };
            static double accPose = 0, accFoot = 0, accAttach = 0, accSkin = 0;
            static double accPrev = 0, accRig = 0, accMove = 0, accStage = 0;
            static int accN = 0;
            accPose += ms(skT0, skT1);
            accFoot += ms(skT1, skT2);
            accAttach += ms(skT2, skT3);
            accSkin += ms(skT3, skT4);
            accPrev += ms(skT3, skT3b);
            accRig += ms(skT3b, skT3c);
            accMove += ms(skT3c, skT3d);
            accStage += ms(skT3d, skT4);
            if (++accN >= 120) {
                std::printf("[skin prof] pose %.2f foot %.2f attach %.2f skin %.2f ms/inst (n=%d)\n",
                    accPose / accN, accFoot / accN, accAttach / accN, accSkin / accN, accN);
                std::printf("[skin prof2] prev %.2f rig %.2f move %.2f stage %.2f ms/inst\n",
                    accPrev / accN, accRig / accN, accMove / accN, accStage / accN);
                accPose = accFoot = accAttach = accSkin = 0.0;
                accPrev = accRig = accMove = accStage = 0.0;
                accN = 0;
            }
        }
    }
    sumCpuSkinInstances_ += static_cast<double>(frameSkinnedInstances);
    sumCpuSkinVertices_ += static_cast<double>(frameSkinnedVerts);
}

namespace {
// XZ bounds touched by a CSG op (used to mark only the affected nav tiles dirty).
void csgOpRegionBounds(const CsgOp& op, glm::vec3& lo, glm::vec3& hi) {
    if (op.type == CsgOpType::CarveSphere || op.type == CsgOpType::AddSphere) {
        const float r = std::max(op.radius, 0.0f);
        lo = op.center - glm::vec3(r);
        hi = op.center + glm::vec3(r);
    } else if (op.type == CsgOpType::FlattenPad) {
        const float r = std::max(op.radius, 0.0f);
        lo = glm::min(op.bmin, op.bmax) - glm::vec3(r, 0.0f, r);
        hi = glm::max(op.bmin, op.bmax) + glm::vec3(r, 0.0f, r);
    } else {
        lo = glm::min(op.bmin, op.bmax);
        hi = glm::max(op.bmin, op.bmax);
    }
}
} // namespace

void MeshletRenderer::npcRebuildNav() {
    if (!sandboxActive_) return;
    const glm::vec3 bmin = sdfWorld_.boundsMin();
    const glm::vec3 bmax = sdfWorld_.boundsMax();
    const float halfExtent = 0.5f * std::max(bmax.x - bmin.x, bmax.z - bmin.z) + 2.0f;
    navGrid_.configure(glm::vec3((bmin.x + bmax.x) * 0.5f, 0.0f, (bmin.z + bmax.z) * 0.5f),
        halfExtent, 0.5f, 42.0f);
    // Spread re-sampling over frames once the grid exists: a full re-sample of a town map
    // takes seconds and used to happen inside a single frame.
    constexpr int kNavTilesPerFrame = 3;
    const int rebuilt = navGrid_.rebuildDirty(sdfWorld_, kNavTilesPerFrame);
    npcNavCsgCount_ = sdfWorld_.csgOps().size();
    if (!npcNavOriginSet_ && npcActive_) {
        npcNavOrigin_ = npcPos_;
        npcNavOriginSet_ = true;
    }
    if (navGrid_.dirty()) return; // still catching up; report once when it is done
    std::printf("[nav] grid rebuilt: %d x %d cells (%.1f m span, %d tiles), %zu walkable, "
                "%d of %d tile(s) rebuilt, obstacles=%zu, rebuild #%llu\n",
        navGrid_.dim(), navGrid_.dim(), static_cast<double>(navGrid_.span()),
        navGrid_.totalTiles(), navGrid_.walkableCount(), rebuilt, navGrid_.totalTiles(),
        navGrid_.obstacleCount(), static_cast<unsigned long long>(navGrid_.rebuildCount()));
}

void MeshletRenderer::npcSyncNavObstacles() {
    if (!sandboxActive_ || !npcActive_) return;
    // Obstacle blockers only change when a body settles/sleeps or moves; hash
    // the body flags and quantized transforms first so the periodic sync skips
    // the full asset/mesh scan (it used to cost hundreds of ms every 0.5 s).
    uint64_t sig = 1469598103934665603ull;
    auto mixSig = [&sig](uint64_t v) { sig = (sig ^ v) * 1099511628211ull; };
    mixSig(static_cast<uint64_t>(sandboxBodies_.size()));
    for (const SandboxBody& b : sandboxBodies_) {
        uint64_t bits = b.anchored ? 1ull : 0ull;
        if (b.sleeping) bits |= 2ull;
        if (b.runtimeActor) bits |= 4ull;
        if (b.isRubble) bits |= 8ull;
        if (!b.anchored && b.isRubble && glm::length(b.linearVelocity) > 0.12f) bits |= 16ull;
        mixSig(bits);
        const int64_t qx = static_cast<int64_t>(std::llround(b.current[3].x * 20.0f));
        const int64_t qy = static_cast<int64_t>(std::llround(b.current[3].y * 20.0f));
        const int64_t qz = static_cast<int64_t>(std::llround(b.current[3].z * 20.0f));
        mixSig(static_cast<uint64_t>(qx) * 73856093ull ^
            static_cast<uint64_t>(qy) * 19349663ull ^
            static_cast<uint64_t>(qz) * 83492791ull);
    }
    if (npcNavObstaclesValid_ && sig == npcNavObstacleHash_) return;
    npcNavObstacleHash_ = sig;
    npcNavObstaclesValid_ = true;
    std::vector<NavGrid::Obstacle> list;
    list.reserve(sandboxBodies_.size() / 8u + 16u);
    for (const SandboxBody& body : sandboxBodies_) {
        if (body.runtimeActor || body.mesh == kInvalidMeshHandle) continue;
        const bool rubble = body.isRubble && !body.anchored;
        if (!rubble && !body.anchored) continue;
        if (rubble && !body.sleeping && glm::length(body.linearVelocity) > 0.12f) continue;
        const AssetRecord* rec = assets_.findAsset(body.assetId);
        if (rec == nullptr) continue;
        const MeshAsset* mesh = assets_.findMesh(rec->mesh);
        if (mesh == nullptr) continue;
        const glm::vec3 localSize = glm::max(mesh->boundsMax - mesh->boundsMin, glm::vec3(0.01f));
        const glm::vec3 center = glm::vec3(body.current[3]);
        const float halfX = 0.5f * (std::fabs(body.current[0].x) * localSize.x +
            std::fabs(body.current[1].x) * localSize.y + std::fabs(body.current[2].x) * localSize.z);
        const float halfZ = 0.5f * (std::fabs(body.current[0].z) * localSize.x +
            std::fabs(body.current[1].z) * localSize.y + std::fabs(body.current[2].z) * localSize.z);
        const float halfY = 0.5f * (std::fabs(body.current[0].y) * localSize.x +
            std::fabs(body.current[1].y) * localSize.y + std::fabs(body.current[2].y) * localSize.z);
        if (halfX < 0.12f || halfZ < 0.12f) continue; // kerbs, planks and tiny chips
        if (!rubble && std::max(halfX, halfZ) > 5.0f) continue; // whole buildings stay out of the grid
        if (rec->name.find("door") != std::string::npos ||
            rec->name.find("window") != std::string::npos ||
            rec->name.find("gate") != std::string::npos) continue; // openings stay passable
        const float top = center.y + halfY;
        const float bottom = center.y - halfY;
        // Sampled terrain height from the nav grid is O(1); the exact SDF march
        // is only a fallback before the first grid build (it walks the whole
        // height range and evaluates every CSG op per step).
        const float ground = navGrid_.ready()
            ? navGrid_.heightAt(center)
            : sandboxTerrainHeightAt(center.x, center.z);
        if (top < ground + 0.45f) continue;   // flat slabs, cobble pads and low debris
        if (bottom > ground + 1.5f) continue; // upper storeys, roofs and airborne pieces
        if (rubble && bottom > ground + 1.1f) continue;
        NavGrid::Obstacle o;
        constexpr float kAgentRadius = 0.3f; // keep clearance around the body
        o.min = glm::vec2(center.x - halfX - kAgentRadius, center.z - halfZ - kAgentRadius);
        o.max = glm::vec2(center.x + halfX + kAgentRadius, center.z + halfZ + kAgentRadius);
        list.push_back(o);
    }
    const int marked = navGrid_.setObstacles(list);
    static size_t lastLoggedCount = static_cast<size_t>(-1);
    if (marked > 0 || list.size() != lastLoggedCount) {
        lastLoggedCount = list.size();
        if (!list.empty()) {
            std::printf("[nav] obstacles updated: %zu blocker(s), %d tile(s) marked, "
                        "first=(%.2f %.2f)..(%.2f %.2f)\n",
                list.size(), marked, static_cast<double>(list.front().min.x),
                static_cast<double>(list.front().min.y), static_cast<double>(list.front().max.x),
                static_cast<double>(list.front().max.y));
        }
    }
}

MeshletRenderer::NpcNavStats MeshletRenderer::npcNavStats() const {
    NpcNavStats s;
    s.span = navGrid_.span();
    s.dim = navGrid_.dim();
    s.tileCells = navGrid_.tileCells();
    s.tiles = navGrid_.totalTiles();
    s.dirtyTiles = navGrid_.dirtyTileCount();
    s.lastRebuiltTiles = navGrid_.lastRebuiltTiles();
    s.walkable = navGrid_.walkableCount();
    s.obstacles = navGrid_.obstacleCount();
    s.rebuilds = navGrid_.rebuildCount();
    s.tileRebuilds = navGrid_.tileRebuildCount();
    return s;
}

float MeshletRenderer::npcNavDistance() const {
    return npcNavOriginSet_ ? glm::length(npcPos_ - npcNavOrigin_) : 0.0f;
}

bool MeshletRenderer::npcPlanRoute(const glm::vec3& worldPos, std::vector<glm::vec3>& out) {
    out.clear();
    if (!sandboxActive_ || !npcActive_) return false;
    npcSyncNavObstacles();
    if (navGrid_.dirty() || !navGrid_.ready()) npcRebuildNav();
    if (!navGrid_.findPath(npcPos_, worldPos, out) || out.empty()) {
        const glm::vec3 snapped = navGrid_.snapToNav(worldPos);
        if (glm::length(snapped - npcPos_) < 0.5f) return false;
        out.clear();
        out.push_back(snapped);
    }
    return true;
}

bool MeshletRenderer::npcMoveTo(const glm::vec3& worldPos, bool run) {
    if (!sandboxActive_ || !npcActive_) return false;
    if (!npcNavOriginSet_) {
        npcNavOrigin_ = npcPos_;
        npcNavOriginSet_ = true;
    }
    std::vector<glm::vec3> path;
    if (!npcPlanRoute(worldPos, path)) return false;
    npcPath_ = std::move(path);
    npcPathIndex_ = 0;
    npcPathSpeed_ = run ? 3.3f : 1.5f;
    npcLastAction_ = run ? "run" : "walk";
    const glm::vec3 end = npcPath_.back();
    float pathLen = 0.0f;
    for (size_t i = 1; i < npcPath_.size(); ++i) {
        pathLen += glm::length(npcPath_[i] - npcPath_[i - 1]);
    }
    const float straight = glm::length(glm::vec2(end.x - npcPos_.x, end.z - npcPos_.z));
    std::printf("[npc] move (%s) -> (%.2f %.2f %.2f): %zu waypoints from (%.2f %.2f %.2f)\n",
        npcLastAction_.c_str(), static_cast<double>(end.x), static_cast<double>(end.y),
        static_cast<double>(end.z), npcPath_.size(), static_cast<double>(npcPos_.x),
        static_cast<double>(npcPos_.y), static_cast<double>(npcPos_.z));
    std::printf("[nav] route straight=%.2f path=%.2f waypoints=%zu obstacles=%zu\n",
        static_cast<double>(straight), static_cast<double>(pathLen), npcPath_.size(),
        navGrid_.obstacleCount());
    return true;
}

void MeshletRenderer::npcStop() {
    npcPath_.clear();
    npcPathIndex_ = 0;
}

void MeshletRenderer::npcSpeak(float seconds) {
    npcSpeakTimer_ = std::max(seconds, 0.0f);
}

void MeshletRenderer::npcReact(const std::string& clip, float seconds) {
    (void)clip;
    npcReactTimer_ = std::max(seconds, 0.0f);
}

void MeshletRenderer::updateNpc(float dt) {
    if (!sandboxActive_ || !npcActive_ || npcBodyIndex_ >= sandboxBodies_.size()) {
        return;
    }
    const float clampedDt = std::clamp(dt, 0.0f, 0.1f);
    if (sdfWorld_.csgOps().size() != npcNavCsgCount_) {
        // Appended edits only touch their own tiles. Anything else (undo of several
        // edits, a new map) re-samples everything, spread over the next frames.
        const std::vector<CsgOp>& ops = sdfWorld_.csgOps();
        if (npcNavCsgCount_ > 0u && ops.size() > npcNavCsgCount_) {
            for (size_t i = npcNavCsgCount_; i < ops.size(); ++i) {
                if (ops[i].type == CsgOpType::PaintLayer) continue;
                glm::vec3 lo(0.0f);
                glm::vec3 hi(0.0f);
                csgOpRegionBounds(ops[i], lo, hi);
                navGrid_.markDirtyRegion(lo, hi);
            }
        } else {
            navGrid_.markDirty();
        }
        npcNavCsgCount_ = ops.size();
    }
    npcNavObstacleTimer_ -= clampedDt;
    const bool syncObstacles = npcNavObstacleTimer_ <= 0.0f;
    if (syncObstacles) npcNavObstacleTimer_ = 0.5f;
    // Rebuild the nav grid before syncing obstacles so the obstacle pass reads
    // the grid's sampled terrain heights (O(1)) instead of re-marching the full
    // CSG SDF per body; otherwise every 0.5 s the frame froze for hundreds of ms.
    if (navGrid_.dirty()) {
        HITCH_SCOPE("npc.navRebuild");
        npcRebuildNav();
    }
    if (syncObstacles) {
        HITCH_SCOPE("npc.navObstacles");
        npcSyncNavObstacles();
    }
    if (navGrid_.dirty()) {
        HITCH_SCOPE("npc.navRebuild");
        npcRebuildNav();
    }
    if (npcSpeakTimer_ > 0.0f) npcSpeakTimer_ = std::max(0.0f, npcSpeakTimer_ - clampedDt);
    if (npcReactTimer_ > 0.0f) npcReactTimer_ = std::max(0.0f, npcReactTimer_ - clampedDt);

    bool moving = false;
    if (npcPathIndex_ < npcPath_.size()) {
        const glm::vec3 target = npcPath_[npcPathIndex_];
        glm::vec3 to = target - npcPos_;
        to.y = 0.0f;
        const float dist = glm::length(to);
        if (dist < 0.16f) {
            ++npcPathIndex_;
            if (npcPathIndex_ >= npcPath_.size()) {
                npcPath_.clear();
                npcPathIndex_ = 0;
            }
        } else {
            moving = true;
            const glm::vec3 dir = to / dist;
            const float step = std::min(dist, npcPathSpeed_ * clampedDt);
            npcPos_ += dir * step;
            const float navY = navGrid_.heightAt(npcPos_);
            npcPos_.y += (navY - npcPos_.y) * std::min(1.0f, clampedDt * 10.0f);
            npcYawTarget_ = std::atan2(dir.x, dir.z);
        }
    }
    float yawDelta = npcYawTarget_ - npcYaw_;
    while (yawDelta > 3.14159265f) yawDelta -= 6.2831853f;
    while (yawDelta < -3.14159265f) yawDelta += 6.2831853f;
    npcYaw_ += yawDelta * std::min(1.0f, clampedDt * 8.0f);
    npcWalkBlend_ += ((moving ? 1.0f : 0.0f) - npcWalkBlend_) * std::min(1.0f, clampedDt * 8.0f);
    npcAnimTime_ += clampedDt * (0.55f + 0.45f * npcWalkBlend_);

    NpcClipWeights clips;
    clips.idle = 1.0f - 0.75f * npcWalkBlend_;
    if (npcPathSpeed_ > 2.2f) {
        clips.run = npcWalkBlend_;
        clips.walk = 0.0f;
    } else {
        clips.walk = npcWalkBlend_;
    }
    clips.talk = npcSpeakTimer_ > 0.0f ? 1.0f : 0.0f;
    clips.react = npcReactTimer_ > 0.0f ? 1.0f : 0.0f;
    if (npcSkinnedIndex_ < 0) {
        // Procedural fallback rig: CPU-skin the built-in humanoid mesh.
        npcRig_.skin(npcAnimTime_, clips, npcSkinnedVerts_);
        if (npcSkinStagingMapped_ != nullptr && npcVertexCount_ > 0u) {
            const size_t count = std::min(npcSkinnedVerts_.size(), static_cast<size_t>(npcVertexCount_));
            std::memcpy(npcSkinStagingMapped_, npcSkinnedVerts_.data(), count * sizeof(Vertex));
            checkVk(vmaFlushAllocation(allocator_, npcSkinStagingAlloc_, 0, VK_WHOLE_SIZE),
                "vmaFlushAllocation (npc skin)");
            npcSkinUploadPending_ = true;
        }
    }
    // Rigged characters are skinned by updateSkinnedBodies() using the NPC state.
    SandboxBody& body = sandboxBodies_[npcBodyIndex_];
    body.previous = body.current;
    body.current = glm::translate(glm::mat4(1.0f), npcPos_) *
        glm::rotate(glm::mat4(1.0f), npcYaw_, glm::vec3(0.0f, 1.0f, 0.0f));
}

void MeshletRenderer::uploadBuffer(const void* data, VkDeviceSize size, VkBufferUsageFlags usage,
                                   VkBuffer& buffer, VmaAllocation& allocation) {
    VkBufferCreateInfo stagingInfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    stagingInfo.size = size;
    stagingInfo.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    stagingInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    VmaAllocationCreateInfo stagingAlloc{};
    stagingAlloc.usage = VMA_MEMORY_USAGE_AUTO;
    stagingAlloc.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
                         VMA_ALLOCATION_CREATE_MAPPED_BIT;

    VmaAllocationInfo stagingInfoOut{};
    VkBuffer staging = VK_NULL_HANDLE;
    VmaAllocation stagingAllocation = VK_NULL_HANDLE;
    checkVk(vmaCreateBuffer(allocator_, &stagingInfo, &stagingAlloc,
        &staging, &stagingAllocation, &stagingInfoOut), "vmaCreateBuffer (meshlet staging)");
    std::memcpy(stagingInfoOut.pMappedData, data, static_cast<size_t>(size));
    checkVk(vmaFlushAllocation(allocator_, stagingAllocation, 0, VK_WHOLE_SIZE),
        "vmaFlushAllocation (meshlet staging)");

    VkBufferCreateInfo dstInfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    dstInfo.size = size;
    dstInfo.usage = usage | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    dstInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    VmaAllocationCreateInfo dstAlloc{};
    dstAlloc.usage = VMA_MEMORY_USAGE_AUTO;
    checkVk(vmaCreateBuffer(allocator_, &dstInfo, &dstAlloc, &buffer, &allocation, nullptr),
        "vmaCreateBuffer (meshlet upload)");

    VkCommandPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    poolInfo.queueFamilyIndex = queueFamily_;
    VkCommandPool pool = VK_NULL_HANDLE;
    checkVk(vkCreateCommandPool(device_, &poolInfo, nullptr, &pool), "vkCreateCommandPool (meshlet)");
    VkCommandBufferAllocateInfo cmdInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    cmdInfo.commandPool = pool;
    cmdInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cmdInfo.commandBufferCount = 1;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    checkVk(vkAllocateCommandBuffers(device_, &cmdInfo, &cmd), "vkAllocateCommandBuffers (meshlet)");

    VkCommandBufferBeginInfo beginInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    checkVk(vkBeginCommandBuffer(cmd, &beginInfo), "vkBeginCommandBuffer (meshlet upload)");
    VkBufferCopy copy{};
    copy.size = size;
    vkCmdCopyBuffer(cmd, staging, buffer, 1, &copy);
    checkVk(vkEndCommandBuffer(cmd), "vkEndCommandBuffer (meshlet upload)");

    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &cmd;
    checkVk(vkQueueSubmit(queue_, 1, &submit, VK_NULL_HANDLE), "vkQueueSubmit (meshlet upload)");
    checkVk(vkQueueWaitIdle(queue_), "vkQueueWaitIdle (meshlet upload)");
    vkFreeCommandBuffers(device_, pool, 1, &cmd);
    vkDestroyCommandPool(device_, pool, nullptr);
    vmaDestroyBuffer(allocator_, staging, stagingAllocation);
}

void MeshletRenderer::createEmptyBuffer(VkDeviceSize size, VkBufferUsageFlags usage,
                                        VkBuffer& buffer, VmaAllocation& allocation,
                                        VmaAllocationInfo* outInfo, VmaAllocationCreateFlags flags) {
    VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    info.size = size;
    info.usage = usage;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    VmaAllocationCreateInfo allocInfo{};
    allocInfo.usage = VMA_MEMORY_USAGE_AUTO;
    allocInfo.flags = flags;
    checkVk(vmaCreateBuffer(allocator_, &info, &allocInfo, &buffer, &allocation, outInfo),
        "vmaCreateBuffer (meshlet buffer)");
}

void MeshletRenderer::setSettings(const RenderSettings& settings) {
    settings_ = settings;
    weatherTarget_ = settings.weather;
    if (!weatherInitialized_) {
        weatherLive_ = weatherTarget_;
        weatherInitialized_ = true;
    }
    if (sandboxActive_ && device_ != VK_NULL_HANDLE) {
        // Rebuild the first-person viewmodel when the active tool changes
        // (pickaxe / sledgehammer / demolish / spade / axe meshes).
        const std::string toolKey = settings_.toolMode + "/" + settings_.breakTool +
            (playerSwordEquipped() ? "/sword" : "");
        if (viewmodelMeshReady_ && toolKey != viewmodelToolBuilt_) {
            setupViewmodelMesh();
        }
        // Step 11: player avatar change rebuilds the world so the rigged actor swaps in.
        if (!settings_.playerModel.empty() && settings_.playerModel != builtPlayerModel_) {
            builtPlayerModel_ = settings_.playerModel;
            pendingPlayerModel_ = settings_.playerModel;
            if (!skinnedModels_.empty()) sandboxNeedsRebuild_ = true;
        }
        if (settings_.lodEnabled != builtLodEnabled_ ||
            std::fabs(settings_.lodDistanceScale - builtLodScale_) > 1e-4f ||
            std::fabs(settings_.lodFarDistance - builtLodFar_) > 1e-3f ||
            settings_.horizonRing != builtHorizonRing_) {
            builtLodEnabled_ = settings_.lodEnabled;
            builtLodScale_ = settings_.lodDistanceScale;
            builtLodFar_ = settings_.lodFarDistance;
            builtHorizonRing_ = settings_.horizonRing;
            sandboxLodGeometryDirty_ = true;
        }
        const bool stillSandbox = settings_.sceneMode == "sandbox" || settings_.sandboxEnabled;
        if (!stillSandbox) {
            std::printf("[sandbox] scene switch requires restart; keeping active sandbox world\n");
        } else if ((settings_.sceneManifestPath.empty() &&
                    (builtGridX_ != std::clamp(settings_.chunkGridX, 1, 12) ||
                     builtGridY_ != std::clamp(settings_.chunkGridY, 1, 8) ||
                     builtGridZ_ != std::clamp(settings_.chunkGridZ, 1, 12) ||
                     builtChunkSize_ != std::clamp(settings_.chunkSize, 8, 64) ||
                     std::fabs(builtVoxelSize_ - std::clamp(settings_.voxelSize, 0.1f, 4.0f)) > 1e-5f ||
                     builtTerrainSeed_ != settings_.terrainSeed ||
                     builtTerrainPreset_ != settings_.terrainPreset)) ||
                   builtBodyCount_ != settings_.sandboxBodyCount ||
                   builtManifestPath_ != settings_.sceneManifestPath) {
            sandboxNeedsRebuild_ = true;
        }
    }
    if (device_ != VK_NULL_HANDLE) {
        const uint32_t newRes = static_cast<uint32_t>(std::clamp(settings_.weather.rainMapResolution, 64, 2048));
        const uint32_t newCount = static_cast<uint32_t>(std::clamp(settings_.weather.rainParticleCount, 1, 262144));
        if ((newRes != rainMapResolution_ || newCount != rainParticleCount_) &&
            outputExtent_.width > 0 && depthView_ != VK_NULL_HANDLE) {
            checkVk(vkQueueWaitIdle(queue_), "vkQueueWaitIdle (weather resize)");
            destroyTargets();
            if (rainParticleBuffer_ != VK_NULL_HANDLE) {
                vmaDestroyBuffer(allocator_, rainParticleBuffer_, rainParticleAllocation_);
                rainParticleBuffer_ = VK_NULL_HANDLE;
                rainParticleAllocation_ = VK_NULL_HANDLE;
            }
            rainMapResolution_ = newRes;
            rainParticleCount_ = newCount;
            createEmptyBuffer(static_cast<VkDeviceSize>(rainParticleCount_) * 32u,
                VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, rainParticleBuffer_, rainParticleAllocation_);
            createTargets(outputExtent_, swapchainFormat_);
            frameCounter_ = 0;
            sharcNeedsClear_ = true;
            sharcFrameIndex_ = 0;
            if (nrd_.initialized()) {
                nrd_.requestReset();
            }
            std::printf("[weather] recreated rain resources: map %ux%u, particles %u\n",
                rainMapResolution_, rainMapResolution_, rainParticleCount_);
        }
        refreshLut();
    }
}

void MeshletRenderer::setDeltaTime(float seconds) {
    deltaTime_ = seconds;
    advanceWeather(seconds);
}

void MeshletRenderer::advanceWeather(float dt) {
    if (!weatherInitialized_) {
        weatherLive_ = weatherTarget_;
        weatherInitialized_ = true;
    }
    pollSkyTransition(dt);
    const float clampedDt = std::clamp(dt, 0.0f, 0.25f);
    weatherClock_ += clampedDt;
    const float blendTime = weatherTarget_.weatherBlendTime;
    if (blendTime <= 0.0001f) {
        weatherLive_ = weatherTarget_;
    } else {
        const float alpha = 1.0f - std::exp(-clampedDt / std::max(blendTime, 0.0001f));
        auto blend = [&](float& current, float target) {
            current += (target - current) * alpha;
            if (std::fabs(target - current) < 1e-5f) {
                current = target;
            }
        };
        blend(weatherLive_.timeOfDay, weatherTarget_.timeOfDay);
        blend(weatherLive_.sunElevation, weatherTarget_.sunElevation);
        blend(weatherLive_.sunAzimuth, weatherTarget_.sunAzimuth);
        blend(weatherLive_.sunColor.r, weatherTarget_.sunColor.r);
        blend(weatherLive_.sunColor.g, weatherTarget_.sunColor.g);
        blend(weatherLive_.sunColor.b, weatherTarget_.sunColor.b);
        blend(weatherLive_.sunAngularRadius, weatherTarget_.sunAngularRadius);
        blend(weatherLive_.skyTurbidity, weatherTarget_.skyTurbidity);
        blend(weatherLive_.cloudCoverage, weatherTarget_.cloudCoverage);
        blend(weatherLive_.cloudDensity, weatherTarget_.cloudDensity);
        blend(weatherLive_.cloudSpeed, weatherTarget_.cloudSpeed);
        blend(weatherLive_.windDirXZ.x, weatherTarget_.windDirXZ.x);
        blend(weatherLive_.windDirXZ.y, weatherTarget_.windDirXZ.y);
        blend(weatherLive_.windSpeed, weatherTarget_.windSpeed);
        blend(weatherLive_.fogDensity, weatherTarget_.fogDensity);
        blend(weatherLive_.fogStartDist, weatherTarget_.fogStartDist);
        blend(weatherLive_.fogAnisotropy, weatherTarget_.fogAnisotropy);
        blend(weatherLive_.rainIntensity, weatherTarget_.rainIntensity);
        blend(weatherLive_.wetness, weatherTarget_.wetness);
        blend(weatherLive_.puddleAmount, weatherTarget_.puddleAmount);
        blend(weatherLive_.lutStrength, weatherTarget_.lutStrength);
        blend(weatherLive_.horizonColor.r, weatherTarget_.horizonColor.r);
        blend(weatherLive_.horizonColor.g, weatherTarget_.horizonColor.g);
        blend(weatherLive_.horizonColor.b, weatherTarget_.horizonColor.b);
    }
    // L16b lightning: storm rain (heavy rain plus strong wind) fires short double-pulse
    // flashes at deterministic hash-selected times inside each interval.
    const float prevFlash = weatherLive_.lightningFlash;
    weatherLive_.lightningFlash = 0.0f;
    if (settings_.lightningEnabled && weatherLive_.rainIntensity >= 0.9f &&
        weatherLive_.windSpeed >= 8.0f) {
        const float interval = std::max(settings_.lightningInterval, 0.5f);
        const float slotF = std::floor(weatherClock_ / interval);
        const uint32_t slot = static_cast<uint32_t>(static_cast<int64_t>(slotF) & 0x7FFFFFFF);
        auto hash01 = [](uint32_t x) {
            x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16;
            return static_cast<float>(x & 0xFFFFu) / 65535.0f;
        };
        const float phase = weatherClock_ - slotF * interval;
        const float flashStart = interval * (0.12f + 0.55f * hash01(slot * 2654435761u + 17u));
        const float dtF = phase - flashStart;
        if (dtF >= 0.0f && dtF < 0.4f) {
            const float p1 = std::exp(-dtF * 30.0f);
            const float p2 = dtF >= 0.09f ? 0.65f * std::exp(-(dtF - 0.09f) * 24.0f) : 0.0f;
            weatherLive_.lightningFlash = std::clamp(std::max(p1, p2) *
                (0.7f + 0.3f * hash01(slot + 13u)), 0.0f, 1.0f);
        }
        if (prevFlash <= 0.3f && weatherLive_.lightningFlash > 0.3f) {
            std::printf("[weather] lightning flash t=%.2fs peak=%.2f rain=%.2f wind=%.1f\n",
                static_cast<double>(weatherClock_), static_cast<double>(weatherLive_.lightningFlash),
                static_cast<double>(weatherLive_.rainIntensity),
                static_cast<double>(weatherLive_.windSpeed));
        }
    }
}

void MeshletRenderer::updateLensState() {
    const LensDropsSettings& ld = settings_.lensDrops;
    LensDropRuntimeState& rt = lensRuntime_;
    float camExposed = 1.0f;
    if (lensExposureMapped_ != nullptr && lensExposureAllocation_ != VK_NULL_HANDLE) {
        vmaInvalidateAllocation(allocator_, lensExposureAllocation_, 0, VK_WHOLE_SIZE);
        camExposed = std::clamp(*static_cast<const float*>(lensExposureMapped_), 0.0f, 1.0f);
    }
    rt.lastCamExposed = camExposed;
    const float dt = std::clamp(deltaTime_, 0.0f, 0.25f);
    const glm::vec2 mouseDelta = rt.mouseDelta;
    rt.mouseDelta = glm::vec2(0.0f);
    if (!ld.lensDropsEnabled) {
        rt.wetness = 0.0f;
        rt.shakeVel = glm::vec2(0.0f);
        rt.shakeOffset = glm::vec2(0.0f);
        rt.rainActive = false;
        if (nrdCameraValid_) {
            rt.prevView = nrdView_;
            rt.prevViewValid = true;
        }
        return;
    }
    const float rain = std::clamp(weatherLive_.rainIntensity, 0.0f, 1.0f);
    const bool exposed = camExposed > 0.5f || !ld.lensDropsRequireSkyExposure;
    const bool activeRain = rain > 0.001f && exposed;

    rt.dropClock += dt * std::max(ld.lensDropsSpeed, 0.0f);

    if (activeRain) {
        glm::vec3 forward(0.0f, 0.0f, -1.0f);
        if (nrdCameraValid_) {
            forward = -glm::vec3(nrdView_[0][2], nrdView_[1][2], nrdView_[2][2]);
        }
        const float pitchScale = 1.0f + 0.35f * std::clamp(forward.y, 0.0f, 1.0f);
        rt.wetness = std::clamp(rt.wetness + ld.lensDropsBuildRate * dt * rain * pitchScale, 0.0f, 1.0f);
    } else {
        rt.wetness = std::clamp(rt.wetness - ld.lensDropsDryRate * dt, 0.0f, 1.0f);
    }

    // Rain window in drop-clock seconds: tracks are gated by their birth time so
    // new drops only appear while rain is active, then finish draining off-screen.
    if (!rt.rainActive && activeRain) {
        rt.rainStartClock = rt.dropClock;
    } else if (rt.rainActive && !activeRain) {
        rt.rainEndClock = rt.dropClock;
    }
    rt.rainActive = activeRain;
    rt.winMax = rt.dropClock - rt.rainStartClock;
    rt.winMin = activeRain ? 0.0f : std::max(0.0f, rt.dropClock - rt.rainEndClock);

    const float drainSpeed = std::max(ld.lensDropsDrainSpeed, 0.0f);
    if (activeRain) {
        rt.drainY = std::max(0.0f, rt.drainY - dt * drainSpeed * 2.0f);
    } else {
        const float drainMax = std::max(ld.lensDropsDrainMax, 0.0f);
        rt.drainY = std::min(drainMax, rt.drainY + dt * drainSpeed);
    }

    // Derive a p-space lens displacement from camera rotation and mouse motion.
    // p = (uv - 0.5) * (aspect, 1), so screen height spans 1.0 p-unit.
    glm::vec2 motionP(0.0f);
    if (nrdCameraValid_) {
        if (rt.prevViewValid) {
            const glm::vec3 fwd = -glm::vec3(nrdView_[0][2], nrdView_[1][2], nrdView_[2][2]);
            const glm::vec3 prevFwd = -glm::vec3(rt.prevView[0][2], rt.prevView[1][2], rt.prevView[2][2]);
            const glm::vec3 right(nrdView_[0][0], nrdView_[1][0], nrdView_[2][0]);
            const glm::vec3 up(nrdView_[0][1], nrdView_[1][1], nrdView_[2][1]);
            const glm::vec3 deltaFwd = fwd - prevFwd;
            const float yaw = glm::dot(deltaFwd, right);
            const float pitch = glm::dot(deltaFwd, up);
            const float pPerRad = 0.5f / std::tan(glm::radians(45.0f * 0.5f));
            motionP += glm::vec2(-yaw, pitch) *
                (pPerRad * std::max(ld.lensDropsShakeGain, 0.0f));
        }
        rt.prevView = nrdView_;
        rt.prevViewValid = true;
    }
    const float screenHeight = std::max(static_cast<float>(
        outputExtent_.height > 0 ? outputExtent_.height : extent_.height), 1.0f);
    motionP -= mouseDelta * (std::max(ld.lensDropsShakeMouseGain, 0.0f) / screenHeight);

    const float maxOffset = std::max(ld.lensDropsShakeMaxOffset, 0.0f);
    const float maxVel = std::max(ld.lensDropsShakeMaxVel, 0.0f);
    const float stiffness = std::max(ld.lensDropsShakeStiffness, 0.0f);
    const float damping = std::max(ld.lensDropsShakeDamping, 0.0f);
    if (dt > 1e-5f) {
        const glm::vec2 targetOffset = glm::clamp(
            (motionP / dt) * 0.06f, glm::vec2(-maxOffset), glm::vec2(maxOffset));
        const int steps = std::clamp(static_cast<int>(std::ceil(dt / (1.0f / 120.0f))), 1, 32);
        const float h = dt / static_cast<float>(steps);
        for (int i = 0; i < steps; ++i) {
            const glm::vec2 accel = stiffness * (targetOffset - rt.shakeOffset) -
                damping * rt.shakeVel;
            rt.shakeVel += accel * h;
            rt.shakeOffset += rt.shakeVel * h;
        }
    }
    const float velLen = glm::length(rt.shakeVel);
    if (velLen > maxVel && velLen > 1e-6f) {
        rt.shakeVel *= maxVel / velLen;
    }
    const float offLen = glm::length(rt.shakeOffset);
    if (offLen > maxOffset && offLen > 1e-6f) {
        rt.shakeOffset *= maxOffset / offLen;
    }

    if (frameCounter_ == 0u || (frameCounter_ % 30u) == 0u) {
        std::printf("[lens] frame %llu camExposed=%.2f wetness=%.3f clock=%.2f win=[%.2f,%.2f] "
            "drain=%.2f shakeVel=(%.3f %.3f) shakeOff=(%.3f %.3f)\n",
            static_cast<unsigned long long>(frameCounter_), static_cast<double>(camExposed),
            static_cast<double>(rt.wetness), static_cast<double>(rt.dropClock),
            static_cast<double>(rt.winMin), static_cast<double>(rt.winMax),
            static_cast<double>(rt.drainY), static_cast<double>(rt.shakeVel.x),
            static_cast<double>(rt.shakeVel.y), static_cast<double>(rt.shakeOffset.x),
            static_cast<double>(rt.shakeOffset.y));
    }
}

void MeshletRenderer::updateOpticsBuffer() {
    if (opticsMapped_ == nullptr) {
        return;
    }
    if (bloomImageA_ == VK_NULL_HANDLE) {
        // Buffers are created before render targets; recordFrame fills the
        // real values every frame once the targets exist.
        return;
    }
    GpuOpticsParams params{};
    params.exposureKey = settings_.exposureKey;
    params.adaptBrightSpeed = settings_.adaptBrightSpeed;
    params.adaptDarkSpeed = settings_.adaptDarkSpeed;
    params.exposureBias = settings_.exposureBias;
    params.distortionK1 = settings_.distortionK1;
    params.distortionK2 = settings_.distortionK2;
    params.chromaticAberration = settings_.chromaticAberrationStrength;
    params.motionBlurStrength = settings_.motionBlurStrength;
    params.grainStrength = settings_.grainStrength;
    params.vignetteStrength = settings_.vignetteStrength;
    params.histMinLog = settings_.histogramMinLog;
    params.histMaxLog = settings_.histogramMaxLog;
    params.motionBlurSamples = settings_.motionBlurSamples;
    params.pad0 = settings_.photoFocusDistance;
    params.pad1 = settings_.photoFstop;
    // First colour grading: slowly blend the active grade preset (~0.8 s).
    glm::vec3 targetGain(1.0f, 1.0f, 1.0f);
    float targetSat = 1.0f;
    float targetContrast = 1.0f;
    float targetLift = 0.0f;
    if (settings_.gradePreset == "courtyard") {
        targetGain = glm::vec3(1.07f, 1.00f, 0.88f);
        targetSat = 1.06f;
        targetContrast = 1.03f;
        targetLift = 0.05f;
    } else if (settings_.gradePreset == "inn") {
        targetGain = glm::vec3(1.12f, 0.96f, 0.80f);
        targetSat = 1.05f;
        targetContrast = 1.05f;
        targetLift = 0.04f;
    } else if (settings_.gradePreset == "cool") {
        targetGain = glm::vec3(0.90f, 0.98f, 1.10f);
        targetSat = 0.95f;
        targetContrast = 1.04f;
        targetLift = 0.03f;
    }
    const float gradeDt = std::clamp(deltaTime_, 0.0f, 0.1f);
    const float gradeBlend = 1.0f - std::exp(-gradeDt / 0.8f);
    if (!postStateLogged_) {
        // First frame starts directly on the configured preset; runtime
        // changes blend slowly towards the new target.
        gradeGain_ = targetGain;
        gradeSaturation_ = targetSat;
        gradeContrast_ = targetContrast;
        gradeLift_ = targetLift;
    } else {
        gradeGain_ = glm::mix(gradeGain_, targetGain, gradeBlend);
        gradeSaturation_ += (targetSat - gradeSaturation_) * gradeBlend;
        gradeContrast_ += (targetContrast - gradeContrast_) * gradeBlend;
        gradeLift_ += (targetLift - gradeLift_) * gradeBlend;
    }
    const float bloomStrength = std::clamp(settings_.bloomStrength, 0.0f, 0.25f);
    const bool bloomActive = settings_.bloomEnabled && bloomStrength > 0.0001f &&
        bloomPipeline_ != VK_NULL_HANDLE && bloomImageA_ != VK_NULL_HANDLE &&
        bloomImageB_ != VK_NULL_HANDLE && bloomExtent_.width > 0 && bloomExtent_.height > 0;
    const bool gradeActive = glm::length(gradeGain_ - glm::vec3(1.0f)) > 1e-4f ||
        std::abs(gradeSaturation_ - 1.0f) > 1e-4f || std::abs(gradeContrast_ - 1.0f) > 1e-4f ||
        gradeLift_ > 1e-4f;
    params.bloomStrength = bloomStrength;
    params.gradeGainR = gradeGain_.r;
    params.gradeGainG = gradeGain_.g;
    params.gradeGainB = gradeGain_.b;
    params.gradeSaturation = gradeSaturation_;
    params.gradeContrast = gradeContrast_;
    params.gradeLift = gradeLift_;
    params.gradePad = 0.0f;
    uint32_t gradeBits = 0u;
    if (settings_.photoGrade == "warm") gradeBits = 1u;
    else if (settings_.photoGrade == "cool") gradeBits = 2u;
    else if (settings_.photoGrade == "film") gradeBits = 3u;
    else if (settings_.photoGrade == "mono") gradeBits = 4u;
    params.flags = (settings_.autoExposure ? kOpticsAutoExposure : 0u) |
                   (settings_.useAgx ? kOpticsAgx : 0u) |
                   (settings_.motionBlur ? kOpticsMotionBlur : 0u) |
                   (settings_.distortion ? kOpticsDistortion : 0u) |
                   (settings_.chromaticAberration ? kOpticsChromatic : 0u) |
                   (settings_.grain ? kOpticsGrain : 0u) |
                   (settings_.vignette ? kOpticsVignette : 0u) |
                   ((settings_.photoMode && settings_.photoDof) ? kOpticsDof : 0u) |
                   (settings_.photoMode ? kOpticsPhotoMode : 0u) |
                   (settings_.photoMode ? ((gradeBits & 7u) << kOpticsGradeShift) : 0u) |
                   (((debugView_ >= 8) ? 0u : (static_cast<uint32_t>(debugView_) & 7u)) << 8u) |
                   ((debugView_ == 8) ? (1u << 7u) : 0u) |
                   ((debugView_ == 9) ? (1u << 18u) : 0u) |
                   ((debugView_ == 10) ? (1u << 19u) : 0u) |
                   (bloomActive ? kOpticsBloom : 0u) |
                   (gradeActive ? kOpticsGrade : 0u);
    std::memcpy(opticsMapped_, &params, sizeof(params));
    checkVk(vmaFlushAllocation(allocator_, opticsAllocation_, 0, VK_WHOLE_SIZE),
        "vmaFlushAllocation (optics)");
    if (!postStateLogged_ || bloomActive != lastLoggedBloom_ ||
        std::abs(bloomStrength - lastLoggedBloomStrength_) > 1e-3f ||
        settings_.gradePreset != lastLoggedGrade_) {
        std::printf("[post] bloom=%s strength=%.3f grade=%s gain=(%.2f,%.2f,%.2f) "
            "sat=%.2f contrast=%.2f lift=%.2f step=%.2f quality=%s\n",
            bloomActive ? "on" : "off", bloomStrength, settings_.gradePreset.c_str(),
            targetGain.r, targetGain.g, targetGain.b, targetSat, targetContrast, targetLift,
            gradeBlend, settings_.qualityMode.c_str());
        postStateLogged_ = true;
        lastLoggedBloom_ = bloomActive;
        lastLoggedBloomStrength_ = bloomStrength;
        lastLoggedGrade_ = settings_.gradePreset;
    }
}

void MeshletRenderer::updateLightingBuffer() {
    if (lightingMapped_ == nullptr) {
        return;
    }
    const float cosElevation = std::cos(weatherLive_.sunElevation);
    GpuLightingParams params{};
    params.sunDirectionX = std::sin(weatherLive_.sunAzimuth) * cosElevation;
    params.sunDirectionY = std::sin(weatherLive_.sunElevation);
    params.sunDirectionZ = std::cos(weatherLive_.sunAzimuth) * cosElevation;
    params.sunIntensity = settings_.sunIntensity;
    params.sunColorR = weatherLive_.sunColor.r;
    params.sunColorG = weatherLive_.sunColor.g;
    params.sunColorB = weatherLive_.sunColor.b;
    params.sunAngularRadius = weatherLive_.sunAngularRadius;
    params.iblIntensity = settings_.iblIntensity;
    params.skyRotation = settings_.skyRotation;
    params.giIntensity = settings_.giIntensity;
    params.rtMaxDistance = settings_.rtMaxDistance;
    params.giSamplesPerPixel = settings_.giSamplesPerPixel;
    params.flags = (settings_.rtShadowsEnabled ? (1u << 0u) : 0u) |
                   (settings_.rtShadowsEnabled ? (1u << 0u) : 0u) |
                   (settings_.giEnabled ? (1u << 1u) : 0u) |
                   (settings_.denoiserEnabled ? (1u << 2u) : 0u) |
                   (settings_.physicalSky ? (1u << 3u) : 0u) |
                   (settings_.hazeEnabled ? (1u << 4u) : 0u) |
                   ((settings_.taaEnabled || dlssRequestedThisFrame_) ? (1u << 5u) : 0u) |
                   (settings_.sharcEnabled ? (1u << 6u) : 0u) |
                   ((debugView_ == 8) ? (1u << 7u) : 0u) |
                   (dlssRrRequestedThisFrame_ ? (1u << 8u) : 0u);
    params.temporalHistoryWeight = settings_.temporalHistoryWeight;
    params.flags |= (settings_.sharcEnabled ? (1u << 6u) : 0u);
    {
        // bit 9: at least one localized impact crack stamp is active, so the
        // ray-traced shadow/GI passes must alpha-test the crack cutout.
        bool anyCrack = false;
        for (const destruction::Graph& dg : destructGraphs_) {
            if (!dg.stamps.empty()) { anyCrack = true; break; }
        }
        if (anyCrack) params.flags |= (1u << 9u);
    }
    params.debugView = static_cast<float>(debugView_);
    params.skyBlend = std::clamp(skyBlend_, 0.0f, 1.0f);
    glm::vec3 skySunDir(params.sunDirectionX, params.sunDirectionY, params.sunDirectionZ);
    if (!settings_.physicalSky) {
        const int activeSkySlot = (skyBlend_ > 0.5f && skySlots_[1].valid) ? 1 : 0;
        if (skySlots_[activeSkySlot].valid && skySlots_[activeSkySlot].meta.valid) {
            const glm::vec3 baked = skySlots_[activeSkySlot].meta.sunDirection;
            if (glm::dot(baked, baked) > 1e-6f) skySunDir = glm::normalize(baked);
        }
    }
    params.skySunDirX = skySunDir.x;
    params.skySunDirY = skySunDir.y;
    params.skySunDirZ = skySunDir.z;
    params.foliageTranslucency = std::clamp(settings_.foliageTranslucency, 0.0f, 1.0f);
    params.fabricSheen = std::clamp(settings_.fabricSheen, 0.0f, 1.0f);
    params.giShadowSampleCount = std::clamp(settings_.giShadowSampleCount, 1.0f, 8.0f);
    params.skyMultiScatter = std::clamp(settings_.skyMultiScatter, 0.0f, 4.0f);
    params.skyDiscIntensity = std::max(settings_.skyDiscIntensity, 0.0f);
    params.denoiserBlend = std::clamp(settings_.denoiserBlend, 0.0f, 1.0f);
    std::memcpy(lightingMapped_, &params, sizeof(params));
    checkVk(vmaFlushAllocation(allocator_, lightingAllocation_, 0, VK_WHOLE_SIZE),
        "vmaFlushAllocation (lighting)");
}

void MeshletRenderer::setIesProfiles(const std::vector<ies::Profile>& profiles) {
    iesProfiles_.assign(profiles.begin(), profiles.end());
    if (static_cast<int>(iesProfiles_.size()) > ies::kMaxProfiles) {
        iesProfiles_.resize(static_cast<size_t>(ies::kMaxProfiles));
    }
    iesProfilesDirty_ = true;
}

int MeshletRenderer::sandboxIesProfileCount() const {
    return static_cast<int>(iesProfiles_.size());
}

std::string MeshletRenderer::sandboxIesProfileName(int slot) const {
    if (slot < 1 || slot > static_cast<int>(iesProfiles_.size())) {
        return std::string();
    }
    return iesProfiles_[static_cast<size_t>(slot - 1)].name;
}

void MeshletRenderer::uploadIesProfiles() {
    iesProfilesDirty_ = false;
    if (iesProfileMapped_ == nullptr) {
        return;
    }
    static_assert(sizeof(ies::GpuBlock) == ies::kGpuBlockBytes, "IES GPU block layout mismatch");
    ies::GpuBlock block;
    ies::packGpuBlock(iesProfiles_, block);
    std::memcpy(iesProfileMapped_, &block, sizeof(block));
    checkVk(vmaFlushAllocation(allocator_, iesProfileAllocation_, 0, VK_WHOLE_SIZE),
        "vmaFlushAllocation (IES profiles)");
}

void MeshletRenderer::updatePointLights() {
    if (pointLightMapped_ == nullptr) {
        return;
    }
    if (iesProfilesDirty_) {
        uploadIesProfiles();
    }
    GpuPointLightBlock block{};
    uint32_t count = 0;
    if (settings_.pointLightsEnabled && settings_.pointLightsAutoAttach && sandboxActive_) {
        const float t = weatherClock_;
        const float intensity = std::max(settings_.pointLightIntensity, 0.0f);
        const float radius = std::max(settings_.pointLightRadius, 0.1f);
        for (size_t i = 0; i < sandboxBodies_.size() && count < kMaxPointLights; ++i) {
            const SandboxBody& body = sandboxBodies_[i];
            if (body.assetId == kInvalidAssetId) {
                continue;
            }
            const AssetRecord* rec = assets_.findAsset(body.assetId);
            if (rec == nullptr) {
                continue;
            }
            std::string lower = rec->name;
            for (char& c : lower) {
                if (c >= 'A' && c <= 'Z') {
                    c = static_cast<char>(c - 'A' + 'a');
                }
            }
            const bool editorLight = lower.rfind("editor_light", 0) == 0;
            const bool emissiveProp = isLightAssetLower(lower) || body.lightLumens > 0.0f ||
                body.lightType != 0;
            if (!emissiveProp) {
                continue;
            }
            if (body.lightExtinguished) {
                continue;
            }
            const int lightType = std::clamp(body.lightType, 0, 2);
            glm::vec3 pos = glm::vec3(body.current[3]) +
                glm::vec3(0.0f, std::max(body.halfExtents.y * 0.4f, 0.05f), 0.0f);
            const float phase = static_cast<float>(i) * 1.37f;
            const float flickerAmt = body.lightFlicker >= 0.0f ? body.lightFlicker
                : settings_.pointLightFlicker;
            float flicker = 1.0f + flickerAmt *
                (0.55f * std::sin(t * 11.3f + phase) +
                 0.35f * std::sin(t * 23.7f + phase * 1.7f) +
                 0.10f * std::sin(t * 37.1f + phase * 0.3f));
            if (lightType == 2) {
                // Fire: tiny position wobble (a few millimetres) plus faster flame flicker.
                pos.x += 0.006f * std::sin(t * 17.3f + phase * 0.7f);
                pos.y += 0.004f * std::sin(t * 23.1f + phase * 1.1f);
                pos.z += 0.006f * std::cos(t * 19.7f + phase * 0.4f);
                flicker *= 1.0f + 0.18f * flickerAmt * std::sin(t * 29.0f + phase * 1.3f);
            }
            GpuPointLight& l = block.lights[count++];
            l.posRadius[0] = pos.x;
            l.posRadius[1] = pos.y;
            l.posRadius[2] = pos.z;
            l.posRadius[3] = body.lightRadius > 0.0f ? body.lightRadius : radius;
            glm::vec3 lightColor(settings_.pointLightColorR, settings_.pointLightColorG,
                settings_.pointLightColorB);
            if (editorLight) {
                lightColor = (lower.find("cool") != std::string::npos)
                    ? glm::vec3(0.72f, 0.84f, 1.0f) : glm::vec3(1.0f, 0.62f, 0.28f);
            }
            if (body.lightKelvin > 100.0f) {
                lightColor = kelvinToRgb(body.lightKelvin);
            }
            float lightIntensity = intensity * (editorLight ? 1.5f : 1.0f);
            if (body.lightLumens > 0.0f) {
                // Photometric calibration: lumens -> luminous intensity (cd), with an
                // artistic exposure scale so a 12 lm candle sits near the old 9-12 level.
                lightIntensity = body.lightLumens * (10.0f / (4.0f * 3.14159265f));
            }
            l.colorIntensity[0] = lightColor.x;
            l.colorIntensity[1] = lightColor.y;
            l.colorIntensity[2] = lightColor.z;
            l.colorIntensity[3] = lightIntensity * std::max(flicker, 0.1f);
            glm::vec3 lightDir(0.0f, -1.0f, 0.0f);
            float cosOuter = 0.0f;
            float cosInner = 1.0f;
            if (lightType == 1) {
                const glm::vec3 localDir = glm::mat3(body.current) * glm::vec3(0.0f, 0.0f, -1.0f);
                const float dlen = glm::length(localDir);
                if (dlen > 1e-5f) lightDir = localDir / dlen;
                const float coneDeg = std::clamp(body.lightConeDeg > 0.5f ? body.lightConeDeg : 35.0f,
                    1.0f, 85.0f);
                cosOuter = std::cos(glm::radians(coneDeg));
                cosInner = std::cos(glm::radians(coneDeg * 0.55f));
            }
            l.dirCone[0] = lightDir.x;
            l.dirCone[1] = lightDir.y;
            l.dirCone[2] = lightDir.z;
            l.dirCone[3] = cosOuter;
            l.params[0] = cosInner;
            l.params[1] = static_cast<float>(lightType);
            l.params[2] = static_cast<float>(std::clamp(body.lightIesProfile, 0, ies::kMaxProfiles));
            l.params[3] = body.lightCastShadow ? 1.0f : 0.0f;
        }
    }
    if (count < kMaxPointLights && settings_.pointLightsEnabled && sandboxActive_) {
        const float t = weatherClock_;
        const float baseIntensity = std::max(settings_.pointLightIntensity, 0.0f);
        const float baseRadius = std::max(settings_.pointLightRadius, 4.0f);
        for (size_t i = 0; i < sandboxBodies_.size() && count < kMaxPointLights; ++i) {
            const SandboxBody& body = sandboxBodies_[i];
            if (!body.burning) {
                continue;
            }
            const float fadeIn = std::clamp(body.burnTime * 1.5f, 0.0f, 1.0f);
            const float fuelFade = 0.35f + 0.65f * std::clamp(body.burnFuel, 0.0f, 1.0f);
            const float phase = static_cast<float>(i) * 2.11f;
            const float flicker = 1.0f + 0.22f * (0.6f * std::sin(t * 13.7f + phase) +
                0.4f * std::sin(t * 29.3f + phase * 1.3f));
            GpuPointLight& l = block.lights[count++];
            l.posRadius[0] = body.current[3].x;
            l.posRadius[1] = body.current[3].y + std::max(body.halfExtents.y * 0.6f, 0.25f);
            l.posRadius[2] = body.current[3].z;
            l.posRadius[3] = baseRadius;
            l.colorIntensity[0] = 1.0f;
            l.colorIntensity[1] = 0.56f;
            l.colorIntensity[2] = 0.22f;
            l.colorIntensity[3] = baseIntensity * 1.6f * fadeIn * fuelFade * std::max(flicker, 0.2f);
            l.params[0] = 1.0f;
            l.params[1] = 2.0f; // fire
            l.params[3] = 1.0f;
        }
    }
    if (count < kMaxPointLights && clashLightPeak_ > 0.0f) {
        const float t = weatherClock_ - clashLightStart_;
        if (t >= 0.0f && t < clashLightDuration_ && clashLightDuration_ > 1e-4f) {
            const float k = 1.0f - t / clashLightDuration_;
            const float fade = k * k;
            GpuPointLight& l = block.lights[count++];
            l.posRadius[0] = clashLightPos_.x;
            l.posRadius[1] = clashLightPos_.y;
            l.posRadius[2] = clashLightPos_.z;
            l.posRadius[3] = 4.5f;
            l.colorIntensity[0] = clashLightColor_.x;
            l.colorIntensity[1] = clashLightColor_.y;
            l.colorIntensity[2] = clashLightColor_.z;
            l.colorIntensity[3] = clashLightPeak_ * fade;
            l.params[0] = 1.0f;
            l.params[1] = 0.0f;
            l.params[3] = 1.0f;
        }
    }
    block.header[0] = static_cast<float>(count);
    block.header[1] = settings_.pointLightShadows ? 1.0f : 0.0f;
    std::memcpy(pointLightMapped_, &block, sizeof(block));
    checkVk(vmaFlushAllocation(allocator_, pointLightAllocation_, 0, VK_WHOLE_SIZE),
        "vmaFlushAllocation (point lights)");
    pointLightActiveCount_ = count;
    if (count != lastPointLightLogged_) {
        lastPointLightLogged_ = count;
        std::printf("[slice5] point lights attached: %u (shadows=%d)\n", count,
            settings_.pointLightShadows ? 1 : 0);
        for (uint32_t i = 0; i < count; ++i) {
            std::printf("[slice5]   light %u pos=(%.2f %.2f %.2f) radius=%.1f intensity=%.2f\n", i,
                block.lights[i].posRadius[0], block.lights[i].posRadius[1],
                block.lights[i].posRadius[2], block.lights[i].posRadius[3],
                block.lights[i].colorIntensity[3]);
        }
    }
}

void MeshletRenderer::invalidateWorldAABB(const glm::vec3& bmin, const glm::vec3& bmax) {
    pendingSharcInvalidations_.push_back({bmin, bmax});
}

void MeshletRenderer::requestLightHistoryReset(const glm::vec3& center, float radius) {
    const float r = std::max(radius, 0.5f);
    invalidateWorldAABB(center - glm::vec3(r), center + glm::vec3(r));
    lightHistoryResetFrames_ = 2;
    std::printf("[light] history reset around (%.2f %.2f %.2f) r=%.2f\n",
        static_cast<double>(center.x), static_cast<double>(center.y), static_cast<double>(center.z),
        static_cast<double>(r));
}

void MeshletRenderer::spawnDustCloud(const glm::vec3& center, float radius, int count, uint32_t tintKind) {
    if (!sandboxActive_ || count <= 0 || dustCapacity_ == 0u) return;
    uint32_t rng = static_cast<uint32_t>(frameCounter_) * 2654435761u ^
        (static_cast<uint32_t>(center.x * 131.0f) << 16u) ^
        (static_cast<uint32_t>(center.z * 71.0f) << 8u) ^ 0x9E3779B9u;
    auto rnd = [&]() -> float {
        rng = rng * 1664525u + 1013904223u;
        return static_cast<float>((rng >> 8u) & 0xFFFFFFu) / 16777216.0f;
    };
    const float r = std::max(radius, 0.4f);
    int spawned = 0;
    float maxLife = 0.0f;
    for (int i = 0; i < count && dustParticles_.size() < dustCapacity_; ++i) {
        const float ang = rnd() * 6.2831853f;
        const float out = 0.25f + rnd() * 1.05f;
        const float up = 0.20f + rnd() * 0.75f;
        const glm::vec3 dir = glm::normalize(glm::vec3(std::cos(ang) * out, up, std::sin(ang) * out));
        const float speed = (0.35f + rnd() * 0.75f) * r;
        DustParticleCpu p;
        p.pos = center + glm::vec3((rnd() - 0.5f) * r * 0.9f,
            (rnd() - 0.5f) * r * 0.7f, (rnd() - 0.5f) * r * 0.9f);
        p.vel = dir * speed;
        p.age = 0.0f;
        p.life = 2.8f + rnd() * 1.6f;
        p.size = (0.11f + rnd() * 0.23f) * std::clamp(r, 0.7f, 1.8f);
        p.alpha = 0.065f + rnd() * 0.065f;
        p.tint = static_cast<float>(tintKind);
        p.settleY = sandboxTerrainHeightAt(p.pos.x, p.pos.z) + 0.03f;
        p.settled = false;
        maxLife = std::max(maxLife, p.life);
        dustParticles_.push_back(p);
        ++spawned;
    }
    if (spawned > 0) {
        std::printf("[dust] spawned %d particles at (%.2f %.2f %.2f) radius=%.2f max_life=%.2fs active=%zu\n",
            spawned, static_cast<double>(center.x), static_cast<double>(center.y),
            static_cast<double>(center.z), static_cast<double>(r), static_cast<double>(maxLife),
            dustParticles_.size());
    }
}

void MeshletRenderer::spawnClashSparks(const glm::vec3& position,
    const glm::vec3& direction, int count) {
    if (!sandboxActive_ || count <= 0 || dustCapacity_ == 0u) return;
    glm::vec3 back(-direction.x, 0.0f, -direction.z);
    const float len = glm::length(back);
    back = len > 1e-4f ? back / len : glm::vec3(0.0f, 0.0f, 1.0f);
    const glm::vec3 tangent(-back.z, 0.0f, back.x);
    uint32_t rng = static_cast<uint32_t>(frameCounter_) * 2654435761u ^
        static_cast<uint32_t>(position.x * 137.0f) ^
        static_cast<uint32_t>(position.z * 73.0f) ^ 0x51ED270Bu;
    auto rnd = [&]() -> float {
        rng = rng * 1664525u + 1013904223u;
        return static_cast<float>((rng >> 8u) & 0xFFFFFFu) / 16777216.0f;
    };
    int spawned = 0;
    for (int i = 0; i < count && dustParticles_.size() < dustCapacity_; ++i) {
        DustParticleCpu p;
        const float side = rnd() * 2.0f - 1.0f;
        glm::vec3 v = back * (1.2f + rnd() * 2.6f) + tangent * (side * 2.2f) +
            glm::vec3(0.0f, 0.8f + rnd() * 2.2f, 0.0f);
        const float speed = 3.0f + rnd() * 4.0f;
        if (glm::length(v) > 1e-4f) v = glm::normalize(v) * speed;
        p.pos = position + glm::vec3((rnd() - 0.5f) * 0.08f, (rnd() - 0.5f) * 0.08f,
            (rnd() - 0.5f) * 0.08f);
        p.vel = v;
        p.age = 0.0f;
        p.life = 0.16f + rnd() * 0.22f;
        p.size = 0.035f + rnd() * 0.045f;
        p.alpha = 1.0f;
        p.tint = 3.0f;
        p.settleY = -1000.0f;
        p.settled = false;
        dustParticles_.push_back(p);
        ++spawned;
    }
    if (spawned > 0) {
        std::printf("[combat] clash sparks %d at (%.2f %.2f %.2f)\n", spawned,
            static_cast<double>(position.x), static_cast<double>(position.y),
            static_cast<double>(position.z));
    }
}

void MeshletRenderer::setClashLight(const glm::vec3& position, const glm::vec3& color,
    float intensity, float duration) {
    clashLightPos_ = position;
    clashLightColor_ = color;
    clashLightPeak_ = std::max(intensity, 0.0f);
    clashLightStart_ = weatherClock_;
    clashLightDuration_ = std::max(duration, 0.02f);
    std::printf("[combat] clash light intensity=%.2f duration=%.2fs at (%.2f %.2f %.2f)\n",
        static_cast<double>(clashLightPeak_), static_cast<double>(clashLightDuration_),
        static_cast<double>(position.x), static_cast<double>(position.y),
        static_cast<double>(position.z));
}

void MeshletRenderer::updateDust(float dt) {
    const bool hadActive = dustActiveCount_ > 0u || !dustParticles_.empty();
    const float h = std::clamp(dt, 0.0f, 0.1f);
    if (h > 0.0f && !dustParticles_.empty()) {
        for (DustParticleCpu& p : dustParticles_) {
            p.age += h;
            if (p.settled) {
                continue;
            }
            const float drag = std::max(0.0f, 1.0f - 1.15f * h);
            p.vel *= drag;
            p.vel.y += (-0.22f + 0.55f * std::exp(-p.age * 2.2f)) * h;
            p.pos += p.vel * h;
            if (p.pos.y <= p.settleY) {
                p.pos.y = p.settleY;
                p.vel = glm::vec3(0.0f);
                p.settled = true;
                p.life = std::min(p.life, p.age + 1.15f);
            }
        }
        dustParticles_.erase(std::remove_if(dustParticles_.begin(), dustParticles_.end(),
            [](const DustParticleCpu& p) { return p.age >= p.life; }), dustParticles_.end());
    }
    uint32_t active = 0u;
    if (dustMapped_ != nullptr) {
        struct DustGpu { glm::vec4 posSize; glm::vec4 params; };
        DustGpu* gpu = static_cast<DustGpu*>(dustMapped_);
        for (const DustParticleCpu& p : dustParticles_) {
            if (active >= dustCapacity_) break;
            const float t = std::clamp(p.age / std::max(p.life, 0.01f), 0.0f, 1.0f);
            const bool spark = p.tint > 2.5f;
            const float fadeIn = spark ? 1.0f : std::clamp(p.age / 0.18f, 0.0f, 1.0f);
            const float fadeOut = spark ? (1.0f - t) :
                (1.0f - std::clamp((t - 0.55f) / 0.45f, 0.0f, 1.0f));
            const float a = p.alpha * fadeIn * fadeOut * (p.settled ? 0.6f : 1.0f);
            if (a <= 0.001f) continue;
            gpu[active].posSize = glm::vec4(p.pos, p.size);
            gpu[active].params = glm::vec4(a, p.tint, t, p.settled ? 1.0f : 0.0f);
            ++active;
        }
        if (dustMapped_ != nullptr && dustActiveCount_ > 0u) {
            // VMA host-coherent mapping needs no flush; nothing else to do.
        }
    }
    dustActiveCount_ = active;
    if (hadActive && dustActiveCount_ == 0u) {
        std::printf("[dust] all particles settled and expired: active 0\n");
    }
}

void MeshletRenderer::destroySharcResources() {
    if (device_ == VK_NULL_HANDLE || allocator_ == VK_NULL_HANDLE) {
        return;
    }
    auto destroyBuffer = [&](VkBuffer& buffer, VmaAllocation& allocation) {
        if (buffer != VK_NULL_HANDLE) {
            vmaDestroyBuffer(allocator_, buffer, allocation);
            buffer = VK_NULL_HANDLE;
            allocation = VK_NULL_HANDLE;
        }
    };
    destroyBuffer(sharcHashBuffer_, sharcHashAllocation_);
    destroyBuffer(sharcAccumBuffer_, sharcAccumAllocation_);
    destroyBuffer(sharcResolvedBuffer_, sharcResolvedAllocation_);
    destroyBuffer(sharcLockBuffer_, sharcLockAllocation_);
    destroyBuffer(sharcParamsBuffer_, sharcParamsAllocation_);
    sharcParamsMapped_ = nullptr;
    sharcHashAddress_ = 0;
    sharcAccumAddress_ = 0;
    sharcResolvedAddress_ = 0;
    sharcLockAddress_ = 0;
    sharcCapacity_ = 0;
}

void MeshletRenderer::ensureSharcCapacity(int capacityPow2) {
    if (device_ == VK_NULL_HANDLE || allocator_ == VK_NULL_HANDLE) {
        return;
    }
    const int clampedPow2 = std::clamp(capacityPow2, 16, 26);
    const uint32_t capacity = 1u << clampedPow2;
    if (capacity == sharcCapacity_ && sharcHashBuffer_ != VK_NULL_HANDLE) {
        return;
    }
    auto destroy = [&](VkBuffer& buffer, VmaAllocation& allocation) {
        if (buffer != VK_NULL_HANDLE) {
            vmaDestroyBuffer(allocator_, buffer, allocation);
            buffer = VK_NULL_HANDLE;
            allocation = VK_NULL_HANDLE;
        }
    };
    destroy(sharcHashBuffer_, sharcHashAllocation_);
    destroy(sharcAccumBuffer_, sharcAccumAllocation_);
    destroy(sharcResolvedBuffer_, sharcResolvedAllocation_);
    auto create = [&](VkDeviceSize size, VkBuffer& buffer, VmaAllocation& allocation,
                      uint64_t& address) {
        VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        info.size = size;
        info.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                     VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT |
                     VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        VmaAllocationCreateInfo allocInfo{};
        allocInfo.usage = VMA_MEMORY_USAGE_AUTO;
        allocInfo.requiredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
        checkVk(vmaCreateBuffer(allocator_, &info, &allocInfo, &buffer, &allocation, nullptr),
            "vmaCreateBuffer (sharc)");
        VkBufferDeviceAddressInfo addressInfo{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO};
        addressInfo.buffer = buffer;
        address = vkGetBufferDeviceAddress(device_, &addressInfo);
    };
    create(static_cast<VkDeviceSize>(capacity) * 8u, sharcHashBuffer_, sharcHashAllocation_, sharcHashAddress_);
    create(static_cast<VkDeviceSize>(capacity) * 16u, sharcAccumBuffer_, sharcAccumAllocation_, sharcAccumAddress_);
    create(static_cast<VkDeviceSize>(capacity) * 16u, sharcResolvedBuffer_, sharcResolvedAllocation_, sharcResolvedAddress_);
    sharcLockAddress_ = 0;
    sharcCapacity_ = capacity;
    sharcNeedsClear_ = true;
    sharcFrameIndex_ = 0;
    std::printf("[sharc] capacity 2^%d (%u elements), 40 B/elem = %.2f MiB%s\n",
        clampedPow2, capacity, static_cast<double>(capacity) * 40.0 / (1024.0 * 1024.0),
        " (64-bit atomics, no lock buffer)");
}

void MeshletRenderer::createSharcResources() {
    if (sharcParamsBuffer_ == VK_NULL_HANDLE) {
        VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        info.size = sizeof(GpuSharcParams);
        info.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        VmaAllocationCreateInfo allocInfo{};
        allocInfo.usage = VMA_MEMORY_USAGE_AUTO;
        allocInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
                          VMA_ALLOCATION_CREATE_MAPPED_BIT;
        allocInfo.requiredFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                  VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        VmaAllocationInfo mappedInfo{};
        checkVk(vmaCreateBuffer(allocator_, &info, &allocInfo,
            &sharcParamsBuffer_, &sharcParamsAllocation_, &mappedInfo), "vmaCreateBuffer (sharc params)");
        sharcParamsMapped_ = mappedInfo.pMappedData;
    }
    ensureSharcCapacity(settings_.sharcCapacityPow2);
}

void MeshletRenderer::updateSharcParamsBuffer() {
    if (sharcParamsMapped_ == nullptr) {
        return;
    }
    GpuSharcParams params{};
    glm::vec3 camPos(0.0f);
    glm::vec3 camPrev(0.0f);
    if (nrdCameraValid_) {
        camPos = glm::vec3(glm::inverse(nrdView_)[3]);
        camPrev = glm::vec3(glm::inverse(nrdPrevView_)[3]);
    }
    params.cameraPos[0] = camPos.x;
    params.cameraPos[1] = camPos.y;
    params.cameraPos[2] = camPos.z;
    params.cameraPosPrev[0] = camPrev.x;
    params.cameraPosPrev[1] = camPrev.y;
    params.cameraPosPrev[2] = camPrev.z;
    params.logarithmBase = 2.0f;
    params.sceneScale = std::max(settings_.sharcSceneScale, 0.01f);
    params.levelBias = settings_.sharcLevelBias;
    params.radianceScale = 1000.0f;
    params.enableAntiFirefly = 1u;
    params.capacity = sharcCapacity_;
    params.staleFrameNumMax = static_cast<uint32_t>(std::clamp(settings_.sharcStaleFrameNumMax, 8, 1024));
    params.accumulationFrameNum = 30u;
    params.frameIndex = sharcFrameIndex_;
    params.sharcEnabled = (settings_.sharcEnabled && settings_.giEnabled && sharcCapacity_ > 0) ? 1u : 0u;
    params.hashEntriesAddress = sharcHashAddress_;
    params.accumulationAddress = sharcAccumAddress_;
    params.resolvedAddress = sharcResolvedAddress_;
    params.lockAddress = sharcLockAddress_;
    params.specularRoughnessGate = settings_.specularRoughnessGate;
    params.subSampleGi = settings_.subSampleGi;
    params.updateTileSize = static_cast<uint32_t>(std::max(settings_.sharcUpdateTileSize, 1));
    std::memcpy(sharcParamsMapped_, &params, sizeof(params));
    checkVk(vmaFlushAllocation(allocator_, sharcParamsAllocation_, 0, VK_WHOLE_SIZE),
        "vmaFlushAllocation (sharc params)");
}

void MeshletRenderer::createWeatherResources() {
    if (device_ == VK_NULL_HANDLE || allocator_ == VK_NULL_HANDLE) {
        return;
    }
    // 32^3 RGBA8 3D LUT image (identity unless a .cube file is configured).
    VkImageCreateInfo lutInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    lutInfo.imageType = VK_IMAGE_TYPE_3D;
    lutInfo.format = VK_FORMAT_R8G8B8A8_UNORM;
    lutInfo.extent = {kLutSize, kLutSize, kLutSize};
    lutInfo.mipLevels = 1;
    lutInfo.arrayLayers = 1;
    lutInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    lutInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    lutInfo.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    lutInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    lutInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VmaAllocationCreateInfo lutAlloc{};
    lutAlloc.usage = VMA_MEMORY_USAGE_AUTO;
    lutAlloc.requiredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    checkVk(vmaCreateImage(allocator_, &lutInfo, &lutAlloc, &lut3DImage_, &lut3DAllocation_, nullptr),
        "vmaCreateImage (lut3d)");
    VkImageViewCreateInfo lutViewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    lutViewInfo.image = lut3DImage_;
    lutViewInfo.viewType = VK_IMAGE_VIEW_TYPE_3D;
    lutViewInfo.format = VK_FORMAT_R8G8B8A8_UNORM;
    lutViewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    checkVk(vkCreateImageView(device_, &lutViewInfo, nullptr, &lut3DView_),
        "vkCreateImageView (lut3d)");

    // Rain particle ring buffer (deterministic wrap-around, updated on GPU).
    createEmptyBuffer(static_cast<VkDeviceSize>(rainParticleCount_) * 32u,
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, rainParticleBuffer_, rainParticleAllocation_);

    // Break dust particles: CPU-simulated particles uploaded to a mapped buffer.
    {
        VkBufferCreateInfo dustInfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        dustInfo.size = static_cast<VkDeviceSize>(dustCapacity_) * 32u;
        dustInfo.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        dustInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        VmaAllocationCreateInfo dustAlloc{};
        dustAlloc.usage = VMA_MEMORY_USAGE_AUTO;
        dustAlloc.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
                          VMA_ALLOCATION_CREATE_MAPPED_BIT;
        dustAlloc.requiredFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                  VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        VmaAllocationInfo dustOut{};
        checkVk(vmaCreateBuffer(allocator_, &dustInfo, &dustAlloc, &dustBuffer_,
            &dustAllocation_, &dustOut), "vmaCreateBuffer (dust)");
        dustMapped_ = dustOut.pMappedData;
        if (dustMapped_ != nullptr) {
            std::memset(dustMapped_, 0, static_cast<size_t>(dustCapacity_) * 32u);
        }
    }

    // Host-visible camera sky-exposure scalar written by the rain-depth pass.
    VkBufferCreateInfo lensInfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    lensInfo.size = 16u;
    lensInfo.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    lensInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VmaAllocationCreateInfo lensAlloc{};
    lensAlloc.usage = VMA_MEMORY_USAGE_AUTO;
    lensAlloc.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
                      VMA_ALLOCATION_CREATE_MAPPED_BIT;
    lensAlloc.requiredFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                              VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    VmaAllocationInfo lensOut{};
    checkVk(vmaCreateBuffer(allocator_, &lensInfo, &lensAlloc, &lensExposureBuffer_,
        &lensExposureAllocation_, &lensOut), "vmaCreateBuffer (lens exposure)");
    lensExposureMapped_ = lensOut.pMappedData;
    if (lensExposureMapped_ != nullptr) {
        std::memset(lensExposureMapped_, 0, 16u);
    }

    refreshLut();
}

void MeshletRenderer::destroyWeatherResources() {
    if (device_ == VK_NULL_HANDLE || allocator_ == VK_NULL_HANDLE) {
        return;
    }
    if (rainParticleBuffer_ != VK_NULL_HANDLE) {
        vmaDestroyBuffer(allocator_, rainParticleBuffer_, rainParticleAllocation_);
        rainParticleBuffer_ = VK_NULL_HANDLE;
        rainParticleAllocation_ = VK_NULL_HANDLE;
    }
    if (dustBuffer_ != VK_NULL_HANDLE) {
        vmaDestroyBuffer(allocator_, dustBuffer_, dustAllocation_);
        dustBuffer_ = VK_NULL_HANDLE;
        dustAllocation_ = VK_NULL_HANDLE;
        dustMapped_ = nullptr;
    }
    if (lensExposureBuffer_ != VK_NULL_HANDLE) {
        vmaDestroyBuffer(allocator_, lensExposureBuffer_, lensExposureAllocation_);
        lensExposureBuffer_ = VK_NULL_HANDLE;
        lensExposureAllocation_ = VK_NULL_HANDLE;
        lensExposureMapped_ = nullptr;
    }
    if (lut3DView_ != VK_NULL_HANDLE) {
        vkDestroyImageView(device_, lut3DView_, nullptr);
        lut3DView_ = VK_NULL_HANDLE;
    }
    if (lut3DImage_ != VK_NULL_HANDLE) {
        vmaDestroyImage(allocator_, lut3DImage_, lut3DAllocation_);
        lut3DImage_ = VK_NULL_HANDLE;
        lut3DAllocation_ = VK_NULL_HANDLE;
    }
    if (lut3DSampler_ != VK_NULL_HANDLE) {
        vkDestroySampler(device_, lut3DSampler_, nullptr);
        lut3DSampler_ = VK_NULL_HANDLE;
    }
    loadedLutPath_.clear();
    lutValid_ = false;
}

void MeshletRenderer::refreshLut() {
    if (lut3DImage_ == VK_NULL_HANDLE) {
        return;
    }
    std::string desired = settings_.weather.lutPath;
    auto trim = [](std::string s) {
        const size_t b = s.find_first_not_of(" \t\r\n");
        if (b == std::string::npos) return std::string();
        const size_t e = s.find_last_not_of(" \t\r\n");
        return s.substr(b, e - b + 1);
    };
    desired = trim(desired);
    if (desired == "none" || desired == "off") {
        desired.clear();
    }
    auto canOpen = [](const std::string& p) {
        std::ifstream f(p);
        return f.good();
    };
    if (!desired.empty() && !canOpen(desired)) {
        const std::string alt = shaderDir_ + "../assets/" + desired;
        if (canOpen(alt)) {
            desired = alt;
        } else if (desired == "weather_grade.cube") {
            desired.clear();
        }
    }
    if (desired.empty() && settings_.weather.lutStrength > 0.0005f) {
        const std::string candidate = shaderDir_ + "../assets/weather_grade.cube";
        if (canOpen(candidate)) {
            desired = candidate;
        }
    }
    uploadLut(desired);
}

void MeshletRenderer::uploadLut(const std::string& path) {
    if (device_ == VK_NULL_HANDLE || lut3DImage_ == VK_NULL_HANDLE) {
        return;
    }
    // The 3D LUT is static until its path changes: skip the rebuild and the
    // queue-idle upload (which used to run every frame because setSettings()
    // calls refreshLut()).
    if (lutValid_ && path == loadedLutPath_) {
        return;
    }
    const uint32_t n = kLutSize;
    std::vector<uint8_t> data(static_cast<size_t>(n) * n * n * 4u);
    for (uint32_t z = 0; z < n; ++z) {
        for (uint32_t y = 0; y < n; ++y) {
            for (uint32_t x = 0; x < n; ++x) {
                const size_t idx = (static_cast<size_t>(z) * n * n + static_cast<size_t>(y) * n + x) * 4u;
                data[idx + 0] = static_cast<uint8_t>(std::lround(255.0f * static_cast<float>(x) / float(n - 1)));
                data[idx + 1] = static_cast<uint8_t>(std::lround(255.0f * static_cast<float>(y) / float(n - 1)));
                data[idx + 2] = static_cast<uint8_t>(std::lround(255.0f * static_cast<float>(z) / float(n - 1)));
                data[idx + 3] = 255u;
            }
        }
    }
    bool loadedFile = false;
    if (!path.empty()) {
        std::ifstream in(path);
        if (in) {
            int srcN = 0;
            std::vector<float> vals;
            std::string line;
            while (std::getline(in, line)) {
                const size_t hash = line.find('#');
                if (hash != std::string::npos) line.resize(hash);
                const size_t first = line.find_first_not_of(" \t\r\n");
                if (first == std::string::npos) continue;
                line = line.substr(first);
                if (line.rfind("LUT_3D_SIZE", 0) == 0) {
                    srcN = std::atoi(line.c_str() + 11);
                    continue;
                }
                if (line.rfind("TITLE", 0) == 0 || line.rfind("DOMAIN_", 0) == 0 ||
                    line.rfind("LUT_", 0) == 0) {
                    continue;
                }
                float r = 0.0f, g = 0.0f, b = 0.0f;
                if (std::sscanf(line.c_str(), "%f %f %f", &r, &g, &b) == 3) {
                    vals.push_back(r);
                    vals.push_back(g);
                    vals.push_back(b);
                }
            }
            const size_t expected = static_cast<size_t>(srcN) * srcN * srcN * 3u;
            if (srcN >= 2 && vals.size() >= expected) {
                auto sampleSrc = [&](int ix, int iy, int iz) -> glm::vec3 {
                    const size_t i = (static_cast<size_t>(iz) * srcN * srcN + static_cast<size_t>(iy) * srcN + ix) * 3u;
                    return glm::vec3(vals[i], vals[i + 1], vals[i + 2]);
                };
                const float scale = 1.0f / float(n - 1);
                for (uint32_t z = 0; z < n; ++z) {
                    for (uint32_t y = 0; y < n; ++y) {
                        for (uint32_t x = 0; x < n; ++x) {
                            const float fx = static_cast<float>(x) * scale * float(srcN - 1);
                            const float fy = static_cast<float>(y) * scale * float(srcN - 1);
                            const float fz = static_cast<float>(z) * scale * float(srcN - 1);
                            const int x0 = std::min(static_cast<int>(fx), srcN - 1);
                            const int y0 = std::min(static_cast<int>(fy), srcN - 1);
                            const int z0 = std::min(static_cast<int>(fz), srcN - 1);
                            const int x1 = std::min(x0 + 1, srcN - 1);
                            const int y1 = std::min(y0 + 1, srcN - 1);
                            const int z1 = std::min(z0 + 1, srcN - 1);
                            const float tx = fx - float(x0);
                            const float ty = fy - float(y0);
                            const float tz = fz - float(z0);
                            const glm::vec3 c000 = sampleSrc(x0, y0, z0);
                            const glm::vec3 c100 = sampleSrc(x1, y0, z0);
                            const glm::vec3 c010 = sampleSrc(x0, y1, z0);
                            const glm::vec3 c110 = sampleSrc(x1, y1, z0);
                            const glm::vec3 c001 = sampleSrc(x0, y0, z1);
                            const glm::vec3 c101 = sampleSrc(x1, y0, z1);
                            const glm::vec3 c011 = sampleSrc(x0, y1, z1);
                            const glm::vec3 c111 = sampleSrc(x1, y1, z1);
                            const glm::vec3 c00 = glm::mix(c000, c100, tx);
                            const glm::vec3 c10 = glm::mix(c010, c110, tx);
                            const glm::vec3 c01 = glm::mix(c001, c101, tx);
                            const glm::vec3 c11 = glm::mix(c011, c111, tx);
                            const glm::vec3 c0 = glm::mix(c00, c10, ty);
                            const glm::vec3 c1 = glm::mix(c01, c11, ty);
                            glm::vec3 c = glm::mix(c0, c1, tz);
                            c = glm::clamp(c, glm::vec3(0.0f), glm::vec3(1.0f));
                            const size_t idx = (static_cast<size_t>(z) * n * n + static_cast<size_t>(y) * n + x) * 4u;
                            data[idx + 0] = static_cast<uint8_t>(std::lround(255.0f * c.r));
                            data[idx + 1] = static_cast<uint8_t>(std::lround(255.0f * c.g));
                            data[idx + 2] = static_cast<uint8_t>(std::lround(255.0f * c.b));
                            data[idx + 3] = 255u;
                        }
                    }
                }
                loadedFile = true;
            } else {
                std::fprintf(stderr, "[weather] LUT parse failed (%s): size=%d values=%zu\n",
                    path.c_str(), srcN, vals.size());
            }
        }
    }

    // Upload via a host-visible staging buffer.
    VkBufferCreateInfo stagingInfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    stagingInfo.size = data.size();
    stagingInfo.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    stagingInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VmaAllocationCreateInfo stagingAlloc{};
    stagingAlloc.usage = VMA_MEMORY_USAGE_AUTO;
    stagingAlloc.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
                         VMA_ALLOCATION_CREATE_MAPPED_BIT;
    VmaAllocationInfo stagingOut{};
    VkBuffer staging = VK_NULL_HANDLE;
    VmaAllocation stagingAllocation = VK_NULL_HANDLE;
    checkVk(vmaCreateBuffer(allocator_, &stagingInfo, &stagingAlloc, &staging, &stagingAllocation, &stagingOut),
        "vmaCreateBuffer (lut staging)");
    std::memcpy(stagingOut.pMappedData, data.data(), data.size());
    checkVk(vmaFlushAllocation(allocator_, stagingAllocation, 0, VK_WHOLE_SIZE),
        "vmaFlushAllocation (lut staging)");

    checkVk(vkQueueWaitIdle(queue_), "vkQueueWaitIdle (lut upload)");
    VkCommandPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    poolInfo.queueFamilyIndex = queueFamily_;
    VkCommandPool pool = VK_NULL_HANDLE;
    checkVk(vkCreateCommandPool(device_, &poolInfo, nullptr, &pool), "vkCreateCommandPool (lut)");
    VkCommandBufferAllocateInfo cmdInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    cmdInfo.commandPool = pool;
    cmdInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cmdInfo.commandBufferCount = 1;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    checkVk(vkAllocateCommandBuffers(device_, &cmdInfo, &cmd), "vkAllocateCommandBuffers (lut)");
    VkCommandBufferBeginInfo beginInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    checkVk(vkBeginCommandBuffer(cmd, &beginInfo), "vkBeginCommandBuffer (lut)");
    imageBarrier(cmd, lut3DImage_, VK_IMAGE_ASPECT_COLOR_BIT,
        VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
        0, VK_ACCESS_TRANSFER_WRITE_BIT);
    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {n, n, n};
    vkCmdCopyBufferToImage(cmd, staging, lut3DImage_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    imageBarrier(cmd, lut3DImage_, VK_IMAGE_ASPECT_COLOR_BIT,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
        VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
    checkVk(vkEndCommandBuffer(cmd), "vkEndCommandBuffer (lut)");
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &cmd;
    checkVk(vkQueueSubmit(queue_, 1, &submit, VK_NULL_HANDLE), "vkQueueSubmit (lut)");
    checkVk(vkQueueWaitIdle(queue_), "vkQueueWaitIdle (lut)");
    vkFreeCommandBuffers(device_, pool, 1, &cmd);
    vkDestroyCommandPool(device_, pool, nullptr);
    vmaDestroyBuffer(allocator_, staging, stagingAllocation);
    loadedLutPath_ = path;
    lutValid_ = true;
    std::printf("[weather] LUT %s (%s, 32^3 RGBA8)\n",
        loadedFile ? path.c_str() : "identity", loadedFile ? "loaded" : "generated");
}

void MeshletRenderer::destroyBuffers() {
    if (allocator_ == VK_NULL_HANDLE) {
        return;
    }
    if (candidateBuffer_ != VK_NULL_HANDLE) vmaDestroyBuffer(allocator_, candidateBuffer_, candidateAllocation_);
    if (meshletIndexBuffer_ != VK_NULL_HANDLE) vmaDestroyBuffer(allocator_, meshletIndexBuffer_, meshletIndexAllocation_);
    if (meshletBuffer_ != VK_NULL_HANDLE) vmaDestroyBuffer(allocator_, meshletBuffer_, meshletAllocation_);
    if (triangleMaterialBuffer_ != VK_NULL_HANDLE) vmaDestroyBuffer(allocator_, triangleMaterialBuffer_, triangleMaterialAllocation_);
    if (prevInstanceBuffer_ != VK_NULL_HANDLE) vmaDestroyBuffer(allocator_, prevInstanceBuffer_, prevInstanceAllocation_);
    if (prevSkinnedPositionsBuffer_ != VK_NULL_HANDLE) {
        vmaDestroyBuffer(allocator_, prevSkinnedPositionsBuffer_, prevSkinnedPositionsAllocation_);
        prevSkinnedPositionsBuffer_ = VK_NULL_HANDLE;
        prevSkinnedPositionsAllocation_ = VK_NULL_HANDLE;
        prevSkinnedPositionsMapped_ = nullptr;
        nextPrevSkinnedBase_ = 0;
    }
    if (instanceBuffer_ != VK_NULL_HANDLE) vmaDestroyBuffer(allocator_, instanceBuffer_, instanceAllocation_);
    if (visibleDrawsBuffer_ != VK_NULL_HANDLE) vmaDestroyBuffer(allocator_, visibleDrawsBuffer_, visibleDrawsAllocation_);
    if (drawCommandsBuffer_ != VK_NULL_HANDLE) vmaDestroyBuffer(allocator_, drawCommandsBuffer_, drawCommandsAllocation_);
    if (drawCountBuffer_ != VK_NULL_HANDLE) vmaDestroyBuffer(allocator_, drawCountBuffer_, drawCountAllocation_);
    if (histogramBuffer_ != VK_NULL_HANDLE) vmaDestroyBuffer(allocator_, histogramBuffer_, histogramAllocation_);
    if (exposureBuffer_ != VK_NULL_HANDLE) vmaDestroyBuffer(allocator_, exposureBuffer_, exposureAllocation_);
    if (opticsBuffer_ != VK_NULL_HANDLE) vmaDestroyBuffer(allocator_, opticsBuffer_, opticsAllocation_);
    if (lightingBuffer_ != VK_NULL_HANDLE) vmaDestroyBuffer(allocator_, lightingBuffer_, lightingAllocation_);
    if (pointLightBuffer_ != VK_NULL_HANDLE) vmaDestroyBuffer(allocator_, pointLightBuffer_, pointLightAllocation_);
    pointLightBuffer_ = VK_NULL_HANDLE;
    pointLightAllocation_ = VK_NULL_HANDLE;
    pointLightMapped_ = nullptr;
    if (iesProfileBuffer_ != VK_NULL_HANDLE) vmaDestroyBuffer(allocator_, iesProfileBuffer_, iesProfileAllocation_);
    iesProfileBuffer_ = VK_NULL_HANDLE;
    iesProfileAllocation_ = VK_NULL_HANDLE;
    iesProfileMapped_ = nullptr;
    candidateBuffer_ = VK_NULL_HANDLE;
    candidateMapped_ = nullptr;
    meshletMapped_ = nullptr;
    instanceMapped_ = nullptr;
    prevInstanceMapped_ = nullptr;
    triangleMaterialMapped_ = nullptr;
    meshletIndexBuffer_ = meshletBuffer_ = instanceBuffer_ = VK_NULL_HANDLE;
    triangleMaterialBuffer_ = VK_NULL_HANDLE;
    prevInstanceBuffer_ = VK_NULL_HANDLE;
    visibleDrawsBuffer_ = drawCommandsBuffer_ = drawCountBuffer_ = VK_NULL_HANDLE;
    histogramBuffer_ = exposureBuffer_ = opticsBuffer_ = VK_NULL_HANDLE;
    lightingBuffer_ = VK_NULL_HANDLE;
    candidateAllocation_ = VK_NULL_HANDLE;
    meshletIndexAllocation_ = meshletAllocation_ = instanceAllocation_ = VK_NULL_HANDLE;
    triangleMaterialAllocation_ = VK_NULL_HANDLE;
    prevInstanceAllocation_ = VK_NULL_HANDLE;
    visibleDrawsAllocation_ = drawCommandsAllocation_ = drawCountAllocation_ = VK_NULL_HANDLE;
    histogramAllocation_ = exposureAllocation_ = opticsAllocation_ = VK_NULL_HANDLE;
    lightingAllocation_ = VK_NULL_HANDLE;
    drawCountMapped_ = nullptr;
    exposureMapped_ = nullptr;
    opticsMapped_ = nullptr;
    lightingMapped_ = nullptr;
}

VkExtent2D MeshletRenderer::desiredRenderExtent(VkExtent2D outputExtent) const {
    if (outputExtent.width == 0 || outputExtent.height == 0) {
        return outputExtent;
    }
    const bool dlssRequested = (settings_.dlssEnabled ||
        (!settings_.dlssPreset.empty() && settings_.dlssPreset != "off")) && dlssRuntime().ready();
    if (!dlssRequested) {
        // Adaptive internal pixel budget for the non-DLSS path: outputs above the
        // budget (4K = 8.3 MP) render the lighting pipeline at ~budget pixels and
        // are Catmull-Rom upscaled to the output, so 60 fps holds with DLSS off.
        // TAA must be on because taaOutImage_ is the upscale source.
        if (!settings_.taaEnabled ||
            (!(settings_.spatialPixelBudgetMp > 0.0f) && !(settings_.spatialRenderScale > 0.0f))) {
            return outputExtent;
        }
        const double px = static_cast<double>(outputExtent.width) * outputExtent.height;
        float scale = settings_.spatialRenderScale;
        if (!(scale > 0.0f)) {
            const double budget = static_cast<double>(settings_.spatialPixelBudgetMp) * 1.0e6;
            scale = (px > budget && px > 0.0) ? static_cast<float>(std::sqrt(budget / px)) : 1.0f;
        }
        scale = std::clamp(scale, 0.35f, 1.0f);
        if (scale > 0.999f) {
            return outputExtent;
        }
        uint32_t rw = static_cast<uint32_t>(std::lround(outputExtent.width * scale));
        uint32_t rh = static_cast<uint32_t>(std::lround(outputExtent.height * scale));
        rw = std::clamp(rw, 64u, outputExtent.width);
        rh = std::clamp(rh, 64u, outputExtent.height);
        return VkExtent2D{rw, rh};
    }
    const std::string preset = (!settings_.dlssPreset.empty() && settings_.dlssPreset != "off")
        ? settings_.dlssPreset : std::string("dlaa");
    uint32_t rw = outputExtent.width;
    uint32_t rh = outputExtent.height;
    const bool rrRequested = settings_.dlssRayReconstruction && dlssRuntime().rayReconstructionReady();
    const bool sized = rrRequested
        ? dlssRuntime().rayReconstructionOptimalRenderSize(outputExtent.width, outputExtent.height,
              preset, rw, rh)
        : dlssRuntime().optimalRenderSize(outputExtent.width, outputExtent.height, preset, rw, rh);
    if (!sized) {
        return outputExtent;
    }
    rw = std::clamp(rw, 1u, outputExtent.width);
    rh = std::clamp(rh, 1u, outputExtent.height);
    return VkExtent2D{rw, rh};
}

VkFormat MeshletRenderer::dlssDepthFormat() const {
    return kDepthFormat;
}

uint32_t MeshletRenderer::dlssDepthUsage() const {
    return VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
        VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
}

VkFormat MeshletRenderer::dlssMvecFormat() const {
    return kDlssMvecFormat;
}

uint32_t MeshletRenderer::dlssMvecUsage() const {
    return VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
        VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
}

void MeshletRenderer::createTargets(VkExtent2D extent, VkFormat swapchainFormat) {
    outputExtent_ = extent;
    renderExtent_ = desiredRenderExtent(extent);
    extent_ = renderExtent_;
    swapchainFormat_ = swapchainFormat;
    const VkExtent2D renderExtent = renderExtent_;
    const VkExtent2D outputExtent = outputExtent_;
    const bool dlssExtentActive = (settings_.dlssEnabled ||
        (!settings_.dlssPreset.empty() && settings_.dlssPreset != "off")) && dlssRuntime().ready();
    spatialUpscaleActive_ = !dlssExtentActive &&
        (renderExtent.width != outputExtent.width || renderExtent.height != outputExtent.height);
    if (spatialUpscaleActive_) {
        std::printf("[scale] spatial upscale: %ux%u -> %ux%u (Catmull-Rom, DLSS off, %.3fx)\n",
            renderExtent.width, renderExtent.height, outputExtent.width, outputExtent.height,
            static_cast<float>(renderExtent.width) / static_cast<float>(std::max(outputExtent.width, 1u)));
    }
    if (renderExtent.width != outputExtent.width || renderExtent.height != outputExtent.height) {
        std::printf("[dlss] render scale: %ux%u -> %ux%u (%s, %.3fx)\n",
            renderExtent.width, renderExtent.height, outputExtent.width, outputExtent.height,
            settings_.dlssPreset.c_str(),
            static_cast<float>(renderExtent.width) / static_cast<float>(std::max(outputExtent.width, 1u)));
    }

    createImage(allocator_, kVisibilityFormat,
        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
        renderExtent, 1, visibilityImage_, visibilityAllocation_);
    visibilityView_ = createImageView(device_, visibilityImage_, kVisibilityFormat,
        VK_IMAGE_ASPECT_COLOR_BIT, 0, 1);

    createImage(allocator_, kHdrFormat,
        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
        renderExtent, 1, hdrImage_, hdrAllocation_);
    hdrView_ = createImageView(device_, hdrImage_, kHdrFormat, VK_IMAGE_ASPECT_COLOR_BIT, 0, 1);

    // Dedicated depth buffer for the first-person viewmodel overlay pass.
    createImage(allocator_, kDepthFormat, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
        outputExtent, 1, viewmodelDepthImage_, viewmodelDepthAllocation_);
    viewmodelDepthView_ = createImageView(device_, viewmodelDepthImage_, kDepthFormat,
        VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1);

    // Temporal / denoiser-ready G-buffer outputs from the resolve pass.
    // NRD's temporal stabilization binds IN_MV as a read-write storage image,
    // so the motion target must be storage-capable and stay in GENERAL.
    createImage(allocator_, kMotionFormat,
        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
            VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
        renderExtent, 1, motionImage_, motionAllocation_);
    motionView_ = createImageView(device_, motionImage_, kMotionFormat, VK_IMAGE_ASPECT_COLOR_BIT, 0, 1);
    createImage(allocator_, kViewZFormat,
        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
            VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
        renderExtent, 1, viewZImage_, viewZAllocation_);
    viewZView_ = createImageView(device_, viewZImage_, kViewZFormat, VK_IMAGE_ASPECT_COLOR_BIT, 0, 1);
    createImage(allocator_, kNormalRoughFormat,
        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
            VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
        renderExtent, 1, normalRoughImage_, normalRoughAllocation_);
    normalRoughView_ = createImageView(device_, normalRoughImage_, kNormalRoughFormat,
        VK_IMAGE_ASPECT_COLOR_BIT, 0, 1);
    createImage(allocator_, kAlbedoMetalFormat,
        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
        renderExtent, 1, albedoMetalImage_, albedoMetalAllocation_);
    albedoMetalView_ = createImageView(device_, albedoMetalImage_, kAlbedoMetalFormat,
        VK_IMAGE_ASPECT_COLOR_BIT, 0, 1);
    createImage(allocator_, kGiDiffuseFormat,
        VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
        renderExtent, 1, giDiffuseImage_, giDiffuseAllocation_);
    giDiffuseView_ = createImageView(device_, giDiffuseImage_, kGiDiffuseFormat,
        VK_IMAGE_ASPECT_COLOR_BIT, 0, 1);
    createImage(allocator_, kGiSpecularFormat,
        VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
        renderExtent, 1, giSpecularImage_, giSpecularAllocation_);
    giSpecularView_ = createImageView(device_, giSpecularImage_, kGiSpecularFormat,
        VK_IMAGE_ASPECT_COLOR_BIT, 0, 1);
    createImage(allocator_, kSunShadowFormat,
        VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
        renderExtent, 1, sunShadowImage_, sunShadowAllocation_);
    sunShadowView_ = createImageView(device_, sunShadowImage_, kSunShadowFormat,
        VK_IMAGE_ASPECT_COLOR_BIT, 0, 1);
    createImage(allocator_, kCompositeFormat,
        VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
            VK_IMAGE_USAGE_TRANSFER_DST_BIT,
        renderExtent, 1, compositeImage_, compositeAllocation_);
    compositeView_ = createImageView(device_, compositeImage_, kCompositeFormat,
        VK_IMAGE_ASPECT_COLOR_BIT, 0, 1);
    createImage(allocator_, kNrdNormalRoughFormat,
        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
        renderExtent, 1, nrdNormalRoughImage_, nrdNormalRoughAllocation_);
    nrdNormalRoughView_ = createImageView(device_, nrdNormalRoughImage_, kNrdNormalRoughFormat,
        VK_IMAGE_ASPECT_COLOR_BIT, 0, 1);
    const VkImageUsageFlags nrdStorageUsage =
        VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    createImage(allocator_, kNrdPackFormat, nrdStorageUsage,
        renderExtent, 1, nrdDiffInputImage_, nrdDiffInputAllocation_);
    nrdDiffInputView_ = createImageView(device_, nrdDiffInputImage_, kNrdPackFormat,
        VK_IMAGE_ASPECT_COLOR_BIT, 0, 1);
    createImage(allocator_, kNrdPackFormat, nrdStorageUsage,
        renderExtent, 1, nrdSpecInputImage_, nrdSpecInputAllocation_);
    nrdSpecInputView_ = createImageView(device_, nrdSpecInputImage_, kNrdPackFormat,
        VK_IMAGE_ASPECT_COLOR_BIT, 0, 1);
    createImage(allocator_, kNrdPenumbraFormat, nrdStorageUsage,
        renderExtent, 1, nrdPenumbraImage_, nrdPenumbraAllocation_);
    nrdPenumbraView_ = createImageView(device_, nrdPenumbraImage_, kNrdPenumbraFormat,
        VK_IMAGE_ASPECT_COLOR_BIT, 0, 1);
    createImage(allocator_, kNrdPackFormat, nrdStorageUsage,
        renderExtent, 1, nrdDiffOutImage_, nrdDiffOutAllocation_);
    nrdDiffOutView_ = createImageView(device_, nrdDiffOutImage_, kNrdPackFormat,
        VK_IMAGE_ASPECT_COLOR_BIT, 0, 1);
    createImage(allocator_, kNrdPackFormat, nrdStorageUsage,
        renderExtent, 1, nrdSpecOutImage_, nrdSpecOutAllocation_);
    nrdSpecOutView_ = createImageView(device_, nrdSpecOutImage_, kNrdPackFormat,
        VK_IMAGE_ASPECT_COLOR_BIT, 0, 1);
    createImage(allocator_, kNrdShadowFormat, nrdStorageUsage,
        renderExtent, 1, nrdShadowOutImage_, nrdShadowOutAllocation_);
    nrdShadowOutView_ = createImageView(device_, nrdShadowOutImage_, kNrdShadowFormat,
        VK_IMAGE_ASPECT_COLOR_BIT, 0, 1);
    // TAA targets live at the render extent; with spatial upscaling the TAA
    // output is the upscale source (not a DLSS destination), so it is allocated
    // at render resolution and history copies stay inside it.
    const VkExtent2D taaExtent = spatialUpscaleActive_ ? renderExtent : outputExtent;
    createImage(allocator_, kHdrFormat,
        VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
            VK_IMAGE_USAGE_TRANSFER_DST_BIT,
        taaExtent, 1, taaOutImage_, taaOutAllocation_);
    taaOutView_ = createImageView(device_, taaOutImage_, kHdrFormat, VK_IMAGE_ASPECT_COLOR_BIT, 0, 1);
    createImage(allocator_, kHdrFormat,
        VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
        taaExtent, 1, taaHistoryImage_, taaHistoryAllocation_);
    taaHistoryView_ = createImageView(device_, taaHistoryImage_, kHdrFormat,
        VK_IMAGE_ASPECT_COLOR_BIT, 0, 1);
    // DLSS motion vectors: compact RG16F copy of motionImage_.xy.
    createImage(allocator_, kDlssMvecFormat,
        VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
            VK_IMAGE_USAGE_TRANSFER_DST_BIT,
        renderExtent, 1, dlssMvecImage_, dlssMvecAllocation_);
    dlssMvecView_ = createImageView(device_, dlssMvecImage_, kDlssMvecFormat,
        VK_IMAGE_ASPECT_COLOR_BIT, 0, 1);
    // DLSS Ray Reconstruction guides (written by the GI pass each frame).
    const VkImageUsageFlags rrGuideUsage =
        VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    createImage(allocator_, kRrAlbedoFormat, rrGuideUsage,
        renderExtent, 1, rrDiffuseAlbedoImage_, rrDiffuseAlbedoAllocation_);
    rrDiffuseAlbedoView_ = createImageView(device_, rrDiffuseAlbedoImage_, kRrAlbedoFormat,
        VK_IMAGE_ASPECT_COLOR_BIT, 0, 1);
    createImage(allocator_, kRrAlbedoFormat, rrGuideUsage,
        renderExtent, 1, rrSpecularAlbedoImage_, rrSpecularAlbedoAllocation_);
    rrSpecularAlbedoView_ = createImageView(device_, rrSpecularAlbedoImage_, kRrAlbedoFormat,
        VK_IMAGE_ASPECT_COLOR_BIT, 0, 1);
    createImage(allocator_, kRrHitDistanceFormat, rrGuideUsage,
        renderExtent, 1, rrSpecHitDistanceImage_, rrSpecHitDistanceAllocation_);
    rrSpecHitDistanceView_ = createImageView(device_, rrSpecHitDistanceImage_, kRrHitDistanceFormat,
        VK_IMAGE_ASPECT_COLOR_BIT, 0, 1);
    // Bloom chain: quarter output resolution A/B pair (downsample + separable gaussian).
    bloomExtent_.width = std::max(1u, outputExtent.width / 4u);
    bloomExtent_.height = std::max(1u, outputExtent.height / 4u);
    const VkImageUsageFlags bloomUsage =
        VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    createImage(allocator_, kHdrFormat, bloomUsage, bloomExtent_, 1, bloomImageA_, bloomAllocationA_);
    bloomViewA_ = createImageView(device_, bloomImageA_, kHdrFormat, VK_IMAGE_ASPECT_COLOR_BIT, 0, 1);
    createImage(allocator_, kHdrFormat, bloomUsage, bloomExtent_, 1, bloomImageB_, bloomAllocationB_);
    bloomViewB_ = createImageView(device_, bloomImageB_, kHdrFormat, VK_IMAGE_ASPECT_COLOR_BIT, 0, 1);

    // Weather: camera-centered overhead rain-depth map + post-TAA rain buffer.
    const VkExtent2D rainExtent{rainMapResolution_, rainMapResolution_};
    createImage(allocator_, VK_FORMAT_R32_SFLOAT,
        VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
        rainExtent, 1, rainDepthImage_, rainDepthAllocation_);
    rainDepthView_ = createImageView(device_, rainDepthImage_, VK_FORMAT_R32_SFLOAT,
        VK_IMAGE_ASPECT_COLOR_BIT, 0, 1);
    createImage(allocator_, kHdrFormat,
        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
            VK_IMAGE_USAGE_TRANSFER_DST_BIT,
        outputExtent, 1, rainHdrImage_, rainHdrAllocation_);
    rainHdrView_ = createImageView(device_, rainHdrImage_, kHdrFormat,
        VK_IMAGE_ASPECT_COLOR_BIT, 0, 1);

    // Slice 5: half-resolution volumetric raw + ping-pong history and neural mask.
    // froxelGridX/Y scale the volumetric grid relative to 64x64 (default 32 = half res).
    const uint32_t froxelGridX = static_cast<uint32_t>(std::clamp(settings_.froxelGridX, 16, 128));
    const uint32_t froxelGridY = static_cast<uint32_t>(std::clamp(settings_.froxelGridY, 16, 128));
    volExtent_.width = std::max(1u, (renderExtent.width * froxelGridX) / 64u);
    volExtent_.height = std::max(1u, (renderExtent.height * froxelGridY) / 64u);
    const VkImageUsageFlags volUsage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
        VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    createImage(allocator_, kVolFormat, volUsage, volExtent_, 1, volRawImage_, volRawAllocation_);
    volRawView_ = createImageView(device_, volRawImage_, kVolFormat, VK_IMAGE_ASPECT_COLOR_BIT, 0, 1);
    createImage(allocator_, kVolFormat, volUsage, volExtent_, 1, volHistAImage_, volHistAAllocation_);
    volHistAView_ = createImageView(device_, volHistAImage_, kVolFormat, VK_IMAGE_ASPECT_COLOR_BIT, 0, 1);
    createImage(allocator_, kVolFormat, volUsage, volExtent_, 1, volHistBImage_, volHistBAllocation_);
    volHistBView_ = createImageView(device_, volHistBImage_, kVolFormat, VK_IMAGE_ASPECT_COLOR_BIT, 0, 1);
    createImage(allocator_, kNeuralMaskFormat,
        VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
        renderExtent, 1, neuralMaskImage_, neuralMaskAllocation_);
    neuralMaskView_ = createImageView(device_, neuralMaskImage_, kNeuralMaskFormat,
        VK_IMAGE_ASPECT_COLOR_BIT, 0, 1);
    volHistoryParity_ = 0;
    volHistoryValid_ = false;
    lastVolumetricActive_ = false;

    const uint32_t maxDim = std::max(renderExtent.width, renderExtent.height);
    hiZMipCount_ = 0;
    for (uint32_t d = maxDim; d > 0; d >>= 1) {
        ++hiZMipCount_;
    }
    hiZMipCount_ = std::min(std::max(hiZMipCount_, 1u), kMaxHiZMips);
    createImage(allocator_, VK_FORMAT_R32_SFLOAT,
        VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT,
        renderExtent, hiZMipCount_, hiZImage_, hiZAllocation_);
    hiZFullView_ = createImageView(device_, hiZImage_, VK_FORMAT_R32_SFLOAT,
        VK_IMAGE_ASPECT_COLOR_BIT, 0, hiZMipCount_);
    hiZViews_.reserve(hiZMipCount_);
    for (uint32_t m = 0; m < hiZMipCount_; ++m) {
        hiZViews_.push_back(createImageView(device_, hiZImage_, VK_FORMAT_R32_SFLOAT,
            VK_IMAGE_ASPECT_COLOR_BIT, m, 1));
    }

    // Put the Hi-Z image into GENERAL once so storage writes and sampling can use it.
    {
        VkCommandPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        poolInfo.queueFamilyIndex = queueFamily_;
        VkCommandPool pool = VK_NULL_HANDLE;
        checkVk(vkCreateCommandPool(device_, &poolInfo, nullptr, &pool), "vkCreateCommandPool (meshlet init)");
        VkCommandBufferAllocateInfo cmdInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        cmdInfo.commandPool = pool;
        cmdInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        cmdInfo.commandBufferCount = 1;
        VkCommandBuffer cmd = VK_NULL_HANDLE;
        checkVk(vkAllocateCommandBuffers(device_, &cmdInfo, &cmd), "vkAllocateCommandBuffers (meshlet init)");
        VkCommandBufferBeginInfo beginInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        checkVk(vkBeginCommandBuffer(cmd, &beginInfo), "vkBeginCommandBuffer (meshlet init)");
        imageBarrier(cmd, hiZImage_, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
            VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
            0, 0, 0, VK_REMAINING_MIP_LEVELS);
        imageBarrier(cmd, taaOutImage_, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
            VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
            0, 0, 0, 1);
        imageBarrier(cmd, taaHistoryImage_, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
            VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
            0, 0, 0, 1);
        imageBarrier(cmd, rainDepthImage_, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
            VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
            0, VK_ACCESS_TRANSFER_WRITE_BIT, 0, 1);
        VkClearColorValue rainClear{};
        rainClear.float32[0] = -10000.0f;
        rainClear.float32[1] = 0.0f;
        rainClear.float32[2] = 0.0f;
        rainClear.float32[3] = 1.0f;
        VkImageSubresourceRange rainRange{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdClearColorImage(cmd, rainDepthImage_, VK_IMAGE_LAYOUT_GENERAL, &rainClear, 1, &rainRange);
        imageBarrier(cmd, rainHdrImage_, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
            0, 0, 0, 1);
        const VkImage storageImages[13] = {
            giDiffuseImage_, giSpecularImage_, sunShadowImage_, compositeImage_,
            nrdDiffInputImage_, nrdSpecInputImage_, nrdPenumbraImage_,
            nrdDiffOutImage_, nrdSpecOutImage_, nrdShadowOutImage_,
            rrDiffuseAlbedoImage_, rrSpecularAlbedoImage_, rrSpecHitDistanceImage_};
        for (VkImage image : storageImages) {
            imageBarrier(cmd, image, VK_IMAGE_ASPECT_COLOR_BIT,
                VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
                VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                0, 0, 0, 1);
        }
        const VkImage volImages[4] = {volRawImage_, volHistAImage_, volHistBImage_, neuralMaskImage_};
        VkClearColorValue volClear{};
        const VkImageSubresourceRange volRange{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        for (VkImage image : volImages) {
            imageBarrier(cmd, image, VK_IMAGE_ASPECT_COLOR_BIT,
                VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
                VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                0, VK_ACCESS_TRANSFER_WRITE_BIT, 0, 1);
            vkCmdClearColorImage(cmd, image, VK_IMAGE_LAYOUT_GENERAL, &volClear, 1, &volRange);
        }
        memoryBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
        checkVk(vkEndCommandBuffer(cmd), "vkEndCommandBuffer (meshlet init)");
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.commandBufferCount = 1;
        submit.pCommandBuffers = &cmd;
        checkVk(vkQueueSubmit(queue_, 1, &submit, VK_NULL_HANDLE), "vkQueueSubmit (meshlet init)");
        checkVk(vkQueueWaitIdle(queue_), "vkQueueWaitIdle (meshlet init)");
        vkFreeCommandBuffers(device_, pool, 1, &cmd);
        vkDestroyCommandPool(device_, pool, nullptr);
    }

    if (nrd_.initialized()) {
        nrd_.resize(renderExtent.width, renderExtent.height);
    }
    createDescriptorSet();
    createPipelines();

    const double rainDepthMiB = static_cast<double>(rainMapResolution_) * rainMapResolution_ * 4.0 / (1024.0 * 1024.0);
    const double rainHdrMiB = static_cast<double>(extent.width) * extent.height * 8.0 / (1024.0 * 1024.0);
    const double rainParticleMiB = static_cast<double>(rainParticleCount_) * 32.0 / (1024.0 * 1024.0);
    const double lutMiB = static_cast<double>(kLutSize) * kLutSize * kLutSize * 4.0 / (1024.0 * 1024.0);
    std::printf("[weather] resources: rainDepth %ux%u R32F %.2f MiB, rainHdr %ux%u RGBA16F %.2f MiB, "
        "rainParticles %u x 32 B %.2f MiB, LUT 32^3 RGBA8 %.3f MiB, total additive %.2f MiB\n",
        rainMapResolution_, rainMapResolution_, rainDepthMiB, extent.width, extent.height, rainHdrMiB,
        rainParticleCount_, rainParticleMiB, lutMiB,
        rainDepthMiB + rainHdrMiB + rainParticleMiB + lutMiB);
}

void MeshletRenderer::destroyTargets() {
    destroyPipelines();
    if (device_ == VK_NULL_HANDLE) {
        return;
    }
    if (descriptorPool_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorPool(device_, descriptorPool_, nullptr);
        descriptorPool_ = VK_NULL_HANDLE;
        descriptorSet_ = VK_NULL_HANDLE;
    }
    for (VkImageView view : hiZViews_) {
        vkDestroyImageView(device_, view, nullptr);
    }
    hiZViews_.clear();
    if (hiZFullView_ != VK_NULL_HANDLE) {
        vkDestroyImageView(device_, hiZFullView_, nullptr);
        hiZFullView_ = VK_NULL_HANDLE;
    }
    if (hiZImage_ != VK_NULL_HANDLE) {
        vmaDestroyImage(allocator_, hiZImage_, hiZAllocation_);
        hiZImage_ = VK_NULL_HANDLE;
        hiZAllocation_ = VK_NULL_HANDLE;
    }
    auto destroyTarget = [&](VkImage& image, VmaAllocation& allocation, VkImageView& view) {
        if (view != VK_NULL_HANDLE) {
            vkDestroyImageView(device_, view, nullptr);
            view = VK_NULL_HANDLE;
        }
        if (image != VK_NULL_HANDLE) {
            vmaDestroyImage(allocator_, image, allocation);
            image = VK_NULL_HANDLE;
            allocation = VK_NULL_HANDLE;
        }
    };
    destroyTarget(albedoMetalImage_, albedoMetalAllocation_, albedoMetalView_);
    destroyTarget(giDiffuseImage_, giDiffuseAllocation_, giDiffuseView_);
    destroyTarget(giSpecularImage_, giSpecularAllocation_, giSpecularView_);
    destroyTarget(sunShadowImage_, sunShadowAllocation_, sunShadowView_);
    destroyTarget(compositeImage_, compositeAllocation_, compositeView_);
    destroyTarget(nrdNormalRoughImage_, nrdNormalRoughAllocation_, nrdNormalRoughView_);
    destroyTarget(nrdDiffInputImage_, nrdDiffInputAllocation_, nrdDiffInputView_);
    destroyTarget(nrdSpecInputImage_, nrdSpecInputAllocation_, nrdSpecInputView_);
    destroyTarget(nrdPenumbraImage_, nrdPenumbraAllocation_, nrdPenumbraView_);
    destroyTarget(nrdDiffOutImage_, nrdDiffOutAllocation_, nrdDiffOutView_);
    destroyTarget(nrdSpecOutImage_, nrdSpecOutAllocation_, nrdSpecOutView_);
    destroyTarget(nrdShadowOutImage_, nrdShadowOutAllocation_, nrdShadowOutView_);
    destroyTarget(rrDiffuseAlbedoImage_, rrDiffuseAlbedoAllocation_, rrDiffuseAlbedoView_);
    destroyTarget(rrSpecularAlbedoImage_, rrSpecularAlbedoAllocation_, rrSpecularAlbedoView_);
    destroyTarget(rrSpecHitDistanceImage_, rrSpecHitDistanceAllocation_, rrSpecHitDistanceView_);
    destroyTarget(bloomImageA_, bloomAllocationA_, bloomViewA_);
    destroyTarget(bloomImageB_, bloomAllocationB_, bloomViewB_);
    bloomExtent_ = {0, 0};
    if (hdrView_ != VK_NULL_HANDLE) {
        vkDestroyImageView(device_, hdrView_, nullptr);
        hdrView_ = VK_NULL_HANDLE;
    }
    if (hdrImage_ != VK_NULL_HANDLE) {
        vmaDestroyImage(allocator_, hdrImage_, hdrAllocation_);
        hdrImage_ = VK_NULL_HANDLE;
        hdrAllocation_ = VK_NULL_HANDLE;
    }
    if (normalRoughView_ != VK_NULL_HANDLE) {
        vkDestroyImageView(device_, normalRoughView_, nullptr);
        normalRoughView_ = VK_NULL_HANDLE;
    }
    if (normalRoughImage_ != VK_NULL_HANDLE) {
        vmaDestroyImage(allocator_, normalRoughImage_, normalRoughAllocation_);
        normalRoughImage_ = VK_NULL_HANDLE;
        normalRoughAllocation_ = VK_NULL_HANDLE;
    }
    if (taaHistoryView_ != VK_NULL_HANDLE) {
        vkDestroyImageView(device_, taaHistoryView_, nullptr);
        taaHistoryView_ = VK_NULL_HANDLE;
    }
    if (taaHistoryImage_ != VK_NULL_HANDLE) {
        vmaDestroyImage(allocator_, taaHistoryImage_, taaHistoryAllocation_);
        taaHistoryImage_ = VK_NULL_HANDLE;
        taaHistoryAllocation_ = VK_NULL_HANDLE;
    }
    if (taaOutView_ != VK_NULL_HANDLE) {
        vkDestroyImageView(device_, taaOutView_, nullptr);
        taaOutView_ = VK_NULL_HANDLE;
    }
    if (taaOutImage_ != VK_NULL_HANDLE) {
        vmaDestroyImage(allocator_, taaOutImage_, taaOutAllocation_);
        taaOutImage_ = VK_NULL_HANDLE;
        taaOutAllocation_ = VK_NULL_HANDLE;
    }
    destroyTarget(dlssMvecImage_, dlssMvecAllocation_, dlssMvecView_);
    destroyTarget(rainDepthImage_, rainDepthAllocation_, rainDepthView_);
    destroyTarget(rainHdrImage_, rainHdrAllocation_, rainHdrView_);
    destroyTarget(volRawImage_, volRawAllocation_, volRawView_);
    destroyTarget(volHistAImage_, volHistAAllocation_, volHistAView_);
    destroyTarget(volHistBImage_, volHistBAllocation_, volHistBView_);
    destroyTarget(neuralMaskImage_, neuralMaskAllocation_, neuralMaskView_);
    destroyTarget(viewmodelDepthImage_, viewmodelDepthAllocation_, viewmodelDepthView_);
    volHistoryValid_ = false;
    lastVolumetricActive_ = false;
    volExtent_ = {0, 0};
    if (viewZView_ != VK_NULL_HANDLE) {
        vkDestroyImageView(device_, viewZView_, nullptr);
        viewZView_ = VK_NULL_HANDLE;
    }
    if (viewZImage_ != VK_NULL_HANDLE) {
        vmaDestroyImage(allocator_, viewZImage_, viewZAllocation_);
        viewZImage_ = VK_NULL_HANDLE;
        viewZAllocation_ = VK_NULL_HANDLE;
    }
    if (motionView_ != VK_NULL_HANDLE) {
        vkDestroyImageView(device_, motionView_, nullptr);
        motionView_ = VK_NULL_HANDLE;
    }
    if (motionImage_ != VK_NULL_HANDLE) {
        vmaDestroyImage(allocator_, motionImage_, motionAllocation_);
        motionImage_ = VK_NULL_HANDLE;
        motionAllocation_ = VK_NULL_HANDLE;
    }
    if (visibilityView_ != VK_NULL_HANDLE) {
        vkDestroyImageView(device_, visibilityView_, nullptr);
        visibilityView_ = VK_NULL_HANDLE;
    }
    if (visibilityImage_ != VK_NULL_HANDLE) {
        vmaDestroyImage(allocator_, visibilityImage_, visibilityAllocation_);
        visibilityImage_ = VK_NULL_HANDLE;
        visibilityAllocation_ = VK_NULL_HANDLE;
    }
}

void MeshletRenderer::createDescriptorSet() {
    VkDescriptorPoolSize sizes[4] = {
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 24},
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 32},
        {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, kMaxHiZMips + 18},
        {VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1},
    };
    VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    poolInfo.maxSets = 1;
    poolInfo.poolSizeCount = 4;
    poolInfo.pPoolSizes = sizes;
    checkVk(vkCreateDescriptorPool(device_, &poolInfo, nullptr, &descriptorPool_),
        "vkCreateDescriptorPool (meshlet)");

    VkDescriptorSetAllocateInfo allocInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    allocInfo.descriptorPool = descriptorPool_;
    allocInfo.descriptorSetCount = 1;
    allocInfo.pSetLayouts = &setLayout_;
    checkVk(vkAllocateDescriptorSets(device_, &allocInfo, &descriptorSet_),
        "vkAllocateDescriptorSets (meshlet)");

    VkDescriptorBufferInfo bufferInfos[16]{};
    VkBuffer buffers[16] = {
        vertexBuffer_, meshletIndexBuffer_, meshletBuffer_, instanceBuffer_,
        visibleDrawsBuffer_, drawCommandsBuffer_, drawCountBuffer_,
        histogramBuffer_, exposureBuffer_, opticsBuffer_, lightingBuffer_,
        triangleMaterialBuffer_, prevInstanceBuffer_, sharcParamsBuffer_,
        rainParticleBuffer_, lensExposureBuffer_
    };
    for (int i = 0; i < 16; ++i) {
        bufferInfos[i].buffer = buffers[i];
        bufferInfos[i].offset = 0;
        bufferInfos[i].range = VK_WHOLE_SIZE;
    }

    VkDescriptorImageInfo hiZInfo{nearestSampler_, hiZFullView_, VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorImageInfo depthInfo{nearestSampler_, depthView_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo visInfo{nearestSampler_, visibilityView_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo hdrInfo{nearestSampler_, hdrView_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo hiZFullInfo{nearestSampler_, hiZFullView_, VK_IMAGE_LAYOUT_GENERAL};
    const SkySlot& skySlotA = skySlots_[0];
    const SkySlot& skySlotB = skySlots_[1].valid ? skySlots_[1] : skySlots_[0];
    VkDescriptorImageInfo envCubeInfo{cubeSampler_, skySlotA.envCubeView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo irradianceInfo{cubeSampler_, skySlotA.irradianceView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo prefilterInfo{cubeSampler_, skySlotA.prefilterCubeView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo envCubeInfoB{cubeSampler_, skySlotB.envCubeView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo irradianceInfoB{cubeSampler_, skySlotB.irradianceView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo prefilterInfoB{cubeSampler_, skySlotB.prefilterCubeView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo brdfInfo{lutSampler_, brdfLutView_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo motionInfo{nearestSampler_, motionView_, VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorImageInfo viewZInfo{nearestSampler_, viewZView_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo normalRoughInfo{nearestSampler_, normalRoughView_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo taaHistoryInfo{nearestSampler_, taaHistoryView_, VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorImageInfo taaOutInfo{VK_NULL_HANDLE, taaOutView_, VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorImageInfo taaTexInfo{nearestSampler_, taaOutView_, VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorImageInfo albedoMetalInfo{nearestSampler_, albedoMetalView_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo giDiffuseInfo{nearestSampler_, giDiffuseView_, VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorImageInfo giSpecularInfo{nearestSampler_, giSpecularView_, VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorImageInfo compositeInfo{nearestSampler_, compositeView_, VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorImageInfo compositeStorage{VK_NULL_HANDLE, compositeView_, VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorImageInfo giDiffuseStorage{VK_NULL_HANDLE, giDiffuseView_, VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorImageInfo giSpecStorage{VK_NULL_HANDLE, giSpecularView_, VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorImageInfo sunShadowStorage{VK_NULL_HANDLE, sunShadowView_, VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorImageInfo nrdDiffOutInfo{nearestSampler_, nrdDiffOutView_, VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorImageInfo nrdSpecOutInfo{nearestSampler_, nrdSpecOutView_, VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorImageInfo nrdDiffInputStorage{VK_NULL_HANDLE, nrdDiffInputView_, VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorImageInfo nrdSpecInputStorage{VK_NULL_HANDLE, nrdSpecInputView_, VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorImageInfo nrdPenumbraStorage{VK_NULL_HANDLE, nrdPenumbraView_, VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorImageInfo rainDepthStorage{VK_NULL_HANDLE, rainDepthView_, VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorImageInfo rainHdrInfo{nearestSampler_, rainHdrView_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo lut3DInfo{lut3DSampler_, lut3DView_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorBufferInfo pointLightInfo{pointLightBuffer_, 0, VK_WHOLE_SIZE};
    VkDescriptorBufferInfo iesProfileInfo{iesProfileBuffer_, 0, VK_WHOLE_SIZE};
    VkDescriptorImageInfo volRawInfo{nearestSampler_, volRawView_, VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorImageInfo volRawStorage{VK_NULL_HANDLE, volRawView_, VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorImageInfo volHistAInfo{nearestSampler_, volHistAView_, VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorImageInfo volHistBInfo{nearestSampler_, volHistBView_, VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorImageInfo volHistAStorage{VK_NULL_HANDLE, volHistAView_, VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorImageInfo volHistBStorage{VK_NULL_HANDLE, volHistBView_, VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorImageInfo neuralMaskStorage{VK_NULL_HANDLE, neuralMaskView_, VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorImageInfo rrDiffAlbedoStorage{VK_NULL_HANDLE, rrDiffuseAlbedoView_, VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorImageInfo rrSpecAlbedoStorage{VK_NULL_HANDLE, rrSpecularAlbedoView_, VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorImageInfo rrSpecHitStorage{VK_NULL_HANDLE, rrSpecHitDistanceView_, VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorImageInfo bloomAStorage{VK_NULL_HANDLE, bloomViewA_, VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorImageInfo bloomBStorage{VK_NULL_HANDLE, bloomViewB_, VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorImageInfo bloomSampledInfo{lutSampler_, bloomViewA_, VK_IMAGE_LAYOUT_GENERAL};
    std::array<VkDescriptorImageInfo, kMaxHiZMips> hiZOutInfos{};
    for (uint32_t m = 0; m < kMaxHiZMips; ++m) {
        hiZOutInfos[m].sampler = VK_NULL_HANDLE;
        hiZOutInfos[m].imageView = (m < hiZViews_.size()) ? hiZViews_[m] : hiZViews_[0];
        hiZOutInfos[m].imageLayout = VK_IMAGE_LAYOUT_GENERAL;
    }

    std::array<VkWriteDescriptorSet, 76> writes{};
    VkDescriptorBufferInfo candidateInfo{candidateBuffer_, 0, VK_WHOLE_SIZE};
    uint32_t writeCount = 0;
    auto addBufferWrite = [&](uint32_t binding, VkDescriptorBufferInfo* info) {
        VkWriteDescriptorSet& w = writes[writeCount++];
        w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w.dstSet = descriptorSet_;
        w.dstBinding = binding;
        w.descriptorCount = 1;
        w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        w.pBufferInfo = info;
    };
    auto addImageWrite = [&](uint32_t binding, VkDescriptorImageInfo* info, VkDescriptorType type) {
        VkWriteDescriptorSet& w = writes[writeCount++];
        w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w.dstSet = descriptorSet_;
        w.dstBinding = binding;
        w.descriptorCount = 1;
        w.descriptorType = type;
        w.pImageInfo = info;
    };
    for (uint32_t i = 0; i < 7; ++i) {
        addBufferWrite(i, &bufferInfos[i]);
    }
    addImageWrite(8, &hiZInfo, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
    {
        VkWriteDescriptorSet& w = writes[writeCount++];
        w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w.dstSet = descriptorSet_;
        w.dstBinding = 9;
        w.descriptorCount = kMaxHiZMips;
        w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        w.pImageInfo = hiZOutInfos.data();
    }
    addImageWrite(10, &depthInfo, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
    addImageWrite(11, &visInfo, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
    // Binding 12 is the denoise/tonemap input chain: it now points at the
    // composite target while the raw resolve output stays on binding 31.
    addImageWrite(12, &compositeInfo, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
    addImageWrite(13, &hiZFullInfo, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
    addImageWrite(14, &envCubeInfo, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
    addImageWrite(15, &irradianceInfo, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
    addImageWrite(16, &prefilterInfo, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
    addImageWrite(17, &brdfInfo, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
    addBufferWrite(19, &bufferInfos[7]);
    addBufferWrite(20, &bufferInfos[8]);
    addBufferWrite(21, &bufferInfos[9]);
    addBufferWrite(22, &bufferInfos[10]);
    addBufferWrite(23, &bufferInfos[11]);
    addBufferWrite(24, &bufferInfos[12]);
    addImageWrite(25, &motionInfo, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
    addImageWrite(26, &viewZInfo, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
    addImageWrite(27, &normalRoughInfo, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
    addImageWrite(28, &taaHistoryInfo, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
    addImageWrite(29, &taaOutInfo, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE);
    addImageWrite(30, &taaTexInfo, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
    addImageWrite(31, &hdrInfo, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
    addImageWrite(32, &albedoMetalInfo, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
    addImageWrite(33, &giDiffuseInfo, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
    addImageWrite(34, &giSpecularInfo, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
    addImageWrite(36, &compositeStorage, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE);
    addImageWrite(37, &giDiffuseStorage, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE);
    addImageWrite(38, &giSpecStorage, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE);
    addImageWrite(39, &sunShadowStorage, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE);
    addImageWrite(40, &nrdDiffOutInfo, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
    addImageWrite(41, &nrdSpecOutInfo, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
    addImageWrite(44, &nrdDiffInputStorage, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE);
    addImageWrite(45, &nrdSpecInputStorage, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE);
    addImageWrite(46, &nrdPenumbraStorage, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE);
    addBufferWrite(47, &bufferInfos[13]);
    addImageWrite(48, &rainDepthStorage, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE);
    addBufferWrite(49, &bufferInfos[14]);
    addImageWrite(50, &rainHdrInfo, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
    addImageWrite(51, &lut3DInfo, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
    addBufferWrite(52, &bufferInfos[15]);
    addBufferWrite(53, &candidateInfo);
    addBufferWrite(54, &pointLightInfo);
    addBufferWrite(74, &iesProfileInfo);
    addImageWrite(55, &volRawStorage, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE);
    addImageWrite(56, &volHistAInfo, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
    addImageWrite(57, &volHistBInfo, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
    addImageWrite(58, &volHistAStorage, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE);
    addImageWrite(59, &volHistBStorage, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE);
    addImageWrite(60, &volRawInfo, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
    addImageWrite(61, &neuralMaskStorage, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE);
    addImageWrite(68, &rrDiffAlbedoStorage, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE);
    addImageWrite(69, &rrSpecAlbedoStorage, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE);
    addImageWrite(70, &rrSpecHitStorage, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE);
    addImageWrite(71, &bloomAStorage, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE);
    addImageWrite(72, &bloomBStorage, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE);
    addImageWrite(73, &bloomSampledInfo, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
    VkDescriptorImageInfo equirectSkyInfo{equirectSampler_, skySlotA.equirectView,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    addImageWrite(62, &equirectSkyInfo, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
    addImageWrite(63, &envCubeInfoB, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
    addImageWrite(64, &irradianceInfoB, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
    addImageWrite(65, &prefilterInfoB, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
    VkDescriptorImageInfo equirectSkyInfoB{equirectSampler_, skySlotB.equirectView,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    addImageWrite(66, &equirectSkyInfoB, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
    VkDescriptorBufferInfo dustInfo{dustBuffer_, 0, VK_WHOLE_SIZE};
    addBufferWrite(67, &dustInfo);
    if (prevSkinnedPositionsBuffer_ == VK_NULL_HANDLE) {
        VmaAllocationInfo prevPosInfo{};
        createEmptyBuffer(
            static_cast<VkDeviceSize>(kPrevSkinnedPositionCapacity) * sizeof(glm::vec4),
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
            prevSkinnedPositionsBuffer_, prevSkinnedPositionsAllocation_, &prevPosInfo,
            VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
                VMA_ALLOCATION_CREATE_MAPPED_BIT);
        prevSkinnedPositionsMapped_ = prevPosInfo.pMappedData;
        nextPrevSkinnedBase_ = 0;
    }
    VkDescriptorBufferInfo prevSkinnedPosInfo{prevSkinnedPositionsBuffer_, 0, VK_WHOLE_SIZE};
    addBufferWrite(7, &prevSkinnedPosInfo);
    {
        VkWriteDescriptorSetAccelerationStructureKHR asWrite{
            VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR};
        VkAccelerationStructureKHR asToBind = sandboxActive_ ? accelManager_.tlas() : tlas_;
        asWrite.accelerationStructureCount = 1;
        asWrite.pAccelerationStructures = &asToBind;
        VkWriteDescriptorSet& w = writes[writeCount++];
        w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w.pNext = &asWrite;
        w.dstSet = descriptorSet_;
        w.dstBinding = 18;
        w.descriptorCount = 1;
        w.descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
        vkUpdateDescriptorSets(device_, writeCount, writes.data(), 0, nullptr);
        return;
    }
}

void MeshletRenderer::createPipelines() {
    const VkShaderModule cullModule = createShaderModule(device_, shaderDir_ + "cull.comp.spv");
    const VkShaderModule hiZModule = createShaderModule(device_, shaderDir_ + "hiz_build.comp.spv");
    const VkShaderModule exposureHistogramModule = createShaderModule(device_, shaderDir_ + "exposure_histogram.comp.spv");
    const VkShaderModule exposureAdaptModule = createShaderModule(device_, shaderDir_ + "exposure_adapt.comp.spv");
    const VkShaderModule taaModule = createShaderModule(device_, shaderDir_ + "taa.comp.spv");
    const VkShaderModule dlssMvecModule = createShaderModule(device_, shaderDir_ + "dlss_mvec.comp.spv");
    const VkShaderModule giModule = createShaderModule(device_, shaderDir_ + "gi.comp.spv");
    const VkShaderModule compositeModule = createShaderModule(device_, shaderDir_ + "composite.comp.spv");
    const VkShaderModule bloomModule = createShaderModule(device_, shaderDir_ + "bloom.comp.spv");
    const VkShaderModule volumetricModule = createShaderModule(device_, shaderDir_ + "volumetric.comp.spv");
    const VkShaderModule volumetricTemporalModule = createShaderModule(device_, shaderDir_ + "volumetric_temporal.comp.spv");
    const VkShaderModule neuralMaskModule = createShaderModule(device_, shaderDir_ + "neural_mask.comp.spv");
    const VkShaderModule sharcUpdateModule = createShaderModule(device_, shaderDir_ + "sharc_update.comp.spv");
    const VkShaderModule sharcResolveModule = createShaderModule(device_, shaderDir_ + "sharc_resolve.comp.spv");
    const VkShaderModule sharcInvalidateModule = createShaderModule(device_, shaderDir_ + "sharc_invalidate.comp.spv");
    const VkShaderModule rainDepthModule = createShaderModule(device_, shaderDir_ + "rain_depth.comp.spv");
    const VkShaderModule rainUpdateModule = createShaderModule(device_, shaderDir_ + "rain_update.comp.spv");
    const VkShaderModule rainVert = createShaderModule(device_, shaderDir_ + "rain.vert.spv");
    const VkShaderModule rainFrag = createShaderModule(device_, shaderDir_ + "rain.frag.spv");
    const VkShaderModule dustVert = createShaderModule(device_, shaderDir_ + "dust.vert.spv");
    const VkShaderModule dustFrag = createShaderModule(device_, shaderDir_ + "dust.frag.spv");
    const VkShaderModule visibilityVert = createShaderModule(device_, shaderDir_ + "visibility.vert.spv");
    const VkShaderModule visibilityFrag = createShaderModule(device_, shaderDir_ + "visibility.frag.spv");
    const VkShaderModule resolveVert = createShaderModule(device_, shaderDir_ + "resolve.vert.spv");
    const VkShaderModule resolveFrag = createShaderModule(device_, shaderDir_ + "resolve.frag.spv");
    const VkShaderModule tonemapVert = createShaderModule(device_, shaderDir_ + "tonemap.vert.spv");
    const VkShaderModule tonemapFrag = createShaderModule(device_, shaderDir_ + "tonemap.frag.spv");
    const VkShaderModule upscaleFrag = createShaderModule(device_, shaderDir_ + "upscale.frag.spv");
    const VkShaderModule viewmodelVert = createShaderModule(device_, shaderDir_ + "viewmodel.vert.spv");
    const VkShaderModule viewmodelFrag = createShaderModule(device_, shaderDir_ + "viewmodel.frag.spv");

    VkDescriptorSetLayout setLayouts[2] = {bindlessLayout_, setLayout_};

    VkPipelineLayoutCreateInfo graphicsLayoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    graphicsLayoutInfo.setLayoutCount = 2;
    graphicsLayoutInfo.pSetLayouts = setLayouts;
    checkVk(vkCreatePipelineLayout(device_, &graphicsLayoutInfo, nullptr, &graphicsLayout_),
        "vkCreatePipelineLayout (graphics)");

    // Viewmodel overlay layout: same descriptor sets as the resolve/visibility
    // pipelines (bindless materials + FrameUBO) plus push constants for the
    // camera-anchored model matrix and material index.
    {
        VkPushConstantRange viewmodelPush{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 80};
        VkPipelineLayoutCreateInfo viewmodelInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        viewmodelInfo.setLayoutCount = 2;
        viewmodelInfo.pSetLayouts = setLayouts;
        viewmodelInfo.pushConstantRangeCount = 1;
        viewmodelInfo.pPushConstantRanges = &viewmodelPush;
        checkVk(vkCreatePipelineLayout(device_, &viewmodelInfo, nullptr, &viewmodelLayout_),
            "vkCreatePipelineLayout (viewmodel)");
    }

    VkPushConstantRange computePush{VK_SHADER_STAGE_COMPUTE_BIT, 0, 32};
    VkPipelineLayoutCreateInfo computeLayoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    computeLayoutInfo.setLayoutCount = 2;
    computeLayoutInfo.pSetLayouts = setLayouts;
    computeLayoutInfo.pushConstantRangeCount = 1;
    computeLayoutInfo.pPushConstantRanges = &computePush;
    checkVk(vkCreatePipelineLayout(device_, &computeLayoutInfo, nullptr, &computeLayout_),
        "vkCreatePipelineLayout (compute)");

    VkVertexInputBindingDescription binding{};
    binding.binding = 0;
    binding.stride = sizeof(Vertex);
    binding.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
    VkVertexInputAttributeDescription visibilityAttributes[2]{};
    visibilityAttributes[0].location = 0;
    visibilityAttributes[0].binding = 0;
    visibilityAttributes[0].format = VK_FORMAT_R32G32B32_SFLOAT;
    visibilityAttributes[0].offset = offsetof(Vertex, position);
    visibilityAttributes[1].location = 2;
    visibilityAttributes[1].binding = 0;
    visibilityAttributes[1].format = VK_FORMAT_R32G32_SFLOAT;
    visibilityAttributes[1].offset = offsetof(Vertex, uv);
    VkPipelineVertexInputStateCreateInfo vertexInput{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    vertexInput.vertexBindingDescriptionCount = 1;
    vertexInput.pVertexBindingDescriptions = &binding;
    vertexInput.vertexAttributeDescriptionCount = 2;
    vertexInput.pVertexAttributeDescriptions = visibilityAttributes;

    VkPipelineVertexInputStateCreateInfo emptyVertexInput{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};

    auto createGraphics = [&](VkShaderModule vert, VkShaderModule frag,
                              const VkPipelineVertexInputStateCreateInfo* vertexInputState,
                              const VkFormat* colorFormats, uint32_t colorCount,
                              VkFormat depthFormat, bool depthTest,
                              VkColorComponentFlags writeMask, bool blend = false) -> VkPipeline {
        VkPipelineShaderStageCreateInfo stages[2]{};
        stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
        stages[0].module = vert;
        stages[0].pName = "main";
        stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
        stages[1].module = frag;
        stages[1].pName = "main";

        VkPipelineInputAssemblyStateCreateInfo inputAssembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        inputAssembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

        VkPipelineViewportStateCreateInfo viewportState{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        viewportState.viewportCount = 1;
        viewportState.scissorCount = 1;

        VkPipelineRasterizationStateCreateInfo rasterization{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        rasterization.polygonMode = VK_POLYGON_MODE_FILL;
        rasterization.cullMode = VK_CULL_MODE_NONE;
        rasterization.frontFace = VK_FRONT_FACE_CLOCKWISE;
        rasterization.lineWidth = 1.0f;

        VkPipelineMultisampleStateCreateInfo multisample{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

        VkPipelineDepthStencilStateCreateInfo depthStencil{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        depthStencil.depthTestEnable = depthTest ? VK_TRUE : VK_FALSE;
        depthStencil.depthWriteEnable = depthTest ? VK_TRUE : VK_FALSE;
        depthStencil.depthCompareOp = VK_COMPARE_OP_LESS;

        VkPipelineColorBlendAttachmentState blendAttachments[8]{};
        for (uint32_t i = 0; i < colorCount && i < 8; ++i) {
            blendAttachments[i].blendEnable = blend ? VK_TRUE : VK_FALSE;
            blendAttachments[i].colorWriteMask = writeMask;
            if (blend) {
                blendAttachments[i].srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
                blendAttachments[i].dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
                blendAttachments[i].colorBlendOp = VK_BLEND_OP_ADD;
                blendAttachments[i].srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
                blendAttachments[i].dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
                blendAttachments[i].alphaBlendOp = VK_BLEND_OP_ADD;
            }
        }
        VkPipelineColorBlendStateCreateInfo colorBlend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        colorBlend.attachmentCount = colorCount;
        colorBlend.pAttachments = blendAttachments;

        VkDynamicState dynamicStates[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dynamicState{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        dynamicState.dynamicStateCount = 2;
        dynamicState.pDynamicStates = dynamicStates;

        VkPipelineRenderingCreateInfo renderingInfo{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
        renderingInfo.colorAttachmentCount = colorCount;
        renderingInfo.pColorAttachmentFormats = colorFormats;
        renderingInfo.depthAttachmentFormat = depthFormat;

        VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        info.pNext = &renderingInfo;
        info.stageCount = 2;
        info.pStages = stages;
        info.pVertexInputState = vertexInputState;
        info.pInputAssemblyState = &inputAssembly;
        info.pViewportState = &viewportState;
        info.pRasterizationState = &rasterization;
        info.pMultisampleState = &multisample;
        info.pDepthStencilState = &depthStencil;
        info.pColorBlendState = &colorBlend;
        info.pDynamicState = &dynamicState;
        info.layout = graphicsLayout_;
        info.renderPass = VK_NULL_HANDLE;

        VkPipeline pipeline = VK_NULL_HANDLE;
        checkVk(vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline),
            "vkCreateGraphicsPipelines (meshlet)");
        return pipeline;
    };

    auto createCompute = [&](VkShaderModule module) -> VkPipeline {
        VkComputePipelineCreateInfo info{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        info.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        info.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
        info.stage.module = module;
        info.stage.pName = "main";
        info.layout = computeLayout_;
        VkPipeline pipeline = VK_NULL_HANDLE;
        checkVk(vkCreateComputePipelines(device_, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline),
            "vkCreateComputePipelines (meshlet)");
        return pipeline;
    };

    cullPipeline_ = createCompute(cullModule);
    hiZBuildPipeline_ = createCompute(hiZModule);
    exposureHistogramPipeline_ = createCompute(exposureHistogramModule);
    exposureAdaptPipeline_ = createCompute(exposureAdaptModule);
    taaPipeline_ = createCompute(taaModule);
    // DLSS motion-vector pack pass has its own tiny descriptor set. If the
    // shader is missing, DLSS simply stays on the native TAA fallback.
    if (dlssMvecModule != VK_NULL_HANDLE) {
        VkDescriptorSetLayoutBinding dlssBindings[2]{};
        dlssBindings[0].binding = 0;
        dlssBindings[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        dlssBindings[0].descriptorCount = 1;
        dlssBindings[0].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
        dlssBindings[1].binding = 1;
        dlssBindings[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        dlssBindings[1].descriptorCount = 1;
        dlssBindings[1].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
        VkDescriptorSetLayoutCreateInfo dlssSetInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        dlssSetInfo.bindingCount = 2;
        dlssSetInfo.pBindings = dlssBindings;
        checkVk(vkCreateDescriptorSetLayout(device_, &dlssSetInfo, nullptr, &dlssMvecSetLayout_),
            "vkCreateDescriptorSetLayout (dlss mvec)");
        VkPipelineLayoutCreateInfo dlssLayoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        dlssLayoutInfo.setLayoutCount = 1;
        dlssLayoutInfo.pSetLayouts = &dlssMvecSetLayout_;
        checkVk(vkCreatePipelineLayout(device_, &dlssLayoutInfo, nullptr, &dlssMvecPipelineLayout_),
            "vkCreatePipelineLayout (dlss mvec)");
        VkComputePipelineCreateInfo dlssPipeInfo{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        dlssPipeInfo.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        dlssPipeInfo.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
        dlssPipeInfo.stage.module = dlssMvecModule;
        dlssPipeInfo.stage.pName = "main";
        dlssPipeInfo.layout = dlssMvecPipelineLayout_;
        checkVk(vkCreateComputePipelines(device_, VK_NULL_HANDLE, 1, &dlssPipeInfo, nullptr,
            &dlssMvecPipeline_), "vkCreateComputePipelines (dlss mvec)");
        VkDescriptorPoolSize dlssPoolSizes[2]{};
        dlssPoolSizes[0].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        dlssPoolSizes[0].descriptorCount = 1;
        dlssPoolSizes[1].type = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        dlssPoolSizes[1].descriptorCount = 1;
        VkDescriptorPoolCreateInfo dlssPoolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        dlssPoolInfo.maxSets = 1;
        dlssPoolInfo.poolSizeCount = 2;
        dlssPoolInfo.pPoolSizes = dlssPoolSizes;
        checkVk(vkCreateDescriptorPool(device_, &dlssPoolInfo, nullptr, &dlssMvecPool_),
            "vkCreateDescriptorPool (dlss mvec)");
        VkDescriptorSetAllocateInfo dlssAllocInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        dlssAllocInfo.descriptorPool = dlssMvecPool_;
        dlssAllocInfo.descriptorSetCount = 1;
        dlssAllocInfo.pSetLayouts = &dlssMvecSetLayout_;
        checkVk(vkAllocateDescriptorSets(device_, &dlssAllocInfo, &dlssMvecSet_),
            "vkAllocateDescriptorSets (dlss mvec)");
        VkDescriptorImageInfo dlssMotionInfo{nearestSampler_, motionView_, VK_IMAGE_LAYOUT_GENERAL};
        VkDescriptorImageInfo dlssMvecInfo{VK_NULL_HANDLE, dlssMvecView_, VK_IMAGE_LAYOUT_GENERAL};
        VkWriteDescriptorSet dlssWrites[2]{};
        dlssWrites[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        dlssWrites[0].dstSet = dlssMvecSet_;
        dlssWrites[0].dstBinding = 0;
        dlssWrites[0].descriptorCount = 1;
        dlssWrites[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        dlssWrites[0].pImageInfo = &dlssMotionInfo;
        dlssWrites[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        dlssWrites[1].dstSet = dlssMvecSet_;
        dlssWrites[1].dstBinding = 1;
        dlssWrites[1].descriptorCount = 1;
        dlssWrites[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        dlssWrites[1].pImageInfo = &dlssMvecInfo;
        vkUpdateDescriptorSets(device_, 2, dlssWrites, 0, nullptr);
    }
    giPipeline_ = createCompute(giModule);
    compositePipeline_ = createCompute(compositeModule);
    if (bloomModule != VK_NULL_HANDLE) {
        bloomPipeline_ = createCompute(bloomModule);
    }
    volumetricPipeline_ = createCompute(volumetricModule);
    volumetricTemporalPipeline_ = createCompute(volumetricTemporalModule);
    neuralMaskPipeline_ = createCompute(neuralMaskModule);
    sharcUpdatePipeline_ = createCompute(sharcUpdateModule);
    sharcResolvePipeline_ = createCompute(sharcResolveModule);
    sharcInvalidatePipeline_ = createCompute(sharcInvalidateModule);
    rainDepthPipeline_ = createCompute(rainDepthModule);
    rainParticlePipeline_ = createCompute(rainUpdateModule);
    const VkFormat visFormats[1] = {kVisibilityFormat};
    const VkFormat resolveFormats[6] = {kHdrFormat, kMotionFormat, kViewZFormat, kNormalRoughFormat,
        kAlbedoMetalFormat, kNrdNormalRoughFormat};
    const VkFormat tonemapFormats[1] = {swapchainFormat_};
    const VkFormat rainFormats[1] = {kHdrFormat};
    visibilityPipeline_ = createGraphics(visibilityVert, visibilityFrag, &vertexInput,
        visFormats, 1, kDepthFormat, true,
        VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT);
    resolvePipeline_ = createGraphics(resolveVert, resolveFrag, &emptyVertexInput,
        resolveFormats, 6, VK_FORMAT_UNDEFINED, false,
        VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
            VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT);
    tonemapPipeline_ = createGraphics(tonemapVert, tonemapFrag, &emptyVertexInput,
        tonemapFormats, 1, VK_FORMAT_UNDEFINED, false,
        VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
            VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT);
    rainPipeline_ = createGraphics(rainVert, rainFrag, &emptyVertexInput,
        rainFormats, 1, VK_FORMAT_UNDEFINED, false,
        VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
            VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT, true);
    dustPipeline_ = createGraphics(dustVert, dustFrag, &emptyVertexInput,
        rainFormats, 1, VK_FORMAT_UNDEFINED, false,
        VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
            VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT, true);
    // Non-DLSS spatial upscale: taaOut (render extent) -> rainHdr (output extent).
    upscalePipeline_ = createGraphics(tonemapVert, upscaleFrag, &emptyVertexInput,
        rainFormats, 1, VK_FORMAT_UNDEFINED, false,
        VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
            VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT);

    // First-person viewmodel overlay: depth-tested against its own cleared depth
    // buffer after tonemap, so the hand/pickaxe never clips into walls.
    {
        VkVertexInputBindingDescription vb{};
        vb.binding = 0;
        vb.stride = sizeof(Vertex);
        vb.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
        VkVertexInputAttributeDescription attrs[3]{};
        attrs[0].location = 0;
        attrs[0].binding = 0;
        attrs[0].format = VK_FORMAT_R32G32B32_SFLOAT;
        attrs[0].offset = offsetof(Vertex, position);
        attrs[1].location = 1;
        attrs[1].binding = 0;
        attrs[1].format = VK_FORMAT_R32G32B32_SFLOAT;
        attrs[1].offset = offsetof(Vertex, normal);
        attrs[2].location = 2;
        attrs[2].binding = 0;
        attrs[2].format = VK_FORMAT_R32G32_SFLOAT;
        attrs[2].offset = offsetof(Vertex, uv);
        VkPipelineVertexInputStateCreateInfo vmInput{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        vmInput.vertexBindingDescriptionCount = 1;
        vmInput.pVertexBindingDescriptions = &vb;
        vmInput.vertexAttributeDescriptionCount = 3;
        vmInput.pVertexAttributeDescriptions = attrs;
        VkPipelineShaderStageCreateInfo stages[2]{};
        stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
        stages[0].module = viewmodelVert;
        stages[0].pName = "main";
        stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
        stages[1].module = viewmodelFrag;
        stages[1].pName = "main";
        VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        vp.viewportCount = 1;
        vp.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        rs.polygonMode = VK_POLYGON_MODE_FILL;
        rs.cullMode = VK_CULL_MODE_NONE;
        rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        rs.lineWidth = 1.0f;
        VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        ds.depthTestEnable = VK_TRUE;
        ds.depthWriteEnable = VK_TRUE;
        ds.depthCompareOp = VK_COMPARE_OP_LESS;
        VkPipelineColorBlendAttachmentState att{};
        att.blendEnable = VK_FALSE;
        att.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
            VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        cb.attachmentCount = 1;
        cb.pAttachments = &att;
        VkDynamicState dynStates[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dyn{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        dyn.dynamicStateCount = 2;
        dyn.pDynamicStates = dynStates;
        VkPipelineRenderingCreateInfo ri{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
        ri.colorAttachmentCount = 1;
        const VkFormat viewmodelFormat = kHdrFormat;
        ri.pColorAttachmentFormats = &viewmodelFormat;
        ri.depthAttachmentFormat = kDepthFormat;
        VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        info.pNext = &ri;
        info.stageCount = 2;
        info.pStages = stages;
        info.pVertexInputState = &vmInput;
        info.pInputAssemblyState = &ia;
        info.pViewportState = &vp;
        info.pRasterizationState = &rs;
        info.pMultisampleState = &ms;
        info.pDepthStencilState = &ds;
        info.pColorBlendState = &cb;
        info.pDynamicState = &dyn;
        info.layout = viewmodelLayout_;
        checkVk(vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &info, nullptr,
            &viewmodelPipeline_), "vkCreateGraphicsPipelines (viewmodel)");
    }

    vkDestroyShaderModule(device_, cullModule, nullptr);
    vkDestroyShaderModule(device_, hiZModule, nullptr);
    vkDestroyShaderModule(device_, exposureHistogramModule, nullptr);
    vkDestroyShaderModule(device_, exposureAdaptModule, nullptr);
    vkDestroyShaderModule(device_, taaModule, nullptr);
    if (dlssMvecModule != VK_NULL_HANDLE) {
        vkDestroyShaderModule(device_, dlssMvecModule, nullptr);
    }
    vkDestroyShaderModule(device_, giModule, nullptr);
    vkDestroyShaderModule(device_, compositeModule, nullptr);
    if (bloomModule != VK_NULL_HANDLE) {
        vkDestroyShaderModule(device_, bloomModule, nullptr);
    }
    vkDestroyShaderModule(device_, volumetricModule, nullptr);
    vkDestroyShaderModule(device_, volumetricTemporalModule, nullptr);
    vkDestroyShaderModule(device_, neuralMaskModule, nullptr);
    vkDestroyShaderModule(device_, sharcUpdateModule, nullptr);
    vkDestroyShaderModule(device_, sharcResolveModule, nullptr);
    vkDestroyShaderModule(device_, sharcInvalidateModule, nullptr);
    vkDestroyShaderModule(device_, rainDepthModule, nullptr);
    vkDestroyShaderModule(device_, rainUpdateModule, nullptr);
    vkDestroyShaderModule(device_, rainVert, nullptr);
    vkDestroyShaderModule(device_, rainFrag, nullptr);
    vkDestroyShaderModule(device_, dustVert, nullptr);
    vkDestroyShaderModule(device_, dustFrag, nullptr);
    vkDestroyShaderModule(device_, visibilityVert, nullptr);
    vkDestroyShaderModule(device_, visibilityFrag, nullptr);
    vkDestroyShaderModule(device_, resolveVert, nullptr);
    vkDestroyShaderModule(device_, resolveFrag, nullptr);
    vkDestroyShaderModule(device_, tonemapVert, nullptr);
    vkDestroyShaderModule(device_, tonemapFrag, nullptr);
    vkDestroyShaderModule(device_, upscaleFrag, nullptr);
    vkDestroyShaderModule(device_, viewmodelVert, nullptr);
    vkDestroyShaderModule(device_, viewmodelFrag, nullptr);
}

void MeshletRenderer::destroyPipelines() {
    if (device_ == VK_NULL_HANDLE) {
        return;
    }
    auto destroyPipeline = [&](VkPipeline& pipeline) {
        if (pipeline != VK_NULL_HANDLE) {
            vkDestroyPipeline(device_, pipeline, nullptr);
            pipeline = VK_NULL_HANDLE;
        }
    };
    destroyPipeline(cullPipeline_);
    destroyPipeline(visibilityPipeline_);
    destroyPipeline(resolvePipeline_);
    destroyPipeline(tonemapPipeline_);
    destroyPipeline(upscalePipeline_);
    destroyPipeline(hiZBuildPipeline_);
    destroyPipeline(exposureHistogramPipeline_);
    destroyPipeline(exposureAdaptPipeline_);
    destroyPipeline(taaPipeline_);
    destroyPipeline(dlssMvecPipeline_);
    if (dlssMvecPool_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorPool(device_, dlssMvecPool_, nullptr);
        dlssMvecPool_ = VK_NULL_HANDLE;
        dlssMvecSet_ = VK_NULL_HANDLE;
    }
    if (dlssMvecPipelineLayout_ != VK_NULL_HANDLE) {
        vkDestroyPipelineLayout(device_, dlssMvecPipelineLayout_, nullptr);
        dlssMvecPipelineLayout_ = VK_NULL_HANDLE;
    }
    if (dlssMvecSetLayout_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorSetLayout(device_, dlssMvecSetLayout_, nullptr);
        dlssMvecSetLayout_ = VK_NULL_HANDLE;
    }
    destroyPipeline(giPipeline_);
    destroyPipeline(compositePipeline_);
    destroyPipeline(bloomPipeline_);
    destroyPipeline(volumetricPipeline_);
    destroyPipeline(volumetricTemporalPipeline_);
    destroyPipeline(neuralMaskPipeline_);
    destroyPipeline(sharcUpdatePipeline_);
    destroyPipeline(sharcResolvePipeline_);
    destroyPipeline(sharcInvalidatePipeline_);
    destroyPipeline(rainDepthPipeline_);
    destroyPipeline(rainParticlePipeline_);
    destroyPipeline(rainPipeline_);
    destroyPipeline(dustPipeline_);
    destroyPipeline(viewmodelPipeline_);
    if (viewmodelLayout_ != VK_NULL_HANDLE) {
        vkDestroyPipelineLayout(device_, viewmodelLayout_, nullptr);
        viewmodelLayout_ = VK_NULL_HANDLE;
    }
    if (graphicsLayout_ != VK_NULL_HANDLE) {
        vkDestroyPipelineLayout(device_, graphicsLayout_, nullptr);
        graphicsLayout_ = VK_NULL_HANDLE;
    }
    if (computeLayout_ != VK_NULL_HANDLE) {
        vkDestroyPipelineLayout(device_, computeLayout_, nullptr);
        computeLayout_ = VK_NULL_HANDLE;
    }
}

void MeshletRenderer::createIblPipelines() {
    const VkShaderModule vertModule = createShaderModule(device_, shaderDir_ + "resolve.vert.spv");
    const VkShaderModule equirectModule = createShaderModule(device_, shaderDir_ + "equirect_to_cube.frag.spv");
    const VkShaderModule irradianceModule = createShaderModule(device_, shaderDir_ + "irradiance.frag.spv");
    const VkShaderModule prefilterModule = createShaderModule(device_, shaderDir_ + "prefilter.frag.spv");
    const VkShaderModule brdfModule = createShaderModule(device_, shaderDir_ + "brdf_lut.frag.spv");

    VkDescriptorSetLayoutBinding bindings[2]{};
    bindings[0].binding = 0;
    bindings[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[0].descriptorCount = 1;
    bindings[0].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    bindings[1].binding = 1;
    bindings[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[1].descriptorCount = 1;
    bindings[1].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo setLayoutInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    setLayoutInfo.bindingCount = 2;
    setLayoutInfo.pBindings = bindings;
    checkVk(vkCreateDescriptorSetLayout(device_, &setLayoutInfo, nullptr, &iblSetLayout_),
        "vkCreateDescriptorSetLayout (ibl)");

    VkDescriptorPoolSize poolSizes[1] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 4}};
    VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    poolInfo.maxSets = 2;
    poolInfo.poolSizeCount = 1;
    poolInfo.pPoolSizes = poolSizes;
    checkVk(vkCreateDescriptorPool(device_, &poolInfo, nullptr, &iblDescriptorPool_),
        "vkCreateDescriptorPool (ibl)");
    VkDescriptorSetLayout iblLayouts[2] = {iblSetLayout_, iblSetLayout_};
    VkDescriptorSet iblSets[2] = {VK_NULL_HANDLE, VK_NULL_HANDLE};
    VkDescriptorSetAllocateInfo allocInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    allocInfo.descriptorPool = iblDescriptorPool_;
    allocInfo.descriptorSetCount = 2;
    allocInfo.pSetLayouts = iblLayouts;
    checkVk(vkAllocateDescriptorSets(device_, &allocInfo, iblSets),
        "vkAllocateDescriptorSets (ibl)");
    skySlots_[0].iblDescriptorSet = iblSets[0];
    skySlots_[1].iblDescriptorSet = iblSets[1];

    VkPushConstantRange pushRange{VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(IblPush)};
    VkPipelineLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    layoutInfo.setLayoutCount = 1;
    layoutInfo.pSetLayouts = &iblSetLayout_;
    layoutInfo.pushConstantRangeCount = 1;
    layoutInfo.pPushConstantRanges = &pushRange;
    checkVk(vkCreatePipelineLayout(device_, &layoutInfo, nullptr, &iblLayout_),
        "vkCreatePipelineLayout (ibl)");

    const VkFormat hdrFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
    auto createGraphics = [&](VkShaderModule fragModule) -> VkPipeline {
        VkPipelineShaderStageCreateInfo stages[2]{};
        stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
        stages[0].module = vertModule;
        stages[0].pName = "main";
        stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
        stages[1].module = fragModule;
        stages[1].pName = "main";
        VkPipelineVertexInputStateCreateInfo vertexInput{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        VkPipelineInputAssemblyStateCreateInfo inputAssembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        inputAssembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo viewportState{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        viewportState.viewportCount = 1;
        viewportState.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo rasterization{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        rasterization.polygonMode = VK_POLYGON_MODE_FILL;
        rasterization.cullMode = VK_CULL_MODE_NONE;
        rasterization.frontFace = VK_FRONT_FACE_CLOCKWISE;
        rasterization.lineWidth = 1.0f;
        VkPipelineMultisampleStateCreateInfo multisample{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineDepthStencilStateCreateInfo depthStencil{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        depthStencil.depthTestEnable = VK_FALSE;
        depthStencil.depthWriteEnable = VK_FALSE;
        VkPipelineColorBlendAttachmentState blendAttachment{};
        blendAttachment.blendEnable = VK_FALSE;
        blendAttachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                         VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        VkPipelineColorBlendStateCreateInfo colorBlend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        colorBlend.attachmentCount = 1;
        colorBlend.pAttachments = &blendAttachment;
        VkDynamicState dynamicStates[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dynamicState{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        dynamicState.dynamicStateCount = 2;
        dynamicState.pDynamicStates = dynamicStates;
        VkPipelineRenderingCreateInfo renderingInfo{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
        renderingInfo.colorAttachmentCount = 1;
        renderingInfo.pColorAttachmentFormats = &hdrFormat;
        VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        info.pNext = &renderingInfo;
        info.stageCount = 2;
        info.pStages = stages;
        info.pVertexInputState = &vertexInput;
        info.pInputAssemblyState = &inputAssembly;
        info.pViewportState = &viewportState;
        info.pRasterizationState = &rasterization;
        info.pMultisampleState = &multisample;
        info.pDepthStencilState = &depthStencil;
        info.pColorBlendState = &colorBlend;
        info.pDynamicState = &dynamicState;
        info.layout = iblLayout_;
        VkPipeline pipeline = VK_NULL_HANDLE;
        checkVk(vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline),
            "vkCreateGraphicsPipelines (ibl)");
        return pipeline;
    };

    iblEquirectPipeline_ = createGraphics(equirectModule);
    iblIrradiancePipeline_ = createGraphics(irradianceModule);
    iblPrefilterPipeline_ = createGraphics(prefilterModule);
    iblBrdfPipeline_ = createGraphics(brdfModule);

    vkDestroyShaderModule(device_, vertModule, nullptr);
    vkDestroyShaderModule(device_, equirectModule, nullptr);
    vkDestroyShaderModule(device_, irradianceModule, nullptr);
    vkDestroyShaderModule(device_, prefilterModule, nullptr);
    vkDestroyShaderModule(device_, brdfModule, nullptr);
}

void MeshletRenderer::destroyIblPipelines() {
    if (device_ == VK_NULL_HANDLE) {
        return;
    }
    auto destroyPipeline = [&](VkPipeline& pipeline) {
        if (pipeline != VK_NULL_HANDLE) {
            vkDestroyPipeline(device_, pipeline, nullptr);
            pipeline = VK_NULL_HANDLE;
        }
    };
    destroyPipeline(iblEquirectPipeline_);
    destroyPipeline(iblIrradiancePipeline_);
    destroyPipeline(iblPrefilterPipeline_);
    destroyPipeline(iblBrdfPipeline_);
    if (iblLayout_ != VK_NULL_HANDLE) {
        vkDestroyPipelineLayout(device_, iblLayout_, nullptr);
        iblLayout_ = VK_NULL_HANDLE;
    }
    if (iblDescriptorPool_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorPool(device_, iblDescriptorPool_, nullptr);
        iblDescriptorPool_ = VK_NULL_HANDLE;
        skySlots_[0].iblDescriptorSet = VK_NULL_HANDLE;
        skySlots_[1].iblDescriptorSet = VK_NULL_HANDLE;
    }
    if (iblSetLayout_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorSetLayout(device_, iblSetLayout_, nullptr);
        iblSetLayout_ = VK_NULL_HANDLE;
    }
}

void MeshletRenderer::createIblShared() {
    createIblPipelines();
    auto createSampler = [&](VkSamplerAddressMode addressU, VkSamplerAddressMode addressV) {
        VkSamplerCreateInfo samplerInfo{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        samplerInfo.magFilter = VK_FILTER_LINEAR;
        samplerInfo.minFilter = VK_FILTER_LINEAR;
        samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
        samplerInfo.addressModeU = addressU;
        samplerInfo.addressModeV = addressV;
        samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        samplerInfo.minLod = 0.0f;
        samplerInfo.maxLod = VK_LOD_CLAMP_NONE;
        VkSampler sampler = VK_NULL_HANDLE;
        checkVk(vkCreateSampler(device_, &samplerInfo, nullptr, &sampler), "vkCreateSampler (ibl)");
        return sampler;
    };
    equirectSampler_ = createSampler(VK_SAMPLER_ADDRESS_MODE_REPEAT, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE);
    cubeSampler_ = createSampler(VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE);
    lutSampler_ = createSampler(VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE);

    envCubeSize_ = 256;
    irradianceSize_ = 32;
    prefilterSize_ = 128;
    prefilterMipCount_ = 5;
    brdfLutSize_ = 256;

    const VkFormat hdrFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
    createImage(allocator_, hdrFormat,
        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
        {brdfLutSize_, brdfLutSize_}, 1, brdfLutImage_, brdfLutAllocation_);
    brdfLutView_ = createImageView(device_, brdfLutImage_, hdrFormat,
        VK_IMAGE_ASPECT_COLOR_BIT, 0, 1);

    std::string report;
    const bool bc6hOk = runBc6hEncoderSelfTest(&report);
    std::printf("%s", report.c_str());
    if (!bc6hOk) {
        std::fprintf(stderr, "[sky] warning: BC6H encoder self-test exceeded error budget\n");
    }
}

void MeshletRenderer::destroySkySlot(SkySlot& slot) {
    if (device_ != VK_NULL_HANDLE) {
        auto destroyView = [&](VkImageView& view) {
            if (view != VK_NULL_HANDLE) {
                vkDestroyImageView(device_, view, nullptr);
                view = VK_NULL_HANDLE;
            }
        };
        for (VkImageView& view : slot.envFaceViews) destroyView(view);
        slot.envFaceViews.clear();
        for (VkImageView& view : slot.irradianceFaceViews) destroyView(view);
        slot.irradianceFaceViews.clear();
        for (VkImageView& view : slot.prefilterFaceViews) destroyView(view);
        slot.prefilterFaceViews.clear();
        destroyView(slot.equirectView);
        destroyView(slot.envCubeView);
        destroyView(slot.irradianceView);
        destroyView(slot.prefilterCubeView);
    }
    if (allocator_ != VK_NULL_HANDLE) {
        auto destroyImage = [&](VkImage& image, VmaAllocation& allocation) {
            if (image != VK_NULL_HANDLE) {
                vmaDestroyImage(allocator_, image, allocation);
                image = VK_NULL_HANDLE;
                allocation = VK_NULL_HANDLE;
            }
        };
        destroyImage(slot.equirectImage, slot.equirectAllocation);
        destroyImage(slot.envCubeImage, slot.envCubeAllocation);
        destroyImage(slot.irradianceImage, slot.irradianceAllocation);
        destroyImage(slot.prefilterCubeImage, slot.prefilterCubeAllocation);
    }
    slot.equirectWidth = 0;
    slot.equirectHeight = 0;
    slot.vramBytes = 0;
    slot.valid = false;
}

void MeshletRenderer::writeSkySlotDescriptors(int slotIndex) {
    SkySlot& slot = skySlots_[slotIndex];
    if (slot.iblDescriptorSet == VK_NULL_HANDLE || slot.equirectView == VK_NULL_HANDLE ||
        slot.envCubeView == VK_NULL_HANDLE) {
        return;
    }
    VkDescriptorImageInfo equirectInfo{equirectSampler_, slot.equirectView,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo envInfo{cubeSampler_, slot.envCubeView,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet writes[2]{};
    writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[0].dstSet = slot.iblDescriptorSet;
    writes[0].dstBinding = 0;
    writes[0].descriptorCount = 1;
    writes[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[0].pImageInfo = &equirectInfo;
    writes[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[1].dstSet = slot.iblDescriptorSet;
    writes[1].dstBinding = 1;
    writes[1].descriptorCount = 1;
    writes[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[1].pImageInfo = &envInfo;
    vkUpdateDescriptorSets(device_, 2, writes, 0, nullptr);
}

void MeshletRenderer::uploadSkySlot(int slotIndex, const SkyCpuData& data) {
    SkySlot& slot = skySlots_[slotIndex];
    destroySkySlot(slot);

    const VkFormat hdrFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
    const VkFormat skyFormat = VK_FORMAT_BC6H_UFLOAT_BLOCK;
    const uint32_t width = static_cast<uint32_t>(data.width);
    const uint32_t height = static_cast<uint32_t>(data.height);
    createImage(allocator_, skyFormat,
        VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
        {width, height}, 1, slot.equirectImage, slot.equirectAllocation);
    slot.equirectView = createImageView(device_, slot.equirectImage, skyFormat,
        VK_IMAGE_ASPECT_COLOR_BIT, 0, 1);

    VkBufferCreateInfo stagingInfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    stagingInfo.size = data.bc6hBlocks.size();
    stagingInfo.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    VmaAllocationCreateInfo stagingAlloc{};
    stagingAlloc.usage = VMA_MEMORY_USAGE_AUTO;
    stagingAlloc.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
                         VMA_ALLOCATION_CREATE_MAPPED_BIT;
    VkBuffer staging = VK_NULL_HANDLE;
    VmaAllocation stagingAllocation = VK_NULL_HANDLE;
    VmaAllocationInfo stagingOut{};
    checkVk(vmaCreateBuffer(allocator_, &stagingInfo, &stagingAlloc,
        &staging, &stagingAllocation, &stagingOut), "vmaCreateBuffer (sky staging)");
    std::memcpy(stagingOut.pMappedData, data.bc6hBlocks.data(), data.bc6hBlocks.size());
    checkVk(vmaFlushAllocation(allocator_, stagingAllocation, 0, VK_WHOLE_SIZE),
        "vmaFlushAllocation (sky staging)");

    createImage(allocator_, hdrFormat,
        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
        {envCubeSize_, envCubeSize_}, 1, slot.envCubeImage, slot.envCubeAllocation,
        6, VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT);
    slot.envCubeView = createCubeView(device_, slot.envCubeImage, hdrFormat, 1);
    slot.envFaceViews.reserve(6);
    for (uint32_t face = 0; face < 6; ++face) {
        slot.envFaceViews.push_back(createFaceView(device_, slot.envCubeImage, hdrFormat, 0, face));
    }

    createImage(allocator_, hdrFormat,
        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
        {irradianceSize_, irradianceSize_}, 1, slot.irradianceImage, slot.irradianceAllocation,
        6, VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT);
    slot.irradianceView = createCubeView(device_, slot.irradianceImage, hdrFormat, 1);
    slot.irradianceFaceViews.reserve(6);
    for (uint32_t face = 0; face < 6; ++face) {
        slot.irradianceFaceViews.push_back(createFaceView(device_, slot.irradianceImage, hdrFormat, 0, face));
    }

    createImage(allocator_, hdrFormat,
        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
        {prefilterSize_, prefilterSize_}, prefilterMipCount_, slot.prefilterCubeImage,
        slot.prefilterCubeAllocation, 6, VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT);
    slot.prefilterCubeView = createCubeView(device_, slot.prefilterCubeImage, hdrFormat, prefilterMipCount_);
    slot.prefilterFaceViews.reserve(static_cast<size_t>(prefilterMipCount_) * 6);
    for (uint32_t mip = 0; mip < prefilterMipCount_; ++mip) {
        for (uint32_t face = 0; face < 6; ++face) {
            slot.prefilterFaceViews.push_back(createFaceView(device_, slot.prefilterCubeImage, hdrFormat, mip, face));
        }
    }
    writeSkySlotDescriptors(slotIndex);

    VkCommandPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    poolInfo.queueFamilyIndex = queueFamily_;
    VkCommandPool pool = VK_NULL_HANDLE;
    checkVk(vkCreateCommandPool(device_, &poolInfo, nullptr, &pool), "vkCreateCommandPool (ibl)");
    VkCommandBufferAllocateInfo cmdInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    cmdInfo.commandPool = pool;
    cmdInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cmdInfo.commandBufferCount = 1;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    checkVk(vkAllocateCommandBuffers(device_, &cmdInfo, &cmd), "vkAllocateCommandBuffers (ibl)");
    VkCommandBufferBeginInfo beginInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    checkVk(vkBeginCommandBuffer(cmd, &beginInfo), "vkBeginCommandBuffer (ibl)");

    imageBarrier(cmd, slot.equirectImage, VK_IMAGE_ASPECT_COLOR_BIT,
        VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
        0, VK_ACCESS_TRANSFER_WRITE_BIT);
    VkBufferImageCopy copyRegion{};
    copyRegion.bufferOffset = 0;
    copyRegion.bufferRowLength = 0;
    copyRegion.bufferImageHeight = 0;
    copyRegion.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copyRegion.imageOffset = {0, 0, 0};
    copyRegion.imageExtent = {width, height, 1};
    vkCmdCopyBufferToImage(cmd, staging, slot.equirectImage,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copyRegion);
    imageBarrier(cmd, slot.equirectImage, VK_IMAGE_ASPECT_COLOR_BIT,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
        VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);

    auto renderToView = [&](VkImageView view, uint32_t size, VkPipeline pipeline,
                            int32_t face, float roughness) {
        VkRenderingAttachmentInfo attachment{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        attachment.imageView = view;
        attachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        attachment.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderingInfo renderingInfo{VK_STRUCTURE_TYPE_RENDERING_INFO};
        renderingInfo.renderArea = {{0, 0}, {size, size}};
        renderingInfo.layerCount = 1;
        renderingInfo.colorAttachmentCount = 1;
        renderingInfo.pColorAttachments = &attachment;
        vkCmdBeginRendering(cmd, &renderingInfo);
        VkViewport viewport{0.0f, 0.0f, static_cast<float>(size), static_cast<float>(size), 0.0f, 1.0f};
        vkCmdSetViewport(cmd, 0, 1, &viewport);
        VkRect2D scissor{{0, 0}, {size, size}};
        vkCmdSetScissor(cmd, 0, 1, &scissor);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, iblLayout_, 0, 1,
            &slot.iblDescriptorSet, 0, nullptr);
        IblPush push{face, 0, roughness, static_cast<float>(size)};
        vkCmdPushConstants(cmd, iblLayout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
        vkCmdDraw(cmd, 3, 1, 0, 0);
        vkCmdEndRendering(cmd);
    };

    imageBarrier(cmd, slot.envCubeImage, VK_IMAGE_ASPECT_COLOR_BIT,
        VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
        0, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, 0, 1, 0, 6);
    for (int32_t face = 0; face < 6; ++face) {
        renderToView(slot.envFaceViews[face], envCubeSize_, iblEquirectPipeline_, face, 0.0f);
    }
    imageBarrier(cmd, slot.envCubeImage, VK_IMAGE_ASPECT_COLOR_BIT,
        VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
        VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, 0, 1, 0, 6);

    imageBarrier(cmd, slot.irradianceImage, VK_IMAGE_ASPECT_COLOR_BIT,
        VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
        0, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, 0, 1, 0, 6);
    for (int32_t face = 0; face < 6; ++face) {
        renderToView(slot.irradianceFaceViews[face], irradianceSize_, iblIrradiancePipeline_, face, 0.0f);
    }
    imageBarrier(cmd, slot.irradianceImage, VK_IMAGE_ASPECT_COLOR_BIT,
        VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
        VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, 0, 1, 0, 6);

    imageBarrier(cmd, slot.prefilterCubeImage, VK_IMAGE_ASPECT_COLOR_BIT,
        VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
        0, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, 0, prefilterMipCount_, 0, 6);
    for (uint32_t mip = 0; mip < prefilterMipCount_; ++mip) {
        const uint32_t size = std::max(1u, prefilterSize_ >> mip);
        const float roughness = static_cast<float>(mip) /
                                static_cast<float>(std::max(1u, prefilterMipCount_ - 1));
        for (int32_t face = 0; face < 6; ++face) {
            renderToView(slot.prefilterFaceViews[mip * 6 + face], size, iblPrefilterPipeline_, face, roughness);
        }
    }
    imageBarrier(cmd, slot.prefilterCubeImage, VK_IMAGE_ASPECT_COLOR_BIT,
        VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
        VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
        0, prefilterMipCount_, 0, 6);

    // Split-sum BRDF integration LUT (sky independent; regenerated with slot uploads).
    imageBarrier(cmd, brdfLutImage_, VK_IMAGE_ASPECT_COLOR_BIT,
        VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
        0, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
    renderToView(brdfLutView_, brdfLutSize_, iblBrdfPipeline_, 0, 0.0f);
    imageBarrier(cmd, brdfLutImage_, VK_IMAGE_ASPECT_COLOR_BIT,
        VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
        VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);

    checkVk(vkEndCommandBuffer(cmd), "vkEndCommandBuffer (ibl)");
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &cmd;
    checkVk(vkQueueSubmit(queue_, 1, &submit, VK_NULL_HANDLE), "vkQueueSubmit (ibl)");
    checkVk(vkQueueWaitIdle(queue_), "vkQueueWaitIdle (ibl)");
    vkFreeCommandBuffers(device_, pool, 1, &cmd);
    vkDestroyCommandPool(device_, pool, nullptr);
    vmaDestroyBuffer(allocator_, staging, stagingAllocation);

    slot.equirectWidth = width;
    slot.equirectHeight = height;
    slot.path = data.path;
    slot.meta = data.meta;
    slot.valid = true;
    size_t envBytes = static_cast<size_t>(envCubeSize_) * envCubeSize_ * 6u * 8u;
    size_t irrBytes = static_cast<size_t>(irradianceSize_) * irradianceSize_ * 6u * 8u;
    size_t preBytes = 0u;
    for (uint32_t mip = 0; mip < prefilterMipCount_; ++mip) {
        const size_t size = std::max(1u, prefilterSize_ >> mip);
        preBytes += size * size * 6u * 8u;
    }
    slot.vramBytes = data.bc6hBlocks.size() + envBytes + irrBytes + preBytes;
    std::printf("[sky] slot %d <- %s (%ux%u BC6H, %.2f MiB, total sky VRAM %.2f MiB): "
        "sun az=%.3f el=%.3f color=(%.2f,%.2f,%.2f) horizon=(%.2f,%.2f,%.2f)\n",
        slotIndex, slot.path.c_str(), width, height,
        static_cast<double>(data.bc6hBlocks.size()) / (1024.0 * 1024.0),
        static_cast<double>(skyVramBytes()) / (1024.0 * 1024.0),
        slot.meta.sunAzimuth, slot.meta.sunElevation, slot.meta.sunColor.r,
        slot.meta.sunColor.g, slot.meta.sunColor.b, slot.meta.horizonColor.r,
        slot.meta.horizonColor.g, slot.meta.horizonColor.b);
}

void MeshletRenderer::updateSkyMainDescriptors() {
    if (descriptorSet_ == VK_NULL_HANDLE) {
        return;
    }
    const SkySlot& slotA = skySlots_[0];
    const SkySlot& slotB = skySlots_[1].valid ? skySlots_[1] : skySlots_[0];
    if (slotA.equirectView == VK_NULL_HANDLE || slotA.envCubeView == VK_NULL_HANDLE ||
        brdfLutView_ == VK_NULL_HANDLE) {
        return;
    }
    VkDescriptorImageInfo envA{cubeSampler_, slotA.envCubeView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo irrA{cubeSampler_, slotA.irradianceView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo preA{cubeSampler_, slotA.prefilterCubeView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo brdfInfo{lutSampler_, brdfLutView_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo skyA{equirectSampler_, slotA.equirectView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo envB{cubeSampler_, slotB.envCubeView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo irrB{cubeSampler_, slotB.irradianceView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo preB{cubeSampler_, slotB.prefilterCubeView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo skyB{equirectSampler_, slotB.equirectView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    const uint32_t bindings[9] = {14u, 15u, 16u, 17u, 62u, 63u, 64u, 65u, 66u};
    VkDescriptorImageInfo* infos[9] = {&envA, &irrA, &preA, &brdfInfo, &skyA, &envB, &irrB, &preB, &skyB};
    VkWriteDescriptorSet writes[9]{};
    for (int i = 0; i < 9; ++i) {
        writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[i].dstSet = descriptorSet_;
        writes[i].dstBinding = bindings[i];
        writes[i].descriptorCount = 1;
        writes[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[i].pImageInfo = infos[i];
    }
    vkUpdateDescriptorSets(device_, 9, writes, 0, nullptr);
}

void MeshletRenderer::createIblResources(const std::string& skyPath) {
    createIblShared();
    SkyCpuData data = loadSkyCpu(skyPath, 4096, 2048);
    if (!data.ok) {
        fail("Failed to load HDR sky '" + skyPath + "': " + data.error);
    }
    uploadSkySlot(0, data);
    skySlots_[0].path = skyPath;
    skySlots_[0].meta = data.meta;
    skySlots_[0].valid = true;
    skyActiveSlot_ = 0;
    skyTargetSlot_ = -1;
    skyBlend_ = 0.0f;
    skyBlendTarget_ = 0.0f;
    skyBlendStart_ = 0.0f;
    skyTransitionProgress_ = 0.0f;
    skyTransitionActive_ = false;
    skyRequestedPath_ = skyPath;
    if (data.meta.valid) {
        if (settings_.skyAutoSun) {
            weatherLive_.sunElevation = data.meta.sunElevation;
            weatherTarget_.sunElevation = data.meta.sunElevation;
            weatherLive_.sunAzimuth = data.meta.sunAzimuth;
            weatherTarget_.sunAzimuth = data.meta.sunAzimuth;
            weatherLive_.sunColor = data.meta.sunColor;
            weatherTarget_.sunColor = data.meta.sunColor;
            settings_.sunElevation = data.meta.sunElevation;
            settings_.sunAzimuth = data.meta.sunAzimuth;
            settings_.sunColorR = data.meta.sunColor.r;
            settings_.sunColorG = data.meta.sunColor.g;
            settings_.sunColorB = data.meta.sunColor.b;
            settings_.weather.sunElevation = data.meta.sunElevation;
            settings_.weather.sunAzimuth = data.meta.sunAzimuth;
            settings_.weather.sunColor = data.meta.sunColor;
            std::printf("[sky] auto-sun from %s: azimuth=%.4f elevation=%.4f color=(%.2f,%.2f,%.2f)\n",
                skyPath.c_str(), data.meta.sunAzimuth, data.meta.sunElevation,
                data.meta.sunColor.r, data.meta.sunColor.g, data.meta.sunColor.b);
        }
        weatherLive_.horizonColor = data.meta.horizonColor;
        weatherTarget_.horizonColor = data.meta.horizonColor;
        settings_.weather.horizonColor = data.meta.horizonColor;
    }
}

struct SkyLoadJob {
    std::string path;
    int slot = 0;
    std::shared_future<SkyCpuData> future;
};

bool MeshletRenderer::requestSkyTransition(const std::string& skyPath, bool instant) {
    if (device_ == VK_NULL_HANDLE || queue_ == VK_NULL_HANDLE) {
        return false;
    }
    {
        std::FILE* probe = std::fopen(skyPath.c_str(), "rb");
        if (probe == nullptr) {
            std::fprintf(stderr, "[sky] transition: missing file %s\n", skyPath.c_str());
            return false;
        }
        std::fclose(probe);
    }
    // Finish any in-flight crossfade instantly so the next load targets the
    // slot that is no longer visible.
    if (skyTransitionActive_) {
        skyBlend_ = skyBlendTarget_;
        skyTransitionProgress_ = 1.0f;
        skyTransitionActive_ = false;
        if (skyTargetSlot_ >= 0) {
            skyActiveSlot_ = skyTargetSlot_;
        }
        skyTargetSlot_ = -1;
    }
    const int dominantSlot = (skyBlend_ > 0.5f) ? 1 : 0;
    skyActiveSlot_ = dominantSlot;
    const int targetSlot = 1 - dominantSlot;
    if (skySlots_[dominantSlot].valid && skySlots_[dominantSlot].path == skyPath &&
        !skyTransitionActive_) {
        if (skyLoadJob_) {
            skyLoadJob_->slot = -1; // stale request: drop once the worker finishes
        }
        return true;
    }
    if (skyLoadJob_ && skyLoadJob_->path == skyPath && skyLoadJob_->slot == targetSlot) {
        return true;
    }
    skyRequestedPath_ = skyPath;

    if (instant) {
        if (skyLoadJob_) {
            if (skyLoadJob_->future.valid()) {
                skyLoadJob_->future.wait();
            }
            skyLoadJob_.reset();
        }
        checkVk(vkQueueWaitIdle(queue_), "vkQueueWaitIdle (sky instant)");
        SkyCpuData data = loadSkyCpu(skyPath, 4096, 2048);
        if (!data.ok) {
            std::fprintf(stderr, "[sky] instant transition failed: %s (%s)\n",
                skyPath.c_str(), data.error.c_str());
            return false;
        }
        uploadSkySlot(targetSlot, data);
        updateSkyMainDescriptors();
        skyBlend_ = (targetSlot == 1) ? 1.0f : 0.0f;
        skyBlendStart_ = skyBlend_;
        skyBlendTarget_ = skyBlend_;
        skyTransitionProgress_ = 1.0f;
        skyTransitionActive_ = false;
        skyActiveSlot_ = targetSlot;
        skyTargetSlot_ = -1;
        std::printf("[sky] instant switch -> %s (slot %d, sky VRAM %.2f MiB)\n",
            skyPath.c_str(), targetSlot,
            static_cast<double>(skyVramBytes()) / (1024.0 * 1024.0));
        return true;
    }

    // Async path: decode + BC6H compression run on a worker thread while the
    // active slot keeps rendering. At most two HDRI equirects stay resident.
    auto job = std::make_shared<SkyLoadJob>();
    job->path = skyPath;
    job->slot = targetSlot;
    job->future = std::async(std::launch::async, [skyPath]() {
        return loadSkyCpu(skyPath, 4096, 2048);
    }).share();
    skyLoadJob_ = job;
    std::printf("[sky] requested async transition -> %s (target slot %d, resident %d/2)\n",
        skyPath.c_str(), targetSlot,
        (skySlots_[0].valid ? 1 : 0) + (skySlots_[1].valid ? 1 : 0));
    return true;
}

void MeshletRenderer::pollSkyTransition(float dt) {
    if (skyLoadJob_) {
        std::shared_future<SkyCpuData>& fut = skyLoadJob_->future;
        if (fut.valid() && fut.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            SkyCpuData data = fut.get();
            const int targetSlot = skyLoadJob_->slot;
            const std::string path = skyLoadJob_->path;
            skyLoadJob_.reset();
            if (!data.ok) {
                std::fprintf(stderr, "[sky] async transition failed for %s: %s\n",
                    path.c_str(), data.error.c_str());
            } else if (targetSlot >= 0) {
                checkVk(vkQueueWaitIdle(queue_), "vkQueueWaitIdle (sky upload)");
                uploadSkySlot(targetSlot, data);
                updateSkyMainDescriptors();
                const int dominantSlot = (skyBlend_ > 0.5f) ? 1 : 0;
                skyActiveSlot_ = dominantSlot;
                skyTargetSlot_ = targetSlot;
                skyBlendStart_ = skyBlend_;
                skyBlendTarget_ = (targetSlot == 1) ? 1.0f : 0.0f;
                skyTransitionProgress_ = 0.0f;
                const float blendTime = std::max(weatherTarget_.weatherBlendTime, 0.05f);
                skyTransitionActive_ = std::fabs(skyBlendTarget_ - skyBlendStart_) > 1e-4f;
                if (!skyTransitionActive_) {
                    skyBlend_ = skyBlendTarget_;
                    skyActiveSlot_ = targetSlot;
                    skyTargetSlot_ = -1;
                }
                std::printf("[sky] crossfade start: slot %d -> slot %d over %.1fs (blend %.2f -> %.2f)\n",
                    dominantSlot, targetSlot, blendTime, skyBlendStart_, skyBlendTarget_);
            }
        }
    }
    if (!skyTransitionActive_) {
        return;
    }
    const float blendTime = std::max(weatherTarget_.weatherBlendTime, 0.05f);
    const float clampedDt = std::clamp(dt, 0.0f, 0.25f);
    skyTransitionProgress_ = std::min(1.0f, skyTransitionProgress_ + clampedDt / blendTime);
    const float p = skyTransitionProgress_;
    const float smooth = p * p * (3.0f - 2.0f * p);
    skyBlend_ = skyBlendStart_ + (skyBlendTarget_ - skyBlendStart_) * smooth;
    if (skyTransitionProgress_ >= 1.0f) {
        skyBlend_ = skyBlendTarget_;
        skyTransitionActive_ = false;
        skyActiveSlot_ = (skyBlendTarget_ > 0.5f) ? 1 : 0;
        skyTargetSlot_ = -1;
        std::printf("[sky] crossfade complete: active slot %d (%s), sky VRAM %.2f MiB\n",
            skyActiveSlot_, skySlots_[skyActiveSlot_].path.c_str(),
            static_cast<double>(skyVramBytes()) / (1024.0 * 1024.0));
    }
}

bool MeshletRenderer::reloadSky(const std::string& skyPath) {
    return requestSkyTransition(skyPath, true);
}

bool MeshletRenderer::skyMetaForPath(const std::string& skyPath, SkyMeta& out) const {
    out = ::skyMetaForPath(skyPath);
    return out.valid;
}

size_t MeshletRenderer::skyVramBytes() const {
    size_t total = skySlots_[0].vramBytes + skySlots_[1].vramBytes;
    total += static_cast<size_t>(brdfLutSize_) * brdfLutSize_ * 8u;
    return total;
}

void MeshletRenderer::destroyIblResources() {
    destroySkySlot(skySlots_[0]);
    destroySkySlot(skySlots_[1]);
    if (skyLoadJob_) {
        if (skyLoadJob_->future.valid()) {
            skyLoadJob_->future.wait();
        }
        skyLoadJob_.reset();
    }
    destroyIblPipelines();
    if (device_ != VK_NULL_HANDLE) {
        auto destroyView = [&](VkImageView& view) {
            if (view != VK_NULL_HANDLE) {
                vkDestroyImageView(device_, view, nullptr);
                view = VK_NULL_HANDLE;
            }
        };
        destroyView(brdfLutView_);
        auto destroySampler = [&](VkSampler& sampler) {
            if (sampler != VK_NULL_HANDLE) {
                vkDestroySampler(device_, sampler, nullptr);
                sampler = VK_NULL_HANDLE;
            }
        };
        destroySampler(equirectSampler_);
        destroySampler(cubeSampler_);
        destroySampler(lutSampler_);
    }
    if (allocator_ != VK_NULL_HANDLE && brdfLutImage_ != VK_NULL_HANDLE) {
        vmaDestroyImage(allocator_, brdfLutImage_, brdfLutAllocation_);
        brdfLutImage_ = VK_NULL_HANDLE;
        brdfLutAllocation_ = VK_NULL_HANDLE;
    }
}

VkBuffer MeshletRenderer::createScratchBuffer(VkDeviceSize size, VmaAllocation& allocation,
                                              uint64_t& alignedAddress) const {
    VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    info.size = size + scratchAlignment_;
    info.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VmaAllocationCreateInfo allocInfo{};
    allocInfo.usage = VMA_MEMORY_USAGE_AUTO;
    allocInfo.requiredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    VkBuffer buffer = VK_NULL_HANDLE;
    checkVk(vmaCreateBuffer(allocator_, &info, &allocInfo, &buffer, &allocation, nullptr),
        "vmaCreateBuffer (AS scratch)");
    VkBufferDeviceAddressInfo addressInfo{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO};
    addressInfo.buffer = buffer;
    const uint64_t address = vkGetBufferDeviceAddress(device_, &addressInfo);
    const uint64_t mask = scratchAlignment_ - 1;
    alignedAddress = (address + mask) & ~mask;
    return buffer;
}

VkAccelerationStructureKHR MeshletRenderer::createBottomLevel(const SceneData& scene) {
    VkBufferDeviceAddressInfo vertexAddressInfo{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO};
    vertexAddressInfo.buffer = vertexBuffer_;
    const VkDeviceAddress vertexAddress = vkGetBufferDeviceAddress(device_, &vertexAddressInfo);
    VkBufferDeviceAddressInfo indexAddressInfo{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO};
    indexAddressInfo.buffer = meshletIndexBuffer_;
    const VkDeviceAddress indexAddress = vkGetBufferDeviceAddress(device_, &indexAddressInfo);

    VkAccelerationStructureGeometryTrianglesDataKHR triangles{
        VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR};
    triangles.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;
    triangles.vertexData.deviceAddress = vertexAddress;
    triangles.vertexStride = sizeof(Vertex);
    triangles.maxVertex = static_cast<uint32_t>(scene.vertices.size() - 1);
    triangles.indexType = VK_INDEX_TYPE_UINT32;
    triangles.indexData.deviceAddress = indexAddress;

    VkAccelerationStructureGeometryKHR geometry{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR};
    geometry.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
    geometry.flags = VK_GEOMETRY_OPAQUE_BIT_KHR;
    geometry.geometry.triangles = triangles;

    VkAccelerationStructureBuildGeometryInfoKHR buildInfo{
        VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR};
    buildInfo.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
    buildInfo.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
    buildInfo.geometryCount = 1;
    buildInfo.pGeometries = &geometry;

    uint32_t primitiveCount = triangleCount_;
    VkAccelerationStructureBuildSizesInfoKHR sizes{
        VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR};
    pfnGetASBuildSizes_(device_, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR,
        &buildInfo, &primitiveCount, &sizes);

    VkBufferCreateInfo bufferInfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bufferInfo.size = sizes.accelerationStructureSize;
    bufferInfo.usage = VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR |
                       VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
    bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VmaAllocationCreateInfo allocInfo{};
    allocInfo.usage = VMA_MEMORY_USAGE_AUTO;
    allocInfo.requiredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    checkVk(vmaCreateBuffer(allocator_, &bufferInfo, &allocInfo,
        &blasBuffer_, &blasAllocation_, nullptr), "vmaCreateBuffer (blas)");

    VkAccelerationStructureCreateInfoKHR createInfo{
        VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR};
    createInfo.buffer = blasBuffer_;
    createInfo.offset = 0;
    createInfo.size = sizes.accelerationStructureSize;
    createInfo.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
    checkVk(pfnCreateAccelerationStructure_(device_, &createInfo, nullptr, &blas_),
        "vkCreateAccelerationStructureKHR (blas)");

    VmaAllocation scratchAllocation = VK_NULL_HANDLE;
    uint64_t scratchAddress = 0;
    VkBuffer scratch = createScratchBuffer(sizes.buildScratchSize, scratchAllocation, scratchAddress);

    buildInfo.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
    buildInfo.dstAccelerationStructure = blas_;
    buildInfo.scratchData.deviceAddress = scratchAddress;

    VkAccelerationStructureBuildRangeInfoKHR range{};
    range.primitiveCount = triangleCount_;
    const VkAccelerationStructureBuildRangeInfoKHR* rangePtr = &range;

    VkCommandPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    poolInfo.queueFamilyIndex = queueFamily_;
    VkCommandPool pool = VK_NULL_HANDLE;
    checkVk(vkCreateCommandPool(device_, &poolInfo, nullptr, &pool), "vkCreateCommandPool (blas)");
    VkCommandBufferAllocateInfo cmdInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    cmdInfo.commandPool = pool;
    cmdInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cmdInfo.commandBufferCount = 1;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    checkVk(vkAllocateCommandBuffers(device_, &cmdInfo, &cmd), "vkAllocateCommandBuffers (blas)");
    VkCommandBufferBeginInfo beginInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    checkVk(vkBeginCommandBuffer(cmd, &beginInfo), "vkBeginCommandBuffer (blas)");
    pfnCmdBuildAS_(cmd, 1, &buildInfo, &rangePtr);
    checkVk(vkEndCommandBuffer(cmd), "vkEndCommandBuffer (blas)");
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &cmd;
    checkVk(vkQueueSubmit(queue_, 1, &submit, VK_NULL_HANDLE), "vkQueueSubmit (blas)");
    checkVk(vkQueueWaitIdle(queue_), "vkQueueWaitIdle (blas)");
    vkFreeCommandBuffers(device_, pool, 1, &cmd);
    vkDestroyCommandPool(device_, pool, nullptr);
    vmaDestroyBuffer(allocator_, scratch, scratchAllocation);
    return blas_;
}

VkAccelerationStructureKHR MeshletRenderer::createTopLevel() {
    VkAccelerationStructureDeviceAddressInfoKHR blasAddressInfo{
        VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR};
    blasAddressInfo.accelerationStructure = blas_;
    const VkDeviceAddress blasAddress = pfnGetASDeviceAddress_(device_, &blasAddressInfo);

    std::vector<VkAccelerationStructureInstanceKHR> instances(instanceModels_.size());
    for (size_t i = 0; i < instanceModels_.size(); ++i) {
        VkAccelerationStructureInstanceKHR& instance = instances[i];
        std::memset(&instance, 0, sizeof(instance));
        const glm::mat4& matrix = instanceModels_[i];
        for (int row = 0; row < 3; ++row) {
            for (int col = 0; col < 4; ++col) {
                instance.transform.matrix[row][col] = matrix[col][row];
            }
        }
        instance.instanceCustomIndex = static_cast<uint32_t>(i);
        instance.mask = 0xFF;
        instance.instanceShaderBindingTableRecordOffset = 0;
        instance.flags = VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR |
                         VK_GEOMETRY_INSTANCE_FORCE_OPAQUE_BIT_KHR;
        instance.accelerationStructureReference = blasAddress;
    }

    uploadBuffer(instances.data(),
        static_cast<VkDeviceSize>(instances.size() * sizeof(VkAccelerationStructureInstanceKHR)),
        VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR |
            VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
        tlasInstanceBuffer_, tlasInstanceAllocation_);

    VkBufferDeviceAddressInfo instanceAddressInfo{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO};
    instanceAddressInfo.buffer = tlasInstanceBuffer_;
    const VkDeviceAddress instanceAddress = vkGetBufferDeviceAddress(device_, &instanceAddressInfo);

    VkAccelerationStructureGeometryInstancesDataKHR instancesData{
        VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR};
    instancesData.arrayOfPointers = VK_FALSE;
    instancesData.data.deviceAddress = instanceAddress;

    VkAccelerationStructureGeometryKHR geometry{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR};
    geometry.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
    geometry.geometry.instances = instancesData;

    VkAccelerationStructureBuildGeometryInfoKHR buildInfo{
        VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR};
    buildInfo.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
    buildInfo.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
    buildInfo.geometryCount = 1;
    buildInfo.pGeometries = &geometry;

    uint32_t primitiveCount = static_cast<uint32_t>(instanceModels_.size());
    VkAccelerationStructureBuildSizesInfoKHR sizes{
        VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR};
    pfnGetASBuildSizes_(device_, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR,
        &buildInfo, &primitiveCount, &sizes);

    VkBufferCreateInfo bufferInfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bufferInfo.size = sizes.accelerationStructureSize;
    bufferInfo.usage = VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR |
                       VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
    bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VmaAllocationCreateInfo allocInfo{};
    allocInfo.usage = VMA_MEMORY_USAGE_AUTO;
    allocInfo.requiredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    checkVk(vmaCreateBuffer(allocator_, &bufferInfo, &allocInfo,
        &tlasBuffer_, &tlasAllocation_, nullptr), "vmaCreateBuffer (tlas)");

    VkAccelerationStructureCreateInfoKHR createInfo{
        VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR};
    createInfo.buffer = tlasBuffer_;
    createInfo.offset = 0;
    createInfo.size = sizes.accelerationStructureSize;
    createInfo.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
    checkVk(pfnCreateAccelerationStructure_(device_, &createInfo, nullptr, &tlas_),
        "vkCreateAccelerationStructureKHR (tlas)");

    VmaAllocation scratchAllocation = VK_NULL_HANDLE;
    uint64_t scratchAddress = 0;
    VkBuffer scratch = createScratchBuffer(sizes.buildScratchSize, scratchAllocation, scratchAddress);

    buildInfo.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
    buildInfo.dstAccelerationStructure = tlas_;
    buildInfo.scratchData.deviceAddress = scratchAddress;

    VkAccelerationStructureBuildRangeInfoKHR range{};
    range.primitiveCount = primitiveCount;
    const VkAccelerationStructureBuildRangeInfoKHR* rangePtr = &range;

    VkCommandPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    poolInfo.queueFamilyIndex = queueFamily_;
    VkCommandPool pool = VK_NULL_HANDLE;
    checkVk(vkCreateCommandPool(device_, &poolInfo, nullptr, &pool), "vkCreateCommandPool (tlas)");
    VkCommandBufferAllocateInfo cmdInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    cmdInfo.commandPool = pool;
    cmdInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cmdInfo.commandBufferCount = 1;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    checkVk(vkAllocateCommandBuffers(device_, &cmdInfo, &cmd), "vkAllocateCommandBuffers (tlas)");
    VkCommandBufferBeginInfo beginInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    checkVk(vkBeginCommandBuffer(cmd, &beginInfo), "vkBeginCommandBuffer (tlas)");
    pfnCmdBuildAS_(cmd, 1, &buildInfo, &rangePtr);
    checkVk(vkEndCommandBuffer(cmd), "vkEndCommandBuffer (tlas)");
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &cmd;
    checkVk(vkQueueSubmit(queue_, 1, &submit, VK_NULL_HANDLE), "vkQueueSubmit (tlas)");
    checkVk(vkQueueWaitIdle(queue_), "vkQueueWaitIdle (tlas)");
    vkFreeCommandBuffers(device_, pool, 1, &cmd);
    vkDestroyCommandPool(device_, pool, nullptr);
    vmaDestroyBuffer(allocator_, scratch, scratchAllocation);

    VkAccelerationStructureDeviceAddressInfoKHR tlasAddressInfo{
        VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR};
    tlasAddressInfo.accelerationStructure = tlas_;
    tlasDeviceAddress_ = pfnGetASDeviceAddress_(device_, &tlasAddressInfo);
    return tlas_;
}

void MeshletRenderer::createAccelerationStructures(const SceneData& scene) {
    auto loadProc = [&](const char* name) -> PFN_vkVoidFunction {
        PFN_vkVoidFunction fn = vkGetDeviceProcAddr(device_, name);
        if (!fn) {
            fail(std::string("Missing ray tracing device function: ") + name);
        }
        return fn;
    };
    pfnCreateAccelerationStructure_ = reinterpret_cast<PFN_vkCreateAccelerationStructureKHR>(
        loadProc("vkCreateAccelerationStructureKHR"));
    pfnDestroyAccelerationStructure_ = reinterpret_cast<PFN_vkDestroyAccelerationStructureKHR>(
        loadProc("vkDestroyAccelerationStructureKHR"));
    pfnGetASBuildSizes_ = reinterpret_cast<PFN_vkGetAccelerationStructureBuildSizesKHR>(
        loadProc("vkGetAccelerationStructureBuildSizesKHR"));
    pfnCmdBuildAS_ = reinterpret_cast<PFN_vkCmdBuildAccelerationStructuresKHR>(
        loadProc("vkCmdBuildAccelerationStructuresKHR"));
    pfnGetASDeviceAddress_ = reinterpret_cast<PFN_vkGetAccelerationStructureDeviceAddressKHR>(
        loadProc("vkGetAccelerationStructureDeviceAddressKHR"));

    VkPhysicalDeviceAccelerationStructurePropertiesKHR asProperties{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR};
    VkPhysicalDeviceProperties2 properties2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
    properties2.pNext = &asProperties;
    vkGetPhysicalDeviceProperties2(physicalDevice_, &properties2);
    scratchAlignment_ = std::max<VkDeviceSize>(
        asProperties.minAccelerationStructureScratchOffsetAlignment, 1);

    createBottomLevel(scene);
    createTopLevel();
    std::printf("[rt] BLAS %u triangles, TLAS %u instances (scratch align %llu)\n",
        triangleCount_, instanceCount_, static_cast<unsigned long long>(scratchAlignment_));
}

void MeshletRenderer::destroyAccelerationStructures() {
    if (device_ == VK_NULL_HANDLE) {
        return;
    }
    if (pfnDestroyAccelerationStructure_ != nullptr) {
        if (tlas_ != VK_NULL_HANDLE) {
            pfnDestroyAccelerationStructure_(device_, tlas_, nullptr);
        }
        if (blas_ != VK_NULL_HANDLE) {
            pfnDestroyAccelerationStructure_(device_, blas_, nullptr);
        }
    }
    tlas_ = VK_NULL_HANDLE;
    blas_ = VK_NULL_HANDLE;
    if (allocator_ != VK_NULL_HANDLE) {
        if (tlasInstanceBuffer_ != VK_NULL_HANDLE) {
            vmaDestroyBuffer(allocator_, tlasInstanceBuffer_, tlasInstanceAllocation_);
            tlasInstanceBuffer_ = VK_NULL_HANDLE;
            tlasInstanceAllocation_ = VK_NULL_HANDLE;
        }
        if (tlasBuffer_ != VK_NULL_HANDLE) {
            vmaDestroyBuffer(allocator_, tlasBuffer_, tlasAllocation_);
            tlasBuffer_ = VK_NULL_HANDLE;
            tlasAllocation_ = VK_NULL_HANDLE;
        }
        if (blasBuffer_ != VK_NULL_HANDLE) {
            vmaDestroyBuffer(allocator_, blasBuffer_, blasAllocation_);
            blasBuffer_ = VK_NULL_HANDLE;
            blasAllocation_ = VK_NULL_HANDLE;
        }
    }
    tlasDeviceAddress_ = 0;
}

void MeshletRenderer::recordFrame(VkCommandBuffer cmd, VkImageView swapchainView, VkExtent2D extent) {
    const auto cpuRecordStart = std::chrono::steady_clock::now();
    if (pendingFrame_) {
        collectFrameStats();
    }
    const bool resetLightHistory = lightHistoryResetFrames_ > 0;
    const VkExtent2D outputExtent = (outputExtent_.width > 0 && outputExtent_.height > 0)
        ? outputExtent_ : extent;
    const VkExtent2D renderExtent = (renderExtent_.width > 0 && renderExtent_.height > 0)
        ? renderExtent_ : outputExtent;
    extent = renderExtent;
    dlssActive_ = false;
    dlssRrActive_ = false;
    dlssRequestedThisFrame_ = (settings_.dlssEnabled ||
        (!settings_.dlssPreset.empty() && settings_.dlssPreset != "off")) && dlssRuntime().ready();
    // Frame generation (DLSS-G) needs fresh depth + DLSS motion vectors even
    // when Super Resolution is off (native resolution + MFG).
    const bool frameGenMvecRequestedThisFrame = !settings_.dlssFrameGen.empty() &&
        settings_.dlssFrameGen != "off" && dlssRuntime().frameGenerationReady() &&
        !dlssRequestedThisFrame_;
    dlssRrRequestedThisFrame_ = dlssRequestedThisFrame_ && settings_.dlssRayReconstruction &&
        settings_.giEnabled && !dlssRrFailed_ && dlssRuntime().rayReconstructionReady() &&
        rrDiffuseAlbedoImage_ != VK_NULL_HANDLE && rrSpecularAlbedoImage_ != VK_NULL_HANDLE &&
        rrSpecHitDistanceImage_ != VK_NULL_HANDLE;
    updateOpticsBuffer();
    updateLightingBuffer();
    updatePointLights();
    ensureSharcCapacity(settings_.sharcCapacityPow2);
    if (timingSupported_) {
        vkCmdResetQueryPool(cmd, queryPool_, 0, kTimestampCount);
    }
    auto writeTimestamp = [&](uint32_t index) {
        if (timingSupported_) {
            vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, queryPool_, index);
        }
    };
    writeTimestamp(0);

    const bool occlusionEnabled = frameCounter_ > 0;
    const uint32_t maxMip = hiZMipCount_ > 0 ? hiZMipCount_ - 1 : 0;
    const bool rainDepthActive = (weatherLive_.wetness > 0.0005f || weatherLive_.rainIntensity > 0.0005f ||
                                 rainDepthDirty_) &&
                                 rainDepthImage_ != VK_NULL_HANDLE && rainDepthPipeline_ != VK_NULL_HANDLE;
    updateDust(deltaTime_);
    const bool rainActive = weatherLive_.rainIntensity > 0.0005f && rainParticleCount_ > 0u &&
                            rainParticleBuffer_ != VK_NULL_HANDLE && rainParticlePipeline_ != VK_NULL_HANDLE &&
                            rainHdrImage_ != VK_NULL_HANDLE && rainPipeline_ != VK_NULL_HANDLE;
    const bool dustActive = dustActiveCount_ > 0u && dustBuffer_ != VK_NULL_HANDLE &&
                            dustPipeline_ != VK_NULL_HANDLE && rainHdrImage_ != VK_NULL_HANDLE;

    // ------------------------------------------------------------ 1. cull pass
    vkCmdFillBuffer(cmd, drawCountBuffer_, 0, sizeof(uint32_t), 0);
    memoryBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
    memoryBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, cullPipeline_);
    VkDescriptorSet sets[2] = {bindlessSet_, descriptorSet_};
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, computeLayout_, 0, 2, sets, 0, nullptr);
    CullPush cullPush{activeCandidateCount_, 0u, maxMip,
        occlusionEnabled ? 1u : 0u};
    vkCmdPushConstants(cmd, computeLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(cullPush), &cullPush);
    const uint32_t totalCandidates = activeCandidateCount_;
    vkCmdDispatch(cmd, (totalCandidates + kCullGroupSize - 1) / kCullGroupSize, 1, 1);

    memoryBarrier(cmd,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT,
        VK_ACCESS_SHADER_WRITE_BIT,
        VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_INDIRECT_COMMAND_READ_BIT);
    writeTimestamp(1);

    // ------------------------------------------- 1b. skinned NPC vertex upload
    if (npcSkinUploadPending_ && npcSkinStaging_ != VK_NULL_HANDLE && npcVertexCount_ > 0u &&
        vertexBuffer_ != VK_NULL_HANDLE) {
        VkBufferCopy npcCopy{};
        npcCopy.size = static_cast<VkDeviceSize>(npcVertexCount_) * sizeof(Vertex);
        npcCopy.srcOffset = 0;
        npcCopy.dstOffset = static_cast<VkDeviceSize>(npcVertexOffset_) * sizeof(Vertex);
        vkCmdCopyBuffer(cmd, npcSkinStaging_, vertexBuffer_, 1, &npcCopy);
        VkMemoryBarrier npcBarrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        npcBarrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        npcBarrier.dstAccessMask = VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_PIPELINE_STAGE_VERTEX_INPUT_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT |
                VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            0, 1, &npcBarrier, 0, nullptr, 0, nullptr);
        npcSkinUploadPending_ = false;
    }
    // Step 11: skinned rigged actors (animals + characters) vertex upload +
    // batched in-frame BLAS refit (no immediateSubmit / no queue wait).
    {
        bool anySkinnedCopy = false;
        const glm::vec3 skinCamPos = nrdCameraValid_
            ? glm::vec3(glm::inverse(nrdView_)[3]) : glm::vec3(0.0f);
        for (SkinnedInstance& inst : skinnedInstances_) {
            if (!inst.uploadPending || inst.staging == VK_NULL_HANDLE || inst.vertexCount == 0u ||
                vertexBuffer_ == VK_NULL_HANDLE) {
                continue;
            }
            VkBufferCopy copy{};
            copy.size = static_cast<VkDeviceSize>(inst.vertexCount) * sizeof(Vertex);
            copy.srcOffset = 0;
            copy.dstOffset = static_cast<VkDeviceSize>(inst.vertexOffset) * sizeof(Vertex);
            vkCmdCopyBuffer(cmd, inst.staging, vertexBuffer_, 1, &copy);
            bool refit = accelManagerReady_ && accelManager_.hasBlas(inst.meshHandle);
            if (refit && inst.bodyIndex < sandboxBodies_.size()) {
                const SandboxBody& b = sandboxBodies_[inst.bodyIndex];
                if (b.noTlas) {
                    refit = false;
                } else if (b.tlasCullDistance > 0.0f && nrdCameraValid_ &&
                           glm::distance(glm::vec3(b.current[3]), skinCamPos) > b.tlasCullDistance) {
                    refit = false;
                }
            }
            if (refit) {
                accelManager_.recordBlasUpdate(cmd, inst.meshHandle, inst.staging, 0, inst.vertexCount);
            }
            inst.uploadPending = false;
            anySkinnedCopy = true;
        }
        if (anySkinnedCopy) {
            VkMemoryBarrier skinnedBarrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
            skinnedBarrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            skinnedBarrier.dstAccessMask = VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT |
                VK_ACCESS_SHADER_READ_BIT;
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                VK_PIPELINE_STAGE_VERTEX_INPUT_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT |
                    VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                0, 1, &skinnedBarrier, 0, nullptr, 0, nullptr);
        }
        // Rebuild the TLAS in-frame after all BLAS refits (recordTlasUpdate adds
        // the AS_BUILD_WRITE -> AS_BUILD_READ barrier and TLAS visibility barrier).
        if (accelManagerReady_) {
            std::string tlasError;
            if (!accelManager_.recordTlasUpdate(cmd, pendingTlasInstances_, tlasError)) {
                std::fprintf(stderr, "[rt] TLAS record failed: %s\n", tlasError.c_str());
            }
        }
    }

    // ------------------------------------------------------ 2. visibility pass
    {
        VkImageMemoryBarrier toAttachment[2]{};
        toAttachment[0].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        toAttachment[0].srcAccessMask = 0;
        toAttachment[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        toAttachment[0].oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        toAttachment[0].newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        toAttachment[0].srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toAttachment[0].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toAttachment[0].image = visibilityImage_;
        toAttachment[0].subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};

        toAttachment[1].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        toAttachment[1].srcAccessMask = 0;
        toAttachment[1].dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT |
                                         VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT;
        toAttachment[1].oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        toAttachment[1].newLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
        toAttachment[1].srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toAttachment[1].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toAttachment[1].image = depthImage_;
        toAttachment[1].subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};

        vkCmdPipelineBarrier(cmd,
            VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT,
            0, 0, nullptr, 0, nullptr, 2, toAttachment);

        VkClearValue visClear{};
        visClear.color.uint32[0] = 0xFFFFFFFFu;
        visClear.color.uint32[1] = 0xFFFFFFFFu;
        visClear.color.uint32[2] = 0;
        visClear.color.uint32[3] = 0;
        VkClearValue depthClear{};
        depthClear.depthStencil.depth = 1.0f;
        depthClear.depthStencil.stencil = 0;

        VkRenderingAttachmentInfo colorAttachment{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        colorAttachment.imageView = visibilityView_;
        colorAttachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        colorAttachment.clearValue = visClear;

        VkRenderingAttachmentInfo depthAttachment{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        depthAttachment.imageView = depthView_;
        depthAttachment.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
        depthAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        depthAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        depthAttachment.clearValue = depthClear;

        VkRenderingInfo renderingInfo{VK_STRUCTURE_TYPE_RENDERING_INFO};
        renderingInfo.renderArea = {{0, 0}, extent};
        renderingInfo.layerCount = 1;
        renderingInfo.colorAttachmentCount = 1;
        renderingInfo.pColorAttachments = &colorAttachment;
        renderingInfo.pDepthAttachment = &depthAttachment;

        vkCmdBeginRendering(cmd, &renderingInfo);
        VkViewport viewport{0.0f, 0.0f, static_cast<float>(extent.width), static_cast<float>(extent.height),
            0.0f, 1.0f};
        vkCmdSetViewport(cmd, 0, 1, &viewport);
        VkRect2D scissor{{0, 0}, extent};
        vkCmdSetScissor(cmd, 0, 1, &scissor);

        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, visibilityPipeline_);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, graphicsLayout_, 0, 2, sets, 0, nullptr);
        const VkDeviceSize vertexOffset = 0;
        vkCmdBindVertexBuffers(cmd, 0, 1, &vertexBuffer_, &vertexOffset);
        vkCmdBindIndexBuffer(cmd, meshletIndexBuffer_, 0, VK_INDEX_TYPE_UINT32);
        vkCmdDrawIndexedIndirectCount(cmd, drawCommandsBuffer_, 0, drawCountBuffer_, 0,
            static_cast<uint32_t>(maxDraws_), sizeof(VkDrawIndexedIndirectCommand));
        vkCmdEndRendering(cmd);

        imageBarrier(cmd, visibilityImage_, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
            VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
        imageBarrier(cmd, depthImage_, VK_IMAGE_ASPECT_DEPTH_BIT,
            VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
    }
    writeTimestamp(2);

    // -------------------------------------------- 2b. weather: rain depth + particles
    if (rainDepthActive) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rainDepthPipeline_);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, computeLayout_, 0, 2, sets, 0, nullptr);
        vkCmdDispatch(cmd, (rainMapResolution_ + 15u) / 16u, (rainMapResolution_ + 15u) / 16u, 1);
        memoryBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
            VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
        if (rainDepthDirty_) {
            ++rainDepthRefreshCount_;
        }
        rainDepthDirty_ = false;
    }
    writeTimestamp(3);
    if (rainActive) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rainParticlePipeline_);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, computeLayout_, 0, 2, sets, 0, nullptr);
        vkCmdDispatch(cmd, (rainParticleCount_ + 63u) / 64u, 1, 1);
        memoryBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT |
                VK_PIPELINE_STAGE_VERTEX_SHADER_BIT,
            VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
    }
    writeTimestamp(4);

    // ---------------------------------------------------------- 3. resolve pass
    {
        auto toColorAttachment = [&](VkImage image) {
            imageBarrier(cmd, image, VK_IMAGE_ASPECT_COLOR_BIT,
                VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                0, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
        };
        toColorAttachment(hdrImage_);
        toColorAttachment(motionImage_);
        toColorAttachment(viewZImage_);
        toColorAttachment(normalRoughImage_);
        toColorAttachment(albedoMetalImage_);
        toColorAttachment(nrdNormalRoughImage_);

        VkClearValue clear{ };
        clear.color.float32[0] = 0.0f;
        clear.color.float32[1] = 0.0f;
        clear.color.float32[2] = 0.0f;
        clear.color.float32[3] = 1.0f;
        VkClearValue clearZero{};
        clearZero.color.float32[0] = 0.0f;
        clearZero.color.float32[1] = 0.0f;
        clearZero.color.float32[2] = 0.0f;
        clearZero.color.float32[3] = 0.0f;
        VkClearValue normalClear{};
        normalClear.color.float32[0] = 0.0f;
        normalClear.color.float32[1] = 0.0f;
        normalClear.color.float32[2] = 0.0f;
        normalClear.color.float32[3] = 1.0f;
        VkRenderingAttachmentInfo colorAttachments[6]{};
        const VkImageView resolveViews[6] = {
            hdrView_, motionView_, viewZView_, normalRoughView_, albedoMetalView_, nrdNormalRoughView_};
        const VkClearValue resolveClears[6] = {clear, clearZero, clearZero, normalClear, clearZero, clearZero};
        for (int i = 0; i < 6; ++i) {
            colorAttachments[i].sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
            colorAttachments[i].imageView = resolveViews[i];
            colorAttachments[i].imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            colorAttachments[i].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
            colorAttachments[i].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            colorAttachments[i].clearValue = resolveClears[i];
        }

        VkRenderingInfo renderingInfo{VK_STRUCTURE_TYPE_RENDERING_INFO};
        renderingInfo.renderArea = {{0, 0}, extent};
        renderingInfo.layerCount = 1;
        renderingInfo.colorAttachmentCount = 6;
        renderingInfo.pColorAttachments = colorAttachments;

        vkCmdBeginRendering(cmd, &renderingInfo);
        VkViewport viewport{0.0f, 0.0f, static_cast<float>(extent.width), static_cast<float>(extent.height),
            0.0f, 1.0f};
        vkCmdSetViewport(cmd, 0, 1, &viewport);
        VkRect2D scissor{{0, 0}, extent};
        vkCmdSetScissor(cmd, 0, 1, &scissor);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, resolvePipeline_);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, graphicsLayout_, 0, 2, sets, 0, nullptr);
        vkCmdDraw(cmd, 3, 1, 0, 0);
        vkCmdEndRendering(cmd);

        for (int i = 0; i < 6; ++i) {
            const VkImage images[6] = {
                hdrImage_, motionImage_, viewZImage_, normalRoughImage_, albedoMetalImage_,
                nrdNormalRoughImage_};
            const VkImageLayout dstLayout = (i == 1) ? VK_IMAGE_LAYOUT_GENERAL
                                                     : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            imageBarrier(cmd, images[i], VK_IMAGE_ASPECT_COLOR_BIT,
                VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, dstLayout,
                VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
        }
    }
    writeTimestamp(5);

    // ------------------------------------- 3a0. SHaRC update + resolve + query
    const bool sharcActive = settings_.giEnabled && settings_.sharcEnabled &&
                             sharcParamsBuffer_ != VK_NULL_HANDLE && sharcCapacity_ > 0 &&
                             nrdCameraValid_;
    if (sharcActive && !lastSharcActive_) {
        sharcNeedsClear_ = true;
        sharcFrameIndex_ = 0;
    }
    lastSharcActive_ = sharcActive;
    if (sharcActive && sharcNeedsClear_) {
        vkCmdFillBuffer(cmd, sharcHashBuffer_, 0, VK_WHOLE_SIZE, 0);
        vkCmdFillBuffer(cmd, sharcAccumBuffer_, 0, VK_WHOLE_SIZE, 0);
        vkCmdFillBuffer(cmd, sharcResolvedBuffer_, 0, VK_WHOLE_SIZE, 0);
        memoryBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
        sharcNeedsClear_ = false;
        sharcFrameIndex_ = 0;
    }
    updateSharcParamsBuffer();
    if (sharcActive) {
        for (const SharcAabb& box : pendingSharcInvalidations_) {
            struct InvPush {
                float bmin[4];
                float bmax[4];
            } inv{};
            inv.bmin[0] = box.min.x;
            inv.bmin[1] = box.min.y;
            inv.bmin[2] = box.min.z;
            inv.bmax[0] = box.max.x;
            inv.bmax[1] = box.max.y;
            inv.bmax[2] = box.max.z;
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, sharcInvalidatePipeline_);
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, computeLayout_, 0, 2, sets, 0, nullptr);
            vkCmdPushConstants(cmd, computeLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(inv), &inv);
            vkCmdDispatch(cmd, (sharcCapacity_ + 63u) / 64u, 1, 1);
            memoryBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
        }
        pendingSharcInvalidations_.clear();
        const uint32_t tileSize = static_cast<uint32_t>(std::max(settings_.sharcUpdateTileSize, 1));
        const uint32_t tilesX = (extent.width + tileSize - 1u) / tileSize;
        const uint32_t tilesY = (extent.height + tileSize - 1u) / tileSize;
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, sharcUpdatePipeline_);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, computeLayout_, 0, 2, sets, 0, nullptr);
        vkCmdDispatch(cmd, (tilesX + 7u) / 8u, (tilesY + 7u) / 8u, 1);
        memoryBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
    }
    writeTimestamp(6);
    if (sharcActive) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, sharcResolvePipeline_);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, computeLayout_, 0, 2, sets, 0, nullptr);
        vkCmdDispatch(cmd, (sharcCapacity_ + 63u) / 64u, 1, 1);
        memoryBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
    }
    // Advance the GI sample seed every frame even when SHaRC is off: gi.comp
    // hashes sharcBlock.frameIndex into the per-pixel RNG, so a stalled index
    // froze the 1-spp GI noise into a screen-space pattern that NRD, TAA and the
    // temporal passes could not average away (speckle on skinned actors).
    ++sharcFrameIndex_;
    writeTimestamp(7);

    // ------------------------------------------- 3a. GI query + soft shadows
    if (settings_.giEnabled) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, giPipeline_);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, computeLayout_, 0, 2, sets, 0, nullptr);
        vkCmdDispatch(cmd, (extent.width + 15u) / 16u, (extent.height + 15u) / 16u, 1);
        memoryBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
    }
    writeTimestamp(8);

    // ------------------------------------------- 3a1. NRD REBLUR + SIGMA
    const bool nrdActive = settings_.denoiserEnabled && settings_.giEnabled &&
                           nrd_.initialized() && nrdCameraValid_ && !dlssRrRequestedThisFrame_;
    if (nrdActive && (!lastNrdActive_ || resetLightHistory)) {
        nrd_.requestReset();
    }
    lastNrdActive_ = nrdActive;
    if (nrdActive) {
        NrdVkDenoiser::FrameParams fp{};
        fp.motionView = motionView_;
        fp.viewZView = viewZView_;
        fp.normalRoughView = nrdNormalRoughView_;
        fp.diffInputView = nrdDiffInputView_;
        fp.specInputView = nrdSpecInputView_;
        fp.penumbraView = nrdPenumbraView_;
        fp.diffOutView = nrdDiffOutView_;
        fp.specOutView = nrdSpecOutView_;
        fp.shadowOutView = nrdShadowOutView_;
        fp.motionLayout = VK_IMAGE_LAYOUT_GENERAL;
        fp.viewZLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        fp.normalRoughLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        fp.width = extent.width;
        fp.height = extent.height;
        std::memcpy(fp.viewToClip, &nrdProj_[0][0], sizeof(fp.viewToClip));
        std::memcpy(fp.prevViewToClip, &nrdPrevProj_[0][0], sizeof(fp.prevViewToClip));
        std::memcpy(fp.worldToView, &nrdView_[0][0], sizeof(fp.worldToView));
        std::memcpy(fp.prevWorldToView, &nrdPrevView_[0][0], sizeof(fp.prevWorldToView));
        const float invW = 1.0f / std::max(static_cast<float>(extent.width), 1.0f);
        const float invH = 1.0f / std::max(static_cast<float>(extent.height), 1.0f);
        fp.cameraJitter[0] = nrdJitterPixels_.x * invW;
        fp.cameraJitter[1] = nrdJitterPixels_.y * invH;
        fp.cameraJitterPrev[0] = nrdJitterPixels_.z * invW;
        fp.cameraJitterPrev[1] = nrdJitterPixels_.w * invH;
        const float cosEl = std::cos(weatherLive_.sunElevation);
        fp.lightDir[0] = std::sin(weatherLive_.sunAzimuth) * cosEl;
        fp.lightDir[1] = std::sin(weatherLive_.sunElevation);
        fp.lightDir[2] = std::cos(weatherLive_.sunAzimuth) * cosEl;
        // NRD temporal accumulation must follow the real frame time: a fixed
        // 1/60 step ghosts at 30 fps and under-accumulates at 144 fps.
        fp.timeDeltaSeconds = std::clamp(deltaTime_, 0.0001f, 0.1f);
        const bool began = nrd_.beginFrame(fp);
        if (began) {
            // GI pack writes and prior-frame pool writes must be visible to NRD.
            if (!nrd_.recordGroup(cmd, NrdVkDenoiser::kReblurIdentifier)) {
                std::printf("[nrd] REBLUR dispatch failed: %s\n", nrd_.error().c_str());
            }
        }
        writeTimestamp(9);
        // SIGMA shadow denoise output is not consumed by any shader (sun visibility
        // is already sampled spatially in resolve); skipping the group saves ~1 ms
        // of GPU time per frame at 4K.
        if (began) {
            memoryBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
        }
        writeTimestamp(10);
    } else {
        writeTimestamp(9);
        writeTimestamp(10);
    }

    // ---------------------------------- 3a3. volumetric god rays + neural mask
    const bool volActive = settings_.volumetricEnabled && volumetricPipeline_ != VK_NULL_HANDLE &&
        volumetricTemporalPipeline_ != VK_NULL_HANDLE && volRawImage_ != VK_NULL_HANDLE &&
        volExtent_.width > 0 && volExtent_.height > 0;
    if (volActive && (!lastVolumetricActive_ || resetLightHistory)) {
        volHistoryValid_ = false;
        volHistoryParity_ = 0;
    }
    if (volActive) {
        const uint32_t vx = (volExtent_.width + 15u) / 16u;
        const uint32_t vy = (volExtent_.height + 15u) / 16u;
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, volumetricPipeline_);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, computeLayout_, 0, 2, sets, 0, nullptr);
        vkCmdDispatch(cmd, vx, vy, 1);
        memoryBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
        struct VolTemporalPush {
            int32_t parity;
            float blend;
            float reset;
            float pad0;
        };
        VolTemporalPush vp{};
        vp.parity = static_cast<int32_t>(volHistoryParity_);
        vp.blend = std::clamp(settings_.volumetricTemporalBlend, 0.01f, 1.0f);
        vp.reset = volHistoryValid_ ? 0.0f : 1.0f;
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, volumetricTemporalPipeline_);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, computeLayout_, 0, 2, sets, 0, nullptr);
        vkCmdPushConstants(cmd, computeLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(vp), &vp);
        vkCmdDispatch(cmd, vx, vy, 1);
        memoryBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
        volHistoryValid_ = true;
    }
    lastVolumetricActive_ = volActive;
    // The Neural Rendering Mask is consumed only by the DLSS 5 plugin; when the
    // feature is off (no plugin present) skip the full-resolution pass.
    if (neuralMaskPipeline_ != VK_NULL_HANDLE && neuralMaskImage_ != VK_NULL_HANDLE &&
        (settings_.dlss5Enabled || settings_.dlss5MaskMode != 0)) {
        struct NeuralMaskPush {
            int32_t mode;
            float intensity;
            float tone;
            float pad0;
        };
        NeuralMaskPush np{};
        np.mode = std::clamp(settings_.dlss5MaskMode, 0, 2);
        np.intensity = std::clamp(settings_.dlss5Intensity, 0.0f, 1.0f);
        np.tone = settings_.dlss5Tone;
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, neuralMaskPipeline_);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, computeLayout_, 0, 2, sets, 0, nullptr);
        vkCmdPushConstants(cmd, computeLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(np), &np);
        vkCmdDispatch(cmd, (extent.width + 15u) / 16u, (extent.height + 15u) / 16u, 1);
        memoryBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
    }
    writeTimestamp(11);

    // --------------------------------------------------- 3a2. composite pass
    {
        struct CompositePush {
            float volParity;
            float volBlend;
            float pad0;
            float pad1;
        };
        CompositePush cp{};
        cp.volParity = static_cast<float>(volHistoryParity_);
        cp.volBlend = settings_.volumetricTemporalBlend;
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, compositePipeline_);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, computeLayout_, 0, 2, sets, 0, nullptr);
        vkCmdPushConstants(cmd, computeLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(cp), &cp);
        vkCmdDispatch(cmd, (extent.width + 15u) / 16u, (extent.height + 15u) / 16u, 1);
        memoryBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
            VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
    }
    if (volActive) {
        volHistoryParity_ ^= 1u;
    }
    writeTimestamp(12);

    // ------------------------------------------------------- 3b. auto exposure
    {
        vkCmdFillBuffer(cmd, histogramBuffer_, 0, 256u * sizeof(uint32_t), 0);
        memoryBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);

        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, exposureHistogramPipeline_);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, computeLayout_, 0, 2, sets, 0, nullptr);
        vkCmdDispatch(cmd, (extent.width + 15u) / 16u, (extent.height + 15u) / 16u, 1);

        memoryBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);

        struct ExposurePush {
            float deltaTime;
            float pad0;
            float pad1;
            float pad2;
        };
        ExposurePush push{};
        push.deltaTime = std::clamp(deltaTime_, 0.0001f, 0.1f);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, exposureAdaptPipeline_);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, computeLayout_, 0, 2, sets, 0, nullptr);
        vkCmdPushConstants(cmd, computeLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
        vkCmdDispatch(cmd, 1, 1, 1);

        memoryBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
            VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
    }
    writeTimestamp(13);

    // ------------------------------------------------------ 3c. TAA / DLSS
    if ((dlssRequestedThisFrame_ || frameGenMvecRequestedThisFrame) &&
        dlssMvecPipeline_ != VK_NULL_HANDLE &&
        dlssMvecSet_ != VK_NULL_HANDLE && dlssMvecImage_ != VK_NULL_HANDLE &&
        taaOutImage_ != VK_NULL_HANDLE && compositeImage_ != VK_NULL_HANDLE &&
        depthImage_ != VK_NULL_HANDLE && depthView_ != VK_NULL_HANDLE &&
        motionImage_ != VK_NULL_HANDLE && motionView_ != VK_NULL_HANDLE) {
        // Pack the resolved motion vectors into RG16F (DLSS input format).
        imageBarrier(cmd, dlssMvecImage_, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
            VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, VK_ACCESS_SHADER_WRITE_BIT);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, dlssMvecPipeline_);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, dlssMvecPipelineLayout_, 0, 1,
            &dlssMvecSet_, 0, nullptr);
        vkCmdDispatch(cmd, (extent.width + 15u) / 16u, (extent.height + 15u) / 16u, 1);
        memoryBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
            VK_ACCESS_SHADER_READ_BIT);

        DlssFrameResources fr{};
        fr.frameIndex = frameCounter_;
        fr.renderWidth = extent.width;
        fr.renderHeight = extent.height;
        fr.outputWidth = outputExtent.width;
        fr.outputHeight = outputExtent.height;
        fr.preset = (!settings_.dlssPreset.empty() && settings_.dlssPreset != "off")
            ? settings_.dlssPreset : std::string("dlaa");
        fr.colorIn = compositeImage_;
        fr.colorInView = compositeView_;
        fr.colorInFormat = kCompositeFormat;
        fr.colorInUsage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
            VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        fr.colorOut = taaOutImage_;
        fr.colorOutView = taaOutView_;
        fr.colorOutFormat = kHdrFormat;
        fr.colorOutUsage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
            VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        fr.depth = depthImage_;
        fr.depthView = depthView_;
        fr.depthFormat = kDepthFormat;
        fr.depthUsage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
            VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        fr.mvec = dlssMvecImage_;
        fr.mvecView = dlssMvecView_;
        fr.mvecFormat = kDlssMvecFormat;
        fr.mvecUsage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
            VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        std::memcpy(fr.camera.view, &nrdView_[0][0], sizeof(float) * 16);
        std::memcpy(fr.camera.prevView, &nrdPrevView_[0][0], sizeof(float) * 16);
        glm::mat4 projVk = nrdProj_;
        projVk[1][1] *= -1.0f;
        glm::mat4 prevProjVk = nrdPrevProj_;
        prevProjVk[1][1] *= -1.0f;
        std::memcpy(fr.camera.proj, &projVk[0][0], sizeof(float) * 16);
        std::memcpy(fr.camera.prevProj, &prevProjVk[0][0], sizeof(float) * 16);
        fr.camera.jitterX = nrdJitterPixels_.x;
        fr.camera.jitterY = nrdJitterPixels_.y;
        // Same history-reset trigger as NRD/TAA/volumetrics so DLSS SR and Ray
        // Reconstruction never ghost the old wall after a fresh break.
        fr.camera.reset = (frameCounter_ == 0 || resetLightHistory);
        const glm::mat4 invView = glm::inverse(nrdView_);
        const glm::vec3 camPos(invView[3]);
        const glm::vec3 camRight(nrdView_[0][0], nrdView_[1][0], nrdView_[2][0]);
        const glm::vec3 camUp(nrdView_[0][1], nrdView_[1][1], nrdView_[2][1]);
        const glm::vec3 camFwd(-nrdView_[0][2], -nrdView_[1][2], -nrdView_[2][2]);
        fr.camera.cameraPos[0] = camPos.x;
        fr.camera.cameraPos[1] = camPos.y;
        fr.camera.cameraPos[2] = camPos.z;
        fr.camera.cameraRight[0] = camRight.x;
        fr.camera.cameraRight[1] = camRight.y;
        fr.camera.cameraRight[2] = camRight.z;
        fr.camera.cameraUp[0] = camUp.x;
        fr.camera.cameraUp[1] = camUp.y;
        fr.camera.cameraUp[2] = camUp.z;
        fr.camera.cameraForward[0] = camFwd.x;
        fr.camera.cameraForward[1] = camFwd.y;
        fr.camera.cameraForward[2] = camFwd.z;
        const float nearZ = (std::abs(nrdProj_[2][2]) > 1e-6f) ? (nrdProj_[2][3] / nrdProj_[2][2]) : 0.1f;
        const float farDenom = nrdProj_[2][2] + 1.0f;
        const float farZ = (std::abs(farDenom) > 1e-6f) ? (nrdProj_[2][3] / farDenom) : 1000.0f;
        fr.camera.nearZ = nearZ;
        fr.camera.farZ = farZ;
        fr.camera.fovY = 2.0f * std::atan(1.0f / std::max(nrdProj_[1][1], 1e-4f));
        fr.camera.aspect = nrdProj_[1][1] / std::max(nrdProj_[0][0], 1e-6f);
        const bool rrRequested = dlssRrRequestedThisFrame_ && normalRoughImage_ != VK_NULL_HANDLE &&
            normalRoughView_ != VK_NULL_HANDLE && rrDiffuseAlbedoImage_ != VK_NULL_HANDLE &&
            rrDiffuseAlbedoView_ != VK_NULL_HANDLE && rrSpecularAlbedoImage_ != VK_NULL_HANDLE &&
            rrSpecularAlbedoView_ != VK_NULL_HANDLE && rrSpecHitDistanceImage_ != VK_NULL_HANDLE &&
            rrSpecHitDistanceView_ != VK_NULL_HANDLE;
        bool rrOk = false;
        if (!dlssRequestedThisFrame_) {
            // Frame generation at native resolution: no SR/RR evaluate this
            // frame, but Streamline still needs the per-frame camera constants.
            dlssRuntime().submitFrameConstants(fr.camera, fr.frameIndex);
        } else if (rrRequested) {
            const VkImageUsageFlags guideUsage =
                VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
            fr.normalRough = normalRoughImage_;
            fr.normalRoughView = normalRoughView_;
            fr.normalRoughFormat = kNormalRoughFormat;
            fr.normalRoughUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
            fr.diffuseAlbedo = rrDiffuseAlbedoImage_;
            fr.diffuseAlbedoView = rrDiffuseAlbedoView_;
            fr.diffuseAlbedoFormat = kRrAlbedoFormat;
            fr.diffuseAlbedoUsage = guideUsage;
            fr.specularAlbedo = rrSpecularAlbedoImage_;
            fr.specularAlbedoView = rrSpecularAlbedoView_;
            fr.specularAlbedoFormat = kRrAlbedoFormat;
            fr.specularAlbedoUsage = guideUsage;
            fr.specularHitDistance = rrSpecHitDistanceImage_;
            fr.specularHitDistanceView = rrSpecHitDistanceView_;
            fr.specularHitDistanceFormat = kRrHitDistanceFormat;
            fr.specularHitDistanceUsage = guideUsage;
            memoryBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
            rrOk = dlssRuntime().evaluateRayReconstruction(cmd, fr);
            if (rrOk) {
                dlssRrActive_ = true;
                dlssActive_ = true;
                if (dlssRuntime().rrEvaluateCount() == 1u) {
                    std::printf("[dlss] renderer: Ray Reconstruction active, NRD and TAA bypassed, "
                        "noisy GI + guides fed at %ux%u -> %ux%u\n",
                        extent.width, extent.height, outputExtent.width, outputExtent.height);
                }
            } else {
                dlssRrFailed_ = true;
                std::printf("[dlss] Ray Reconstruction evaluate failed; falling back to NRD + DLSS Super Resolution\n");
            }
        }
        if (dlssRequestedThisFrame_ && !rrOk && dlssRuntime().evaluate(cmd, fr)) {
            dlssActive_ = true;
        }
        if (dlssActive_) {
            memoryBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
        }
    }
    if (!dlssActive_ && (settings_.taaEnabled || dlssRequestedThisFrame_)) {
        const VkExtent2D taaExtent = dlssRequestedThisFrame_ ? outputExtent : extent;
        struct TaaPush {
            float blend;
            float reset;
            float gamma;
        };
        TaaPush push{};
        // New-frame weight floor 0.10 caps history weight at 0.90.
        push.blend = std::clamp(settings_.taaBlend, 0.10f, 1.0f);
        push.reset = (frameCounter_ == 0 || resetLightHistory) ? 1.0f : 0.0f;
        push.gamma = 1.25f;
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, taaPipeline_);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, computeLayout_, 0, 2, sets, 0, nullptr);
        vkCmdPushConstants(cmd, computeLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
        vkCmdDispatch(cmd, (taaExtent.width + 15u) / 16u, (taaExtent.height + 15u) / 16u, 1);

        VkImageMemoryBarrier toTransfer{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        toTransfer.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        toTransfer.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        toTransfer.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
        toTransfer.newLayout = VK_IMAGE_LAYOUT_GENERAL;
        toTransfer.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toTransfer.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toTransfer.image = taaOutImage_;
        toTransfer.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
            0, 0, nullptr, 0, nullptr, 1, &toTransfer);
        VkImageCopy copyRegion{};
        copyRegion.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copyRegion.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copyRegion.extent = {taaExtent.width, taaExtent.height, 1};
        vkCmdCopyImage(cmd, taaOutImage_, VK_IMAGE_LAYOUT_GENERAL, taaHistoryImage_,
            VK_IMAGE_LAYOUT_GENERAL, 1, &copyRegion);
        memoryBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
    }
    writeTimestamp(14);

    // ------------------------------- 3d. rain streaks and break dust (post-TAA)
    // The post-particle copy always runs so tonemap can read the particle HDR
    // target unconditionally; rain and dust draws are skipped when inactive.
    {
        const VkImage srcImage = (settings_.taaEnabled || dlssActive_ || dlssRequestedThisFrame_)
            ? taaOutImage_ : compositeImage_;
        if (spatialUpscaleActive_ && upscalePipeline_ != VK_NULL_HANDLE && taaOutImage_ != VK_NULL_HANDLE) {
            // Non-DLSS spatial upscale: sample taaOut (render extent) with Catmull-Rom
            // and write the HDR frame at output resolution into rainHdrImage_.
            memoryBarrier(cmd,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
                VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_ACCESS_SHADER_READ_BIT);
            imageBarrier(cmd, rainHdrImage_, VK_IMAGE_ASPECT_COLOR_BIT,
                VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                0, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
            VkRenderingAttachmentInfo upscaleAttachment{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
            upscaleAttachment.imageView = rainHdrView_;
            upscaleAttachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            upscaleAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            upscaleAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            VkRenderingInfo upscaleInfo{VK_STRUCTURE_TYPE_RENDERING_INFO};
            upscaleInfo.renderArea = {{0, 0}, outputExtent};
            upscaleInfo.layerCount = 1;
            upscaleInfo.colorAttachmentCount = 1;
            upscaleInfo.pColorAttachments = &upscaleAttachment;
            vkCmdBeginRendering(cmd, &upscaleInfo);
            VkViewport upscaleViewport{0.0f, 0.0f, static_cast<float>(outputExtent.width),
                static_cast<float>(outputExtent.height), 0.0f, 1.0f};
            vkCmdSetViewport(cmd, 0, 1, &upscaleViewport);
            VkRect2D upscaleScissor{{0, 0}, outputExtent};
            vkCmdSetScissor(cmd, 0, 1, &upscaleScissor);
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, upscalePipeline_);
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, graphicsLayout_, 0, 2, sets, 0, nullptr);
            vkCmdDraw(cmd, 3, 1, 0, 0);
            vkCmdEndRendering(cmd);
            imageBarrier(cmd, rainHdrImage_, VK_IMAGE_ASPECT_COLOR_BIT,
                VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
        } else {
        memoryBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
        imageBarrier(cmd, rainHdrImage_, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
            0, VK_ACCESS_TRANSFER_WRITE_BIT);
        VkImageCopy copyRegion{};
        copyRegion.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copyRegion.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copyRegion.extent = {outputExtent.width, outputExtent.height, 1};
        vkCmdCopyImage(cmd, srcImage, VK_IMAGE_LAYOUT_GENERAL, rainHdrImage_,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copyRegion);
        imageBarrier(cmd, rainHdrImage_, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
        }
        VkRenderingAttachmentInfo rainAttachment{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        rainAttachment.imageView = rainHdrView_;
        rainAttachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        rainAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        rainAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderingInfo rainInfo{VK_STRUCTURE_TYPE_RENDERING_INFO};
        rainInfo.renderArea = {{0, 0}, outputExtent};
        rainInfo.layerCount = 1;
        rainInfo.colorAttachmentCount = 1;
        rainInfo.pColorAttachments = &rainAttachment;
        vkCmdBeginRendering(cmd, &rainInfo);
        VkViewport rainViewport{0.0f, 0.0f, static_cast<float>(outputExtent.width),
            static_cast<float>(outputExtent.height), 0.0f, 1.0f};
        vkCmdSetViewport(cmd, 0, 1, &rainViewport);
        VkRect2D rainScissor{{0, 0}, outputExtent};
        vkCmdSetScissor(cmd, 0, 1, &rainScissor);
        if (rainActive) {
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, rainPipeline_);
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, graphicsLayout_, 0, 2, sets, 0, nullptr);
            vkCmdDraw(cmd, 6, rainParticleCount_, 0, 0);
        }
        if (dustActive) {
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, dustPipeline_);
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, graphicsLayout_, 0, 2, sets, 0, nullptr);
            vkCmdDraw(cmd, 6, dustActiveCount_, 0, 0);
        }
        vkCmdEndRendering(cmd);
        imageBarrier(cmd, rainHdrImage_, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
            VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
    }
    writeTimestamp(15);

    // ------------------------------------------ 3e. first-person hands (pre-tonemap)
    if (viewmodelVisible_ && viewmodelMeshReady_ && viewmodelIndexCount_ > 0 &&
        viewmodelPipeline_ != VK_NULL_HANDLE && viewmodelDepthImage_ != VK_NULL_HANDLE &&
        rainHdrImage_ != VK_NULL_HANDLE) {
        imageBarrier(cmd, rainHdrImage_, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT);
        imageBarrier(cmd, viewmodelDepthImage_, VK_IMAGE_ASPECT_DEPTH_BIT,
            VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
            VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
            VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
            0, VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
        VkRenderingAttachmentInfo vmColor{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        vmColor.imageView = rainHdrView_;
        vmColor.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        vmColor.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        vmColor.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderingAttachmentInfo vmDepth{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        vmDepth.imageView = viewmodelDepthView_;
        vmDepth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
        vmDepth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        vmDepth.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        vmDepth.clearValue.depthStencil = {1.0f, 0};
        VkRenderingInfo vmInfo{VK_STRUCTURE_TYPE_RENDERING_INFO};
        vmInfo.renderArea = {{0, 0}, outputExtent};
        vmInfo.layerCount = 1;
        vmInfo.colorAttachmentCount = 1;
        vmInfo.pColorAttachments = &vmColor;
        vmInfo.pDepthAttachment = &vmDepth;
        vkCmdBeginRendering(cmd, &vmInfo);
        VkViewport vmViewport{0.0f, 0.0f, static_cast<float>(outputExtent.width),
            static_cast<float>(outputExtent.height), 0.0f, 1.0f};
        vkCmdSetViewport(cmd, 0, 1, &vmViewport);
        VkRect2D vmScissor{{0, 0}, outputExtent};
        vkCmdSetScissor(cmd, 0, 1, &vmScissor);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, viewmodelPipeline_);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, viewmodelLayout_, 0, 2,
            sets, 0, nullptr);
        struct ViewmodelPush {
            glm::mat4 model;
            uint32_t materialIndex;
            float swing;
            float skin;
        };
        ViewmodelPush push{};
        push.model = viewmodelModel_;
        push.swing = viewmodelSwing_;
        VkDeviceSize vmOffset = 0;
        vkCmdBindVertexBuffers(cmd, 0, 1, &viewmodelVertexBuffer_, &vmOffset);
        vkCmdBindIndexBuffer(cmd, viewmodelIndexBuffer_, 0, VK_INDEX_TYPE_UINT32);
        for (const ViewmodelPart& part : viewmodelParts_) {
            if (part.indexCount == 0u) continue;
            push.materialIndex = part.materialIndex;
            push.skin = part.materialIndex == viewmodelSkinMaterialIndex_ || part.skin ? 1.0f : 0.0f;
            vkCmdPushConstants(cmd, viewmodelLayout_,
                VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
            vkCmdDrawIndexed(cmd, part.indexCount, 1, part.indexOffset, 0, 0);
        }
        vkCmdEndRendering(cmd);
        imageBarrier(cmd, rainHdrImage_, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
            VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
    }
    writeTimestamp(18);

    // ------------------------------------------------------ 3f. bloom chain
    {
        const bool bloomActive = settings_.bloomEnabled && settings_.bloomStrength > 0.0001f &&
            bloomPipeline_ != VK_NULL_HANDLE && bloomImageA_ != VK_NULL_HANDLE &&
            bloomImageB_ != VK_NULL_HANDLE && rainHdrImage_ != VK_NULL_HANDLE &&
            bloomExtent_.width > 0 && bloomExtent_.height > 0;
        if (bloomActive) {
            imageBarrier(cmd, rainHdrImage_, VK_IMAGE_ASPECT_COLOR_BIT,
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT |
                    VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT |
                    VK_ACCESS_SHADER_READ_BIT,
                VK_ACCESS_SHADER_READ_BIT);
            const VkImage bloomImages[2] = {bloomImageA_, bloomImageB_};
            for (VkImage bloomImage : bloomImages) {
                imageBarrier(cmd, bloomImage, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                    VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                    VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, VK_ACCESS_SHADER_WRITE_BIT);
            }
            for (uint32_t mode = 0; mode < 3u; ++mode) {
                if (mode == 2u) {
                    imageBarrier(cmd, bloomImageA_, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_GENERAL,
                        VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT,
                        VK_ACCESS_SHADER_WRITE_BIT);
                }
                struct BloomPush {
                    int32_t mode;
                    float pad0;
                    float pad1;
                    float pad2;
                };
                BloomPush bp{};
                bp.mode = static_cast<int32_t>(mode);
                vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, bloomPipeline_);
                vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, computeLayout_, 0, 2, sets, 0, nullptr);
                vkCmdPushConstants(cmd, computeLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(bp), &bp);
                vkCmdDispatch(cmd, (bloomExtent_.width + 7u) / 8u, (bloomExtent_.height + 7u) / 8u, 1);
                memoryBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                    VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                    VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
            }
        }
    }
    writeTimestamp(19);

    // --------------------------------------------------------- 4. tonemap pass
    {
        VkClearValue clear{};
        clear.color.float32[0] = 0.02f;
        clear.color.float32[1] = 0.022f;
        clear.color.float32[2] = 0.026f;
        clear.color.float32[3] = 1.0f;
        VkRenderingAttachmentInfo colorAttachment{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        colorAttachment.imageView = swapchainView;
        colorAttachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        colorAttachment.clearValue = clear;

        VkRenderingInfo renderingInfo{VK_STRUCTURE_TYPE_RENDERING_INFO};
        renderingInfo.renderArea = {{0, 0}, outputExtent};
        renderingInfo.layerCount = 1;
        renderingInfo.colorAttachmentCount = 1;
        renderingInfo.pColorAttachments = &colorAttachment;

        vkCmdBeginRendering(cmd, &renderingInfo);
        VkViewport viewport{0.0f, 0.0f, static_cast<float>(outputExtent.width), static_cast<float>(outputExtent.height),
            0.0f, 1.0f};
        vkCmdSetViewport(cmd, 0, 1, &viewport);
        VkRect2D scissor{{0, 0}, outputExtent};
        vkCmdSetScissor(cmd, 0, 1, &scissor);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, tonemapPipeline_);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, graphicsLayout_, 0, 2, sets, 0, nullptr);
        vkCmdDraw(cmd, 3, 1, 0, 0);
        vkCmdEndRendering(cmd);
    }
    writeTimestamp(16);



    // -------------------------------------------------------- 5. Hi-Z build pass
    {
        // Depth was written by the visibility pass; make hiZ writes ordered
        // after the culling reads of this frame.
        memoryBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_SHADER_WRITE_BIT);

        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, hiZBuildPipeline_);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, computeLayout_, 0, 2, sets, 0, nullptr);

        for (uint32_t mip = 0; mip < hiZMipCount_; ++mip) {
            HiZPush push{};
            push.srcMip = (mip == 0) ? -1 : static_cast<int32_t>(mip - 1);
            push.dstMip = static_cast<int32_t>(mip);
            push.dstW = static_cast<int32_t>(std::max(1u, extent.width >> mip));
            push.dstH = static_cast<int32_t>(std::max(1u, extent.height >> mip));
            push.srcW = (mip == 0) ? static_cast<int32_t>(extent.width)
                                   : static_cast<int32_t>(std::max(1u, extent.width >> (mip - 1)));
            push.srcH = (mip == 0) ? static_cast<int32_t>(extent.height)
                                   : static_cast<int32_t>(std::max(1u, extent.height >> (mip - 1)));
            vkCmdPushConstants(cmd, computeLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
            vkCmdDispatch(cmd,
                (static_cast<uint32_t>(push.dstW) + kHiZGroupSize - 1) / kHiZGroupSize,
                (static_cast<uint32_t>(push.dstH) + kHiZGroupSize - 1) / kHiZGroupSize, 1);
            if (mip + 1 < hiZMipCount_) {
                memoryBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                    VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                    VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
            }
        }
        memoryBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
    }
    writeTimestamp(17);

    pendingFrame_ = true;
    ++frameCounter_;
    if (lightHistoryResetFrames_ > 0) --lightHistoryResetFrames_;
    sumCpuRecordMs_ += std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - cpuRecordStart).count();
}

void MeshletRenderer::recordMotionReadback(VkCommandBuffer cmd, VkBuffer dst) {
    if (motionImage_ == VK_NULL_HANDLE || dst == VK_NULL_HANDLE) {
        return;
    }
    imageBarrier(cmd, motionImage_, VK_IMAGE_ASPECT_COLOR_BIT,
        VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
        VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {extent_.width, extent_.height, 1};
    vkCmdCopyImageToBuffer(cmd, motionImage_, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst, 1, &region);
}

void MeshletRenderer::collectFrameStats() {
    if (!pendingFrame_) {
        return;
    }
    pendingFrame_ = false;

    if (timingSupported_ && queryPool_ != VK_NULL_HANDLE) {
        uint64_t results[kTimestampCount] = {};
        const VkResult result = vkGetQueryPoolResults(device_, queryPool_, 0, kTimestampCount,
            sizeof(results), results, sizeof(uint64_t),
            VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT);
        if (result == VK_SUCCESS) {
            if (timestampValidBits_ < 64) {
                const uint64_t mask = (1ull << timestampValidBits_) - 1ull;
                for (uint64_t& value : results) {
                    value &= mask;
                }
            }
            auto deltaMs = [&](int from, int to) -> double {
                if (results[to] < results[from]) {
                    return 0.0;
                }
                return static_cast<double>(results[to] - results[from]) * timestampPeriod_ * 1e-6;
            };
            sumCullMs_ += deltaMs(0, 1);
            sumVisibilityMs_ += deltaMs(1, 2);
            sumRainDepthMs_ += deltaMs(2, 3);
            sumRainUpdateMs_ += deltaMs(3, 4);
            sumResolveMs_ += deltaMs(4, 5);
            sumSharcUpdateMs_ += deltaMs(5, 6);
            sumSharcResolveMs_ += deltaMs(6, 7);
            sumGiMs_ += deltaMs(7, 8);
            sumReblurMs_ += deltaMs(8, 9);
            sumSigmaMs_ += deltaMs(9, 10);
            sumVolumetricMs_ += deltaMs(10, 11);
            sumCompositeMs_ += deltaMs(11, 12);
            sumExposureMs_ += deltaMs(12, 13);
            sumTaaMs_ += deltaMs(13, 14);
            sumRainRenderMs_ += deltaMs(14, 15);
            sumViewmodelMs_ += deltaMs(15, 18);
            sumBloomMs_ += deltaMs(18, 19);
            sumTonemapMs_ += deltaMs(19, 16);
            sumHiZMs_ += deltaMs(16, 17);
            const double frameTotalMs = deltaMs(0, 17);
            sumTotalMs_ += frameTotalMs;
            if (frameTotalsMs_.size() < 4096u) {
                frameTotalsMs_.push_back(frameTotalMs);
            }
            const uint64_t frameNo = profiledFrames_ + 1u;
            if (frameTotalMs > maxTotalMs_) {
                maxTotalMs_ = frameTotalMs;
                maxTotalFrame_ = frameNo;
            }
            if (frameNo > 5u && frameTotalMs > maxSteadyMs_) {
                maxSteadyMs_ = frameTotalMs;
                maxSteadyFrame_ = frameNo;
            }
            if (frameNo > 5u && frameTotalMs > 25.0) {
                std::printf("[perf] frame %llu over budget: %.2f ms (cull %.2f vis %.2f resolve %.2f gi_query %.2f reblur %.2f sigma %.2f vol %.2f composite %.2f exposure %.2f taa %.2f tonemap %.2f hiz %.2f)\n",
                    static_cast<unsigned long long>(frameNo), frameTotalMs, deltaMs(0, 1), deltaMs(1, 2),
                    deltaMs(4, 5), deltaMs(7, 8), deltaMs(8, 9), deltaMs(9, 10), deltaMs(10, 11),
                    deltaMs(11, 12), deltaMs(12, 13), deltaMs(13, 14), deltaMs(15, 16), deltaMs(16, 17));
            }
        }
    }
    if (drawCountMapped_ != nullptr) {
        vmaInvalidateAllocation(allocator_, drawCountAllocation_, 0, VK_WHOLE_SIZE);
        sumVisibleDraws_ += static_cast<double>(*static_cast<const uint32_t*>(drawCountMapped_));
    }
    if (exposureMapped_ != nullptr) {
        vmaInvalidateAllocation(allocator_, exposureAllocation_, 0, VK_WHOLE_SIZE);
        const auto* state = static_cast<const GpuExposureState*>(exposureMapped_);
        lastExposure_ = state->exposure;
        lastAvgLuminance_ = state->avgLuminance;
    }
    ++profiledFrames_;
}

void MeshletRenderer::printStats() {
    if (pendingFrame_) {
        collectFrameStats();
    }
    if (profiledFrames_ == 0) {
        return;
    }
    const double frames = static_cast<double>(profiledFrames_);
    if (timingSupported_) {
        double p50TotalMs = 0.0;
        double p95TotalMs = 0.0;
        if (!frameTotalsMs_.empty()) {
            std::vector<double> sorted = frameTotalsMs_;
            std::sort(sorted.begin(), sorted.end());
            const size_t n = sorted.size();
            p50TotalMs = sorted[std::min(n - 1u, static_cast<size_t>(static_cast<double>(n) * 0.50))];
            p95TotalMs = sorted[std::min(n - 1u, static_cast<size_t>(static_cast<double>(n) * 0.95))];
        }
        std::printf(
            "[meshlet] GPU profile over %llu frames: total %.3f ms/frame p50 %.3f p95 %.3f max %.3f ms (frame %llu) steady max(>5) %.3f ms (frame %llu) "
            "(cull %.3f, visibility %.3f, rain_depth %.3f, rain_update %.3f, resolve %.3f "
            "[incl. cloud shadows + wetness], sharc_update %.3f, sharc_resolve %.3f, "
            "gi_query %.3f, reblur %.3f, sigma %.3f, volumetric %.3f, composite %.3f, exposure %.3f, taa %.3f, "
            "rain_render %.3f, tonemap %.3f, hiz %.3f, viewmodel %.3f, bloom %.3f), visible draws %.0f / %llu, exposure %.3f (avgLum %.4f), "
            "lensWetness %.3f (camExposed %.1f)\n",
            static_cast<unsigned long long>(profiledFrames_),
            sumTotalMs_ / frames, p50TotalMs, p95TotalMs, maxTotalMs_, static_cast<unsigned long long>(maxTotalFrame_),
            maxSteadyMs_, static_cast<unsigned long long>(maxSteadyFrame_),
            sumCullMs_ / frames, sumVisibilityMs_ / frames,
            sumRainDepthMs_ / frames, sumRainUpdateMs_ / frames, sumResolveMs_ / frames,
            sumSharcUpdateMs_ / frames, sumSharcResolveMs_ / frames,
            sumGiMs_ / frames, sumReblurMs_ / frames, sumSigmaMs_ / frames,
            sumVolumetricMs_ / frames, sumCompositeMs_ / frames, sumExposureMs_ / frames, sumTaaMs_ / frames,
            sumRainRenderMs_ / frames, sumTonemapMs_ / frames, sumHiZMs_ / frames,
            sumViewmodelMs_ / frames, sumBloomMs_ / frames,
            sumVisibleDraws_ / frames, static_cast<unsigned long long>(maxDraws_),
            static_cast<double>(lastExposure_), static_cast<double>(lastAvgLuminance_),
            static_cast<double>(lensRuntime_.wetness),
            static_cast<double>(lensRuntime_.lastCamExposed));
    } else {
        std::printf("[meshlet] visible draws %.0f / %llu (timestamps unavailable)\n",
            sumVisibleDraws_ / frames, static_cast<unsigned long long>(maxDraws_));
    }
    {
        const double cpuFrames = static_cast<double>(std::max<uint64_t>(cpuProfileFrames_, 1u));
        std::printf("[perf] cpu over %llu frames: world_update %.2f ms (npc %.2f, skin %.2f [%.0f verts, %.1f inst], tlas %.2f), record %.2f ms\n",
            static_cast<unsigned long long>(cpuProfileFrames_), sumCpuWorldMs_ / cpuFrames,
            sumCpuNpcMs_ / cpuFrames, sumCpuSkinMs_ / cpuFrames,
            sumCpuSkinVertices_ / cpuFrames, sumCpuSkinInstances_ / cpuFrames,
            sumCpuTlasMs_ / cpuFrames, sumCpuRecordMs_ / cpuFrames);
    }
    if (sandboxActive_) {
        uint32_t craterBodies = 0;
        for (const SandboxBody& body : sandboxBodies_) {
            const glm::vec3 p(body.current[3]);
            if (p.y < -0.15f && (p.x * p.x + p.z * p.z) < 36.0f) {
                ++craterBodies;
            }
        }
        std::printf("[sandbox] final: activeChunks=%u/%d uniqueVertices=%u uniqueTriangles=%u renderInstances=%u "
            "bodies=%zu uniqueMeshes=%zu assets=%zu blas=%u tlasInstances=%u vram=%.2fMB "
            "blasBuilds=%llu tlasBuilds=%llu maxDirtyBlasPerFrame=%llu deferredDestroyed=%llu "
            "dirtyFrames=%llu csgOps=%zu rainDepthDirtyHooks=%llu "
            "physics=%d joltBodies=%zu staticChunkShapes=%zu activateAABoxCalls=%llu "
            "craterBodies=%u streamedOut=%llu streamedIn=%llu\n",
            sandboxActiveChunkCount(), sdfWorld_.chunkCount(), sandboxRenderVertexCount_, triangleCount_, instanceCount_,
            sandboxBodies_.size(), assets_.meshCount(), assets_.assetCount(),
            accelManager_.blasCount(), accelManager_.tlasInstanceCount(),
            static_cast<double>(accelManager_.vramBytes()) / (1024.0 * 1024.0),
            static_cast<unsigned long long>(accelManager_.blasBuildCount()),
            static_cast<unsigned long long>(accelManager_.tlasBuildCount()),
            static_cast<unsigned long long>(sandboxMaxBlasBuildsPerFrame_),
            static_cast<unsigned long long>(accelManager_.deferredDestroyCount()),
            static_cast<unsigned long long>(sandboxDirtyProcessedFrames_),
            sdfWorld_.csgOps().size(),
            static_cast<unsigned long long>(rainDepthRefreshCount_),
            physicsActive_ ? 1 : 0, physics_.bodyCount(), physics_.staticChunkCount(),
            static_cast<unsigned long long>(physics_.activateCalls()), craterBodies,
            static_cast<unsigned long long>(sandboxChunksStreamedOut_),
            static_cast<unsigned long long>(sandboxChunksStreamedIn_));
        const double cpuFrames = static_cast<double>(std::max<uint64_t>(sandboxCpuFrames_, 1u));
        std::printf("[sandbox] CPU timings (avg/frame over %llu frames): totalUpToRender %.3f ms "
            "(DC mesh %.3f, Jolt step %.3f, MeshShape swap %.3f, chunk BLAS builds %.3f, "
            "TLAS update %.3f), meshChunksRebuilt=%llu\n",
            static_cast<unsigned long long>(sandboxCpuFrames_),
            (cpuMeshMs_ + cpuPhysicsStepMs_ + cpuMeshShapeSwapMs_ + cpuBlasBuildMs_ +
                cpuTlasUpdateMs_) / cpuFrames,
            cpuMeshMs_ / cpuFrames, cpuPhysicsStepMs_ / cpuFrames,
            cpuMeshShapeSwapMs_ / cpuFrames, cpuBlasBuildMs_ / cpuFrames,
            cpuTlasUpdateMs_ / cpuFrames,
            static_cast<unsigned long long>(sandboxMeshChunksBuilt_));
    }
}

bool MeshletRenderer::sandboxRaycast(const glm::vec3& origin, const glm::vec3& dir,
                                     float maxDist, glm::vec3& hitPos,
                                     glm::vec3& hitNormal) const {
    if (!sandboxActive_ || !physicsActive_) return false;
    uint32_t bodyId = 0;
    bool dynamic = false;
    return physics_.castRay(origin, dir, maxDist, hitPos, hitNormal, bodyId, dynamic);
}

bool MeshletRenderer::resolvePaletteAsset(const std::string& assetName, AssetID& aid,
                                          const AssetRecord*& rec,
                                          const MeshAsset*& mesh) const {
    aid = kInvalidAssetId;
    rec = nullptr;
    mesh = nullptr;
    for (const auto& entry : sandboxPalette_) {
        if (entry.first == assetName) {
            aid = entry.second;
            break;
        }
    }
    if (aid == kInvalidAssetId) return false;
    rec = assets_.findAsset(aid);
    if (rec == nullptr) return false;
    mesh = assets_.findMesh(rec->mesh);
    return mesh != nullptr && !mesh->indices.empty();
}

MeshletRenderer::PlacementObb MeshletRenderer::placementObbFromTransform(
    const glm::mat4& m, const glm::vec3& localMin, const glm::vec3& localMax) {
    PlacementObb o;
    const glm::vec3 lc = (localMin + localMax) * 0.5f;
    const glm::vec3 lh = glm::max((localMax - localMin) * 0.5f, glm::vec3(0.02f));
    o.center = glm::vec3(m * glm::vec4(lc, 1.0f));
    for (int i = 0; i < 3; ++i) {
        const glm::vec3 col(m[i]);
        const float len = glm::length(col);
        if (len > 1e-6f) {
            o.axes[i] = col / len;
            o.half[i] = lh[i] * len;
        } else {
            o.axes[i] = glm::vec3(i == 0 ? 1.0f : 0.0f, i == 1 ? 1.0f : 0.0f, i == 2 ? 1.0f : 0.0f);
            o.half[i] = lh[i];
        }
    }
    return o;
}

bool MeshletRenderer::placementObbOverlap(const PlacementObb& a, const PlacementObb& b,
                                          float eps) {
    const glm::vec3 d = b.center - a.center;
    auto separatedOn = [&](const glm::vec3& axis) -> bool {
        const float len2 = glm::dot(axis, axis);
        if (len2 < 1e-8f) return false;
        const glm::vec3 ax = axis / std::sqrt(len2);
        float ra = 0.0f;
        float rb = 0.0f;
        for (int i = 0; i < 3; ++i) {
            ra += a.half[i] * std::fabs(glm::dot(a.axes[i], ax));
            rb += b.half[i] * std::fabs(glm::dot(b.axes[i], ax));
        }
        // Touching faces (distance == sum of half extents) count as separated.
        return std::fabs(glm::dot(d, ax)) >= ra + rb - eps;
    };
    for (int i = 0; i < 3; ++i) {
        if (separatedOn(a.axes[i])) return false;
        if (separatedOn(b.axes[i])) return false;
    }
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            if (separatedOn(glm::cross(a.axes[i], b.axes[j]))) return false;
        }
    }
    return true;
}

bool MeshletRenderer::placementOverlapsBodies(const PlacementObb& cand, float eps) const {
    const AssetID terrainLo = 2000u;
    const AssetID terrainHi = 2000u + static_cast<AssetID>(sdfWorld_.chunkCount());
    for (const SandboxBody& body : sandboxBodies_) {
        if (body.assetId >= terrainLo && body.assetId < terrainHi) continue;
        if (body.mesh == horizonRingMeshHandle_ || body.assetId == horizonRingAssetId_) continue;
        const AssetRecord* rec = assets_.findAsset(body.assetId);
        const MeshAsset* mesh = (rec != nullptr) ? assets_.findMesh(rec->mesh) : nullptr;
        if (mesh == nullptr || mesh->indices.empty()) continue;
        const PlacementObb ob = placementObbFromTransform(body.current, mesh->boundsMin,
            mesh->boundsMax);
        if (placementObbOverlap(cand, ob, eps)) return true;
    }
    return false;
}

bool MeshletRenderer::placementEmbeddedInTerrain(const PlacementObb& cand,
                                                 float clearance) const {
    const float probeHeight = std::min(cand.half.y, 1.0f) * 0.5f;
    for (int ix = -1; ix <= 1; ++ix) {
        for (int iz = -1; iz <= 1; ++iz) {
            const glm::vec3 base = cand.center +
                cand.axes[0] * (cand.half.x * 0.85f * static_cast<float>(ix)) +
                cand.axes[2] * (cand.half.z * 0.85f * static_cast<float>(iz)) +
                cand.axes[1] * (-cand.half.y + 0.12f);
            if (sdfWorld_.sdfGlobal(base) < -clearance) return true;
            if (sdfWorld_.sdfGlobal(base + cand.axes[1] * probeHeight) < -clearance) return true;
        }
    }
    return false;
}

bool MeshletRenderer::computePlacementAt(const std::string& assetName,
                                         const glm::vec3& aimPoint, const glm::vec3& aimNormal,
                                         bool hasAimNormal, float yawDeg, bool snap,
                                         SandboxPlacementPreview& out, float pitchDeg,
                                         float rollDeg, int hitBodyIndex) const {
    out = SandboxPlacementPreview{};
    out.assetName = assetName;
    AssetID aid = kInvalidAssetId;
    const AssetRecord* rec = nullptr;
    const MeshAsset* mesh = nullptr;
    if (!resolvePaletteAsset(assetName, aid, rec, mesh)) {
        out.reason = "unknown asset";
        return false;
    }
    out.hasTarget = true;
    out.localBoundsMin = mesh->boundsMin;
    out.localBoundsMax = mesh->boundsMax;
    const glm::vec3 lmn = mesh->boundsMin;
    const glm::vec3 lmx = mesh->boundsMax;
    const glm::vec3 lsize = lmx - lmn;
    const glm::vec3 lc = (lmn + lmx) * 0.5f;
    const float grid = std::clamp(settings_.buildGridSize, 0.25f, 4.0f);
    const float eps = std::clamp(settings_.snapOverlapEpsilon, 0.0f, 0.25f);
    // Independent X/Y/Z snapping: master `snap` gates everything; per-axis
    // toggles and steps allow e.g. XZ grid with exact vertical stacking.
    const bool snapXOn = snap && settings_.snapX;
    const bool snapYOn = snap && settings_.snapY;
    const bool snapZOn = snap && settings_.snapZ;
    const float baseStepX = settings_.snapLinked ? grid : std::clamp(settings_.snapStepX, 0.05f, 16.0f);
    const float baseStepY = settings_.snapLinked ? grid : std::clamp(settings_.snapStepY, 0.05f, 16.0f);
    const float baseStepZ = settings_.snapLinked ? grid : std::clamp(settings_.snapStepZ, 0.05f, 16.0f);
    const float angleStep = std::max(settings_.angleSnapDeg, 1.0f);

    // Resolve the aimed body so side/top surfaces can be matched flush and level
    // instead of approximating with world-grid offsets.
    PlacementObb hitObb{};
    bool haveHitObb = false;
    if (snap && hitBodyIndex >= 0 &&
        static_cast<size_t>(hitBodyIndex) < sandboxBodies_.size()) {
        const SandboxBody& hb = sandboxBodies_[static_cast<size_t>(hitBodyIndex)];
        const AssetRecord* hrec = assets_.findAsset(hb.assetId);
        const MeshAsset* hmesh = (hrec != nullptr) ? assets_.findMesh(hrec->mesh) : nullptr;
        if (hmesh != nullptr && !hmesh->indices.empty()) {
            hitObb = placementObbFromTransform(hb.current, hmesh->boundsMin, hmesh->boundsMax);
            haveHitObb = true;
        }
    }
    auto hitHalfAlong = [&](const glm::vec3& dir) -> float {
        return std::fabs(glm::dot(dir, hitObb.axes[0])) * hitObb.half.x +
               std::fabs(glm::dot(dir, hitObb.axes[1])) * hitObb.half.y +
               std::fabs(glm::dot(dir, hitObb.axes[2])) * hitObb.half.z;
    };
    float hitTopY = aimPoint.y;
    float hitBottomY = aimPoint.y;
    if (haveHitObb) {
        const float upHalf = hitHalfAlong(glm::vec3(0.0f, 1.0f, 0.0f));
        hitTopY = hitObb.center.y + upHalf;
        hitBottomY = hitObb.center.y - upHalf;
    }

    // Classify the aimed surface: vertical face mount, horizontal top stack, or ground.
    bool facePlacement = false;
    bool topPlacement = false;
    glm::vec3 faceN(0.0f);
    float autoYawDeg = 0.0f;
    if (snap && hasAimNormal) {
        const glm::vec3 n = glm::normalize(aimNormal);
        if (std::fabs(n.y) > 0.5f) {
            topPlacement = true;
        } else if (std::fabs(n.y) < 0.35f) {
            if (haveHitObb) {
                int best = 0;
                float bestAbs = -1.0f;
                for (int k : {0, 2}) {
                    const float d = std::fabs(glm::dot(hitObb.axes[k], n));
                    if (d > bestAbs) {
                        bestAbs = d;
                        best = k;
                    }
                }
                const glm::vec3 ax = hitObb.axes[best];
                if (std::fabs(ax.y) < 0.35f && glm::dot(ax, ax) > 1e-6f) {
                    const float sgn = glm::dot(ax, n) >= 0.0f ? 1.0f : -1.0f;
                    faceN = glm::normalize(glm::vec3(ax.x * sgn, 0.0f, ax.z * sgn));
                }
            }
            if (glm::dot(faceN, faceN) < 0.5f) {
                faceN = glm::normalize(glm::vec3(std::round(n.x), 0.0f, std::round(n.z)));
            }
            if (glm::dot(faceN, faceN) > 0.5f) {
                facePlacement = true;
                if (settings_.snapAlignToFace) {
                    const float rawYaw = glm::degrees(std::atan2(faceN.x, faceN.z));
                    autoYawDeg = std::round(rawYaw / angleStep) * angleStep;
                }
            }
        }
    }
    const float totalYawDeg = yawDeg + autoYawDeg;
    const glm::mat4 rot = glm::rotate(glm::mat4(1.0f), glm::radians(totalYawDeg),
            glm::vec3(0.0f, 1.0f, 0.0f)) *
        glm::rotate(glm::mat4(1.0f), glm::radians(pitchDeg), glm::vec3(1.0f, 0.0f, 0.0f)) *
        glm::rotate(glm::mat4(1.0f), glm::radians(rollDeg), glm::vec3(0.0f, 0.0f, 1.0f));
    const glm::mat3 rot3(rot);
    out.autoYawDeg = autoYawDeg;
    out.alignedToFace = facePlacement;
    out.yawDeg = totalYawDeg;
    out.pitchDeg = pitchDeg;
    out.rollDeg = rollDeg;

    // Rotated local-bounds box about the local bounds centre.
    glm::vec3 rmin(1e30f);
    glm::vec3 rmax(-1e30f);
    for (int i = 0; i < 8; ++i) {
        const glm::vec3 c((i & 1) ? lmx.x : lmn.x, (i & 2) ? lmx.y : lmn.y,
            (i & 4) ? lmx.z : lmn.z);
        const glm::vec3 rp = rot3 * (c - lc);
        rmin = glm::min(rmin, rp);
        rmax = glm::max(rmax, rp);
    }
    const float rotatedHeight = rmax.y - rmin.y;
    auto extentAlong = [&](const glm::vec3& dir) -> float {
        return std::fabs(glm::dot(dir, rot3[0])) * lsize.x +
               std::fabs(glm::dot(dir, rot3[1])) * lsize.y +
               std::fabs(glm::dot(dir, rot3[2])) * lsize.z;
    };
    auto stepForExtent = [&](float extent, float baseStep) -> float {
        return baseStep * std::max(1.0f, std::round(extent / baseStep));
    };
    auto axisStepBase = [&](const glm::vec3& dir) -> float {
        return std::fabs(dir.x) >= std::fabs(dir.z) ? baseStepX : baseStepZ;
    };
    auto axisSnapOn = [&](const glm::vec3& dir) -> bool {
        return std::fabs(dir.x) >= std::fabs(dir.z) ? snapXOn : snapZOn;
    };
    const float stepX = stepForExtent(extentAlong(glm::vec3(1.0f, 0.0f, 0.0f)), baseStepX);
    const float stepZ = stepForExtent(extentAlong(glm::vec3(0.0f, 0.0f, 1.0f)), baseStepZ);

    auto raycastSupport = [&](float x, float z) -> float {
        float startY = aimPoint.y + 0.35f;
        if (hasAimNormal && aimNormal.y > 0.5f) {
            startY = aimPoint.y + 0.25f;
        }
        glm::vec3 hp(0.0f);
        glm::vec3 hn(0.0f);
        uint32_t bodyId = 0;
        bool dynamic = false;
        if (physicsActive_ && physics_.castRay(glm::vec3(x, startY, z),
                glm::vec3(0.0f, -1.0f, 0.0f), 500.0f, hp, hn, bodyId, dynamic)) {
            return hp.y;
        }
        return aimPoint.y;
    };

    bool fixedBottom = false;
    float fixedBottomY = aimPoint.y;
    glm::vec3 topAxU(1.0f, 0.0f, 0.0f);
    glm::vec3 topAxV(0.0f, 0.0f, 1.0f);
    bool topFixedValid = false;
    float baseX = aimPoint.x;
    float baseZ = aimPoint.z;
    glm::vec3 faceTan(0.0f);
    float faceStepT = grid;
    float faceStepN = grid;
    const float hitHeight = hitTopY - hitBottomY;
    const bool faceAlignBottom = facePlacement && haveHitObb &&
        std::fabs(rotatedHeight - hitHeight) <=
            std::max(0.5f, 0.25f * std::max(rotatedHeight, hitHeight));

    if (facePlacement) {
        faceTan = glm::normalize(glm::vec3(-faceN.z, 0.0f, faceN.x));
        const float faceBase = axisStepBase(faceTan);
        faceStepT = stepForExtent(extentAlong(faceTan), faceBase);
        faceStepN = std::max(0.1f, extentAlong(faceN));
        const float halfProj = 0.5f * extentAlong(faceN);
        const float along = glm::dot(aimPoint, faceN) + halfProj;
        float hitTangCenter = 0.0f;
        if (haveHitObb) {
            hitTangCenter = glm::dot(glm::vec3(hitObb.center.x, 0.0f, hitObb.center.z), faceTan);
        }
        const float aimTang = glm::dot(aimPoint, faceTan);
        const float tang = axisSnapOn(faceTan)
            ? hitTangCenter + std::round((aimTang - hitTangCenter) / faceStepT) * faceStepT
            : aimTang;
        baseX = faceN.x * along + faceTan.x * tang;
        baseZ = faceN.z * along + faceTan.z * tang;
        if (faceAlignBottom) {
            fixedBottom = true;
            fixedBottomY = (settings_.snapVerticalStack || !snapYOn)
                ? hitBottomY : std::round(hitBottomY / baseStepY) * baseStepY;
        }
    } else if (topPlacement && haveHitObb && std::fabs(hitObb.axes[1].y) > 0.9f) {
        // Stack on the hit body's top plane using its own local lattice so edges
        // line up with no gaps and the new piece stays exactly level.
        glm::vec3 hax(hitObb.axes[0].x, 0.0f, hitObb.axes[0].z);
        glm::vec3 haz(hitObb.axes[2].x, 0.0f, hitObb.axes[2].z);
        if (glm::dot(hax, hax) > 1e-6f) hax = glm::normalize(hax); else hax = glm::vec3(1.0f, 0.0f, 0.0f);
        if (glm::dot(haz, haz) > 1e-6f) haz = glm::normalize(haz); else haz = glm::vec3(0.0f, 0.0f, 1.0f);
        const glm::vec3 hc(hitObb.center.x, 0.0f, hitObb.center.z);
        const glm::vec3 rel = glm::vec3(aimPoint.x, 0.0f, aimPoint.z) - hc;
        const float stepU = stepForExtent(extentAlong(hax), axisStepBase(hax));
        const float stepV = stepForExtent(extentAlong(haz), axisStepBase(haz));
        const float uSn = axisSnapOn(hax)
            ? std::round(glm::dot(rel, hax) / stepU) * stepU : glm::dot(rel, hax);
        const float vSn = axisSnapOn(haz)
            ? std::round(glm::dot(rel, haz) / stepV) * stepV : glm::dot(rel, haz);
        baseX = hc.x + hax.x * uSn + haz.x * vSn;
        baseZ = hc.z + hax.z * uSn + haz.z * vSn;
        fixedBottom = true;
        fixedBottomY = (settings_.snapVerticalStack || !snapYOn)
            ? hitTopY : std::round(hitTopY / baseStepY) * baseStepY;
        topAxU = hax;
        topAxV = haz;
        topFixedValid = true;
    } else if (snap) {
        baseX = snapXOn ? std::round(aimPoint.x / stepX) * stepX : aimPoint.x;
        baseZ = snapZOn ? std::round(aimPoint.z / stepZ) * stepZ : aimPoint.z;
    }

    auto evaluate = [&](float cx, float cz, float bottomY, int ring,
                        SandboxPlacementPreview& p) -> bool {
        const glm::vec3 centerWorld(cx - (rmin.x + rmax.x) * 0.5f, bottomY - rmin.y,
            cz - (rmin.z + rmax.z) * 0.5f);
        const glm::mat4 model = glm::translate(glm::mat4(1.0f), centerWorld) * rot *
            glm::translate(glm::mat4(1.0f), -lc);
        p.assetName = assetName;
        p.hasTarget = true;
        p.position = glm::vec3(model[3]);
        p.basePoint = glm::vec3(cx, bottomY, cz);
        p.yawDeg = totalYawDeg;
        p.pitchDeg = pitchDeg;
        p.rollDeg = rollDeg;
        p.autoYawDeg = autoYawDeg;
        p.alignedToFace = facePlacement;
        p.localBoundsMin = lmn;
        p.localBoundsMax = lmx;
        p.searchRing = ring;
        p.model = model;
        p.valid = false;
        const PlacementObb cand = placementObbFromTransform(model, lmn, lmx);
        if (placementEmbeddedInTerrain(cand, std::max(settings_.snapTerrainClearance, 0.0f))) {
            p.reason = "inside terrain";
            return false;
        }
        if (snap && placementOverlapsBodies(cand, eps)) {
            p.reason = "occupied";
            return false;
        }
        p.reason = "ok";
        p.valid = true;
        return true;
    };

    auto evaluateAt = [&](float cx, float cz, int ring, SandboxPlacementPreview& p) -> bool {
        float bottomY;
        if (fixedBottom) {
            bottomY = fixedBottomY;
            if (snapYOn && !settings_.snapVerticalStack) {
                bottomY = std::round(bottomY / baseStepY) * baseStepY;
            }
            if (topFixedValid) {
                const glm::vec3 rel = glm::vec3(cx, 0.0f, cz) -
                    glm::vec3(hitObb.center.x, 0.0f, hitObb.center.z);
                const float hu = hitHalfAlong(topAxU) + 0.5f * extentAlong(topAxU) * 0.5f + 0.02f;
                const float hv = hitHalfAlong(topAxV) + 0.5f * extentAlong(topAxV) * 0.5f + 0.02f;
                if (std::fabs(glm::dot(rel, topAxU)) > hu ||
                    std::fabs(glm::dot(rel, topAxV)) > hv) {
                    bottomY = std::round(raycastSupport(cx, cz) * 100.0f) / 100.0f;
                }
            }
        } else {
            bottomY = std::round(raycastSupport(cx, cz) * 100.0f) / 100.0f;
        }
        return evaluate(cx, cz, bottomY, ring, p);
    };

    SandboxPlacementPreview initial;
    if (evaluateAt(baseX, baseZ, 0, initial)) {
        out = initial;
        return true;
    }

    const int searchCells = snap ? std::clamp(settings_.snapSearchCells, 0, 8) : 0;
    for (int ring = 1; ring <= searchCells; ++ring) {
        if (facePlacement) {
            // Slide along the face tangent and outward along the face normal in
            // piece-sized steps so neighbours stay flush with no gaps.
            std::vector<std::pair<int, int>> cells;
            for (int a = -ring; a <= ring; ++a) {
                for (int b = 0; b <= ring; ++b) {
                    if (std::max(std::abs(a), b) != ring) continue;
                    cells.emplace_back(a, b);
                }
            }
            std::sort(cells.begin(), cells.end(), [](const std::pair<int, int>& a,
                                                     const std::pair<int, int>& b) {
                const int da = a.first * a.first + a.second * a.second;
                const int db = b.first * b.first + b.second * b.second;
                if (da != db) return da < db;
                return std::abs(a.first) < std::abs(b.first);
            });
            for (const auto& c : cells) {
                SandboxPlacementPreview cand;
                const float cx = baseX + faceTan.x * static_cast<float>(c.first) * faceStepT +
                    faceN.x * static_cast<float>(c.second) * faceStepN;
                const float cz = baseZ + faceTan.z * static_cast<float>(c.first) * faceStepT +
                    faceN.z * static_cast<float>(c.second) * faceStepN;
                if (evaluateAt(cx, cz, ring, cand)) {
                    out = cand;
                    out.reason = "ok (snapped nearby)";
                    return true;
                }
            }
            continue;
        }
        // Flush ring search along the piece's own horizontal axes: long axis
        // first (side-by-side tiling), then short axis (back-to-back), then
        // diagonals. Offsets use exact footprint extents so neighbours touch
        // with zero gap.
        glm::vec3 axisA(rot3[0].x, 0.0f, rot3[0].z);
        glm::vec3 axisB(rot3[2].x, 0.0f, rot3[2].z);
        if (glm::dot(axisA, axisA) < 1e-6f) axisA = glm::vec3(1.0f, 0.0f, 0.0f);
        else axisA = glm::normalize(axisA);
        if (glm::dot(axisB, axisB) < 1e-6f) axisB = glm::vec3(0.0f, 0.0f, 1.0f);
        else axisB = glm::normalize(axisB);
        float extA = std::max(extentAlong(axisA), 0.1f);
        float extB = std::max(extentAlong(axisB), 0.1f);
        if (extB > extA) {
            std::swap(axisA, axisB);
            std::swap(extA, extB);
        }
        struct RingCand { int a; int b; float score; };
        std::vector<RingCand> ringCands;
        for (int a = -ring; a <= ring; ++a) {
            for (int b = -ring; b <= ring; ++b) {
                if (std::max(std::abs(a), std::abs(b)) != ring) continue;
                const float da = static_cast<float>(a) * extA;
                const float db = static_cast<float>(b) * extB;
                float score = da * da + db * db;
                if (a != 0 && b == 0) score *= 0.5f;
                ringCands.push_back({a, b, score});
            }
        }
        std::sort(ringCands.begin(), ringCands.end(), [](const RingCand& x, const RingCand& y) {
            return x.score < y.score;
        });
        for (const RingCand& c : ringCands) {
            SandboxPlacementPreview cand;
            const float cx = baseX + axisA.x * static_cast<float>(c.a) * extA +
                axisB.x * static_cast<float>(c.b) * extB;
            const float cz = baseZ + axisA.z * static_cast<float>(c.a) * extA +
                axisB.z * static_cast<float>(c.b) * extB;
            if (evaluateAt(cx, cz, ring, cand)) {
                out = cand;
                out.reason = "ok (snapped nearby)";
                return true;
            }
        }
    }
    out = initial;
    return true;
}

bool MeshletRenderer::sandboxComputePlacement(const std::string& assetName,
                                              const glm::vec3& rayOrigin,
                                              const glm::vec3& rayDir, float yawDeg, bool snap,
                                              SandboxPlacementPreview& out, float pitchDeg,
                                              float rollDeg) const {
    const glm::vec3 dir = glm::normalize(rayDir);
    glm::vec3 hitPos(0.0f);
    glm::vec3 hitNormal(0.0f);
    int hitBodyIndex = -1;
    bool hit = false;
    if (physicsActive_) {
        uint32_t bodyId = 0;
        bool dynamic = false;
        if (physics_.castRay(rayOrigin, dir, 80.0f, hitPos, hitNormal, bodyId, dynamic)) {
            hit = true;
            bool ownerDynamic = false;
            const int owner = physics_.raycastHitOwner(bodyId, ownerDynamic);
            if (owner >= 0) {
                for (size_t bi = 0; bi < sandboxBodies_.size(); ++bi) {
                    const SandboxBody& b = sandboxBodies_[bi];
                    if (ownerDynamic ? (b.physicsIndex == owner) : (b.staticIndex == owner)) {
                        hitBodyIndex = static_cast<int>(bi);
                        break;
                    }
                }
            }
        }
    }
    if (hit) {
        return computePlacementAt(assetName, hitPos, hitNormal, true, yawDeg, snap, out,
            pitchDeg, rollDeg, hitBodyIndex);
    }
    return computePlacementAt(assetName, rayOrigin + dir * 8.0f,
        glm::vec3(0.0f, 1.0f, 0.0f), false, yawDeg, snap, out, pitchDeg, rollDeg, -1);
}

bool MeshletRenderer::sandboxBuildExactPreview(const std::string& assetName,
                                               const glm::vec3& position, float yawDeg,
                                               float pitchDeg, float rollDeg, float scale,
                                               SandboxPlacementPreview& out) const {
    out = SandboxPlacementPreview{};
    out.assetName = assetName;
    AssetID aid = kInvalidAssetId;
    const AssetRecord* rec = nullptr;
    const MeshAsset* mesh = nullptr;
    if (!resolvePaletteAsset(assetName, aid, rec, mesh)) {
        out.reason = "unknown asset";
        return false;
    }
    const float s = std::clamp(scale, 0.05f, 50.0f);
    // `position` is the base contact point (bottom-centre of the rotated/scaled
    // bounds), so an asset placed at (x, groundY, z) stands exactly on that spot.
    const glm::mat4 rot = glm::rotate(glm::mat4(1.0f), glm::radians(yawDeg),
            glm::vec3(0.0f, 1.0f, 0.0f)) *
        glm::rotate(glm::mat4(1.0f), glm::radians(pitchDeg), glm::vec3(1.0f, 0.0f, 0.0f)) *
        glm::rotate(glm::mat4(1.0f), glm::radians(rollDeg), glm::vec3(0.0f, 0.0f, 1.0f)) *
        glm::scale(glm::mat4(1.0f), glm::vec3(s));
    const glm::vec3 localBase((mesh->boundsMin.x + mesh->boundsMax.x) * 0.5f,
        mesh->boundsMin.y, (mesh->boundsMin.z + mesh->boundsMax.z) * 0.5f);
    const glm::vec3 pivot = position - glm::vec3(rot * glm::vec4(localBase, 1.0f));
    out.hasTarget = true;
    out.valid = true;
    out.localBoundsMin = mesh->boundsMin;
    out.localBoundsMax = mesh->boundsMax;
    out.position = pivot;
    out.basePoint = position;
    out.yawDeg = yawDeg;
    out.pitchDeg = pitchDeg;
    out.rollDeg = rollDeg;
    out.noConform = true;
    out.model = glm::translate(glm::mat4(1.0f), pivot) * rot;
    return true;
}

bool MeshletRenderer::sandboxPlaceExact(const std::string& assetName, const glm::vec3& position,
                                        float yawDeg, float pitchDeg, float rollDeg,
                                        float scale) {
    SandboxPlacementPreview preview;
    if (!sandboxBuildExactPreview(assetName, position, yawDeg, pitchDeg, rollDeg, scale,
            preview)) {
        return false;
    }
    return sandboxPlaceComputed(preview);
}

bool MeshletRenderer::sandboxPlaceComputed(const SandboxPlacementPreview& preview) {
    if (!sandboxActive_ || !preview.hasTarget || !preview.valid) return false;
    if (sandboxBodies_.size() >= kMaxSandboxBodies) {
        std::printf("[sandbox] body limit reached (%zu); placement rejected\n", sandboxBodies_.size());
        return false;
    }
    AssetID aid = kInvalidAssetId;
    const AssetRecord* rec = nullptr;
    const MeshAsset* mesh = nullptr;
    if (!resolvePaletteAsset(preview.assetName, aid, rec, mesh)) return false;
    const glm::mat4 model = preview.model;
    // Step 11: rigged assets spawn a per-instance skinned body with its own vertex range.
    int skinnedIdx = -1;
    MeshHandle physKey = mesh->handle;
    const MeshAsset* physMesh = mesh;
    const MeshAsset* renderMesh = mesh;
    const int rigModel = riggedModelIndexForAsset(preview.assetName);
    float skinnedFootLift = 0.0f;
    if (rigModel >= 0) {
        const int spawned = spawnSkinnedInstance(rigModel, false);
        if (spawned >= 0) {
            skinnedIdx = spawned;
            const MeshAsset* im = assets_.findMesh(
                skinnedInstances_[static_cast<size_t>(spawned)].meshHandle);
            if (im != nullptr) renderMesh = im;
            const SkinnedModelEntry& sm = skinnedModels_[static_cast<size_t>(rigModel)];
            skinnedFootLift = 0.06f - sm.boundsMin.y;
            physKey = sm.paletteMesh;
            const MeshAsset* pm = assets_.findMesh(physKey);
            if (pm != nullptr) physMesh = pm;
        }
    }
    SandboxBody body;
    body.persistentId = nextPersistentId_++;
    body.assetId = rec->id;
    body.mesh = renderMesh->handle;
    body.blasKey = renderMesh->blasKey;
    body.noTlas = false;
    body.foliageGenerated = foliageEditActive_;
    body.current = model;
    body.previous = model;
    if (skinnedIdx >= 0 && skinnedFootLift != 0.0f) {
        body.current[3].y += skinnedFootLift;
        body.previous = body.current;
    }
    body.anchored = true;
    body.awake = false;
    body.sleeping = true;
    body.halfExtents = glm::max((renderMesh->boundsMax - renderMesh->boundsMin) * 0.5f,
        glm::vec3(0.05f));
    {
        std::string lower = rec->name;
        for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (lower == "editor_light_warm") {
            body.lightKelvin = 2200.0f;
        } else if (lower == "editor_light_cool") {
            body.lightKelvin = 7500.0f;
        } else if (lower == "editor_light_spot") {
            body.lightType = 1;
            body.lightLumens = 600.0f;
            body.lightKelvin = 4200.0f;
            body.lightRadius = 12.0f;
            body.lightConeDeg = 32.0f;
            body.lightFlicker = 0.0f;
            body.lightCastShadow = true;
        } else if (lower == "editor_light_fire") {
            body.lightType = 2;
            body.lightLumens = 250.0f;
            body.lightKelvin = 1900.0f;
            body.lightRadius = 9.0f;
            body.lightConeDeg = 45.0f;
            body.lightFlicker = 0.35f;
            body.lightCastShadow = true;
        }
    }
    if (physicsActive_) {
        std::string err;
        // Register the static MeshShape on demand (no-op when already built) so
        // any palette asset, including runtime-loaded scans, can be placed.
        physics_.registerStaticShape(physKey, physMesh->vertices.data(),
            static_cast<uint32_t>(physMesh->vertices.size()), physMesh->indices.data(),
            static_cast<uint32_t>(physMesh->indices.size()));
        body.staticIndex = physics_.addStaticBody(physKey, model, rec->meta.friction,
            rec->meta.restitution, err);
        if (body.staticIndex < 0) {
            std::fprintf(stderr, "[sandbox] place static body failed: %s\n", err.c_str());
        }
    }
    sandboxBodies_.push_back(body);
    if (skinnedIdx >= 0) {
        skinnedInstances_[static_cast<size_t>(skinnedIdx)].bodyIndex =
            static_cast<uint32_t>(sandboxBodies_.size() - 1);
    }
    ManifestInstance inst;
    inst.assetId = body.assetId;
    inst.transform = model;
    inst.anchored = true;
    inst.awake = false;
    inst.sleeping = true;
    if (!body.foliageGenerated) activeManifest_.instances.push_back(inst);
    rebuildSandboxRenderGeometry();
    updateSandboxInstancesAndTlas();
    if (body.foliageGenerated) {
        // E20 brush plants: never individual undo steps; a stroke collects its
        // snapshots and pushes one PlaceBatch command in sandboxEndFoliageEdit.
        const int placedIdx = findBodyIndexByPersistentId(body.persistentId);
        if (foliageEditRecordUndo_ && placedIdx >= 0) {
            foliageStrokeSnapshots_.push_back(
                captureBodySnapshot(sandboxBodies_[static_cast<size_t>(placedIdx)]));
        }
    } else if (!replayingCommand_) {
        const int placedIdx = findBodyIndexByPersistentId(body.persistentId);
        if (placedIdx >= 0) {
            EditorCommand cmd;
            cmd.kind = EditorCommand::Kind::Place;
            cmd.persistentId = body.persistentId;
            cmd.snapshot = captureBodySnapshot(sandboxBodies_[static_cast<size_t>(placedIdx)]);
            pushEditCommand(cmd);
        }
    }
    const bool conformed = !preview.noConform && settings_.autoConformTerrain &&
        pieceConformsToTerrain(*rec) &&
        applyConformPad(model, mesh->boundsMin, mesh->boundsMax);
    const glm::vec3 pos(model[3]);
    bool stamped = false;
    if (settings_.stampIntoSdf) {
        const AssetPlacementClass cls = classifyAssetForWorldgen(rec->name, rec->meta);
        std::string lowerName = rec->name;
        for (char& c : lowerName) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        const bool stampable = cls == AssetPlacementClass::Rock ||
            lowerName.find("cliff") != std::string::npos ||
            lowerName.find("rock") != std::string::npos ||
            lowerName.find("boulder") != std::string::npos;
        if (stampable) {
            const glm::vec3 ext = mesh->boundsMax - mesh->boundsMin;
            const float baseY = pos.y + mesh->boundsMin.y;
            const float radius = std::max(0.4f, std::max(ext.x, ext.z) * 0.55f);
            const float raise = std::min(ext.y * 0.45f, radius * 1.6f);
            CsgOp op;
            op.type = CsgOpType::AddSphere;
            op.radius = radius;
            op.center = glm::vec3(pos.x, baseY + raise - radius, pos.z);
            stamped = applyCsgOpRecorded(op);
            if (stamped) {
                std::printf("[terrain] stamped %s into SDF terrain (mound r=%.2f +%.2f m)\n",
                    rec->name.c_str(), static_cast<double>(radius), static_cast<double>(raise));
            }
        }
    }
    std::printf("[sandbox] placed %s at (%.2f %.2f %.2f) yaw=%.0f%s%s%s%s%s\n",
        preview.assetName.c_str(), static_cast<double>(pos.x), static_cast<double>(pos.y),
        static_cast<double>(pos.z), static_cast<double>(preview.yawDeg),
        preview.alignedToFace ? " [face-aligned]" : "",
        preview.searchRing > 0 ? " [snapped nearby]" : "",
        conformed ? " [terrain-conformed]" : "",
        stamped ? " [SDF-stamped]" : "",
        skinnedIdx >= 0 ? " [rigged-skinned]" : "");
    return true;
}

int MeshletRenderer::sandboxPlacePreviewBatch(
    const std::vector<SandboxPlacementPreview>& previews) {
    if (!sandboxActive_ || previews.empty()) return 0;
    std::vector<EditorBodySnapshot> snaps;
    const bool prevReplay = replayingCommand_;
    replayingCommand_ = true;
    for (const SandboxPlacementPreview& p : previews) {
        if (!p.hasTarget || !p.valid) continue;
        const uint64_t nextId = nextPersistentId_;
        if (!sandboxPlaceComputed(p)) continue;
        const int idx = findBodyIndexByPersistentId(nextId);
        if (idx >= 0) snaps.push_back(captureBodySnapshot(sandboxBodies_[static_cast<size_t>(idx)]));
    }
    replayingCommand_ = prevReplay;
    if (snaps.empty()) return 0;
    EditorCommand cmd;
    cmd.kind = EditorCommand::Kind::PlaceBatch;
    cmd.persistentId = snaps.front().persistentId;
    cmd.batchSnapshots = snaps;
    pushEditCommand(cmd);
    std::printf("[spline] placed %zu piece(s) (one undo step)\n", snaps.size());
    return static_cast<int>(snaps.size());
}

void MeshletRenderer::sandboxBeginFoliageEdit(bool recordUndoStep) {
    foliageEditActive_ = true;
    foliageEditRecordUndo_ = recordUndoStep;
    foliageStrokeSnapshots_.clear();
}

size_t MeshletRenderer::sandboxEndFoliageEdit(const char* label) {
    foliageEditActive_ = false;
    foliageEditRecordUndo_ = false;
    const size_t count = foliageStrokeSnapshots_.size();
    if (!foliageStrokeSnapshots_.empty()) {
        const std::string strokeLabel = (label != nullptr && label[0] != '\0') ? label
            : std::string("Foliage stroke");
        EditorCommand cmd;
        cmd.kind = EditorCommand::Kind::PlaceBatch;
        cmd.persistentId = foliageStrokeSnapshots_.front().persistentId;
        cmd.batchSnapshots = std::move(foliageStrokeSnapshots_);
        cmd.label = strokeLabel + " (" + std::to_string(count) + " plants)";
        foliageStrokeSnapshots_.clear();
        pushEditCommand(std::move(cmd));
        std::printf("[foliage] %s -> %zu plants (one undo step)\n", strokeLabel.c_str(), count);
    }
    return count;
}

size_t MeshletRenderer::sandboxFoliageGeneratedCount() const {
    size_t count = 0;
    for (const SandboxBody& body : sandboxBodies_) {
        if (body.foliageGenerated) ++count;
    }
    return count;
}

bool MeshletRenderer::sandboxBodyIsFoliageGenerated(uint64_t persistentId) const {
    const int idx = findBodyIndexByPersistentId(persistentId);
    if (idx < 0) return false;
    return sandboxBodies_[static_cast<size_t>(idx)].foliageGenerated;
}

int MeshletRenderer::sandboxDeleteFoliageBodies(const std::vector<uint64_t>& ids) {
    int removed = 0;
    for (uint64_t id : ids) {
        const int idx = findBodyIndexByPersistentId(id);
        if (idx < 0) continue;
        if (!sandboxBodies_[static_cast<size_t>(idx)].foliageGenerated) continue;
        removeSandboxBodyAt(static_cast<size_t>(idx));
        ++removed;
    }
    if (removed > 0) {
        rebuildSandboxRenderGeometry();
        updateSandboxInstancesAndTlas();
    }
    return removed;
}

bool MeshletRenderer::sandboxPlaceSelected(const std::string& assetName,
                                           const glm::vec3& groundPoint, float yawDeg,
                                           bool snap) {
    if (!sandboxActive_) return false;
    SandboxPlacementPreview preview;
    if (!computePlacementAt(assetName, groundPoint, glm::vec3(0.0f, 1.0f, 0.0f), false, yawDeg,
            snap, preview)) {
        return false;
    }
    if (!preview.valid) {
        std::printf("[sandbox] placement blocked (%s) for %s\n", preview.reason.c_str(),
            assetName.c_str());
        return false;
    }
    return sandboxPlaceComputed(preview);
}

int MeshletRenderer::sandboxPlaceSelectedIndex(const std::string& assetName,
                                               const glm::vec3& groundPoint, float yawDeg,
                                               bool snap) {
    if (!sandboxActive_) return -1;
    SandboxPlacementPreview preview;
    if (!computePlacementAt(assetName, groundPoint, glm::vec3(0.0f, 1.0f, 0.0f), false, yawDeg,
            snap, preview)) {
        return -1;
    }
    if (!preview.valid) {
        std::printf("[sandbox] placement blocked (%s) for %s\n", preview.reason.c_str(),
            assetName.c_str());
        return -1;
    }
    const size_t before = sandboxBodies_.size();
    if (!sandboxPlaceComputed(preview)) return -1;
    if (sandboxBodies_.size() <= before) return -1;
    return static_cast<int>(sandboxBodies_.size() - 1u);
}

std::string MeshletRenderer::sandboxBodyAssetName(uint32_t bodyIndex) const {
    if (bodyIndex >= sandboxBodies_.size()) return std::string();
    const AssetRecord* rec = assets_.findAsset(sandboxBodies_[bodyIndex].assetId);
    return rec != nullptr ? rec->name : std::string();
}

bool MeshletRenderer::sandboxConvertBodyToDynamic(uint32_t bodyIndex) {
    return sandboxMakeBodyDynamic(bodyIndex);
}

MeshletRenderer::L8AnimationReport MeshletRenderer::runL8AnimationCheck() {
    L8AnimationReport report;
    if (!sandboxActive_) return report;
    int playerModel = -1;
    if (playerSkinnedIndex_ >= 0 &&
        playerSkinnedIndex_ < static_cast<int>(skinnedInstances_.size())) {
        playerModel = skinnedInstances_[static_cast<size_t>(playerSkinnedIndex_)].modelIndex;
    }
    if (playerModel < 0) {
        for (size_t i = 0; i < skinnedModels_.size(); ++i) {
            if (skinnedModels_[i].proceduralHumanoid) {
                playerModel = static_cast<int>(i);
                break;
            }
        }
    }
    bool allMaster = true;
    for (const SkinnedModelEntry& sm : skinnedModels_) {
        if (!sm.proceduralHumanoid || !sm.rig) continue;
        ++report.humanoids;
        if (!traversal::matchesMasterSkeleton(sm.rig->jointNames)) allMaster = false;
    }
    report.masterSkeleton = report.humanoids > 0 && allMaster;
    if (playerModel < 0 || playerModel >= static_cast<int>(skinnedModels_.size())) {
        return report;
    }
    const SkinnedModelEntry& sm = skinnedModels_[static_cast<size_t>(playerModel)];
    if (!sm.rig) return report;
    const RiggedModel& rig = *sm.rig;
    report.skeletonJoints = rig.jointNames.size();

    // Climb cycle shares the master skeleton and moves the limbs.
    std::vector<glm::mat4> idlePose;
    std::vector<glm::mat4> climbPose;
    RigPoseWeights idleW;
    idleW.idle = 1.0f;
    idleW.walk = 0.0f;
    idleW.run = 0.0f;
    idleW.talk = 0.0f;
    idleW.climb = 0.0f;
    rigEvaluatePose(rig, -1, 0.0f, idleW, 0.0f, idlePose);
    RigPoseWeights climbW;
    climbW.idle = 0.0f;
    climbW.walk = 0.0f;
    climbW.run = 0.0f;
    climbW.talk = 0.0f;
    climbW.climb = 1.0f;
    rigEvaluatePose(rig, -1, 0.0f, climbW, 0.7f, climbPose);
    const int handR = rigFindJoint(rig, "hand_r");
    const int handL = rigFindJoint(rig, "hand_l");
    const int footLJ = rigFindJoint(rig, "foot_l");
    const int footRJ = rigFindJoint(rig, "foot_r");
    const int headJ = rigFindJoint(rig, "head");
    if (handR >= 0 && handL >= 0 && footLJ >= 0 && footRJ >= 0 && headJ >= 0) {
        const glm::vec3 hr0 = traversal::rigJointModelPosition(rig, idlePose, handR);
        const glm::vec3 hr1 = traversal::rigJointModelPosition(rig, climbPose, handR);
        const glm::vec3 hl0 = traversal::rigJointModelPosition(rig, idlePose, handL);
        const glm::vec3 hl1 = traversal::rigJointModelPosition(rig, climbPose, handL);
        const glm::vec3 fl0 = traversal::rigJointModelPosition(rig, idlePose, footLJ);
        const glm::vec3 fl1 = traversal::rigJointModelPosition(rig, climbPose, footLJ);
        report.climbPose = glm::distance(hr0, hr1) > 0.18f &&
            glm::distance(hl0, hl1) > 0.18f && glm::distance(fl0, fl1) > 0.06f;
    }

    // Foot placement on the real wood stairs body.
    int stairsIdx = -1;
    for (uint32_t i = 0; i < sandboxBodies_.size(); ++i) {
        const std::string nm = sandboxBodyAssetName(i);
        if (nm.find("wood_stairs") != std::string::npos) {
            stairsIdx = static_cast<int>(i);
            break;
        }
    }
    if (stairsIdx >= 0 && footLJ >= 0 && footRJ >= 0) {
        const glm::mat4 stairXf = sandboxBodies_[static_cast<size_t>(stairsIdx)].current;
        traversal::FootPlantLock lockL;
        traversal::FootPlantLock lockR;
        float rawSlideMax = 0.0f;
        RigPoseWeights walkW;
        walkW.idle = 0.0f;
        walkW.walk = 1.0f;
        walkW.run = 0.0f;
        walkW.talk = 0.0f;
        walkW.climb = 0.0f;
        const float stride = 2.4f;
        const float soleLift = 0.075f;
        const int walkClip = sm.clipKeys.count("walk") ? sm.clipKeys.at("walk") : -1;
        auto evalPose = [&](float phase, std::vector<glm::mat4>& pose) {
            if (walkClip >= 0) {
                const RigPoseWeights none{0.0f, 0.0f, 0.0f, 0.0f};
                rigEvaluatePose(rig, walkClip, phase, none, 0.0f, pose);
            } else {
                rigEvaluatePose(rig, -1, 0.0f, walkW, phase, pose);
            }
        };
        float strideSpeed = 1.9f;
        float dirZ = 1.0f;
        if (walkClip >= 0 && walkClip < static_cast<int>(rig.clips.size())) {
            const float clipDur = std::max(rig.clips[static_cast<size_t>(walkClip)].duration, 0.1f);
            const int nSamples = 64;
            float negSum = 0.0f;
            float posSum = 0.0f;
            int negCount = 0;
            int posCount = 0;
            for (int i = 0; i < nSamples; ++i) {
                const float t0 = clipDur * static_cast<float>(i) / static_cast<float>(nSamples);
                const float t1 = clipDur * static_cast<float>(i + 1) / static_cast<float>(nSamples);
                std::vector<glm::mat4> p0;
                std::vector<glm::mat4> p1;
                evalPose(t0, p0);
                evalPose(t1, p1);
                for (int joint : {footLJ, footRJ}) {
                    const glm::vec3 q0 = traversal::rigJointModelPosition(rig, p0, joint);
                    const glm::vec3 q1 = traversal::rigJointModelPosition(rig, p1, joint);
                    const float vz = (q1.z - q0.z) / std::max(t1 - t0, 1e-4f);
                    if (vz < -0.25f) {
                        negSum += vz;
                        ++negCount;
                    } else if (vz > 0.25f) {
                        posSum += vz;
                        ++posCount;
                    }
                }
            }
            if (negCount >= posCount && negCount > 0) {
                strideSpeed = std::clamp(-negSum / static_cast<float>(negCount), 0.4f, 4.0f);
                dirZ = 1.0f;
            } else if (posCount > 0) {
                strideSpeed = std::clamp(posSum / static_cast<float>(posCount), 0.4f, 4.0f);
                dirZ = -1.0f;
            }
            std::printf("[l8-anim-cal] walk_clip=%d dur=%.2f stance_speed=%.2f dirZ=%.0f "
                        "neg=%d pos=%d\n",
                walkClip, static_cast<double>(clipDur), static_cast<double>(strideSpeed),
                static_cast<double>(dirZ), negCount, posCount);
        }
        auto stanceFootAt = [&](float phase) -> int {
            std::vector<glm::mat4> pNow;
            std::vector<glm::mat4> pPrev;
            evalPose(phase, pNow);
            evalPose(phase - 0.03f, pPrev);
            const float vL = traversal::rigJointModelPosition(rig, pNow, footLJ).z -
                traversal::rigJointModelPosition(rig, pPrev, footLJ).z;
            const float vR = traversal::rigJointModelPosition(rig, pNow, footRJ).z -
                traversal::rigJointModelPosition(rig, pPrev, footRJ).z;
            return (vL * dirZ) <= (vR * dirZ) ? 0 : 1;
        };

        const float stepRise = 0.18f;
        const float stepRun = 0.28f;
        const float stairBottom = (stairXf * glm::vec4(0.0f, -1.5f, 0.0f, 1.0f)).y;
        auto stairTopAt = [&](float localZ) -> float {
            const float zClamped = std::clamp(localZ, -1.0f, 1.0f);
            const int si = std::clamp(static_cast<int>((zClamped + 1.0f) / stepRun), 0, 6);
            return stairBottom + static_cast<float>(si + 1) * stepRise;
        };
        for (int k = 0; k < 8; ++k) {
            const float pathDist = 0.245f * static_cast<float>(k);
            const float lz = dirZ * (-0.86f + pathDist);
            const float localTop = stairTopAt(lz) - stairBottom - 1.5f;
            const glm::mat4 bodyXf = stairXf *
                glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, localTop, lz));
            const float phase = (walkClip >= 0)
                ? pathDist / strideSpeed
                : -dirZ * 2.0f * traversal::kPi * pathDist / stride;
            std::vector<glm::mat4> pose;
            evalPose(phase, pose);
            const glm::vec3 fL(bodyXf * glm::vec4(
                traversal::rigJointModelPosition(rig, pose, footLJ), 1.0f));
            const glm::vec3 fR(bodyXf * glm::vec4(
                traversal::rigJointModelPosition(rig, pose, footRJ), 1.0f));
            const glm::mat4 invStair = glm::inverse(stairXf);
            auto groundAt = [&](const glm::vec3& foot) -> float {
                const glm::vec3 lp(invStair * glm::vec4(foot, 1.0f));
                return stairTopAt(lp.z);
            };
            const float gL = groundAt(fL);
            const float gR = groundAt(fR);
            const bool stanceL = stanceFootAt(phase) == 0;
            const float errStance = stanceL ? (fL.y - soleLift - gL) : (fR.y - soleLift - gR);
            report.beforeFloat = std::max(report.beforeFloat, std::fabs(errStance));
            const traversal::FootPlacementResult fp = traversal::computeFootPlacement(
                stanceL ? fL.y - soleLift : gL, stanceL ? gR : fR.y - soleLift,
                gL, gR, 0.25f, 0.35f);
            const float resid = std::fabs(stanceL ? fp.leftResidual : fp.rightResidual);
            report.maxFloat = std::max(report.maxFloat, resid);
        }
        (void)lockL;
        (void)lockR;
        report.rawSlide = rawSlideMax;
        // Flat-ground slide pass: same rig, matched stride, locked stance feet.
        {
            traversal::FootPlantLock flatL;
            traversal::FootPlantLock flatR;
            std::vector<glm::mat4> pose;
            const float flatStride = 2.4f;
            const float flatY = stairBottom;
            for (int k = 0; k < 14; ++k) {
                const float dist = 0.12f * static_cast<float>(k);
                const glm::mat4 bodyXf = glm::translate(glm::mat4(1.0f),
                    glm::vec3(0.0f, flatY, dirZ * (dist - 0.8f)));
                const float phase = (walkClip >= 0)
                    ? dist / strideSpeed
                    : -dirZ * 2.0f * traversal::kPi * dist / flatStride;
                evalPose(phase, pose);
                const glm::vec3 fL(bodyXf * glm::vec4(
                    traversal::rigJointModelPosition(rig, pose, footLJ), 1.0f));
                const glm::vec3 fR(bodyXf * glm::vec4(
                    traversal::rigJointModelPosition(rig, pose, footRJ), 1.0f));
                traversal::FootPlantLock::Result lr;
                if (stanceFootAt(phase) == 0) {
                    lr = flatL.update(fL, flatY, soleLift, 0.20f, 0.22f);
                    flatR.reset();
                } else {
                    lr = flatR.update(fR, flatY, soleLift, 0.20f, 0.22f);
                    flatL.reset();
                }
                report.rawSlide = std::max(report.rawSlide, lr.rawSlide);
                report.maxSlide = std::max(report.maxSlide, lr.residual);
            }
        }
        report.footPlacement = report.beforeFloat > 0.015f && report.maxFloat <= 0.045f;
        report.noFloatOrSlide = report.footPlacement && report.maxSlide <= 0.08f;
    }

    // Head look-at: centre target and a hard-clamped side/rear target.
    if (headJ >= 0) {
        const glm::mat4 bodyXf = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 1.0f, 0.0f));
        const glm::vec3 headPos(bodyXf * glm::vec4(
            traversal::rigJointModelPosition(rig, idlePose, headJ), 1.0f));
        const glm::vec3 eye = headPos;
        const traversal::LookAtAngles centre = traversal::computeLookAt(eye,
            eye + glm::vec3(0.0f, 0.0f, 3.0f), 0.0f);
        const traversal::LookAtAngles side = traversal::computeLookAt(eye,
            eye + glm::vec3(3.0f, 0.0f, 0.3f), 0.0f);
        const traversal::LookAtAngles back = traversal::computeLookAt(eye,
            eye + glm::vec3(0.0f, 0.0f, -3.0f), 0.0f);
        const float sideDeg = side.yaw * 180.0f / traversal::kPi;
        const float backDeg = back.yaw * 180.0f / traversal::kPi;
        std::vector<glm::mat4> posed = idlePose;
        const glm::mat4 delta = glm::translate(glm::mat4(1.0f), headPos) *
            glm::rotate(glm::mat4(1.0f), side.yaw, glm::vec3(0.0f, 1.0f, 0.0f)) *
            glm::rotate(glm::mat4(1.0f), -side.pitch, glm::vec3(1.0f, 0.0f, 0.0f)) *
            glm::translate(glm::mat4(1.0f), -headPos);
        traversal::applyJointModelDelta(rig, posed, headJ, delta);
        bool moved = false;
        if (static_cast<size_t>(headJ) < posed.size() &&
            static_cast<size_t>(headJ) < idlePose.size()) {
            moved = glm::distance(glm::vec3(posed[static_cast<size_t>(headJ)][3]),
                glm::vec3(idlePose[static_cast<size_t>(headJ)][3])) > 1e-5f ||
                glm::distance(glm::vec3(posed[static_cast<size_t>(headJ)][0]),
                glm::vec3(idlePose[static_cast<size_t>(headJ)][0])) > 1e-4f;
        }
        report.headYawDeg = centre.yaw * 180.0f / traversal::kPi;
        report.headPitchDeg = centre.pitch * 180.0f / traversal::kPi;
        report.lookAt = centre.valid && std::fabs(report.headYawDeg) < 2.0f &&
            std::fabs(sideDeg - 60.0f) < 1.5f && std::fabs(backDeg - 60.0f) < 1.5f && moved;
    }

    // Body masks hide torso/arm/leg skin under clothes while head/hands stay.
    {
        const traversal::BodyMask mask = traversal::clothedBodyMask();
        std::vector<Vertex> masked;
        report.maskedVerts = static_cast<size_t>(traversal::applyBodyMask(
            rig, sm.bindVertices, idlePose, mask, masked));
        size_t headVisible = 0;
        for (size_t i = 0; i < masked.size() && i < rig.influences.size(); ++i) {
            const RigInfluence& inf = rig.influences[i];
            int dom = -1;
            float dw = -1.0f;
            for (int k = 0; k < 4; ++k) {
                if (inf.weight[k] > dw) {
                    dw = inf.weight[k];
                    dom = static_cast<int>(inf.joint[k]);
                }
            }
            if (dom >= 0 && static_cast<size_t>(dom) < rig.jointNames.size() &&
                traversal::regionForJoint(rig.jointNames[static_cast<size_t>(dom)]) ==
                    traversal::BodyRegion::Head && masked[i].position[1] > -100.0f) {
                ++headVisible;
            }
        }
        report.headVerts = headVisible;
        report.bodyMask = report.maskedVerts > 100u && headVisible > 10u;
    }
    return report;
}

glm::vec3 MeshletRenderer::liveSunDirection() const {
    const float cosEl = std::cos(weatherLive_.sunElevation);
    return glm::vec3(std::sin(weatherLive_.sunAzimuth) * cosEl,
        std::sin(weatherLive_.sunElevation),
        std::cos(weatherLive_.sunAzimuth) * cosEl);
}

bool MeshletRenderer::resolvePaletteAssetContaining(const std::string& token, AssetID& aid,
                                                    const AssetRecord*& rec,
                                                    const MeshAsset*& mesh) const {
    aid = kInvalidAssetId;
    rec = nullptr;
    mesh = nullptr;
    std::string needle = token;
    for (char& c : needle) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    for (const auto& entry : sandboxPalette_) {
        std::string lower = entry.first;
        for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (lower.find(needle) == std::string::npos) continue;
        const AssetRecord* r = assets_.findAsset(entry.second);
        if (r == nullptr) continue;
        const MeshAsset* m = assets_.findMesh(r->mesh);
        if (m == nullptr) continue;
        aid = entry.second;
        rec = r;
        mesh = m;
        return true;
    }
    return false;
}

MeshletRenderer::SandboxBody MeshletRenderer::makeSandboxBody(const AssetRecord& rec,
    const MeshAsset& mesh, const glm::mat4& model, bool anchored, bool startAsleep) {
    SandboxBody body;
    body.assetId = rec.id;
    body.mesh = rec.mesh;
    body.blasKey = mesh.blasKey;
    body.current = model;
    body.previous = model;
    body.anchored = anchored;
    body.awake = !anchored && !startAsleep;
    body.sleeping = anchored || startAsleep;
    body.halfExtents = glm::max((mesh.boundsMax - mesh.boundsMin) * 0.5f, glm::vec3(0.05f));
    {
        std::string lower = rec.name;
        for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (lower == "editor_light_warm") {
            body.lightKelvin = 2200.0f;
        } else if (lower == "editor_light_cool") {
            body.lightKelvin = 7500.0f;
        } else if (lower == "editor_light_spot") {
            body.lightType = 1;
            body.lightLumens = 600.0f;
            body.lightKelvin = 4200.0f;
            body.lightRadius = 12.0f;
            body.lightConeDeg = 32.0f;
            body.lightFlicker = 0.0f;
            body.lightCastShadow = true;
        } else if (lower == "editor_light_fire") {
            body.lightType = 2;
            body.lightLumens = 250.0f;
            body.lightKelvin = 1900.0f;
            body.lightRadius = 9.0f;
            body.lightConeDeg = 45.0f;
            body.lightFlicker = 0.35f;
            body.lightCastShadow = true;
        }
    }
    if (physicsActive_) {
        std::string err;
        if (anchored) {
            physics_.registerStaticShape(mesh.handle, mesh.vertices.data(),
                static_cast<uint32_t>(mesh.vertices.size()), mesh.indices.data(),
                static_cast<uint32_t>(mesh.indices.size()));
            body.staticIndex = physics_.addStaticBody(mesh.handle, model, rec.meta.friction,
                rec.meta.restitution, err);
            if (body.staticIndex < 0) {
                std::fprintf(stderr, "[sandbox] static body create failed: %s\n", err.c_str());
            }
        } else {
            SandboxPhysicsBodyDesc desc;
            desc.assetId = rec.id;
            desc.colliderType = ColliderType::Box;
            desc.mass = std::max(rec.meta.mass, 0.5f);
            desc.friction = rec.meta.friction;
            desc.restitution = rec.meta.restitution;
            desc.transform = model;
            desc.halfExtents = body.halfExtents;
            desc.sleeping = startAsleep;
            const int pidx = physics_.addBody(desc, err);
            if (pidx >= 0) {
                body.physicsIndex = pidx;
            } else {
                std::fprintf(stderr, "[sandbox] dynamic body create failed: %s\n", err.c_str());
            }
        }
    }
    destructDirty_ = true;
    return body;
}

// Actors, their gear and worn parts are found by index. Removing a body moves the last one
// into the gap, so whoever pointed at it must follow.
void MeshletRenderer::remapBodyIndex(size_t from, size_t to) {
    if (from == to) return;
    const auto moveU = [&](uint32_t& i) { if (i == from) i = static_cast<uint32_t>(to); };
    const auto moveI = [&](int& i) {
        if (i == static_cast<int>(to)) i = -1;
        if (i == static_cast<int>(from)) i = static_cast<int>(to);
    };
    moveU(npcBodyIndex_);
    moveU(playerBodyIndex_);
    moveU(horseBodyIndex_);
    moveI(playerWeaponBodyIndex_);
    moveI(playerShieldBodyIndex_);
    moveI(npcWeaponBodyIndex_);
    moveI(npcShieldBodyIndex_);
    for (int& i : playerToolBodyIndices_) moveI(i);
    for (SkinnedInstance& s : skinnedInstances_) {
        moveU(s.bodyIndex);
        moveI(s.weaponBody);
        moveI(s.shieldBody);
    }
}

// A lighter copy of a character for crowds: same skeleton, far fewer vertices to move.
int MeshletRenderer::crowdModel(int modelIndex) {
    constexpr size_t kEnough = 16000u;
    const std::string name = skinnedModels_[static_cast<size_t>(modelIndex)].name + "~crowd";
    for (size_t i = 0; i < skinnedModels_.size(); ++i) {
        if (skinnedModels_[i].name == name) return static_cast<int>(i);
    }
    SkinnedModelEntry light = skinnedModels_[static_cast<size_t>(modelIndex)];
    if (light.bindVertices.size() <= kEnough + kEnough / 4u ||
        light.rig->influences.size() != light.bindVertices.size()) return modelIndex;
    MeshAsset src;
    src.vertices = light.bindVertices;
    src.indices = light.indices;
    src.triangleMaterials = light.triangleMaterials;
    src.materialIndex = light.materialIndex;
    LodMeshData lod;
    const float ratio = static_cast<float>(kEnough) / static_cast<float>(light.bindVertices.size());
    if (!simplifyMeshToRatio(src, ratio, 0.012f, [](uint32_t) { return false; }, lod) ||
        lod.vertices.size() >= light.bindVertices.size()) return modelIndex;
    auto rig = std::make_shared<RiggedModel>(*light.rig);
    rig->influences.clear();
    rig->influences.reserve(lod.source.size());
    for (uint32_t v : lod.source) rig->influences.push_back(light.rig->influences[v]);
    std::printf("[people] %s for crowds: %zu -> %zu vertices\n", light.name.c_str(), light.bindVertices.size(),
        lod.vertices.size());
    light.name = name;
    light.rig = std::move(rig);
    light.bindVertices = std::move(lod.vertices);
    light.indices = std::move(lod.indices);
    light.triangleMaterials = std::move(lod.triangleMaterials);
    skinnedModels_.push_back(std::move(light));
    return static_cast<int>(skinnedModels_.size()) - 1;
}

void MeshletRenderer::spawnPeople() {
    actors_.assign(people_.size(), ActorDraw{});
    actorInstance_.assign(people_.size(), false);
    if (people_.empty()) return;
    std::vector<int> bodies; // every humanoid that is not a loose part of one
    for (size_t i = 0; i < skinnedModels_.size(); ++i) {
        const SkinnedModelEntry& m = skinnedModels_[i];
        if (m.proceduralHumanoid && !m.animal && !m.isCharacterPart && m.rig && m.name.find("~crowd") == std::string::npos) bodies.push_back(static_cast<int>(i));
    }
    const auto named = [&](const std::string& name) {
        for (int i : bodies) {
            if (skinnedModels_[static_cast<size_t>(i)].name == name) return i;
        }
        return -1;
    };
    static const std::unordered_map<std::string, std::vector<std::string>> kFits = {
        {"guard", {"knight_templar", "archer_forester", "viking_warrior"}},
        {"bandit", {"viking_warrior", "archer_forester"}},
        {"steward", {"townsman_blacksmith", "monk", "noblewoman", "wizard"}},
        {"villager", {"peasant_woman", "townsman_blacksmith", "monk", "noblewoman"}},
    };
    const auto gear = [&](AssetID asset, MeshHandle mesh) {
        SandboxBody b;
        b.assetId = asset;
        b.mesh = mesh;
        b.blasKey = mesh;
        b.current = b.previous = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, -1000.0f, 0.0f));
        b.anchored = true;
        b.awake = false;
        b.sleeping = true;
        b.noTlas = true;
        b.runtimeActor = true;
        b.halfExtents = glm::vec3(0.30f, 0.55f, 0.10f);
        sandboxBodies_.push_back(b);
        return static_cast<int>(sandboxBodies_.size()) - 1;
    };
    int placed = 0;
    for (size_t k = 0; k < people_.size() && !bodies.empty(); ++k) {
        const PersonDecl& p = people_[k];
        int model = named(p.model);
        if (const auto fit = kFits.find(p.role); model < 0 && fit != kFits.end()) {
            for (size_t i = 0; i < fit->second.size() && model < 0; ++i) model = named(fit->second[(i + k) % fit->second.size()]);
        }
        if (model < 0) model = bodies[k % bodies.size()];
        model = crowdModel(model);
        const int index = spawnSkinnedInstance(model, false);
        if (index < 0) continue;
        const SkinnedModelEntry& m = skinnedModels_[static_cast<size_t>(model)];
        SkinnedInstance& inst = skinnedInstances_[static_cast<size_t>(index)];
        inst.actor = static_cast<int>(k);
        SandboxBody b;
        b.assetId = m.assetId;
        b.mesh = b.blasKey = inst.meshHandle;
        b.current = b.previous = glm::translate(glm::mat4(1.0f), glm::vec3(p.at.x,
            sandboxTerrainHeightAt(p.at.x, p.at.y) + 0.02f - m.boundsMin.y, p.at.y));
        b.anchored = false;
        b.awake = true;
        b.sleeping = false;
        b.noTlas = false;
        b.runtimeActor = true;
        b.halfExtents = glm::max((m.boundsMax - m.boundsMin) * 0.5f, glm::vec3(0.1f));
        inst.bodyIndex = static_cast<uint32_t>(sandboxBodies_.size());
        sandboxBodies_.push_back(b);
        actors_[k].pos = glm::vec3(b.current[3]);
        actorInstance_[k] = true;
        if ((p.role == "guard" || p.role == "bandit") && longswordAssetId_ != kInvalidAssetId) {
            inst.weaponBody = gear(longswordAssetId_, longswordMeshHandle_);
            if (p.role == "guard" && shieldAssetId_ != kInvalidAssetId) inst.shieldBody = gear(shieldAssetId_, shieldMeshHandle_);
        }
        ++placed;
    }
    std::printf("[people] %d of %zu placed\n", placed, people_.size());
}

void MeshletRenderer::setActor(size_t i, const ActorDraw& draw) {
    if (i < actors_.size()) actors_[i] = draw;
}

void MeshletRenderer::formWornArmor(int modelIndex) {
    for (const std::string& item : wornArmorItems_) {
        const SkinnedModelEntry& body = skinnedModels_[static_cast<size_t>(modelIndex)];
        if (!body.rig) return;
        bool modelled = false;
        for (const SkinnedModelEntry& m : skinnedModels_) {
            modelled = modelled || (m.isCharacterPart && m.characterOwner == body.name && m.itemId == item);
        }
        if (modelled) continue;
        worn::Piece piece;
        std::string reason;
        if (!worn::form(*body.rig, body.bindVertices, body.indices, item, wornMaterials_, piece, reason)) {
            std::printf("[armor] %s not formed for %s: %s\n", item.c_str(), body.name.c_str(), reason.c_str());
            continue;
        }
        SkinnedModelEntry part;
        part.name = body.name + ":" + item;
        part.rig = std::make_shared<RiggedModel>(*body.rig);
        part.rig->clips.clear(); // worn parts take the wearer's pose
        part.rig->influences = std::move(piece.influences);
        part.materialIndex = wornMaterials_.steel;
        part.bindVertices = std::move(piece.vertices);
        part.indices = std::move(piece.indices);
        part.triangleMaterials = std::move(piece.triangleMaterials);
        part.boundsMin = piece.boundsMin;
        part.boundsMax = piece.boundsMax;
        part.proceduralHumanoid = body.proceduralHumanoid;
        part.skipAnimLibrary = true;
        part.isCharacterPart = true;
        part.characterOwner = body.name;
        part.partCategory = "armor";
        part.equipSlot = worn::slotForItem(item);
        part.itemId = item;
        part.displayName = item;
        AssetMeta meta;
        meta.supportTag = "character_part";
        const MeshHandle mesh = assets_.addMesh(part.name, part.bindVertices, part.indices, part.materialIndex,
            "worn:" + item);
        if (MeshAsset* ma = assets_.findMeshMutable(mesh)) ma->triangleMaterials = part.triangleMaterials;
        part.paletteMesh = mesh;
        part.assetId = assets_.addRuntimeAsset(part.name, mesh, meta);
        std::printf("[armor] formed %s for %s: %zu tris\n", item.c_str(), body.name.c_str(), part.indices.size() / 3u);
        skinnedModels_.push_back(std::move(part));
    }
}

void MeshletRenderer::removeSandboxBodyAt(size_t index) {
    if (index >= sandboxBodies_.size()) return;
    // Temporary physics balls / debris never invalidate registered bond graphs.
    if (!sandboxBodies_[index].impactBall && sandboxBodies_[index].anchored &&
        sandboxBodies_[index].destructEntity >= 0) {
        destructDirty_ = true;
    }
    const uint64_t removedOwnerPid = sandboxBodies_[index].persistentId;
    SandboxBody& body = sandboxBodies_[index];
    if (npcActive_ && index == npcBodyIndex_) npcActive_ = false;
    if (physicsActive_) {
        if (body.anchored) {
            if (body.staticIndex >= 0) {
                physics_.removeStaticBodyByIndex(body.staticIndex);
                body.staticIndex = -1;
            }
        } else if (body.physicsIndex >= 0) {
            const int removedPhys = body.physicsIndex;
            if (physics_.removeDynamicBodyByIndex(static_cast<size_t>(removedPhys))) {
                for (size_t i = 0; i < sandboxBodies_.size(); ++i) {
                    if (i == index) continue;
                    if (sandboxBodies_[i].physicsIndex > removedPhys) {
                        --sandboxBodies_[i].physicsIndex;
                    }
                }
            }
            body.physicsIndex = -1;
        }
    }
    freeBrokenAsset(sandboxBodies_[index]);
    remapBodyIndex(sandboxBodies_.size() - 1u, index);
    sandboxBodies_[index] = sandboxBodies_.back();
    sandboxBodies_.pop_back();
    // E21: decal tiles still owned by a removed body go with it. Tiles that were
    // reparented to fracture chunks before the wall was removed are untouched.
    for (size_t i = sandboxBodies_.size(); i-- > 0;) {
        if (sandboxBodies_[i].decalOwnerPid == removedOwnerPid) {
            removeSandboxBodyAt(i);
        }
    }
}

void MeshletRenderer::trimRubblePool() {
    const size_t maxRubble = static_cast<size_t>(std::clamp(settings_.maxRubbleBodies, 8, 9600));
    // Chips make room first, the oldest of them; logs and wall sections have a budget of their own.
    const auto isBig = [](const SandboxBody& b) {
        const glm::vec3 half = b.halfExtents * glm::length(glm::vec3(b.current[0]));
        return std::max(half.x, std::max(half.y, half.z)) > 0.6f;
    };
    constexpr size_t kMaxBig = 240;
    for (const bool big : {false, true}) {
        const size_t limit = big ? kMaxBig : maxRubble;
        size_t count = 0;
        for (const SandboxBody& body : sandboxBodies_) count += body.isRubble && isBig(body) == big ? 1u : 0u;
        for (; count > limit; --count) {
            size_t oldest = sandboxBodies_.size();
            uint64_t oldestSeq = std::numeric_limits<uint64_t>::max();
            for (size_t i = 0; i < sandboxBodies_.size(); ++i) {
                const SandboxBody& b = sandboxBodies_[i];
                if (b.isRubble && isBig(b) == big && b.rubbleSeq < oldestSeq) {
                    oldestSeq = b.rubbleSeq;
                    oldest = i;
                }
            }
            if (oldest >= sandboxBodies_.size()) break;
            removeSandboxBodyAt(oldest);
        }
    }
}

void MeshletRenderer::spawnDebrisChips(const glm::vec3& position, const glm::vec3& dir,
                                       int count, float scale) {
    if (!sandboxActive_ || count <= 0) return;
    const AssetRecord* rec = assets_.findAsset(1002u); // sandbox_sphere chip primitive
    if (rec == nullptr) return;
    const MeshAsset* mesh = assets_.findMesh(rec->mesh);
    if (mesh == nullptr) return;
    const glm::vec3 ext = glm::max(mesh->boundsMax - mesh->boundsMin, glm::vec3(0.001f));
    const float maxExt = std::max(ext.x, std::max(ext.y, ext.z));
    const float baseScale = std::max(scale, 0.01f) / maxExt;
    uint32_t hash = static_cast<uint32_t>(frameCounter_) * 2654435761u ^
        static_cast<uint32_t>(sandboxBodies_.size() * 40503u);
    auto rand01 = [&]() {
        hash = hash * 747796405u + 2891336453u;
        const uint32_t word = ((hash >> ((hash >> 28u) + 4u)) ^ hash) * 277803737u;
        return static_cast<float>((word >> 22u) ^ word) * 2.3283064365386963e-10f;
    };
    for (int i = 0; i < count; ++i) {
        if (sandboxBodies_.size() >= kMaxSandboxBodies) break;
        const float s = baseScale * (0.65f + 0.7f * rand01());
        const glm::vec3 offset((rand01() - 0.5f) * 0.25f, (rand01() - 0.5f) * 0.2f,
            (rand01() - 0.5f) * 0.25f);
        const glm::vec3 pos = position + offset;
        const glm::vec3 axis = glm::normalize(glm::vec3(rand01() - 0.5f, rand01() - 0.5f,
            rand01() - 0.5f) + glm::vec3(0.01f));
        const float angle = rand01() * 6.2831853f;
        const glm::mat4 model = glm::translate(glm::mat4(1.0f), pos) *
            glm::rotate(glm::mat4(1.0f), angle, axis) * glm::scale(glm::mat4(1.0f), glm::vec3(s));
        SandboxBody chip;
        chip.assetId = rec->id;
        chip.mesh = rec->mesh;
        chip.blasKey = mesh->blasKey;
        chip.current = model;
        chip.previous = model;
        chip.halfExtents = glm::max(ext * 0.5f, glm::vec3(0.02f));
        chip.anchored = false;
        chip.awake = true;
        chip.sleeping = false;
        chip.isRubble = true;
        chip.rubbleSeq = ++rubbleSeqCounter_;
        if (physicsActive_) {
            SandboxPhysicsBodyDesc desc;
            desc.assetId = rec->id;
            desc.colliderType = ColliderType::Convex;
            desc.mass = std::max(0.05f, 0.25f * scale);
            desc.friction = rec->meta.friction;
            desc.restitution = 0.25f;
            desc.transform = model;
            desc.halfExtents = chip.halfExtents;
            const glm::vec3 kick = glm::normalize(glm::vec3(rand01() - 0.5f, 0.7f + rand01() * 0.6f,
                rand01() - 0.5f) + glm::vec3(dir.x, 0.0f, dir.z) * 0.8f);
            desc.linearVelocity = kick * (1.2f + 2.2f * rand01());
            desc.angularVelocity = glm::vec3(rand01() - 0.5f, rand01() - 0.5f,
                rand01() - 0.5f) * 9.0f;
            std::string err;
            const int pidx = physics_.addBody(desc, err);
            if (pidx >= 0) {
                chip.physicsIndex = pidx;
            } else {
                std::fprintf(stderr, "[debris] chip body failed: %s\n", err.c_str());
            }
        }
        sandboxBodies_.push_back(chip);
    }
    trimRubblePool();
}

void MeshletRenderer::spawnFractureChips(const glm::vec3& position, const glm::vec3& dir,
                                         int count, float scale, uint32_t materialIndex) {
    if (!sandboxActive_ || count <= 0) return;
    const uint32_t chunkMat = (materialIndex >= 4u && materialIndex <= 7u) ? materialIndex : 4u;
    const AssetRecord* rec = assets_.findAsset(fractureChunkAssetByMat_[chunkMat]);
    if (rec == nullptr) {
        spawnDebrisChips(position, dir, count, scale);
        return;
    }
    const MeshAsset* mesh = assets_.findMesh(rec->mesh);
    if (mesh == nullptr) {
        spawnDebrisChips(position, dir, count, scale);
        return;
    }
    const glm::vec3 ext = glm::max(mesh->boundsMax - mesh->boundsMin, glm::vec3(0.001f));
    const float maxExt = std::max(ext.x, std::max(ext.y, ext.z));
    const float baseScale = std::max(scale, 0.008f) / maxExt;
    uint32_t hash = static_cast<uint32_t>(frameCounter_) * 2654435761u ^
        static_cast<uint32_t>(sandboxBodies_.size() * 40503u) ^ (chunkMat * 2654435761u);
    auto rand01 = [&]() {
        hash = hash * 747796405u + 2891336453u;
        const uint32_t word = ((hash >> ((hash >> 28u) + 4u)) ^ hash) * 277803737u;
        return static_cast<float>((word >> 22u) ^ word) * 2.3283064365386963e-10f;
    };
    for (int i = 0; i < count; ++i) {
        if (sandboxBodies_.size() >= kMaxSandboxBodies) break;
        const float s = baseScale * (0.55f + 0.8f * rand01());
        const glm::vec3 offset((rand01() - 0.5f) * 0.25f, (rand01() - 0.5f) * 0.2f,
            (rand01() - 0.5f) * 0.25f);
        const glm::vec3 pos = position + offset;
        const glm::vec3 axis = glm::normalize(glm::vec3(rand01() - 0.5f, rand01() - 0.5f,
            rand01() - 0.5f) + glm::vec3(0.01f));
        const glm::mat4 model = glm::translate(glm::mat4(1.0f), pos) *
            glm::rotate(glm::mat4(1.0f), rand01() * 6.2831853f, axis) *
            glm::scale(glm::mat4(1.0f), glm::vec3(s));
        SandboxBody chip;
        chip.assetId = rec->id;
        chip.mesh = rec->mesh;
        chip.blasKey = mesh->blasKey;
        chip.materialIndex = chunkMat;
        chip.current = model;
        chip.previous = model;
        chip.halfExtents = glm::max(ext * 0.5f, glm::vec3(0.02f));
        chip.anchored = false;
        chip.awake = true;
        chip.sleeping = false;
        chip.isRubble = true;
        chip.rubbleSeq = ++rubbleSeqCounter_;
        chip.health = -1;
        if (physicsActive_) {
            SandboxPhysicsBodyDesc desc;
            desc.assetId = rec->id;
            desc.colliderType = ColliderType::Box;
            desc.mass = std::max(0.04f, 0.2f * scale * (0.5f + rand01()));
            desc.friction = rec->meta.friction;
            desc.restitution = 0.22f;
            desc.transform = model;
            desc.halfExtents = chip.halfExtents;
            const glm::vec3 kick = glm::normalize(glm::vec3(rand01() - 0.5f,
                0.7f + rand01() * 0.6f, rand01() - 0.5f) +
                glm::vec3(dir.x, 0.0f, dir.z) * 0.8f);
            desc.linearVelocity = kick * (1.2f + 2.2f * rand01());
            desc.angularVelocity = glm::vec3(rand01() - 0.5f, rand01() - 0.5f,
                rand01() - 0.5f) * 9.0f;
            std::string err;
            const int pidx = physics_.addBody(desc, err);
            if (pidx >= 0) chip.physicsIndex = pidx;
            else std::fprintf(stderr, "[debris] fracture chip body failed: %s\n", err.c_str());
        }
        sandboxBodies_.push_back(chip);
    }
    trimRubblePool();
}

void MeshletRenderer::spawnDebrisStress(int awakeCount, int asleepCount) {
    awakeCount = std::clamp(awakeCount, 0, 9000);
    asleepCount = std::clamp(asleepCount, 0, 9000);
    const int total = awakeCount + asleepCount;
    if (total <= 0) return;
    const AssetRecord* rec = assets_.findAsset(fractureChunkAssetByMat_[4]);
    const MeshAsset* mesh = (rec != nullptr) ? assets_.findMesh(rec->mesh) : nullptr;
    if (rec == nullptr || mesh == nullptr) {
        std::fprintf(stderr, "[stress] chunk asset unavailable\n");
        return;
    }
    const glm::vec3 ext = glm::max(mesh->boundsMax - mesh->boundsMin, glm::vec3(0.01f));
    const int cols = std::max(1, static_cast<int>(std::ceil(std::sqrt(static_cast<float>(total)))));
    uint32_t rng = 0x3A57C0DEu;
    auto rnd = [&]() -> float {
        rng = rng * 1664525u + 1013904223u;
        return static_cast<float>((rng >> 8u) & 0xFFFFu) / 65536.0f;
    };
    int spawnedAwake = 0;
    int spawnedAsleep = 0;
    for (int i = 0; i < total; ++i) {
        if (sandboxBodies_.size() >= kMaxSandboxBodies) break;
        const bool asleep = (i >= awakeCount);
        const int ix = i % cols;
        const int iz = (i / cols) % cols;
        const float x = 6.0f + static_cast<float>(ix) * 0.42f + (rnd() - 0.5f) * 0.05f;
        const float z = -40.0f + static_cast<float>(iz) * 0.82f + (rnd() - 0.5f) * 0.05f;
        const float ground = sandboxTerrainHeightAt(x, z);
        const float y = asleep ? (ground + 0.10f) : (ground + 0.9f + 0.6f * rnd());
        const float scale = 0.22f + 0.05f * rnd();
        const glm::vec3 axis = glm::normalize(glm::vec3(rnd() - 0.5f, rnd() - 0.5f,
            rnd() - 0.5f) + glm::vec3(0.01f));
        const glm::mat4 model = glm::translate(glm::mat4(1.0f), glm::vec3(x, y, z)) *
            glm::rotate(glm::mat4(1.0f), rnd() * 6.2831853f, axis) *
            glm::scale(glm::mat4(1.0f), glm::vec3(scale));
        SandboxBody b;
        b.persistentId = nextPersistentId_++;
        b.assetId = rec->id;
        b.mesh = rec->mesh;
        b.materialIndex = 4u;
        b.health = -1;
        b.current = model;
        b.previous = model;
        b.halfExtents = ext * 0.5f;
        b.anchored = false;
        b.awake = !asleep;
        b.sleeping = asleep;
        b.isRubble = false;
        b.noTlas = asleep;
        if (physicsActive_) {
            SandboxPhysicsBodyDesc desc;
            desc.assetId = rec->id;
            desc.colliderType = ColliderType::Box;
            desc.mass = 0.5f;
            desc.friction = 0.7f;
            desc.restitution = 0.08f;
            desc.transform = model;
            desc.halfExtents = b.halfExtents;
            desc.sleeping = asleep;
            desc.linearVelocity = glm::vec3(0.0f);
            desc.angularVelocity = glm::vec3(0.0f);
            std::string err;
            const int pidx = physics_.addBody(desc, err);
            if (pidx >= 0) {
                b.physicsIndex = pidx;
            } else {
                std::fprintf(stderr, "[stress] body add failed: %s\n", err.c_str());
                continue;
            }
        }
        sandboxBodies_.push_back(b);
        if (asleep) ++spawnedAsleep;
        else ++spawnedAwake;
    }
    std::printf("[stress] debris spawned: awake=%d asleep=%d bodies=%zu cap=%zu grid=%dx%d\n",
        spawnedAwake, spawnedAsleep, sandboxBodies_.size(), kMaxSandboxBodies, cols, cols);
}

// Phase 1B: pooled dynamic cobblestone rubble chunks (maxRubbleBodies cap).
void MeshletRenderer::spawnCobbleRubble(const glm::vec3& position, const glm::vec3& dir, int count,
                                        float scale) {
    if (!sandboxActive_ || count <= 0) return;
    const AssetRecord* rec = assets_.findAsset(cobbleChunkAssetId_);
    if (rec == nullptr) rec = assets_.findAsset(1002u);
    if (rec == nullptr) return;
    const MeshAsset* mesh = assets_.findMesh(rec->mesh);
    if (mesh == nullptr) return;
    const glm::vec3 ext = glm::max(mesh->boundsMax - mesh->boundsMin, glm::vec3(0.001f));
    const float maxExt = std::max(ext.x, std::max(ext.y, ext.z));
    const float baseScale = std::max(scale, 0.02f) / maxExt;
    uint32_t hash = static_cast<uint32_t>(frameCounter_) * 2654435761u ^
        static_cast<uint32_t>(sandboxBodies_.size() * 40503u + rubbleSeqCounter_ * 97u);
    auto rand01 = [&]() {
        hash = hash * 747796405u + 2891336453u;
        const uint32_t word = ((hash >> ((hash >> 28u) + 4u)) ^ hash) * 277803737u;
        return static_cast<float>((word >> 22u) ^ word) * 2.3283064365386963e-10f;
    };
    const glm::vec3 fwdFlat = (glm::length(glm::vec3(dir.x, 0.0f, dir.z)) > 1e-4f)
        ? glm::normalize(glm::vec3(dir.x, 0.0f, dir.z)) : glm::vec3(0.0f, 0.0f, 1.0f);
    for (int i = 0; i < count; ++i) {
        if (sandboxBodies_.size() >= kMaxSandboxBodies) break;
        const float s = baseScale * (0.55f + 0.70f * rand01());
        const float ang = 6.2831853f * (static_cast<float>(i) + rand01()) / static_cast<float>(count);
        const float rad = 0.22f + 0.55f * rand01();
        const glm::vec3 radial(std::cos(ang), 0.0f, std::sin(ang));
        const glm::vec3 pos = position + radial * rad + glm::vec3(0.0f, 0.03f + 0.05f * rand01(), 0.0f);
        const glm::vec3 axis = glm::normalize(glm::vec3(rand01() - 0.5f, rand01() - 0.5f,
            rand01() - 0.5f) + glm::vec3(0.01f));
        const float angle = rand01() * 6.2831853f;
        const glm::mat4 model = glm::translate(glm::mat4(1.0f), pos) *
            glm::rotate(glm::mat4(1.0f), angle, axis) * glm::scale(glm::mat4(1.0f), glm::vec3(s));
        SandboxBody chunk;
        chunk.assetId = rec->id;
        chunk.mesh = rec->mesh;
        chunk.blasKey = mesh->blasKey;
        chunk.current = model;
        chunk.previous = model;
        chunk.halfExtents = glm::max(ext * 0.5f * s, glm::vec3(0.03f));
        chunk.anchored = false;
        chunk.awake = true;
        chunk.sleeping = false;
        chunk.isRubble = true;
        chunk.rubbleSeq = ++rubbleSeqCounter_;
        if (physicsActive_) {
            SandboxPhysicsBodyDesc desc;
            desc.assetId = rec->id;
            desc.colliderType = ColliderType::Box;
            desc.mass = std::max(0.6f, 2.5f * s);
            desc.friction = rec->meta.friction;
            desc.restitution = 0.15f;
            desc.transform = model;
            desc.halfExtents = chunk.halfExtents;
            const glm::vec3 kick = fwdFlat * (0.5f + 1.2f * rand01()) + radial * 0.55f +
                glm::vec3(0.0f, 1.0f + 1.1f * rand01(), 0.0f);
            desc.linearVelocity = kick * (1.3f + 1.5f * rand01());
            desc.angularVelocity = glm::vec3(rand01() - 0.5f, rand01() - 0.5f,
                rand01() - 0.5f) * 12.0f;
            std::string err;
            const int pidx = physics_.addBody(desc, err);
            if (pidx >= 0) {
                chunk.physicsIndex = pidx;
            } else {
                std::fprintf(stderr, "[courtyard] cobble rubble body failed: %s\n", err.c_str());
            }
        }
        sandboxBodies_.push_back(chunk);
    }
    trimRubblePool();
}

// Phase 1B: Hit 2 on a courtyard cobble_slab — remove tile, spawn 6-10 pooled
// Jolt rubble chunks and carve a shallow 0.15 m SDF depression exposing earth.
bool MeshletRenderer::breakCourtyardSlab(uint32_t bodyIndex, const glm::vec3& hitPos,
                                         const glm::vec3& dir) {
    if (!sandboxActive_ || bodyIndex >= sandboxBodies_.size()) return false;
    const SandboxBody slab = sandboxBodies_[bodyIndex];
    const glm::vec3 center(slab.current[3]);
    const glm::vec3 slabTop(center.x,
        std::max(center.y + slab.halfExtents.y * 0.5f, hitPos.y), center.z);
    removeSandboxBodyAt(bodyIndex);
    const int chunkCount = 6 + static_cast<int>(rubbleSeqCounter_ % 5u);
    spawnCobbleRubble(glm::vec3(center.x, slabTop.y, center.z), dir, chunkCount, 0.20f);
    const glm::vec3 slabImpact(center.x, slabTop.y, center.z);
    playImpactSoundAt(7, 1.0f, slabImpact);
    playImpactPair(kToolIron, 7, 0.95f, &slabImpact);
    playCollapseSound(7, 0.85f, 0.9f);
    requestLightHistoryReset(slabImpact, 2.0f);
    spawnDustCloud(slabImpact, 1.0f, 18, 2u);
    // Carve a 0.15 m deep bowl into the underlying SDF terrain so the player can
    // keep digging straight down from the broken tile (dirt/ground exposed).
    const float radius = 0.62f;
    const float depth = 0.15f;
    const float groundY = sandboxTerrainHeightAt(center.x, center.z);
    CsgOp op;
    op.type = CsgOpType::CarveSphere;
    op.radius = radius;
    op.center = glm::vec3(center.x, groundY + radius - depth, center.z);
    const bool carved = applyCsgOpRecorded(op);
    rebuildSandboxRenderGeometry();
    updateSandboxInstancesAndTlas();
    std::printf("[courtyard] shatter cobble_slab at (%.2f %.2f %.2f): %d pooled cobble chunks, "
        "SDF depression %.2f m (carved=%d)\n", static_cast<double>(center.x),
        static_cast<double>(center.y), static_cast<double>(center.z), chunkCount,
        static_cast<double>(depth), carved ? 1 : 0);
    return true;
}

bool MeshletRenderer::spawnStumpAt(const glm::vec3& position, float yawDeg) {
    if (!sandboxActive_) return false;
    AssetID aid = kInvalidAssetId;
    const AssetRecord* rec = nullptr;
    const MeshAsset* mesh = nullptr;
    if (!resolvePaletteAssetContaining("stump", aid, rec, mesh)) return false;
    if (sandboxBodies_.size() >= kMaxSandboxBodies) return false;
    const glm::mat4 model = glm::translate(glm::mat4(1.0f), position) *
        glm::rotate(glm::mat4(1.0f), glm::radians(yawDeg), glm::vec3(0.0f, 1.0f, 0.0f));
    sandboxBodies_.push_back(makeSandboxBody(*rec, *mesh, model, true, false));
    std::printf("[tree] stump placed (%s) at (%.2f %.2f %.2f)\n", rec->name.c_str(),
        static_cast<double>(position.x), static_cast<double>(position.y),
        static_cast<double>(position.z));
    return true;
}

bool MeshletRenderer::sandboxRepairBody(uint32_t bodyIndex) {
    if (!sandboxActive_ || bodyIndex >= sandboxBodies_.size()) return false;
    SandboxBody& body = sandboxBodies_[bodyIndex];
    const AssetRecord* rec = assets_.findAsset(body.assetId);
    if (rec == nullptr) return false;
    const glm::mat4 oldM = body.current;
    const bool hadIntact = body.hasIntactTransform;
    if (hadIntact) {
        body.current = body.intactTransform;
        body.previous = body.current;
    }
    body.health = -1;
    body.damage = 0.0f;
    body.hasIntactTransform = false;
    if (hadIntact && physicsActive_ && body.anchored) {
        if (body.staticIndex >= 0) {
            physics_.removeStaticBodyByIndex(body.staticIndex);
            body.staticIndex = -1;
        }
        const MeshAsset* physMesh = assets_.findMesh(body.mesh);
        if (physMesh != nullptr) {
            std::string err;
            physics_.registerStaticShape(physMesh->handle, physMesh->vertices.data(),
                static_cast<uint32_t>(physMesh->vertices.size()), physMesh->indices.data(),
                static_cast<uint32_t>(physMesh->indices.size()));
            body.staticIndex = physics_.addStaticBody(physMesh->handle, body.current,
                rec->meta.friction, rec->meta.restitution, err);
        }
    }
    if (hadIntact && body.persistentId != 0 && !replayingCommand_) {
        const uint64_t pid = body.persistentId;
        const glm::mat4 restored = body.current;
        sandboxRecordTransform(pid, oldM, restored);
    }
    if (!refreshSandboxRenderGeometry()) rebuildSandboxRenderGeometry();
    updateSandboxInstancesAndTlas();
    std::printf("[repair] restored body %u (%s)%s\n", bodyIndex, rec->name.c_str(),
        hadIntact ? " transform+health" : " health");
    return true;
}

int MeshletRenderer::sandboxDuplicateBody(uint32_t bodyIndex) {
    if (!sandboxActive_ || bodyIndex >= sandboxBodies_.size()) return -1;
    if (sandboxBodies_.size() >= kMaxSandboxBodies) {
        std::printf("[editor] duplicate rejected: body limit reached\n");
        return -1;
    }
    const SandboxBody src = sandboxBodies_[bodyIndex];
    if (isSkinnedMeshHandle(src.mesh) || src.mesh == horizonRingMeshHandle_ ||
        src.mesh == npcMeshHandle_) {
        std::printf("[editor] duplicate rejected: special body\n");
        return -1;
    }
    const AssetRecord* rec = assets_.findAsset(src.assetId);
    const MeshAsset* mesh = (rec != nullptr) ? assets_.findMesh(rec->mesh) : nullptr;
    if (rec == nullptr || mesh == nullptr || mesh->indices.empty()) return -1;
    const glm::vec3 ext = glm::max(mesh->boundsMax - mesh->boundsMin, glm::vec3(0.1f));
    const float sx = glm::length(glm::vec3(src.current[0]));
    const float sy = glm::length(glm::vec3(src.current[1]));
    const float sz = glm::length(glm::vec3(src.current[2]));
    const float stepX = ext.x * std::max(sx, 0.01f) + 0.12f;
    const float stepY = ext.y * std::max(sy, 0.01f) + 0.12f;
    const float stepZ = ext.z * std::max(sz, 0.01f) + 0.12f;
    const glm::vec3 offsets[] = {
        {stepX, 0.0f, 0.0f}, {-stepX, 0.0f, 0.0f},
        {0.0f, 0.0f, stepZ}, {0.0f, 0.0f, -stepZ},
        {stepX, 0.0f, stepZ}, {-stepX, 0.0f, -stepZ},
        {0.0f, stepY, 0.0f}, {0.0f, -stepY, 0.0f},
    };
    bool found = false;
    glm::mat4 chosen(1.0f);
    glm::vec3 chosenOffset(0.0f);
    for (const glm::vec3& off : offsets) {
        const glm::mat4 candM = glm::translate(glm::mat4(1.0f), off) * src.current;
        const PlacementObb ob = placementObbFromTransform(candM, mesh->boundsMin, mesh->boundsMax);
        if (placementOverlapsBodies(ob, 0.02f)) continue;
        if (off.y <= 0.0f && placementEmbeddedInTerrain(ob, 0.02f)) continue;
        chosen = candM;
        chosenOffset = off;
        found = true;
        break;
    }
    if (!found) {
        std::printf("[editor] duplicate rejected: no free space around body %u (%s)\n",
            bodyIndex, rec->name.c_str());
        return -1;
    }
    SandboxBody dup = src;
    dup.persistentId = nextPersistentId_++;
    dup.current = chosen;
    dup.previous = chosen;
    dup.linearVelocity = glm::vec3(0.0f);
    dup.angularVelocity = glm::vec3(0.0f);
    dup.anchored = true;
    dup.awake = false;
    dup.sleeping = true;
    dup.physicsIndex = -1;
    dup.staticIndex = -1;
    dup.isRubble = false;
    dup.rubbleSeq = 0;
    dup.rubbleRestTime = 0.0f;
    dup.prevLinearVelY = 0.0f;
    dup.damage = 0.0f;
    dup.health = -1;
    dup.pendingCollapse = false;
    dup.collapseDelay = 0.0f;
    dup.noTlas = false;
    if (physicsActive_) {
        std::string err;
        physics_.registerStaticShape(mesh->handle, mesh->vertices.data(),
            static_cast<uint32_t>(mesh->vertices.size()), mesh->indices.data(),
            static_cast<uint32_t>(mesh->indices.size()));
        dup.staticIndex = physics_.addStaticBody(mesh->handle, chosen, rec->meta.friction,
            rec->meta.restitution, err);
        if (dup.staticIndex < 0) {
            std::fprintf(stderr, "[editor] duplicate static body failed: %s\n", err.c_str());
        }
    }
    sandboxBodies_.push_back(dup);
    if (!refreshSandboxRenderGeometry()) rebuildSandboxRenderGeometry();
    updateSandboxInstancesAndTlas();
    const int newIdx = findBodyIndexByPersistentId(dup.persistentId);
    if (newIdx >= 0 && !replayingCommand_) {
        EditorCommand cmd;
        cmd.kind = EditorCommand::Kind::Place;
        cmd.persistentId = dup.persistentId;
        cmd.snapshot = captureBodySnapshot(sandboxBodies_[static_cast<size_t>(newIdx)]);
        pushEditCommand(cmd);
    }
    std::printf("[editor] duplicated body %u (%s) -> body %d offset=(%.2f %.2f %.2f)\n",
        bodyIndex, rec->name.c_str(), newIdx, static_cast<double>(chosenOffset.x),
        static_cast<double>(chosenOffset.y), static_cast<double>(chosenOffset.z));
    return newIdx;
}

int MeshletRenderer::sandboxFindBodyIndex(uint64_t id) const {
    return findBodyIndexByPersistentId(id);
}

bool MeshletRenderer::sandboxSetBodyName(uint32_t bodyIndex, const std::string& name) {
    if (!sandboxActive_ || bodyIndex >= sandboxBodies_.size()) return false;
    SandboxBody& body = sandboxBodies_[bodyIndex];
    recordBodyProperty(body, EditorCommand::Property::Name, body.customName, name);
    body.customName = name;
    std::printf("[editor] body %u renamed to '%s'\n", bodyIndex, name.c_str());
    return true;
}

std::string MeshletRenderer::sandboxBodyName(uint32_t bodyIndex) const {
    if (bodyIndex >= sandboxBodies_.size()) return std::string();
    return sandboxBodies_[bodyIndex].customName;
}

bool MeshletRenderer::sandboxSetBodyLocked(uint32_t bodyIndex, bool locked) {
    if (!sandboxActive_ || bodyIndex >= sandboxBodies_.size()) return false;
    SandboxBody& body = sandboxBodies_[bodyIndex];
    recordBodyProperty(body, EditorCommand::Property::Locked,
        body.locked ? "1" : "0", locked ? "1" : "0");
    body.locked = locked;
    std::printf("[editor] body %u %s\n", bodyIndex, locked ? "locked" : "unlocked");
    return true;
}

bool MeshletRenderer::sandboxBodyLocked(uint32_t bodyIndex) const {
    if (bodyIndex >= sandboxBodies_.size()) return false;
    return sandboxBodies_[bodyIndex].locked;
}

bool MeshletRenderer::sandboxSetBodyGroup(uint32_t bodyIndex, const std::string& group) {
    if (!sandboxActive_ || bodyIndex >= sandboxBodies_.size()) return false;
    SandboxBody& body = sandboxBodies_[bodyIndex];
    recordBodyProperty(body, EditorCommand::Property::Group, body.group, group);
    body.group = group;
    std::printf("[editor] body %u group '%s'\n", bodyIndex, group.c_str());
    return true;
}

std::string MeshletRenderer::sandboxBodyGroup(uint32_t bodyIndex) const {
    if (bodyIndex >= sandboxBodies_.size()) return std::string();
    return sandboxBodies_[bodyIndex].group;
}

int MeshletRenderer::sandboxSetBodiesGroup(const std::vector<uint64_t>& ids,
                                           const std::string& group) {
    if (!sandboxActive_ || ids.empty()) return 0;
    std::vector<uint64_t> changed;
    std::vector<std::string> before;
    std::vector<std::string> after;
    for (uint64_t pid : ids) {
        const int idx = findBodyIndexByPersistentId(pid);
        if (idx < 0) continue;
        SandboxBody& body = sandboxBodies_[static_cast<size_t>(idx)];
        if (body.group == group) continue;
        changed.push_back(pid);
        before.push_back(body.group);
        after.push_back(group);
        body.group = group;
    }
    if (changed.empty()) {
        std::printf("[group] '%s' unchanged for %zu bodies\n", group.c_str(), ids.size());
        return 0;
    }
    if (!replayingCommand_) {
        EditorCommand cmd;
        cmd.kind = EditorCommand::Kind::Group;
        cmd.persistentId = changed.front();
        cmd.batchIds = changed;
        cmd.groupBefore = std::move(before);
        cmd.groupAfter = std::move(after);
        pushEditCommand(cmd);
    }
    std::printf("[group] '%s' applied to %zu bodies (one undo step)\n", group.c_str(),
        changed.size());
    return static_cast<int>(changed.size());
}

bool MeshletRenderer::sandboxMakePrefab(uint32_t bodyIndex) {
    if (!sandboxActive_ || bodyIndex >= sandboxBodies_.size()) return false;
    SandboxBody& body = sandboxBodies_[bodyIndex];
    body.prefabSourceId = body.persistentId;
    const AssetRecord* rec = assets_.findAsset(body.assetId);
    std::printf("[prefab] body %u (%s) is prefab root id=%llu\n", bodyIndex,
        rec != nullptr ? rec->name.c_str() : "?",
        static_cast<unsigned long long>(body.persistentId));
    return true;
}

uint64_t MeshletRenderer::sandboxPrefabSourceId(uint32_t bodyIndex) const {
    if (bodyIndex >= sandboxBodies_.size()) return 0;
    return sandboxBodies_[bodyIndex].prefabSourceId;
}

int MeshletRenderer::sandboxPrefabCopyCount(uint64_t rootId) const {
    if (rootId == 0) return 0;
    int count = 0;
    for (const SandboxBody& body : sandboxBodies_) {
        if (body.prefabSourceId == rootId && body.persistentId != rootId) ++count;
    }
    return count;
}

int MeshletRenderer::sandboxPlacePrefabCopy(uint32_t bodyIndex) {
    if (!sandboxActive_ || bodyIndex >= sandboxBodies_.size()) return -1;
    const uint64_t rootId = sandboxBodies_[bodyIndex].prefabSourceId;
    if (rootId == 0) {
        std::printf("[prefab] body %u is not a prefab root or copy\n", bodyIndex);
        return -1;
    }
    int rootIdx = findBodyIndexByPersistentId(rootId);
    if (rootIdx < 0) rootIdx = static_cast<int>(bodyIndex);
    const int ni = sandboxDuplicateBody(static_cast<uint32_t>(rootIdx));
    if (ni < 0) return -1;
    sandboxBodies_[static_cast<size_t>(ni)].prefabSourceId = rootId;
    std::printf("[prefab] placed copy id=%llu of root id=%llu (copies=%d)\n",
        static_cast<unsigned long long>(sandboxBodies_[static_cast<size_t>(ni)].persistentId),
        static_cast<unsigned long long>(rootId), sandboxPrefabCopyCount(rootId));
    return ni;
}

bool MeshletRenderer::sandboxReplaceBodyAsset(uint32_t bodyIndex, AssetID assetId) {
    if (!sandboxActive_ || bodyIndex >= sandboxBodies_.size()) return false;
    const AssetRecord* rec = assets_.findAsset(assetId);
    if (rec == nullptr) {
        std::printf("[editor] replace failed: unknown asset %u\n", assetId);
        return false;
    }
    const MeshAsset* mesh = assets_.findMesh(rec->mesh);
    if (mesh == nullptr || mesh->indices.empty()) {
        std::printf("[editor] replace failed: asset %s has no mesh\n", rec->name.c_str());
        return false;
    }
    SandboxBody& body = sandboxBodies_[bodyIndex];
    body.assetId = rec->id;
    body.mesh = rec->mesh;
    body.blasKey = mesh->blasKey;
    const glm::vec3 ext = mesh->boundsMax - mesh->boundsMin;
    body.halfExtents = glm::max(ext * 0.5f, glm::vec3(0.05f));
    if (physicsActive_ && body.anchored) {
        if (body.staticIndex >= 0) {
            physics_.removeStaticBodyByIndex(body.staticIndex);
            body.staticIndex = -1;
        }
        std::string err;
        physics_.registerStaticShape(mesh->handle, mesh->vertices.data(),
            static_cast<uint32_t>(mesh->vertices.size()), mesh->indices.data(),
            static_cast<uint32_t>(mesh->indices.size()));
        body.staticIndex = physics_.addStaticBody(mesh->handle, body.current, rec->meta.friction,
            rec->meta.restitution, err);
        if (body.staticIndex < 0) {
            std::fprintf(stderr, "[editor] replace static body failed: %s\n", err.c_str());
        }
    }
    if (!refreshSandboxRenderGeometry()) rebuildSandboxRenderGeometry();
    updateSandboxInstancesAndTlas();
    std::printf("[editor] replaced body %u with %s\n", bodyIndex, rec->name.c_str());
    return true;
}

bool MeshletRenderer::sandboxSetBodyMaterialOverride(uint32_t bodyIndex, int materialId) {
    if (!sandboxActive_ || bodyIndex >= sandboxBodies_.size()) return false;
    SandboxBody& body = sandboxBodies_[bodyIndex];
    recordBodyProperty(body, EditorCommand::Property::MaterialOverride,
        std::to_string(body.materialOverrideId), std::to_string(materialId));
    body.materialOverrideId = materialId;
    if (!refreshSandboxRenderGeometry()) rebuildSandboxRenderGeometry();
    updateSandboxInstancesAndTlas();
    std::printf("[editor] material override body %u -> %d\n", bodyIndex, materialId);
    return true;
}

int MeshletRenderer::sandboxBodyMaterialOverride(uint32_t bodyIndex) const {
    if (bodyIndex >= sandboxBodies_.size()) return -1;
    return sandboxBodies_[bodyIndex].materialOverrideId;
}

static bool fracturePointInsideMesh(const MeshAsset& mesh, const glm::vec3& p);

namespace {
struct FractureLayout {
    BreakMaterial material = BreakMaterial::Generic;
    const BreakProfile* profile = nullptr;
    uint32_t chunkMat = 4u;
    glm::ivec3 grid{1, 1, 1};
    glm::vec3 cellSize{0.1f};
    float shrinkBase = 0.90f;
    float totalMass = 1.0f;
    float perChunkMass = 1.0f;
};

// Shared by the E13 fracture editor preview/recook and the real break path so
// a recooked wall breaks with exactly the chunks the editor showed.
FractureLayout computeFractureLayout(const std::string& assetName, const std::string& supportTag,
                                     float metaMass, const MeshAsset& mesh, int materialOverride,
                                     float density) {
    FractureLayout lay;
    const BreakMaterial mat = materialOverride >= 0
        ? static_cast<BreakMaterial>(materialOverride)
        : classifyBreakMaterial(assetName, supportTag);
    lay.material = mat;
    lay.profile = &breakProfileFor(mat);
    const BreakProfile& profile = *lay.profile;
    const uint32_t meshMat = mesh.materialIndex;
    uint32_t chunkMat = 4u;
    if (meshMat >= 4u && meshMat <= 7u) {
        chunkMat = meshMat;
    } else {
        switch (profile.material) {
            case BreakMaterial::TimberBeam:
            case BreakMaterial::PlankDoor:
            case BreakMaterial::Thatch: chunkMat = 5u; break;
            case BreakMaterial::SlateTile: chunkMat = 6u; break;
            case BreakMaterial::CobblePaving: chunkMat = 7u; break;
            default: chunkMat = 4u; break;
        }
    }
    lay.chunkMat = chunkMat;
    const glm::vec3 ext = glm::max(mesh.boundsMax - mesh.boundsMin, glm::vec3(0.01f));
    glm::vec3 cell;
    float shrinkBase = 0.90f;
    switch (chunkMat) {
        case 5u: cell = {0.55f, 0.14f, 0.14f}; shrinkBase = 0.86f; break;
        case 6u: cell = {0.50f, 0.30f, 0.50f}; shrinkBase = 0.92f; break;
        case 7u: cell = {0.45f, 0.12f, 0.45f}; shrinkBase = 0.90f; break;
        default: cell = {0.44f, 0.28f, 0.36f}; shrinkBase = 0.91f; break;
    }
    if (chunkMat == 4u && ext.z <= cell.z * 1.25f && ext.x >= ext.z) cell.z = ext.z;
    cell /= std::clamp(density, 0.25f, 4.0f);
    glm::vec3 counts = glm::max(glm::floor(ext / cell), glm::vec3(1.0f));
    while (counts.x * counts.y * counts.z > 64.0f) {
        cell *= 1.08f;
        counts = glm::max(glm::floor(ext / cell), glm::vec3(1.0f));
    }
    lay.grid = glm::ivec3(static_cast<int>(counts.x), static_cast<int>(counts.y),
        static_cast<int>(counts.z));
    lay.cellSize = ext / glm::vec3(lay.grid);
    lay.shrinkBase = shrinkBase;
    lay.totalMass = std::max(metaMass, 1.0f) * profile.massScale;
    const float cellVol = lay.cellSize.x * lay.cellSize.y * lay.cellSize.z;
    const float extVol = std::max(ext.x * ext.y * ext.z, 1e-4f);
    lay.perChunkMass = std::clamp(lay.totalMass * (cellVol / extVol) * 3.2f, 0.15f, 45.0f);
    return lay;
}

std::string encodeFractureState(int mat, float dens, uint32_t seed, uint64_t lockBits,
                                const std::vector<uint8_t>& strong,
                                const std::vector<uint8_t>& dense) {
    char buf[128];
    std::snprintf(buf, sizeof(buf), "%d;%.4f;%u;%llx;", mat, static_cast<double>(dens), seed,
        static_cast<unsigned long long>(lockBits));
    std::string s(buf);
    for (uint8_t b : strong) s.push_back(b != 0 ? '1' : '0');
    s.push_back(';');
    for (uint8_t b : dense) s.push_back(b != 0 ? '1' : '0');
    return s;
}
} // namespace

bool MeshletRenderer::sandboxBodyFractureSettings(uint32_t bodyIndex,
                                                  SandboxFractureSettings& out) const {
    if (!sandboxActive_ || bodyIndex >= sandboxBodies_.size()) return false;
    const SandboxBody& body = sandboxBodies_[bodyIndex];
    out.materialOverride = body.fractureMaterial;
    out.density = body.fractureDensity;
    out.seed = body.fractureSeed;
    out.lockBits = body.fractureLockBits;
    out.strong = body.fractureStrong;
    out.dense = body.fractureDense;
    return true;
}

MeshletRenderer::SandboxFracturePreview MeshletRenderer::sandboxPreviewFracture(
    uint32_t bodyIndex) const {
    SandboxFractureSettings stored;
    if (!sandboxBodyFractureSettings(bodyIndex, stored)) return {};
    return sandboxPreviewFractureSettings(bodyIndex, stored.materialOverride, stored.density);
}

MeshletRenderer::SandboxFracturePreview MeshletRenderer::sandboxPreviewFractureSettings(
    uint32_t bodyIndex, int materialOverride, float density) const {
    SandboxFracturePreview pv;
    if (!sandboxActive_ || bodyIndex >= sandboxBodies_.size()) return pv;
    const SandboxBody& body = sandboxBodies_[bodyIndex];
    const AssetRecord* rec = assets_.findAsset(body.assetId);
    if (rec == nullptr) return pv;
    const MeshAsset* mesh = assets_.findMesh(rec->mesh);
    if (mesh == nullptr) return pv;
    const FractureLayout lay = computeFractureLayout(rec->name, rec->meta.supportTag,
        rec->meta.mass, *mesh, materialOverride, density);
    int inside = 0;
    int pieces = 0;
    int locked = 0;
    int strong = 0;
    int dense = 0;
    const int cells = std::min(lay.grid.x * lay.grid.y * lay.grid.z, 64);
    for (int iz = 0; iz < lay.grid.z; ++iz) {
        for (int iy = 0; iy < lay.grid.y; ++iy) {
            for (int ix = 0; ix < lay.grid.x; ++ix) {
                const glm::vec3 localCenter = mesh->boundsMin + glm::vec3(
                    (static_cast<float>(ix) + 0.5f) * lay.cellSize.x,
                    (static_cast<float>(iy) + 0.5f) * lay.cellSize.y,
                    (static_cast<float>(iz) + 0.5f) * lay.cellSize.z);
                if (!fracturePointInsideMesh(*mesh, localCenter)) continue;
                ++inside;
                const int cellIdx = (iz * lay.grid.y + iy) * lay.grid.x + ix;
                const bool cellLocked = cellIdx < cells &&
                    ((body.fractureLockBits >> cellIdx) & 1ull) != 0;
                const bool cellStrong = cellIdx < cells &&
                    static_cast<size_t>(cellIdx) < body.fractureStrong.size() &&
                    body.fractureStrong[static_cast<size_t>(cellIdx)] != 0;
                const bool cellDense = cellIdx < cells &&
                    static_cast<size_t>(cellIdx) < body.fractureDense.size() &&
                    body.fractureDense[static_cast<size_t>(cellIdx)] != 0;
                if (cellLocked) {
                    ++locked;
                    ++pieces;
                } else {
                    if (cellStrong) ++strong;
                    if (cellDense) {
                        ++dense;
                        pieces += 2;
                    } else {
                        ++pieces;
                    }
                }
            }
        }
    }
    pv.valid = true;
    pv.material = static_cast<int>(lay.material);
    pv.profileName = lay.profile->name;
    pv.gridX = lay.grid.x;
    pv.gridY = lay.grid.y;
    pv.gridZ = lay.grid.z;
    pv.inside = inside;
    pv.maxChunks = lay.grid.x * lay.grid.y * lay.grid.z;
    pv.pieces = pieces;
    pv.locked = locked;
    pv.strong = strong;
    pv.dense = dense;
    pv.chunkMass = lay.perChunkMass;
    return pv;
}

bool MeshletRenderer::sandboxSetBodyFractureSettings(uint32_t bodyIndex,
                                                     const SandboxFractureSettings& settings) {
    if (!sandboxActive_ || bodyIndex >= sandboxBodies_.size()) return false;
    SandboxBody& body = sandboxBodies_[bodyIndex];
    const std::string before = encodeFractureState(body.fractureMaterial, body.fractureDensity,
        body.fractureSeed, body.fractureLockBits, body.fractureStrong, body.fractureDense);
    const int mat = std::clamp(settings.materialOverride, -1, 10);
    const float dens = std::clamp(settings.density, 0.25f, 4.0f);
    body.fractureMaterial = mat;
    body.fractureDensity = dens;
    body.fractureSeed = settings.seed;
    body.fractureLockBits = settings.lockBits;
    body.fractureStrong = settings.strong;
    body.fractureDense = settings.dense;
    const SandboxFracturePreview pv = sandboxPreviewFracture(bodyIndex);
    if (pv.valid) {
        const int cells = std::min(pv.maxChunks, 64);
        body.fractureLockBits &= cells >= 64 ? ~0ull : ((1ull << cells) - 1ull);
        if (body.fractureStrong.size() > static_cast<size_t>(cells)) {
            body.fractureStrong.resize(static_cast<size_t>(cells));
        }
        if (body.fractureDense.size() > static_cast<size_t>(cells)) {
            body.fractureDense.resize(static_cast<size_t>(cells));
        }
    }
    recordBodyProperty(body, EditorCommand::Property::Fracture, before,
        encodeFractureState(body.fractureMaterial, body.fractureDensity, body.fractureSeed,
            body.fractureLockBits, body.fractureStrong, body.fractureDense));
    const AssetRecord* rec = assets_.findAsset(body.assetId);
    std::printf("[fracture-editor] recook body %u (%s) profile=%s density=%.2f seed=%u "
                "grid=%dx%dx%d pieces=%d inside=%d locked=%d strong=%d dense=%d mass=%.2f kg "
                "(recooked in place)\n",
        bodyIndex, rec != nullptr ? rec->name.c_str() : "?", pv.profileName,
        static_cast<double>(dens), settings.seed, pv.gridX, pv.gridY, pv.gridZ,
        pv.pieces, pv.inside, pv.locked, pv.strong, pv.dense, static_cast<double>(pv.chunkMass));
    return pv.valid;
}

bool MeshletRenderer::sandboxSetFractureCell(uint32_t bodyIndex, int cellIndex, int mode) {
    if (!sandboxActive_ || bodyIndex >= sandboxBodies_.size()) return false;
    SandboxBody& body = sandboxBodies_[bodyIndex];
    const SandboxFracturePreview pv = sandboxPreviewFracture(bodyIndex);
    const int cells = std::min(pv.maxChunks, 64);
    if (!pv.valid || cellIndex < 0 || cellIndex >= cells) return false;
    const std::string before = encodeFractureState(body.fractureMaterial, body.fractureDensity,
        body.fractureSeed, body.fractureLockBits, body.fractureStrong, body.fractureDense);
    if (body.fractureStrong.size() < static_cast<size_t>(cells)) {
        body.fractureStrong.resize(static_cast<size_t>(cells), 0u);
    }
    if (body.fractureDense.size() < static_cast<size_t>(cells)) {
        body.fractureDense.resize(static_cast<size_t>(cells), 0u);
    }
    const uint64_t bit = 1ull << cellIndex;
    const size_t ci = static_cast<size_t>(cellIndex);
    if (mode == 2) {
        body.fractureLockBits |= bit;
        body.fractureStrong[ci] = 0u;
        body.fractureDense[ci] = 0u;
    } else if (mode == 1) {
        body.fractureLockBits &= ~bit;
        body.fractureStrong[ci] = 1u;
    } else if (mode == 3) {
        body.fractureLockBits &= ~bit;
        body.fractureDense[ci] = 1u;
    } else {
        body.fractureLockBits &= ~bit;
        body.fractureStrong[ci] = 0u;
        body.fractureDense[ci] = 0u;
    }
    recordBodyProperty(body, EditorCommand::Property::Fracture, before,
        encodeFractureState(body.fractureMaterial, body.fractureDensity, body.fractureSeed,
            body.fractureLockBits, body.fractureStrong, body.fractureDense));
    int locked = 0;
    int strong = 0;
    int dense = 0;
    for (int i = 0; i < cells; ++i) {
        if ((body.fractureLockBits >> i) & 1ull) ++locked;
        if (static_cast<size_t>(i) < body.fractureStrong.size() &&
            body.fractureStrong[static_cast<size_t>(i)] != 0) ++strong;
        if (static_cast<size_t>(i) < body.fractureDense.size() &&
            body.fractureDense[static_cast<size_t>(i)] != 0) ++dense;
    }
    const char* modeName = mode == 2 ? "locked" : (mode == 1 ? "strong" : (mode == 3 ? "dense" : "normal"));
    std::printf("[fracture-editor] paint body %u cell %d -> %s (locked=%d strong=%d dense=%d)\n",
        bodyIndex, cellIndex, modeName, locked, strong, dense);
    return true;
}

bool MeshletRenderer::sandboxClearFracturePaint(uint32_t bodyIndex) {
    if (!sandboxActive_ || bodyIndex >= sandboxBodies_.size()) return false;
    SandboxBody& body = sandboxBodies_[bodyIndex];
    const std::string before = encodeFractureState(body.fractureMaterial, body.fractureDensity,
        body.fractureSeed, body.fractureLockBits, body.fractureStrong, body.fractureDense);
    body.fractureLockBits = 0;
    body.fractureStrong.clear();
    body.fractureDense.clear();
    recordBodyProperty(body, EditorCommand::Property::Fracture, before,
        encodeFractureState(body.fractureMaterial, body.fractureDensity, body.fractureSeed,
            body.fractureLockBits, body.fractureStrong, body.fractureDense));
    std::printf("[fracture-editor] paint cleared body %u (locked=0 strong=0 dense=0)\n", bodyIndex);
    return true;
}

int MeshletRenderer::sandboxFractureGhostCount() const {
    int count = 0;
    for (const SandboxBody& b : sandboxBodies_) {
        if (b.fracturePreviewGhost) ++count;
    }
    return count;
}

int MeshletRenderer::sandboxClearFractureBoxesPreview() {
    if (!sandboxActive_) return 0;
    bool changed = false;
    for (SandboxBody& b : sandboxBodies_) {
        if (b.hiddenByFracturePreview) {
            b.hiddenByFracturePreview = false;
            changed = true;
        }
    }
    const size_t before = sandboxBodies_.size();
    sandboxBodies_.erase(std::remove_if(sandboxBodies_.begin(), sandboxBodies_.end(),
        [](const SandboxBody& b) { return b.fracturePreviewGhost; }), sandboxBodies_.end());
    const int removed = static_cast<int>(before - sandboxBodies_.size());
    fracturePreviewSourcePid_ = 0;
    if (removed > 0 || changed) {
        rebuildSandboxRenderGeometry();
        updateSandboxInstancesAndTlas();
    }
    std::printf("[fracture-editor] boxes off: %d preview chunks cleared\n", removed);
    return removed;
}

int MeshletRenderer::sandboxSetFractureBoxesPreview(uint32_t bodyIndex, bool on,
                                                 int materialOverride, float density) {
    if (!sandboxActive_) return 0;
    if (!on) return sandboxClearFractureBoxesPreview();
    if (bodyIndex >= sandboxBodies_.size() || sandboxBodies_[bodyIndex].fracturePreviewGhost) {
        return 0;
    }
    if (sandboxFractureGhostCount() > 0 || fracturePreviewSourcePid_ != 0) {
        sandboxClearFractureBoxesPreview();
    }
    if (bodyIndex >= sandboxBodies_.size()) return 0;
    const SandboxBody& src = sandboxBodies_[bodyIndex];
    const uint64_t sourcePid = src.persistentId;
    const int fractureMaterial = materialOverride == -999 ? src.fractureMaterial : materialOverride;
    const float fractureDensity = density > 0.0f ? density : src.fractureDensity;
    const AssetID sourceAsset = src.assetId;
    const glm::mat4 parentXf = src.current;
    const uint64_t lockBits = src.fractureLockBits;
    const std::vector<uint8_t> denseCells = src.fractureDense;
    const AssetRecord* rec = assets_.findAsset(sourceAsset);
    const MeshAsset* mesh = rec != nullptr ? assets_.findMesh(rec->mesh) : nullptr;
    if (rec == nullptr || mesh == nullptr) return 0;
    const FractureLayout lay = computeFractureLayout(rec->name, rec->meta.supportTag,
        rec->meta.mass, *mesh, fractureMaterial, fractureDensity);
    const AssetID chunkAid = fractureChunkAssetByMat_[lay.chunkMat];
    const AssetRecord* chunkRec = assets_.findAsset(chunkAid);
    const MeshAsset* chunkMesh = chunkRec != nullptr ? assets_.findMesh(chunkRec->mesh) : nullptr;
    if (chunkRec == nullptr || chunkMesh == nullptr) return 0;
    const glm::vec3 meshSize = glm::max(chunkMesh->boundsMax - chunkMesh->boundsMin,
        glm::vec3(0.001f));
    const glm::ivec3 n = lay.grid;
    const glm::vec3 csize = lay.cellSize;
    sandboxBodies_[bodyIndex].hiddenByFracturePreview = true;
    fracturePreviewSourcePid_ = sourcePid;
    int count = 0;
    for (int iz = 0; iz < n.z; ++iz) {
        for (int iy = 0; iy < n.y; ++iy) {
            for (int ix = 0; ix < n.x; ++ix) {
                const glm::vec3 localCenter = mesh->boundsMin + glm::vec3(
                    (static_cast<float>(ix) + 0.5f) * csize.x,
                    (static_cast<float>(iy) + 0.5f) * csize.y,
                    (static_cast<float>(iz) + 0.5f) * csize.z);
                if (!fracturePointInsideMesh(*mesh, localCenter)) continue;
                const int cellIdx = (iz * n.y + iy) * n.x + ix;
                const bool cellLocked = cellIdx < 64 && ((lockBits >> cellIdx) & 1ull) != 0;
                const bool cellDense = static_cast<size_t>(cellIdx) < denseCells.size() &&
                    denseCells[static_cast<size_t>(cellIdx)] != 0 && !cellLocked;
                int splitAxis = 0;
                if (csize.y >= csize.x && csize.y >= csize.z) splitAxis = 1;
                else if (csize.z >= csize.x && csize.z >= csize.y) splitAxis = 2;
                const int subCount = cellDense ? 2 : 1;
                for (int sub = 0; sub < subCount; ++sub) {
                    if (sandboxBodies_.size() >= kMaxSandboxBodies) break;
                    glm::vec3 subCenter = localCenter;
                    glm::vec3 subSize = csize;
                    if (cellDense) {
                        subSize[splitAxis] = csize[splitAxis] * 0.5f;
                        subCenter[splitAxis] = localCenter[splitAxis] +
                            (sub == 0 ? -0.25f : 0.25f) * csize[splitAxis];
                    }
                    const glm::vec3 csz = subSize * (cellLocked ? 1.0f : 0.94f);
                    const glm::mat4 model = parentXf *
                        glm::translate(glm::mat4(1.0f), subCenter) *
                        glm::scale(glm::mat4(1.0f), csz / meshSize);
                    SandboxBody ghost;
                    ghost.persistentId = nextPersistentId_++;
                    ghost.assetId = chunkRec->id;
                    ghost.mesh = chunkRec->mesh;
                    ghost.blasKey = chunkMesh->blasKey;
                    ghost.materialIndex = lay.chunkMat;
                    ghost.health = -1;
                    ghost.current = model;
                    ghost.previous = model;
                    ghost.halfExtents = meshSize * 0.5f;
                    ghost.awake = false;
                    ghost.sleeping = true;
                    ghost.anchored = cellLocked;
                    ghost.fracturePreviewGhost = true;
                    sandboxBodies_.push_back(ghost);
                    ++count;
                }
            }
        }
    }
    rebuildSandboxRenderGeometry();
    updateSandboxInstancesAndTlas();
    std::printf("[fracture-editor] boxes on body %u: %d preview chunks (grid %dx%dx%d, source hidden)\n",
        bodyIndex, count, n.x, n.y, n.z);
    return count;
}

int MeshletRenderer::sandboxPlaceWaterPlane(const glm::vec3& center) {
    if (!sandboxActive_) return -1;
    const AssetRecord* rec = assets_.findAsset(3103u);
    if (rec == nullptr) return -1;
    const MeshAsset* mesh = assets_.findMesh(rec->mesh);
    if (mesh == nullptr) return -1;
    SandboxBody body = makeSandboxBody(*rec, *mesh,
        glm::translate(glm::mat4(1.0f), center), true, true);
    body.persistentId = nextPersistentId_++;
    sandboxBodies_.push_back(body);
    if (!refreshSandboxRenderGeometry()) rebuildSandboxRenderGeometry();
    updateSandboxInstancesAndTlas();
    const int idx = findBodyIndexByPersistentId(body.persistentId);
    if (idx >= 0) {
        if (!replayingCommand_) {
            EditorCommand cmd;
            cmd.kind = EditorCommand::Kind::Place;
            cmd.persistentId = body.persistentId;
            cmd.snapshot = captureBodySnapshot(sandboxBodies_[static_cast<size_t>(idx)]);
            pushEditCommand(cmd);
        }
        std::printf("[water] placed plane id=%llu at (%.2f %.2f %.2f)\n",
            static_cast<unsigned long long>(body.persistentId), static_cast<double>(center.x),
            static_cast<double>(center.y), static_cast<double>(center.z));
    }
    return idx;
}

int MeshletRenderer::sandboxWaterPlaneCount() const {
    int count = 0;
    for (const SandboxBody& body : sandboxBodies_) {
        if (body.assetId == 3103u) ++count;
    }
    return count;
}

int MeshletRenderer::sandboxSetWaterPlaneLevel(float level) {
    int planes = 0;
    bool moved = false;
    const float y = level - 0.02f;
    for (SandboxBody& body : sandboxBodies_) {
        if (body.assetId != 3103u) continue;
        ++planes;
        if (std::fabs(body.current[3][1] - y) < 1e-4f) continue;
        body.current[3][1] = y;
        body.previous[3][1] = y;
        moved = true;
        if (physicsActive_ && body.staticIndex >= 0) {
            physics_.setStaticBodyTransform(body.staticIndex, body.current);
        }
    }
    if (moved) updateSandboxInstancesAndTlas();
    return planes;
}

// ---- E21 manual decals --------------------------------------------------------

int MeshletRenderer::sandboxDecalTileCount() const {
    int count = 0;
    for (const SandboxBody& body : sandboxBodies_) {
        if (body.decalOwnerPid != 0) ++count;
    }
    return count;
}

uint64_t MeshletRenderer::sandboxBodyDecalOwner(uint32_t bodyIndex) const {
    if (bodyIndex >= sandboxBodies_.size()) return 0;
    return sandboxBodies_[bodyIndex].decalOwnerPid;
}

uint64_t MeshletRenderer::sandboxBodyDecalPlacement(uint32_t bodyIndex) const {
    if (bodyIndex >= sandboxBodies_.size()) return 0;
    return sandboxBodies_[bodyIndex].decalPlacementId;
}

glm::vec3 MeshletRenderer::sandboxBodyDecalStartPos(uint32_t bodyIndex) const {
    if (bodyIndex >= sandboxBodies_.size()) return glm::vec3(0.0f);
    return sandboxBodies_[bodyIndex].decalStartPos;
}

int MeshletRenderer::sandboxDecalPlacementCount() const {
    std::vector<uint64_t> ids;
    ids.reserve(32);
    for (const SandboxBody& body : sandboxBodies_) {
        if (body.decalOwnerPid == 0 || body.decalPlacementId == 0) continue;
        if (std::find(ids.begin(), ids.end(), body.decalPlacementId) == ids.end()) {
            ids.push_back(body.decalPlacementId);
        }
    }
    return static_cast<int>(ids.size());
}

int MeshletRenderer::sandboxClearDecals() {
    if (!sandboxActive_) return 0;
    int removed = 0;
    for (size_t i = sandboxBodies_.size(); i-- > 0;) {
        if (sandboxBodies_[i].decalOwnerPid != 0) {
            removeSandboxBodyAt(i);
            ++removed;
        }
    }
    if (removed > 0) {
        rebuildSandboxRenderGeometry();
        updateSandboxInstancesAndTlas();
    }
    std::printf("[decal] cleared %d tile(s)\n", removed);
    return removed;
}

void MeshletRenderer::syncDecalBodies() {
    for (size_t i = 0; i < sandboxBodies_.size(); ++i) {
        SandboxBody& d = sandboxBodies_[i];
        if (d.decalOwnerPid == 0 || d.decalOwnerPid == decal::kWorldOwner) continue;
        const int ownerIdx = findBodyIndexByPersistentId(d.decalOwnerPid);
        if (ownerIdx < 0 || static_cast<size_t>(ownerIdx) == i) continue;
        const glm::mat4 world =
            sandboxBodies_[static_cast<size_t>(ownerIdx)].current * d.decalLocal;
        if (world != d.current) d.current = world;
    }
}

void MeshletRenderer::reattachDecalsAfterBreak(uint64_t ownerPid, size_t firstNewBody) {
    if (firstNewBody >= sandboxBodies_.size()) return;
    int movedTiles = 0;
    std::vector<uint64_t> owners;
    for (size_t i = 0; i < sandboxBodies_.size(); ++i) {
        SandboxBody& tile = sandboxBodies_[i];
        if (tile.decalOwnerPid != ownerPid) continue;
        const glm::mat4 world = tile.current;
        // Use the tile patch quadrant centre (the body origin is the decal
        // centre shared by all four tiles) so tiles split onto the chunk under
        // them instead of all following one chunk.
        glm::vec3 center(world[3]);
        const MeshAsset* tileMesh = assets_.findMesh(tile.mesh);
        if (tileMesh != nullptr) {
            const glm::vec3 localCenter = (tileMesh->boundsMin + tileMesh->boundsMax) * 0.5f;
            center = glm::vec3(world * glm::vec4(localCenter, 1.0f));
        }
        int best = -1;
        float bestDist = std::numeric_limits<float>::max();
        for (size_t c = firstNewBody; c < sandboxBodies_.size(); ++c) {
            const SandboxBody& chunk = sandboxBodies_[c];
            if (chunk.decalOwnerPid != 0 || chunk.assetId == kInvalidAssetId) continue;
            const glm::vec3 diff = glm::vec3(chunk.current[3]) - center;
            const float d2 = glm::dot(diff, diff);
            if (d2 < bestDist) {
                bestDist = d2;
                best = static_cast<int>(c);
            }
        }
        if (best < 0) continue;
        const SandboxBody& chunk = sandboxBodies_[static_cast<size_t>(best)];
        tile.decalOwnerPid = chunk.persistentId;
        tile.decalLocal = glm::inverse(chunk.current) * world;
        tile.current = chunk.current * tile.decalLocal;
        tile.previous = tile.current;
        if (std::find(owners.begin(), owners.end(), chunk.persistentId) == owners.end()) {
            owners.push_back(chunk.persistentId);
        }
        ++movedTiles;
    }
    if (movedTiles > 0) {
        std::printf("[decal] split %d tile(s) from owner %llu onto %zu chunk owner(s)\n",
            movedTiles, static_cast<unsigned long long>(ownerPid), owners.size());
    }
}

int MeshletRenderer::sandboxPlaceDecal(const glm::vec3& origin, const glm::vec3& dir,
                                       float maxDist, int type, float size, float yawDeg,
                                       float wrap) {
    if (!sandboxActive_ || !physicsActive_) return 0;
    type = std::clamp(type, 0, decal::kTypeCount - 1);
    size = std::clamp(size, 0.3f, 4.0f);
    wrap = std::clamp(wrap, 0.0f, 1.0f);
    glm::vec3 ray = dir;
    const float rayLen = glm::length(ray);
    if (rayLen < 1e-5f) return 0;
    ray /= rayLen;
    glm::vec3 hitPos(0.0f);
    glm::vec3 hitNormal(0.0f);
    uint32_t bodyId = 0;
    bool dynamic = false;
    if (!physics_.castRay(origin, ray, maxDist, hitPos, hitNormal, bodyId, dynamic)) {
        std::printf("[decal] place blocked: no surface under the crosshair\n");
        return 0;
    }
    int ownerIndex = -1;
    bool ownerDynamic = false;
    const int ownerPhys = physics_.raycastHitOwner(bodyId, ownerDynamic);
    if (ownerPhys >= 0) {
        for (size_t bi = 0; bi < sandboxBodies_.size(); ++bi) {
            const SandboxBody& b = sandboxBodies_[bi];
            if (ownerDynamic ? (b.physicsIndex == ownerPhys) : (b.staticIndex == ownerPhys)) {
                ownerIndex = static_cast<int>(bi);
                break;
            }
        }
    }
    if (ownerIndex >= 0 && sandboxBodies_[static_cast<size_t>(ownerIndex)].decalOwnerPid != 0) {
        std::printf("[decal] place blocked: surface is itself a decal\n");
        return 0;
    }
    const uint64_t ownerPid = ownerIndex >= 0
        ? sandboxBodies_[static_cast<size_t>(ownerIndex)].persistentId : decal::kWorldOwner;
    const glm::mat4 ownerWorld = ownerIndex >= 0
        ? sandboxBodies_[static_cast<size_t>(ownerIndex)].current : glm::mat4(1.0f);
    if (glm::length(hitNormal) < 1e-5f) hitNormal = -ray;
    hitNormal = glm::normalize(hitNormal);
    if (glm::dot(hitNormal, ray) > 0.0f) hitNormal = -hitNormal;
    // Budget: the oldest small ones fade first, then the oldest overall.
    while (sandboxDecalTileCount() + decal::kTiles > decal::kMaxTiles) {
        std::vector<decal::EvictionCandidate> groups;
        for (const SandboxBody& b : sandboxBodies_) {
            if (b.decalOwnerPid == 0 || b.decalPlacementId == 0) continue;
            bool seen = false;
            for (const decal::EvictionCandidate& g : groups) {
                if (g.placementId == b.decalPlacementId) {
                    seen = true;
                    break;
                }
            }
            if (!seen) groups.push_back({b.decalPlacementId, b.decalSize, b.persistentId});
        }
        const int pick = decal::pickEviction(groups, 0.9f);
        if (pick < 0) break;
        const uint64_t victim = groups[static_cast<size_t>(pick)].placementId;
        const float victimSize = groups[static_cast<size_t>(pick)].size;
        int removed = 0;
        for (size_t i = sandboxBodies_.size(); i-- > 0;) {
            if (sandboxBodies_[i].decalOwnerPid != 0 &&
                sandboxBodies_[i].decalPlacementId == victim) {
                removeSandboxBodyAt(i);
                ++removed;
            }
        }
        std::printf("[decal] evicted placement=%llu size=%.2f (%d tile(s), budget %d)\n",
            static_cast<unsigned long long>(victim), static_cast<double>(victimSize), removed,
            decal::kMaxTiles);
    }
    const int wrapVar = decal::wrapVariant(wrap);
    const glm::mat4 local = decal::localFrame(ownerWorld, hitPos, hitNormal, yawDeg, size);
    const uint64_t placementId = nextPersistentId_++;
    const glm::mat4 world = ownerWorld * local;
    int placed = 0;
    for (int tile = 0; tile < decal::kTiles; ++tile) {
        if (sandboxBodies_.size() >= kMaxSandboxBodies) break;
        SandboxBody b;
        b.persistentId = nextPersistentId_++;
        b.assetId = decalTileAsset_[type][wrapVar][tile];
        b.mesh = decalTileMesh_[type][wrapVar][tile];
        const MeshAsset* tm = assets_.findMesh(b.mesh);
        b.blasKey = tm != nullptr ? tm->blasKey : 0u;
        b.materialOverrideId = -1;
        b.materialIndex = static_cast<uint32_t>(decal::kFirstMaterial + type);
        b.health = -1;
        b.current = world;
        b.previous = world;
        b.halfExtents = glm::vec3(0.25f * size);
        b.anchored = true;
        b.awake = false;
        b.sleeping = true;
        b.physicsIndex = -1;
        b.staticIndex = -1;
        b.decalOwnerPid = ownerPid;
        b.decalLocal = local;
        b.decalPlacementId = placementId;
        b.decalSize = size;
        b.decalStartPos = glm::vec3(world[3]);
        sandboxBodies_.push_back(b);
        ++placed;
    }
    if (placed > 0) {
        rebuildSandboxRenderGeometry();
        updateSandboxInstancesAndTlas();
        std::printf("[decal] placed type=%s size=%.2f yaw=%.1f wrap=%.2f owner=%llu tiles=%d at (%.2f %.2f %.2f)\n",
            decal::typeName(static_cast<decal::Type>(type)), static_cast<double>(size),
            static_cast<double>(yawDeg), static_cast<double>(wrap),
            static_cast<unsigned long long>(ownerPid), placed, static_cast<double>(hitPos.x),
            static_cast<double>(hitPos.y), static_cast<double>(hitPos.z));
    }
    return placed;
}

int MeshletRenderer::sandboxPlaceFidelityProps(const glm::vec3& basePos, float yawDeg) {
    if (!sandboxActive_) return 0;
    const glm::mat4 rot = glm::rotate(glm::mat4(1.0f), glm::radians(yawDeg), glm::vec3(0.0f, 1.0f, 0.0f));
    // Grey card 1 m to the left, chrome ball at the base point, colour chart 1 m right.
    const glm::vec3 offsets[fidelity_chart::kPropCount] = {
        glm::vec3(-1.0f, 0.0f, 0.0f), glm::vec3(0.0f, 0.0f, 0.0f), glm::vec3(1.0f, 0.0f, 0.0f)};
    int placed = 0;
    for (int pi = 0; pi < fidelity_chart::kPropCount; ++pi) {
        const AssetRecord* rec = assets_.findAsset(
            fidelity_chart::kFirstAssetId + static_cast<uint32_t>(pi));
        if (rec == nullptr) continue;
        const MeshAsset* mesh = assets_.findMesh(rec->mesh);
        if (mesh == nullptr) continue;
        const glm::vec3 offset = glm::vec3(rot * glm::vec4(offsets[pi], 0.0f));
        const glm::mat4 model = glm::translate(glm::mat4(1.0f), basePos + offset) * rot;
        SandboxBody body = makeSandboxBody(*rec, *mesh, model, true, true);
        body.persistentId = nextPersistentId_++;
        body.materialOverrideId = fidelity_chart::kFirstMaterial + pi;
        body.materialIndex = static_cast<uint32_t>(fidelity_chart::kFirstMaterial + pi);
        body.health = -1;
        sandboxBodies_.push_back(body);
        ++placed;
    }
    if (placed > 0) {
        rebuildSandboxRenderGeometry();
        updateSandboxInstancesAndTlas();
        std::printf("[fidelity] placed %d reference prop(s) at (%.2f %.2f %.2f) yaw=%.1f\n",
            placed, static_cast<double>(basePos.x), static_cast<double>(basePos.y),
            static_cast<double>(basePos.z), static_cast<double>(yawDeg));
    }
    return placed;
}

int MeshletRenderer::sandboxFidelityPropCount() const {
    int count = 0;
    for (const SandboxBody& b : sandboxBodies_) {
        if (b.assetId >= fidelity_chart::kFirstAssetId &&
            b.assetId < fidelity_chart::kFirstAssetId + static_cast<uint32_t>(fidelity_chart::kPropCount)) {
            ++count;
        }
    }
    return count;
}

bool MeshletRenderer::sandboxBodyLightPose(uint32_t bodyIndex, glm::vec3& outOrigin,
                                           glm::vec3& outAxis) const {
    if (bodyIndex >= sandboxBodies_.size()) return false;
    const SandboxBody& body = sandboxBodies_[bodyIndex];
    outOrigin = glm::vec3(body.current[3]);
    const glm::vec3 dir = glm::mat3(body.current) * glm::vec3(0.0f, 0.0f, -1.0f);
    const float len = glm::length(dir);
    outAxis = len > 1e-5f ? dir / len : glm::vec3(0.0f, -1.0f, 0.0f);
    return true;
}

bool MeshletRenderer::sandboxBodyLightParams(uint32_t bodyIndex, SandboxLightParams& out) const {
    if (bodyIndex >= sandboxBodies_.size()) return false;
    const SandboxBody& body = sandboxBodies_[bodyIndex];
    const AssetRecord* rec = assets_.findAsset(body.assetId);
    std::string lower = rec != nullptr ? rec->name : std::string();
    for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    const bool editorLight = lower.rfind("editor_light", 0) == 0;
    if (!isLightAssetLower(lower) && body.lightLumens <= 0.0f && body.lightType == 0) return false;
    out.type = std::clamp(body.lightType, 0, 2);
    out.lumens = body.lightLumens;
    out.kelvin = body.lightKelvin;
    if (out.kelvin <= 100.0f && editorLight) {
        out.kelvin = (lower.find("cool") != std::string::npos) ? 7500.0f : 2200.0f;
    }
    out.radius = body.lightRadius;
    out.coneDeg = body.lightConeDeg > 0.5f ? body.lightConeDeg : 35.0f;
    out.flicker = body.lightFlicker;
    out.castShadow = body.lightCastShadow;
    out.iesProfile = std::clamp(body.lightIesProfile, 0, ies::kMaxProfiles);
    return true;
}

bool MeshletRenderer::sandboxSetBodyLightParams(uint32_t bodyIndex, const SandboxLightParams& params) {
    if (bodyIndex >= sandboxBodies_.size()) return false;
    SandboxBody& body = sandboxBodies_[bodyIndex];
    const AssetRecord* rec = assets_.findAsset(body.assetId);
    std::string lower = rec != nullptr ? rec->name : std::string();
    for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (!isLightAssetLower(lower) && body.lightLumens <= 0.0f && body.lightType == 0) return false;
    body.lightType = std::clamp(params.type, 0, 2);
    body.lightLumens = std::max(params.lumens, 0.0f);
    body.lightKelvin = std::max(params.kelvin, 0.0f);
    body.lightRadius = std::max(params.radius, 0.0f);
    body.lightConeDeg = std::clamp(params.coneDeg, 1.0f, 85.0f);
    body.lightFlicker = std::clamp(params.flicker, -1.0f, 0.9f);
    body.lightCastShadow = params.castShadow;
    body.lightIesProfile = std::clamp(params.iesProfile, 0, ies::kMaxProfiles);
    return true;
}

int MeshletRenderer::sandboxLastLightBodyIndex() const {
    for (size_t i = sandboxBodies_.size(); i-- > 0;) {
        const SandboxBody& body = sandboxBodies_[i];
        const AssetRecord* rec = assets_.findAsset(body.assetId);
        std::string lower = rec != nullptr ? rec->name : std::string();
        for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (lower.rfind("editor_light", 0) == 0) return static_cast<int>(i);
    }
    return -1;
}

bool MeshletRenderer::horseSkinAudit(int& jointsOut, int& maxJointOut, float& motionOut,
                                     bool& trackedOut) const {
    jointsOut = 0;
    maxJointOut = -1;
    motionOut = 0.0f;
    trackedOut = false;
    int modelIdx = -1;
    for (size_t i = 0; i < skinnedModels_.size(); ++i) {
        if (skinnedModels_[i].name == "horse_realistic" && skinnedModels_[i].rig) {
            modelIdx = static_cast<int>(i);
            break;
        }
    }
    if (modelIdx < 0) return false;
    const SkinnedModelEntry& sm = skinnedModels_[static_cast<size_t>(modelIdx)];
    const RiggedModel& rig = *sm.rig;
    jointsOut = static_cast<int>(rig.jointNames.size());
    bool allInRange = true;
    for (const auto& inf : rig.influences) {
        for (int k = 0; k < 4; ++k) {
            if (inf.weight[k] <= 1e-5f) continue;
            const int j = static_cast<int>(inf.joint[k]);
            maxJointOut = std::max(maxJointOut, j);
            if (j < 0 || j >= jointsOut) allInRange = false;
        }
    }
    for (const SkinnedInstance& inst : skinnedInstances_) {
        if (inst.modelIndex == modelIdx) {
            trackedOut = inst.prevBaseValid;
            motionOut = inst.lastPoseMotion;
            break;
        }
    }
    return jointsOut > 255 && maxJointOut > 255 && allInRange && trackedOut && motionOut > 1e-4f;
}

bool MeshletRenderer::mountAudit(MountAudit& out) const {
    out = MountAudit{};
    if (horseSkinnedIndex_ < 0 ||
        horseSkinnedIndex_ >= static_cast<int>(skinnedInstances_.size())) return false;
    const SkinnedInstance& h = skinnedInstances_[static_cast<size_t>(horseSkinnedIndex_)];
    if (h.bodyIndex >= sandboxBodies_.size() || h.modelIndex < 0 || h.poseVerts.empty()) {
        return false;
    }
    const SkinnedModelEntry& hsm = skinnedModels_[static_cast<size_t>(h.modelIndex)];
    const glm::mat4 hxf = sandboxBodies_[h.bodyIndex].current;
    float minY = 1e9f;
    float backY = -1e9f;
    for (const Vertex& v : h.poseVerts) {
        const glm::vec3 w = glm::vec3(hxf * glm::vec4(v.position[0], v.position[1],
            v.position[2], 1.0f));
        minY = std::min(minY, w.y);
        if (std::fabs(v.position[0]) < 0.14f && v.position[2] > -0.45f &&
            v.position[2] < 0.08f) {
            backY = std::max(backY, w.y);
        }
    }
    out.hoofMinY = minY;
    out.horseHeight = hsm.boundsMax.y - hsm.boundsMin.y;
    out.terrainY = sandboxTerrainHeightAt(horsePos_.x, horsePos_.z);
    out.hoofGap = out.hoofMinY - out.terrainY;
    out.horseBackY = backY > -1e8f ? backY : out.terrainY + 1.2f;
    out.horseValid = true;
    if (playerSkinnedIndex_ < 0 ||
        playerSkinnedIndex_ >= static_cast<int>(skinnedInstances_.size())) return true;
    const SkinnedInstance& p = skinnedInstances_[static_cast<size_t>(playerSkinnedIndex_)];
    if (p.bodyIndex >= sandboxBodies_.size() || p.modelIndex < 0 || !p.poseOut.size()) {
        return true;
    }
    const SkinnedModelEntry& psm = skinnedModels_[static_cast<size_t>(p.modelIndex)];
    if (!psm.rig) return true;
    const RiggedModel& rig = *psm.rig;
    const glm::mat4 pxf = sandboxBodies_[p.bodyIndex].current;
    out.riderScale = glm::length(glm::vec3(pxf[1]));
    out.riderHeight = (psm.boundsMax.y - psm.boundsMin.y) * out.riderScale;
    int pelvis = rigFindJoint(rig, "pelvis");
    if (pelvis < 0) pelvis = rigFindJoint(rig, "hips");
    if (pelvis >= 0 && pelvis < static_cast<int>(p.poseOut.size())) {
        const glm::mat4 pm = rigBoneModelMatrix(rig, p.poseOut, pelvis);
        out.riderPelvisY = (pxf * glm::vec4(glm::vec3(pm[3]), 1.0f)).y;
        out.pelvisGap = out.riderPelvisY - out.horseBackY;
    }
    auto horizForward = [](const glm::mat4& m) {
        glm::vec3 f(m[2]);
        f.y = 0.0f;
        const float len = glm::length(f);
        return len > 1e-5f ? f / len : glm::vec3(0.0f);
    };
    out.riderForwardDot = glm::dot(horizForward(hxf), horizForward(pxf));
    const int handR = rigFindJoint(rig, "hand_r");
    if (handR >= 0 && handR < static_cast<int>(p.poseOut.size())) {
        const glm::mat4 hm = rigBoneModelMatrix(rig, p.poseOut, handR);
        out.handWorld = glm::vec3(pxf * glm::vec4(glm::vec3(hm[3]), 1.0f));
    }
    for (int tbi : playerToolBodyIndices_) {
        if (tbi < 0 || tbi >= static_cast<int>(sandboxBodies_.size())) continue;
        const glm::vec3 wp(sandboxBodies_[static_cast<size_t>(tbi)].current[3]);
        if (wp.y > -500.0f) {
            out.activeToolBody = tbi;
            out.toolWorld = wp;
            out.toolToHand = glm::distance(wp, out.handWorld);
            break;
        }
    }
    out.riderValid = pelvis >= 0;
    return true;
}

bool MeshletRenderer::sandboxDeleteBodyByPersistentId(uint64_t id, bool recordUndo) {
    const int idx = findBodyIndexByPersistentId(id);
    if (idx < 0) return false;
    return sandboxDeleteBody(static_cast<uint32_t>(idx), recordUndo);
}

bool MeshletRenderer::sandboxDeleteBody(uint32_t bodyIndex, bool recordUndo) {
    if (!sandboxActive_ || bodyIndex >= sandboxBodies_.size()) return false;
    SandboxBody& body = sandboxBodies_[bodyIndex];
    if (body.locked) {
        std::printf("[editor] delete blocked: body %u is locked\n", bodyIndex);
        return false;
    }
    const AssetRecord* rec = assets_.findAsset(body.assetId);
    const std::string name = (rec != nullptr) ? rec->name : std::string("?");
    EditorBodySnapshot delSnap;
    if (recordUndo && !replayingCommand_) {
        delSnap = captureBodySnapshot(body);
    }
    if (recordUndo) {
        DeletedBodyRecord record;
        record.assetId = body.assetId;
        record.transform = body.current;
        record.anchored = body.anchored;
        record.lightExtinguished = body.lightExtinguished;
        record.name = name;
        deletedBodies_.push_back(record);
        if (deletedBodies_.size() > 64u) {
            deletedBodies_.erase(deletedBodies_.begin());
        }
    }
    removeSandboxBodyAt(bodyIndex);
    rebuildSandboxRenderGeometry();
    updateSandboxInstancesAndTlas();
    if (recordUndo && !replayingCommand_ && delSnap.persistentId != 0) {
        EditorCommand cmd;
        cmd.kind = EditorCommand::Kind::Delete;
        cmd.persistentId = delSnap.persistentId;
        cmd.snapshot = delSnap;
        pushEditCommand(cmd);
    }
    std::printf("[editor] deleted body %u (%s); delete undo stack %zu\n", bodyIndex, name.c_str(),
        deletedBodies_.size());
    return true;
}

bool MeshletRenderer::sandboxUndoDeleteBody() {
    if (!sandboxActive_ || deletedBodies_.empty()) {
        std::printf("[editor] delete undo: nothing to restore\n");
        return false;
    }
    if (sandboxBodies_.size() >= kMaxSandboxBodies) {
        std::printf("[editor] delete undo: body limit reached\n");
        return false;
    }
    const DeletedBodyRecord record = deletedBodies_.back();
    const AssetRecord* rec = assets_.findAsset(record.assetId);
    const MeshAsset* mesh = (rec != nullptr) ? assets_.findMesh(rec->mesh) : nullptr;
    if (rec == nullptr || mesh == nullptr) {
        deletedBodies_.pop_back();
        return false;
    }
    deletedBodies_.pop_back();
    SandboxBody body = makeSandboxBody(*rec, *mesh, record.transform, record.anchored, false);
    body.lightExtinguished = record.lightExtinguished;
    sandboxBodies_.push_back(body);
    rebuildSandboxRenderGeometry();
    updateSandboxInstancesAndTlas();
    std::printf("[editor] undo delete -> restored %s at (%.2f %.2f %.2f) (remaining undo %zu)\n",
        rec->name.c_str(), static_cast<double>(record.transform[3].x),
        static_cast<double>(record.transform[3].y),
        static_cast<double>(record.transform[3].z), deletedBodies_.size());
    return true;
}

size_t MeshletRenderer::sandboxRubbleCount() const {
    size_t n = 0;
    for (const SandboxBody& body : sandboxBodies_) {
        if (body.isRubble) ++n;
    }
    return n;
}

bool MeshletRenderer::sandboxSetBodyLight(uint32_t bodyIndex, bool on) {
    if (bodyIndex >= sandboxBodies_.size()) return false;
    sandboxBodies_[bodyIndex].lightExtinguished = !on;
    return true;
}

bool MeshletRenderer::sandboxBodyLightOn(uint32_t bodyIndex) const {
    if (bodyIndex >= sandboxBodies_.size()) return false;
    return !sandboxBodies_[bodyIndex].lightExtinguished;
}

bool MeshletRenderer::pieceConformsToTerrain(const AssetRecord& rec) const {
    if (rec.id >= 3000u && rec.id < 4000u) return true; // procedural medieval kit
    const AssetPlacementClass cls = classifyAssetForWorldgen(rec.name, rec.meta);
    if (cls == AssetPlacementClass::Flora || cls == AssetPlacementClass::Rock ||
        cls == AssetPlacementClass::IndoorProp || cls == AssetPlacementClass::OutdoorProp) {
        return false;
    }
    if (cls == AssetPlacementClass::Prefab) return true;
    return settings_.autoConformImported;
}

bool MeshletRenderer::sandboxImportHeightmap(const std::string& pngPath, float minY, float maxY,
                                             std::string& error) {
    if (!sandboxActive_) {
        error = "sandbox inactive";
        return false;
    }
    int w = 0;
    int h = 0;
    int comp = 0;
    stbi_uc* data = stbi_load(pngPath.c_str(), &w, &h, &comp, 1);
    if (data == nullptr || w < 2 || h < 2) {
        if (data != nullptr) stbi_image_free(data);
        error = "cannot load heightmap PNG: " + pngPath;
        return false;
    }
    const float lo = minY;
    const float hi = (maxY > minY) ? maxY : minY + 1.0f;
    const float scale = (hi - lo) / 255.0f;
    std::vector<float> heights(static_cast<size_t>(w) * static_cast<size_t>(h));
    for (size_t i = 0; i < heights.size(); ++i) {
        heights[i] = lo + static_cast<float>(data[i]) * scale;
    }
    stbi_image_free(data);
    const glm::vec3 bmin = sdfWorld_.boundsMin();
    const glm::vec3 bmax = sdfWorld_.boundsMax();
    const std::vector<CsgOp> replayOps = sdfWorld_.csgOps();
    sdfWorld_.applyHeightField(w, h, heights, bmin.x, bmax.x, bmin.z, bmax.z);
    for (const CsgOp& op : replayOps) sdfWorld_.applyOp(op);
    activeManifest_.heightmapPath = pngPath;
    activeManifest_.heightmapMinY = lo;
    activeManifest_.heightmapMaxY = hi;
    activeManifest_.csgOps = sdfWorld_.csgOps();
    rainDepthDirty_ = true;
    navGrid_.markDirty();
    std::printf("[terrain] heightmap imported: %s %dx%d range %.2f..%.2f m (replayed %zu op(s))\n",
        pngPath.c_str(), w, h, static_cast<double>(lo), static_cast<double>(hi),
        replayOps.size());
    return true;
}

bool MeshletRenderer::sandboxClearHeightmap() {
    if (!sandboxActive_ || activeManifest_.heightmapPath.empty()) return false;
    const std::string oldPath = activeManifest_.heightmapPath;
    activeManifest_.heightmapPath.clear();
    activeManifest_.heightmapMinY = -32.0f;
    activeManifest_.heightmapMaxY = 32.0f;
    clearHeightmapOnRebuild_ = true;
    requestSandboxRebuild();
    std::printf("[terrain] heightmap cleared: %s (terrain rebuild queued)\n", oldPath.c_str());
    return true;
}

bool MeshletRenderer::sandboxCarveBoxRecorded(const glm::vec3& bmin, const glm::vec3& bmax) {
    CsgOp op;
    op.type = CsgOpType::CarveBox;
    op.bmin = bmin;
    op.bmax = bmax;
    const bool ok = applyCsgOpRecorded(op);
    if (ok) {
        std::printf("[terrain] carved box (%.2f %.2f %.2f)..(%.2f %.2f %.2f)\n",
            static_cast<double>(bmin.x), static_cast<double>(bmin.y), static_cast<double>(bmin.z),
            static_cast<double>(bmax.x), static_cast<double>(bmax.y), static_cast<double>(bmax.z));
    }
    return ok;
}

bool MeshletRenderer::sandboxApplySplineRoadDab(const glm::vec3& center, float halfWidth,
                                                float depth, int layer, float strength) {
    if (!sandboxActive_) return false;
    bool ok = false;
    const float hw = std::clamp(halfWidth, 0.25f, 8.0f);
    const float d = std::clamp(depth, 0.0f, 0.6f);
    if (d > 0.005f) {
        // Shallow cap of a large sphere: cuts a dish `d` deep and `hw` wide that
        // follows the local ground height instead of stepping like a level pad.
        const float sphereR = (hw * hw + d * d) / (2.0f * d);
        CsgOp carve;
        carve.type = CsgOpType::CarveSphere;
        carve.radius = sphereR;
        carve.center = glm::vec3(center.x, center.y + sphereR - d, center.z);
        ok = applyCsgOpRecorded(carve) || ok;
    }
    CsgOp paint;
    paint.type = CsgOpType::PaintLayer;
    paint.center = center;
    paint.radius = hw + 0.35f;
    paint.layer = std::clamp(layer, 0, 3);
    paint.strength = std::clamp(strength, 0.05f, 1.0f);
    ok = applyCsgOpRecorded(paint) || ok;
    return ok;
}

bool MeshletRenderer::applyCsgOpRecorded(const CsgOp& op) {
    if (!sandboxActive_) return false;
    const bool dirty = sdfWorld_.applyOp(op);
    redoCsgOps_.clear();
    activeManifest_.csgOps = sdfWorld_.csgOps();
    rainDepthDirty_ = true;
    glm::vec3 opLo(0.0f);
    glm::vec3 opHi(0.0f);
    csgOpRegionBounds(op, opLo, opHi);
    navGrid_.markDirtyRegion(opLo, opHi);
    npcNavCsgCount_ = sdfWorld_.csgOps().size();
    if (!replayingCommand_) {
        EditorCommand cmd;
        cmd.kind = EditorCommand::Kind::Csg;
        pushEditCommand(cmd);
    }
    std::printf("[terrain] csg op type=%d ops=%zu dirty=%d\n", static_cast<int>(op.type),
        sdfWorld_.csgOps().size(), dirty ? 1 : 0);
    return true;
}

bool MeshletRenderer::applyConformPad(const glm::mat4& model, const glm::vec3& localMin,
                                      const glm::vec3& localMax) {
    if (!sandboxActive_) return false;
    const PlacementObb obb = placementObbFromTransform(model, localMin, localMax);
    const float upHalf = std::fabs(obb.axes[0].y) * obb.half.x +
        std::fabs(obb.axes[1].y) * obb.half.y + std::fabs(obb.axes[2].y) * obb.half.z;
    const float bottomY = obb.center.y - upHalf;
    const float ex = std::fabs(obb.axes[0].x) * obb.half.x +
        std::fabs(obb.axes[1].x) * obb.half.y + std::fabs(obb.axes[2].x) * obb.half.z;
    const float ez = std::fabs(obb.axes[0].z) * obb.half.x +
        std::fabs(obb.axes[1].z) * obb.half.y + std::fabs(obb.axes[2].z) * obb.half.z;
    const float margin = std::max(settings_.conformPadMargin, 0.0f);
    const float blend = std::max(settings_.conformBlendRadius, 0.0f);
    const float px = ex + margin;
    const float pz = ez + margin;
    const glm::vec3 center(obb.center.x, bottomY, obb.center.z);
    // Skip when the footprint already rests on a level pad at that height so
    // flat courtyard builds keep a clean undo stack.
    float hMin = 1e30f;
    float hMax = -1e30f;
    for (int ix = -1; ix <= 1; ix += 2) {
        for (int iz = -1; iz <= 1; iz += 2) {
            const float h = sandboxTerrainHeightAt(center.x + px * static_cast<float>(ix),
                center.z + pz * static_cast<float>(iz));
            hMin = std::min(hMin, h);
            hMax = std::max(hMax, h);
        }
    }
    const float hCenter = sandboxTerrainHeightAt(center.x, center.z);
    const float tolerance = std::max(sdfWorld_.config().voxelSize * 0.35f, 0.08f);
    const float dev = std::max(hMax - hMin, std::max(std::fabs(hCenter - bottomY),
        std::max(std::fabs(hMin - bottomY), std::fabs(hMax - bottomY))));
    if (dev <= tolerance) {
        std::printf("[terrain] conform skipped (level pad) at (%.2f %.2f %.2f) dev=%.3f\n",
            static_cast<double>(center.x), static_cast<double>(bottomY),
            static_cast<double>(center.z), static_cast<double>(dev));
        return false;
    }
    CsgOp op;
    op.type = CsgOpType::FlattenPad;
    op.center = center;
    op.radius = blend;
    op.bmin = glm::vec3(center.x - px, bottomY, center.z - pz);
    op.bmax = glm::vec3(center.x + px, bottomY, center.z + pz);
    const bool ok = applyCsgOpRecorded(op);
    std::printf("[terrain] conform pad at (%.2f %.2f %.2f) half=(%.2f, %.2f) blend=%.2f dev=%.2f\n",
        static_cast<double>(center.x), static_cast<double>(bottomY),
        static_cast<double>(center.z), static_cast<double>(px), static_cast<double>(pz),
        static_cast<double>(blend), static_cast<double>(dev));
    return ok;
}

uint64_t MeshletRenderer::sandboxBodyPersistentId(uint32_t bodyIndex) const {
    if (bodyIndex >= sandboxBodies_.size()) return 0;
    return sandboxBodies_[bodyIndex].persistentId;
}

int MeshletRenderer::findBodyIndexByPersistentId(uint64_t id) const {
    if (id == 0) return -1;
    for (size_t i = 0; i < sandboxBodies_.size(); ++i) {
        if (sandboxBodies_[i].persistentId == id) return static_cast<int>(i);
    }
    return -1;
}

MeshletRenderer::EditorBodySnapshot MeshletRenderer::captureBodySnapshot(
    const SandboxBody& body) const {
    EditorBodySnapshot snap;
    snap.persistentId = body.persistentId;
    snap.assetId = body.breakSource != kInvalidAssetId ? body.breakSource : body.assetId;
    snap.breakRecipe = body.breakRecipe;
    snap.transform = body.current;
    snap.anchored = body.anchored;
    snap.lightExtinguished = body.lightExtinguished;
    snap.materialOverrideId = body.materialOverrideId;
    snap.fractureMaterial = body.fractureMaterial;
    snap.fractureDensity = body.fractureDensity;
    snap.fractureSeed = body.fractureSeed;
    snap.fractureLockBits = body.fractureLockBits;
    snap.fractureStrong = body.fractureStrong;
    snap.fractureDense = body.fractureDense;
    snap.linearVelocity = body.linearVelocity;
    snap.angularVelocity = body.angularVelocity;
    snap.awake = body.awake;
    snap.sleeping = body.sleeping;
    snap.damage = body.damage;
    snap.health = body.health;
    snap.customName = body.customName;
    snap.group = body.group;
    snap.prefabSourceId = body.prefabSourceId;
    snap.locked = body.locked;
    snap.foliageGenerated = body.foliageGenerated;
    return snap;
}

bool MeshletRenderer::restoreBodySnapshot(const EditorBodySnapshot& snap) {
    const AssetRecord* rec = assets_.findAsset(snap.assetId);
    if (rec == nullptr) return false;
    const MeshAsset* mesh = assets_.findMesh(rec->mesh);
    if (mesh == nullptr) return false;
    SandboxBody body;
    if (snap.breakRecipe.empty()) {
        body = makeSandboxBody(*rec, *mesh, snap.transform, snap.anchored, false);
    } else {
        SandboxBody shape;
        shape.assetId = rec->id;
        shape.mesh = rec->mesh;
        shape.current = snap.transform;
        if (!applyBreakRecipe(shape, snap.breakRecipe)) return false;
        const AssetRecord* brokenRec = assets_.findAsset(shape.assetId);
        body = makeSandboxBody(*brokenRec, *assets_.findMesh(shape.mesh), snap.transform, snap.anchored, false);
        body.breakSource = shape.breakSource;
        body.breakRecipe = shape.breakRecipe;
        body.breakVolume = shape.breakVolume;
    }
    body.persistentId = snap.persistentId;
    body.lightExtinguished = snap.lightExtinguished;
    body.materialOverrideId = snap.materialOverrideId;
    body.fractureMaterial = snap.fractureMaterial;
    body.fractureDensity = snap.fractureDensity;
    body.fractureSeed = snap.fractureSeed;
    body.fractureLockBits = snap.fractureLockBits;
    body.fractureStrong = snap.fractureStrong;
    body.fractureDense = snap.fractureDense;
    body.linearVelocity = snap.linearVelocity;
    body.angularVelocity = snap.angularVelocity;
    body.awake = snap.awake;
    body.sleeping = snap.sleeping;
    body.damage = snap.damage;
    body.health = snap.health;
    body.customName = snap.customName;
    body.group = snap.group;
    body.prefabSourceId = snap.prefabSourceId;
    body.locked = snap.locked;
    body.foliageGenerated = snap.foliageGenerated;
    sandboxBodies_.push_back(body);
    return true;
}

void MeshletRenderer::pushEditCommand(EditorCommand cmd) {
    editUndo_.push_back(std::move(cmd));
    if (editUndo_.size() > 512u) {
        editUndo_.erase(editUndo_.begin());
    }
    editRedo_.clear();
}

bool MeshletRenderer::removeBodyByPersistentId(uint64_t id, bool rebuild) {
    const int idx = findBodyIndexByPersistentId(id);
    if (idx < 0) return false;
    removeSandboxBodyAt(static_cast<size_t>(idx));
    if (rebuild) {
        rebuildSandboxRenderGeometry();
        updateSandboxInstancesAndTlas();
    }
    return true;
}

bool MeshletRenderer::sandboxSetBodyTransformById(uint64_t id, const glm::mat4& transform,
                                                  bool conformTerrain) {
    const int idx = findBodyIndexByPersistentId(id);
    if (idx < 0) return false;
    return sandboxSetBodyTransform(static_cast<uint32_t>(idx), transform, conformTerrain);
}

void MeshletRenderer::recordBodyProperty(const SandboxBody& body,
                                         EditorCommand::Property prop,
                                         const std::string& before,
                                         const std::string& after) {
    if (replayingCommand_ || before == after) return;
    EditorCommand cmd;
    cmd.kind = EditorCommand::Kind::Property;
    cmd.persistentId = body.persistentId;
    cmd.property = prop;
    cmd.propBefore = before;
    cmd.propAfter = after;
    pushEditCommand(std::move(cmd));
}

bool MeshletRenderer::applyBodyProperty(uint64_t persistentId, EditorCommand::Property prop,
                                        const std::string& value) {
    const int idx = findBodyIndexByPersistentId(persistentId);
    if (idx < 0) return false;
    SandboxBody& body = sandboxBodies_[static_cast<size_t>(idx)];
    switch (prop) {
        case EditorCommand::Property::Name:
            body.customName = value;
            break;
        case EditorCommand::Property::Locked:
            body.locked = (value == "1");
            break;
        case EditorCommand::Property::Group:
            body.group = value;
            break;
        case EditorCommand::Property::MaterialOverride:
            body.materialOverrideId = std::atoi(value.c_str());
            if (!refreshSandboxRenderGeometry()) rebuildSandboxRenderGeometry();
            updateSandboxInstancesAndTlas();
            break;
        case EditorCommand::Property::Fracture: {
            int mat = -1;
            float dens = 1.0f;
            unsigned seed = 0;
            int consumed = 0;
            std::sscanf(value.c_str(), "%d;%f;%u;%n", &mat, &dens, &seed, &consumed);
            body.fractureMaterial = mat;
            body.fractureDensity = dens;
            body.fractureSeed = seed;
            body.fractureLockBits = 0;
            body.fractureStrong.clear();
            body.fractureDense.clear();
            if (consumed > 0) {
                const char* p = value.c_str() + consumed;
                uint64_t bits = 0;
                while (*p != 0 && *p != ';') {
                    int d = -1;
                    if (*p >= '0' && *p <= '9') d = *p - '0';
                    else if (*p >= 'a' && *p <= 'f') d = *p - 'a' + 10;
                    if (d < 0) break;
                    bits = (bits << 4) | static_cast<uint64_t>(d);
                    ++p;
                }
                if (*p == ';') ++p;
                body.fractureLockBits = bits;
                for (; *p != 0 && *p != ';'; ++p) body.fractureStrong.push_back(*p == '1' ? 1u : 0u);
                if (*p == ';') ++p;
                for (; *p != 0; ++p) body.fractureDense.push_back(*p == '1' ? 1u : 0u);
            }
            break;
        }
        default:
            return false;
    }
    return true;
}

bool MeshletRenderer::sandboxRecordTransform(uint64_t id, const glm::mat4& before,
                                             const glm::mat4& after) {
    if (replayingCommand_ || id == 0) return false;
    bool same = true;
    for (int c = 0; c < 4 && same; ++c) {
        for (int r = 0; r < 4; ++r) {
            if (before[c][r] != after[c][r]) { same = false; break; }
        }
    }
    if (same) return false;
    if (!editUndo_.empty()) {
        EditorCommand& last = editUndo_.back();
        bool continuous = last.kind == EditorCommand::Kind::Transform &&
            last.persistentId == id;
        for (int c = 0; c < 4 && continuous; ++c) {
            for (int r = 0; r < 4; ++r) {
                if (last.after[c][r] != before[c][r]) { continuous = false; break; }
            }
        }
        if (continuous) {
            last.after = after;
            editRedo_.clear();
            return true;
        }
    }
    EditorCommand cmd;
    cmd.kind = EditorCommand::Kind::Transform;
    cmd.persistentId = id;
    cmd.before = before;
    cmd.after = after;
    pushEditCommand(cmd);
    return true;
}

bool MeshletRenderer::sandboxRecordBatchTransform(const std::vector<uint64_t>& ids,
    const std::vector<glm::mat4>& before, const std::vector<glm::mat4>& after) {
    if (replayingCommand_ || ids.empty()) return false;
    if (ids.size() != before.size() || ids.size() != after.size()) return false;
    EditorCommand cmd;
    cmd.kind = EditorCommand::Kind::BatchTransform;
    cmd.persistentId = ids.front();
    cmd.batchIds = ids;
    cmd.batchBefore = before;
    cmd.batchAfter = after;
    bool any = false;
    for (size_t i = 0; i < ids.size() && !any; ++i) {
        for (int c = 0; c < 4 && !any; ++c) {
            for (int r = 0; r < 4; ++r) {
                if (before[i][c][r] != after[i][c][r]) { any = true; break; }
            }
        }
    }
    if (!any) return false;
    pushEditCommand(cmd);
    return true;
}

int MeshletRenderer::sandboxCreateArray(const std::vector<uint64_t>& ids, const glm::vec3& step,
    int copies, float arcDeg, float radius) {
    if (!sandboxActive_ || ids.empty() || copies <= 0 || copies > 32) return 0;
    const bool curved = std::fabs(arcDeg) > 1e-4f && radius > 1e-4f;
    std::vector<EditorBodySnapshot> snaps;
    const bool prevReplay = replayingCommand_;
    replayingCommand_ = true;
    for (uint64_t pid : ids) {
        const int src = sandboxFindBodyIndex(pid);
        if (src < 0) continue;
        glm::mat4 srcM;
        if (!sandboxGetBodyTransform(static_cast<uint32_t>(src), srcM)) continue;
        const glm::vec3 pivot(srcM[3]);
        for (int k = 1; k <= copies; ++k) {
            const int ni = sandboxDuplicateBody(static_cast<uint32_t>(src));
            if (ni < 0) break;
            glm::mat4 m = srcM;
            if (curved) {
                const float angle = glm::radians(arcDeg) * static_cast<float>(k) /
                    static_cast<float>(std::max(copies, 1));
                const float c = std::cos(angle);
                const float sn = std::sin(angle);
                glm::mat4 rot(1.0f);
                rot[0][0] = c; rot[0][2] = -sn;
                rot[2][0] = sn; rot[2][2] = c;
                m = rot * srcM;
                m[3] = glm::vec4(pivot.x + radius * c, pivot.y, pivot.z + radius * sn, 1.0f);
            } else {
                m[3][0] += step.x * static_cast<float>(k);
                m[3][1] += step.y * static_cast<float>(k);
                m[3][2] += step.z * static_cast<float>(k);
            }
            if (!sandboxSetBodyTransform(static_cast<uint32_t>(ni), m, false)) break;
            snaps.push_back(captureBodySnapshot(sandboxBodies_[static_cast<size_t>(ni)]));
        }
    }
    replayingCommand_ = prevReplay;
    if (snaps.empty()) return 0;
    EditorCommand cmd;
    cmd.kind = EditorCommand::Kind::PlaceBatch;
    cmd.persistentId = snaps.front().persistentId;
    cmd.batchSnapshots = snaps;
    pushEditCommand(cmd);
    if (curved) {
        std::printf("[editor] curved array created: %zu copies arc=%.1f radius=%.1f (one undo step)\n",
            snaps.size(), static_cast<double>(arcDeg), static_cast<double>(radius));
    } else {
        std::printf("[editor] array created: %zu copies (one undo step)\n", snaps.size());
    }
    return static_cast<int>(snaps.size());
}

bool MeshletRenderer::sandboxUndo() {
    if (!sandboxActive_ || editUndo_.empty()) {
        std::printf("[cmd] undo: history empty\n");
        return false;
    }
    EditorCommand cmd = editUndo_.back();
    editUndo_.pop_back();
    replayingCommand_ = true;
    bool ok = false;
    switch (cmd.kind) {
        case EditorCommand::Kind::Csg:
            ok = sandboxUndoCsg();
            break;
        case EditorCommand::Kind::Transform:
            ok = sandboxSetBodyTransformById(cmd.persistentId, cmd.before, false);
            break;
        case EditorCommand::Kind::Delete:
            ok = restoreBodySnapshot(cmd.snapshot);
            if (ok) { rebuildSandboxRenderGeometry(); updateSandboxInstancesAndTlas(); }
            break;
        case EditorCommand::Kind::Place:
            ok = removeBodyByPersistentId(cmd.persistentId, true);
            break;
        case EditorCommand::Kind::BatchTransform: {
            ok = true;
            for (size_t i = 0; i < cmd.batchIds.size(); ++i) {
                if (!sandboxSetBodyTransformById(cmd.batchIds[i], cmd.batchBefore[i], false)) {
                    ok = false;
                    break;
                }
            }
            break;
        }
        case EditorCommand::Kind::PlaceBatch: {
            ok = true;
            for (const EditorBodySnapshot& snap : cmd.batchSnapshots) {
                if (!removeBodyByPersistentId(snap.persistentId, false)) { ok = false; break; }
            }
            if (ok) { rebuildSandboxRenderGeometry(); updateSandboxInstancesAndTlas(); }
            break;
        }
        case EditorCommand::Kind::Group: {
            ok = true;
            for (size_t i = 0; i < cmd.batchIds.size(); ++i) {
                const int idx = findBodyIndexByPersistentId(cmd.batchIds[i]);
                if (idx < 0) { ok = false; break; }
                sandboxBodies_[static_cast<size_t>(idx)].group =
                    i < cmd.groupBefore.size() ? cmd.groupBefore[i] : std::string();
            }
            break;
        }
        case EditorCommand::Kind::Property:
            ok = applyBodyProperty(cmd.persistentId, cmd.property, cmd.propBefore);
            break;
    }
    replayingCommand_ = false;
    if (ok) {
        editRedo_.push_back(cmd);
        std::printf("[cmd] undo kind=%d id=%llu undo=%zu redo=%zu\n",
            static_cast<int>(cmd.kind), static_cast<unsigned long long>(cmd.persistentId),
            editUndo_.size(), editRedo_.size());
    } else {
        editUndo_.push_back(cmd);
        std::printf("[cmd] undo failed kind=%d id=%llu\n", static_cast<int>(cmd.kind),
            static_cast<unsigned long long>(cmd.persistentId));
    }
    return ok;
}

bool MeshletRenderer::sandboxRedo() {
    if (!sandboxActive_ || editRedo_.empty()) {
        std::printf("[cmd] redo: history empty\n");
        return false;
    }
    EditorCommand cmd = editRedo_.back();
    editRedo_.pop_back();
    replayingCommand_ = true;
    bool ok = false;
    switch (cmd.kind) {
        case EditorCommand::Kind::Csg:
            ok = sandboxRedoCsg();
            break;
        case EditorCommand::Kind::Transform:
            ok = sandboxSetBodyTransformById(cmd.persistentId, cmd.after, false);
            break;
        case EditorCommand::Kind::Delete:
            ok = removeBodyByPersistentId(cmd.persistentId, true);
            break;
        case EditorCommand::Kind::Place:
            ok = restoreBodySnapshot(cmd.snapshot);
            if (ok) { rebuildSandboxRenderGeometry(); updateSandboxInstancesAndTlas(); }
            break;
        case EditorCommand::Kind::BatchTransform: {
            ok = true;
            for (size_t i = 0; i < cmd.batchIds.size(); ++i) {
                if (!sandboxSetBodyTransformById(cmd.batchIds[i], cmd.batchAfter[i], false)) {
                    ok = false;
                    break;
                }
            }
            break;
        }
        case EditorCommand::Kind::PlaceBatch: {
            ok = true;
            for (const EditorBodySnapshot& snap : cmd.batchSnapshots) {
                if (!restoreBodySnapshot(snap)) { ok = false; break; }
            }
            if (ok) { rebuildSandboxRenderGeometry(); updateSandboxInstancesAndTlas(); }
            break;
        }
        case EditorCommand::Kind::Group: {
            ok = true;
            for (size_t i = 0; i < cmd.batchIds.size(); ++i) {
                const int idx = findBodyIndexByPersistentId(cmd.batchIds[i]);
                if (idx < 0) { ok = false; break; }
                sandboxBodies_[static_cast<size_t>(idx)].group =
                    i < cmd.groupAfter.size() ? cmd.groupAfter[i] : std::string();
            }
            break;
        }
        case EditorCommand::Kind::Property:
            ok = applyBodyProperty(cmd.persistentId, cmd.property, cmd.propAfter);
            break;
    }
    replayingCommand_ = false;
    if (ok) {
        editUndo_.push_back(cmd);
        std::printf("[cmd] redo kind=%d id=%llu undo=%zu redo=%zu\n",
            static_cast<int>(cmd.kind), static_cast<unsigned long long>(cmd.persistentId),
            editUndo_.size(), editRedo_.size());
    } else {
        editRedo_.push_back(cmd);
        std::printf("[cmd] redo failed kind=%d id=%llu\n", static_cast<int>(cmd.kind),
            static_cast<unsigned long long>(cmd.persistentId));
    }
    return ok;
}

std::vector<std::string> MeshletRenderer::sandboxUndoHistory() const {
    std::vector<std::string> out;
    out.reserve(editUndo_.size());
    for (size_t i = 0; i < editUndo_.size(); ++i) {
        const EditorCommand& c = editUndo_[i];
        std::string label = std::to_string(i + 1) + ". ";
        switch (c.kind) {
            case EditorCommand::Kind::Csg: label += "Terrain edit"; break;
            case EditorCommand::Kind::Transform: label += "Transform body " +
                std::to_string(c.persistentId); break;
            case EditorCommand::Kind::Delete: label += "Delete body " +
                std::to_string(c.persistentId); break;
            case EditorCommand::Kind::Place: label += "Place body " +
                std::to_string(c.persistentId); break;
            case EditorCommand::Kind::BatchTransform: label += "Group transform (" +
                std::to_string(c.batchIds.size()) + " bodies)"; break;
            case EditorCommand::Kind::PlaceBatch: label += c.label.empty()
                ? ("Array (" + std::to_string(c.batchSnapshots.size()) + " copies)") : c.label; break;
            case EditorCommand::Kind::Group: label += "Group " +
                (c.groupAfter.empty() ? std::string() : c.groupAfter.front()) + " (" +
                std::to_string(c.batchIds.size()) + " bodies)"; break;
            case EditorCommand::Kind::Property: {
                const char* propName = "Property";
                switch (c.property) {
                    case EditorCommand::Property::Name: propName = "Name"; break;
                    case EditorCommand::Property::Locked: propName = "Lock"; break;
                    case EditorCommand::Property::Group: propName = "Group"; break;
                    case EditorCommand::Property::MaterialOverride: propName = "Material"; break;
                    case EditorCommand::Property::Fracture: propName = "Fracture"; break;
                    default: break;
                }
                label += std::string(propName) + " body " + std::to_string(c.persistentId);
                break;
            }
        }
        out.push_back(std::move(label));
    }
    return out;
}

bool MeshletRenderer::sandboxUndoToCount(size_t count) {
    if (!sandboxActive_) return false;
    if (count > editUndo_.size()) return false;
    const size_t from = editUndo_.size();
    int guard = 0;
    while (editUndo_.size() > count && guard++ < 4096) {
        if (!sandboxUndo()) break;
    }
    const bool ok = editUndo_.size() == count;
    std::printf("[history] jump to step %zu (from %zu) -> %s\n",
        editUndo_.size(), from, ok ? "PASS" : "FAIL");
    return ok;
}

bool MeshletRenderer::sandboxRunUndoStress(int count) {
    if (!sandboxActive_ || count <= 0) return false;
    SceneManifest before;
    if (!captureSandboxManifest(before)) return false;
    const uint64_t hashBefore = sceneManifestHash(before);
    const size_t baseUndo = editUndo_.size();
    const AssetRecord* rec = assets_.findAsset(longswordAssetId_);
    const MeshAsset* mesh = (rec != nullptr) ? assets_.findMesh(rec->mesh) : nullptr;
    if (rec == nullptr || mesh == nullptr) {
        std::printf("[undo-stress] missing synthetic body asset\n");
        return false;
    }
    uint32_t rng = 0x51C0FFEEu;
    auto rnd = [&]() -> float {
        rng = rng * 1664525u + 1013904223u;
        return static_cast<float>((rng >> 8u) & 0xFFFFFFu) / 16777216.0f;
    };
    std::vector<uint64_t> synthetic;
    int pushed = 0;
    for (int i = 0; i < count; ++i) {
        const int op = i % 8;
        if (op == 0) {
            CsgOp cand;
            cand.type = CsgOpType::CarveSphere;
            cand.center = glm::vec3((rnd() - 0.5f) * 16.0f, 0.2f + rnd() * 1.5f,
                10.0f + rnd() * 10.0f);
            cand.radius = 0.6f + rnd() * 1.2f;
            if (applyCsgOpRecorded(cand)) ++pushed;
        } else if (op == 1 || synthetic.empty()) {
            const glm::mat4 model = glm::translate(glm::mat4(1.0f),
                glm::vec3((rnd() - 0.5f) * 14.0f, 1.0f + rnd() * 2.0f, 10.0f + rnd() * 8.0f)) *
                glm::rotate(glm::mat4(1.0f), rnd() * 6.2831853f, glm::vec3(0.0f, 1.0f, 0.0f));
            SandboxBody body = makeSandboxBody(*rec, *mesh, model, true, false);
            body.persistentId = nextPersistentId_++;
            const uint64_t pid = body.persistentId;
            sandboxBodies_.push_back(body);
            rebuildSandboxRenderGeometry();
            updateSandboxInstancesAndTlas();
            const int idx = findBodyIndexByPersistentId(pid);
            if (idx >= 0) {
                EditorCommand cmd;
                cmd.kind = EditorCommand::Kind::Place;
                cmd.persistentId = pid;
                cmd.snapshot = captureBodySnapshot(sandboxBodies_[static_cast<size_t>(idx)]);
                pushEditCommand(cmd);
                synthetic.push_back(pid);
                ++pushed;
            }
        } else if (op == 2) {
            const size_t si = static_cast<size_t>(rng) % synthetic.size();
            const uint64_t pid = synthetic[si];
            const int idx = findBodyIndexByPersistentId(pid);
            if (idx >= 0) {
                const glm::mat4 oldM = sandboxBodies_[static_cast<size_t>(idx)].current;
                const glm::mat4 newM = glm::translate(glm::mat4(1.0f),
                    glm::vec3((rnd() - 0.5f) * 2.0f, rnd() * 0.5f, (rnd() - 0.5f) * 2.0f)) * oldM;
                if (sandboxSetBodyTransform(static_cast<uint32_t>(idx), newM, false) &&
                    sandboxRecordTransform(pid, oldM, newM)) {
                    ++pushed;
                }
            }
        } else if (op >= 4) {
            // Property edits: rename, lock, material override and group all record
            // one Property undo step each and must revert to the original manifest.
            const size_t si = static_cast<size_t>(rng) % synthetic.size();
            const uint64_t pid = synthetic[si];
            const int idx = findBodyIndexByPersistentId(pid);
            if (idx >= 0) {
                SandboxBody& body = sandboxBodies_[static_cast<size_t>(idx)];
                const uint32_t bi = static_cast<uint32_t>(idx);
                if (op == 4) {
                    if (sandboxSetBodyName(bi, "stress_" + std::to_string(i))) ++pushed;
                } else if (op == 5) {
                    if (sandboxSetBodyLocked(bi, !body.locked)) ++pushed;
                } else if (op == 6) {
                    const int next = (body.materialOverrideId == 6) ? 7 : 6;
                    if (sandboxSetBodyMaterialOverride(bi, next)) ++pushed;
                } else {
                    const std::string next = body.group.empty() ? std::string("stress") : std::string();
                    if (sandboxSetBodyGroup(bi, next)) ++pushed;
                }
            }
        } else {
            const size_t si = static_cast<size_t>(rng) % synthetic.size();
            const uint64_t pid = synthetic[si];
            const int idx = findBodyIndexByPersistentId(pid);
            if (idx >= 0 && sandboxDeleteBody(static_cast<uint32_t>(idx), true)) {
                synthetic.erase(synthetic.begin() + static_cast<std::ptrdiff_t>(si));
                ++pushed;
            }
        }
    }
    int undone = 0;
    while (editUndo_.size() > baseUndo && undone < pushed + 8) {
        if (!sandboxUndo()) break;
        ++undone;
    }
    SceneManifest after;
    if (!captureSandboxManifest(after)) return false;
    const uint64_t hashAfter = sceneManifestHash(after);
    const bool match = (hashBefore == hashAfter) && (undone == pushed);
    std::printf("[undo-stress] edits=%d pushed=%d undone=%d hash0=%016llx hash1=%016llx match=%d\n",
        count, pushed, undone, static_cast<unsigned long long>(hashBefore),
        static_cast<unsigned long long>(hashAfter), match ? 1 : 0);
    return match;
}

bool MeshletRenderer::sandboxWriteCommandLog(const std::string& path) const {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    auto writeCmd = [&](const EditorCommand& c, bool trailingComma) {
        out << "    {\"kind\": " << static_cast<int>(c.kind)
            << ", \"id\": \"" << c.persistentId << "\"";
        if (c.kind == EditorCommand::Kind::Transform) {
            out << ", \"before\": [";
            for (int col = 0; col < 4; ++col) for (int row = 0; row < 4; ++row) {
                if (col || row) out << ", ";
                out << c.before[col][row];
            }
            out << "], \"after\": [";
            for (int col = 0; col < 4; ++col) for (int row = 0; row < 4; ++row) {
                if (col || row) out << ", ";
                out << c.after[col][row];
            }
            out << "]";
        } else if (c.kind == EditorCommand::Kind::Delete || c.kind == EditorCommand::Kind::Place) {
            out << ", \"assetId\": " << c.snapshot.assetId
                << ", \"anchored\": " << (c.snapshot.anchored ? "true" : "false")
                << ", \"damage\": " << c.snapshot.damage
                << ", \"health\": " << c.snapshot.health;
        } else if (c.kind == EditorCommand::Kind::BatchTransform) {
            out << ", \"batchCount\": " << c.batchIds.size();
        } else if (c.kind == EditorCommand::Kind::PlaceBatch) {
            out << ", \"batchCount\": " << c.batchSnapshots.size();
        }
        out << "}" << (trailingComma ? "," : "") << "\n";
    };
    out << "{\n  \"version\": 1,\n  \"undo\": [\n";
    for (size_t i = 0; i < editUndo_.size(); ++i) writeCmd(editUndo_[i], i + 1 < editUndo_.size());
    out << "  ],\n  \"redo\": [\n";
    for (size_t i = 0; i < editRedo_.size(); ++i) writeCmd(editRedo_[i], i + 1 < editRedo_.size());
    out << "  ]\n}\n";
    out.close();
    std::printf("[cmd] wrote command log %s (undo=%zu redo=%zu)\n", path.c_str(),
        editUndo_.size(), editRedo_.size());
    return true;
}

bool MeshletRenderer::sandboxUndoCsg() {
    if (!sandboxActive_ || sdfWorld_.csgOps().size() <= csgUndoFloor_) {
        std::printf("[undo] nothing to undo (ops=%zu floor=%zu)\n", sdfWorld_.csgOps().size(),
            csgUndoFloor_);
        return false;
    }
    const CsgOp op = sdfWorld_.csgOps().back();
    sdfWorld_.popLastOp();
    redoCsgOps_.push_back(op);
    activeManifest_.csgOps = sdfWorld_.csgOps();
    rainDepthDirty_ = true;
    glm::vec3 opLo(0.0f);
    glm::vec3 opHi(0.0f);
    csgOpRegionBounds(op, opLo, opHi);
    navGrid_.markDirtyRegion(opLo, opHi);
    npcNavCsgCount_ = sdfWorld_.csgOps().size();
    std::printf("[undo] removed CSG op type=%d ops=%zu redo=%zu\n", static_cast<int>(op.type),
        sdfWorld_.csgOps().size(), redoCsgOps_.size());
    return true;
}

bool MeshletRenderer::sandboxRedoCsg() {
    if (!sandboxActive_ || redoCsgOps_.empty()) {
        std::printf("[redo] nothing to redo\n");
        return false;
    }
    const CsgOp op = redoCsgOps_.back();
    redoCsgOps_.pop_back();
    sdfWorld_.applyOp(op);
    activeManifest_.csgOps = sdfWorld_.csgOps();
    rainDepthDirty_ = true;
    glm::vec3 opLo(0.0f);
    glm::vec3 opHi(0.0f);
    csgOpRegionBounds(op, opLo, opHi);
    navGrid_.markDirtyRegion(opLo, opHi);
    npcNavCsgCount_ = sdfWorld_.csgOps().size();
    std::printf("[redo] restored CSG op type=%d ops=%zu redo=%zu\n", static_cast<int>(op.type),
        sdfWorld_.csgOps().size(), redoCsgOps_.size());
    return true;
}

float MeshletRenderer::sandboxTerrainHeightAt(float x, float z) const {
    return sdfWorld_.heightAt(x, z);
}

int MeshletRenderer::sandboxRaycastBodyIndex(const glm::vec3& origin, const glm::vec3& dir,
                                             float maxDist, float* outDistance,
                                             glm::vec3* outNormal) const {
    if (!sandboxActive_ || !physicsActive_) return -1;
    glm::vec3 hp(0.0f);
    glm::vec3 hn(0.0f);
    uint32_t bodyId = 0;
    bool dynamic = false;
    if (!physics_.castRay(origin, glm::normalize(dir), maxDist, hp, hn, bodyId, dynamic)) {
        return -1;
    }
    bool ownerDynamic = false;
    const int owner = physics_.raycastHitOwner(bodyId, ownerDynamic);
    if (owner < 0) return -1;
    const glm::vec3 toHit = hp - origin;
    const float dist = glm::length(toHit);
    for (size_t bi = 0; bi < sandboxBodies_.size(); ++bi) {
        const SandboxBody& b = sandboxBodies_[bi];
        if (ownerDynamic ? (b.physicsIndex == owner) : (b.staticIndex == owner)) {
            if (outDistance != nullptr) *outDistance = dist;
            if (outNormal != nullptr) *outNormal = hn;
            return static_cast<int>(bi);
        }
    }
    return -1;
}

static float projectileBreakEnergyFor(BreakMaterial material) {
    switch (material) {
        case BreakMaterial::Glass: return 90.0f;
        case BreakMaterial::Thatch: return 120.0f;
        case BreakMaterial::PlankDoor: return 220.0f;
        case BreakMaterial::SlateTile: return 260.0f;
        case BreakMaterial::TimberBeam: return 280.0f;
        case BreakMaterial::PlasterInfill: return 420.0f;
        case BreakMaterial::Brick: return 900.0f;
        case BreakMaterial::CobblePaving: return 1600.0f;
        case BreakMaterial::AshlarBlock: return 4500.0f;
        case BreakMaterial::Iron: return 5000.0f;
        default: return 600.0f;
    }
}

static float crushDamageFor(float mass, float speed, const char* part) {
    const float energy = 0.5f * std::max(mass, 0.0f) * speed * speed;
    if (energy < 5.0f) return 0.0f; // a pebble does nothing
    float partScale = 0.45f;
    if (part != nullptr) {
        const std::string p(part);
        if (p.find("head") != std::string::npos) partScale = 2.5f;
        else if (p.find("torso") != std::string::npos || p.find("chest") != std::string::npos) partScale = 1.0f;
        else if (p.find("leg") != std::string::npos) partScale = 0.55f;
        else if (p.find("arm") != std::string::npos) partScale = 0.35f;
    }
    return energy * partScale * 0.11f;
}

int MeshletRenderer::sandboxFireProjectile(const glm::vec3& origin, const glm::vec3& dir,
    float speed, float mass, float maxDistance, bool breakBodies, bool& outStopped, int& outBroken) {
    outStopped = false;
    outBroken = 0;
    if (!sandboxActive_ || !physicsActive_ || speed <= 0.0f || mass <= 0.0f) return 0;
    const glm::vec3 d = glm::normalize(dir);
    float energy = 0.5f * mass * speed * speed;
    glm::vec3 from = origin;
    float remaining = maxDistance;
    int hits = 0;
    for (int iter = 0; iter < 64 && remaining > 0.02f; ++iter) {
        float hitDist = 0.0f;
        glm::vec3 projNormal(0.0f);
        const int idx = sandboxRaycastBodyIndex(from, d, remaining, &hitDist, &projNormal);
        if (idx < 0) break;
        if (static_cast<size_t>(idx) >= sandboxBodies_.size()) break;
        const SandboxBody& body = sandboxBodies_[static_cast<size_t>(idx)];
        const AssetRecord* rec = assets_.findAsset(body.assetId);
        const std::string assetName = rec != nullptr ? rec->name : std::string("?");
        const glm::vec3 hitPos = from + d * hitDist;
        if (!body.anchored || body.isRubble) {
            // Loose debris does not stop a fast projectile; it only gets a shove.
            if (breakBodies && energy > 0.0f) {
                sandboxApplyImpulseAt(hitPos, 0.18f, speed * 0.15f);
            }
            from = hitPos + d * 0.14f;
            remaining -= hitDist + 0.14f;
            continue;
        }
        ++hits;
        const BreakProfile& profile = breakProfileFor(classifyBreakMaterial(assetName,
            rec != nullptr ? rec->meta.supportTag : std::string()));
        const float cost = projectileBreakEnergyFor(profile.material);
        if (breakBodies && energy >= cost) {
            energy -= cost;
            ++outBroken;
            if (!projectileQuiet_) {
                std::printf("[projectile] hit body %d (%s) dist=%.2f energy=%.0f cost=%.0f -> break (remaining %.0f)\n",
                    idx, assetName.c_str(), static_cast<double>(hitDist), static_cast<double>(energy + cost),
                    static_cast<double>(cost), static_cast<double>(energy));
            }
            {
                const glm::vec3 nrm = (glm::dot(projNormal, projNormal) > 1e-6f)
                    ? glm::normalize(projNormal) : -d;
                if (breakHit(static_cast<size_t>(idx), hitPos, nrm, d,
                        std::clamp(cost / 900.0f, 0.6f, 6.0f), std::clamp(0.10f + cost / 9000.0f, 0.12f, 0.6f)) >= 0) {
                    from = hitPos + d * 0.08f;
                    remaining -= hitDist + 0.08f;
                    continue;
                }
            }
            const int projEntity = body.destructEntity;
            const bool projStructured = projEntity >= 0 &&
                projEntity < static_cast<int>(destructGraphs_.size()) &&
                (destructGraphs_[static_cast<size_t>(projEntity)].chunks.size() > 1u ||
                    !destructGraphs_[static_cast<size_t>(projEntity)].bonds.empty());
            if (projStructured) {
                const glm::vec3 nrm = (glm::dot(projNormal, projNormal) > 1e-6f)
                    ? glm::normalize(projNormal) : -d;
                applyImpactDamage(projEntity, hitPos, nrm, std::clamp(cost / 45.0f, 30.0f, 160.0f));
            } else {
                const int savedHits = settings_.pickaxeHitsToBreak;
                settings_.pickaxeHitsToBreak = 1;
                sandboxPickaxeAt(from, d, hitDist + 0.75f);
                settings_.pickaxeHitsToBreak = savedHits;
            }
            from = hitPos + d * 0.08f;
            remaining -= hitDist + 0.08f;
            continue;
        }
        outStopped = true;
        if (!projectileQuiet_) {
            std::printf("[projectile] hit body %d (%s) dist=%.2f energy=%.0f cost=%.0f -> stop\n",
                idx, assetName.c_str(), static_cast<double>(hitDist), static_cast<double>(energy),
                static_cast<double>(cost));
        }
        if (breakBodies && energy > 0.0f) {
            sandboxApplyImpulseAt(hitPos, std::max(0.25f, std::cbrt(mass) * 0.22f), speed * 0.30f);
        }
        return hits;
    }
    if (!projectileQuiet_) {
        std::printf("[projectile] flew free: hits=%d remaining_energy=%.0f\n", hits,
            static_cast<double>(energy));
    }
    return hits;
}

void MeshletRenderer::sandboxRunProjectileTest(int shots, const glm::vec3& origin,
    const glm::vec3& dir, float speed, float mass) {
    if (shots <= 0) return;
    int totalHits = 0;
    int totalBroken = 0;
    int stoppedShots = 0;
    int missedShots = 0;
    for (int i = 0; i < shots; ++i) {
        bool stopped = false;
        int broken = 0;
        projectileQuiet_ = i > 0;
        const int hits = sandboxFireProjectile(origin, dir, speed, mass, 30.0f, true,
            stopped, broken);
        if (hits <= 0) ++missedShots;
        if (stopped) ++stoppedShots;
        totalHits += hits;
        totalBroken += broken;
    }
    projectileQuiet_ = false;
    const float pebbleDamage = crushDamageFor(0.05f, 3.0f, "head");
    const float beamHeadDamage = crushDamageFor(8.0f, 12.0f, "head");
    const float beamLegDamage = crushDamageFor(8.0f, 12.0f, "leg");
    const bool crushPass = pebbleDamage <= 0.001f && beamHeadDamage >= 100.0f;
    const bool pass = missedShots == 0 && totalBroken >= 1 && stoppedShots == shots;
    std::printf("[projectile-test] shots=%d hits=%d misses=%d stopped=%d broken=%d -> %s\n",
        shots, totalHits, missedShots, stoppedShots, totalBroken, pass ? "PASS" : "FAIL");
    std::printf("[crush-test] pebble_head=%.2f beam_head=%.2f beam_leg=%.2f -> %s\n",
        static_cast<double>(pebbleDamage), static_cast<double>(beamHeadDamage),
        static_cast<double>(beamLegDamage), crushPass ? "PASS" : "FAIL");
}

int MeshletRenderer::sandboxFireCannon() {
    if (!sandboxActive_) return 0;
    int cannonIndex = -1;
    for (size_t i = 0; i < sandboxBodies_.size(); ++i) {
        const AssetRecord* rec = assets_.findAsset(sandboxBodies_[i].assetId);
        if (rec != nullptr && rec->name.find("cannon_01") != std::string::npos) {
            cannonIndex = static_cast<int>(i);
            break;
        }
    }
    if (cannonIndex < 0) {
        std::printf("[cannon] no cannon_01 body placed\n");
        return 0;
    }
    const SandboxBody& body = sandboxBodies_[static_cast<size_t>(cannonIndex)];
    const glm::mat4& xf = body.current;
    const glm::vec3 pos(xf[3]);
    glm::vec3 fwd = glm::vec3(xf[2]);
    if (glm::dot(fwd, fwd) < 1e-6f) {
        fwd = glm::vec3(0.0f, 0.0f, 1.0f);
    }
    fwd = glm::normalize(fwd);
    glm::vec3 up = glm::vec3(xf[1]);
    up = (glm::dot(up, up) > 1e-6f) ? glm::normalize(up) : glm::vec3(0.0f, 1.0f, 0.0f);
    const glm::vec3 muzzle = pos + fwd * 1.20f + up * 0.35f;
    bool stopped = false;
    int broken = 0;
    const int hits = sandboxFireProjectile(muzzle, fwd, 95.0f, 4.0f, 45.0f, true,
        stopped, broken);
    std::printf("[cannon] fire from (%.2f %.2f %.2f) dir (%.2f %.2f %.2f) hits=%d broken=%d stopped=%d\n",
        static_cast<double>(muzzle.x), static_cast<double>(muzzle.y),
        static_cast<double>(muzzle.z), static_cast<double>(fwd.x),
        static_cast<double>(fwd.y), static_cast<double>(fwd.z), hits, broken,
        stopped ? 1 : 0);
    return hits;
}

namespace {
bool isBurnableFireMaterial(const std::string& assetName) {
    std::string lower = assetName;
    for (char& c : lower) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    if (lower.find("stone") != std::string::npos || lower.find("iron") != std::string::npos ||
        lower.find("metal") != std::string::npos || lower.find("steel") != std::string::npos) {
        return false;
    }
    return lower.find("timber") != std::string::npos ||
        lower.find("wood") != std::string::npos || lower.find("plank") != std::string::npos ||
        lower.find("thatch") != std::string::npos || lower.find("crate") != std::string::npos ||
        lower.find("barrel") != std::string::npos || lower.find("inn_prop") != std::string::npos ||
        lower.find("door") != std::string::npos || lower.find("shutter") != std::string::npos ||
        lower.find("ladder") != std::string::npos || lower.find("beam") != std::string::npos ||
        lower.find("post") != std::string::npos || lower.find("table") != std::string::npos ||
        lower.find("stool") != std::string::npos || lower.find("bench") != std::string::npos ||
        lower.find("bed") != std::string::npos || lower.find("banner") != std::string::npos ||
        lower.find("rope") != std::string::npos || lower.find("cart") != std::string::npos ||
        lower.find("hay") != std::string::npos;
}
} // namespace

void MeshletRenderer::updateSandboxFire(float dt) {
    if (!sandboxActive_) return;
    const float h = std::clamp(dt, 0.0f, 0.1f);
    if (h <= 0.0f) return;
    const float fireDuration = std::max(settings_.fireBurnSeconds, 0.5f);
    const float rain = std::clamp(weatherLive_.rainIntensity, 0.0f, 1.0f);
    const float rainDamp = std::clamp((rain - 0.30f) / 0.45f, 0.0f, 1.0f);
    const float windX = weatherLive_.windDirXZ.x * weatherLive_.windSpeed;
    const float windZ = weatherLive_.windDirXZ.y * weatherLive_.windSpeed;
    uint32_t rng = static_cast<uint32_t>(frameCounter_) * 2654435761u ^ 0x7F4A7C15u;
    auto rnd = [&]() -> float {
        rng = rng * 1664525u + 1013904223u;
        return static_cast<float>((rng >> 8u) & 0xFFFFFFu) / 16777216.0f;
    };
    auto addParticle = [&](const glm::vec3& pos, const glm::vec3& vel, float life, float size,
                           float alpha, float tint) {
        if (dustParticles_.size() >= dustCapacity_) return;
        DustParticleCpu p;
        p.pos = pos;
        p.vel = vel;
        p.age = 0.0f;
        p.life = life;
        p.size = size;
        p.alpha = alpha;
        p.tint = tint;
        p.settleY = -1000.0f;
        p.settled = false;
        dustParticles_.push_back(p);
    };
    for (size_t i = 0; i < sandboxBodies_.size(); ++i) {
        SandboxBody& body = sandboxBodies_[i];
        if (!body.burning) continue;
        if (rain > 0.75f) {
            body.burning = false;
            const AssetRecord* rec = assets_.findAsset(body.assetId);
            std::printf("[fire] rain extinguished '%s' char=%.2f\n",
                rec ? rec->name.c_str() : "body", body.burnChar);
            continue;
        }
        body.burnTime += h * (1.0f - 0.6f * rainDamp);
        body.burnFuel = std::clamp(1.0f - body.burnTime / fireDuration, 0.0f, 1.0f);
        body.burnChar = 1.0f - body.burnFuel;
        body.damage = std::max(body.damage, std::min(1.0f, body.burnChar * 1.4f));
        const glm::vec3 c(body.current[3]);
        const float halfH = std::max(body.halfExtents.y, 0.25f);
        const glm::vec3 basePos = c + glm::vec3(0.0f, halfH * 0.2f, 0.0f);
        const float fuel = body.burnFuel;
        // Flames (tint 4), embers (tint 3 sparks) and a smoke column (tint 2)
        // ride the shared dust particle pool so fire gets depth-tested soft
        // sprites; heavy rain damps emission and finally extinguishes.
        if (rainDamp < 0.95f) {
            for (int k = 0; k < 6; ++k) {
                const float vy = (rnd() - 0.35f) * halfH * 1.6f;
                const glm::vec3 pos = basePos + glm::vec3(
                    (rnd() - 0.5f) * body.halfExtents.x * 1.4f, vy + halfH * 0.35f,
                    (rnd() - 0.5f) * body.halfExtents.z * 1.4f);
                const glm::vec3 vel(0.18f * windX + (rnd() - 0.5f) * 0.35f, 0.70f + rnd() * 1.0f,
                    0.18f * windZ + (rnd() - 0.5f) * 0.35f);
                addParticle(pos, vel, 0.38f + rnd() * 0.50f,
                    (0.22f + rnd() * 0.22f) * (0.65f + 0.35f * fuel),
                    0.55f + rnd() * 0.28f, 4.0f);
            }
        }
        if (rnd() < 0.8f && rainDamp < 0.95f) {
            for (int k = 0; k < 2; ++k) {
                const glm::vec3 pos = basePos + glm::vec3((rnd() - 0.5f) * body.halfExtents.x * 1.2f,
                    (rnd() - 0.3f) * halfH * 1.2f, (rnd() - 0.5f) * body.halfExtents.z * 1.2f);
                const glm::vec3 vel(0.25f * windX + (rnd() - 0.5f) * 1.0f, 1.2f + rnd() * 1.7f,
                    0.25f * windZ + (rnd() - 0.5f) * 1.0f);
                addParticle(pos, vel, 0.5f + rnd() * 0.9f, 0.018f + rnd() * 0.026f, 1.0f, 3.0f);
            }
        }
        for (int k = 0; k < 3; ++k) {
            const glm::vec3 pos = basePos + glm::vec3((rnd() - 0.5f) * body.halfExtents.x * 0.9f,
                halfH * 0.5f + 0.2f + rnd() * 0.4f, (rnd() - 0.5f) * body.halfExtents.z * 0.9f);
            const glm::vec3 vel(0.55f * windX + (rnd() - 0.5f) * 0.3f, 0.75f + rnd() * 0.65f,
                0.55f * windZ + (rnd() - 0.5f) * 0.3f);
            addParticle(pos, vel, 2.2f + rnd() * 1.6f, 0.30f + rnd() * 0.28f,
                0.09f + rnd() * 0.08f * (0.5f + 0.5f * fuel), 2.0f);
        }
        while (body.burnNextMilestone <= 4 &&
               body.burnChar >= body.burnNextMilestone * 0.25f - 1e-3f) {
            const AssetRecord* rec = assets_.findAsset(body.assetId);
            std::printf("[fire] '%s' char=%.2f fuel=%.2f milestone=%d particles=%zu\n",
                rec ? rec->name.c_str() : "body", body.burnChar, body.burnFuel,
                body.burnNextMilestone, dustParticles_.size());
            if (body.burnNextMilestone == 1 && settings_.fireSpread && rainDamp <= 0.25f) {
                // L16 surface spread: the first milestone throws embers onto burnable
                // neighbours inside the spread radius; each new fire chains on its own
                // first milestone one burn-quarter later.
                const float radius = std::max(settings_.fireSpreadRadius, 0.1f);
                const char* srcName = rec ? rec->name.c_str() : "body";
                for (size_t j = 0; j < sandboxBodies_.size(); ++j) {
                    if (j == i) continue;
                    SandboxBody& other = sandboxBodies_[j];
                    if (other.burning || other.assetId == kInvalidAssetId) continue;
                    const AssetRecord* otherRec = assets_.findAsset(other.assetId);
                    if (otherRec == nullptr || !isBurnableFireMaterial(otherRec->name)) continue;
                    const glm::vec3 otherPos(other.current[3]);
                    const float spreadDist = glm::distance(c, otherPos);
                    if (spreadDist > radius) continue;
                    other.burning = true;
                    other.burnTime = 0.0f;
                    other.burnFuel = 1.0f;
                    other.burnChar = 0.0f;
                    other.burnNextMilestone = 1;
                    std::printf("[fire] spread from '%s' to '%s' at (%.2f %.2f %.2f) dist=%.2f\n",
                        srcName, otherRec->name.c_str(), static_cast<double>(otherPos.x),
                        static_cast<double>(otherPos.y), static_cast<double>(otherPos.z),
                        static_cast<double>(spreadDist));
                }
            }
            ++body.burnNextMilestone;
        }
        if (body.burnFuel <= 0.0f) {
            body.burning = false;
            const AssetRecord* rec = assets_.findAsset(body.assetId);
            std::printf("[fire] '%s' burned out char=1.00\n", rec ? rec->name.c_str() : "body");
            if (rec != nullptr && rec->name.find("rope") != std::string::npos) {
                // L6b: a climbing rope burns through; dropping the anchor hands the
                // support-break path the job of falling with the climber.
                body.anchored = false;
                body.awake = true;
                body.sleeping = false;
                std::printf("[fire] '%s' burned through -> anchor broken\n", rec->name.c_str());
            }
        }
    }
}

int MeshletRenderer::sandboxBurningBodyCount() const {
    int count = 0;
    for (const SandboxBody& b : sandboxBodies_) {
        if (b.burning) ++count;
    }
    return count;
}

void MeshletRenderer::sandboxStepFireForTest(float seconds) {
    float remaining = std::max(seconds, 0.0f);
    while (remaining > 1e-5f) {
        const float step = std::min(remaining, 0.05f);
        updateSandboxFire(step);
        remaining -= step;
    }
}

int MeshletRenderer::sandboxIgniteNearest(const glm::vec3& pos, float maxDist) {
    if (!sandboxActive_) return 0;
    int best = -1;
    float bestDist = maxDist;
    for (size_t i = 0; i < sandboxBodies_.size(); ++i) {
        const SandboxBody& b = sandboxBodies_[i];
        if (b.burning || b.assetId == kInvalidAssetId) continue;
        const AssetRecord* rec = assets_.findAsset(b.assetId);
        if (rec == nullptr) continue;
        if (!isBurnableFireMaterial(rec->name)) continue;
        const float d = glm::distance(glm::vec3(b.current[3]), pos);
        if (d < bestDist) {
            bestDist = d;
            best = static_cast<int>(i);
        }
    }
    if (best < 0) {
        std::printf("[fire] ignite: no burnable body within %.1f m of (%.2f %.2f %.2f)\n",
            static_cast<double>(maxDist), static_cast<double>(pos.x), static_cast<double>(pos.y),
            static_cast<double>(pos.z));
        return 0;
    }
    SandboxBody& b = sandboxBodies_[static_cast<size_t>(best)];
    b.burning = true;
    b.burnTime = 0.0f;
    b.burnFuel = 1.0f;
    b.burnChar = 0.0f;
    b.burnNextMilestone = 1;
    const AssetRecord* rec = assets_.findAsset(b.assetId);
    std::printf("[fire] ignited body %d '%s' at (%.2f %.2f %.2f) fuel=1.00 burn=%.1fs\n", best,
        rec ? rec->name.c_str() : "body", static_cast<double>(b.current[3].x),
        static_cast<double>(b.current[3].y), static_cast<double>(b.current[3].z),
        static_cast<double>(std::max(settings_.fireBurnSeconds, 0.5f)));
    return 1;
}

int MeshletRenderer::sandboxCutGroundPosts() {
    if (!sandboxActive_ || !physicsActive_) return 0;
    int cut = 0;
    for (int pass = 0; pass < 8; ++pass) {
        int target = -1;
        for (size_t i = 0; i < sandboxBodies_.size(); ++i) {
            const SandboxBody& b = sandboxBodies_[i];
            if (!b.anchored) continue;
            const AssetRecord* rec = assets_.findAsset(b.assetId);
            if (rec == nullptr || rec->name.find("timber_beam") == std::string::npos) continue;
            glm::vec3 ax = glm::vec3(b.current[0]);
            if (glm::dot(ax, ax) < 1e-6f) continue;
            ax = glm::normalize(ax);
            if (std::fabs(ax.y) < 0.9f) continue;
            if (b.current[3].y > 2.6f || b.current[3].y < 0.2f) continue;
            target = static_cast<int>(i);
            break;
        }
        if (target < 0) break;
        const glm::vec3 pos(sandboxBodies_[static_cast<size_t>(target)].current[3]);
        const glm::vec3 dir(0.0f, 0.0f, 1.0f);
        const glm::vec3 origin(pos.x, pos.y, pos.z - 1.4f);
        const int savedHits = settings_.pickaxeHitsToBreak;
        settings_.pickaxeHitsToBreak = 1;
        sandboxPickaxeAt(origin, dir, 2.8f);
        settings_.pickaxeHitsToBreak = savedHits;
        ++cut;
    }
    std::printf("[cutposts] cut %d ground-floor post(s)\n", cut);
    return cut;
}

int MeshletRenderer::sandboxValidateMaterialProfiles() {
    if (!sandboxActive_) return 0;
    struct Rep {
        const char* name;
        BreakMaterial expected;
        float rayYOffset;
    };
    static const Rep reps[] = {
        {"modular_fort_01_wall_thick_straight_01", BreakMaterial::AshlarBlock, 0.0f},
        {"brick_wall", BreakMaterial::Brick, 0.1875f},
        {"cobble_slab", BreakMaterial::CobblePaving, 0.0f},
        {"timber_beam", BreakMaterial::TimberBeam, 0.0f},
        {"wooden_door", BreakMaterial::PlankDoor, 0.0f},
        {"plaster_wall", BreakMaterial::PlasterInfill, 0.0f},
        {"thatch_roof", BreakMaterial::Thatch, 0.78f},
        {"roof_slope", BreakMaterial::SlateTile, 0.78f},
        {"large_iron_gate_left_door", BreakMaterial::Iron, -1.0f},
        {"glass_pane", BreakMaterial::Glass, 0.0f},
    };
    const int total = static_cast<int>(sizeof(reps) / sizeof(reps[0]));
    int passed = 0;
    int broken = 0;
    for (const Rep& rep : reps) {
        const BreakMaterial got = classifyBreakMaterial(rep.name);
        const BreakProfile& profile = breakProfileFor(got);
        const bool classOk = got == rep.expected && profile.material == rep.expected &&
            profile.chipCount > 0;
        bool breakOk = false;
        int target = -1;
        for (size_t i = 0; i < sandboxBodies_.size(); ++i) {
            const SandboxBody& b = sandboxBodies_[i];
            if (!b.anchored) continue;
            const AssetRecord* rec = assets_.findAsset(b.assetId);
            if (rec != nullptr && rec->name == rep.name) {
                target = static_cast<int>(i);
                break;
            }
        }
        if (target >= 0) {
            const SandboxBody& tb = sandboxBodies_[static_cast<size_t>(target)];
            const glm::vec3 pos(tb.current[3]);
            const std::string repName(rep.name);
            const bool alongX = repName.find("modular_fort") != std::string::npos;
            const float lateral = (repName == "brick_wall") ? 0.25f : 0.0f;
            const glm::vec3 dir = alongX ? glm::vec3(1.0f, 0.0f, 0.0f) : glm::vec3(0.0f, 0.0f, 1.0f);
            const float halfAlong = alongX ? tb.halfExtents.x : tb.halfExtents.z;
            glm::vec3 origin = pos - dir * (halfAlong + 2.0f);
            origin.y += rep.rayYOffset;
            if (alongX) origin.z += lateral; else origin.x += lateral;
            auto stillAnchored = [&]() {
                for (const SandboxBody& b : sandboxBodies_) {
                    if (!b.anchored) continue;
                    const AssetRecord* rec = assets_.findAsset(b.assetId);
                    if (rec != nullptr && rec->name == rep.name) return true;
                }
                return false;
            };
            const int savedHits = settings_.pickaxeHitsToBreak;
            settings_.pickaxeHitsToBreak = 1;
            for (int attempt = 0; attempt < 2 && stillAnchored(); ++attempt) {
                sandboxPickaxeAt(origin, dir, halfAlong + 5.0f);
            }
            settings_.pickaxeHitsToBreak = savedHits;
            breakOk = !stillAnchored();
            if (breakOk) ++broken;
        }
        if (classOk && breakOk) ++passed;
        std::printf("[materials] %s classify=%s expected=%s profile=%s chips=%d broken=%d -> %s\n",
            rep.name, breakMaterialName(got), breakMaterialName(rep.expected), profile.name,
            profile.chipCount, breakOk ? 1 : 0, (classOk && breakOk) ? "PASS" : "FAIL");
    }
    const bool all = passed == total;
    std::printf("[materials] ten profiles validated=%d/%d broken=%d/%d -> %s\n",
        passed, total, broken, total, all ? "PASS" : "FAIL");
    return passed;
}

bool MeshletRenderer::sandboxGetBodyTransform(uint32_t bodyIndex, glm::mat4& outTransform) const {
    if (bodyIndex >= sandboxBodies_.size()) return false;
    outTransform = sandboxBodies_[bodyIndex].current;
    return true;
}

AssetID MeshletRenderer::sandboxBodyAssetId(uint32_t bodyIndex) const {
    if (bodyIndex >= sandboxBodies_.size()) return kInvalidAssetId;
    return sandboxBodies_[bodyIndex].assetId;
}

MeshletRenderer::SandboxLodAudit MeshletRenderer::sandboxAuditFloraLod() const {
    SandboxLodAudit out;
    const float lodScale = std::clamp(settings_.lodDistanceScale, 0.15f, 10.0f);
    bool ok = true;
    for (const SandboxBody& body : sandboxBodies_) {
        if (body.hiddenByFracturePreview) continue;
        const AssetRecord* rec = assets_.findAsset(body.assetId);
        if (rec == nullptr) continue;
        if (classifyAssetForWorldgen(rec->name, rec->meta) != AssetPlacementClass::Flora) continue;
        const bool tree = assetIsTreeFlora(rec->name);
        if (tree) {
            ++out.treeCount;
            if (body.lodInstanceCount > 1u && body.lodParams.x < 90.0f * lodScale - 0.01f) ok = false;
            if (body.lodInstanceCount > 2u && body.lodParams.y < 220.0f * lodScale - 0.01f) ok = false;
            continue;
        }
        const MeshAsset* baseMesh = assets_.findMesh(body.mesh);
        float maxExt = 1.0f;
        if (baseMesh != nullptr) {
            const glm::vec3 ext = baseMesh->boundsMax - baseMesh->boundsMin;
            maxExt = std::max(ext.x, std::max(ext.y, ext.z));
        }
        if (maxExt > 3.0f) continue;
        if (out.floraCount == 0) {
            out.minFloraCull = body.drawCullDistance;
            out.minFloraTlas = body.tlasCullDistance;
        } else {
            out.minFloraCull = std::min(out.minFloraCull, body.drawCullDistance);
            out.minFloraTlas = std::min(out.minFloraTlas, body.tlasCullDistance);
        }
        ++out.floraCount;
        if (body.drawCullDistance < 300.0f * lodScale - 0.01f) ok = false;
        if (body.tlasCullDistance < 150.0f * lodScale - 0.01f) ok = false;
        if (body.lodInstanceCount > 1u) {
            out.minFloraD1 = out.lodFloraCount == 0 ? body.lodParams.x
                : std::min(out.minFloraD1, body.lodParams.x);
            ++out.lodFloraCount;
            if (body.lodParams.x < 140.0f * lodScale - 0.01f) ok = false;
            if (body.lodInstanceCount > 2u) {
                out.minFloraD2 = out.minFloraD2 <= 0.0f ? body.lodParams.y
                    : std::min(out.minFloraD2, body.lodParams.y);
                if (body.lodParams.y < 300.0f * lodScale - 0.01f) ok = false;
            }
        }
    }
    out.ok = ok && out.floraCount > 0;
    return out;
}

bool MeshletRenderer::sandboxSetBodyTransform(uint32_t bodyIndex, const glm::mat4& transform,
                                              bool conformTerrain) {
    if (!sandboxActive_ || bodyIndex >= sandboxBodies_.size()) return false;
    SandboxBody& body = sandboxBodies_[bodyIndex];
    const AssetRecord* rec = assets_.findAsset(body.assetId);
    const MeshAsset* mesh = (rec != nullptr) ? assets_.findMesh(rec->mesh) : nullptr;
    if (rec == nullptr || mesh == nullptr) return false;
    const glm::mat4 oldTransform = body.current;
    body.current = transform;
    body.previous = transform;
    if (physicsActive_ && body.anchored) {
        if (body.staticIndex >= 0) {
            physics_.removeStaticBodyByIndex(body.staticIndex);
            body.staticIndex = -1;
        }
        std::string err;
        physics_.registerStaticShape(mesh->handle, mesh->vertices.data(),
            static_cast<uint32_t>(mesh->vertices.size()), mesh->indices.data(),
            static_cast<uint32_t>(mesh->indices.size()));
        body.staticIndex = physics_.addStaticBody(mesh->handle, transform, rec->meta.friction,
            rec->meta.restitution, err);
        if (body.staticIndex < 0) {
            std::fprintf(stderr, "[edit] static body transform failed: %s\n", err.c_str());
        }
    }
    if (!propagatingPrefab_ && body.prefabSourceId != 0 &&
        body.prefabSourceId == body.persistentId) {
        const glm::mat4 delta = transform * glm::inverse(oldTransform);
        int propagated = 0;
        propagatingPrefab_ = true;
        for (size_t ci = 0; ci < sandboxBodies_.size(); ++ci) {
            if (ci == bodyIndex) continue;
            if (sandboxBodies_[ci].prefabSourceId != body.persistentId) continue;
            const glm::mat4 newCopy = delta * sandboxBodies_[ci].current;
            sandboxSetBodyTransform(static_cast<uint32_t>(ci), newCopy, false);
            ++propagated;
        }
        propagatingPrefab_ = false;
        if (propagated > 0) {
            std::printf("[prefab] delta propagated to %d copies of root id=%llu\n", propagated,
                static_cast<unsigned long long>(body.persistentId));
        }
    }
    rebuildSandboxRenderGeometry();
    updateSandboxInstancesAndTlas();
    if (conformTerrain && settings_.autoConformTerrain && pieceConformsToTerrain(*rec)) {
        applyConformPad(transform, mesh->boundsMin, mesh->boundsMax);
    }
    return true;
}

int MeshletRenderer::sandboxBodyHealth(uint32_t bodyIndex) const {
    if (bodyIndex >= sandboxBodies_.size()) return 0;
    return sandboxBodies_[bodyIndex].health;
}

bool MeshletRenderer::sandboxApplyTerrainTool(const glm::vec3& hitPos, const glm::vec3& hitNormal) {
    if (!sandboxActive_) return false;
    (void)hitNormal;
    const std::string& tool = settings_.terrainTool;
    const float radius = std::clamp(settings_.terrainBrushRadius, 0.25f, 24.0f);
    const float strength = std::clamp(settings_.terrainBrushStrength, 0.05f, 1.0f);
    const float falloff = std::clamp(settings_.terrainBrushFalloff, 0.0f, 1.0f);
    const float depth = std::clamp(settings_.earthDepth, 0.5f, 20.0f) * strength;
    const float bedrock = settings_.hardBedrock ? settings_.bedrockY : -1e6f;
    const std::string& shape = settings_.terrainBrushShape;
    if (tool == "paint") {
        const std::string& mat = settings_.terrainPaintMaterial;
        auto has = [&mat](const char* token) { return mat.find(token) != std::string::npos; };
        int layer = 0;
        if (has("cliff") || has("mossy") || has("rock_wall") || has("rock_face")) layer = 1;
        else if (has("grass") || has("aerial")) layer = 2;
        else if (has("mud") || has("dirt") || has("sand") || has("forest") || has("forrest")) layer = 3;
        CsgOp op;
        op.type = CsgOpType::PaintLayer;
        op.center = hitPos;
        op.radius = std::max(radius, 0.25f);
        op.layer = layer;
        op.strength = 0.35f + 0.65f * strength;
        const bool ok = applyCsgOpRecorded(op);
        if (ok) {
            std::printf("[terrain] material paint %s -> layer %d weight %.2f r=%.2f at (%.2f %.2f %.2f)\n",
                mat.c_str(), layer, static_cast<double>(op.strength),
                static_cast<double>(op.radius), static_cast<double>(hitPos.x),
                static_cast<double>(hitPos.y), static_cast<double>(hitPos.z));
        }
        return ok;
    }
    if (tool == "carve") {
        const float digBottom = std::max(hitPos.y - depth, bedrock);
        if (digBottom >= hitPos.y - 0.02f) {
            std::printf("[terrain] dig clamped at bedrock %.2f m (surface %.2f m)\n",
                static_cast<double>(bedrock), static_cast<double>(hitPos.y));
            return false;
        }
        if (shape == "box") {
            CsgOp op;
            op.type = CsgOpType::CarveBox;
            op.bmin = glm::vec3(hitPos.x - radius, digBottom, hitPos.z - radius);
            op.bmax = glm::vec3(hitPos.x + radius, hitPos.y + 0.35f, hitPos.z + radius);
            const bool ok = applyCsgOpRecorded(op);
            if (ok) {
                std::printf("[terrain] dig box depth=%.2f bottom=%.2f dirty=%zu\n",
                    static_cast<double>(depth), static_cast<double>(digBottom),
                    sdfWorld_.dirtyChunks().size());
            }
            return ok;
        }
        float r = std::min(radius, std::max(depth * 0.5f + 0.2f, radius * 0.5f));
        float cy = digBottom + r;
        const float topLimit = hitPos.y + 0.25f - r * 0.2f;
        if (cy > topLimit) cy = topLimit;
        cy = std::max(cy, bedrock + r);
        CsgOp op;
        op.type = CsgOpType::CarveSphere;
        op.center = glm::vec3(hitPos.x, cy, hitPos.z);
        op.radius = r;
        const bool ok = applyCsgOpRecorded(op);
        if (ok) {
            std::printf("[terrain] dig %s depth=%.2f bottom=%.2f (bedrock %.2f) dirty=%zu\n",
                shape.c_str(), static_cast<double>(depth), static_cast<double>(digBottom),
                static_cast<double>(bedrock), sdfWorld_.dirtyChunks().size());
        }
        return ok;
    }
    if (tool == "raise") {
        CsgOp op;
        op.type = CsgOpType::AddSphere;
        op.radius = radius * (0.5f + 0.5f * strength);
        op.center = glm::vec3(hitPos.x, hitPos.y + 0.2f * radius * strength, hitPos.z);
        const bool ok = applyCsgOpRecorded(op);
        if (ok) {
            std::printf("[terrain] raise radius=%.2f dirty=%zu\n",
                static_cast<double>(op.radius), sdfWorld_.dirtyChunks().size());
        }
        return ok;
    }
    if (tool == "flatten") {
        CsgOp op;
        op.type = CsgOpType::FlattenPad;
        op.center = glm::vec3(hitPos.x, hitPos.y, hitPos.z);
        op.radius = std::max(0.05f, radius * (0.25f + 0.75f * falloff));
        op.bmin = glm::vec3(hitPos.x - radius, hitPos.y, hitPos.z - radius);
        op.bmax = glm::vec3(hitPos.x + radius, hitPos.y, hitPos.z + radius);
        const bool ok = applyCsgOpRecorded(op);
        if (ok) {
            std::printf("[terrain] flatten at y=%.2f radius=%.2f dirty=%zu\n",
                static_cast<double>(hitPos.y), static_cast<double>(radius),
                sdfWorld_.dirtyChunks().size());
        }
        return ok;
    }
    if (tool == "smooth") {
        float sum = 0.0f;
        int n = 0;
        const float r = radius;
        for (int ix = -1; ix <= 1; ++ix) {
            for (int iz = -1; iz <= 1; ++iz) {
                sum += sandboxTerrainHeightAt(hitPos.x + static_cast<float>(ix) * r * 0.6f,
                    hitPos.z + static_cast<float>(iz) * r * 0.6f);
                ++n;
            }
        }
        const float avg = (n > 0) ? sum / static_cast<float>(n) : hitPos.y;
        const float padY = hitPos.y + (avg - hitPos.y) * strength;
        CsgOp op;
        op.type = CsgOpType::FlattenPad;
        op.center = glm::vec3(hitPos.x, padY, hitPos.z);
        op.radius = std::max(0.1f, r * (0.8f + falloff));
        op.bmin = glm::vec3(hitPos.x - r * 0.75f, padY, hitPos.z - r * 0.75f);
        op.bmax = glm::vec3(hitPos.x + r * 0.75f, padY, hitPos.z + r * 0.75f);
        const bool ok = applyCsgOpRecorded(op);
        if (ok) {
            std::printf("[terrain] smooth to y=%.2f dirty=%zu\n", static_cast<double>(padY),
                sdfWorld_.dirtyChunks().size());
        }
        return ok;
    }
    return false;
}

int MeshletRenderer::spawnFractureShards(const std::string& assetName, const glm::mat4& parentXf,
                                        const glm::vec3& hitPos, const glm::vec3& dir, float impulse) {
    if (!sandboxActive_) return 0;
    const std::string prefix = "scan_fractured_" + assetName + "_shard_";
    int count = 0;
    uint32_t rng = 0x9E3779B9u;
    for (const auto& entry : sandboxPalette_) {
        if (entry.first.rfind(prefix, 0) != 0) continue;
        const AssetRecord* rec = assets_.findAsset(entry.second);
        if (rec == nullptr) continue;
        const MeshAsset* mesh = assets_.findMesh(rec->mesh);
        if (mesh == nullptr) continue;
        // Loaded meshes are recentred; restore the shard's raw parent-space
        // offset so pieces assemble at the original prop's location.
        const glm::mat4 shardXf = parentXf *
            glm::translate(glm::mat4(1.0f), mesh->centerOffset);
        SandboxBody b = makeSandboxBody(*rec, *mesh, shardXf, false, false);
        b.persistentId = nextPersistentId_++;
        b.isRubble = true;
        b.rubbleSeq = ++rubbleSeqCounter_;
        const glm::vec3 centerW(parentXf * glm::vec4(mesh->centerOffset, 1.0f));
        glm::vec3 away = centerW - hitPos;
        away.y += 0.20f;
        if (glm::dot(away, away) < 1e-4f) away = glm::vec3(dir.x, 0.4f, dir.z);
        away = glm::normalize(away);
        rng = rng * 1664525u + 1013904223u;
        const float rv = static_cast<float>((rng >> 8u) & 0xFFFFu) / 65536.0f;
        const float speed = impulse * (0.45f + 0.55f * rv);
        b.awake = true;
        b.sleeping = false;
        b.anchored = false;
        b.linearVelocity = away * speed + glm::vec3(0.0f, 0.45f * speed, 0.0f);
        b.angularVelocity = glm::vec3((rv - 0.5f) * 4.0f, (rv - 0.25f) * 3.0f,
            (0.5f - rv) * 3.5f);
        if (physicsActive_) {
            SandboxPhysicsBodyDesc desc;
            desc.assetId = b.assetId;
            desc.colliderType = ColliderType::Box;
            desc.mass = std::max(rec->meta.mass, 0.5f);
            desc.friction = rec->meta.friction;
            desc.restitution = rec->meta.restitution;
            desc.transform = shardXf;
            desc.halfExtents = b.halfExtents;
            desc.linearVelocity = b.linearVelocity;
            desc.angularVelocity = b.angularVelocity;
            std::string err;
            const int pidx = physics_.addBody(desc, err);
            if (pidx >= 0) b.physicsIndex = pidx;
            else std::fprintf(stderr, "[fracture] shard body failed: %s\n", err.c_str());
        }
        sandboxBodies_.push_back(b);
        ++count;
    }
    if (count > 0) destructDirty_ = true;
    return count;
}

static bool fracturePointInsideMesh(const MeshAsset& mesh, const glm::vec3& p) {
    const glm::vec3 rayDir(1.0f, 0.000137f, 0.000271f);
    int hits = 0;
    for (size_t t = 0; t + 2u < mesh.indices.size(); t += 3u) {
        const Vertex& va = mesh.vertices[mesh.indices[t]];
        const Vertex& vb = mesh.vertices[mesh.indices[t + 1u]];
        const Vertex& vc = mesh.vertices[mesh.indices[t + 2u]];
        const glm::vec3 a(va.position[0], va.position[1], va.position[2]);
        const glm::vec3 b(vb.position[0], vb.position[1], vb.position[2]);
        const glm::vec3 c(vc.position[0], vc.position[1], vc.position[2]);
        const glm::vec3 e1 = b - a;
        const glm::vec3 e2 = c - a;
        const glm::vec3 pv = glm::cross(rayDir, e2);
        const float det = glm::dot(e1, pv);
        if (std::fabs(det) < 1e-9f) continue;
        const float inv = 1.0f / det;
        const glm::vec3 tv = p - a;
        const float u = glm::dot(tv, pv) * inv;
        if (u < 0.0f || u > 1.0f) continue;
        const glm::vec3 qv = glm::cross(tv, e1);
        const float v = glm::dot(rayDir, qv) * inv;
        if (v < 0.0f || u + v > 1.0f) continue;
        const float dist = glm::dot(e2, qv) * inv;
        if (dist > 1e-4f) ++hits;
    }
    return (hits & 1) != 0;
}

int MeshletRenderer::spawnProceduralFractureChunks(const AssetRecord& rec, const MeshAsset& mesh,
    const SandboxBody& body, const glm::vec3& hitPos, const glm::vec3& dir, float impulse) {
    if (!sandboxActive_) return 0;
    const FractureLayout lay = computeFractureLayout(rec.name, rec.meta.supportTag,
        rec.meta.mass, mesh, body.fractureMaterial, body.fractureDensity);
    const BreakProfile& profile = *lay.profile;
    const uint32_t chunkMat = lay.chunkMat;
    const AssetID chunkAid = fractureChunkAssetByMat_[chunkMat];
    const AssetRecord* chunkRec = assets_.findAsset(chunkAid);
    if (chunkRec == nullptr) return 0;
    const MeshAsset* chunkMesh = assets_.findMesh(chunkRec->mesh);
    if (chunkMesh == nullptr) return 0;
    const glm::vec3 meshSize = glm::max(chunkMesh->boundsMax - chunkMesh->boundsMin,
        glm::vec3(0.001f));
    const glm::ivec3 n = lay.grid;
    const glm::vec3 csize = lay.cellSize;
    const float shrinkBase = lay.shrinkBase;
    uint32_t hash = static_cast<uint32_t>(body.persistentId) * 2654435761u ^
        (body.fractureSeed != 0u ? body.fractureSeed * 2246822519u
                                 : static_cast<uint32_t>(frameCounter_) * 40503u) ^ 0x5bd1e995u;
    auto rand01 = [&]() {
        hash = hash * 747796405u + 2891336453u;
        const uint32_t word = ((hash >> ((hash >> 28u) + 4u)) ^ hash) * 277803737u;
        return static_cast<float>((word >> 22u) ^ word) * 2.3283064365386963e-10f;
    };
    const float perChunkMass = lay.perChunkMass;
    // Copy the per-body fracture state before spawning: chunk push_backs reallocate
    // sandboxBodies_ and would invalidate the body reference inside the loops.
    const uint64_t lockBits = body.fractureLockBits;
    const std::vector<uint8_t> strongCells = body.fractureStrong;
    const std::vector<uint8_t> denseCells = body.fractureDense;
    const float bodyDensity = body.fractureDensity;
    const uint32_t bodySeed = body.fractureSeed;
    const glm::mat4 parentXf = body.current;
    const glm::vec3 parentCenterWorld = glm::vec3(parentXf *
        glm::vec4((mesh.boundsMin + mesh.boundsMax) * 0.5f, 1.0f));
    int spawned = 0;
    int insideCount = 0;
    int lockedCount = 0;
    int strongCount = 0;
    int denseCount = 0;
    for (int iz = 0; iz < n.z; ++iz) {
        for (int iy = 0; iy < n.y; ++iy) {
            for (int ix = 0; ix < n.x; ++ix) {
                const glm::vec3 localCenter = mesh.boundsMin + glm::vec3(
                    (static_cast<float>(ix) + 0.5f) * csize.x,
                    (static_cast<float>(iy) + 0.5f) * csize.y,
                    (static_cast<float>(iz) + 0.5f) * csize.z);
                if (!fracturePointInsideMesh(mesh, localCenter)) continue;
                ++insideCount;
                const int cellIdx = (iz * n.y + iy) * n.x + ix;
                const bool cellLocked = cellIdx < 64 &&
                    ((lockBits >> cellIdx) & 1ull) != 0;
                const bool cellStrong = static_cast<size_t>(cellIdx) < strongCells.size() &&
                    strongCells[static_cast<size_t>(cellIdx)] != 0;
                if (cellLocked) ++lockedCount;
                if (cellStrong) ++strongCount;
                const bool cellDense = static_cast<size_t>(cellIdx) < denseCells.size() &&
                    denseCells[static_cast<size_t>(cellIdx)] != 0;
                const bool denseSplit = cellDense && !cellLocked;
                if (denseSplit) ++denseCount;
                // Dense cells split in two along the cell's longest local axis.
                int splitAxis = 0;
                if (csize.y >= csize.x && csize.y >= csize.z) splitAxis = 1;
                else if (csize.z >= csize.x && csize.z >= csize.y) splitAxis = 2;
                const int subCount = denseSplit ? 2 : 1;
                for (int sub = 0; sub < subCount; ++sub) {
                    if (sandboxBodies_.size() >= kMaxSandboxBodies) break;
                    glm::vec3 subCenter = localCenter;
                    glm::vec3 subSize = csize;
                    if (denseSplit) {
                        subSize[splitAxis] = csize[splitAxis] * 0.5f;
                        subCenter[splitAxis] = localCenter[splitAxis] +
                            (sub == 0 ? -0.25f : 0.25f) * csize[splitAxis];
                    }
                    const float r0 = rand01();
                    const float r1 = rand01();
                    const float r2 = rand01();
                    const float r3 = rand01();
                    const glm::vec3 jitter = cellLocked ? glm::vec3(0.0f)
                        : glm::vec3((r0 - 0.5f) * 0.06f * subSize.x,
                            (r1 - 0.5f) * 0.06f * subSize.y, (r2 - 0.5f) * 0.06f * subSize.z);
                    const glm::vec3 localPos = subCenter + jitter;
                    const float shrinkR = rand01();
                    const glm::vec3 csz = subSize * (cellLocked ? 1.0f : (shrinkBase + 0.05f * shrinkR));
                    const glm::vec3 axis = glm::normalize(glm::vec3(rand01() - 0.5f,
                        rand01() - 0.5f, rand01() - 0.5f) + glm::vec3(0.001f, 0.001f, 0.002f));
                    const float angleR = rand01();
                    const float angle = cellLocked ? 0.0f : (angleR - 0.5f) * 0.16f;
                    const glm::mat4 localXf = glm::translate(glm::mat4(1.0f), localPos) *
                        glm::rotate(glm::mat4(1.0f), angle, axis) *
                        glm::scale(glm::mat4(1.0f), csz / meshSize);
                    const glm::mat4 model = parentXf * localXf;
                    SandboxBody chunk;
                    chunk.persistentId = nextPersistentId_++;
                    chunk.assetId = chunkRec->id;
                    chunk.mesh = chunkRec->mesh;
                    chunk.blasKey = chunkMesh->blasKey;
                    chunk.materialIndex = chunkMat;
                    chunk.health = -1;
                    chunk.current = model;
                    chunk.previous = model;
                    chunk.halfExtents = meshSize * 0.5f;
                    chunk.anchored = cellLocked;
                    chunk.locked = cellLocked;
                    chunk.awake = !cellLocked;
                    chunk.sleeping = cellLocked;
                    chunk.isRubble = !cellLocked;
                    chunk.rubbleSeq = cellLocked ? 0 : ++rubbleSeqCounter_;
                    if (physicsActive_ && !cellLocked) {
                        SandboxPhysicsBodyDesc desc;
                        desc.assetId = chunkRec->id;
                        desc.colliderType = ColliderType::Box;
                        desc.mass = perChunkMass * (cellStrong ? 2.0f : 1.0f) *
                            (denseSplit ? 0.5f : 1.0f);
                        desc.friction = rec.meta.friction;
                        desc.restitution = std::max(rec.meta.restitution, 0.08f);
                        desc.transform = model;
                        desc.halfExtents = meshSize * 0.5f;
                        const glm::vec3 worldCenter(model[3]);
                        glm::vec3 away = worldCenter - parentCenterWorld;
                        away.y *= 0.25f;
                        const float awayLen = glm::length(away);
                        away = (awayLen > 1e-4f) ? (away / awayLen) : glm::vec3(0.0f, 0.0f, 1.0f);
                        const float burst =
                            std::clamp(1.3f + 0.35f * impulse, 1.3f, 3.0f) * (cellStrong ? 0.45f : 1.0f);
                        const glm::vec3 kick = away * (0.7f + 0.7f * rand01()) +
                            glm::vec3(dir.x, 0.0f, dir.z) * (0.45f + 0.5f * rand01()) +
                            glm::vec3(0.0f, 0.12f + 0.4f * r3, 0.0f);
                        desc.linearVelocity = kick * burst;
                        const glm::vec3 spinAxis = glm::normalize(glm::vec3(
                            rand01() - 0.5f, rand01() - 0.5f, rand01() - 0.5f) +
                            glm::vec3(0.01f, 0.02f, 0.03f));
                        desc.angularVelocity =
                            spinAxis * (4.0f + 6.0f * rand01()) * (cellStrong ? 0.4f : 1.0f);
                        std::string err;
                        const int pidx = physics_.addBody(desc, err);
                        if (pidx >= 0) {
                            chunk.physicsIndex = pidx;
                        } else {
                            std::fprintf(stderr, "[fracture] chunk body failed: %s\n", err.c_str());
                        }
                    }
                    sandboxBodies_.push_back(chunk);
                    ++spawned;
                }
            }
        }
    }
    std::printf("[fracture] %s -> %d chunks (grid %dx%dx%d, inside %d, locked %d, strong %d, dense %d) profile=%s mat=%u density=%.2f seed=%u\n",
        rec.name.c_str(), spawned, n.x, n.y, n.z, insideCount, lockedCount, strongCount, denseCount,
        profile.name, chunkMat, static_cast<double>(bodyDensity), bodySeed);
    return spawned;
}

namespace {

float bondStrengthFor(const std::string& name, const std::string& supportTag) {
    switch (classifyBreakMaterial(name, supportTag)) {
        case BreakMaterial::TimberBeam:
        case BreakMaterial::PlankDoor: return 0.72f;
        case BreakMaterial::Thatch: return 0.50f;
        case BreakMaterial::SlateTile: return 0.62f;
        case BreakMaterial::CobblePaving: return 1.12f;
        case BreakMaterial::Brick: return 0.95f;
        case BreakMaterial::PlasterInfill: return 0.58f;
        case BreakMaterial::Glass: return 0.35f;
        case BreakMaterial::Iron: return 2.0f;
        case BreakMaterial::AshlarBlock: return 1.05f;
        default: return 0.90f;
    }
}

uint32_t brokenMaterialFor(const std::string& name, const std::string& supportTag) {
    switch (classifyBreakMaterial(name, supportTag)) {
        case BreakMaterial::TimberBeam:
        case BreakMaterial::PlankDoor:
        case BreakMaterial::Thatch: return 13u; // splintered raw wood
        case BreakMaterial::CobblePaving: return 14u; // exposed earth/rubble
        default: return 12u; // broken masonry
    }
}

bool isMonolithicStructureAsset(const AssetRecord& rec, const MeshAsset* mesh) {
    // Procedural kit (3000s) and Phase 4 building kit (4200s) are chunk-fractured
    // by the legacy per-asset path; only imported monolithic packs (5000+) are
    // local crack cutout targets.
    if (rec.id >= 2000u && rec.id < 5000u) return false;
    const std::string n = lowerStr(rec.name);
    if (n.find("shard") != std::string::npos) return false;
    if (n.find("gothic") != std::string::npos || n.find("cathedral") != std::string::npos ||
        n.find("library") != std::string::npos || n.find("great_hall") != std::string::npos ||
        n.find("palace") != std::string::npos || n.find("dungeon") != std::string::npos) {
        return true;
    }
    if (mesh == nullptr) return false;
    const glm::vec3 ext = mesh->boundsMax - mesh->boundsMin;
    const float maxExt = std::max(ext.x, std::max(ext.y, ext.z));
    return maxExt > 6.0f && (rec.meta.supportTag == "structure" ||
        rec.meta.supportTag == "foundation");
}

bool isKitStructuralRecord(const AssetRecord& rec) {
    if (rec.id < 3001u || rec.id > 3022u) return false; // procedural medieval kit only
    if (rec.id == 3011u) return false; // cobble_slab keeps its 2-hit courtyard path
    return rec.meta.supportTag == "structure" || rec.meta.supportTag == "foundation" ||
        rec.meta.supportTag == "roof";
}

} // namespace

void MeshletRenderer::rebuildDestructibleStructures() {
    destructGraphs_.clear();
    destructGraphNames_.clear();
    destructGraphRest_.clear();
    destructGraphDynamic_.clear();
    destructGraphGroupIds_.clear();
    for (SandboxBody& body : sandboxBodies_) {
        body.destructEntity = -1;
        body.destructChunk = -1;
    }
    struct Candidate {
        size_t bodyIndex = 0;
        int kind = 0; // 0 kit, 1 sliced, 2 shard, 3 monolithic/prop
        std::string key;
    };
    std::vector<Candidate> candidates;
    for (size_t bi = 0; bi < sandboxBodies_.size(); ++bi) {
        SandboxBody& body = sandboxBodies_[bi];
        const AssetRecord* rec = assets_.findAsset(body.assetId);
        if (rec == nullptr) continue;
        const MeshAsset* mesh = assets_.findMesh(rec->mesh);
        if (mesh == nullptr || mesh->indices.empty()) continue;
        if (isSkinnedMeshHandle(body.mesh) || body.noTlas || body.runtimeActor) continue;
        const std::string lower = lowerStr(rec->name);
        if (!rec->meta.slicedScanId.empty()) {
            if (!body.anchored) continue;
            const glm::vec3 origin = glm::vec3(body.current[3]) -
                glm::mat3(body.current) * mesh->centerOffset;
            char key[160];
            std::snprintf(key, sizeof(key), "sliced:%s:%.2f,%.2f,%.2f",
                rec->meta.slicedScanId.c_str(), static_cast<double>(origin.x),
                static_cast<double>(origin.y), static_cast<double>(origin.z));
            candidates.push_back({bi, 1, key});
        } else if (lower.find("_shard_") != std::string::npos) {
            const size_t pos = lower.find("_shard_");
            const glm::vec3 origin = glm::vec3(body.current[3]) -
                glm::mat3(body.current) * mesh->centerOffset;
            char key[192];
            std::snprintf(key, sizeof(key), "shard:%s:%.2f,%.2f,%.2f",
                lower.substr(0, pos).c_str(), static_cast<double>(origin.x),
                static_cast<double>(origin.y), static_cast<double>(origin.z));
            candidates.push_back({bi, 2, key});
        } else if (isKitStructuralRecord(*rec)) {
            if (!body.anchored) continue;
            candidates.push_back({bi, 0, std::string()});
        } else if (isMonolithicStructureAsset(*rec, mesh) || rec->meta.destructible) {
            if (!body.anchored) continue;
            // Large structures are monolithic crack targets; destructible props
            // keep their legacy final break but need local crack stamps too.
            candidates.push_back({bi, 3, std::string()});
        }
    }
    // Rotation-aware world AABB half extents: yawed walls have their thickness
    // along a different axis than the local mesh bounds.
    auto worldHalfOf = [](const SandboxBody& b) {
        const glm::mat3 rm(b.current);
        glm::vec3 wh(0.0f);
        for (int ax = 0; ax < 3; ++ax) {
            wh[ax] = std::fabs(rm[0][ax]) * b.halfExtents.x +
                std::fabs(rm[1][ax]) * b.halfExtents.y +
                std::fabs(rm[2][ax]) * b.halfExtents.z;
        }
        return wh;
    };
    std::map<std::string, std::vector<size_t>> groups;
    std::map<std::string, int> groupKinds;
    std::vector<size_t> kitIdx;
    for (const Candidate& c : candidates) {
        if (c.kind == 0) { kitIdx.push_back(c.bodyIndex); continue; }
        if (c.kind == 1 || c.kind == 2) {
            groups[c.key].push_back(c.bodyIndex);
            groupKinds[c.key] = c.kind;
        } else {
            char key[64];
            std::snprintf(key, sizeof(key), "solo:%zu", c.bodyIndex);
            groups[key].push_back(c.bodyIndex);
            groupKinds[key] = 3;
        }
    }
    // Kit structures: pieces explicitly authored into the same named group
    // (cathedral/keep assembly) are bonded into one connected chunk graph.
    // Ungrouped kit pieces stay standalone legacy-fracture props.
    {
        std::vector<size_t> grouped;
        for (size_t bi : kitIdx) {
            if (sandboxBodies_[bi].group.empty()) {
                char key[64];
                std::snprintf(key, sizeof(key), "solo_kit:%zu", bi);
                groups[key].push_back(bi);
                groupKinds[key] = 0;
            } else {
                grouped.push_back(bi);
            }
        }
        const size_t n = grouped.size();
        std::vector<int> parent(n);
        for (size_t i = 0; i < n; ++i) parent[i] = static_cast<int>(i);
        auto find = [&](int x) {
            while (parent[static_cast<size_t>(x)] != x) {
                parent[static_cast<size_t>(x)] = parent[static_cast<size_t>(parent[static_cast<size_t>(x)])];
                x = parent[static_cast<size_t>(x)];
            }
            return x;
        };
        auto touches = [&](size_t ia, size_t ib) {
            const SandboxBody& a = sandboxBodies_[ia];
            const SandboxBody& b = sandboxBodies_[ib];
            if (a.group != b.group) return false;
            const glm::vec3 ca(a.current[3]);
            const glm::vec3 cb(b.current[3]);
            const glm::vec3 d = glm::abs(ca - cb);
            const glm::vec3 ext = worldHalfOf(a) + worldHalfOf(b);
            return d.x <= ext.x + 0.18f && d.y <= ext.y + 0.18f && d.z <= ext.z + 0.18f;
        };
        for (size_t i = 0; i < n; ++i) {
            for (size_t j = i + 1u; j < n; ++j) {
                if (!touches(grouped[i], grouped[j])) continue;
                const int ra = find(static_cast<int>(i));
                const int rb = find(static_cast<int>(j));
                if (ra != rb) parent[static_cast<size_t>(ra)] = rb;
            }
        }
        for (size_t i = 0; i < n; ++i) {
            char key[128];
            std::snprintf(key, sizeof(key), "kit:%s:%d",
                sandboxBodies_[grouped[i]].group.c_str(), find(static_cast<int>(i)));
            groups[key].push_back(grouped[i]);
            groupKinds[key] = 0;
        }
    }

    size_t totalBonds = 0;
    size_t totalChunks = 0;
    size_t monolithic = 0;
    for (const auto& entry : groups) {
        const std::vector<size_t>& members = entry.second;
        if (members.empty()) continue;
        const int kind = groupKinds[entry.first];
        destruction::Graph g;
        std::vector<glm::mat4> rests;
        std::vector<float> metaMasses;
        std::vector<float> volumes;
        float strengthSum = 0.0f;
        bool anyBodyAnchored = false;
        std::string firstName;
        for (size_t bi : members) {
            SandboxBody& body = sandboxBodies_[bi];
            const AssetRecord* rec = assets_.findAsset(body.assetId);
            const MeshAsset* mesh = (rec != nullptr) ? assets_.findMesh(rec->mesh) : nullptr;
            if (rec == nullptr || mesh == nullptr) continue;
            if (firstName.empty()) firstName = rec->name;
            if (body.anchored) anyBodyAnchored = true;
            destruction::Chunk c;
            c.persistentId = body.persistentId;
            c.restCenter = glm::vec3(body.current[3]);
            c.halfExtents = body.halfExtents;
            c.worldHalfExtents = worldHalfOf(body);
            c.volume = std::max(8.0f * body.halfExtents.x * body.halfExtents.y * body.halfExtents.z, 0.01f);
            const float terrain = sandboxTerrainHeightAt(c.restCenter.x, c.restCenter.z);
            const float bottom = c.restCenter.y - c.worldHalfExtents.y;
            bool ground = false;
            if (kind == 2) {
                ground = false; // pre-fractured shards are already free bodies
            } else if (kind == 1) {
                ground = rec->meta.grounded || bottom <= terrain + 0.50f;
            } else {
                ground = rec->meta.grounded || bottom <= terrain + 0.45f ||
                    rec->meta.supportTag == "foundation";
            }
            c.ground = ground;
            c.detached = false;
            g.chunks.push_back(c);
            rests.push_back(body.current);
            metaMasses.push_back(std::max(rec->meta.mass, 0.5f));
            volumes.push_back(c.volume);
            strengthSum += bondStrengthFor(rec->name, rec->meta.supportTag);
        }
        if (g.chunks.empty()) continue;
        float volumeSum = 0.0f;
        for (float v : volumes) volumeSum += v;
        const float meanVolume = volumeSum / static_cast<float>(volumes.size());
        for (size_t ci = 0; ci < g.chunks.size(); ++ci) {
            // Volume-proportional mass within the structure, centred on the
            // authored asset mass so pre-fractured chunks keep realistic weight.
            g.chunks[ci].mass = std::clamp(metaMasses[ci] *
                (volumes[ci] / std::max(meanVolume, 1e-4f)), 0.5f, 3000.0f);
        }
        const float strength = strengthSum / static_cast<float>(g.chunks.size());
        float contactGap = 0.18f;
        if (kind == 1) contactGap = 0.45f;
        else if (kind == 2) contactGap = 0.12f;
        g.buildBonds(contactGap, strength);
        const bool dynamicSet = (kind == 2) || !anyBodyAnchored;
        if (dynamicSet) {
            for (destruction::Chunk& c : g.chunks) c.ground = false;
        }
        const int entityIndex = static_cast<int>(destructGraphs_.size());
        for (size_t ci = 0; ci < g.chunks.size(); ++ci) {
            const int bi = findBodyIndexByPersistentId(g.chunks[ci].persistentId);
            if (bi >= 0) {
                sandboxBodies_[static_cast<size_t>(bi)].destructEntity = entityIndex;
                sandboxBodies_[static_cast<size_t>(bi)].destructChunk = static_cast<int>(ci);
            }
        }
        totalBonds += g.bonds.size();
        totalChunks += g.chunks.size();
        if (g.chunks.size() == 1u && g.bonds.empty()) ++monolithic;
        destructGraphs_.push_back(std::move(g));
        destructGraphNames_.push_back(firstName);
        destructGraphRest_.push_back(std::move(rests));
        destructGraphDynamic_.push_back(dynamicSet ? 1 : 0);
        destructGraphGroupIds_.push_back(static_cast<uint32_t>((entityIndex % 31) + 1));
    }
    destructDirty_ = false;
    std::printf("[destruction] bond graphs: %zu structures (%zu chunks, %zu bonds, %zu solo) dynamicSets=%zu\n",
        destructGraphs_.size(), totalChunks, totalBonds, monolithic,
        static_cast<size_t>(std::count(destructGraphDynamic_.begin(), destructGraphDynamic_.end(), char(1))));
}

void MeshletRenderer::restoreDestructionState() {
    bool anyPersisted = false;
    for (const SandboxBody& body : sandboxBodies_) {
        if (!body.destructBonds.empty()) {
            anyPersisted = true;
            break;
        }
    }
    rebuildDestructibleStructures();
    if (!anyPersisted) return;
    int applied = 0;
    int brokenRestored = 0;
    for (SandboxBody& body : sandboxBodies_) {
        if (body.destructBonds.empty()) continue;
        const std::string saved = body.destructBonds;
        body.destructBonds.clear();
        if (body.destructEntity < 0 ||
            body.destructEntity >= static_cast<int>(destructGraphs_.size())) continue;
        if (destructGraphDynamic_[static_cast<size_t>(body.destructEntity)] != 0) continue;
        destruction::Graph& g = destructGraphs_[static_cast<size_t>(body.destructEntity)];
        const int ci = body.destructChunk;
        if (ci < 0 || ci >= static_cast<int>(g.chunks.size())) continue;
        if (g.chunks[static_cast<size_t>(ci)].persistentId != body.persistentId) continue;
        size_t pos = 0;
        while (pos < saved.size()) {
            size_t comma = saved.find(',', pos);
            if (comma == std::string::npos) comma = saved.size();
            const std::string tok = saved.substr(pos, comma - pos);
            pos = comma + 1;
            const size_t colon = tok.find(':');
            if (colon == std::string::npos) continue;
            const uint64_t otherId = std::strtoull(tok.substr(0, colon).c_str(), nullptr, 16);
            const unsigned long pct = std::strtoul(tok.substr(colon + 1).c_str(), nullptr, 16);
            for (destruction::Bond& bond : g.bonds) {
                int other = -1;
                if (bond.a == ci) other = bond.b;
                else if (bond.b == ci) other = bond.a;
                else continue;
                if (other < 0 || other >= static_cast<int>(g.chunks.size())) continue;
                if (g.chunks[static_cast<size_t>(other)].persistentId != otherId) continue;
                if (pct == 0ul) {
                    bond.hp = 0.0f;
                    bond.broken = true;
                    bond.seamGap = destruction::kMaxSeamGap;
                    ++brokenRestored;
                } else if (pct < 255ul) {
                    bond.hp = bond.maxHp * (static_cast<float>(pct) / 255.0f);
                    bond.broken = false;
                    bond.seamGap = destruction::Graph::seamGapFor(bond.hp, bond.maxHp);
                }
                ++applied;
                break;
            }
        }
    }
    int detachedRestored = 0;
    int seededGraphs = 0;
    for (size_t gi = 0; gi < destructGraphs_.size(); ++gi) {
        destruction::Graph& g = destructGraphs_[gi];
        bool touched = false;
        for (const destruction::Bond& bond : g.bonds) {
            if (bond.broken || bond.hp < bond.maxHp) {
                touched = true;
                break;
            }
        }
        if (!touched) continue;
        ++seededGraphs;
        int brokenCount = 0;
        // Zero force: reconnect/restore breaks via anchor BFS without any detach impulse.
        detachedRestored += g.detachDisconnected(glm::vec3(0.0f), glm::vec3(0.0f, 1.0f, 0.0f),
            0.0f, brokenCount);
        g.recomputeSeamOffsets();
        applyDetachedChunks(static_cast<int>(gi), glm::vec3(0.0f), glm::vec3(0.0f, 1.0f, 0.0f),
            0.0f, false, false);
    }
    std::printf("[destruction] restored bond state graphs=%d bonds=%d broken=%d detached=%d\n",
        seededGraphs, applied, brokenRestored, detachedRestored);
}

int MeshletRenderer::sandboxEntityForBody(uint32_t bodyIndex) const {
    if (bodyIndex >= sandboxBodies_.size()) return -1;
    return sandboxBodies_[bodyIndex].destructEntity;
}

int MeshletRenderer::sandboxDestructBondCount(int entity) const {
    if (entity < 0 || entity >= static_cast<int>(destructGraphs_.size())) return 0;
    return static_cast<int>(destructGraphs_[static_cast<size_t>(entity)].bonds.size());
}

// How far up from the ground soil and moss climb this body, in metres. Things that belong to
// the forest floor get a wide band relative to their size, buildings a splash line.
float MeshletRenderer::groundContactBand(const SandboxBody& body) const {
    if (!body.anchored || body.roadGenerated || body.runtimeActor || body.decalOwnerPid != 0 ||
        body.looseParent != 0) return 0.0f;
    const auto cached = contactKind_.find(body.assetId);
    int kind = 0;
    if (cached != contactKind_.end()) {
        kind = cached->second;
    } else {
        const AssetRecord* rec = assets_.findAsset(body.assetId);
        const std::string n = rec != nullptr ? lowerStr(rec->name) : std::string();
        kind = 1;
        for (const char* w : {"water", "floor", "road", "editor_light", "banner", "decal", "bone"}) {
            if (n.find(w) != std::string::npos) kind = 0;
        }
        if (kind != 0) {
            for (const char* w : {"rock", "boulder", "cliff", "log", "root", "stump", "trunk", "tree", "hemlock",
                                  "fir_", "branch", "bark", "moss"}) {
                if (n.find(w) != std::string::npos) kind = 2;
            }
        }
        contactKind_.emplace(body.assetId, kind);
    }
    if (kind == 0) return 0.0f;
    const glm::vec3 size = body.halfExtents * 2.0f * glm::length(glm::vec3(body.current[1]));
    const float least = std::min(size.x, std::min(size.y, size.z));
    return kind == 2 ? std::clamp(0.24f * size.y, 0.05f, 0.30f) : std::clamp(0.25f * least, 0.04f, 0.16f);
}

void MeshletRenderer::fillCrackParams(const SandboxBody& body, GpuInstance& inst) const {
    inst.crackA = glm::vec4(0.0f);
    inst.crackB = glm::vec4(0.0f);
    inst.crackC = glm::vec4(0.0f);
    inst.crackD = glm::vec4(0.0f);
    inst.crackE = glm::vec4(0.0f);
    inst.crackF = glm::vec4(0.0f);
    uint8_t rtFlags = 0u;
    if (auto it = meshRtFlags_.find(body.mesh); it != meshRtFlags_.end()) rtFlags = it->second;
    inst.windParams = glm::vec4((rtFlags & kMatRtFoliage) != 0u ? 1.0f : 0.0f, groundContactBand(body), 0.0f, 0.0f);
    if ((rtFlags & kMatRtFoliage) != 0u) {
        // Size of the crown: lets the shader light it as a volume instead of loose cards.
        const float sx = glm::length(glm::vec3(body.current[0]));
        const float sy = glm::length(glm::vec3(body.current[1]));
        inst.windParams.z = std::max(body.halfExtents.x, body.halfExtents.z) * sx;
        inst.windParams.w = 2.0f * body.halfExtents.y * sy;
    }
    if (body.destructEntity < 0 ||
        body.destructEntity >= static_cast<int>(destructGraphs_.size())) {
        return;
    }
    const destruction::Graph& g = destructGraphs_[static_cast<size_t>(body.destructEntity)];
    if (g.stamps.empty()) return;
    const glm::vec3 center(body.current[3]);
    const float reach = std::max(body.halfExtents.x,
        std::max(body.halfExtents.y, body.halfExtents.z));
    std::vector<const destruction::ImpactStamp*> hits;
    for (const destruction::ImpactStamp& st : g.stamps) {
        if (glm::distance(st.pos, center) <= st.radius + reach) hits.push_back(&st);
    }
    if (hits.empty()) return;
    const size_t n = std::min<size_t>(hits.size(), 2u);
    const destruction::ImpactStamp* s0 = hits[hits.size() - 1u];
    inst.crackA = glm::vec4(s0->pos, s0->radius);
    const float seed0 = static_cast<float>(s0->seed & 0xFFFFu) / 65536.0f;
    inst.crackB = glm::vec4(destruction::Graph::shownDamage(*s0), seed0, 0.0f, 1.0f);
    inst.crackE = glm::vec4(s0->normal, 0.0f);
    if (n >= 2u) {
        const destruction::ImpactStamp* s1 = hits[hits.size() - 2u];
        inst.crackC = glm::vec4(s1->pos, s1->radius);
        const float seed1 = static_cast<float>(s1->seed & 0xFFFFu) / 65536.0f;
        inst.crackD = glm::vec4(destruction::Graph::shownDamage(*s1), seed1, 0.0f, 1.0f);
        inst.crackF = glm::vec4(s1->normal, 0.0f);
    }
}

void MeshletRenderer::applyDetachedChunks(int graphIndex, const glm::vec3& hitPos,
                                          const glm::vec3& hitNormal, float force, bool legacyLog,
                                          bool refreshGeometry) {
    (void)hitPos;
    (void)hitNormal;
    (void)force;
    (void)legacyLog;
    if (graphIndex < 0 || graphIndex >= static_cast<int>(destructGraphs_.size())) return;
    destruction::Graph& g = destructGraphs_[static_cast<size_t>(graphIndex)];
    bool changed = false;
    for (size_t ci = 0; ci < g.chunks.size(); ++ci) {
        destruction::Chunk& c = g.chunks[ci];
        const int bi = findBodyIndexByPersistentId(c.persistentId);
        if (bi < 0) continue;
        SandboxBody& body = sandboxBodies_[static_cast<size_t>(bi)];
        if (c.detached) {
            if (body.anchored) {
                const AssetRecord* rec = assets_.findAsset(body.assetId);
                if (physicsActive_ && body.staticIndex >= 0) {
                    physics_.removeStaticBodyByIndex(body.staticIndex);
                    body.staticIndex = -1;
                }
                body.anchored = false;
                body.awake = true;
                body.sleeping = false;
                body.isRubble = true;
                body.rubbleSeq = ++rubbleSeqCounter_;
                if (physicsActive_) {
                    const uint32_t group = (c.ignoreGroup != 0)
                        ? static_cast<uint32_t>(c.ignoreGroup)
                        : destructGraphGroupIds_[static_cast<size_t>(graphIndex)];
                    SandboxPhysicsBodyDesc desc;
                    desc.assetId = body.assetId;
                    desc.colliderType = ColliderType::Box;
                    desc.mass = c.mass;
                    desc.friction = rec != nullptr ? rec->meta.friction : 0.65f;
                    desc.restitution = rec != nullptr ? std::max(rec->meta.restitution, 0.05f) : 0.08f;
                    desc.transform = body.current;
                    desc.halfExtents = body.halfExtents;
                    // Directional impulse only (clamped along hitNormal, never radial).
                    desc.linearVelocity = c.detachImpulse;
                    const float spin = static_cast<float>((c.persistentId * 2654435761ull) & 0xFFu) /
                        255.0f - 0.5f;
                    const float spinMag = 0.35f + 0.9f * std::fabs(spin);
                    desc.angularVelocity = glm::vec3(spin * spinMag, spinMag * 0.4f * (0.5f - spin),
                        -spin * spinMag * 0.8f);
                    desc.linearDamping = 0.18f;
                    desc.angularDamping = 0.45f;
                    desc.ccd = glm::length(c.detachImpulse) > 2.5f;
                    desc.collisionGroup = group;
                    std::string err;
                    const int pidx = physics_.addBody(desc, err);
                    if (pidx >= 0) {
                        body.physicsIndex = pidx;
                        c.ignoreGroup = static_cast<int>(group);
                        c.ignoreTicks = destruction::kIgnoreTicks;
                        std::printf("[destruction] detach entity=%d chunk=%zu persistentId=%llu mass=%.1f impulse=(%.2f %.2f %.2f) |v|=%.2f dir=hitNormal ignoreGroup=%u ticks=%d\n",
                            graphIndex, ci, static_cast<unsigned long long>(c.persistentId),
                            static_cast<double>(c.mass), static_cast<double>(c.detachImpulse.x),
                            static_cast<double>(c.detachImpulse.y), static_cast<double>(c.detachImpulse.z),
                            static_cast<double>(glm::length(c.detachImpulse)), group,
                            destruction::kIgnoreTicks);
                    } else {
                        std::fprintf(stderr, "[destruction] detach body failed: %s\n", err.c_str());
                    }
                }
                changed = true;
            }
        } else if (body.anchored && ci < destructGraphRest_[static_cast<size_t>(graphIndex)].size()) {
            const glm::mat4& rest = destructGraphRest_[static_cast<size_t>(graphIndex)][ci];
            glm::mat4 newXf = rest;
            if (glm::length(c.offset) > 1e-5f || c.tiltRad > 1e-6f) {
                const glm::mat4 rot = glm::rotate(glm::mat4(1.0f), c.tiltRad, c.sagAxis);
                const glm::mat4 pivot = glm::translate(glm::mat4(1.0f), c.restCenter) * rot *
                    glm::translate(glm::mat4(1.0f), -c.restCenter);
                newXf = glm::translate(glm::mat4(1.0f), c.offset) * pivot * rest;
            }
            bool same = true;
            for (int col = 0; col < 4 && same; ++col) {
                for (int row = 0; row < 4; ++row) {
                    if (std::fabs(newXf[col][row] - body.current[col][row]) > 1e-7f) {
                        same = false;
                        break;
                    }
                }
            }
            if (!same) {
                body.current = newXf;
                // Keep the static collider aligned with the ripped-apart render
                // transform so nothing can enter through the opened seam gap.
                if (physicsActive_ && body.staticIndex >= 0) {
                    physics_.setStaticBodyTransform(body.staticIndex, body.current);
                }
                changed = true;
            }
        }
    }
    if (changed && refreshGeometry) {
        if (!refreshSandboxRenderGeometry()) rebuildSandboxRenderGeometry();
        updateSandboxInstancesAndTlas();
    }
}

MeshletRenderer::ImpactDamageReport MeshletRenderer::applyImpactDamage(int entity,
    const glm::vec3& hitPos, const glm::vec3& hitNormal, float force) {
    ImpactDamageReport report;
    report.entity = entity;
    if (!sandboxActive_) return report;
    if (destructDirty_) rebuildDestructibleStructures();
    if (entity < 0 || entity >= static_cast<int>(destructGraphs_.size())) return report;
    destruction::Graph& g = destructGraphs_[static_cast<size_t>(entity)];
    const bool dynamicSet = destructGraphDynamic_[static_cast<size_t>(entity)] != 0;
    destruction::ImpactResult res;
    if (dynamicSet) {
        // Already-dynamic sets (pre-fractured shards): local stamps and seam
        // cracks only; never an anchor-BFS conversion of the whole set.
        res.radius = destruction::Graph::impactRadiusFor(force);
        destruction::Graph tmp = g;
        res = tmp.applyImpact(hitPos, hitNormal, force);
        g.stamps = tmp.stamps;
    } else {
        res = g.applyImpact(hitPos, hitNormal, force);
    }
    report.radius = res.radius;
    report.bondsCracked = res.chunksCracked;
    report.bondsBroken = res.bondsBroken;
    report.chunksDetached = res.chunksDetached;
    report.chunksCracked = res.chunksCracked;
    applyDetachedChunks(entity, hitPos, hitNormal, force, false);
    const std::string gname = destructGraphNames_[static_cast<size_t>(entity)];
    const uint32_t chipMat = 4u;
    if (force > 0.0f) {
        // Local dust/chip particles only: rigid chip bodies would clutter the
        // local impact zone and be picked up by the next swing.
        spawnDustCloud(hitPos, std::min(res.radius * 0.55f, 1.1f), res.bondsBroken > 0 ? 20 : 12, 0u);
        playImpactPair(kToolIron, static_cast<int>(chipMat), 0.35f + 0.25f * res.radius, &hitPos);
        requestLightHistoryReset(hitPos, res.radius);
        if (res.bondsBroken > 0) {
            playCollapseSound(static_cast<int>(chipMat), 0.8f, 1.0f);
            // acoustic wall-opening update for the local hole
            impactAudioBreakWall(hitPos, std::max(res.radius, 0.5f));
        }
    }
    if (res.bondsBroken > 0 || res.chunksDetached > 0) {
        if (!refreshSandboxRenderGeometry()) rebuildSandboxRenderGeometry();
        updateSandboxInstancesAndTlas();
    }
    std::printf("[impact] applyImpactDamage entity=%d (%s) pos=(%.2f %.2f %.2f) n=(%.2f %.2f %.2f) force=%.0f radius=%.2f bonds: damaged=%d broken=%d crackedChunks=%d detached=%d stamps=%zu merged=%d stampDmg=%.2f\n",
        entity, gname.c_str(), static_cast<double>(hitPos.x), static_cast<double>(hitPos.y),
        static_cast<double>(hitPos.z), static_cast<double>(hitNormal.x),
        static_cast<double>(hitNormal.y), static_cast<double>(hitNormal.z),
        static_cast<double>(force), static_cast<double>(res.radius), res.bondsDamaged,
        res.bondsBroken, res.chunksCracked, res.chunksDetached, g.stamps.size(),
        res.stampMerged ? 1 : 0, static_cast<double>(res.stampDamage));
    return report;
}

void MeshletRenderer::updateDestruction(float dt) {
    if (!sandboxActive_) return;
    updateBreaking(dt);
    // Same-parent collision ignore mask: release after kIgnoreTicks physics
    // ticks or once the chunk has separated from its rest centre by > 1.5 cm.
    const float fixed = settings_.physicsSubstepDt > 0.0f
        ? settings_.physicsSubstepDt : std::max(settings_.physicsFixedStep, 1e-4f);
    const int ticks = std::clamp(static_cast<int>(std::lround(
        std::max(dt, fixed) / fixed)), 1, 4);
    for (size_t gi = 0; gi < destructGraphs_.size(); ++gi) {
        destruction::Graph& g = destructGraphs_[gi];
        // Crack fronts keep growing for a short moment after each hit.
        g.advanceStamps(std::clamp(dt, 0.0f, 0.05f));
        for (destruction::Chunk& c : g.chunks) {
            if (c.ignoreTicks <= 0) continue;
            const int bi = findBodyIndexByPersistentId(c.persistentId);
            if (bi < 0) { c.ignoreTicks = 0; c.ignoreGroup = 0; continue; }
            SandboxBody& body = sandboxBodies_[static_cast<size_t>(bi)];
            const float sep = glm::length(glm::vec3(body.current[3]) - c.restCenter);
            const bool separated = !body.anchored && sep > destruction::kIgnoreSeparation;
            if (separated) {
                c.ignoreTicks = 0;
            } else {
                c.ignoreTicks -= ticks;
            }
            if (c.ignoreTicks <= 0) {
                c.ignoreTicks = 0;
                if (!body.anchored && body.physicsIndex >= 0) {
                    physics_.setBodyCollisionGroup(body.physicsIndex, 0u);
                }
                std::printf("[destruction] collision ignore released body=%llu group=%d sep=%.3f reason=%s\n",
                    static_cast<unsigned long long>(c.persistentId), c.ignoreGroup,
                    static_cast<double>(sep), separated ? "separated" : "ticks");
                c.ignoreGroup = 0;
            }
        }
    }
    // Physics balls: sweep last->current position and route the hit through the
    // single applyImpactDamage API (CCD prevents tunnelling through walls).
    if (physicsActive_ && !physicsBalls_.empty()) {
        bool removedAny = false;
        for (size_t i = 0; i < physicsBalls_.size();) {
            PhysicsBall& ball = physicsBalls_[i];
            const int bi = findBodyIndexByPersistentId(ball.persistentId);
            if (bi < 0) { physicsBalls_.erase(physicsBalls_.begin() + static_cast<std::ptrdiff_t>(i)); continue; }
            SandboxBody& body = sandboxBodies_[static_cast<size_t>(bi)];
            const glm::vec3 curPos(body.current[3]);
            const glm::vec3 delta = curPos - ball.prevPos;
            const float moveDist = glm::length(delta);
            bool hitSomething = false;
            bool removeBall = curPos.y < sandboxTerrainHeightAt(curPos.x, curPos.z) - 3.0f;
            if (moveDist > 1e-4f) {
                const glm::vec3 d = delta / moveDist;
                // Sweep the ball segment against destructible body AABBs (Jolt
                // CCD keeps the sphere from tunnelling; this resolves which
                // local chunk graph the ball reached).
                int bestBody = -1;
                float bestT = 2.0f;
                glm::vec3 bestNormal(0.0f);
                for (size_t bj = 0; bj < sandboxBodies_.size(); ++bj) {
                    if (bj == static_cast<size_t>(bi)) continue;
                    const SandboxBody& hb = sandboxBodies_[bj];
                    if (hb.impactBall || hb.destructEntity < 0 || !hb.anchored || hb.staticIndex < 0) {
                        continue;
                    }
                    const glm::vec3 c(hb.current[3]);
                    // World-space AABB half extents for the rotated body so the
                    // sweep enters at the real wall face, not at an unrotated box.
                    const glm::mat3 rm(hb.current);
                    const glm::vec3 lh = hb.halfExtents;
                    glm::vec3 wh(0.0f);
                    for (int ax = 0; ax < 3; ++ax) {
                        wh[ax] = std::fabs(rm[0][ax]) * lh.x + std::fabs(rm[1][ax]) * lh.y +
                            std::fabs(rm[2][ax]) * lh.z;
                    }
                    const glm::vec3 half = wh + glm::vec3(body.impactBallRadius);
                    const glm::vec3 bmin = c - half;
                    const glm::vec3 bmax = c + half;
                    float tmin = 0.0f;
                    float tmax = 1.0f;
                    glm::vec3 n(0.0f);
                    bool hit = true;
                    for (int ax = 0; ax < 3 && hit; ++ax) {
                        const float s = delta[ax];
                        if (std::fabs(s) < 1e-7f) {
                            if (ball.prevPos[ax] < bmin[ax] || ball.prevPos[ax] > bmax[ax]) hit = false;
                            continue;
                        }
                        float t0 = (bmin[ax] - ball.prevPos[ax]) / s;
                        float t1 = (bmax[ax] - ball.prevPos[ax]) / s;
                        float sign = -1.0f;
                        if (t0 > t1) { std::swap(t0, t1); sign = 1.0f; }
                        if (t0 > tmin) { tmin = t0; n = glm::vec3(0.0f); n[ax] = sign; }
                        tmax = std::min(tmax, t1);
                        if (tmin > tmax) hit = false;
                    }
                    if (hit && tmin >= 0.0f && tmin < bestT) {
                        bestT = tmin;
                        bestBody = static_cast<int>(bj);
                        bestNormal = n;
                    }
                }
                if (bestBody >= 0) {
                    hitSomething = true;
                    SandboxBody& hitBody = sandboxBodies_[static_cast<size_t>(bestBody)];
                    const glm::vec3 hitPos = ball.prevPos + delta * bestT;
                    if (glm::dot(bestNormal, bestNormal) < 1e-6f) bestNormal = -d;
                    const float energy = 0.5f * std::max(ball.mass, 0.1f) * ball.speed * ball.speed;
                    const float force = std::clamp(energy / 45.0f, 35.0f, 150.0f);
                    const int ent = hitBody.destructEntity;
                    if (ent >= 0) {
                        std::printf("[ball] impact body=%d (%s) pos=(%.2f %.2f %.2f) speed=%.1f energy=%.0f -> applyImpactDamage\n",
                            bestBody, sandboxBodyAssetName(static_cast<uint32_t>(bestBody)).c_str(),
                            static_cast<double>(hitPos.x), static_cast<double>(hitPos.y),
                            static_cast<double>(hitPos.z), static_cast<double>(ball.speed),
                            static_cast<double>(energy));
                        if (!sandboxBreakAt(static_cast<size_t>(bestBody), hitPos, bestNormal, d,
                                force / 25.0f, 0.22f + 0.0022f * force)) {
                            applyImpactDamage(ent, hitPos, bestNormal, force);
                        }
                    }
                    removeBall = true;
                }
            }
            ball.prevPos = curPos;
            if (removeBall || (hitSomething && curPos.y < sandboxTerrainHeightAt(curPos.x, curPos.z) + 0.05f)) {
                const uint64_t pid = ball.persistentId;
                const int bbi = findBodyIndexByPersistentId(pid);
                if (bbi >= 0) removeSandboxBodyAt(static_cast<size_t>(bbi));
                physicsBalls_.erase(physicsBalls_.begin() + static_cast<std::ptrdiff_t>(i));
                removedAny = true;
                if (!refreshSandboxRenderGeometry()) rebuildSandboxRenderGeometry();
                updateSandboxInstancesAndTlas();
                continue;
            }
            ++i;
        }
        (void)removedAny;
    }
}

int MeshletRenderer::sandboxSpawnPhysicsBall(const glm::vec3& origin, const glm::vec3& dir,
                                             float speed, float mass, float radius) {
    if (!sandboxActive_ || !physicsActive_) return -1;
    const AssetRecord* rec = assets_.findAsset(1002u);
    const MeshAsset* mesh = (rec != nullptr) ? assets_.findMesh(rec->mesh) : nullptr;
    if (rec == nullptr || mesh == nullptr) return -1;
    const glm::vec3 d = glm::normalize(dir);
    const float r = std::clamp(radius, 0.04f, 0.6f);
    SandboxBody body;
    body.persistentId = nextPersistentId_++;
    body.assetId = rec->id;
    body.mesh = rec->mesh;
    body.blasKey = mesh->blasKey;
    body.materialIndex = mesh->materialIndex;
    body.health = -1;
    body.current = glm::translate(glm::mat4(1.0f), origin) *
        glm::scale(glm::mat4(1.0f), glm::vec3(r * 2.0f));
    body.previous = body.current;
    body.halfExtents = glm::vec3(r);
    body.anchored = false;
    body.awake = true;
    body.sleeping = false;
    body.impactBall = true;
    body.impactBallRadius = r;
    body.linearVelocity = d * speed;
    SandboxPhysicsBodyDesc desc;
    desc.assetId = rec->id;
    desc.colliderType = ColliderType::Convex; // sphere shape from transform scale
    desc.mass = std::max(mass, 0.1f);
    desc.friction = 0.35f;
    desc.restitution = 0.25f;
    desc.transform = body.current;
    desc.halfExtents = glm::vec3(r);
    desc.linearVelocity = body.linearVelocity;
    desc.linearDamping = 0.02f;
    desc.angularDamping = 0.10f;
    desc.ccd = true; // prevent tunnelling through thin walls at high speed
    std::string err;
    const int pidx = physics_.addBody(desc, err);
    if (pidx < 0) {
        std::fprintf(stderr, "[ball] add failed: %s\n", err.c_str());
        return -1;
    }
    body.physicsIndex = pidx;
    sandboxBodies_.push_back(body);
    PhysicsBall ball;
    ball.persistentId = body.persistentId;
    ball.physicsIndex = pidx;
    ball.prevPos = origin;
    ball.mass = desc.mass;
    ball.speed = speed;
    physicsBalls_.push_back(ball);
    if (!refreshSandboxRenderGeometry()) rebuildSandboxRenderGeometry();
    updateSandboxInstancesAndTlas();
    std::printf("[ball] spawned origin=(%.2f %.2f %.2f) dir=(%.2f %.2f %.2f) speed=%.1f mass=%.2f radius=%.2f ccd=1 -> applyImpactDamage\n",
        static_cast<double>(origin.x), static_cast<double>(origin.y), static_cast<double>(origin.z),
        static_cast<double>(d.x), static_cast<double>(d.y), static_cast<double>(d.z),
        static_cast<double>(speed), static_cast<double>(desc.mass), static_cast<double>(r));
    return static_cast<int>(sandboxBodies_.size() - 1u);
}

bool MeshletRenderer::sandboxRunDestructionTest() {
    if (!sandboxActive_) return false;
    if (destructDirty_) rebuildDestructibleStructures();
    // Prefer a real registered multi-chunk structure; otherwise build nothing and
    // report the pure graph self-test result.
    std::string report;
    const bool pureOk = destruction::selfTest(report);
    std::printf("%s\n", report.c_str());
    int best = -1;
    for (size_t i = 0; i < destructGraphs_.size(); ++i) {
        if (destructGraphDynamic_[i] != 0) continue;
        if (destructGraphs_[i].bonds.size() >= 4u) { best = static_cast<int>(i); break; }
    }
    if (best < 0) {
        std::printf("[destruction-test] no multi-chunk structure registered (pure=%d) -> %s\n",
            pureOk ? 1 : 0, pureOk ? "PARTIAL" : "FAIL");
        return pureOk;
    }
    destruction::Graph& g = destructGraphs_[static_cast<size_t>(best)];
    std::vector<float> hp0;
    for (const destruction::Bond& b : g.bonds) hp0.push_back(b.hp);
    // Pick a non-ground chunk with the fewest bonds as the local collapse target.
    int targetChunk = -1;
    int targetDegree = 1 << 20;
    for (size_t ci = 0; ci < g.chunks.size(); ++ci) {
        if (g.chunks[ci].detached || g.chunks[ci].ground) continue;
        int degree = 0;
        for (const destruction::Bond& b : g.bonds) {
            if (!b.broken && (b.a == static_cast<int>(ci) || b.b == static_cast<int>(ci))) ++degree;
        }
        if (degree > 0 && degree < targetDegree) {
            targetDegree = degree;
            targetChunk = static_cast<int>(ci);
        }
    }
    if (targetChunk < 0) targetChunk = 0;
    glm::vec3 seam = g.chunks[static_cast<size_t>(targetChunk)].restCenter;
    glm::vec3 normal(1.0f, 0.0f, 0.0f);
    for (const destruction::Bond& b : g.bonds) {
        if (!b.broken && (b.a == targetChunk || b.b == targetChunk)) {
            seam = b.seamCenter;
            normal = b.seamNormal;
            break;
        }
    }
    const int brokenBefore = static_cast<int>(g.brokenBondCount());
    // First a light local tap: verifies ripping and strict locality only.
    ImpactDamageReport rep = applyImpactDamage(best, seam, normal, 30.0f);
    int farTouched = 0;
    for (size_t i = 0; i < g.bonds.size(); ++i) {
        const glm::vec3 nearest = glm::clamp(seam, g.bonds[i].contactMin, g.bonds[i].contactMax);
        const float d = glm::length(seam - nearest);
        if (d > rep.radius && std::fabs(g.bonds[i].hp - hp0[i]) > 1e-4f) ++farTouched;
    }
    bool ripOk = false;
    for (const destruction::Bond& b : g.bonds) {
        if (!b.broken && b.seamGap >= destruction::kMinSeamGap - 1e-5f &&
            b.seamGap <= destruction::kMaxSeamGap + 1e-5f) {
            ripOk = true;
            break;
        }
    }
    // Then break only the target chunk's own bonds (local collapse section).
    int detachedNow = rep.chunksDetached;
    glm::vec3 lastNormal = normal;
    for (int iter = 0; iter < 24 && !g.chunks[static_cast<size_t>(targetChunk)].detached; ++iter) {
        glm::vec3 hitP = g.chunks[static_cast<size_t>(targetChunk)].restCenter;
        glm::vec3 hitN(1.0f, 0.0f, 0.0f);
        bool found = false;
        for (const destruction::Bond& b : g.bonds) {
            if (b.broken) continue;
            if (b.a != targetChunk && b.b != targetChunk) continue;
            hitP = b.seamCenter;
            hitN = b.seamNormal;
            found = true;
            break;
        }
        if (!found) break;
        lastNormal = hitN;
        rep = applyImpactDamage(best, hitP, hitN, 600.0f);
        detachedNow += rep.chunksDetached;
    }
    if (g.chunks[static_cast<size_t>(targetChunk)].detached) detachedNow = std::max(detachedNow, 1);
    const bool brokenOk = static_cast<int>(g.brokenBondCount()) > brokenBefore;
    const bool detachedOk = detachedNow > 0 && g.chunks[static_cast<size_t>(targetChunk)].detached;
    int floating = 0;
    float impulseMax = 0.0f;
    float radialMax = 0.0f;
    for (size_t ci = 0; ci < g.chunks.size(); ++ci) {
        if (g.chunks[ci].detached && g.chunks[ci].ground) ++floating;
        if (!g.chunks[ci].detached && !g.connectedToGround(static_cast<int>(ci))) ++floating;
        if (g.chunks[ci].detached) {
            const glm::vec3 imp = g.chunks[ci].detachImpulse;
            const float mag = glm::length(imp);
            impulseMax = std::max(impulseMax, mag);
            if (mag > 1e-5f) {
                radialMax = std::max(radialMax,
                    glm::length(imp - lastNormal * glm::dot(imp, lastNormal)));
            }
        }
    }
    const bool impulseOk = impulseMax <= destruction::kMaxDetachImpulse + 1e-3f &&
        radialMax <= 1e-3f;
    const bool ok = pureOk && farTouched == 0 && ripOk && brokenOk && detachedOk &&
        floating == 0 && impulseOk;
    std::printf("[destruction-test] entity=%d (%s) chunks=%zu bonds=%zu radius=%.2f "
        "rip=%d broken=%d detached=%d target=%d farTouched=%d floating=%d impulseMax=%.2f radialMax=%.3f -> %s\n",
        best, destructGraphNames_[static_cast<size_t>(best)].c_str(), g.chunks.size(),
        g.bonds.size(), static_cast<double>(rep.radius), ripOk ? 1 : 0, brokenOk ? 1 : 0,
        detachedOk ? 1 : 0, targetChunk, farTouched, floating, static_cast<double>(impulseMax),
        static_cast<double>(radialMax), ok ? "PASS" : "FAIL");
    return ok;
}

int MeshletRenderer::sandboxPickaxeAt(const glm::vec3& origin, const glm::vec3& dir,
                                      float maxDist) {
    if (!sandboxActive_) return 0;
    float hitDist = 0.0f;
    glm::vec3 rayNormal(0.0f);
    int idx = sandboxRaycastBodyIndex(origin, dir, maxDist, &hitDist, &rayNormal);
    if (idx < 0 || static_cast<size_t>(idx) >= sandboxBodies_.size()) {
        glm::vec3 at(0.0f), n(0.0f, 1.0f, 0.0f);
        if (!sandboxRaycast(origin, glm::normalize(dir), maxDist, at, n)) return 0;
        float power = strikePower_;
        const std::string& t = settings_.breakTool;
        if (t == "axe" || t == "sledgehammer") power *= 0.7f; // not made for it
        else if (t == "stick") power *= 0.25f;
        else if (t == "hands" || t == "bucket") power *= 0.15f;
        const int left = breakGround(at, n, glm::normalize(dir), power, -1);
        brokeIntoPieces_ = left >= 0;
        return std::max(left, 0);
    }
    // Chips already knocked out do not shield what they came from.
    if (const SandboxBody& chip = sandboxBodies_[static_cast<size_t>(idx)];
        chip.isRubble && chip.breakSource != kInvalidAssetId) {
        const glm::vec3 d = glm::normalize(dir);
        float from = hitDist;
        for (int k = 0; k < 6 && from < maxDist; ++k) {
            from += 0.12f;
            float more = 0.0f;
            glm::vec3 n(0.0f);
            const int next = sandboxRaycastBodyIndex(origin + d * from, d, std::min(maxDist - from, 0.7f), &more, &n);
            if (next < 0) break;
            if (sandboxBodies_[static_cast<size_t>(next)].anchored) {
                idx = next;
                hitDist = from + more;
                rayNormal = n;
                break;
            }
            from += more;
        }
    }
    SandboxBody& body = sandboxBodies_[static_cast<size_t>(idx)];
    const AssetRecord* rec = assets_.findAsset(body.assetId);
    if (rec == nullptr) return 0;
    if (body.locked && !body.roadGenerated) {
        std::printf("[pickaxe] blocked: body %d is locked\n", idx);
        return 1;
    }
    const AssetPlacementClass cls = classifyAssetForWorldgen(rec->name, rec->meta);
    const bool isTree = assetIsTreeFlora(rec->name);
    const bool isSmallFlora = (cls == AssetPlacementClass::Flora) && !isTree;
    const std::string assetName = rec->name;
    const BreakProfile& profile = breakProfileFor(
        classifyBreakMaterial(assetName, rec->meta.supportTag));
    int targetSoundMat = 4;
    switch (profile.material) {
        case BreakMaterial::TimberBeam:
        case BreakMaterial::PlankDoor:
        case BreakMaterial::Thatch: targetSoundMat = 5; break;
        case BreakMaterial::SlateTile: targetSoundMat = 6; break;
        case BreakMaterial::CobblePaving: targetSoundMat = 7; break;
        default: break;
    }
    std::string lowerName = assetName;
    for (char& c : lowerName) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    const bool isLightProp = lowerName.find("lantern") != std::string::npos ||
        lowerName.find("candle") != std::string::npos ||
        lowerName.find("candelabra") != std::string::npos ||
        lowerName.find("brazier") != std::string::npos ||
        lowerName.find("torch") != std::string::npos ||
        lowerName.find("lamp") != std::string::npos ||
        lowerName.find("editor_light") != std::string::npos;
    const glm::vec3 bodyCenter(body.current[3]);
    const glm::vec3 rayDir = glm::normalize(dir);
    const float reach = std::min(body.halfExtents.x,
        std::min(body.halfExtents.y, body.halfExtents.z));
    const glm::vec3 hitPos = (hitDist > 0.0f) ? (origin + rayDir * hitDist)
        : (bodyCenter - rayDir * std::max(reach * 0.6f, 0.05f));
    const glm::vec3 hitNormal = (glm::dot(rayNormal, rayNormal) > 1e-6f)
        ? glm::normalize(rayNormal) : -rayDir;
    const glm::vec3 chipPos = hitPos;

    // Phase 1B: courtyard stone tiles shatter in 2 hits (pickaxe/sledgehammer):
    // hit 1 = crack decal + chips, hit 2 = pooled rubble + SDF depression.
    if (assetName == "cobble_slab" || body.assetId == 3011u) {
        const int slabMaxHealth = 2;
        if (body.health <= 0 || body.health > slabMaxHealth) body.health = slabMaxHealth;
        body.health -= 1;
        const int remaining = body.health;
        if (remaining > 0) {
            spawnDebrisChips(chipPos, dir, 5, 0.055f);
            playImpactPair(kToolIron, 7, 0.30f, &chipPos);
            spawnDustCloud(chipPos, 0.55f, 6, 2u);
            rebuildSandboxRenderGeometry();
            updateSandboxInstancesAndTlas();
            std::printf("[courtyard] hit 1/2 cobble_slab at (%.2f %.2f %.2f): radial cracks + 5 stone chips\n",
                static_cast<double>(bodyCenter.x), static_cast<double>(bodyCenter.y),
                static_cast<double>(bodyCenter.z));
            return remaining;
        }
        breakCourtyardSlab(static_cast<uint32_t>(idx), chipPos, dir);
        return 0;
    }

    // Everything breaks out of its own mesh, plants and trees too (breakage.cpp).
    {
        float power = 1.0f;
        float biteRadius = 0.30f;
        if (settings_.breakTool == "sledgehammer") { power = 1.8f; biteRadius = 0.42f; }
        else if (settings_.breakTool == "demolish") { power = 4.0f; biteRadius = 0.70f; }
        else if (settings_.breakTool == "axe") { power = 1.1f; biteRadius = 0.26f; }
        else if (settings_.breakTool == "spade" || settings_.breakTool == "hoe") { power = 0.6f; biteRadius = 0.20f; }
        else if (settings_.breakTool == "stick") { power = 0.3f; biteRadius = 0.15f; }
        else if (settings_.breakTool == "hands" || settings_.breakTool == "bucket") { power = 0.12f; biteRadius = 0.12f; }
        const int left = breakHit(static_cast<size_t>(idx), hitPos, hitNormal, rayDir, power * strikePower_, biteRadius);
        brokeIntoPieces_ = left >= 0;
        if (left >= 0) return left;
    }
    if (isSmallFlora) {
        // Cuttable small flora: one swing removes the grass/flower card.
        removeSandboxBodyAt(static_cast<size_t>(idx));
        rebuildSandboxRenderGeometry();
        updateSandboxInstancesAndTlas();
        std::printf("[flora] cut %s at (%.2f %.2f %.2f)\n", assetName.c_str(),
            static_cast<double>(bodyCenter.x), static_cast<double>(bodyCenter.y),
            static_cast<double>(bodyCenter.z));
        return 0;
    }


    // ---- Localized Crack -> Detach -> Collapse pipeline ----
    if (destructDirty_) rebuildDestructibleStructures();
    const int bodyEntity = (idx < static_cast<int>(sandboxBodies_.size()))
        ? body.destructEntity : -1;
    if (bodyEntity >= 0 && bodyEntity < static_cast<int>(destructGraphs_.size())) {
        const destruction::Graph& dg = destructGraphs_[static_cast<size_t>(bodyEntity)];
        const bool structured = dg.chunks.size() > 1u || !dg.bonds.empty();
        const bool monolithic = !structured &&
            isMonolithicStructureAsset(*rec, assets_.findMesh(rec->mesh));
        if (structured || monolithic) {
            float toolMul = 1.0f;
            if (settings_.breakTool == "sledgehammer") toolMul = 1.8f;
            else if (settings_.breakTool == "demolish") toolMul = 2.6f;
            else if (settings_.breakTool == "axe") toolMul = 1.1f;
            else if (settings_.breakTool == "spade") toolMul = 0.85f;
            const int hitsSetting = std::max(1, settings_.pickaxeHitsToBreak);
            const float force = (260.0f / static_cast<float>(hitsSetting)) * toolMul;
            const ImpactDamageReport rep = applyImpactDamage(bodyEntity, hitPos, hitNormal, force);
            std::printf("[pickaxe] hit body %d (%s): entity=%d %s radius=%.2f force=%.0f cracks=%d brokenBonds=%d detached=%d\n",
                idx, assetName.c_str(), bodyEntity, structured ? "structured" : "monolithic",
                static_cast<double>(rep.radius), static_cast<double>(force), rep.chunksCracked,
                rep.bondsBroken, rep.chunksDetached);
            return 1;
        }
    }

    const int maxHealth = std::max(1, settings_.pickaxeHitsToBreak);
    if (body.health <= 0 || body.health > maxHealth) body.health = maxHealth;
    body.health -= 1;
    const int remaining = body.health;
    if (remaining > 0) {
        // Localized crack only: no shrink, no tilt, no whole-object damage.
        if (!body.hasIntactTransform) {
            body.intactTransform = body.current;
            body.hasIntactTransform = true;
        }
        if (bodyEntity >= 0) {
            applyImpactDamage(bodyEntity, hitPos, hitNormal, 26.0f);
        }
        const float damage = std::clamp(1.0f - static_cast<float>(remaining) /
            static_cast<float>(maxHealth), 0.0f, 1.0f);
        rebuildSandboxRenderGeometry();
        updateSandboxInstancesAndTlas();
        std::printf("[pickaxe] hit body %d (%s): profile=%s health %d/%d damage=%.2f local cracks (no shrink)\n",
            idx, assetName.c_str(), profile.name, remaining, maxHealth,
            static_cast<double>(damage));
        return remaining;
    }
    // Final hit: swap pre-fractured props to their shard set when available.
    if (assetName == "wine_barrel_01" || assetName == "folding_wooden_stool") {
        const glm::mat4 parentXf = body.current;
        const int shardCount = spawnFractureShards(assetName, parentXf, chipPos, dir,
            std::max(settings_.pickaxeImpulse, 0.2f) * profile.impulseScale);
        if (shardCount > 0) {
            const glm::vec3 breakPos(body.current[3]);
            requestLightHistoryReset(breakPos, 2.5f);
            spawnDustCloud(breakPos, 1.2f, 28, 1u);
            removeSandboxBodyAt(static_cast<size_t>(idx));
            rebuildSandboxRenderGeometry();
            updateSandboxInstancesAndTlas();
            sandboxApplyImpulseAt(breakPos, std::max(settings_.pickaxeDamageRadius, 0.2f),
                std::max(settings_.pickaxeImpulse, 0.1f));
            const uint32_t shardChipMat = (profile.material == BreakMaterial::SlateTile) ? 6u
                : (profile.material == BreakMaterial::CobblePaving) ? 7u
                : ((profile.material == BreakMaterial::TimberBeam ||
                    profile.material == BreakMaterial::PlankDoor ||
                    profile.material == BreakMaterial::Thatch) ? 5u : 4u);
            spawnFractureChips(chipPos, dir, profile.chipCount, profile.chipScale * 1.4f,
                shardChipMat);
            playImpactSoundAt(static_cast<int>(shardChipMat), 0.9f, breakPos);
            playImpactPair(kToolIron, static_cast<int>(shardChipMat), 0.85f, &breakPos);
            rebuildSandboxRenderGeometry();
            updateSandboxInstancesAndTlas();
            std::printf("[pickaxe] broke body %d (%s) -> %d fracture shards profile=%s\n", idx,
                assetName.c_str(), shardCount, profile.name);
            return 0;
        }
    }
    // Final hit: medieval kit pieces and Phase 4 building structure pieces break
    // into material-matched chunks.
    const bool isBuildingStructurePiece = rec->id >= 4200u && rec->id < 4500u &&
        (rec->meta.supportTag == "structure" || rec->meta.supportTag == "foundation");
    const bool isInnFurniture = rec->id >= 4200u && rec->id < 4500u &&
        rec->name.rfind("inn_prop_", 0) == 0;
    if ((rec->id >= 3001u && rec->id <= 3022u) || isBuildingStructurePiece || isInnFurniture) {
        const MeshAsset* mesh = assets_.findMesh(rec->mesh);
        if (mesh != nullptr) {
            auto msBetween = [](std::chrono::steady_clock::time_point a,
                                std::chrono::steady_clock::time_point b) {
                return std::chrono::duration<double, std::milli>(b - a).count();
            };
            const auto breakStart = std::chrono::steady_clock::now();
            const glm::vec3 breakPos(body.current[3]);
            requestLightHistoryReset(breakPos, 3.0f);
            spawnDustCloud(breakPos, 1.6f, 38,
                mesh->materialIndex == 5u ? 1u : (mesh->materialIndex == 7u ? 2u : 0u));
            const size_t firstNewBody = sandboxBodies_.size();
            const uint64_t brokenOwnerPid = body.persistentId;
            const int chunkCount = spawnProceduralFractureChunks(*rec, *mesh, body, chipPos, dir,
                std::max(settings_.pickaxeImpulse, 0.2f) * profile.impulseScale);
            const auto afterSpawn = std::chrono::steady_clock::now();
            if (chunkCount > 0) {
                reattachDecalsAfterBreak(brokenOwnerPid, firstNewBody);
                removeSandboxBodyAt(static_cast<size_t>(idx));
                sandboxApplyStructuralCollapse(breakPos,
                    std::max(settings_.pickaxeDamageRadius, 0.2f));
                const auto afterCollapse = std::chrono::steady_clock::now();
                const uint32_t chipMat = (mesh->materialIndex >= 4u && mesh->materialIndex <= 7u)
                    ? mesh->materialIndex : 4u;
                spawnFractureChips(chipPos, dir, profile.chipCount, profile.chipScale * 1.4f, chipMat);
                playImpactSoundAt(static_cast<int>(chipMat), 1.0f, breakPos);
                playImpactPair(kToolIron, static_cast<int>(chipMat), 1.0f, &breakPos);
                playCollapseSound(static_cast<int>(chipMat), 0.9f, 1.0f);
                if (isBuildingStructurePiece || (rec->id >= 3001u && rec->id <= 3022u)) {
                    impactAudioBreakWall(breakPos,
                        std::max(settings_.pickaxeDamageRadius, 0.5f));
                }
                if (!refreshSandboxRenderGeometry()) rebuildSandboxRenderGeometry();
                const auto afterRefresh = std::chrono::steady_clock::now();
                updateSandboxInstancesAndTlas();
                const auto endT = std::chrono::steady_clock::now();
                const double totalMs = msBetween(breakStart, endT);
                std::printf("[perf] kit fracture cpu %.2f ms (spawn %.2f collapse %.2f refresh %.2f tlas %.2f) chunks=%d profile=%s\n",
                    totalMs, msBetween(breakStart, afterSpawn),
                    msBetween(afterSpawn, afterCollapse),
                    msBetween(afterCollapse, afterRefresh), msBetween(afterRefresh, endT),
                    chunkCount, profile.name);
                if (!firstBreakTimingLogged_) {
                    firstBreakTimingLogged_ = true;
#ifdef NDEBUG
                    constexpr float kFirstBreakBudgetMs = 25.0f;
                    std::printf("[warm] first break kit cpu %.2f ms (budget %.0f ms) -> %s\n",
                        totalMs, static_cast<double>(kFirstBreakBudgetMs),
                        totalMs < kFirstBreakBudgetMs ? "PASS" : "FAIL");
#else
                    // The 25 ms budget is a Release target; Debug builds carry iterator, allocator
                    // and Jolt debug checks, so they report the timing without a verdict.
                    std::printf("[warm] first break kit cpu %.2f ms (release budget 25 ms; "
                        "debug build timing only)\n", totalMs);
#endif
                }
                std::printf("[pickaxe] broke body %d (%s) -> %d fracture chunks profile=%s\n", idx,
                    assetName.c_str(), chunkCount, profile.name);
                return 0;
            }
        }
    }
    // Final hit: convert to dynamic Jolt rubble and knock it away.
    if (isLightProp) {
        body.lightExtinguished = true;
        std::printf("[slice5] extinguished light on %s\n", assetName.c_str());
    }
    body.isRubble = true;
    body.rubbleSeq = ++rubbleSeqCounter_;
    if (body.anchored && physicsActive_ && body.staticIndex >= 0) {
        physics_.removeStaticBodyByIndex(body.staticIndex);
        body.staticIndex = -1;
        body.anchored = false;
        body.awake = true;
        body.sleeping = false;
        SandboxPhysicsBodyDesc desc;
        desc.assetId = body.assetId;
        desc.colliderType = ColliderType::Box;
        desc.mass = std::max(rec->meta.mass, 1.0f) * profile.massScale;
        desc.friction = rec->meta.friction;
        desc.restitution = rec->meta.restitution;
        desc.transform = body.current;
        desc.halfExtents = body.halfExtents;
        glm::vec3 knock(dir.x, 0.25f + std::fabs(dir.y) * 0.2f, dir.z);
        if (glm::dot(knock, knock) < 1e-6f) knock = glm::vec3(0.0f, 1.0f, 0.0f);
        knock = glm::normalize(knock);
        const float impulse = std::max(settings_.pickaxeImpulse, 0.1f) * profile.impulseScale;
        desc.linearVelocity = knock * impulse * 0.4f;
        desc.angularVelocity = glm::vec3(0.4f, 0.3f, -0.5f) * impulse;
        if (isTree) {
            // Choppable tree: tip the trunk toward the swing direction.
            glm::vec3 tipAxis = glm::cross(glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(dir.x, 0.0f, dir.z));
            if (glm::dot(tipAxis, tipAxis) < 1e-4f) tipAxis = glm::vec3(1.0f, 0.0f, 0.0f);
            desc.linearVelocity = glm::vec3(dir.x, 0.0f, dir.z) * 0.8f + glm::vec3(0.0f, 0.3f, 0.0f);
            desc.angularVelocity = glm::normalize(tipAxis) * 2.4f;
            desc.mass = std::max(rec->meta.mass, 40.0f) * 0.6f;
        }
        std::string err;
        const int pidx = physics_.addBody(desc, err);
        if (pidx >= 0) {
            body.physicsIndex = pidx;
        } else {
            std::fprintf(stderr, "[pickaxe] break body failed: %s\n", err.c_str());
        }
    }
    rebuildSandboxRenderGeometry();
    updateSandboxInstancesAndTlas();
    const glm::vec3 breakCenter(body.current[3]);
    sandboxApplyStructuralCollapse(breakCenter, std::max(settings_.pickaxeDamageRadius, 0.2f));
    sandboxApplyImpulseAt(glm::vec3(body.current[3]),
        std::max(settings_.pickaxeDamageRadius, 0.2f), std::max(settings_.pickaxeImpulse, 0.1f));
    if (isTree) {
        const float groundY = sandboxTerrainHeightAt(breakCenter.x, breakCenter.z);
        spawnStumpAt(glm::vec3(breakCenter.x, groundY, breakCenter.z), 0.0f);
    }
    spawnDebrisChips(chipPos, dir, isTree ? 5 : profile.chipCount,
        isTree ? 0.12f : profile.chipScale * 1.5f);
    rebuildSandboxRenderGeometry();
    updateSandboxInstancesAndTlas();
    playImpactSoundAt(targetSoundMat, 1.0f, breakCenter);
    playImpactPair(kToolIron, targetSoundMat, 1.0f, &breakCenter);
    playCollapseSound(targetSoundMat, 0.9f, 1.0f);
    if (!isTree && (profile.material == BreakMaterial::AshlarBlock ||
        profile.material == BreakMaterial::Brick ||
        profile.material == BreakMaterial::PlasterInfill ||
        profile.material == BreakMaterial::TimberBeam)) {
        impactAudioBreakWall(breakCenter, std::max(settings_.pickaxeDamageRadius, 0.5f));
    }
    requestLightHistoryReset(breakCenter, 2.5f);
    spawnDustCloud(breakCenter, 1.3f, 28,
        (profile.material == BreakMaterial::TimberBeam || profile.material == BreakMaterial::PlankDoor) ? 1u
        : (profile.material == BreakMaterial::CobblePaving ? 2u : 0u));
    std::printf("[pickaxe] broke body %d (%s) -> dynamic rubble%s profile=%s\n", idx,
        assetName.c_str(), isTree ? " (tree felled, stump left)" : "", profile.name);
    return 0;
}

MeshletRenderer::SandboxStructureReport MeshletRenderer::sandboxStructureReport() const {
    SandboxStructureReport report;
    if (!sandboxActive_) return report;
    struct SupportBox {
        bool anchored = false;
        bool foundation = false;
        glm::vec3 bmin{0.0f};
        glm::vec3 bmax{0.0f};
    };
    const size_t n = sandboxBodies_.size();
    std::vector<SupportBox> boxes(n);
    for (size_t i = 0; i < n; ++i) {
        const SandboxBody& body = sandboxBodies_[i];
        if (!body.anchored || body.staticIndex < 0) continue;
        const AssetRecord* rec = assets_.findAsset(body.assetId);
        const MeshAsset* mesh = (rec != nullptr) ? assets_.findMesh(rec->mesh) : nullptr;
        if (rec == nullptr || mesh == nullptr) continue;
        const PlacementObb ob = placementObbFromTransform(body.current, mesh->boundsMin,
            mesh->boundsMax);
        glm::vec3 halfW(0.0f);
        for (int a = 0; a < 3; ++a) {
            for (int k = 0; k < 3; ++k) halfW[k] += std::fabs(ob.axes[a][k]) * ob.half[a];
        }
        SupportBox sb;
        sb.anchored = true;
        sb.bmin = ob.center - halfW;
        sb.bmax = ob.center + halfW;
        sb.foundation = rec->meta.supportTag == "foundation" ||
            rec->name == "stone_foundation" || rec->name == "cobble_slab";
        boxes[i] = sb;
        ++report.anchored;
    }
    auto touchesGround = [&](const SupportBox& b) -> bool {
        if (b.foundation) return true;
        const float cx = 0.5f * (b.bmin.x + b.bmax.x);
        const float cz = 0.5f * (b.bmin.z + b.bmax.z);
        const float ground = sandboxTerrainHeightAt(cx, cz);
        return b.bmin.y <= ground + 0.45f;
    };
    std::vector<uint8_t> supported(n, 0u);
    std::vector<size_t> queue;
    queue.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        if (boxes[i].anchored && touchesGround(boxes[i]) &&
            !sandboxBodies_[i].pendingCollapse) {
            supported[i] = 1u;
            queue.push_back(i);
        }
    }
    for (size_t qi = 0; qi < queue.size(); ++qi) {
        const SupportBox& sup = boxes[queue[qi]];
        for (size_t j = 0; j < n; ++j) {
            if (supported[j] != 0u || !boxes[j].anchored ||
                sandboxBodies_[j].pendingCollapse) continue;
            const SupportBox& a = boxes[j];
            if (a.bmin.y < sup.bmin.y) continue;
            if (sup.bmax.y < a.bmin.y - 0.45f || sup.bmax.y > a.bmin.y + 0.45f) continue;
            const float ox = std::min(a.bmax.x, sup.bmax.x) - std::max(a.bmin.x, sup.bmin.x);
            const float oz = std::min(a.bmax.z, sup.bmax.z) - std::max(a.bmin.z, sup.bmin.z);
            if (ox <= 0.0f || oz <= 0.0f) continue;
            const float areaA = (a.bmax.x - a.bmin.x) * (a.bmax.z - a.bmin.z);
            const float areaSup = (sup.bmax.x - sup.bmin.x) * (sup.bmax.z - sup.bmin.z);
            const float contact = ox * oz;
            if (contact < 0.22f * std::min(areaA, areaSup)) continue;
            supported[j] = 1u;
            queue.push_back(j);
        }
    }
    for (size_t i = 0; i < n; ++i) {
        if (!boxes[i].anchored) continue;
        if (supported[i] != 0u) {
            ++report.supported;
        } else if (sandboxBodies_[i].pendingCollapse) {
            ++report.pending;
        } else {
            const AssetRecord* rec = assets_.findAsset(sandboxBodies_[i].assetId);
            report.unsupportedBodyIndices.push_back(static_cast<uint32_t>(i));
            report.unsupportedNames.push_back(rec ? rec->name : std::string("?"));
        }
    }
    return report;
}

int MeshletRenderer::sandboxApplyStructuralCollapse(const glm::vec3& impactCenter, float radius) {
    if (!sandboxActive_ || !physicsActive_) return 0;
    HITCH_SCOPE("destruction.collapse");
    // Losing one piece can only drop what stands near it. Checking the whole map made every
    // break cost a terrain march per object, and brought down unrelated far-away props.
    constexpr float kRegion = 24.0f;       // pieces that may fall
    constexpr float kRegionBorder = 32.0f; // pieces outside kRegion count as standing
    struct SupportBox {
        bool anchored = false;
        bool foundation = false;
        bool standing = false;
        glm::vec3 bmin{0.0f};
        glm::vec3 bmax{0.0f};
    };
    const size_t n = sandboxBodies_.size();
    std::vector<SupportBox> boxes(n);
    std::vector<size_t> nearby;
    for (size_t i = 0; i < n; ++i) {
        const SandboxBody& body = sandboxBodies_[i];
        if (!body.anchored || body.staticIndex < 0) continue;
        const glm::vec2 offset(body.current[3].x - impactCenter.x, body.current[3].z - impactCenter.z);
        const float reach = std::max(body.halfExtents.x, body.halfExtents.z);
        const float edgeDist = glm::length(offset) - reach;
        if (edgeDist > kRegionBorder) continue;
        const AssetRecord* rec = assets_.findAsset(body.assetId);
        const MeshAsset* mesh = (rec != nullptr) ? assets_.findMesh(rec->mesh) : nullptr;
        if (rec == nullptr || mesh == nullptr) continue;
        const PlacementObb ob = placementObbFromTransform(body.current, mesh->boundsMin,
            mesh->boundsMax);
        glm::vec3 halfW(0.0f);
        for (int a = 0; a < 3; ++a) {
            for (int k = 0; k < 3; ++k) {
                halfW[k] += std::fabs(ob.axes[a][k]) * ob.half[a];
            }
        }
        SupportBox sb;
        sb.anchored = true;
        sb.standing = edgeDist > kRegion;
        sb.bmin = ob.center - halfW;
        sb.bmax = ob.center + halfW;
        sb.foundation = rec->meta.supportTag == "foundation" ||
            rec->name == "stone_foundation" || rec->name == "cobble_slab";
        boxes[i] = sb;
        nearby.push_back(i);
    }
    auto touchesGround = [&](const SupportBox& b) -> bool {
        if (b.foundation || b.standing) return true;
        const float cx = 0.5f * (b.bmin.x + b.bmax.x);
        const float cz = 0.5f * (b.bmin.z + b.bmax.z);
        const float ground = sandboxTerrainHeightAt(cx, cz);
        return b.bmin.y <= ground + 0.45f;
    };
    std::vector<uint8_t> supported(n, 0u);
    std::vector<size_t> queue;
    queue.reserve(n);
    for (size_t i : nearby) {
        if (boxes[i].anchored && touchesGround(boxes[i]) &&
            !sandboxBodies_[i].pendingCollapse) {
            supported[i] = 1u;
            queue.push_back(i);
        }
    }
    // Connectivity pass: a piece is supported when it rests on a supported
    // piece (top of supporter near bottom of piece, footprints overlapping).
    for (size_t qi = 0; qi < queue.size(); ++qi) {
        const SupportBox& sup = boxes[queue[qi]];
        for (size_t j : nearby) {
            if (supported[j] != 0u || !boxes[j].anchored ||
                sandboxBodies_[j].pendingCollapse) continue;
            const SupportBox& a = boxes[j];
            if (a.bmin.y < sup.bmin.y) continue;
            if (sup.bmax.y < a.bmin.y - 0.45f || sup.bmax.y > a.bmin.y + 0.45f) continue;
            const float ox = std::min(a.bmax.x, sup.bmax.x) - std::max(a.bmin.x, sup.bmin.x);
            const float oz = std::min(a.bmax.z, sup.bmax.z) - std::max(a.bmin.z, sup.bmin.z);
            if (ox <= 0.0f || oz <= 0.0f) continue;
            // Require a meaningful bearing area: a 0.2 m corner graze against a
            // perpendicular wall must not count as support for a 2 m slab.
            const float areaA = (a.bmax.x - a.bmin.x) * (a.bmax.z - a.bmin.z);
            const float areaSup = (sup.bmax.x - sup.bmin.x) * (sup.bmax.z - sup.bmin.z);
            const float contact = ox * oz;
            if (contact < 0.22f * std::min(areaA, areaSup)) continue;
            supported[j] = 1u;
            queue.push_back(j);
        }
    }
    int scheduled = 0;
    for (size_t i : nearby) {
        if (!boxes[i].anchored || supported[i] != 0u) continue;
        SandboxBody& body = sandboxBodies_[i];
        if (body.pendingCollapse) continue;
        const AssetRecord* rec = assets_.findAsset(body.assetId);
        if (rec == nullptr) continue;
        const glm::vec3 piecePos(body.current[3]);
        const float dist = glm::length(piecePos - impactCenter);
        body.pendingCollapse = true;
        body.collapseDelay = std::clamp(0.10f + dist * 0.12f, 0.10f, 0.60f) +
            0.03f * static_cast<float>(i % 3u);
        ++scheduled;
    }
    if (radius > 0.0f) {
        const glm::vec3 rv(std::max(radius, 0.2f));
        physics_.activateBodiesInAABB(impactCenter - rv, impactCenter + rv);
    }
    size_t anchoredCount = 0;
    size_t supportedCount = 0;
    for (size_t i = 0; i < n; ++i) {
        if (boxes[i].anchored) ++anchoredCount;
        if (supported[i] != 0u) ++supportedCount;
    }
    std::printf("[collapse] BFS connectivity from (%.2f %.2f %.2f): %d unsupported piece(s) scheduled for load failure (anchored=%zu supported=%zu groundQueue=%zu)\n",
        static_cast<double>(impactCenter.x), static_cast<double>(impactCenter.y),
        static_cast<double>(impactCenter.z), scheduled, anchoredCount, supportedCount, queue.size());
    return scheduled;
}

bool MeshletRenderer::convertAnchoredBodyToDynamic(size_t index) {
    if (index >= sandboxBodies_.size()) return false;
    SandboxBody& body = sandboxBodies_[index];
    const AssetRecord* rec = assets_.findAsset(body.assetId);
    if (rec == nullptr) return false;
    if (body.staticIndex >= 0) {
        physics_.removeStaticBodyByIndex(body.staticIndex);
        body.staticIndex = -1;
    }
    body.anchored = false;
    body.awake = true;
    body.sleeping = false;
    body.pendingCollapse = false;
    if (!physicsActive_) return true;
    SandboxPhysicsBodyDesc desc;
    desc.assetId = body.assetId;
    desc.colliderType = ColliderType::Box;
    desc.mass = std::max(rec->meta.mass, 1.0f);
    desc.friction = rec->meta.friction;
    desc.restitution = rec->meta.restitution;
    desc.transform = body.current;
    desc.halfExtents = body.halfExtents;
    desc.linearVelocity = glm::vec3(0.0f, -0.10f, 0.0f);
    const float wobble = static_cast<float>((index % 5u)) - 2.0f;
    desc.angularVelocity = glm::vec3(0.06f * wobble, 0.04f, -0.05f * wobble);
    std::string err;
    const int pidx = physics_.addBody(desc, err);
    if (pidx >= 0) {
        body.physicsIndex = pidx;
        physics_.setGravityFactor(pidx, 1.0f);
        return true;
    }
    std::fprintf(stderr, "[collapse] body %zu (%s) failed: %s\n", index,
        rec->name.c_str(), err.c_str());
    return false;
}

int MeshletRenderer::sandboxApplyImpulseAt(const glm::vec3& center, float radius,
                                           float strength) {
    if (!sandboxActive_ || !physicsActive_) return 0;
    return physics_.applyRadialImpulse(center, radius, strength);
}

bool MeshletRenderer::sandboxBodyAnchored(uint32_t bodyIndex) const {
    if (bodyIndex >= sandboxBodies_.size()) return true;
    return sandboxBodies_[bodyIndex].anchored;
}

float MeshletRenderer::sandboxBodyMass(uint32_t bodyIndex) const {
    if (bodyIndex >= sandboxBodies_.size()) return 0.0f;
    const AssetRecord* rec = assets_.findAsset(sandboxBodies_[bodyIndex].assetId);
    if (rec == nullptr) return 0.0f;
    if (sandboxBodies_[bodyIndex].breakSource != kInvalidAssetId && !sandboxBodies_[bodyIndex].anchored) {
        return brokenPieceMass(sandboxBodies_[bodyIndex]);
    }
    return std::max(rec->meta.mass, 0.05f);
}

bool MeshletRenderer::sandboxBodyBounds(uint32_t bodyIndex, glm::vec3& outCenter,
                                        float& outRadius) const {
    if (bodyIndex >= sandboxBodies_.size()) return false;
    const SandboxBody& body = sandboxBodies_[bodyIndex];
    const MeshAsset* mesh = assets_.findMesh(body.mesh);
    const glm::vec3 localCenter = mesh != nullptr
        ? (mesh->boundsMin + mesh->boundsMax) * 0.5f : glm::vec3(0.0f);
    const glm::vec3 localHalf = mesh != nullptr
        ? (mesh->boundsMax - mesh->boundsMin) * 0.5f : body.halfExtents;
    const glm::mat4& m = body.current;
    outCenter = glm::vec3(m * glm::vec4(localCenter, 1.0f));
    // Horizontal world extents of the transformed box; the smaller one is the
    // body's thickness footprint used for melee proximity tolerance.
    const float halfX = std::fabs(m[0][0]) * localHalf.x +
        std::fabs(m[1][0]) * localHalf.y + std::fabs(m[2][0]) * localHalf.z;
    const float halfZ = std::fabs(m[0][2]) * localHalf.x +
        std::fabs(m[1][2]) * localHalf.y + std::fabs(m[2][2]) * localHalf.z;
    outRadius = std::clamp(std::min(halfX, halfZ), 0.15f, 2.0f);
    return true;
}

bool MeshletRenderer::sandboxBodyLocalBounds(uint32_t bodyIndex, glm::vec3& outMin,
                                             glm::vec3& outMax) const {
    if (bodyIndex >= sandboxBodies_.size()) return false;
    const SandboxBody& body = sandboxBodies_[bodyIndex];
    const MeshAsset* mesh = assets_.findMesh(body.mesh);
    if (mesh == nullptr) return false;
    outMin = mesh->boundsMin;
    outMax = mesh->boundsMax;
    return true;
}

bool MeshletRenderer::sandboxMakeBodyDynamic(uint32_t bodyIndex) {
    if (!sandboxActive_ || bodyIndex >= sandboxBodies_.size()) return false;
    SandboxBody& body = sandboxBodies_[bodyIndex];
    if (!body.anchored) return true;
    const AssetRecord* rec = assets_.findAsset(body.assetId);
    if (rec == nullptr) return false;
    if (body.staticIndex >= 0) {
        physics_.removeStaticBodyByIndex(body.staticIndex);
        body.staticIndex = -1;
    }
    body.anchored = false;
    body.awake = true;
    body.sleeping = false;
    if (physicsActive_) {
        SandboxPhysicsBodyDesc desc;
        desc.assetId = body.assetId;
        desc.colliderType = rec->meta.colliderType;
        desc.mass = std::max(rec->meta.mass, 0.05f);
        desc.friction = rec->meta.friction;
        desc.restitution = rec->meta.restitution;
        desc.transform = body.current;
        desc.linearVelocity = body.linearVelocity;
        desc.angularVelocity = body.angularVelocity;
        desc.halfExtents = body.halfExtents;
        std::string err;
        const int pidx = physics_.addBody(desc, err);
        if (pidx < 0) {
            std::fprintf(stderr, "[carry] dynamic body conversion failed: %s\n", err.c_str());
            return false;
        }
        body.physicsIndex = pidx;
    }
    return true;
}

bool MeshletRenderer::sandboxCarryBodyTo(uint32_t bodyIndex, const glm::vec3& holdPos,
                                        const glm::vec3& linearVelocity) {
    if (!sandboxActive_ || bodyIndex >= sandboxBodies_.size()) return false;
    if (!sandboxMakeBodyDynamic(bodyIndex)) return false;
    SandboxBody& body = sandboxBodies_[bodyIndex];
    glm::mat4 m = body.current;
    m[3] = glm::vec4(holdPos, 1.0f);
    body.current = m;
    body.previous = m;
    body.linearVelocity = linearVelocity;
    body.angularVelocity = glm::vec3(0.0f);
    body.awake = true;
    body.sleeping = false;
    if (physicsActive_ && body.physicsIndex >= 0) {
        physics_.setGravityFactor(body.physicsIndex, 0.0f);
        physics_.setBodyTransformByIndex(body.physicsIndex, m, linearVelocity);
    }
    updateSandboxInstancesAndTlas();
    return true;
}

bool MeshletRenderer::sandboxDropBody(uint32_t bodyIndex) {
    if (!sandboxActive_ || bodyIndex >= sandboxBodies_.size()) return false;
    SandboxBody& body = sandboxBodies_[bodyIndex];
    body.linearVelocity = glm::vec3(0.0f);
    body.angularVelocity = glm::vec3(0.0f);
    body.awake = true;
    body.sleeping = false;
    if (physicsActive_ && body.physicsIndex >= 0) {
        physics_.setGravityFactor(body.physicsIndex, 1.0f);
        physics_.setBodyVelocityByIndex(body.physicsIndex, glm::vec3(0.0f), glm::vec3(0.0f));
    }
    return true;
}

bool MeshletRenderer::sandboxThrowBody(uint32_t bodyIndex, const glm::vec3& velocity,
                                       const glm::vec3& angularVelocity) {
    if (!sandboxActive_ || bodyIndex >= sandboxBodies_.size()) return false;
    if (!sandboxMakeBodyDynamic(bodyIndex)) return false;
    SandboxBody& body = sandboxBodies_[bodyIndex];
    body.linearVelocity = velocity;
    body.angularVelocity = angularVelocity;
    body.awake = true;
    body.sleeping = false;
    if (physicsActive_ && body.physicsIndex >= 0) {
        physics_.setGravityFactor(body.physicsIndex, 1.0f);
        if (!physics_.setBodyVelocityByIndex(body.physicsIndex, velocity, angularVelocity)) {
            return false;
        }
    }
    return true;
}

float MeshletRenderer::sandboxOverheadLoadAt(const glm::vec3& footPos, float radius,
                                             int ignoreBodyIndex) const {
    if (!sandboxActive_) return 0.0f;
    const float r2 = radius * radius;
    float load = 0.0f;
    for (size_t i = 0; i < sandboxBodies_.size(); ++i) {
        if (static_cast<int>(i) == ignoreBodyIndex) continue;
        const SandboxBody& body = sandboxBodies_[i];
        if (body.anchored) continue;
        const AssetRecord* rec = assets_.findAsset(body.assetId);
        if (rec == nullptr || rec->meta.mass <= 0.0f) continue;
        const glm::vec3 p(body.current[3]);
        const float dx = p.x - footPos.x;
        const float dz = p.z - footPos.z;
        if (dx * dx + dz * dz > r2) continue;
        const float dy = p.y - footPos.y;
        if (dy < 0.85f || dy > 2.4f) continue;
        load += rec->meta.mass;
    }
    return load;
}

int MeshletRenderer::sandboxPushOffLoadAt(const glm::vec3& footPos, float radius,
                                          float strength) {
    if (!sandboxActive_ || !physicsActive_) return 0;
    return physics_.applyRadialImpulse(footPos + glm::vec3(0.0f, 1.1f, 0.0f), radius, strength);
}

bool MeshletRenderer::sandboxStepCharacter(const glm::vec3& footPos, bool resetPosition,
                                           float dt, const glm::vec3& desiredVel,
                                           float jumpSpeed, bool& outGrounded,
                                           glm::vec3& outFootPos) {
    outGrounded = false;
    outFootPos = footPos;
    if (!sandboxActive_ || !physicsActive_) return false;
    if (resetPosition) {
        physics_.destroyCharacter();
    }
    if (!physics_.characterInitialized()) {
        if (!physics_.createCharacter(footPos, 0.30f, 0.55f)) return false;
    }
    glm::vec3 vel(0.0f);
    physics_.updateCharacter(dt, desiredVel, jumpSpeed, outGrounded, vel);
    outFootPos = physics_.characterFootPosition();
    return true;
}

void MeshletRenderer::sandboxResetCharacter() {
    physics_.destroyCharacter();
}

void MeshletRenderer::scriptedCollapseKeep() {
    if (!sandboxActive_) return;
    size_t converted = 0;
    for (SandboxBody& body : sandboxBodies_) {
        if (!body.anchored) continue;
        const glm::vec3 p(body.current[3]);
        if (p.x < -8.0f || p.x > -2.0f || p.z < -5.0f || p.z > 1.0f) continue;
        if (p.y < 2.2f) continue;
        const AssetRecord* rec = assets_.findAsset(body.assetId);
        if (rec == nullptr) continue;
        if (physicsActive_ && body.staticIndex >= 0) {
            physics_.removeStaticBodyByIndex(body.staticIndex);
            body.staticIndex = -1;
        }
        body.anchored = false;
        body.awake = true;
        body.sleeping = false;
        if (physicsActive_) {
            SandboxPhysicsBodyDesc desc;
            desc.assetId = body.assetId;
            desc.colliderType = ColliderType::Box;
            desc.mass = std::max(rec->meta.mass, 1.0f);
            desc.friction = rec->meta.friction;
            desc.restitution = rec->meta.restitution;
            desc.transform = body.current;
            desc.halfExtents = body.halfExtents;
            desc.linearVelocity = glm::vec3(0.9f, 0.0f, 0.6f);
            desc.angularVelocity = glm::vec3(0.25f, 0.0f, -0.35f);
            std::string err;
            const int pidx = physics_.addBody(desc, err);
            if (pidx >= 0) {
                body.physicsIndex = pidx;
            } else {
                std::fprintf(stderr, "[sandbox] collapse body failed: %s\n", err.c_str());
            }
        }
        ++converted;
    }
    std::printf("[sandbox] scripted collapse: %zu upper keep pieces -> dynamic rubble\n",
        converted);
}

size_t MeshletRenderer::sandboxAnchoredCount() const {
    size_t n = 0;
    for (const SandboxBody& body : sandboxBodies_) {
        if (body.anchored) ++n;
    }
    return n;
}

size_t MeshletRenderer::sandboxDynamicCount() const {
    size_t n = 0;
    for (const SandboxBody& body : sandboxBodies_) {
        if (!body.anchored && body.physicsIndex >= 0) ++n;
    }
    return n;
}

MeshletRenderer::RtBudget MeshletRenderer::rtBudget() const {
    RtBudget b;
    if (accelManagerReady_) {
        b.blasCount = accelManager_.blasCount();
        b.tlasInstances = accelManager_.tlasInstanceCount();
        b.vramMiB = static_cast<double>(accelManager_.vramBytes()) / (1024.0 * 1024.0);
    }
    return b;
}

MeshletRenderer::PerfSnapshot MeshletRenderer::perfSnapshot() const {
    PerfSnapshot s;
    const double cpuFrames = static_cast<double>(std::max<uint64_t>(sandboxCpuFrames_, 1u));
    s.cpuMeshMs = cpuMeshMs_ / cpuFrames;
    s.cpuPhysicsMs = cpuPhysicsStepMs_ / cpuFrames;
    s.cpuMeshShapeMs = cpuMeshShapeSwapMs_ / cpuFrames;
    s.cpuBlasMs = cpuBlasBuildMs_ / cpuFrames;
    s.cpuTlasMs = cpuTlasUpdateMs_ / cpuFrames;
    const double gpuFrames = profiledFrames_ > 0 ? static_cast<double>(profiledFrames_) : 1.0;
    s.gpuTotalMs = sumTotalMs_ / gpuFrames;
    s.gpuCullMs = sumCullMs_ / gpuFrames;
    s.gpuVisibilityMs = sumVisibilityMs_ / gpuFrames;
    s.gpuResolveMs = sumResolveMs_ / gpuFrames;
    s.gpuGiMs = sumGiMs_ / gpuFrames;
    s.gpuDenoiseMs = (sumReblurMs_ + sumSigmaMs_) / gpuFrames;
    s.gpuVolumetricMs = sumVolumetricMs_ / gpuFrames;
    s.gpuExposureMs = sumExposureMs_ / gpuFrames;
    s.gpuTaaMs = sumTaaMs_ / gpuFrames;
    s.gpuTonemapMs = sumTonemapMs_ / gpuFrames;
    s.gpuHizMs = sumHiZMs_ / gpuFrames;
    s.gpuRainDepthMs = sumRainDepthMs_ / gpuFrames;
    s.frames = profiledFrames_;
    s.lastExposure = lastExposure_;
    s.lastAvgLuminance = lastAvgLuminance_;
    s.lensWetness = lensRuntime_.wetness;
    s.camExposed = lensRuntime_.lastCamExposed;
    return s;
}
