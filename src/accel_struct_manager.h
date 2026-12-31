#pragma once

#include "scene.h"

#include <vulkan/vulkan.h>
#include <vk_mem_alloc.h>

#include <glm/glm.hpp>

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

// TLAS instance mask bits, mirrored in shaders/rt_alpha.glsl.
constexpr uint8_t kRtMaskDefault = 0x1Fu;
constexpr uint8_t kRtMaskTerrain = 0x20u; // the ground itself, on top of the default bits
constexpr uint8_t kRtMaskRoad = 0x40u;
constexpr uint8_t kRtMaskWater = 0x80u; // water surfaces only

struct AccelTlasInstance {
    glm::mat4 transform{1.0f};
    uint32_t blasKey = 0;
    uint32_t instanceCustomIndex = 0;
    // Alpha-cutout cards or an active crack stamp: hits are resolved per texel in the
    // shader (RT_TRAVERSE). Everything else stays force-opaque and costs nothing extra.
    bool nonOpaque = false;
    uint8_t mask = kRtMaskDefault;
};

// Live BLAS/TLAS manager for the sandbox world.
// One BLAS per unique mesh key (terrain chunks + shared prop meshes), rebuilt
// with fast-build on chunk edits. Superseded buffers/AS objects are retired
// after MAX_FRAMES_IN_FLIGHT frames.
class AccelStructManager {
public:
    static constexpr uint32_t kMaxFramesInFlight = 2;

    bool init(VkDevice device, VmaAllocator allocator, VkQueue queue, uint32_t queueFamily,
              VkPhysicalDevice physicalDevice, uint32_t maxTlasInstances,
              std::string& error);
    void shutdown();

    void setFrame(uint64_t frame) { currentFrame_ = frame; }

    bool createOrUpdateBlas(uint32_t key, const Vertex* vertices, uint32_t vertexCount,
                            const uint32_t* indices, uint32_t indexCount, bool preferFastBuild,
                            std::string& error, bool allowUpdate = false);
    bool removeBlas(uint32_t key);
    bool hasBlas(uint32_t key) const;

    // Non-blocking in-frame BLAS refit: copies the new skinned vertices from
    // sourceVertexBuffer into the BLAS vertex buffer and records an
    // UPDATE-mode acceleration structure build into cmd (ALLOW_UPDATE BLAS,
    // persistent scratch, no immediateSubmit / vkQueueWaitIdle).
    bool recordBlasUpdate(VkCommandBuffer cmd, uint32_t key, VkBuffer sourceVertexBuffer,
                          VkDeviceSize sourceOffset, uint32_t vertexCount);

    bool updateTlas(const std::vector<AccelTlasInstance>& instances, std::string& error);
    // Records the TLAS rebuild into an existing frame command buffer.
    bool recordTlasUpdate(VkCommandBuffer cmd, const std::vector<AccelTlasInstance>& instances,
                          std::string& error);
    void flushDeferred(uint64_t frame);

    VkAccelerationStructureKHR tlas() const { return tlas_; }
    uint64_t tlasDeviceAddress() const { return tlasDeviceAddress_; }
    uint32_t blasCount() const { return static_cast<uint32_t>(blasEntries_.size()); }
    uint32_t tlasInstanceCount() const { return lastInstanceCount_; }
    uint64_t vramBytes() const { return vramBytes_; }
    uint64_t blasBuildCount() const { return blasBuilds_; }
    uint64_t blasUpdateCount() const { return blasUpdates_; }
    uint64_t tlasBuildCount() const { return tlasBuilds_; }
    uint64_t deferredDestroyCount() const { return deferredDestroyed_; }

private:
    struct BlasEntry {
        uint32_t key = 0;
        VkAccelerationStructureKHR as = VK_NULL_HANDLE;
        VkBuffer asBuffer = VK_NULL_HANDLE;
        VmaAllocation asAllocation = VK_NULL_HANDLE;
        VkBuffer vertexBuffer = VK_NULL_HANDLE;
        VmaAllocation vertexAllocation = VK_NULL_HANDLE;
        VkBuffer indexBuffer = VK_NULL_HANDLE;
        VmaAllocation indexAllocation = VK_NULL_HANDLE;
        uint64_t deviceAddress = 0;
        uint32_t triangleCount = 0;
        uint32_t vertexCount = 0;
        uint32_t primitiveCount = 0;
        uint64_t vertexAddress = 0;
        uint64_t indexAddress = 0;
        bool updatable = false;
        VkBuffer scratchBuffer = VK_NULL_HANDLE;
        VmaAllocation scratchAllocation = VK_NULL_HANDLE;
        uint64_t scratchAddress = 0;
        VkDeviceSize scratchSize = 0;
        VkDeviceSize bytes = 0;
    };

