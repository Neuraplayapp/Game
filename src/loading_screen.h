// The picture, title and progress bar shown while the game starts or a world is built.
//
// Draws on the processor and copies the result into the swapchain, so it needs no shaders, no
// descriptor sets and no ImGui: it works before any of those exist and in the middle of a load.
// A missing picture or font never stops the game; it just shows less.
#pragma once

#include <vk_mem_alloc.h>
#include <vulkan/vulkan.h>

#include <chrono>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

struct LoadingScreenContent {
    std::string art = "assets/loading/hemlock_vale.jpg";
    std::string title = "Hemlock Vale";
    std::string subtitle = "The Medieval Experience";
    std::vector<std::string> tips;
};

class LoadingScreen {
public:
    struct Target {
        VkDevice device = VK_NULL_HANDLE;
        VmaAllocator allocator = VK_NULL_HANDLE;
        VkQueue queue = VK_NULL_HANDLE;
        uint32_t queueFamily = 0;
        VkSwapchainKHR swapchain = VK_NULL_HANDLE;
        const std::vector<VkImage>* images = nullptr;
        VkExtent2D extent{};
        VkFormat format = VK_FORMAT_UNDEFINED;
        // Frame generation wraps these two; empty = plain Vulkan.
        std::function<VkResult(uint64_t timeout, VkFence fence, uint32_t* index)> acquire;
        std::function<VkResult(const VkPresentInfoKHR* info)> present;
    };

    void setContent(const LoadingScreenContent& content, const std::string& fontDir);
    void setPlace(const std::string& place) { place_ = place; } // the world being entered
    // Starts a new load: another tip, progress from zero.
    void begin();
    // Shows progress (0..1, never backwards) if the last picture is old enough. Returns whether it was shown.
    bool show(const Target& target, float progress, const std::string& step, bool now = false);

    // The picture itself, RGBA8, for the given size.
    const std::vector<uint8_t>& compose(uint32_t width, uint32_t height, float progress, const std::string& step);

private:
    struct Font {
        std::vector<uint8_t> file;
        bool loaded = false;
    };
    void scaleArt(uint32_t width, uint32_t height);
    float textWidth(const Font& font, const std::string& text, float size, float spacing) const;
    void text(const Font& font, const std::string& text, float x, float baseline, float size, float spacing,
              const float (&rgb)[3], float alpha);
    void rect(float x0, float y0, float x1, float y1, const float (&rgb)[3], float alpha);

    LoadingScreenContent content_;
    std::string place_;
    Font titleFont_;
    Font textFont_;
    std::vector<uint8_t> art_;   // as loaded
    int artW_ = 0;
    int artH_ = 0;
    std::vector<uint8_t> base_;  // art at screen size
    std::vector<uint8_t> frame_;
    uint32_t w_ = 0;
    uint32_t h_ = 0;
    float progress_ = 0.0f;
    size_t tip_ = 0;
    std::chrono::steady_clock::time_point last_{};
};
