#include "bindless.h"

#include "bc_compress.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string>

namespace {

[[noreturn]] void fail(const std::string& message) {
    throw std::runtime_error(message);
}

void checkVk(VkResult result, const char* what) {
    if (result != VK_SUCCESS) {
        fail(std::string(what) + " failed (VkResult = " +
             std::to_string(static_cast<int>(result)) + ")");
    }
}

void computeAverageLinearRgb(const uint8_t* rgba, uint32_t width, uint32_t height,
                             bool srgb, float out[3]) {
    out[0] = out[1] = out[2] = 0.0f;
    if (rgba == nullptr || width == 0 || height == 0) return;
    const size_t total = static_cast<size_t>(width) * height;
    const size_t step = std::max<size_t>(1, total / 4096u);
    double sum[3] = {0.0, 0.0, 0.0};
    size_t n = 0;
    for (size_t i = 0; i < total; i += step) {
        const uint8_t* px = rgba + i * 4u;
        for (int c = 0; c < 3; ++c) {
            float v = static_cast<float>(px[c]) / 255.0f;
            if (srgb) v = std::pow(v, 2.2f);
            sum[c] += v;
        }
        ++n;
    }
    if (n > 0) {
        for (int c = 0; c < 3; ++c) out[c] = static_cast<float>(sum[c] / static_cast<double>(n));
    }
}

void imageBarrier(VkCommandBuffer cmd, VkImage image, uint32_t baseLevel,
                  uint32_t levelCount, VkImageLayout oldLayout,
                  VkImageLayout newLayout, VkAccessFlags srcAccess,
                  VkAccessFlags dstAccess, VkPipelineStageFlags srcStage,
                  VkPipelineStageFlags dstStage) {
    VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    barrier.srcAccessMask = srcAccess;
    barrier.dstAccessMask = dstAccess;
    barrier.oldLayout = oldLayout;
    barrier.newLayout = newLayout;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    barrier.subresourceRange.baseMipLevel = baseLevel;
    barrier.subresourceRange.levelCount = levelCount;
    barrier.subresourceRange.baseArrayLayer = 0;
    barrier.subresourceRange.layerCount = 1;
    vkCmdPipelineBarrier(cmd, srcStage, dstStage, 0, 0, nullptr, 0, nullptr, 1, &barrier);
}

float srgbToLinear(uint8_t v) {
    const float c = static_cast<float>(v) / 255.0f;
    return (c <= 0.04045f) ? (c / 12.92f) : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

uint8_t linearToSrgb(float c) {
    c = std::clamp(c, 0.0f, 1.0f);
    const float s = (c <= 0.0031308f) ? (c * 12.92f) : (1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f);
    return static_cast<uint8_t>(std::clamp(std::lround(s * 255.0f), 0L, 255L));
}

struct CpuMipLevel {
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<uint8_t> data;
};

// Builds an alpha-bled, alpha-weighted mip chain for RGBA textures that
// contain transparency (leaf atlases, chains). Prevents white RGB from
// fully transparent texels bleeding into opaque borders / distant mips.
std::vector<CpuMipLevel> buildAlphaMipChain(const uint8_t* rgba, uint32_t width,
                                            uint32_t height, bool srgb) {
    std::vector<uint8_t> base(rgba, rgba + static_cast<size_t>(width) * height * 4);
    const size_t count = static_cast<size_t>(width) * height;
    std::vector<uint8_t> hasColor(count, 0);
    for (size_t i = 0; i < count; ++i) {
        hasColor[i] = base[i * 4 + 3] > 0 ? 1 : 0;
    }
    // Alpha (color) dilation: fill RGB of transparent texels from opaque neighbors.
    for (int pass = 0; pass < 8; ++pass) {
        std::vector<uint8_t> next = base;
        std::vector<uint8_t> nextHas = hasColor;
        bool anyFilled = false;
        for (uint32_t y = 0; y < height; ++y) {
            for (uint32_t x = 0; x < width; ++x) {
                const size_t idx = static_cast<size_t>(y) * width + x;
                if (hasColor[idx] != 0) {
                    continue;
                }
                float ar = 0.0f;
                float ag = 0.0f;
                float ab = 0.0f;
                int n = 0;
                for (int dy = -1; dy <= 1; ++dy) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        if (dx == 0 && dy == 0) continue;
                        const int nx = static_cast<int>(x) + dx;
                        const int ny = static_cast<int>(y) + dy;
                        if (nx < 0 || ny < 0 || nx >= static_cast<int>(width) ||
                            ny >= static_cast<int>(height)) continue;
                        const size_t ni = static_cast<size_t>(ny) * width + static_cast<size_t>(nx);
                        if (hasColor[ni] == 0) continue;
                        const uint8_t* p = base.data() + ni * 4;
                        ar += srgb ? srgbToLinear(p[0]) : p[0] / 255.0f;
                        ag += srgb ? srgbToLinear(p[1]) : p[1] / 255.0f;
                        ab += srgb ? srgbToLinear(p[2]) : p[2] / 255.0f;
                        ++n;
                    }
                }
                if (n > 0) {
                    uint8_t* dst = next.data() + idx * 4;
                    const float inv = 1.0f / static_cast<float>(n);
                    dst[0] = srgb ? linearToSrgb(ar * inv)
                                  : static_cast<uint8_t>(std::clamp(std::lround(ar * inv * 255.0f), 0L, 255L));
                    dst[1] = srgb ? linearToSrgb(ag * inv)
                                  : static_cast<uint8_t>(std::clamp(std::lround(ag * inv * 255.0f), 0L, 255L));
                    dst[2] = srgb ? linearToSrgb(ab * inv)
                                  : static_cast<uint8_t>(std::clamp(std::lround(ab * inv * 255.0f), 0L, 255L));
                    nextHas[idx] = 1;
                    anyFilled = true;
                }
            }
        }
        base.swap(next);
        hasColor.swap(nextHas);
        if (!anyFilled) {
            break;
        }
    }

