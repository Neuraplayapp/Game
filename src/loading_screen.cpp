#include "loading_screen.h"

#include <stb_image.h>

#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wall"
#pragma GCC diagnostic ignored "-Wextra"
#pragma GCC diagnostic ignored "-Wunused-function"
#elif defined(_MSC_VER)
#pragma warning(push, 0)
#pragma warning(disable : 4505)
#endif
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include <stb_truetype.h>
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#elif defined(_MSC_VER)
#pragma warning(pop)
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>

namespace {

std::vector<uint8_t> readFile(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return {};
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// UTF-8, so Swedish text works.
std::vector<int> codepoints(const std::string& s) {
    std::vector<int> out;
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        const size_t n = c < 0x80 ? 1u : c < 0xE0 ? 2u : c < 0xF0 ? 3u : 4u;
        int v = n == 1u ? c : c & (0xFF >> (n + 1u));
        for (size_t k = 1; k < n && i + k < s.size(); ++k) v = (v << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3F);
        out.push_back(v);
        i += n;
    }
    return out;
}

constexpr float kCream[3] = {244.0f, 234.0f, 212.0f};
constexpr float kGold[3] = {219.0f, 176.0f, 98.0f};
constexpr float kDark[3] = {8.0f, 10.0f, 10.0f};

} // namespace

void LoadingScreen::setContent(const LoadingScreenContent& content, const std::string& fontDir) {
    content_ = content;
    const auto load = [&](Font& font, const char* name) {
        font.file = readFile(fontDir + "/" + name);
        stbtt_fontinfo info;
        font.loaded = !font.file.empty() && stbtt_InitFont(&info, font.file.data(), 0) != 0;
        if (!font.loaded) std::printf("[loading] font %s/%s not found\n", fontDir.c_str(), name);
    };
    load(titleFont_, "Cinzel_600SemiBold.ttf");
    load(textFont_, "AlegreyaSans_500Medium.ttf");
    art_.clear();
    base_.clear();
    int channels = 0;
    if (stbi_uc* pixels = stbi_load(content_.art.c_str(), &artW_, &artH_, &channels, 4)) {
        art_.assign(pixels, pixels + static_cast<size_t>(artW_) * static_cast<size_t>(artH_) * 4u);
        stbi_image_free(pixels);
    } else {
        std::printf("[loading] picture %s not found\n", content_.art.c_str());
    }
    tip_ = static_cast<size_t>(std::chrono::system_clock::now().time_since_epoch().count() / 1000003);
}

void LoadingScreen::begin() {
    progress_ = 0.0f;
    ++tip_;
    last_ = {};
}

void LoadingScreen::scaleArt(uint32_t width, uint32_t height) {
    if (!base_.empty() && w_ == width && h_ == height) return;
    w_ = width;
    h_ = height;
    base_.assign(static_cast<size_t>(width) * height * 4u, 255u);
    if (art_.empty()) {
        for (size_t i = 0; i < base_.size(); i += 4u) {
            base_[i] = 16u;
            base_[i + 1u] = 19u;
            base_[i + 2u] = 21u;
        }
        return;
    }
    // Fill the screen, crop what sticks out.
    const float scale = std::max(static_cast<float>(width) / static_cast<float>(artW_),
        static_cast<float>(height) / static_cast<float>(artH_));
    const float ox = (static_cast<float>(artW_) - static_cast<float>(width) / scale) * 0.5f;
    const float oy = (static_cast<float>(artH_) - static_cast<float>(height) / scale) * 0.5f;
    for (uint32_t y = 0; y < height; ++y) {
        const float sy = std::clamp(oy + (static_cast<float>(y) + 0.5f) / scale - 0.5f, 0.0f, static_cast<float>(artH_ - 1));
        const int y0 = static_cast<int>(sy);
        const int y1 = std::min(y0 + 1, artH_ - 1);
        const float fy = sy - static_cast<float>(y0);
        for (uint32_t x = 0; x < width; ++x) {
            const float sx = std::clamp(ox + (static_cast<float>(x) + 0.5f) / scale - 0.5f, 0.0f, static_cast<float>(artW_ - 1));
            const int x0 = static_cast<int>(sx);
            const int x1 = std::min(x0 + 1, artW_ - 1);
            const float fx = sx - static_cast<float>(x0);
            const auto at = [&](int px, int py, size_t c) {
                return static_cast<float>(art_[(static_cast<size_t>(py) * static_cast<size_t>(artW_) + static_cast<size_t>(px)) * 4u + c]);
            };
            uint8_t* out = &base_[(static_cast<size_t>(y) * width + x) * 4u];
            for (size_t c = 0; c < 3u; ++c) {
                const float top = at(x0, y0, c) + (at(x1, y0, c) - at(x0, y0, c)) * fx;
                const float low = at(x0, y1, c) + (at(x1, y1, c) - at(x0, y1, c)) * fx;
                out[c] = static_cast<uint8_t>(top + (low - top) * fy + 0.5f);
            }
        }
    }
}

