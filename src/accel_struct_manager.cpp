#include "accel_struct_manager.h"

#include "dlss_runtime.h"

#include <algorithm>
#include <cstring>

namespace {

bool createBuffer(VmaAllocator allocator, VkDeviceSize size, VkBufferUsageFlags usage,
                  bool deviceLocal, VkBuffer& buffer, VmaAllocation& allocation,
                  VmaAllocationInfo* info, std::string& error) {
    VkBufferCreateInfo bufferInfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bufferInfo.size = std::max<VkDeviceSize>(size, 1u);
    bufferInfo.usage = usage;
    bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VmaAllocationCreateInfo allocInfo{};
    if (deviceLocal) {
        allocInfo.usage = VMA_MEMORY_USAGE_AUTO;
        allocInfo.requiredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    } else {
        allocInfo.usage = VMA_MEMORY_USAGE_AUTO;
        allocInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
                          VMA_ALLOCATION_CREATE_MAPPED_BIT;
    }
    const VkResult result = vmaCreateBuffer(allocator, &bufferInfo, &allocInfo, &buffer,
        &allocation, info);
    if (result != VK_SUCCESS) {
        error = "vmaCreateBuffer failed (AS manager)";
        return false;
    }
    return true;
}

VkTransformMatrixKHR toVkTransform(const glm::mat4& m) {
    VkTransformMatrixKHR out{};
    for (int row = 0; row < 3; ++row) {
        for (int col = 0; col < 4; ++col) {
            out.matrix[row][col] = m[col][row];
        }
    }
    return out;
}

} // namespace

bool AccelStructManager::loadFunctions(std::string& error) {
    auto load = [&](const char* name) -> PFN_vkVoidFunction {
        return vkGetDeviceProcAddr(device_, name);
    };
    pfnCreateAS_ = reinterpret_cast<PFN_vkCreateAccelerationStructureKHR>(
        load("vkCreateAccelerationStructureKHR"));
    pfnDestroyAS_ = reinterpret_cast<PFN_vkDestroyAccelerationStructureKHR>(
        load("vkDestroyAccelerationStructureKHR"));
    pfnGetASBuildSizes_ = reinterpret_cast<PFN_vkGetAccelerationStructureBuildSizesKHR>(
        load("vkGetAccelerationStructureBuildSizesKHR"));
    pfnCmdBuildAS_ = reinterpret_cast<PFN_vkCmdBuildAccelerationStructuresKHR>(
        load("vkCmdBuildAccelerationStructuresKHR"));
    pfnGetASDeviceAddress_ = reinterpret_cast<PFN_vkGetAccelerationStructureDeviceAddressKHR>(
        load("vkGetAccelerationStructureDeviceAddressKHR"));
    if (!pfnCreateAS_ || !pfnDestroyAS_ || !pfnGetASBuildSizes_ || !pfnCmdBuildAS_ ||
        !pfnGetASDeviceAddress_) {
        error = "AccelStructManager: missing Vulkan acceleration structure functions";
        return false;
    }
    return true;
}

bool AccelStructManager::init(VkDevice device, VmaAllocator allocator, VkQueue queue,
                              uint32_t queueFamily, VkPhysicalDevice physicalDevice,
                              uint32_t maxTlasInstances, std::string& error) {
    device_ = device;
    allocator_ = allocator;
    queue_ = queue;
    queueFamily_ = queueFamily;
    physicalDevice_ = physicalDevice;
    if (!loadFunctions(error)) {
        return false;
    }

    VkPhysicalDeviceAccelerationStructurePropertiesKHR props{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR};
    VkPhysicalDeviceProperties2 props2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
    props2.pNext = &props;
    vkGetPhysicalDeviceProperties2(physicalDevice_, &props2);
    scratchAlignment_ = std::max<VkDeviceSize>(props.minAccelerationStructureScratchOffsetAlignment, 1);

    VkCommandPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    poolInfo.queueFamilyIndex = queueFamily_;
    if (vkCreateCommandPool(device_, &poolInfo, nullptr, &cmdPool_) != VK_SUCCESS) {
        error = "AccelStructManager: vkCreateCommandPool failed";
        return false;
    }
    VkCommandBufferAllocateInfo cmdInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    cmdInfo.commandPool = cmdPool_;
    cmdInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cmdInfo.commandBufferCount = 1;
    if (vkAllocateCommandBuffers(device_, &cmdInfo, &cmd_) != VK_SUCCESS) {
        error = "AccelStructManager: vkAllocateCommandBuffers failed";
        return false;
    }
    return createTlasResources(maxTlasInstances, error);
}