    struct PendingDestroy {
        uint64_t retireFrame = 0;
        VkAccelerationStructureKHR as = VK_NULL_HANDLE;
        VkBuffer asBuffer = VK_NULL_HANDLE;
        VmaAllocation asAllocation = VK_NULL_HANDLE;
        VkBuffer vertexBuffer = VK_NULL_HANDLE;
        VmaAllocation vertexAllocation = VK_NULL_HANDLE;
        VkBuffer indexBuffer = VK_NULL_HANDLE;
        VmaAllocation indexAllocation = VK_NULL_HANDLE;
        VkBuffer scratchBuffer = VK_NULL_HANDLE;
        VmaAllocation scratchAllocation = VK_NULL_HANDLE;
        VkDeviceSize bytes = 0;
    };

    bool loadFunctions(std::string& error);
    bool immediateSubmit(const std::function<void(VkCommandBuffer)>& record, std::string& error);
    bool createScratch(VkDeviceSize size, VkBuffer& buffer, VmaAllocation& allocation,
                       uint64_t& alignedAddress, std::string& error);
    void destroyBlasResources(BlasEntry& entry);
    void retireBlas(BlasEntry& entry);
    bool createTlasResources(uint32_t maxInstances, std::string& error);
    void destroyTlasResources();

    VkDevice device_ = VK_NULL_HANDLE;
    VmaAllocator allocator_ = VK_NULL_HANDLE;
    VkQueue queue_ = VK_NULL_HANDLE;
    uint32_t queueFamily_ = 0;
    VkPhysicalDevice physicalDevice_ = VK_NULL_HANDLE;
    VkDeviceSize scratchAlignment_ = 256;

    PFN_vkCreateAccelerationStructureKHR pfnCreateAS_ = nullptr;
    PFN_vkDestroyAccelerationStructureKHR pfnDestroyAS_ = nullptr;
    PFN_vkGetAccelerationStructureBuildSizesKHR pfnGetASBuildSizes_ = nullptr;
    PFN_vkCmdBuildAccelerationStructuresKHR pfnCmdBuildAS_ = nullptr;
    PFN_vkGetAccelerationStructureDeviceAddressKHR pfnGetASDeviceAddress_ = nullptr;

    VkCommandPool cmdPool_ = VK_NULL_HANDLE;
    VkCommandBuffer cmd_ = VK_NULL_HANDLE;

    std::unordered_map<uint32_t, BlasEntry> blasEntries_;
    std::vector<PendingDestroy> pending_;

    VkAccelerationStructureKHR tlas_ = VK_NULL_HANDLE;
    VkBuffer tlasBuffer_ = VK_NULL_HANDLE;
    VmaAllocation tlasAllocation_ = VK_NULL_HANDLE;
    VkBuffer tlasInstanceBuffer_ = VK_NULL_HANDLE;
    VmaAllocation tlasInstanceAllocation_ = VK_NULL_HANDLE;
    VkBuffer tlasScratchBuffer_ = VK_NULL_HANDLE;
    VmaAllocation tlasScratchAllocation_ = VK_NULL_HANDLE;
    uint64_t tlasScratchAddress_ = 0;
    uint64_t tlasDeviceAddress_ = 0;
    VkDeviceSize tlasScratchSize_ = 0;
    uint32_t maxTlasInstances_ = 0;
    uint32_t lastInstanceCount_ = 0;
    uint64_t currentFrame_ = 0;
    uint64_t vramBytes_ = 0;
    uint64_t blasBuilds_ = 0;
    uint64_t blasUpdates_ = 0;
    uint64_t tlasBuilds_ = 0;
    uint64_t deferredDestroyed_ = 0;
    VkBuffer tlasStagingBuffer_ = VK_NULL_HANDLE;
    VmaAllocation tlasStagingAllocation_ = VK_NULL_HANDLE;
    void* tlasStagingMapped_ = nullptr;
    VkDeviceSize tlasStagingSize_ = 0;
};