void LoadingScreen::rect(float x0, float y0, float x1, float y1, const float (&rgb)[3], float alpha) {
    const int ax = std::max(static_cast<int>(std::floor(x0)), 0);
    const int bx = std::min(static_cast<int>(std::ceil(x1)), static_cast<int>(w_));
    const int ay = std::max(static_cast<int>(std::floor(y0)), 0);
    const int by = std::min(static_cast<int>(std::ceil(y1)), static_cast<int>(h_));
    for (int y = ay; y < by; ++y) {
        const float cy = std::clamp(std::min(static_cast<float>(y + 1), y1) - std::max(static_cast<float>(y), y0), 0.0f, 1.0f);
        for (int x = ax; x < bx; ++x) {
            const float cx = std::clamp(std::min(static_cast<float>(x + 1), x1) - std::max(static_cast<float>(x), x0), 0.0f, 1.0f);
            uint8_t* p = &frame_[(static_cast<size_t>(y) * w_ + static_cast<size_t>(x)) * 4u];
            const float a = alpha * cx * cy;
            for (size_t c = 0; c < 3u; ++c) p[c] = static_cast<uint8_t>(static_cast<float>(p[c]) * (1.0f - a) + rgb[c] * a + 0.5f);
        }
    }
}

float LoadingScreen::textWidth(const Font& font, const std::string& text, float size, float spacing) const {
    if (!font.loaded) return 0.0f;
    stbtt_fontinfo info;
    stbtt_InitFont(&info, font.file.data(), 0);
    const float scale = stbtt_ScaleForPixelHeight(&info, size);
    float x = 0.0f;
    const std::vector<int> cp = codepoints(text);
    for (size_t i = 0; i < cp.size(); ++i) {
        int advance = 0;
        int bearing = 0;
        stbtt_GetCodepointHMetrics(&info, cp[i], &advance, &bearing);
        x += static_cast<float>(advance) * scale;
        if (i + 1u < cp.size()) x += static_cast<float>(stbtt_GetCodepointKernAdvance(&info, cp[i], cp[i + 1u])) * scale + spacing;
    }
    return x;
}