void AccelStructManager::shutdown() {
    if (device_ == VK_NULL_HANDLE) {
        return;
    }
    dlssRuntime().deviceWaitIdle(device_);
    for (auto& kv : blasEntries_) {
        destroyBlasResources(kv.second);
    }
    blasEntries_.clear();
    for (PendingDestroy& pending : pending_) {
        if (pfnDestroyAS_ && pending.as != VK_NULL_HANDLE) {
            pfnDestroyAS_(device_, pending.as, nullptr);
        }
        if (allocator_ != VK_NULL_HANDLE) {
            if (pending.asBuffer != VK_NULL_HANDLE) {
                vmaDestroyBuffer(allocator_, pending.asBuffer, pending.asAllocation);
            }
            if (pending.vertexBuffer != VK_NULL_HANDLE) {
                vmaDestroyBuffer(allocator_, pending.vertexBuffer, pending.vertexAllocation);
            }
            if (pending.indexBuffer != VK_NULL_HANDLE) {
                vmaDestroyBuffer(allocator_, pending.indexBuffer, pending.indexAllocation);
            }
            if (pending.scratchBuffer != VK_NULL_HANDLE) {
                vmaDestroyBuffer(allocator_, pending.scratchBuffer, pending.scratchAllocation);
            }
        }
    }
    pending_.clear();
    destroyTlasResources();
    if (cmdPool_ != VK_NULL_HANDLE) {
        vkDestroyCommandPool(device_, cmdPool_, nullptr);
        cmdPool_ = VK_NULL_HANDLE;
        cmd_ = VK_NULL_HANDLE;
    }
    vramBytes_ = 0;
    device_ = VK_NULL_HANDLE;
}

bool AccelStructManager::immediateSubmit(const std::function<void(VkCommandBuffer)>& record,
                                         std::string& error) {
    if (cmd_ == VK_NULL_HANDLE) {
        error = "AccelStructManager: command buffer unavailable";
        return false;
    }
    VkCommandBufferBeginInfo beginInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (vkBeginCommandBuffer(cmd_, &beginInfo) != VK_SUCCESS) {
        error = "AccelStructManager: vkBeginCommandBuffer failed";
        return false;
    }
    record(cmd_);
    if (vkEndCommandBuffer(cmd_) != VK_SUCCESS) {
        error = "AccelStructManager: vkEndCommandBuffer failed";
        return false;
    }
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &cmd_;
    if (vkQueueSubmit(queue_, 1, &submit, VK_NULL_HANDLE) != VK_SUCCESS) {
        error = "AccelStructManager: vkQueueSubmit failed";
        return false;
    }
    if (vkQueueWaitIdle(queue_) != VK_SUCCESS) {
        error = "AccelStructManager: vkQueueWaitIdle failed";
        return false;
    }
    return true;
}

bool AccelStructManager::createScratch(VkDeviceSize size, VkBuffer& buffer,
                                       VmaAllocation& allocation, uint64_t& alignedAddress,
                                       std::string& error) {
    if (!createBuffer(allocator_, size + scratchAlignment_,
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
            true, buffer, allocation, nullptr, error)) {
        return false;
    }
    VkBufferDeviceAddressInfo addressInfo{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO};
    addressInfo.buffer = buffer;
    const uint64_t address = vkGetBufferDeviceAddress(device_, &addressInfo);
    const uint64_t mask = scratchAlignment_ - 1u;
    alignedAddress = (address + mask) & ~mask;
    return true;
}

void AccelStructManager::destroyBlasResources(BlasEntry& entry) {
    if (pfnDestroyAS_ && entry.as != VK_NULL_HANDLE) {
        pfnDestroyAS_(device_, entry.as, nullptr);
    }
    if (allocator_ != VK_NULL_HANDLE) {
        if (entry.asBuffer != VK_NULL_HANDLE) {
            vmaDestroyBuffer(allocator_, entry.asBuffer, entry.asAllocation);
        }
        if (entry.vertexBuffer != VK_NULL_HANDLE) {
            vmaDestroyBuffer(allocator_, entry.vertexBuffer, entry.vertexAllocation);
        }
        if (entry.indexBuffer != VK_NULL_HANDLE) {
            vmaDestroyBuffer(allocator_, entry.indexBuffer, entry.indexAllocation);
        }
        if (entry.scratchBuffer != VK_NULL_HANDLE) {
            vmaDestroyBuffer(allocator_, entry.scratchBuffer, entry.scratchAllocation);
        }
    }
    vramBytes_ = vramBytes_ >= entry.bytes ? vramBytes_ - entry.bytes : 0;
    entry = BlasEntry{};
}