    std::vector<CpuMipLevel> levels;
    CpuMipLevel level0;
    level0.width = width;
    level0.height = height;
    level0.data = std::move(base);
    levels.push_back(std::move(level0));
    while (levels.back().width > 1 || levels.back().height > 1) {
        const CpuMipLevel& src = levels.back();
        CpuMipLevel dst;
        dst.width = std::max(1u, src.width / 2);
        dst.height = std::max(1u, src.height / 2);
        dst.data.assign(static_cast<size_t>(dst.width) * dst.height * 4, 0);
        for (uint32_t y = 0; y < dst.height; ++y) {
            for (uint32_t x = 0; x < dst.width; ++x) {
                float ar = 0.0f, ag = 0.0f, ab = 0.0f, alphaSum = 0.0f;
                float pr = 0.0f, pg = 0.0f, pb = 0.0f;
                int n = 0;
                for (uint32_t sy = 0; sy < 2; ++sy) {
                    for (uint32_t sx = 0; sx < 2; ++sx) {
                        const uint32_t px = std::min(src.width - 1, x * 2 + sx);
                        const uint32_t py = std::min(src.height - 1, y * 2 + sy);
                        const uint8_t* p = src.data.data() +
                            (static_cast<size_t>(py) * src.width + px) * 4;
                        const float a = static_cast<float>(p[3]) / 255.0f;
                        const float r = srgb ? srgbToLinear(p[0]) : p[0] / 255.0f;
                        const float g = srgb ? srgbToLinear(p[1]) : p[1] / 255.0f;
                        const float b = srgb ? srgbToLinear(p[2]) : p[2] / 255.0f;
                        ar += r * a;
                        ag += g * a;
                        ab += b * a;
                        pr += r;
                        pg += g;
                        pb += b;
                        alphaSum += a;
                        ++n;
                    }
                }
                uint8_t* d = dst.data.data() + (static_cast<size_t>(y) * dst.width + x) * 4;
                const float invN = 1.0f / static_cast<float>(n);
                float fr, fg, fb;
                if (alphaSum > 1e-5f) {
                    fr = ar / alphaSum;
                    fg = ag / alphaSum;
                    fb = ab / alphaSum;
                } else {
                    fr = pr * invN;
                    fg = pg * invN;
                    fb = pb * invN;
                }
                d[0] = srgb ? linearToSrgb(fr)
                            : static_cast<uint8_t>(std::clamp(std::lround(fr * 255.0f), 0L, 255L));
                d[1] = srgb ? linearToSrgb(fg)
                            : static_cast<uint8_t>(std::clamp(std::lround(fg * 255.0f), 0L, 255L));
                d[2] = srgb ? linearToSrgb(fb)
                            : static_cast<uint8_t>(std::clamp(std::lround(fb * 255.0f), 0L, 255L));
                d[3] = static_cast<uint8_t>(std::clamp(
                    std::lround(alphaSum * invN * 255.0f), 0L, 255L));
            }
        }
        levels.push_back(std::move(dst));
    }
    return levels;
}

uint64_t rgbaMipBytes(uint32_t w, uint32_t h, uint32_t mips) {
    uint64_t bytes = 0;
    for (uint32_t l = 0; l < mips; ++l) {
        bytes += static_cast<uint64_t>(w) * h * 4u;
        w = std::max(1u, w >> 1);
        h = std::max(1u, h >> 1);
    }
    return bytes;
}