void LoadingScreen::text(const Font& font, const std::string& text, float x, float baseline, float size, float spacing,
                         const float (&rgb)[3], float alpha) {
    if (!font.loaded) return;
    stbtt_fontinfo info;
    stbtt_InitFont(&info, font.file.data(), 0);
    const float scale = stbtt_ScaleForPixelHeight(&info, size);
    const std::vector<int> cp = codepoints(text);
    std::vector<uint8_t> glyph;
    for (size_t i = 0; i < cp.size(); ++i) {
        int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        const float fx = x - std::floor(x);
        stbtt_GetCodepointBitmapBoxSubpixel(&info, cp[i], scale, scale, fx, 0.0f, &x0, &y0, &x1, &y1);
        const int gw = x1 - x0;
        const int gh = y1 - y0;
        if (gw > 0 && gh > 0) {
            glyph.assign(static_cast<size_t>(gw) * static_cast<size_t>(gh), 0u);
            stbtt_MakeCodepointBitmapSubpixel(&info, glyph.data(), gw, gh, gw, scale, scale, fx, 0.0f, cp[i]);
            for (int gy = 0; gy < gh; ++gy) {
                const int py = static_cast<int>(baseline) + y0 + gy;
                if (py < 0 || py >= static_cast<int>(h_)) continue;
                for (int gx = 0; gx < gw; ++gx) {
                    const int px = static_cast<int>(std::floor(x)) + x0 + gx;
                    if (px < 0 || px >= static_cast<int>(w_)) continue;
                    const float a = alpha * static_cast<float>(glyph[static_cast<size_t>(gy) * static_cast<size_t>(gw) + static_cast<size_t>(gx)]) / 255.0f;
                    if (a <= 0.0f) continue;
                    uint8_t* p = &frame_[(static_cast<size_t>(py) * w_ + static_cast<size_t>(px)) * 4u];
                    for (size_t c = 0; c < 3u; ++c) p[c] = static_cast<uint8_t>(static_cast<float>(p[c]) * (1.0f - a) + rgb[c] * a + 0.5f);
                }
            }
        }
        int advance = 0;
        int bearing = 0;
        stbtt_GetCodepointHMetrics(&info, cp[i], &advance, &bearing);
        x += static_cast<float>(advance) * scale + spacing;
        if (i + 1u < cp.size()) x += static_cast<float>(stbtt_GetCodepointKernAdvance(&info, cp[i], cp[i + 1u])) * scale;
    }
}

const std::vector<uint8_t>& LoadingScreen::compose(uint32_t width, uint32_t height, float progress, const std::string& step) {
    scaleArt(width, height);
    frame_ = base_;
    const float w = static_cast<float>(width);
    const float h = static_cast<float>(height);
    const float u = std::min(h / 1080.0f, w / 1400.0f); // one unit is a pixel at full HD
    const auto centred = [&](const Font& font, const std::string& s, float y, float size, float spacing,
                             const float (&rgb)[3], float alpha) {
        const float x = (w - textWidth(font, s, size, spacing)) * 0.5f;
        const float d = std::max(2.0f * u, 1.0f);
        text(font, s, x + d, y + d, size, spacing, kDark, alpha * 0.55f);
        text(font, s, x, y, size, spacing, rgb, alpha);
    };
    centred(titleFont_, content_.title, h * 0.165f, 104.0f * u, 7.0f * u, kCream, 1.0f);
    if (!content_.subtitle.empty()) {
        const float y = h * 0.165f + 50.0f * u;
        const float half = textWidth(textFont_, content_.subtitle, 32.0f * u, 3.0f * u) * 0.5f;
        centred(textFont_, content_.subtitle, y, 32.0f * u, 3.0f * u, kGold, 0.95f);
        for (const float side : {-1.0f, 1.0f}) {
            const float a = w * 0.5f + side * (half + 26.0f * u);
            const float b = a + side * 120.0f * u;
            rect(std::min(a, b), y - 9.0f * u, std::max(a, b), y - 9.0f * u + std::max(1.6f * u, 1.0f), kGold, 0.6f);
        }
    }

    // Bottom: where to, a hint, how far along.
    const float bar = std::min(w * 0.46f, 900.0f * u);
    const float x0 = (w - bar) * 0.5f;
    const float y0 = h - 74.0f * u;
    const float thick = std::max(4.0f * u, 2.0f);
    const float done = std::clamp(progress, 0.0f, 1.0f);
    if (!content_.tips.empty()) {
        centred(textFont_, content_.tips[tip_ % content_.tips.size()], y0 - 64.0f * u, 30.0f * u, 0.0f, kCream, 0.92f);
    }
    rect(x0 - 1.0f, y0 - 1.0f, x0 + bar + 1.0f, y0 + thick + 1.0f, kDark, 0.55f);
    rect(x0, y0, x0 + bar, y0 + thick, kCream, 0.16f);
    rect(x0, y0, x0 + bar * done, y0 + thick, kGold, 1.0f);
    const float tipX = x0 + bar * done;
    rect(tipX - 1.5f * u, y0 - 4.0f * u, tipX + 1.5f * u, y0 + thick + 4.0f * u, kCream, 0.95f);
    text(textFont_, step, x0, y0 + thick + 32.0f * u, 24.0f * u, 0.0f, kCream, 0.80f);
    if (!place_.empty()) {
        text(textFont_, place_, x0 + bar - textWidth(textFont_, place_, 24.0f * u, 0.0f), y0 + thick + 32.0f * u,
            24.0f * u, 0.0f, kGold, 0.95f);
    }
    return frame_;
}