void AccelStructManager::retireBlas(BlasEntry& entry) {
    if (entry.as == VK_NULL_HANDLE && entry.vertexBuffer == VK_NULL_HANDLE &&
        entry.indexBuffer == VK_NULL_HANDLE) {
        return;
    }
    PendingDestroy pending;
    pending.retireFrame = currentFrame_ + kMaxFramesInFlight;
    pending.as = entry.as;
    pending.asBuffer = entry.asBuffer;
    pending.asAllocation = entry.asAllocation;
    pending.vertexBuffer = entry.vertexBuffer;
    pending.vertexAllocation = entry.vertexAllocation;
    pending.indexBuffer = entry.indexBuffer;
    pending.indexAllocation = entry.indexAllocation;
    pending.scratchBuffer = entry.scratchBuffer;
    pending.scratchAllocation = entry.scratchAllocation;
    pending.bytes = entry.bytes;
    pending_.push_back(pending);
    entry = BlasEntry{};
}

void AccelStructManager::flushDeferred(uint64_t frame) {
    for (size_t i = 0; i < pending_.size();) {
        if (frame < pending_[i].retireFrame) {
            ++i;
            continue;
        }
        PendingDestroy p = pending_[i];
        pending_.erase(pending_.begin() + static_cast<std::ptrdiff_t>(i));
        if (pfnDestroyAS_ && p.as != VK_NULL_HANDLE) {
            pfnDestroyAS_(device_, p.as, nullptr);
        }
        if (allocator_ != VK_NULL_HANDLE) {
            if (p.asBuffer != VK_NULL_HANDLE) {
                vmaDestroyBuffer(allocator_, p.asBuffer, p.asAllocation);
            }
            if (p.vertexBuffer != VK_NULL_HANDLE) {
                vmaDestroyBuffer(allocator_, p.vertexBuffer, p.vertexAllocation);
            }
            if (p.indexBuffer != VK_NULL_HANDLE) {
                vmaDestroyBuffer(allocator_, p.indexBuffer, p.indexAllocation);
            }
        }
        vramBytes_ = vramBytes_ >= p.bytes ? vramBytes_ - p.bytes : 0;
        ++deferredDestroyed_;
    }
}

