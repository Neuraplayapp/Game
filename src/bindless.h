// Bindless descriptor heap (descriptor set 0) shared by every draw call:
//   binding 0: runtime array of combined image samplers  (textures[])
//   binding 1: storage buffer of GpuMaterial             (materials[])
//   binding 2: uniform buffer with per-frame data        (frame)
//   binding 3: storage buffer of terrain paint dabs      (paintDabs[])
//
// The set is allocated from an UPDATE_AFTER_BIND pool so texture descriptors
// can be added while command buffers are in flight; PARTIALLY_BOUND lets the
// array be larger than the number of textures actually uploaded.
#pragma once

#include <vulkan/vulkan.h>
#include <vk_mem_alloc.h>

#include <cstdint>
#include <vector>

class Bindless {
public:
    static constexpr uint32_t kMaxTextures = 4096;
    static constexpr uint32_t kTextureBinding = 0;
    static constexpr uint32_t kMaterialBinding = 1;
    static constexpr uint32_t kFrameBinding = 2;
    static constexpr uint32_t kPaintBinding = 3;

    Bindless() = default;
    Bindless(const Bindless&) = delete;
    Bindless& operator=(const Bindless&) = delete;

    void init(VkDevice device, VmaAllocator allocator, VkQueue queue, uint32_t queueFamily);
    void shutdown();

    VkDescriptorSetLayout layout() const { return layout_; }
    VkDescriptorSet set() const { return set_; }

    // Uploads RGBA8 pixels into a new VMA mipmapped image and writes the
    // combined image sampler into the next free array slot. Returns the slot
    // index, or UINT32_MAX on failure.
    uint32_t addTexture(const uint8_t* rgba, uint32_t width, uint32_t height,
                        bool srgb, VkSampler sampler);

    // Batched variant: records every staging copy and GPU mip chain into one
    // command buffer with a single submit + queue wait (no per-texture idle).
    // Returned slots line up with `uploads`; failed entries are UINT32_MAX.
    struct BindlessTextureUpload {
        const uint8_t* rgba = nullptr;
        uint32_t width = 0;
        uint32_t height = 0;
        bool srgb = false;
        VkSampler sampler = VK_NULL_HANDLE;
        // BC compression hint: 0 = color (BC7, sRGB/linear per `srgb`),
        // 1 = tangent normal map (BC5 RG), 2 = grayscale data (BC4 in R),
        // 3 = force uncompressed RGBA8.
        uint32_t kind = 0;
    };
    std::vector<uint32_t> addTexturesBatch(const std::vector<BindlessTextureUpload>& uploads);

    void bindMaterialBuffer(VkBuffer buffer, VkDeviceSize size);
    void bindFrameBuffer(VkBuffer buffer, VkDeviceSize size);
    void bindPaintBuffer(VkBuffer buffer, VkDeviceSize size);

    // Average linearised RGB of an uploaded texture slot (used for editor
    // palette previews / thumbnails without extra GPU readbacks).
    bool textureAverageColor(uint32_t slot, float outRgb[3]) const;
    // Actual GPU image memory of every uploaded texture (mips included).
    uint64_t vramBytes() const { return vramBytes_; }
    uint32_t textureCount() const { return nextSlot_; }

private:
    struct TextureRecord {
        VkImage image = VK_NULL_HANDLE;
        VmaAllocation allocation = VK_NULL_HANDLE;
        VkImageView view = VK_NULL_HANDLE;
    };

    VkCommandBuffer beginUpload();
    void endUpload(VkCommandBuffer cmd);
    void writeTextureDescriptor(uint32_t slot, VkImageView view, VkSampler sampler);

    VkDevice device_ = VK_NULL_HANDLE;
    VmaAllocator allocator_ = VK_NULL_HANDLE;
    VkQueue queue_ = VK_NULL_HANDLE;
    VkCommandPool uploadPool_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout layout_ = VK_NULL_HANDLE;
    VkDescriptorPool pool_ = VK_NULL_HANDLE;
    VkDescriptorSet set_ = VK_NULL_HANDLE;
    std::vector<TextureRecord> textures_;
    std::vector<float> averageColors_; // 3 floats per slot (linear RGB)
    uint32_t nextSlot_ = 0;
    uint64_t vramBytes_ = 0;
};