bool LoadingScreen::show(const Target& t, float progress, const std::string& step, bool now) {
    progress_ = std::max(progress_, std::clamp(progress, 0.0f, 1.0f));
    const auto time = std::chrono::steady_clock::now();
    if (!now && time - last_ < std::chrono::milliseconds(90)) return false;
    if (t.swapchain == VK_NULL_HANDLE || t.images == nullptr || t.images->empty() || t.extent.width == 0u || t.extent.height == 0u) {
        return false;
    }
    last_ = time;
    // Above full HD the picture is stretched by the copy; it is a painting, not a menu.
    const float shrink = std::min(1.0f, 1920.0f / static_cast<float>(t.extent.width));
    const uint32_t width = std::max(1u, static_cast<uint32_t>(static_cast<float>(t.extent.width) * shrink));
    const uint32_t height = std::max(1u, static_cast<uint32_t>(static_cast<float>(t.extent.height) * shrink));
    const std::vector<uint8_t>& pixels = compose(width, height, progress_, step);

    VkCommandPool pool = VK_NULL_HANDLE;
    VkFence acquired = VK_NULL_HANDLE;
    VkSemaphore drawn = VK_NULL_HANDLE;
    VkBuffer buffer = VK_NULL_HANDLE;
    VmaAllocation bufferMemory = VK_NULL_HANDLE;
    VkImage image = VK_NULL_HANDLE;
    VmaAllocation imageMemory = VK_NULL_HANDLE;
    bool shown = false;
    [&] {
        VkFenceCreateInfo fenceInfo{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        VkSemaphoreCreateInfo semaphoreInfo{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        VkCommandPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        poolInfo.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
        poolInfo.queueFamilyIndex = t.queueFamily;
        VkBufferCreateInfo bufferInfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bufferInfo.size = pixels.size();
        bufferInfo.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
        VmaAllocationCreateInfo host{};
        host.usage = VMA_MEMORY_USAGE_AUTO;
        host.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
        VmaAllocationInfo mapped{};
        // The copy converts formats; the source says how the numbers are meant.
        const bool linearTarget = t.format == VK_FORMAT_B8G8R8A8_SRGB || t.format == VK_FORMAT_R8G8B8A8_SRGB ||
            t.format == VK_FORMAT_R16G16B16A16_SFLOAT;
        VkImageCreateInfo imageInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        imageInfo.imageType = VK_IMAGE_TYPE_2D;
        imageInfo.format = linearTarget ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM;
        imageInfo.extent = {width, height, 1u};
        imageInfo.mipLevels = 1u;
        imageInfo.arrayLayers = 1u;
        imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
        imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
        imageInfo.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        VmaAllocationCreateInfo local{};
        local.usage = VMA_MEMORY_USAGE_AUTO;
        if (vkCreateFence(t.device, &fenceInfo, nullptr, &acquired) != VK_SUCCESS ||
            vkCreateSemaphore(t.device, &semaphoreInfo, nullptr, &drawn) != VK_SUCCESS ||
            vkCreateCommandPool(t.device, &poolInfo, nullptr, &pool) != VK_SUCCESS ||
            vmaCreateBuffer(t.allocator, &bufferInfo, &host, &buffer, &bufferMemory, &mapped) != VK_SUCCESS ||
            vmaCreateImage(t.allocator, &imageInfo, &local, &image, &imageMemory, nullptr) != VK_SUCCESS) return;
        std::memcpy(mapped.pMappedData, pixels.data(), pixels.size());
        if (vmaFlushAllocation(t.allocator, bufferMemory, 0, VK_WHOLE_SIZE) != VK_SUCCESS) return;

        // Never wait long for an image: loading goes on whether this is seen or not.
        uint32_t index = 0;
        const VkResult got = t.acquire ? t.acquire(200000000ull, acquired, &index)
            : vkAcquireNextImageKHR(t.device, t.swapchain, 200000000ull, VK_NULL_HANDLE, acquired, &index);
        if (got != VK_SUCCESS && got != VK_SUBOPTIMAL_KHR) return; // resized or minimised
        if (vkWaitForFences(t.device, 1, &acquired, VK_TRUE, UINT64_MAX) != VK_SUCCESS || index >= t.images->size()) return;

        VkCommandBufferAllocateInfo allocInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        allocInfo.commandPool = pool;
        allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocInfo.commandBufferCount = 1;
        VkCommandBuffer cmd = VK_NULL_HANDLE;
        if (vkAllocateCommandBuffers(t.device, &allocInfo, &cmd) != VK_SUCCESS) return;
        VkCommandBufferBeginInfo beginInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        if (vkBeginCommandBuffer(cmd, &beginInfo) != VK_SUCCESS) return;
        const auto barrier = [&](VkImage which, VkImageLayout from, VkImageLayout to, VkAccessFlags before, VkAccessFlags after,
                                 VkPipelineStageFlags stageBefore, VkPipelineStageFlags stageAfter) {
            VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
            b.srcAccessMask = before;
            b.dstAccessMask = after;
            b.oldLayout = from;
            b.newLayout = to;
            b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            b.image = which;
            b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            vkCmdPipelineBarrier(cmd, stageBefore, stageAfter, 0, 0, nullptr, 0, nullptr, 1, &b);
        };
        const VkImage screen = (*t.images)[index];
        barrier(image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
        VkBufferImageCopy copy{};
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.imageExtent = {width, height, 1u};
        vkCmdCopyBufferToImage(cmd, buffer, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
        barrier(image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
        barrier(screen, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
        VkImageBlit blit{};
        blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        blit.srcOffsets[1] = {static_cast<int32_t>(width), static_cast<int32_t>(height), 1};
        blit.dstSubresource = blit.srcSubresource;
        blit.dstOffsets[1] = {static_cast<int32_t>(t.extent.width), static_cast<int32_t>(t.extent.height), 1};
        vkCmdBlitImage(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, screen, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit,
            VK_FILTER_LINEAR);
        barrier(screen, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_ACCESS_TRANSFER_WRITE_BIT, 0,
            VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
        if (vkEndCommandBuffer(cmd) != VK_SUCCESS) return;
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.commandBufferCount = 1;
        submit.pCommandBuffers = &cmd;
        submit.signalSemaphoreCount = 1;
        submit.pSignalSemaphores = &drawn;
        if (vkQueueSubmit(t.queue, 1, &submit, VK_NULL_HANDLE) != VK_SUCCESS) return;
        VkPresentInfoKHR present{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
        present.waitSemaphoreCount = 1;
        present.pWaitSemaphores = &drawn;
        present.swapchainCount = 1;
        present.pSwapchains = &t.swapchain;
        present.pImageIndices = &index;
        const VkResult presented = t.present ? t.present(&present) : vkQueuePresentKHR(t.queue, &present);
        shown = presented == VK_SUCCESS || presented == VK_SUBOPTIMAL_KHR;
    }();
    vkQueueWaitIdle(t.queue);
    if (image != VK_NULL_HANDLE) vmaDestroyImage(t.allocator, image, imageMemory);
    if (buffer != VK_NULL_HANDLE) vmaDestroyBuffer(t.allocator, buffer, bufferMemory);
    if (pool != VK_NULL_HANDLE) vkDestroyCommandPool(t.device, pool, nullptr);
    if (drawn != VK_NULL_HANDLE) vkDestroySemaphore(t.device, drawn, nullptr);
    if (acquired != VK_NULL_HANDLE) vkDestroyFence(t.device, acquired, nullptr);
    return shown;
}