bool AccelStructManager::createOrUpdateBlas(uint32_t key, const Vertex* vertices,
                                            uint32_t vertexCount, const uint32_t* indices,
                                            uint32_t indexCount, bool preferFastBuild,
                                            std::string& error, bool allowUpdate) {
    if (!vertices || !indices || vertexCount == 0 || indexCount < 3 || (indexCount % 3) != 0) {
        error = "AccelStructManager: invalid BLAS geometry";
        return false;
    }
    auto existing = blasEntries_.find(key);
    if (existing != blasEntries_.end()) {
        retireBlas(existing->second);
        blasEntries_.erase(existing);
    }

    BlasEntry entry;
    entry.key = key;
    const VkDeviceSize vertexBytes = static_cast<VkDeviceSize>(vertexCount) * sizeof(Vertex);
    const VkDeviceSize indexBytes = static_cast<VkDeviceSize>(indexCount) * sizeof(uint32_t);
    const VkBufferUsageFlags vbufUsage =
        VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR |
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT |
        VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    const VkBufferUsageFlags ibufUsage =
        VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR |
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT |
        VK_BUFFER_USAGE_TRANSFER_DST_BIT;

    VmaAllocationInfo unusedInfo{};
    if (!createBuffer(allocator_, vertexBytes, vbufUsage, true, entry.vertexBuffer,
            entry.vertexAllocation, &unusedInfo, error)) {
        return false;
    }
    if (!createBuffer(allocator_, indexBytes, ibufUsage, true, entry.indexBuffer,
            entry.indexAllocation, &unusedInfo, error)) {
        vmaDestroyBuffer(allocator_, entry.vertexBuffer, entry.vertexAllocation);
        return false;
    }

    VkBufferDeviceAddressInfo vaddrInfo{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO};
    vaddrInfo.buffer = entry.vertexBuffer;
    const VkDeviceAddress vertexAddress = vkGetBufferDeviceAddress(device_, &vaddrInfo);
    VkBufferDeviceAddressInfo iaddrInfo{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO};
    iaddrInfo.buffer = entry.indexBuffer;
    const VkDeviceAddress indexAddress = vkGetBufferDeviceAddress(device_, &iaddrInfo);

    VkAccelerationStructureGeometryTrianglesDataKHR triangles{
        VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR};
    triangles.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;
    triangles.vertexData.deviceAddress = vertexAddress;
    triangles.vertexStride = sizeof(Vertex);
    triangles.maxVertex = vertexCount - 1u;
    triangles.indexType = VK_INDEX_TYPE_UINT32;
    triangles.indexData.deviceAddress = indexAddress;

    VkAccelerationStructureGeometryKHR geometry{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR};
    geometry.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
    // Opacity is decided per TLAS instance (FORCE_OPAQUE unless nonOpaque). Build and
    // refit must use identical geometry flags.
    geometry.flags = 0;
    geometry.geometry.triangles = triangles;

    VkAccelerationStructureBuildGeometryInfoKHR buildInfo{
        VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR};
    buildInfo.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
    buildInfo.flags = (preferFastBuild ? VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR
                                       : VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR) |
        (allowUpdate ? VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR : 0);
    buildInfo.geometryCount = 1;
    buildInfo.pGeometries = &geometry;

    const uint32_t primitiveCount = indexCount / 3u;
    VkAccelerationStructureBuildSizesInfoKHR sizes{
        VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR};
    pfnGetASBuildSizes_(device_, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR,
        &buildInfo, &primitiveCount, &sizes);

    const VkBufferUsageFlags asUsage =
        VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR |
        VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
    if (!createBuffer(allocator_, sizes.accelerationStructureSize, asUsage, true,
            entry.asBuffer, entry.asAllocation, &unusedInfo, error)) {
        vmaDestroyBuffer(allocator_, entry.vertexBuffer, entry.vertexAllocation);
        vmaDestroyBuffer(allocator_, entry.indexBuffer, entry.indexAllocation);
        return false;
    }
    VkAccelerationStructureCreateInfoKHR createInfo{
        VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR};
    createInfo.buffer = entry.asBuffer;
    createInfo.offset = 0;
    createInfo.size = sizes.accelerationStructureSize;
    createInfo.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
    if (pfnCreateAS_(device_, &createInfo, nullptr, &entry.as) != VK_SUCCESS) {
        error = "AccelStructManager: vkCreateAccelerationStructureKHR(BLAS) failed";
        vmaDestroyBuffer(allocator_, entry.asBuffer, entry.asAllocation);
        vmaDestroyBuffer(allocator_, entry.vertexBuffer, entry.vertexAllocation);
        vmaDestroyBuffer(allocator_, entry.indexBuffer, entry.indexAllocation);
        return false;
    }

    VkBuffer scratch = VK_NULL_HANDLE;
    VmaAllocation scratchAlloc = VK_NULL_HANDLE;
    uint64_t scratchAddress = 0;
    if (allowUpdate) {
        // Persistent scratch: reused by every in-frame MODE_UPDATE refit.
        const VkDeviceSize scratchBytes = std::max(sizes.buildScratchSize, sizes.updateScratchSize);
        if (!createScratch(scratchBytes, entry.scratchBuffer, entry.scratchAllocation,
                entry.scratchAddress, error)) {
            destroyBlasResources(entry);
            return false;
        }
        entry.scratchSize = scratchBytes;
        entry.updatable = true;
        scratchAddress = entry.scratchAddress;
    } else if (!createScratch(sizes.buildScratchSize, scratch, scratchAlloc, scratchAddress, error)) {
        destroyBlasResources(entry);
        return false;
    }

    VkBuffer vStaging = VK_NULL_HANDLE;
    VmaAllocation vStagingAlloc = VK_NULL_HANDLE;
    VmaAllocationInfo vStagingInfo{};
    VkBuffer iStaging = VK_NULL_HANDLE;
    VmaAllocation iStagingAlloc = VK_NULL_HANDLE;
    VmaAllocationInfo iStagingInfo{};
    if (!createBuffer(allocator_, vertexBytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, false,
            vStaging, vStagingAlloc, &vStagingInfo, error)) {
        if (scratch != VK_NULL_HANDLE) {
            vmaDestroyBuffer(allocator_, scratch, scratchAlloc);
        }
        destroyBlasResources(entry);
        return false;
    }
    if (!createBuffer(allocator_, indexBytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, false,
            iStaging, iStagingAlloc, &iStagingInfo, error)) {
        vmaDestroyBuffer(allocator_, vStaging, vStagingAlloc);
        if (scratch != VK_NULL_HANDLE) {
            vmaDestroyBuffer(allocator_, scratch, scratchAlloc);
        }
        destroyBlasResources(entry);
        return false;
    }
    std::memcpy(vStagingInfo.pMappedData, vertices, static_cast<size_t>(vertexBytes));
    std::memcpy(iStagingInfo.pMappedData, indices, static_cast<size_t>(indexBytes));
    vmaFlushAllocation(allocator_, vStagingAlloc, 0, VK_WHOLE_SIZE);
    vmaFlushAllocation(allocator_, iStagingAlloc, 0, VK_WHOLE_SIZE);

    bool buildOk = false;
    const bool submitted = immediateSubmit([&](VkCommandBuffer cmd) {
        VkBufferCopy vCopy{};
        vCopy.size = vertexBytes;
        vkCmdCopyBuffer(cmd, vStaging, entry.vertexBuffer, 1, &vCopy);
        VkBufferCopy iCopy{};
        iCopy.size = indexBytes;
        vkCmdCopyBuffer(cmd, iStaging, entry.indexBuffer, 1, &iCopy);
        VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
            0, 1, &barrier, 0, nullptr, 0, nullptr);
        buildInfo.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
        buildInfo.dstAccelerationStructure = entry.as;
        buildInfo.scratchData.deviceAddress = scratchAddress;
        VkAccelerationStructureBuildRangeInfoKHR range{};
        range.primitiveCount = primitiveCount;
        const VkAccelerationStructureBuildRangeInfoKHR* rangePtr = &range;
        pfnCmdBuildAS_(cmd, 1, &buildInfo, &rangePtr);
        buildOk = true;
    }, error);

    vmaDestroyBuffer(allocator_, vStaging, vStagingAlloc);
    vmaDestroyBuffer(allocator_, iStaging, iStagingAlloc);
    if (scratch != VK_NULL_HANDLE) {
        vmaDestroyBuffer(allocator_, scratch, scratchAlloc);
    }
    if (!submitted || !buildOk) {
        destroyBlasResources(entry);
        return false;
    }

    VkAccelerationStructureDeviceAddressInfoKHR addrInfo{
        VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR};
    addrInfo.accelerationStructure = entry.as;
    entry.deviceAddress = pfnGetASDeviceAddress_(device_, &addrInfo);
    entry.triangleCount = primitiveCount;
    entry.vertexCount = vertexCount;
    entry.primitiveCount = primitiveCount;
    entry.vertexAddress = vertexAddress;
    entry.indexAddress = indexAddress;
    entry.bytes = vertexBytes + indexBytes + sizes.accelerationStructureSize +
        (entry.updatable ? entry.scratchSize : 0);
    vramBytes_ += entry.bytes;
    blasEntries_.emplace(key, entry);
    ++blasBuilds_;
    return true;
}

