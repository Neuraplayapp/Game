// Minimal black-box Vulkan integration for NVIDIA NRD v4.18.0.
// Owns the NRD instance, compute pipelines, permanent/transient texture pools,
// samplers and per-frame descriptor/constant arenas. The renderer passes its
// G-buffer and GI pack targets by view; NRD writes into the supplied outputs.
#pragma once

#include <vulkan/vulkan.h>
#include <vk_mem_alloc.h>

#include <cstdint>
#include <string>
#include <vector>

namespace nrd {
struct Instance;
}

class NrdVkDenoiser {
public:
    static constexpr uint32_t kReblurIdentifier = 1;
    static constexpr uint32_t kSigmaIdentifier = 2;

    struct FrameParams {
        VkImageView motionView = VK_NULL_HANDLE;
        VkImageView viewZView = VK_NULL_HANDLE;
        VkImageView normalRoughView = VK_NULL_HANDLE;
        VkImageView diffInputView = VK_NULL_HANDLE;
        VkImageView specInputView = VK_NULL_HANDLE;
        VkImageView penumbraView = VK_NULL_HANDLE;
        VkImageView diffOutView = VK_NULL_HANDLE;
        VkImageView specOutView = VK_NULL_HANDLE;
        VkImageView shadowOutView = VK_NULL_HANDLE;
        VkImageLayout motionLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        VkImageLayout viewZLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        VkImageLayout normalRoughLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        uint32_t width = 0;
        uint32_t height = 0;
        float viewToClip[16] = {};
        float prevViewToClip[16] = {};
        float worldToView[16] = {};
        float prevWorldToView[16] = {};
        float cameraJitter[2] = {};
        float cameraJitterPrev[2] = {};
        float lightDir[3] = {0.0f, 1.0f, 0.0f};
        float timeDeltaSeconds = 1.0f / 60.0f;
    };

    bool init(VkDevice device, VmaAllocator allocator, VkQueue queue, uint32_t queueFamily,
              VkPhysicalDevice physicalDevice);
    void shutdown();
    bool resize(uint32_t width, uint32_t height);
    void requestReset() { resetRequested_ = true; }

    bool beginFrame(const FrameParams& params);
    bool recordGroup(VkCommandBuffer cmd, uint32_t identifier);

    bool initialized() const { return initialized_; }
    uint32_t width() const { return width_; }
    uint32_t height() const { return height_; }
    const std::string& error() const { return error_; }

private:
    struct Pipeline {
        VkDescriptorSetLayout set0Layout = VK_NULL_HANDLE;
        VkPipelineLayout layout = VK_NULL_HANDLE;
        VkPipeline pipeline = VK_NULL_HANDLE;
        bool hasConstantData = false;
        uint32_t textureCount = 0;
        uint32_t storageCount = 0;
    };
    struct PoolImage {
        VkImage image = VK_NULL_HANDLE;
        VmaAllocation allocation = VK_NULL_HANDLE;
        VkImageView view = VK_NULL_HANDLE;
    };

    void destroyPipelines();
    void destroyPools();
    void destroyArena();
    void setError(const char* context, VkResult result);
    void setError(const std::string& context, VkResult result);
    void setError(const std::string& message);

    VkDevice device_ = VK_NULL_HANDLE;
    VmaAllocator allocator_ = VK_NULL_HANDLE;
    VkQueue queue_ = VK_NULL_HANDLE;
    uint32_t queueFamily_ = 0;
    nrd::Instance* instance_ = nullptr;

    bool initialized_ = false;
    bool poolsNeedInit_ = false;
    bool resetRequested_ = true;
    uint32_t width_ = 0;
    uint32_t height_ = 0;
    uint32_t frameIndex_ = 0;

    uint32_t samplerOffset_ = 0;
    uint32_t textureOffset_ = 20;
    uint32_t constantBufferOffset_ = 2;
    uint32_t storageOffset_ = 3;
    uint32_t constantBufferMaxSize_ = 0;
    uint32_t samplersNum_ = 0;

    VkDescriptorSetLayout set1Layout_ = VK_NULL_HANDLE;
    VkDescriptorPool descriptorPool_ = VK_NULL_HANDLE;
    std::vector<Pipeline> pipelines_;

    VkSampler nearestSampler_ = VK_NULL_HANDLE;
    VkSampler linearSampler_ = VK_NULL_HANDLE;

    VkBuffer cbArena_ = VK_NULL_HANDLE;
    VmaAllocation cbArenaAllocation_ = VK_NULL_HANDLE;
    uint8_t* cbArenaMapped_ = nullptr;
    uint64_t cbStride_ = 256;
    uint32_t maxSlots_ = 256;
    uint32_t nextSlot_ = 0;

    std::vector<PoolImage> permanentPool_;
    std::vector<PoolImage> transientPool_;
    FrameParams current_{};

    std::string error_;
};