uint64_t bcMipBytes(uint32_t w, uint32_t h, uint32_t mips, uint64_t blockBytes) {
    uint64_t bytes = 0;
    for (uint32_t l = 0; l < mips; ++l) {
        bytes += static_cast<uint64_t>(w / 4u) * (h / 4u) * blockBytes;
        if (l + 1u < mips) {
            w = std::max(4u, (w >> 1) & ~3u);
            h = std::max(4u, (h >> 1) & ~3u);
        }
    }
    return bytes;
}

} // namespace

void Bindless::init(VkDevice device, VmaAllocator allocator, VkQueue queue, uint32_t queueFamily) {
    device_ = device;
    allocator_ = allocator;
    queue_ = queue;

    VkDescriptorSetLayoutBinding bindings[4]{};
    bindings[0].binding = kTextureBinding;
    bindings[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[0].descriptorCount = kMaxTextures;
    bindings[0].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT;

    bindings[1].binding = kMaterialBinding;
    bindings[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[1].descriptorCount = 1;
    bindings[1].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT;

    bindings[2].binding = kFrameBinding;
    bindings[2].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    bindings[2].descriptorCount = 1;
    bindings[2].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT |
                             VK_SHADER_STAGE_COMPUTE_BIT;

    bindings[3].binding = kPaintBinding;
    bindings[3].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[3].descriptorCount = 1;
    bindings[3].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT;

    const VkDescriptorBindingFlags bindingFlags[4] = {
        VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT | VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT,
        0,
        0,
        0,
    };

    VkDescriptorSetLayoutBindingFlagsCreateInfo flagsInfo{
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO};
    flagsInfo.bindingCount = 4;
    flagsInfo.pBindingFlags = bindingFlags;

    VkDescriptorSetLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    layoutInfo.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT;
    layoutInfo.pNext = &flagsInfo;
    layoutInfo.bindingCount = 4;
    layoutInfo.pBindings = bindings;
    checkVk(vkCreateDescriptorSetLayout(device_, &layoutInfo, nullptr, &layout_),
            "vkCreateDescriptorSetLayout");

    VkDescriptorPoolSize poolSizes[3]{};
    poolSizes[0].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    poolSizes[0].descriptorCount = kMaxTextures;
    poolSizes[1].type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    poolSizes[1].descriptorCount = 2;
    poolSizes[2].type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    poolSizes[2].descriptorCount = 1;

    VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    poolInfo.flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT;
    poolInfo.maxSets = 1;
    poolInfo.poolSizeCount = 3;
    poolInfo.pPoolSizes = poolSizes;
    checkVk(vkCreateDescriptorPool(device_, &poolInfo, nullptr, &pool_), "vkCreateDescriptorPool");

    VkDescriptorSetAllocateInfo allocInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    allocInfo.descriptorPool = pool_;
    allocInfo.descriptorSetCount = 1;
    allocInfo.pSetLayouts = &layout_;
    checkVk(vkAllocateDescriptorSets(device_, &allocInfo, &set_), "vkAllocateDescriptorSets");

    VkCommandPoolCreateInfo cmdPoolInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    cmdPoolInfo.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
    cmdPoolInfo.queueFamilyIndex = queueFamily;
    checkVk(vkCreateCommandPool(device_, &cmdPoolInfo, nullptr, &uploadPool_),
            "vkCreateCommandPool (upload)");
}

void Bindless::shutdown() {
    if (device_ == VK_NULL_HANDLE) {
        return;
    }
    for (TextureRecord& texture : textures_) {
        if (texture.view != VK_NULL_HANDLE) {
            vkDestroyImageView(device_, texture.view, nullptr);
        }
        if (texture.image != VK_NULL_HANDLE && allocator_ != VK_NULL_HANDLE) {
            vmaDestroyImage(allocator_, texture.image, texture.allocation);
        }
    }
    textures_.clear();
    nextSlot_ = 0;

    if (pool_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorPool(device_, pool_, nullptr);
        pool_ = VK_NULL_HANDLE;
        set_ = VK_NULL_HANDLE;
    }
    if (layout_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorSetLayout(device_, layout_, nullptr);
        layout_ = VK_NULL_HANDLE;
    }
    if (uploadPool_ != VK_NULL_HANDLE) {
        vkDestroyCommandPool(device_, uploadPool_, nullptr);
        uploadPool_ = VK_NULL_HANDLE;
    }
    device_ = VK_NULL_HANDLE;
    allocator_ = VK_NULL_HANDLE;
    queue_ = VK_NULL_HANDLE;
}

VkCommandBuffer Bindless::beginUpload() {
    VkCommandBufferAllocateInfo allocInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    allocInfo.commandPool = uploadPool_;
    allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocInfo.commandBufferCount = 1;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    checkVk(vkAllocateCommandBuffers(device_, &allocInfo, &cmd), "vkAllocateCommandBuffers");
    VkCommandBufferBeginInfo beginInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    checkVk(vkBeginCommandBuffer(cmd, &beginInfo), "vkBeginCommandBuffer");
    return cmd;
}

void Bindless::endUpload(VkCommandBuffer cmd) {
    checkVk(vkEndCommandBuffer(cmd), "vkEndCommandBuffer");
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &cmd;
    checkVk(vkQueueSubmit(queue_, 1, &submit, VK_NULL_HANDLE), "vkQueueSubmit (upload)");
    checkVk(vkQueueWaitIdle(queue_), "vkQueueWaitIdle (upload)");
    vkFreeCommandBuffers(device_, uploadPool_, 1, &cmd);
}

void Bindless::writeTextureDescriptor(uint32_t slot, VkImageView view, VkSampler sampler) {
    VkDescriptorImageInfo imageInfo{};
    imageInfo.sampler = sampler;
    imageInfo.imageView = view;
    imageInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    write.dstSet = set_;
    write.dstBinding = kTextureBinding;
    write.dstArrayElement = slot;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo = &imageInfo;
    vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);
}

uint32_t Bindless::addTexture(const uint8_t* rgba, uint32_t width, uint32_t height,
                              bool srgb, VkSampler sampler) {
    if (rgba == nullptr || width == 0 || height == 0) {
        std::fprintf(stderr, "[bindless] addTexture: invalid image\n");
        return UINT32_MAX;
    }
    if (nextSlot_ >= kMaxTextures) {
        std::fprintf(stderr, "[bindless] addTexture: descriptor array full\n");
        return UINT32_MAX;
    }

    const uint32_t slot = nextSlot_++;
    const VkFormat format = srgb ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM;
    const uint32_t mipCount = static_cast<uint32_t>(
        std::floor(std::log2(static_cast<double>(std::max(width, height))))) + 1;

    VkImageCreateInfo imageInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    imageInfo.imageType = VK_IMAGE_TYPE_2D;
    imageInfo.format = format;
    imageInfo.extent = {width, height, 1};
    imageInfo.mipLevels = mipCount;
    imageInfo.arrayLayers = 1;
    imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageInfo.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                      VK_IMAGE_USAGE_SAMPLED_BIT;
    imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    VmaAllocationCreateInfo allocInfo{};
    allocInfo.usage = VMA_MEMORY_USAGE_AUTO;
    allocInfo.requiredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;

    TextureRecord record{};
    checkVk(vmaCreateImage(allocator_, &imageInfo, &allocInfo, &record.image, &record.allocation, nullptr),
            "vmaCreateImage");

    bool hasAlpha = false;
    {
        const size_t count = static_cast<size_t>(width) * height;
        for (size_t i = 0; i < count; ++i) {
            if (rgba[i * 4 + 3] < 255) {
                hasAlpha = true;
                break;
            }
        }
    }
    std::vector<CpuMipLevel> cpuMips;
    std::vector<uint8_t> cpuStaging;
    if (hasAlpha) {
        cpuMips = buildAlphaMipChain(rgba, width, height, srgb);
        for (const CpuMipLevel& level : cpuMips) {
            cpuStaging.insert(cpuStaging.end(), level.data.begin(), level.data.end());
        }
    }

    const VkDeviceSize byteSize = hasAlpha
        ? static_cast<VkDeviceSize>(cpuStaging.size())
        : static_cast<VkDeviceSize>(width) * height * 4;
    VkBufferCreateInfo stagingInfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    stagingInfo.size = byteSize;
    stagingInfo.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    stagingInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    VmaAllocationCreateInfo stagingAllocInfo{};
    stagingAllocInfo.usage = VMA_MEMORY_USAGE_AUTO;
    stagingAllocInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
                             VMA_ALLOCATION_CREATE_MAPPED_BIT;

    VkBuffer stagingBuffer = VK_NULL_HANDLE;
    VmaAllocation stagingAllocation = VK_NULL_HANDLE;
    VmaAllocationInfo stagingAllocationInfo{};
    checkVk(vmaCreateBuffer(allocator_, &stagingInfo, &stagingAllocInfo, &stagingBuffer,
                            &stagingAllocation, &stagingAllocationInfo),
            "vmaCreateBuffer (staging)");
    std::memcpy(stagingAllocationInfo.pMappedData,
        hasAlpha ? cpuStaging.data() : rgba, static_cast<size_t>(byteSize));
    checkVk(vmaFlushAllocation(allocator_, stagingAllocation, 0, VK_WHOLE_SIZE),
            "vmaFlushAllocation (staging)");

    const VkCommandBuffer cmd = beginUpload();

    // All levels start UNDEFINED; make every level a valid transfer destination.
    imageBarrier(cmd, record.image, 0, mipCount, VK_IMAGE_LAYOUT_UNDEFINED,
                 VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
                 VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);

    if (hasAlpha) {
        // CPU-built alpha-bleed + alpha-weighted mip chain: one copy per level.
        VkDeviceSize levelOffset = 0;
        for (uint32_t level = 0; level < mipCount; ++level) {
            VkBufferImageCopy region{};
            region.bufferOffset = levelOffset;
            region.bufferRowLength = 0;
            region.bufferImageHeight = 0;
            region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            region.imageSubresource.mipLevel = level;
            region.imageSubresource.baseArrayLayer = 0;
            region.imageSubresource.layerCount = 1;
            region.imageOffset = {0, 0, 0};
            region.imageExtent = {cpuMips[level].width, cpuMips[level].height, 1};
            vkCmdCopyBufferToImage(cmd, stagingBuffer, record.image,
                                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
            levelOffset += static_cast<VkDeviceSize>(cpuMips[level].data.size());
        }
        imageBarrier(cmd, record.image, 0, mipCount, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                     VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT,
                     VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                     VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    } else {
        VkBufferImageCopy copyRegion{};
        copyRegion.bufferOffset = 0;
        copyRegion.bufferRowLength = 0;
        copyRegion.bufferImageHeight = 0;
        copyRegion.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        copyRegion.imageSubresource.mipLevel = 0;
        copyRegion.imageSubresource.baseArrayLayer = 0;
        copyRegion.imageSubresource.layerCount = 1;
        copyRegion.imageOffset = {0, 0, 0};
        copyRegion.imageExtent = {width, height, 1};
        vkCmdCopyBufferToImage(cmd, stagingBuffer, record.image,
                               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copyRegion);

        // Mip chain: blit level i-1 (TRANSFER_SRC) into level i (TRANSFER_DST).
        int32_t mipWidth = static_cast<int32_t>(width);
        int32_t mipHeight = static_cast<int32_t>(height);
        for (uint32_t level = 1; level < mipCount; ++level) {
            imageBarrier(cmd, record.image, level - 1, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                         VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT,
                         VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         VK_PIPELINE_STAGE_TRANSFER_BIT);

            const int32_t nextWidth = std::max(1, mipWidth / 2);
            const int32_t nextHeight = std::max(1, mipHeight / 2);

            VkImageBlit blit{};
            blit.srcOffsets[0] = {0, 0, 0};
            blit.srcOffsets[1] = {mipWidth, mipHeight, 1};
            blit.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            blit.srcSubresource.mipLevel = level - 1;
            blit.srcSubresource.baseArrayLayer = 0;
            blit.srcSubresource.layerCount = 1;
            blit.dstOffsets[0] = {0, 0, 0};
            blit.dstOffsets[1] = {nextWidth, nextHeight, 1};
            blit.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            blit.dstSubresource.mipLevel = level;
            blit.dstSubresource.baseArrayLayer = 0;
            blit.dstSubresource.layerCount = 1;
            vkCmdBlitImage(cmd, record.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, record.image,
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);

            mipWidth = nextWidth;
            mipHeight = nextHeight;
        }

        // Everything sampled from now on.
        for (uint32_t level = 0; level < mipCount; ++level) {
            const bool isLast = (level == mipCount - 1);
            imageBarrier(cmd, record.image, level, 1,
                         isLast ? VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL
                                : VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                         VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                         isLast ? VK_ACCESS_TRANSFER_WRITE_BIT : VK_ACCESS_TRANSFER_READ_BIT,
                         VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
        }
    }

    endUpload(cmd);
    vmaDestroyBuffer(allocator_, stagingBuffer, stagingAllocation);

    VkImageViewCreateInfo viewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    viewInfo.image = record.image;
    viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format = format;
    viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    viewInfo.subresourceRange.baseMipLevel = 0;
    viewInfo.subresourceRange.levelCount = mipCount;
    viewInfo.subresourceRange.baseArrayLayer = 0;
    viewInfo.subresourceRange.layerCount = 1;
    checkVk(vkCreateImageView(device_, &viewInfo, nullptr, &record.view), "vkCreateImageView");

    textures_.push_back(record);
    vramBytes_ += rgbaMipBytes(width, height, mipCount);
    if (averageColors_.size() <= static_cast<size_t>(slot) * 3u + 2u) {
        averageColors_.resize(static_cast<size_t>(slot + 1u) * 3u, 0.5f);
    }
    computeAverageLinearRgb(rgba, width, height, srgb,
        &averageColors_[static_cast<size_t>(slot) * 3u]);
    writeTextureDescriptor(slot, record.view, sampler);
    return slot;
}

bool Bindless::textureAverageColor(uint32_t slot, float outRgb[3]) const {
    if (slot >= static_cast<uint32_t>(averageColors_.size() / 3u)) return false;
    outRgb[0] = averageColors_[static_cast<size_t>(slot) * 3u + 0u];
    outRgb[1] = averageColors_[static_cast<size_t>(slot) * 3u + 1u];
    outRgb[2] = averageColors_[static_cast<size_t>(slot) * 3u + 2u];
    return true;
}

std::vector<uint32_t> Bindless::addTexturesBatch(
    const std::vector<BindlessTextureUpload>& uploads) {
    std::vector<uint32_t> slots(uploads.size(), UINT32_MAX);
    struct Pending {
        size_t uploadIndex = 0;
        uint32_t slot = 0;
        TextureRecord record{};
        VkFormat format = VK_FORMAT_R8G8B8A8_UNORM;
        uint32_t width = 0;
        uint32_t height = 0;
        uint32_t mipCount = 0;
        VkBuffer stagingBuffer = VK_NULL_HANDLE;
        VmaAllocation stagingAllocation = VK_NULL_HANDLE;
        VkSampler sampler = VK_NULL_HANDLE;
        bool hasAlpha = false;
        bool bc = false;
        std::vector<std::vector<uint8_t>> bcMips;
        float avgColor[3] = {0.5f, 0.5f, 0.5f};
        std::vector<CpuMipLevel> cpuMips;
    };
    std::vector<Pending> pending;
    pending.reserve(uploads.size());

    for (size_t i = 0; i < uploads.size(); ++i) {
        const BindlessTextureUpload& up = uploads[i];
        if (up.rgba == nullptr || up.width == 0 || up.height == 0) {
            continue;
        }
        if (nextSlot_ >= kMaxTextures) {
            std::fprintf(stderr, "[bindless] addTexturesBatch: descriptor array full\n");
            continue;
        }
        Pending p;
        p.uploadIndex = i;
        p.slot = nextSlot_++;
        p.sampler = up.sampler;
        computeAverageLinearRgb(up.rgba, up.width, up.height, up.srgb, p.avgColor);

        // Global BC compression: BC7 for color, BC5 for normals, BC4 for
        // grayscale data maps. Tiny or odd images fall back to RGBA8.
        BcEncodedTexture enc;
        const bool wantBc = up.kind != 3u && up.width >= 8u && up.height >= 8u;
        if (wantBc) {
            BcTextureKind bcKind = BcTextureKind::ColorLinear;
            if (up.kind == 1u) bcKind = BcTextureKind::NormalBc5;
            else if (up.kind == 2u) bcKind = BcTextureKind::DataBc4;
            else bcKind = up.srgb ? BcTextureKind::ColorSrgb : BcTextureKind::ColorLinear;
            if (bcEncodeTexture(up.rgba, up.width, up.height, bcKind, enc)) {
                p.bc = true;
                p.format = static_cast<VkFormat>(bcVkFormatForKind(bcKind));
                p.width = enc.width;
                p.height = enc.height;
                p.mipCount = enc.mipCount;
                p.bcMips = std::move(enc.mipData);
            }
        }
        if (!p.bc) {
            p.format = up.srgb ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM;
            p.width = up.width;
            p.height = up.height;
            p.mipCount = static_cast<uint32_t>(
                std::floor(std::log2(static_cast<double>(std::max(up.width, up.height))))) + 1;
        }

        VkImageCreateInfo imageInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        imageInfo.imageType = VK_IMAGE_TYPE_2D;
        imageInfo.format = p.format;
        // BC mip chains are block-padded to multiples of 4: create the image at
        // the padded extent so every encoded mip level matches the Vulkan mip
        // dimensions exactly (non-BC paths have p.width == up.width).
        imageInfo.extent = {p.width, p.height, 1};
        imageInfo.mipLevels = p.mipCount;
        imageInfo.arrayLayers = 1;
        imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
        imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
        imageInfo.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                          VK_IMAGE_USAGE_SAMPLED_BIT;
        imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        VmaAllocationCreateInfo allocInfo{};
        allocInfo.usage = VMA_MEMORY_USAGE_AUTO;
        allocInfo.requiredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
        checkVk(vmaCreateImage(allocator_, &imageInfo, &allocInfo, &p.record.image,
            &p.record.allocation, nullptr), "vmaCreateImage (batch)");

        const size_t count = static_cast<size_t>(up.width) * up.height;
        if (!p.bc) {
            for (size_t k = 0; k < count; ++k) {
                if (up.rgba[k * 4 + 3] < 255) {
                    p.hasAlpha = true;
                    break;
                }
            }
        }
        std::vector<uint8_t> cpuStaging;
        if (p.bc) {
            for (const auto& m : p.bcMips) {
                cpuStaging.insert(cpuStaging.end(), m.begin(), m.end());
            }
        } else if (p.hasAlpha) {
            p.cpuMips = buildAlphaMipChain(up.rgba, up.width, up.height, up.srgb);
            for (const CpuMipLevel& level : p.cpuMips) {
                cpuStaging.insert(cpuStaging.end(), level.data.begin(), level.data.end());
            }
        }
        const VkDeviceSize byteSize = p.bc
            ? static_cast<VkDeviceSize>(cpuStaging.size())
            : (p.hasAlpha ? static_cast<VkDeviceSize>(cpuStaging.size())
                          : static_cast<VkDeviceSize>(up.width) * up.height * 4);
        VkBufferCreateInfo stagingInfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        stagingInfo.size = byteSize;
        stagingInfo.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
        stagingInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        VmaAllocationCreateInfo stagingAllocInfo{};
        stagingAllocInfo.usage = VMA_MEMORY_USAGE_AUTO;
        stagingAllocInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
                                 VMA_ALLOCATION_CREATE_MAPPED_BIT;
        VmaAllocationInfo stagingAllocationInfo{};
        checkVk(vmaCreateBuffer(allocator_, &stagingInfo, &stagingAllocInfo, &p.stagingBuffer,
            &p.stagingAllocation, &stagingAllocationInfo), "vmaCreateBuffer (batch staging)");
        std::memcpy(stagingAllocationInfo.pMappedData,
            p.bc ? cpuStaging.data() : (p.hasAlpha ? cpuStaging.data() : up.rgba),
            static_cast<size_t>(byteSize));
        checkVk(vmaFlushAllocation(allocator_, p.stagingAllocation, 0, VK_WHOLE_SIZE),
            "vmaFlushAllocation (batch staging)");
        pending.push_back(std::move(p));
    }
    if (pending.empty()) {
        return slots;
    }

    // One command buffer records every staging copy and GPU mip chain; a single
    // queue submit + wait idle synchronises the whole batch.
    const VkCommandBuffer cmd = beginUpload();
    for (Pending& p : pending) {
        imageBarrier(cmd, p.record.image, 0, p.mipCount, VK_IMAGE_LAYOUT_UNDEFINED,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
        if (p.bc) {
            // Pre-encoded BC mip chain: one copy per level, no GPU blit needed.
            VkDeviceSize levelOffset = 0;
            uint32_t mw = p.width;
            uint32_t mh = p.height;
            uint32_t mipW = p.width;
            uint32_t mipH = p.height;
            for (uint32_t level = 0; level < p.mipCount; ++level) {
                VkBufferImageCopy region{};
                region.bufferOffset = levelOffset;
                region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
                region.imageSubresource.mipLevel = level;
                region.imageSubresource.baseArrayLayer = 0;
                region.imageSubresource.layerCount = 1;
                // Clamp the block-aligned encoded extent to the real mip size
                // (non power-of-two dimensions can shrink below the 4x4 block grid).
                region.imageExtent = {std::min(mw, mipW), std::min(mh, mipH), 1};
                vkCmdCopyBufferToImage(cmd, p.stagingBuffer, p.record.image,
                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
                const uint32_t blockBytes = (p.format == VK_FORMAT_BC4_UNORM_BLOCK) ? 8u : 16u;
                levelOffset += static_cast<VkDeviceSize>(mw / 4u) * (mh / 4u) * blockBytes;
                if (level + 1u < p.mipCount) {
                    mw = std::max(4u, (mw >> 1) & ~3u);
                    mh = std::max(4u, (mh >> 1) & ~3u);
                    mipW = std::max(1u, mipW >> 1);
                    mipH = std::max(1u, mipH >> 1);
                }
            }
            imageBarrier(cmd, p.record.image, 0, p.mipCount, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
        } else if (p.hasAlpha) {
            VkDeviceSize levelOffset = 0;
            for (uint32_t level = 0; level < p.mipCount; ++level) {
                VkBufferImageCopy region{};
                region.bufferOffset = levelOffset;
                region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
                region.imageSubresource.mipLevel = level;
                region.imageSubresource.baseArrayLayer = 0;
                region.imageSubresource.layerCount = 1;
                region.imageExtent = {p.cpuMips[level].width, p.cpuMips[level].height, 1};
                vkCmdCopyBufferToImage(cmd, p.stagingBuffer, p.record.image,
                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
                levelOffset += static_cast<VkDeviceSize>(p.cpuMips[level].data.size());
            }
            imageBarrier(cmd, p.record.image, 0, p.mipCount, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
        } else {
            VkBufferImageCopy copyRegion{};
            copyRegion.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            copyRegion.imageSubresource.mipLevel = 0;
            copyRegion.imageSubresource.baseArrayLayer = 0;
            copyRegion.imageSubresource.layerCount = 1;
            copyRegion.imageExtent = {p.width, p.height, 1};
            vkCmdCopyBufferToImage(cmd, p.stagingBuffer, p.record.image,
                VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copyRegion);

            int32_t mipWidth = static_cast<int32_t>(p.width);
            int32_t mipHeight = static_cast<int32_t>(p.height);
            for (uint32_t level = 1; level < p.mipCount; ++level) {
                imageBarrier(cmd, p.record.image, level - 1, 1,
                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT,
                    VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                    VK_PIPELINE_STAGE_TRANSFER_BIT);
                const int32_t nextWidth = std::max(1, mipWidth / 2);
                const int32_t nextHeight = std::max(1, mipHeight / 2);
                VkImageBlit blit{};
                blit.srcOffsets[1] = {mipWidth, mipHeight, 1};
                blit.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
                blit.srcSubresource.mipLevel = level - 1;
                blit.srcSubresource.layerCount = 1;
                blit.dstOffsets[1] = {nextWidth, nextHeight, 1};
                blit.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
                blit.dstSubresource.mipLevel = level;
                blit.dstSubresource.layerCount = 1;
                vkCmdBlitImage(cmd, p.record.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                    p.record.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit,
                    VK_FILTER_LINEAR);
                mipWidth = nextWidth;
                mipHeight = nextHeight;
            }
            for (uint32_t level = 0; level < p.mipCount; ++level) {
                const bool isLast = (level == p.mipCount - 1);
                imageBarrier(cmd, p.record.image, level, 1,
                    isLast ? VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL
                           : VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                    isLast ? VK_ACCESS_TRANSFER_WRITE_BIT : VK_ACCESS_TRANSFER_READ_BIT,
                    VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                    VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
            }
        }
    }
    endUpload(cmd);

    for (Pending& p : pending) {
        vmaDestroyBuffer(allocator_, p.stagingBuffer, p.stagingAllocation);
        VkImageViewCreateInfo viewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        viewInfo.image = p.record.image;
        viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
        viewInfo.format = p.format;
        viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        viewInfo.subresourceRange.baseMipLevel = 0;
        viewInfo.subresourceRange.levelCount = p.mipCount;
        viewInfo.subresourceRange.baseArrayLayer = 0;
        viewInfo.subresourceRange.layerCount = 1;
        checkVk(vkCreateImageView(device_, &viewInfo, nullptr, &p.record.view),
            "vkCreateImageView (batch)");
        textures_.push_back(p.record);
        if (p.bc) {
            const uint64_t blockBytes = (p.format == VK_FORMAT_BC4_UNORM_BLOCK) ? 8u : 16u;
            vramBytes_ += bcMipBytes(p.width, p.height, p.mipCount, blockBytes);
        } else {
            vramBytes_ += rgbaMipBytes(p.width, p.height, p.mipCount);
        }
        if (averageColors_.size() <= static_cast<size_t>(p.slot) * 3u + 2u) {
            averageColors_.resize(static_cast<size_t>(p.slot + 1u) * 3u, 0.5f);
        }
        averageColors_[static_cast<size_t>(p.slot) * 3u + 0u] = p.avgColor[0];
        averageColors_[static_cast<size_t>(p.slot) * 3u + 1u] = p.avgColor[1];
        averageColors_[static_cast<size_t>(p.slot) * 3u + 2u] = p.avgColor[2];
        writeTextureDescriptor(p.slot, p.record.view, p.sampler);
        slots[p.uploadIndex] = p.slot;
    }
    return slots;
}

void Bindless::bindMaterialBuffer(VkBuffer buffer, VkDeviceSize size) {
    VkDescriptorBufferInfo bufferInfo{};
    bufferInfo.buffer = buffer;
    bufferInfo.offset = 0;
    bufferInfo.range = size;

    VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    write.dstSet = set_;
    write.dstBinding = kMaterialBinding;
    write.dstArrayElement = 0;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    write.pBufferInfo = &bufferInfo;
    vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);
}

void Bindless::bindFrameBuffer(VkBuffer buffer, VkDeviceSize size) {
    VkDescriptorBufferInfo bufferInfo{};
    bufferInfo.buffer = buffer;
    bufferInfo.offset = 0;
    bufferInfo.range = size;

    VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    write.dstSet = set_;
    write.dstBinding = kFrameBinding;
    write.dstArrayElement = 0;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    write.pBufferInfo = &bufferInfo;
    vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);
}

void Bindless::bindPaintBuffer(VkBuffer buffer, VkDeviceSize size) {
    VkDescriptorBufferInfo bufferInfo{};
    bufferInfo.buffer = buffer;
    bufferInfo.offset = 0;
    bufferInfo.range = size;

    VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    write.dstSet = set_;
    write.dstBinding = kPaintBinding;
    write.dstArrayElement = 0;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    write.pBufferInfo = &bufferInfo;
    vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);
}