bool AccelStructManager::removeBlas(uint32_t key) {
    auto it = blasEntries_.find(key);
    if (it == blasEntries_.end()) {
        return false;
    }
    retireBlas(it->second);
    blasEntries_.erase(it);
    return true;
}

bool AccelStructManager::hasBlas(uint32_t key) const {
    return blasEntries_.find(key) != blasEntries_.end();
}

bool AccelStructManager::createTlasResources(uint32_t maxInstances, std::string& error) {
    maxTlasInstances_ = std::max(maxInstances, 1u);
    const VkDeviceSize instanceBytes = static_cast<VkDeviceSize>(maxTlasInstances_) *
        sizeof(VkAccelerationStructureInstanceKHR);
    const VkBufferUsageFlags instanceUsage =
        VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR |
        VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    VmaAllocationInfo unusedInfo{};
    if (!createBuffer(allocator_, instanceBytes, instanceUsage, true, tlasInstanceBuffer_,
            tlasInstanceAllocation_, &unusedInfo, error)) {
        return false;
    }
    {
        VmaAllocationInfo stagingInfo{};
        if (!createBuffer(allocator_, instanceBytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, false,
                tlasStagingBuffer_, tlasStagingAllocation_, &stagingInfo, error)) {
            destroyTlasResources();
            return false;
        }
        tlasStagingMapped_ = stagingInfo.pMappedData;
        tlasStagingSize_ = instanceBytes;
    }

    VkAccelerationStructureGeometryInstancesDataKHR instancesData{
        VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR};
    instancesData.arrayOfPointers = VK_FALSE;
    instancesData.data.deviceAddress = 0;
    VkAccelerationStructureGeometryKHR geometry{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR};
    geometry.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
    geometry.geometry.instances = instancesData;
    VkAccelerationStructureBuildGeometryInfoKHR buildInfo{
        VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR};
    buildInfo.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
    buildInfo.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR;
    buildInfo.geometryCount = 1;
    buildInfo.pGeometries = &geometry;
    VkAccelerationStructureBuildSizesInfoKHR sizes{
        VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR};
    const uint32_t primitiveCount = maxTlasInstances_;
    pfnGetASBuildSizes_(device_, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR,
        &buildInfo, &primitiveCount, &sizes);

    const VkBufferUsageFlags asUsage =
        VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR |
        VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
    if (!createBuffer(allocator_, sizes.accelerationStructureSize, asUsage, true,
            tlasBuffer_, tlasAllocation_, &unusedInfo, error)) {
        destroyTlasResources();
        return false;
    }
    VkAccelerationStructureCreateInfoKHR createInfo{
        VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR};
    createInfo.buffer = tlasBuffer_;
    createInfo.offset = 0;
    createInfo.size = sizes.accelerationStructureSize;
    createInfo.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
    if (pfnCreateAS_(device_, &createInfo, nullptr, &tlas_) != VK_SUCCESS) {
        error = "AccelStructManager: vkCreateAccelerationStructureKHR(TLAS) failed";
        destroyTlasResources();
        return false;
    }
    tlasScratchSize_ = sizes.buildScratchSize;
    if (!createScratch(tlasScratchSize_, tlasScratchBuffer_, tlasScratchAllocation_,
            tlasScratchAddress_, error)) {
        destroyTlasResources();
        return false;
    }
    VkAccelerationStructureDeviceAddressInfoKHR addrInfo{
        VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR};
    addrInfo.accelerationStructure = tlas_;
    tlasDeviceAddress_ = pfnGetASDeviceAddress_(device_, &addrInfo);
    vramBytes_ += instanceBytes + sizes.accelerationStructureSize + tlasScratchSize_;
    return true;
}

void AccelStructManager::destroyTlasResources() {
    if (pfnDestroyAS_ && tlas_ != VK_NULL_HANDLE) {
        pfnDestroyAS_(device_, tlas_, nullptr);
    }
    tlas_ = VK_NULL_HANDLE;
    if (allocator_ != VK_NULL_HANDLE) {
        if (tlasInstanceBuffer_ != VK_NULL_HANDLE) {
            vmaDestroyBuffer(allocator_, tlasInstanceBuffer_, tlasInstanceAllocation_);
            tlasInstanceBuffer_ = VK_NULL_HANDLE;
            tlasInstanceAllocation_ = VK_NULL_HANDLE;
        }
        if (tlasScratchBuffer_ != VK_NULL_HANDLE) {
            vmaDestroyBuffer(allocator_, tlasScratchBuffer_, tlasScratchAllocation_);
            tlasScratchBuffer_ = VK_NULL_HANDLE;
            tlasScratchAllocation_ = VK_NULL_HANDLE;
        }
        if (tlasBuffer_ != VK_NULL_HANDLE) {
            vmaDestroyBuffer(allocator_, tlasBuffer_, tlasAllocation_);
            tlasBuffer_ = VK_NULL_HANDLE;
            tlasAllocation_ = VK_NULL_HANDLE;
        }
        if (tlasStagingBuffer_ != VK_NULL_HANDLE) {
            vmaDestroyBuffer(allocator_, tlasStagingBuffer_, tlasStagingAllocation_);
            tlasStagingBuffer_ = VK_NULL_HANDLE;
            tlasStagingAllocation_ = VK_NULL_HANDLE;
        }
    }
    tlasStagingMapped_ = nullptr;
    tlasStagingSize_ = 0;
    tlasDeviceAddress_ = 0;
    tlasScratchAddress_ = 0;
    tlasScratchSize_ = 0;
}

bool AccelStructManager::updateTlas(const std::vector<AccelTlasInstance>& instances,
                                    std::string& error) {
    if (tlas_ == VK_NULL_HANDLE || tlasInstanceBuffer_ == VK_NULL_HANDLE) {
        error = "AccelStructManager: TLAS not initialized";
        return false;
    }
    if (instances.size() > maxTlasInstances_) {
        error = "AccelStructManager: TLAS instance capacity exceeded";
        return false;
    }
    std::vector<VkAccelerationStructureInstanceKHR> gpuInstances;
    gpuInstances.reserve(instances.size());
    for (const AccelTlasInstance& inst : instances) {
        auto it = blasEntries_.find(inst.blasKey);
        if (it == blasEntries_.end()) {
            continue;
        }
        VkAccelerationStructureInstanceKHR gpu{};
        gpu.transform = toVkTransform(inst.transform);
        gpu.instanceCustomIndex = inst.instanceCustomIndex;
        gpu.mask = inst.mask;
        gpu.instanceShaderBindingTableRecordOffset = 0;
        gpu.flags = VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR |
                    (inst.nonOpaque ? VkGeometryInstanceFlagsKHR(0)
                                    : VkGeometryInstanceFlagsKHR(VK_GEOMETRY_INSTANCE_FORCE_OPAQUE_BIT_KHR));
        gpu.accelerationStructureReference = it->second.deviceAddress;
        gpuInstances.push_back(gpu);
    }
    if (gpuInstances.empty()) {
        lastInstanceCount_ = 0;
        return true;
    }
    const VkDeviceSize bytes = static_cast<VkDeviceSize>(gpuInstances.size()) *
        sizeof(VkAccelerationStructureInstanceKHR);
    VkBuffer staging = VK_NULL_HANDLE;
    VmaAllocation stagingAlloc = VK_NULL_HANDLE;
    VmaAllocationInfo stagingInfo{};
    if (!createBuffer(allocator_, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, false,
            staging, stagingAlloc, &stagingInfo, error)) {
        return false;
    }
    std::memcpy(stagingInfo.pMappedData, gpuInstances.data(), static_cast<size_t>(bytes));
    vmaFlushAllocation(allocator_, stagingAlloc, 0, VK_WHOLE_SIZE);

    VkBufferDeviceAddressInfo instAddrInfo{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO};
    instAddrInfo.buffer = tlasInstanceBuffer_;
    const VkDeviceAddress instanceAddress = vkGetBufferDeviceAddress(device_, &instAddrInfo);

    VkAccelerationStructureGeometryInstancesDataKHR instancesData{
        VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR};
    instancesData.arrayOfPointers = VK_FALSE;
    instancesData.data.deviceAddress = instanceAddress;
    VkAccelerationStructureGeometryKHR geometry{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR};
    geometry.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
    geometry.geometry.instances = instancesData;

    const bool submitted = immediateSubmit([&](VkCommandBuffer cmd) {
        VkBufferCopy copy{};
        copy.size = bytes;
        vkCmdCopyBuffer(cmd, staging, tlasInstanceBuffer_, 1, &copy);
        VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
            0, 1, &barrier, 0, nullptr, 0, nullptr);

        VkAccelerationStructureBuildGeometryInfoKHR buildInfo{
            VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR};
        buildInfo.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
        buildInfo.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR;
        buildInfo.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
        buildInfo.geometryCount = 1;
        buildInfo.pGeometries = &geometry;
        buildInfo.dstAccelerationStructure = tlas_;
        buildInfo.scratchData.deviceAddress = tlasScratchAddress_;
        VkAccelerationStructureBuildRangeInfoKHR range{};
        range.primitiveCount = static_cast<uint32_t>(gpuInstances.size());
        const VkAccelerationStructureBuildRangeInfoKHR* rangePtr = &range;
        pfnCmdBuildAS_(cmd, 1, &buildInfo, &rangePtr);
    }, error);
    vmaDestroyBuffer(allocator_, staging, stagingAlloc);
    if (!submitted) {
        return false;
    }
    lastInstanceCount_ = static_cast<uint32_t>(gpuInstances.size());
    ++tlasBuilds_;
    return true;
}

bool AccelStructManager::recordBlasUpdate(VkCommandBuffer cmd, uint32_t key,
                                          VkBuffer sourceVertexBuffer,
                                          VkDeviceSize sourceOffset, uint32_t vertexCount) {
    if (cmd == VK_NULL_HANDLE || sourceVertexBuffer == VK_NULL_HANDLE) {
        return false;
    }
    auto it = blasEntries_.find(key);
    if (it == blasEntries_.end()) {
        return false;
    }
    BlasEntry& entry = it->second;
    if (!entry.updatable || entry.scratchAddress == 0 || entry.vertexCount == 0) {
        return false;
    }
    const uint32_t count = std::min(vertexCount, entry.vertexCount);
    if (count == 0) {
        return false;
    }
    // Prior frame TLAS/ray-query reads must complete before the BLAS is updated.
    VkMemoryBarrier pre{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    pre.srcAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR |
        VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR | VK_ACCESS_SHADER_READ_BIT;
    pre.dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR |
        VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR;
    vkCmdPipelineBarrier(cmd,
        VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR |
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR | VK_PIPELINE_STAGE_TRANSFER_BIT,
        0, 1, &pre, 0, nullptr, 0, nullptr);

    VkBufferCopy copy{};
    copy.srcOffset = sourceOffset;
    copy.dstOffset = 0;
    copy.size = static_cast<VkDeviceSize>(count) * sizeof(Vertex);
    vkCmdCopyBuffer(cmd, sourceVertexBuffer, entry.vertexBuffer, 1, &copy);

    VkMemoryBarrier vbar{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    vbar.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    vbar.dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR, 0, 1, &vbar, 0, nullptr, 0, nullptr);

    VkAccelerationStructureGeometryTrianglesDataKHR triangles{
        VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR};
    triangles.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;
    triangles.vertexData.deviceAddress = entry.vertexAddress;
    triangles.vertexStride = sizeof(Vertex);
    triangles.maxVertex = entry.vertexCount - 1u;
    triangles.indexType = VK_INDEX_TYPE_UINT32;
    triangles.indexData.deviceAddress = entry.indexAddress;
    VkAccelerationStructureGeometryKHR geometry{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR};
    geometry.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
    // Opacity is decided per TLAS instance (FORCE_OPAQUE unless nonOpaque). Build and
    // refit must use identical geometry flags.
    geometry.flags = 0;
    geometry.geometry.triangles = triangles;
    VkAccelerationStructureBuildGeometryInfoKHR buildInfo{
        VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR};
    buildInfo.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
    buildInfo.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR |
        VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR;
    buildInfo.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_UPDATE_KHR;
    buildInfo.srcAccelerationStructure = entry.as;
    buildInfo.dstAccelerationStructure = entry.as;
    buildInfo.geometryCount = 1;
    buildInfo.pGeometries = &geometry;
    buildInfo.scratchData.deviceAddress = entry.scratchAddress;
    VkAccelerationStructureBuildRangeInfoKHR range{};
    range.primitiveCount = entry.primitiveCount;
    const VkAccelerationStructureBuildRangeInfoKHR* rangePtr = &range;
    pfnCmdBuildAS_(cmd, 1, &buildInfo, &rangePtr);
    ++blasUpdates_;
    return true;
}

bool AccelStructManager::recordTlasUpdate(VkCommandBuffer cmd,
                                          const std::vector<AccelTlasInstance>& instances,
                                          std::string& error) {
    if (cmd == VK_NULL_HANDLE || tlas_ == VK_NULL_HANDLE || tlasInstanceBuffer_ == VK_NULL_HANDLE ||
        tlasStagingBuffer_ == VK_NULL_HANDLE || tlasStagingMapped_ == nullptr) {
        error = "AccelStructManager: TLAS resources unavailable";
        return false;
    }
    if (instances.size() > maxTlasInstances_) {
        error = "AccelStructManager: TLAS instance capacity exceeded";
        return false;
    }
    std::vector<VkAccelerationStructureInstanceKHR> gpuInstances;
    gpuInstances.reserve(instances.size());
    for (const AccelTlasInstance& inst : instances) {
        auto it = blasEntries_.find(inst.blasKey);
        if (it == blasEntries_.end()) {
            continue;
        }
        VkAccelerationStructureInstanceKHR gpu{};
        gpu.transform = toVkTransform(inst.transform);
        gpu.instanceCustomIndex = inst.instanceCustomIndex;
        gpu.mask = inst.mask;
        gpu.instanceShaderBindingTableRecordOffset = 0;
        gpu.flags = VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR |
                    (inst.nonOpaque ? VkGeometryInstanceFlagsKHR(0)
                                    : VkGeometryInstanceFlagsKHR(VK_GEOMETRY_INSTANCE_FORCE_OPAQUE_BIT_KHR));
        gpu.accelerationStructureReference = it->second.deviceAddress;
        gpuInstances.push_back(gpu);
    }
    if (gpuInstances.empty()) {
        lastInstanceCount_ = 0;
        return true;
    }
    const VkDeviceSize bytes = static_cast<VkDeviceSize>(gpuInstances.size()) *
        sizeof(VkAccelerationStructureInstanceKHR);
    if (bytes > tlasStagingSize_) {
        error = "AccelStructManager: TLAS staging overflow";
        return false;
    }
    std::memcpy(tlasStagingMapped_, gpuInstances.data(), static_cast<size_t>(bytes));
    vmaFlushAllocation(allocator_, tlasStagingAllocation_, 0, VK_WHOLE_SIZE);

    // All BLAS refits and the previous TLAS build must be visible before this build.
    VkMemoryBarrier abar{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    abar.srcAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR |
        VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR;
    abar.dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR | VK_ACCESS_TRANSFER_WRITE_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
        VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR | VK_PIPELINE_STAGE_TRANSFER_BIT,
        0, 1, &abar, 0, nullptr, 0, nullptr);

    VkBufferCopy copy{};
    copy.size = bytes;
    vkCmdCopyBuffer(cmd, tlasStagingBuffer_, tlasInstanceBuffer_, 1, &copy);
    VkMemoryBarrier tbar{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    tbar.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    tbar.dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR, 0, 1, &tbar, 0, nullptr, 0, nullptr);

    VkBufferDeviceAddressInfo instAddrInfo{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO};
    instAddrInfo.buffer = tlasInstanceBuffer_;
    const VkDeviceAddress instanceAddress = vkGetBufferDeviceAddress(device_, &instAddrInfo);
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
    buildInfo.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR;
    buildInfo.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
    buildInfo.geometryCount = 1;
    buildInfo.pGeometries = &geometry;
    buildInfo.dstAccelerationStructure = tlas_;
    buildInfo.scratchData.deviceAddress = tlasScratchAddress_;
    VkAccelerationStructureBuildRangeInfoKHR range{};
    range.primitiveCount = static_cast<uint32_t>(gpuInstances.size());
    const VkAccelerationStructureBuildRangeInfoKHR* rangePtr = &range;
    pfnCmdBuildAS_(cmd, 1, &buildInfo, &rangePtr);

    // Make the finished TLAS visible to subsequent ray queries in this frame.
    VkMemoryBarrier post{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    post.srcAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
    post.dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR | VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
        VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR |
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        0, 1, &post, 0, nullptr, 0, nullptr);

    lastInstanceCount_ = static_cast<uint32_t>(gpuInstances.size());
    ++tlasBuilds_;
    return true;
}
