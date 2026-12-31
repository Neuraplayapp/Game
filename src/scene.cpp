#include "scene.h"

#include "asset_pack.h"
#include "bindless.h"
#include "rigged_model.h"

#include <fastgltf/core.hpp>
#include <fastgltf/tools.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <meshoptimizer.h>
#include "mesh_simplify.h"
#include <stb_image.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <limits>
#include <map>
#include <thread>
#include <unordered_map>
#include <utility>
#include <variant>

namespace {

// Mean sRGB colour of the opaque (alpha >= 0.5) texels of an albedo atlas.
// Alpha-cutout foliage cards carry dark leaf pixels on a mostly transparent
// sheet; the opaque mean drives the per-material foliage albedo lift.
glm::vec3 meanOpaqueSrgb(const uint8_t* rgba, uint32_t w, uint32_t h) {
    const size_t count = static_cast<size_t>(w) * h;
    double r = 0.0, g = 0.0, b = 0.0, n = 0.0;
    for (size_t i = 0; i < count; ++i) {
        if (rgba[i * 4u + 3u] < 128u) continue;
        r += rgba[i * 4u] / 255.0;
        g += rgba[i * 4u + 1u] / 255.0;
        b += rgba[i * 4u + 2u] / 255.0;
        n += 1.0;
    }
    if (n < 1.0) {
        for (size_t i = 0; i < count; ++i) {
            r += rgba[i * 4u] / 255.0;
            g += rgba[i * 4u + 1u] / 255.0;
            b += rgba[i * 4u + 2u] / 255.0;
            n += 1.0;
        }
    }
    if (n < 1.0) return glm::vec3(0.5f);
    return glm::vec3(static_cast<float>(r / n), static_cast<float>(g / n),
        static_cast<float>(b / n));
}

float srgbToLinear(float c) {
    return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

glm::mat4 toGlmMat4(const fastgltf::math::nmat4x4& m) {
    glm::mat4 out(1.0f);
    for (int col = 0; col < 4; ++col) {
        for (int row = 0; row < 4; ++row) {
            out[col][row] = m[col][row];
        }
    }
    return out;
}

glm::mat4 localTransform(const fastgltf::Node& node) {
    if (const auto* matrix = std::get_if<fastgltf::math::nmat4x4>(&node.transform)) {
        return toGlmMat4(*matrix);
    }
    const auto& trs = std::get<fastgltf::TRS>(node.transform);
    const glm::vec3 translation(trs.translation.x(), trs.translation.y(), trs.translation.z());
    const glm::quat rotation(trs.rotation.w(), trs.rotation.x(), trs.rotation.y(), trs.rotation.z());
    const glm::vec3 scale(trs.scale.x(), trs.scale.y(), trs.scale.z());
    return glm::translate(glm::mat4(1.0f), translation) * glm::mat4_cast(rotation) *
           glm::scale(glm::mat4(1.0f), scale);
}

VkSampler createSampler(VkDevice device, const fastgltf::Sampler& sampler, float maxAnisotropy) {
    const auto toVkFilter = [](std::optional<fastgltf::Filter> filter, VkFilter fallback) {
        if (!filter.has_value()) {
            return fallback;
        }
        switch (*filter) {
            case fastgltf::Filter::Nearest:
            case fastgltf::Filter::NearestMipMapNearest:
            case fastgltf::Filter::NearestMipMapLinear:
                return VK_FILTER_NEAREST;
            default:
                return VK_FILTER_LINEAR;
        }
    };
    const auto toVkMipMode = [](std::optional<fastgltf::Filter> filter) {
        if (!filter.has_value()) {
            return VK_SAMPLER_MIPMAP_MODE_LINEAR;
        }
        switch (*filter) {
            case fastgltf::Filter::NearestMipMapNearest:
            case fastgltf::Filter::LinearMipMapNearest:
                return VK_SAMPLER_MIPMAP_MODE_NEAREST;
            default:
                return VK_SAMPLER_MIPMAP_MODE_LINEAR;
        }
    };
    const auto toVkAddress = [](fastgltf::Wrap wrap) {
        switch (wrap) {
            case fastgltf::Wrap::ClampToEdge: return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            case fastgltf::Wrap::MirroredRepeat: return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
            default: return VK_SAMPLER_ADDRESS_MODE_REPEAT;
        }
    };

    VkSamplerCreateInfo info{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    info.magFilter = toVkFilter(sampler.magFilter, VK_FILTER_LINEAR);
    info.minFilter = toVkFilter(sampler.minFilter, VK_FILTER_LINEAR);
    info.mipmapMode = toVkMipMode(sampler.minFilter);
    info.addressModeU = toVkAddress(sampler.wrapS);
    info.addressModeV = toVkAddress(sampler.wrapT);
    info.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    info.anisotropyEnable = (maxAnisotropy > 1.0f) ? VK_TRUE : VK_FALSE;
    info.maxAnisotropy = (maxAnisotropy > 1.0f) ? maxAnisotropy : 1.0f;
    info.compareEnable = VK_FALSE;
    info.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK;
    info.unnormalizedCoordinates = VK_FALSE;
    info.minLod = 0.0f;
    info.maxLod = VK_LOD_CLAMP_NONE;

    VkSampler out = VK_NULL_HANDLE;
    if (vkCreateSampler(device, &info, nullptr, &out) != VK_SUCCESS) {
        return VK_NULL_HANDLE;
    }
    return out;
}

std::span<const std::byte> imageBytes(const fastgltf::Asset& asset, const fastgltf::Image& image) {
    return std::visit(fastgltf::visitor{
        [](const auto&) -> std::span<const std::byte> { return {}; },
        [](const fastgltf::sources::Array& array) -> std::span<const std::byte> {
            return {array.bytes.data(), array.bytes.size()};
        },
        [](const fastgltf::sources::Vector& vector) -> std::span<const std::byte> {
            return {vector.bytes.data(), vector.bytes.size()};
        },
        [](const fastgltf::sources::ByteView& view) -> std::span<const std::byte> {
            return view.bytes;
        },
        [&](const fastgltf::sources::BufferView& view) -> std::span<const std::byte> {
            const fastgltf::DefaultBufferDataAdapter adapter{};
            return adapter(asset, view.bufferViewIndex);
        },
    }, image.data);
}

std::vector<uint8_t> boxDownsampleRgba(const uint8_t* src, uint32_t sw, uint32_t sh,
                                       uint32_t dw, uint32_t dh, bool srgb, bool isNormal);
uint64_t mipChainBytes(uint32_t w, uint32_t h);

// Drops vertices no longer referenced by the index buffer after decimation,
// remapping indices and carrying per-vertex rig influences along.
void compactMeshVertices(std::vector<Vertex>& verts, std::vector<uint32_t>& indices,
                         std::vector<RigInfluence>* influences) {
    std::vector<uint32_t> remap(verts.size(), UINT32_MAX);
    std::vector<Vertex> newVerts;
    newVerts.reserve(verts.size());
    std::vector<RigInfluence> newInf;
    if (influences != nullptr) newInf.reserve(verts.size());
    for (uint32_t& idx : indices) {
        if (idx >= verts.size()) continue;
        if (remap[idx] == UINT32_MAX) {
            remap[idx] = static_cast<uint32_t>(newVerts.size());
            newVerts.push_back(verts[idx]);
            if (influences != nullptr) {
                newInf.push_back(idx < influences->size() ? (*influences)[idx] : RigInfluence{});
            }
        }
        idx = remap[idx];
    }
    verts.swap(newVerts);
    if (influences != nullptr) influences->swap(newInf);
}

// Normalised key for the generated parallax height maps (assets_src/textures/
// house/<key>_height.png). Mirrors tools/build_house_heightmaps.py: strip the
// glTF duplicate suffix, lowercase, collapse non-alphanumerics to underscores.
std::string houseHeightKey(const std::string& loweredName) {
    size_t end = loweredName.size();
    const size_t dot = loweredName.find_last_of('.');
    if (dot != std::string::npos && dot + 1u < loweredName.size()) {
        bool digitsOnly = true;
        for (size_t i = dot + 1u; i < loweredName.size(); ++i) {
            if (!std::isdigit(static_cast<unsigned char>(loweredName[i]))) {
                digitsOnly = false;
                break;
            }
        }
        if (digitsOnly) end = dot;
    }
    std::string key;
    key.reserve(end);
    bool prevUnderscore = true;
    for (size_t i = 0; i < end; ++i) {
        const unsigned char c = static_cast<unsigned char>(loweredName[i]);
        if (std::isalnum(c)) {
            key.push_back(static_cast<char>(std::tolower(c)));
            prevUnderscore = false;
        } else if (!prevUnderscore) {
            key.push_back('_');
            prevUnderscore = true;
        }
    }
    while (!key.empty() && key.back() == '_') key.pop_back();
    return key;
}

// Timber materials (planks, doors, gates, fences, wooden roofs) use a far denser
// UV tile than masonry, so the global 0.048 UV POM depth shears their board
// edges into waves. They carry a reduced per-material multiplier in pad1 bits
// 16..31 (1/4096 units, 0 = 1.0x); resolve.frag.glsl scales the POM depth by it.
static uint32_t housePomDepthBits(const std::string& key) {
    static const char* const kTimberKeys[] = {
        "tile_wood", "tile_planks", "tile_roof_wood", "wooden_planks", "weathered_wood",
        "props_wooden", "woodenfence", "door", "gate_wood", "roof_circle", "roof_square",
    };
    for (const char* k : kTimberKeys) {
        if (key == k) return 614u; // 0.15x of the global masonry depth
    }
    return 0u;
}

class SceneLoader {
public:
    SceneLoader(VkDevice device, Bindless& bindless, const DefaultTextures& defaults, SceneData& scene,
                const GltfPropLoadOptions& options = GltfPropLoadOptions{0u, false, true})
        : device_(device), bindless_(bindless), defaults_(defaults), scene_(scene),
          maxTexSize_(options.maxTextureSize), flipNormalY_(options.flipNormalY),
          verbose_(options.logVerbose), sharedSampler_(options.sharedDefaultSampler),
          captureRig_(options.captureRig), groundOrigin_(options.groundOrigin),
          heightMapDir_(options.heightMapDir) {}

    bool load(const std::string& path, std::string& error);

    uint32_t uploadedTextures() const { return preloadCount_; }
    uint64_t textureVramBytes() const { return preloadVram_; }
    double decodeMs() const { return preloadDecodeMs_; }
    double uploadMs() const { return preloadUploadMs_; }
    std::shared_ptr<RiggedModel> takeRig() { return std::move(rig_); }
    std::vector<std::string> takeMaterialNames() { return std::move(materialNames_); }

private:
    uint32_t uploadImage(const fastgltf::Asset& asset, std::size_t imageIndex, bool srgb,
                         VkSampler sampler, bool isNormal, bool flipNormalY, uint32_t maxSize);
    VkSampler samplerFor(const fastgltf::Asset& asset, const fastgltf::Texture& texture);
    uint32_t defaultMaterial();
    uint32_t textureSlot(const fastgltf::Asset& asset, std::size_t textureIndex, bool srgb,
                         bool isNormal = false);
    uint32_t materialSlot(const fastgltf::Asset& asset, std::size_t materialIndex);
    uint32_t houseHeightSlot(const std::string& loweredName);
    void appendMesh(const fastgltf::Asset& asset, std::size_t meshIndex, const glm::mat4& world,
                    bool skinned = false, std::size_t skinIndex = 0);
    void preloadTextures(const fastgltf::Asset& asset);
    void captureRigData(const fastgltf::Asset& asset);

    VkDevice device_ = VK_NULL_HANDLE;
    Bindless& bindless_;
    const DefaultTextures& defaults_;
    SceneData& scene_;
    uint32_t maxTexSize_ = 0;
    bool flipNormalY_ = false;
    bool verbose_ = true;
    VkSampler sharedSampler_ = VK_NULL_HANDLE;

    std::map<std::size_t, VkSampler> samplers_;
    std::map<std::pair<std::size_t, int>, uint32_t> textureSlots_;
    std::map<uint32_t, uint32_t> textureWidths_; // slot -> uploaded width in texels (E22)
    std::map<uint32_t, glm::vec3> textureMeanOpaqueSrgb_; // slot -> opaque mean sRGB
    std::map<std::size_t, uint32_t> materialSlots_;
    VkSampler defaultSampler_ = VK_NULL_HANDLE;
    uint32_t defaultMaterialIndex_ = UINT32_MAX;
    uint32_t preloadCount_ = 0;
    uint64_t preloadVram_ = 0;
    double preloadDecodeMs_ = 0.0;
    double preloadUploadMs_ = 0.0;
    bool captureRig_ = false;
    bool groundOrigin_ = false;
    std::string heightMapDir_;
    std::shared_ptr<RiggedModel> rig_;
    std::vector<std::string> materialNames_; // parallel to scene_.materials
};

uint32_t SceneLoader::uploadImage(const fastgltf::Asset& asset, std::size_t imageIndex,
                                  bool srgb, VkSampler sampler, bool isNormal,
                                  bool flipNormalY, uint32_t maxSize) {
    const fastgltf::Image& image = asset.images[imageIndex];
    const std::span<const std::byte> bytes = imageBytes(asset, image);
    if (bytes.empty()) {
        std::fprintf(stderr, "[scene] image %zu '%s': unsupported source, using default\n",
                     imageIndex, image.name.c_str());
        return srgb ? defaults_.whiteSrgb : defaults_.whiteLinear;
    }

    int width = 0;
    int height = 0;
    int channels = 0;
    stbi_uc* pixels = stbi_load_from_memory(
        reinterpret_cast<const stbi_uc*>(bytes.data()),
        static_cast<int>(bytes.size()), &width, &height, &channels, 4);
    if (!pixels) {
        std::fprintf(stderr, "[scene] image %zu '%s': decode failed (%s), using default\n",
                     imageIndex, image.name.c_str(), stbi_failure_reason());
        return srgb ? defaults_.whiteSrgb : defaults_.whiteLinear;
    }

    uint32_t dstW = static_cast<uint32_t>(width);
    uint32_t dstH = static_cast<uint32_t>(height);
    std::vector<uint8_t> filtered;
    const uint8_t* uploadPixels = pixels;
    if (maxSize > 0 && (dstW > maxSize || dstH > maxSize)) {
        const uint32_t longest = std::max(dstW, dstH);
        dstW = std::max(1u, static_cast<uint32_t>((static_cast<uint64_t>(dstW) * maxSize) / longest));
        dstH = std::max(1u, static_cast<uint32_t>((static_cast<uint64_t>(dstH) * maxSize) / longest));
        filtered = boxDownsampleRgba(pixels, static_cast<uint32_t>(width),
            static_cast<uint32_t>(height), dstW, dstH, srgb, isNormal);
        uploadPixels = filtered.data();
    }
    if (isNormal && flipNormalY) {
        if (filtered.empty()) {
            filtered.assign(uploadPixels, uploadPixels + static_cast<size_t>(dstW) * dstH * 4u);
            uploadPixels = filtered.data();
        }
        const size_t count = static_cast<size_t>(dstW) * dstH;
        for (size_t i = 0; i < count; ++i) {
            filtered[i * 4u + 1] = static_cast<uint8_t>(255u - filtered[i * 4u + 1]);
        }
    }

    const uint32_t slot = bindless_.addTexture(
        uploadPixels, dstW, dstH, srgb, sampler);
    stbi_image_free(pixels);
    if (slot == UINT32_MAX) {
        return srgb ? defaults_.whiteSrgb : defaults_.whiteLinear;
    }
    if (verbose_) {
        std::printf("[scene] uploaded image %zu '%s' (%dx%d -> %ux%u, %s) -> slot %u\n",
                    imageIndex, image.name.c_str(), width, height, dstW, dstH,
                    srgb ? "sRGB" : "linear", slot);
    }
    textureWidths_[slot] = dstW;
    if (srgb) {
        textureMeanOpaqueSrgb_[slot] = meanOpaqueSrgb(uploadPixels, dstW, dstH);
    }
    return slot;
}

void SceneLoader::preloadTextures(const fastgltf::Asset& asset) {
    struct PendingTex {
        std::size_t textureIndex = 0;
        std::size_t imageIndex = 0;
        bool srgb = false;
        bool isNormal = false;
        VkSampler sampler = VK_NULL_HANDLE;
        std::vector<uint8_t> rgba;
        uint32_t width = 0;
        uint32_t height = 0;
        uint32_t srcW = 0;
        uint32_t srcH = 0;
        bool downsampled = false;
        uint64_t vramBytes = 0;
        double decodeMs = 0.0;
        double filterMs = 0.0;
        bool ok = false;
        bool dataMap = false; // metallicRoughness / occlusion: linear data, capped + BC4 when grayscale
        int srcChannels = 0;
        uint32_t bcKind = 0;  // 0 BC7 colour, 1 BC5 normal, 2 BC4 single-channel data
        // (textureIndex, usageKey) pairs that resolve to this uploaded image.
        std::vector<std::pair<std::size_t, int>> slotWrites;
    };
    std::vector<PendingTex> pending;
    auto request = [&](std::optional<std::size_t> textureIndexOpt, bool srgb, bool isNormal,
                       bool dataMap) {
        if (!textureIndexOpt.has_value()) return;
        const std::size_t ti = *textureIndexOpt;
        if (ti >= asset.textures.size()) return;
        const int key = (srgb ? 1 : 0) | (isNormal ? 2 : 0);
        if (textureSlots_.find({ti, key}) != textureSlots_.end()) return;
        const fastgltf::Texture& texture = asset.textures[ti];
        if (!texture.imageIndex.has_value() || *texture.imageIndex >= asset.images.size()) return;
        const std::size_t ii = *texture.imageIndex;
        const VkSampler sampler = samplerFor(asset, texture);
        for (PendingTex& p : pending) {
            if (p.imageIndex == ii && p.srgb == srgb && p.isNormal == isNormal &&
                p.dataMap == dataMap && p.sampler == sampler) {
                p.slotWrites.emplace_back(ti, key);
                return;
            }
        }
        for (const PendingTex& p : pending) {
            if (p.textureIndex == ti) return; // first usage defines colour space
        }
        PendingTex p;
        p.textureIndex = ti;
        p.imageIndex = ii;
        p.srgb = srgb;
        p.isNormal = isNormal;
        p.dataMap = dataMap;
        p.sampler = sampler;
        p.slotWrites.emplace_back(ti, key);
        pending.push_back(std::move(p));
    };
    for (const fastgltf::Material& m : asset.materials) {
        if (m.pbrData.baseColorTexture.has_value())
            request(m.pbrData.baseColorTexture->textureIndex, true, false, false);
        if (m.pbrData.metallicRoughnessTexture.has_value())
            request(m.pbrData.metallicRoughnessTexture->textureIndex, false, false, true);
        if (m.normalTexture.has_value())
            request(m.normalTexture->textureIndex, false, true, false);
        if (m.occlusionTexture.has_value())
            request(m.occlusionTexture->textureIndex, false, false, true);
        if (m.emissiveTexture.has_value())
            request(m.emissiveTexture->textureIndex, true, false, false);
    }
    if (pending.empty()) return;

    using Clock = std::chrono::steady_clock;
    const auto t0 = Clock::now();
    std::vector<std::thread> workers;
    const unsigned hw = std::max(1u, std::thread::hardware_concurrency());
    const size_t workerCount = std::min<size_t>(pending.size(), std::min<unsigned>(hw, 4u));
    std::atomic<size_t> nextIndex{0};
    for (size_t w = 0; w < workerCount; ++w) {
        workers.emplace_back([&]() {
            for (;;) {
                const size_t i = nextIndex.fetch_add(1);
                if (i >= pending.size()) break;
                PendingTex& p = pending[i];
                const fastgltf::Image& image = asset.images[p.imageIndex];
                const std::span<const std::byte> bytes = imageBytes(asset, image);
                if (bytes.empty()) continue;
                const auto d0 = Clock::now();
                int width = 0, height = 0, channels = 0;
                stbi_uc* pixels = stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(bytes.data()),
                    static_cast<int>(bytes.size()), &width, &height, &channels, 4);
                const auto d1 = Clock::now();
                p.decodeMs = std::chrono::duration<double, std::milli>(d1 - d0).count();
                if (!pixels || width <= 0 || height <= 0) {
                    if (pixels) stbi_image_free(pixels);
                    continue;
                }
                p.srcW = static_cast<uint32_t>(width);
                p.srcH = static_cast<uint32_t>(height);
                p.srcChannels = channels;
                uint32_t cap = maxTexSize_;
                if (p.dataMap && cap > 0u) cap = std::min<uint32_t>(cap, 2048u);
                uint32_t dstW = p.srcW;
                uint32_t dstH = p.srcH;
                if (cap > 0 && (dstW > cap || dstH > cap)) {
                    const uint32_t longest = std::max(dstW, dstH);
                    dstW = std::max(1u, static_cast<uint32_t>((static_cast<uint64_t>(dstW) * cap) / longest));
                    dstH = std::max(1u, static_cast<uint32_t>((static_cast<uint64_t>(dstH) * cap) / longest));
                    p.rgba = boxDownsampleRgba(pixels, p.srcW, p.srcH, dstW, dstH, p.srgb, p.isNormal);
                    p.downsampled = true;
                } else {
                    p.rgba.assign(pixels, pixels + static_cast<size_t>(dstW) * dstH * 4u);
                }
                stbi_image_free(pixels);
                if (p.isNormal && flipNormalY_) {
                    const size_t count = static_cast<size_t>(dstW) * dstH;
                    for (size_t k = 0; k < count; ++k) {
                        p.rgba[k * 4u + 1] = static_cast<uint8_t>(255u - p.rgba[k * 4u + 1]);
                    }
                }
                p.width = dstW;
                p.height = dstH;
                if (p.isNormal) p.bcKind = 1u;
                else if (p.dataMap && p.srcChannels == 1) p.bcKind = 2u;
                else p.bcKind = 0u;
                p.vramBytes = mipChainBytes(dstW, dstH);
                p.filterMs = std::chrono::duration<double, std::milli>(Clock::now() - d1).count();
                p.ok = true;
            }
        });
    }
    for (std::thread& t : workers) t.join();
    preloadDecodeMs_ = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();

    std::vector<Bindless::BindlessTextureUpload> uploads;
    std::vector<size_t> uploadIndex;
    for (size_t i = 0; i < pending.size(); ++i) {
        if (!pending[i].ok) continue;
        Bindless::BindlessTextureUpload up;
        up.rgba = pending[i].rgba.data();
        up.width = pending[i].width;
        up.height = pending[i].height;
        up.srgb = pending[i].srgb;
        up.sampler = pending[i].sampler;
        // BC5 for tangent-space normals, BC4 for grayscale data maps (roughness/
        // AO/metallic), BC7 (sRGB/linear) for albedo and packed colour data.
        up.kind = pending[i].bcKind;
        uploads.push_back(up);
        uploadIndex.push_back(i);
    }
    const auto u0 = Clock::now();
    const std::vector<uint32_t> slots = bindless_.addTexturesBatch(uploads);
    preloadUploadMs_ = std::chrono::duration<double, std::milli>(Clock::now() - u0).count();
    for (size_t u = 0; u < uploadIndex.size(); ++u) {
        PendingTex& p = pending[uploadIndex[u]];
        const uint32_t slot = (u < slots.size()) ? slots[u] : UINT32_MAX;
        if (slot == UINT32_MAX) {
            std::fprintf(stderr, "[scene] texture preload failed for texture %zu\n", p.textureIndex);
            continue;
        }
        const int key = (p.srgb ? 1 : 0) | (p.isNormal ? 2 : 0);
        for (const auto& sw : p.slotWrites) {
            textureSlots_[sw] = slot;
        }
        textureWidths_[slot] = p.width;
        if (p.srgb) {
            textureMeanOpaqueSrgb_[slot] = meanOpaqueSrgb(p.rgba.data(), p.width, p.height);
        }
        (void)key;
        ++preloadCount_;
        preloadVram_ += p.vramBytes;
        if (verbose_) {
            const fastgltf::Image& image = asset.images[p.imageIndex];
            std::printf("[scene] tex '%s' disk=%ux%u upload=%ux%u format=%s mips=%u%s%s vram=%.2f MiB decode=%.1f ms filter=%.1f ms\n",
                image.name.c_str(), p.srcW, p.srcH, p.width, p.height,
                p.srgb ? "VK_FORMAT_R8G8B8A8_SRGB" : "VK_FORMAT_R8G8B8A8_UNORM",
                static_cast<unsigned>(std::floor(std::log2(static_cast<double>(std::max(p.width, p.height))))) + 1u,
                p.isNormal ? (flipNormalY_ ? " normal(G-flipped)" : " normal") : "",
                p.downsampled ? " downsampled" : "",
                static_cast<double>(p.vramBytes) / (1024.0 * 1024.0), p.decodeMs, p.filterMs);
        }
    }
}

VkSampler SceneLoader::samplerFor(const fastgltf::Asset& asset, const fastgltf::Texture& texture) {
    if (sharedSampler_ != VK_NULL_HANDLE) {
        return sharedSampler_;
    }
    if (!texture.samplerIndex.has_value() || *texture.samplerIndex >= asset.samplers.size()) {
        return defaultSampler_;
    }
    const std::size_t samplerIndex = *texture.samplerIndex;
    if (auto it = samplers_.find(samplerIndex); it != samplers_.end()) {
        return it->second;
    }
    const VkSampler sampler = createSampler(device_, asset.samplers[samplerIndex], defaults_.maxAnisotropy);
    if (sampler == VK_NULL_HANDLE) {
        return defaultSampler_;
    }
    samplers_[samplerIndex] = sampler;
    scene_.samplers.push_back(sampler);
    return sampler;
}

uint32_t SceneLoader::defaultMaterial() {
    if (defaultMaterialIndex_ != UINT32_MAX) {
        return defaultMaterialIndex_;
    }
    GpuMaterial fallback{};
    fallback.baseColorTexture = defaults_.whiteSrgb;
    fallback.metallicRoughnessTexture = defaults_.whiteLinear;
    fallback.normalTexture = defaults_.flatNormal;
    fallback.occlusionTexture = defaults_.whiteLinear;
    fallback.emissiveTexture = defaults_.whiteSrgb;
    defaultMaterialIndex_ = static_cast<uint32_t>(scene_.materials.size());
    scene_.materials.push_back(fallback);
    materialNames_.emplace_back("default");
    return defaultMaterialIndex_;
}

uint32_t SceneLoader::textureSlot(const fastgltf::Asset& asset, std::size_t textureIndex, bool srgb,
                                 bool isNormal) {
    const int key = (srgb ? 1 : 0) | (isNormal ? 2 : 0);
    if (auto it = textureSlots_.find({textureIndex, key}); it != textureSlots_.end()) {
        return it->second;
    }
    const fastgltf::Texture& texture = asset.textures[textureIndex];
    if (!texture.imageIndex.has_value()) {
        return srgb ? defaults_.whiteSrgb : defaults_.whiteLinear;
    }
    const uint32_t slot = uploadImage(asset, *texture.imageIndex, srgb,
        samplerFor(asset, texture), isNormal, flipNormalY_, maxTexSize_);
    textureSlots_[{textureIndex, key}] = slot;
    return slot;
}

uint32_t SceneLoader::houseHeightSlot(const std::string& loweredName) {
    if (heightMapDir_.empty()) return UINT32_MAX;
    const std::string key = houseHeightKey(loweredName);
    if (key.empty()) return UINT32_MAX;
    // Height maps are shared across every model that uses the same material
    // name, so cache the bindless slot for the whole process lifetime.
    static std::map<std::string, uint32_t> slotCache;
    const std::string path = heightMapDir_ + "/" + key + "_height.png";
    const std::string cacheKey = path;
    if (auto it = slotCache.find(cacheKey); it != slotCache.end()) {
        return it->second;
    }
    uint32_t slot = UINT32_MAX;
    std::error_code ec;
    if (std::filesystem::exists(path, ec)) {
        TextureFileLoadOptions hOpts;
        hOpts.srgb = false;
        hOpts.isNormal = false;
        hOpts.dataBc4 = true;
        hOpts.maxSize = maxTexSize_ > 0u ? std::min<uint32_t>(maxTexSize_, 2048u) : 1024u;
        TextureFileLoadInfo hInfo;
        std::string hErr;
        const VkSampler sampler = (sharedSampler_ != VK_NULL_HANDLE) ? sharedSampler_ : defaultSampler_;
        slot = loadTextureFile(path, bindless_, sampler, hOpts, hInfo, hErr);
        if (verbose_ && slot != UINT32_MAX) {
            std::printf("[scene] height map bound for material '%s': %s %ux%u slot=%u pom=1\n",
                loweredName.c_str(), path.c_str(), hInfo.width, hInfo.height, slot);
        }
    }
    slotCache[cacheKey] = slot;
    return slot;
}

uint32_t SceneLoader::materialSlot(const fastgltf::Asset& asset, std::size_t materialIndex) {
    if (auto it = materialSlots_.find(materialIndex); it != materialSlots_.end()) {
        return it->second;
    }

    GpuMaterial gpu{};
    gpu.heightTexture = 0xFFFFFFFFu; // no height source unless one is bound below
    const fastgltf::Material& material = asset.materials[materialIndex];

    const auto& pbr = material.pbrData;
    gpu.baseColorFactor = glm::vec4(pbr.baseColorFactor.x(), pbr.baseColorFactor.y(),
                                    pbr.baseColorFactor.z(), pbr.baseColorFactor.w());
    gpu.metallicFactor = pbr.metallicFactor;
    gpu.roughnessFactor = pbr.roughnessFactor;
    // Character PBR audit: MakeHuman exports every material as metallic=0,
    // roughness=0.7 with no metallic-roughness map, which reads as flat plastic.
    // Classify by material name: helmet/armour/sword become metallic, tunic/
    // pants/boots become matte cloth/leather, skin/hair/eyes get tuned roughness.
    std::string lname(material.name.c_str());
    for (char& c : lname) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    auto has = [&](const char* token) { return lname.find(token) != std::string::npos; };
    bool flatBrownLog = false;
    // Natural stone and moss packs must stay matte: some Poly Haven / UE exports
    // carry very low roughness values (or metallic flags) that read as polished
    // gold metal on boulders in strong sun. Force dielectric, raise roughness.
    if (has("rock") || has("moss")) {
        gpu.metallicFactor = 0.0f;
        gpu.roughnessFactor = std::max(gpu.roughnessFactor, 1.35f);
        gpu.pad2 |= 1u; // no albedo-derived POM speckle on rough stone
    }
    // Poly Haven sand-rock sheet ('sand_rocks_small_01'): pale cream sandstone that
    // reads as pasted biscuit slabs on the river banks under the warm low sun; tint it
    // to damp grey river stone so it sits in the soil with the other wet rocks.
    if (has("sand_rocks")) {
        gpu.baseColorFactor = glm::vec4(gpu.baseColorFactor.r * 0.44f,
            gpu.baseColorFactor.g * 0.46f, gpu.baseColorFactor.b * 0.50f,
            gpu.baseColorFactor.a);
    }
    // Flagstone paving packs (zzzz_floor_flagstone, material 'floor_stone_pathway') ship
    // albedo + normal + roughness only. The compiled-in derived POM heightfield treats
    // dark moss stains as pits and lifts every slab into a raised pillow / faceted
    // pyramid with dark rims at grazing angles, so keep paving tiles off derived POM;
    // the normal map still shades the relief (real height maps are bound by name in
    // main.cpp for the cobblestone road set).
    if (has("stone_pathway") || has("flagstone")) {
        gpu.pad2 |= 1u;
    }
    // Castle keep masonry ('Castle Wall' / 'Castle Wall No Rocks' on the gatehouse, curtain
    // walls and towers): the derived POM heightfield (albedo luminance + normal bump) turns
    // the small stone-wall texture into chunky raised blobs that smear into jagged chevrons
    // at grazing angles along the walls. Keep derived POM off here; main.cpp binds the real
    // normal-derived height maps (assets_src/textures/castle_wall) by material name and clears
    // this bit so the masonry gets parallax from that authored relief instead.
    if (has("castle wall") || has("castle_wall") || has("stone wall small")) {
        gpu.pad2 |= 1u;
    }
    // Unreal-exported logs read as golden glossy metal (olive-yellow albedo and
    // moderately low roughness): use a matte grey-brown deadwood colour with the
    // normal map kept for bark relief. Bark materials stay textured but matte.
    if (has("log") && !has("bark")) {
        gpu.metallicFactor = 0.0f;
        gpu.roughnessFactor = std::max(gpu.roughnessFactor, 2.0f);
        flatBrownLog = true;
        gpu.baseColorFactor = glm::vec4(0.075f, 0.058f, 0.040f, 1.0f);
        gpu.pad2 |= 1u;
    } else if (has("bark")) {
        gpu.metallicFactor = 0.0f;
        gpu.roughnessFactor = std::max(gpu.roughnessFactor, 1.6f);
        gpu.pad2 |= 1u;
    }
    // Horse pack: the atlas's MR texture leaves metallic in B and a wrapped
    // red channel; force a matte coat and lift the near-black albedo so the
    // face/neck read under AgX instead of collapsing to a silhouette.
    if (has("horse") || has("hairs")) {
        gpu.metallicFactor = 0.0f;
        gpu.roughnessFactor = 1.05f;
        // Fur/coat and hair cards have no height map: an albedo-derived POM
        // heightfield speckles the dark coat with a regular light-dot grid.
        gpu.pad2 |= 1u;
        // The lifted atlas already sits at a charcoal floor; a mild factor keeps
        // the coat dark while the face/neck hold shape under AgX.
        gpu.baseColorFactor = glm::vec4(gpu.baseColorFactor.r * 1.25f,
            gpu.baseColorFactor.g * 1.20f, gpu.baseColorFactor.b * 1.15f,
            gpu.baseColorFactor.a);
    }
    // Fabric flag: resolve.frag.glsl applies the grazing cloth sheen only to these
    // materials (previously the sheen was added to every surface at a fixed 0.2).
    if (has("tunic") || has("pants") || has("cloth") || has("cape") || has("robe") ||
        has("dress") || has("hose") || has("hat") || has("banner") || has("flag")) {
        gpu.pad1 |= 16u;
    }
    if (!pbr.metallicRoughnessTexture.has_value() && !lname.empty()) {
        bool characterMat = false;
        if (has("helmet") || has("casco") || has("armor") || has("armour") || has("mail") ||
            has("plate") || has("sword") || has("steel") || has("iron") || has("buckle") ||
            has("gauntlet") || has("shield") || has("cuirass") || has("hammer")) {
            gpu.metallicFactor = 0.88f;
            gpu.roughnessFactor = 0.36f;
            characterMat = true;
        } else if (has("tunic") || has("pants") || has("cloth") || has("cape") ||
                   has("robe") || has("dress") || has("hose") || has("hat")) {
            gpu.metallicFactor = 0.0f;
            gpu.roughnessFactor = 0.92f;
            characterMat = true;
        } else if (has("boot") || has("shoe") || has("leather") || has("belt")) {
            gpu.metallicFactor = 0.0f;
            gpu.roughnessFactor = 0.70f;
            characterMat = true;
        } else if (has("body") || has("skin") || has("face")) {
            gpu.metallicFactor = 0.0f;
            gpu.roughnessFactor = 0.55f;
            characterMat = true;
        } else if (has("eyebrow") || has("eyelash") || has("hair") || has("beard") ||
                   has("moustache") || has("braid")) {
            gpu.metallicFactor = 0.0f;
            gpu.roughnessFactor = 0.72f;
            characterMat = true;
        } else if (has("eye") || has("teeth") || has("tongue")) {
            gpu.metallicFactor = 0.0f;
            gpu.roughnessFactor = has("eye") ? 0.16f : 0.38f;
            characterMat = true;
        }
        if (characterMat) {
            gpu.pad1 |= 4u; // contact AO flag consumed by resolve.frag.glsl
            gpu.pad2 |= 1u; // no albedo-derived POM on character skin, cloth and hair
        }
    }
    // Rigged actors (skinned characters, modular character parts and animals)
    // never get albedo-derived parallax: the derived heightfield treats dark
    // paint/tattoos/beard as deep pits, smearing texels across the atlas (dark
    // halos, ghost silhouettes, washed skin) and its 2x-coarse gradient blurs
    // the skin. Their materials also carry arbitrary names (lambert4, lambert5,
    // clo_2_new, eyes...) and often ship a packed ORM map, so the name-based
    // block above never marked them. Mark every material of a rigged model
    // directly: no POM, plus the character contact AO near the ground.
    if (captureRig_) {
        gpu.pad1 |= 4u;
        gpu.pad2 |= 1u;
    }
    const float emissiveStrength = material.emissiveStrength;
    gpu.emissiveFactor = glm::vec4(material.emissiveFactor.x() * emissiveStrength,
                                   material.emissiveFactor.y() * emissiveStrength,
                                   material.emissiveFactor.z() * emissiveStrength, 1.0f);
    const bool alphaMask = material.alphaMode == fastgltf::AlphaMode::Mask;
    const uint32_t encodedCutoff = static_cast<uint32_t>(
        std::clamp(material.alphaCutoff, 0.0f, 1.0f) * 100000.0f);
    gpu.reserved = (alphaMask ? 1u : 0u) | (encodedCutoff << 1u);

    gpu.baseColorTexture = flatBrownLog ? defaults_.whiteSrgb :
        (pbr.baseColorTexture.has_value()
            ? textureSlot(asset, pbr.baseColorTexture->textureIndex, true)
            : defaults_.whiteSrgb);
    {
        auto widthIt = textureWidths_.find(gpu.baseColorTexture);
        gpu.pad4 = widthIt != textureWidths_.end() ? widthIt->second : 0u;
    }
    gpu.metallicRoughnessTexture = pbr.metallicRoughnessTexture.has_value()
        ? textureSlot(asset, pbr.metallicRoughnessTexture->textureIndex, false)
        : defaults_.whiteLinear;
    gpu.normalTexture = material.normalTexture.has_value()
        ? textureSlot(asset, material.normalTexture->textureIndex, false, true)
        : defaults_.flatNormal;
    gpu.occlusionTexture = material.occlusionTexture.has_value()
        ? textureSlot(asset, material.occlusionTexture->textureIndex, false)
        : defaults_.whiteLinear;
    gpu.emissiveTexture = material.emissiveTexture.has_value()
        ? textureSlot(asset, material.emissiveTexture->textureIndex, true)
        : defaults_.whiteSrgb;

    // Alpha-cutout foliage cards (ferns, grass, clover, nettle, hemlock needles,
    // tree leaves, twig cards): every MASK material in the plant packs is a
    // double-sided leaf card. Their albedo atlases are painted for flat overcast
    // engine lighting and sit far too dark under this scene's low warm sun, so in
    // shade they collapse into black silhouettes. Force matte dielectrics, keep
    // derived POM off (cards have no height map and dark needle albedo would
    // speckle), flag the translucency/sky-fill path in resolve.frag.glsl, and lift
    // the albedo factor adaptively so the mean leaf luminance lands in a natural
    // range regardless of which species atlas is bound.
    const bool foliageCard = alphaMask && !has("hair") && !has("horse") && !captureRig_;
    if (foliageCard) {
        gpu.metallicFactor = 0.0f;
        gpu.roughnessFactor = std::max(gpu.roughnessFactor, 1.0f);
        gpu.pad2 |= 1u;
        gpu.pad1 |= 8u;
        glm::vec3 meanSrgb(gpu.baseColorFactor.r, gpu.baseColorFactor.g,
            gpu.baseColorFactor.b);
        if (auto meanIt = textureMeanOpaqueSrgb_.find(gpu.baseColorTexture);
            meanIt != textureMeanOpaqueSrgb_.end()) {
            meanSrgb *= meanIt->second;
        }
        const float lum = 0.2126f * srgbToLinear(meanSrgb.r) +
            0.7152f * srgbToLinear(meanSrgb.g) + 0.0722f * srgbToLinear(meanSrgb.b);
        const float targetLum = 0.06f;
        const float lift = lum > 1e-4f ? std::clamp(targetLum / lum, 1.0f, 2.5f) : 1.0f;
        gpu.baseColorFactor = glm::vec4(gpu.baseColorFactor.r * lift,
            gpu.baseColorFactor.g * lift, gpu.baseColorFactor.b * lift,
            gpu.baseColorFactor.a);
        if (verbose_) {
            std::printf("[scene] foliage card '%s': meanLum=%.4f lift=%.2fx\n",
                material.name.c_str(), lum, lift);
        }
    }
    // Bark atlases are authored for flat overcast light like the leaves, but only the leaves
    // were lifted, which left near-black trunks under bright crowns. Real bark reflects
    // roughly 10-20 % of the light.
    if (!foliageCard && !captureRig_ && !flatBrownLog && (has("bark") || has("trunk"))) {
        glm::vec3 meanSrgb(1.0f);
        if (auto meanIt = textureMeanOpaqueSrgb_.find(gpu.baseColorTexture);
            meanIt != textureMeanOpaqueSrgb_.end()) {
            meanSrgb = meanIt->second;
        }
        const float lum = 0.2126f * srgbToLinear(meanSrgb.r) * gpu.baseColorFactor.r +
            0.7152f * srgbToLinear(meanSrgb.g) * gpu.baseColorFactor.g +
            0.0722f * srgbToLinear(meanSrgb.b) * gpu.baseColorFactor.b;
        const float lift = lum > 1e-4f ? std::clamp(0.10f / lum, 1.0f, 2.5f) : 1.0f;
        gpu.baseColorFactor = glm::vec4(glm::vec3(gpu.baseColorFactor) * lift,
            gpu.baseColorFactor.a);
        if (verbose_) {
            std::printf("[scene] bark '%s': meanLum=%.4f lift=%.2fx\n",
                material.name.c_str(), lum, lift);
        }
    }
    // Eyeballs: a pure white sclera without lid occlusion glows. Real sclera is ~0.6-0.7.
    if (captureRig_ && has("eye") && !has("brow") && !has("lash") && !has("lid")) {
        gpu.baseColorFactor = glm::vec4(glm::vec3(gpu.baseColorFactor) * 0.68f,
            gpu.baseColorFactor.a);
    }
    // Shared authored-relief parallax: bind the generated height map for house,
    // castle and prop materials (single-channel BC4). Materials with no height
    // source stay off POM instead of ray-marching against the default white
    // texture, which cost a full march + self-shadow loop for no visual effect.
    if ((gpu.pad2 & 1u) == 0u) {
        const uint32_t heightSlot = houseHeightSlot(lname);
        if (heightSlot != UINT32_MAX) {
            gpu.heightTexture = heightSlot;
            const uint32_t depthBits = housePomDepthBits(houseHeightKey(lname));
            if (depthBits != 0u) {
                gpu.pad1 |= (depthBits << 16);
                if (verbose_) {
                    std::printf("[scene] pom depth '%s': %.2fx global\n",
                        houseHeightKey(lname).c_str(), static_cast<float>(depthBits) / 4096.0f);
                }
            }
        } else {
            gpu.pad2 |= 1u;
        }
    }

    const uint32_t index = static_cast<uint32_t>(scene_.materials.size());
    scene_.materials.push_back(gpu);
    materialNames_.emplace_back(material.name.c_str());
    materialSlots_[materialIndex] = index;
    if (verbose_) {
        std::printf("[scene] material %zu '%s': baseColor=%u mr=%u normal=%u occlusion=%u emissive=%u pom=%d contactAo=%d\n",
                    materialIndex, material.name.c_str(), gpu.baseColorTexture,
                    gpu.metallicRoughnessTexture, gpu.normalTexture, gpu.occlusionTexture,
                    gpu.emissiveTexture, (gpu.pad2 & 1u) != 0u ? 0 : 1,
                    (gpu.pad1 & 4u) != 0u ? 1 : 0);
    }
    return index;
}

void SceneLoader::captureRigData(const fastgltf::Asset& asset) {
    if (asset.skins.empty()) return;
    const fastgltf::Skin& skin = asset.skins[0];
    if (skin.joints.empty()) return;
    auto rig = std::make_shared<RiggedModel>();
    rig->hasRig = true;
    const size_t nj = skin.joints.size();
    std::unordered_map<std::size_t, int> jointOfNode;
    for (size_t j = 0; j < nj; ++j) {
        jointOfNode[skin.joints[j]] = static_cast<int>(j);
    }
    // Parent map for every node (from the children lists).
    std::vector<int> nodeParent(asset.nodes.size(), -1);
    for (size_t ni = 0; ni < asset.nodes.size(); ++ni) {
        for (std::size_t child : asset.nodes[ni].children) {
            if (child < nodeParent.size()) nodeParent[child] = static_cast<int>(ni);
        }
    }
    rig->jointNames.resize(nj);
    rig->parent.assign(nj, -1);
    rig->restLocal.assign(nj, glm::mat4(1.0f));
    rig->inverseBind.assign(nj, glm::mat4(1.0f));
    std::vector<glm::mat4> restGlobal(nj, glm::mat4(1.0f));
    for (size_t j = 0; j < nj; ++j) {
        const std::size_t nodeIndex = skin.joints[j];
        const fastgltf::Node& node = asset.nodes[nodeIndex];
        rig->jointNames[j] = node.name.empty() ? ("joint_" + std::to_string(j)) : std::string(node.name);
        rig->restLocal[j] = localTransform(node);
        int p = nodeParent[nodeIndex];
        while (p >= 0) {
            auto it = jointOfNode.find(static_cast<std::size_t>(p));
            if (it != jointOfNode.end()) {
                rig->parent[j] = it->second;
                break;
            }
            p = nodeParent[static_cast<std::size_t>(p)];
        }
        if (rig->parent[j] < 0) {
            restGlobal[j] = rig->restLocal[j];
        }
    }
    // Resolve global rest transforms (parents might appear after children).
    std::function<glm::mat4(int, int)> globalOf = [&](int j, int depth) -> glm::mat4 {
        if (j < 0 || j >= static_cast<int>(nj)) return glm::mat4(1.0f);
        const int p = rig->parent[static_cast<size_t>(j)];
        if (p < 0) return rig->restLocal[static_cast<size_t>(j)];
        if (depth > 128) return rig->restLocal[static_cast<size_t>(j)];
        return globalOf(p, depth + 1) * rig->restLocal[static_cast<size_t>(j)];
    };
    for (size_t j = 0; j < nj; ++j) restGlobal[j] = globalOf(static_cast<int>(j), 0);
    if (skin.inverseBindMatrices.has_value()) {
        const std::size_t accIndex = *skin.inverseBindMatrices;
        if (accIndex < asset.accessors.size()) {
            const fastgltf::Accessor& acc = asset.accessors[accIndex];
            size_t idx = 0;
            fastgltf::iterateAccessor<fastgltf::math::fmat4x4>(asset, acc,
                [&](fastgltf::math::fmat4x4 m) {
                    if (idx < nj) rig->inverseBind[idx] = toGlmMat4(m);
                    ++idx;
                });
        }
    } else {
        for (size_t j = 0; j < nj; ++j) rig->inverseBind[j] = glm::inverse(restGlobal[j]);
    }
    // Animation clips.
    for (const fastgltf::Animation& anim : asset.animations) {
        RigClip clip;
        clip.name = anim.name;
        for (const fastgltf::AnimationChannel& ch : anim.channels) {
            if (!ch.nodeIndex.has_value()) continue;
            auto jt = jointOfNode.find(*ch.nodeIndex);
            if (jt == jointOfNode.end()) continue;
            if (ch.samplerIndex >= anim.samplers.size()) continue;
            int path = -1;
            if (ch.path == fastgltf::AnimationPath::Translation) path = 0;
            else if (ch.path == fastgltf::AnimationPath::Rotation) path = 1;
            else if (ch.path == fastgltf::AnimationPath::Scale) path = 2;
            if (path < 0) continue;
            const fastgltf::AnimationSampler& sampler = anim.samplers[ch.samplerIndex];
            if (sampler.inputAccessor >= asset.accessors.size() ||
                sampler.outputAccessor >= asset.accessors.size()) continue;
            RigClipChannel outCh;
            outCh.joint = jt->second;
            outCh.path = path;
            outCh.interpolation = sampler.interpolation == fastgltf::AnimationInterpolation::Step ? 1 : 0;
            const fastgltf::Accessor& inAcc = asset.accessors[sampler.inputAccessor];
            const fastgltf::Accessor& outAcc = asset.accessors[sampler.outputAccessor];
            outCh.times.reserve(inAcc.count);
            fastgltf::iterateAccessor<float>(asset, inAcc, [&](float t) { outCh.times.push_back(t); });
            if (outCh.times.empty()) continue;
            clip.duration = std::max(clip.duration, outCh.times.back());
            outCh.values.resize(outCh.times.size(), glm::vec4(0.0f));
            // CUBICSPLINE stores (in-tangent, value, out-tangent) per key. Keep the values;
            // reading the first N entries as keys played tangents as poses.
            const bool cubic = sampler.interpolation == fastgltf::AnimationInterpolation::CubicSpline;
            auto storeKey = [&](size_t raw, const glm::vec4& value) {
                if (cubic && raw % 3u != 1u) return;
                const size_t key = cubic ? raw / 3u : raw;
                if (key < outCh.values.size()) outCh.values[key] = value;
            };
            size_t vi = 0;
            if (path == 1) {
                fastgltf::iterateAccessor<fastgltf::math::fvec4>(asset, outAcc,
                    [&](fastgltf::math::fvec4 q) {
                        storeKey(vi, glm::vec4(q.x(), q.y(), q.z(), q.w()));
                        ++vi;
                    });
            } else {
                fastgltf::iterateAccessor<fastgltf::math::fvec3>(asset, outAcc,
                    [&](fastgltf::math::fvec3 v) {
                        storeKey(vi, glm::vec4(v.x(), v.y(), v.z(), 0.0f));
                        ++vi;
                    });
            }
            if (vi == 0) continue;
            clip.channels.push_back(std::move(outCh));
        }
        if (!clip.channels.empty()) rig->clips.push_back(std::move(clip));
    }
    rig_ = std::move(rig);
}

void SceneLoader::appendMesh(const fastgltf::Asset& asset, std::size_t meshIndex, const glm::mat4& world,
                             bool skinned, std::size_t skinIndex) {
    const fastgltf::Mesh& mesh = asset.meshes[meshIndex];
    if (skinned) {
        // The knight character model ships a crude sword fused to the hand;
        // the game owns weapon bodies (longsword/tools) so drop the baked prop.
        std::string lname(mesh.name.c_str());
        for (char& c : lname) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (lname.find("crude") != std::string::npos || lname.find("sword") != std::string::npos) {
            return;
        }
    }
    for (const fastgltf::Primitive& primitive : mesh.primitives) {
        if (primitive.type != fastgltf::PrimitiveType::Triangles) {
            continue;
        }
        const auto positionIt = primitive.findAttribute("POSITION");
        if (positionIt == primitive.attributes.end() || !primitive.indicesAccessor.has_value()) {
            continue;
        }

        const std::size_t vertexStart = scene_.vertices.size();
        const fastgltf::Accessor& positionAccessor = asset.accessors[positionIt->accessorIndex];
        scene_.vertices.resize(vertexStart + positionAccessor.count);
        Vertex* out = scene_.vertices.data() + vertexStart;
        for (std::size_t i = 0; i < positionAccessor.count; ++i) {
            out[i] = Vertex{{0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f}};
        }

        fastgltf::iterateAccessorWithIndex<fastgltf::math::fvec3>(
            asset, positionAccessor, [&](fastgltf::math::fvec3 pos, std::size_t i) {
                out[i].position[0] = pos.x();
                out[i].position[1] = pos.y();
                out[i].position[2] = pos.z();
            });

        if (const auto normalIt = primitive.findAttribute("NORMAL");
            normalIt != primitive.attributes.end()) {
            fastgltf::iterateAccessorWithIndex<fastgltf::math::fvec3>(
                asset, asset.accessors[normalIt->accessorIndex],
                [&](fastgltf::math::fvec3 n, std::size_t i) {
                    out[i].normal[0] = n.x();
                    out[i].normal[1] = n.y();
                    out[i].normal[2] = n.z();
                });
        }

        if (const auto uvIt = primitive.findAttribute("TEXCOORD_0");
            uvIt != primitive.attributes.end()) {
            fastgltf::iterateAccessorWithIndex<fastgltf::math::fvec2>(
                asset, asset.accessors[uvIt->accessorIndex],
                [&](fastgltf::math::fvec2 uv, std::size_t i) {
                    out[i].uv[0] = uv.x();
                    out[i].uv[1] = uv.y();
                });
        }

        // Rig capture: per-vertex joint indices/weights for CPU skinning.
        if (captureRig_ && rig_ && skinned) {
            const auto jointsIt = primitive.findAttribute("JOINTS_0");
            const auto weightsIt = primitive.findAttribute("WEIGHTS_0");
            if (jointsIt != primitive.attributes.end() && weightsIt != primitive.attributes.end()) {
                if (rig_->influences.size() < vertexStart + positionAccessor.count) {
                    rig_->influences.resize(vertexStart + positionAccessor.count, RigInfluence{});
                }
                const fastgltf::Accessor& ja = asset.accessors[jointsIt->accessorIndex];
                const fastgltf::Accessor& wa = asset.accessors[weightsIt->accessorIndex];
                const size_t jointCount = rig_->jointNames.size();
                auto storeJoints = [&](auto vecTag) {
                    using VecT = decltype(vecTag);
                    fastgltf::iterateAccessorWithIndex<VecT>(asset, ja,
                        [&](VecT jv, std::size_t idx) {
                            if (idx >= positionAccessor.count) return;
                            RigInfluence& inf = rig_->influences[vertexStart + idx];
                            for (int k = 0; k < 4; ++k) {
                                const uint32_t raw = static_cast<uint32_t>(jv[static_cast<size_t>(k)]);
                                inf.joint[k] = static_cast<uint16_t>(jointCount > 0 ? raw % jointCount : 0u);
                            }
                        });
                };
                switch (ja.componentType) {
                    case fastgltf::ComponentType::UnsignedShort:
                        storeJoints(fastgltf::math::u16vec4{});
                        break;
                    case fastgltf::ComponentType::UnsignedByte:
                        storeJoints(fastgltf::math::u8vec4{});
                        break;
                    default:
                        break;
                }
                float wscale = 1.0f;
                if (wa.componentType == fastgltf::ComponentType::UnsignedByte) wscale = 1.0f / 255.0f;
                else if (wa.componentType == fastgltf::ComponentType::UnsignedShort) wscale = 1.0f / 65535.0f;
                auto storeWeights = [&](auto vecTag, float scale) {
                    using VecT = decltype(vecTag);
                    fastgltf::iterateAccessorWithIndex<VecT>(asset, wa,
                        [&](VecT wv, std::size_t idx) {
                            if (idx >= positionAccessor.count) return;
                            RigInfluence& inf = rig_->influences[vertexStart + idx];
                            for (int k = 0; k < 4; ++k) {
                                inf.weight[k] = static_cast<float>(wv[static_cast<size_t>(k)]) * scale;
                            }
                        });
                };
                switch (wa.componentType) {
                    case fastgltf::ComponentType::Float:
                        storeWeights(fastgltf::math::fvec4{}, 1.0f);
                        break;
                    case fastgltf::ComponentType::UnsignedByte:
                        storeWeights(fastgltf::math::u8vec4{}, wscale);
                        break;
                    case fastgltf::ComponentType::UnsignedShort:
                        storeWeights(fastgltf::math::u16vec4{}, wscale);
                        break;
                    default:
                        break;
                }
            }
        }

        // Skinned vertices stay in skeleton/bind space (node transform ignored).
        const glm::mat4 vertexWorld = (captureRig_ && skinned) ? glm::mat4(1.0f) : world;
        const glm::mat3 normalMatrix = glm::transpose(glm::inverse(glm::mat3(vertexWorld)));
        for (std::size_t i = 0; i < positionAccessor.count; ++i) {
            const glm::vec4 transformed = vertexWorld * glm::vec4(out[i].position[0],
                out[i].position[1], out[i].position[2], 1.0f);
            out[i].position[0] = transformed.x;
            out[i].position[1] = transformed.y;
            out[i].position[2] = transformed.z;
            glm::vec3 normal = normalMatrix * glm::vec3(out[i].normal[0], out[i].normal[1], out[i].normal[2]);
            const float normalLength = glm::length(normal);
            if (normalLength > 1e-6f) {
                normal /= normalLength;
                out[i].normal[0] = normal.x;
                out[i].normal[1] = normal.y;
                out[i].normal[2] = normal.z;
            }
        }

        const fastgltf::Accessor& indexAccessor =
            asset.accessors[*primitive.indicesAccessor];
        const uint32_t firstIndex = static_cast<uint32_t>(scene_.indices.size());
        scene_.indices.resize(firstIndex + indexAccessor.count);

        std::vector<uint32_t> rawIndices(indexAccessor.count);
        fastgltf::copyFromAccessor<std::uint32_t>(asset, indexAccessor, rawIndices.data());
        for (std::size_t i = 0; i < indexAccessor.count; ++i) {
            scene_.indices[firstIndex + i] = static_cast<uint32_t>(vertexStart) + rawIndices[i];
        }

        const uint32_t resolvedMaterial = primitive.materialIndex.has_value()
            ? materialSlot(asset, *primitive.materialIndex)
            : defaultMaterial();

        ScenePrimitive draw{};
        draw.firstIndex = firstIndex;
        draw.indexCount = static_cast<uint32_t>(indexAccessor.count);
        draw.materialIndex = resolvedMaterial;
        draw.model = glm::mat4(1.0f);
        scene_.primitives.push_back(draw);

        for (std::size_t i = 0; i < positionAccessor.count; ++i) {
            const glm::vec3 p(out[i].position[0], out[i].position[1], out[i].position[2]);
            scene_.boundsMin = glm::min(scene_.boundsMin, p);
            scene_.boundsMax = glm::max(scene_.boundsMax, p);
        }

        if (verbose_) {
            std::printf("[scene] mesh %zu '%s': %zu vertices, %zu indices, material %u\n",
                        meshIndex, mesh.name.c_str(), positionAccessor.count,
                        indexAccessor.count, resolvedMaterial);
        }
    }
}

bool SceneLoader::load(const std::string& path, std::string& error) {
    fastgltf::Parser parser(fastgltf::Extensions::None);
    constexpr auto options = fastgltf::Options::LoadExternalBuffers |
                             fastgltf::Options::LoadExternalImages |
                             fastgltf::Options::GenerateMeshIndices;

    auto file = fastgltf::MappedGltfFile::FromPath(path);
    if (!file) {
        error = "failed to open glTF file: " + path + ": " +
                std::string(fastgltf::getErrorMessage(file.error()));
        return false;
    }
    auto assetResult = parser.loadGltf(file.get(), std::filesystem::path(path).parent_path(), options);
    if (assetResult.error() != fastgltf::Error::None) {
        error = "failed to parse glTF file: " + path + ": " +
                std::string(fastgltf::getErrorMessage(assetResult.error()));
        return false;
    }
    fastgltf::Asset asset = std::move(assetResult.get());

    scene_.boundsMin = glm::vec3(std::numeric_limits<float>::max());
    scene_.boundsMax = glm::vec3(-std::numeric_limits<float>::max());

    // Default sampler: trilinear, repeat.
    {
        if (sharedSampler_ != VK_NULL_HANDLE) {
            defaultSampler_ = sharedSampler_;
        } else {
            VkSamplerCreateInfo info{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
            info.magFilter = VK_FILTER_LINEAR;
            info.minFilter = VK_FILTER_LINEAR;
            info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
            info.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
            info.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
            info.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
            info.maxLod = VK_LOD_CLAMP_NONE;
            if (vkCreateSampler(device_, &info, nullptr, &defaultSampler_) != VK_SUCCESS) {
                error = "failed to create default sampler";
                return false;
            }
            scene_.samplers.push_back(defaultSampler_);
        }
    }

    // Decode all material textures in parallel and upload them in one batch.
    preloadTextures(asset);

    if (captureRig_) {
        captureRigData(asset);
    }

    std::function<void(std::size_t, const glm::mat4&)> visitNode =
        [&](std::size_t nodeIndex, const glm::mat4& parent) {
            const fastgltf::Node& node = asset.nodes[nodeIndex];
            const glm::mat4 world = parent * localTransform(node);
            if (node.meshIndex.has_value()) {
                const bool skinned = captureRig_ && node.skinIndex.has_value();
                appendMesh(asset, *node.meshIndex, world, skinned,
                    node.skinIndex.has_value() ? *node.skinIndex : 0u);
            }
            for (std::size_t child : node.children) {
                visitNode(child, world);
            }
        };

    for (const fastgltf::Scene& scene : asset.scenes) {
        for (std::size_t nodeIndex : scene.nodeIndices) {
            visitNode(nodeIndex, glm::mat4(1.0f));
        }
    }
    if (scene_.primitives.empty()) {
        for (std::size_t nodeIndex = 0; nodeIndex < asset.nodes.size(); ++nodeIndex) {
            if (asset.nodes[nodeIndex].meshIndex.has_value()) {
                visitNode(nodeIndex, glm::mat4(1.0f));
            }
        }
    }

    if (scene_.primitives.empty()) {
        error = "glTF file contains no triangle primitives: " + path;
        return false;
    }
    // Drop enclosing outer-shell box primitives (closed roof boxes that block
    // direct sunlight and sky from entering the courtyard for RT shadows).
    {
        const glm::vec3 sceneSize = scene_.boundsMax - scene_.boundsMin;
        std::vector<ScenePrimitive> kept;
        kept.reserve(scene_.primitives.size());
        for (const ScenePrimitive& primitive : scene_.primitives) {
            glm::vec3 mn(std::numeric_limits<float>::max());
            glm::vec3 mx(-std::numeric_limits<float>::max());
            for (uint32_t i = 0; i < primitive.indexCount; ++i) {
                const Vertex& v = scene_.vertices[scene_.indices[primitive.firstIndex + i]];
                mn = glm::min(mn, glm::vec3(v.position[0], v.position[1], v.position[2]));
                mx = glm::max(mx, glm::vec3(v.position[0], v.position[1], v.position[2]));
            }
            const glm::vec3 size = mx - mn;
            // Only drop a backdrop box when the model has other geometry inside it;
            // a single-primitive model (a floor slab, panel or wall piece) is the
            // asset itself and must never be discarded as an enclosing shell.
            const bool enclosingShell = scene_.primitives.size() > 1u &&
                primitive.indexCount <= 200 &&
                size.x > sceneSize.x * 0.70f && size.z > sceneSize.z * 0.60f &&
                size.y > sceneSize.y * 0.85f;
            if (enclosingShell) {
                std::printf("[scene] skipped enclosing shell primitive (%u tris)\n",
                    primitive.indexCount / 3);
                continue;
            }
            kept.push_back(primitive);
        }
        scene_.primitives = std::move(kept);
    }
    for (ScenePrimitive& primitive : scene_.primitives) {
        if (primitive.materialIndex >= scene_.materials.size()) {
            primitive.materialIndex = 0;
        }
    }
    return true;
}

} // namespace

bool loadGltfScene(const std::string& path, VkDevice device, Bindless& bindless,
                   const DefaultTextures& defaults, SceneData& scene, std::string& error) {
    GltfPropLoadOptions options;
    options.maxTextureSize = 0;
    options.flipNormalY = false;
    options.logVerbose = true;
    SceneLoader loader(device, bindless, defaults, scene, options);
    return loader.load(path, error);
}

bool loadGltfPropMesh(const std::string& path, VkDevice device, Bindless& bindless,
                      const DefaultTextures& defaults, const GltfPropLoadOptions& options,
                      GltfPropMesh& out, std::string& error) {
    using Clock = std::chrono::steady_clock;
    const auto t0 = Clock::now();
    out = GltfPropMesh{};
    SceneData tmp;
    SceneLoader loader(device, bindless, defaults, tmp, options);
    if (!loader.load(path, error)) {
        return false;
    }
    out.rig = loader.takeRig();
    out.vertices = std::move(tmp.vertices);
    out.indices = std::move(tmp.indices);
    out.materials = std::move(tmp.materials);
    out.materialNames = loader.takeMaterialNames();
    out.boundsMin = tmp.boundsMin;
    out.boundsMax = tmp.boundsMax;
    uint32_t triTotal = 0;
    for (const ScenePrimitive& prim : tmp.primitives) {
        triTotal += prim.indexCount / 3u;
    }
    out.triangleMaterials.reserve(triTotal);
    for (const ScenePrimitive& prim : tmp.primitives) {
        out.triangleMaterials.insert(out.triangleMaterials.end(), prim.indexCount / 3u,
            prim.materialIndex);
    }
    out.uploadedTextures = loader.uploadedTextures();
    out.textureVramBytes = loader.textureVramBytes();
    out.sourceTriangles = triTotal;
    // Scan / imported-model decimation budget: simplify the mesh with
    // meshoptimizer when it exceeds the budget so BLAS builds, Jolt MeshShapes
    // and frame time stay sane (logged as a warning). Multi-material meshes are
    // simplified per material group proportionally so per-triangle material
    // indices stay valid.
    if (options.maxTriangles > 0 && triTotal > options.maxTriangles &&
        !out.indices.empty()) {
        std::map<uint32_t, std::vector<uint32_t>> groups;
        for (size_t t = 0; t < triTotal; ++t) {
            const uint32_t mat = out.triangleMaterials[t];
            std::vector<uint32_t>& g = groups[mat];
            g.push_back(out.indices[t * 3u + 0u]);
            g.push_back(out.indices[t * 3u + 1u]);
            g.push_back(out.indices[t * 3u + 2u]);
        }
        std::vector<uint32_t> newIndices;
        std::vector<uint32_t> newMats;
        newIndices.reserve(static_cast<size_t>(options.maxTriangles) * 3u);
        newMats.reserve(options.maxTriangles);
        const double ratio = static_cast<double>(options.maxTriangles) /
            static_cast<double>(triTotal);
        for (const auto& entry : groups) {
            const std::vector<uint32_t>& src = entry.second;
            const size_t srcTris = src.size() / 3u;
            const size_t groupTargetTris = std::max<size_t>(1u,
                static_cast<size_t>(static_cast<double>(srcTris) * ratio));
            if (srcTris <= groupTargetTris + 2u) {
                newIndices.insert(newIndices.end(), src.begin(), src.end());
                newMats.insert(newMats.end(), srcTris, entry.first);
                continue;
            }
            std::vector<uint32_t> simplified(src.size());
            // Solid surfaces keep to 2 cm of the source; leaf cards may lose whole cards.
            const bool cutout = entry.first < out.materials.size() &&
                (out.materials[entry.first].reserved & 1u) != 0u;
            const size_t newCount = !cutout
                ? meshsimplify::simplifySolid(simplified, src, out.vertices, groupTargetTris * 3u, 0.02f)
                : meshopt_simplify(simplified.data(), src.data(), src.size(),
                &out.vertices[0].position[0], out.vertices.size(), sizeof(Vertex),
                groupTargetTris * 3u, 0.02f, 0u);
            if (newCount >= 3u && newCount < src.size()) {
                newIndices.insert(newIndices.end(), simplified.begin(), simplified.begin() + newCount);
                newMats.insert(newMats.end(), newCount / 3u, entry.first);
            } else {
                newIndices.insert(newIndices.end(), src.begin(), src.end());
                newMats.insert(newMats.end(), srcTris, entry.first);
            }
        }
        if (!newIndices.empty() && newIndices.size() < out.indices.size()) {
            const uint32_t before = triTotal;
            out.indices.swap(newIndices);
            out.triangleMaterials.swap(newMats);
            triTotal = static_cast<uint32_t>(out.indices.size() / 3u);
            if (options.logVerbose) {
                std::printf("[model] decimated %s: %u -> %u triangles (%zu material groups, budget %u)\n",
                    path.c_str(), before, triTotal, groups.size(), options.maxTriangles);
            }
        } else {
            std::fprintf(stderr, "[model] WARNING: meshopt_simplify made no progress on %s (%u tris)\n",
                path.c_str(), triTotal);
        }
    }
    // Rigged models: compact the remaining vertices in place (indices already
    // reference the original vertex array, influences are parallel to it).
    if (out.rig) {
        if (out.rig->influences.size() < out.vertices.size()) {
            out.rig->influences.resize(out.vertices.size(), RigInfluence{});
        }
        compactMeshVertices(out.vertices, out.indices, &out.rig->influences);
        out.rig->influences.resize(out.vertices.size(), RigInfluence{});
    }
    if (options.logVerbose) {
        std::printf("[model] loaded %s: verts=%zu tris=%u materials=%zu textures=%u vram=%.2f MiB load=%.1f ms (decode=%.1f upload=%.1f)\n",
            path.c_str(), out.vertices.size(), triTotal, out.materials.size(),
            out.uploadedTextures, static_cast<double>(out.textureVramBytes) / (1024.0 * 1024.0),
            std::chrono::duration<double, std::milli>(Clock::now() - t0).count(),
            loader.decodeMs(), loader.uploadMs());
    }
    // Re-centre the mesh so Jolt colliders (centred on the body origin) align
    // with the visual geometry. Rigged actors use a feet-on-ground origin.
    if (!out.vertices.empty() && !options.keepOrigin) {
        glm::vec3 center = 0.5f * (out.boundsMin + out.boundsMax);
        if (out.rig && options.groundOrigin) {
            center = glm::vec3(0.5f * (out.boundsMin.x + out.boundsMax.x), out.boundsMin.y,
                0.5f * (out.boundsMin.z + out.boundsMax.z));
        }
        for (Vertex& v : out.vertices) {
            v.position[0] -= center.x;
            v.position[1] -= center.y;
            v.position[2] -= center.z;
        }
        out.boundsMin -= center;
        out.boundsMax -= center;
        out.centerOffset = center;
        if (out.rig) out.rig->centerOffset = center;
    }
    return true;
}

namespace {

inline float texSrgbToLinear(float c) {
    return (c <= 0.04045f) ? (c / 12.92f) : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

inline uint8_t texLinearToSrgb(float c) {
    c = std::clamp(c, 0.0f, 1.0f);
    const float s = (c <= 0.0031308f) ? (c * 12.92f)
                                      : (1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f);
    return static_cast<uint8_t>(std::clamp(std::lround(s * 255.0f), 0L, 255L));
}

inline uint8_t texLinearByte(float c) {
    return static_cast<uint8_t>(std::clamp(std::lround(std::clamp(c, 0.0f, 1.0f) * 255.0f), 0L, 255L));
}

// Area (box) downsample of an RGBA8 image. sRGB colour maps are filtered in
// linear light (byte LUTs, no per-sample pow), normal maps are averaged as
// vectors and re-normalised, other linear maps are averaged directly.
std::vector<uint8_t> boxDownsampleRgba(const uint8_t* src, uint32_t sw, uint32_t sh,
                                       uint32_t dw, uint32_t dh, bool srgb, bool isNormal) {
    static const std::array<float, 256> srgbLut = []() {
        std::array<float, 256> lut{};
        for (int i = 0; i < 256; ++i) lut[static_cast<size_t>(i)] = texSrgbToLinear(i / 255.0f);
        return lut;
    }();
    static const std::array<uint8_t, 4096> toSrgbLut = []() {
        std::array<uint8_t, 4096> lut{};
        for (int i = 0; i < 4096; ++i) lut[static_cast<size_t>(i)] = texLinearToSrgb(i / 4095.0f);
        return lut;
    }();
    static const std::array<uint8_t, 4096> toLinearLut = []() {
        std::array<uint8_t, 4096> lut{};
        for (int i = 0; i < 4096; ++i) lut[static_cast<size_t>(i)] = texLinearByte(i / 4095.0f);
        return lut;
    }();
    auto clampIdx = [](float v) -> size_t {
        const int idx = static_cast<int>(v * 4095.0f + 0.5f);
        return static_cast<size_t>(std::clamp(idx, 0, 4095));
    };
    std::vector<uint8_t> dst(static_cast<size_t>(dw) * dh * 4u);
    for (uint32_t y = 0; y < dh; ++y) {
        const uint32_t y0 = static_cast<uint32_t>((static_cast<uint64_t>(y) * sh) / dh);
        const uint32_t y1 = std::max(y0 + 1u,
            static_cast<uint32_t>((static_cast<uint64_t>(y) + 1u) * sh / dh));
        for (uint32_t x = 0; x < dw; ++x) {
            const uint32_t x0 = static_cast<uint32_t>((static_cast<uint64_t>(x) * sw) / dw);
            const uint32_t x1 = std::max(x0 + 1u,
                static_cast<uint32_t>((static_cast<uint64_t>(x) + 1u) * sw / dw));
            float rf = 0.0f;
            float gf = 0.0f;
            float bf = 0.0f;
            uint32_t ri = 0;
            uint32_t gi = 0;
            uint32_t bi = 0;
            uint32_t ai = 0;
            int n = 0;
            for (uint32_t sy = y0; sy < y1 && sy < sh; ++sy) {
                const uint8_t* row = src + static_cast<size_t>(sy) * sw * 4u;
                for (uint32_t sx = x0; sx < x1 && sx < sw; ++sx) {
                    const uint8_t* p = row + static_cast<size_t>(sx) * 4u;
                    if (srgb) {
                        rf += srgbLut[p[0]];
                        gf += srgbLut[p[1]];
                        bf += srgbLut[p[2]];
                    } else {
                        ri += p[0];
                        gi += p[1];
                        bi += p[2];
                    }
                    ai += p[3];
                    ++n;
                }
            }
            const float inv = (n > 0) ? (1.0f / static_cast<float>(n)) : 0.0f;
            uint8_t* o = dst.data() + (static_cast<size_t>(y) * dw + x) * 4u;
            o[3] = static_cast<uint8_t>((ai + static_cast<uint32_t>(n) / 2u) /
                static_cast<uint32_t>(std::max(n, 1)));
            if (isNormal) {
                const float r = static_cast<float>(ri) * inv / 255.0f;
                const float g = static_cast<float>(gi) * inv / 255.0f;
                const float b = static_cast<float>(bi) * inv / 255.0f;
                float nx = r * 2.0f - 1.0f;
                float ny = g * 2.0f - 1.0f;
                float nz = b * 2.0f - 1.0f;
                const float len = std::sqrt(nx * nx + ny * ny + nz * nz);
                if (len > 1e-6f) {
                    nx /= len;
                    ny /= len;
                    nz /= len;
                } else {
                    nx = 0.0f;
                    ny = 0.0f;
                    nz = 1.0f;
                }
                o[0] = toLinearLut[clampIdx(nx * 0.5f + 0.5f)];
                o[1] = toLinearLut[clampIdx(ny * 0.5f + 0.5f)];
                o[2] = toLinearLut[clampIdx(nz * 0.5f + 0.5f)];
            } else if (srgb) {
                o[0] = toSrgbLut[clampIdx(rf * inv)];
                o[1] = toSrgbLut[clampIdx(gf * inv)];
                o[2] = toSrgbLut[clampIdx(bf * inv)];
            } else {
                const uint32_t un = static_cast<uint32_t>(std::max(n, 1));
                o[0] = static_cast<uint8_t>((ri + un / 2u) / un);
                o[1] = static_cast<uint8_t>((gi + un / 2u) / un);
                o[2] = static_cast<uint8_t>((bi + un / 2u) / un);
            }
        }
    }
    return dst;
}

uint64_t mipChainBytes(uint32_t w, uint32_t h) {
    uint64_t total = 0;
    for (;;) {
        total += static_cast<uint64_t>(w) * h * 4u;
        if (w == 1u && h == 1u) {
            break;
        }
        w = std::max(1u, w / 2u);
        h = std::max(1u, h / 2u);
    }
    return total;
}

} // namespace

bool decodeTextureFile(const std::string& path, const TextureFileLoadOptions& options,
                       std::vector<uint8_t>& outRgba, TextureFileLoadInfo& info,
                       std::string& error, double* decodeMs, double* downsampleMs) {
    using Clock = std::chrono::steady_clock;
    info = TextureFileLoadInfo{};
    error.clear();
    outRgba.clear();

    const auto t0 = Clock::now();
    int width = 0;
    int height = 0;
    int channels = 0;
    stbi_uc* pixels = nullptr;
    std::vector<uint8_t> cookedRgba;
    if (assetpack::isAssetPackFile(path)) {
        if (!assetpack::decodeImageRgba(path, cookedRgba, width, height, error)) return false;
    } else {
        pixels = stbi_load(path.c_str(), &width, &height, &channels, 4);
    }
    const auto t1 = Clock::now();
    if (decodeMs != nullptr) {
        *decodeMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
    }
    if ((pixels == nullptr && cookedRgba.empty()) || width <= 0 || height <= 0) {
        error = std::string("decode failed: ") + (stbi_failure_reason() ? stbi_failure_reason() : "unknown");
        return false;
    }
    const uint8_t* srcPixels = pixels != nullptr ? pixels : cookedRgba.data();
    info.srcWidth = static_cast<uint32_t>(width);
    info.srcHeight = static_cast<uint32_t>(height);

    uint32_t dstW = info.srcWidth;
    uint32_t dstH = info.srcHeight;
    const uint32_t cap = options.maxSize;
    if (cap > 0 && (dstW > cap || dstH > cap)) {
        const uint32_t longest = std::max(dstW, dstH);
        dstW = std::max(1u, static_cast<uint32_t>((static_cast<uint64_t>(dstW) * cap) / longest));
        dstH = std::max(1u, static_cast<uint32_t>((static_cast<uint64_t>(dstH) * cap) / longest));
    }
    info.downsampled = (dstW != info.srcWidth || dstH != info.srcHeight);

    if (info.downsampled) {
        outRgba = boxDownsampleRgba(srcPixels, info.srcWidth, info.srcHeight, dstW, dstH,
            options.srgb, options.isNormal);
    } else {
        outRgba.assign(srcPixels, srcPixels + static_cast<size_t>(dstW) * dstH * 4u);
    }
    if (pixels != nullptr) stbi_image_free(pixels);
    pixels = nullptr;

    // Normal green-channel handedness: engine tangent basis expects +V (image
    // down) as green-up, so OpenGL (+Y) sources are flipped here when requested.
    if (options.isNormal && options.flipNormalY) {
        const size_t count = static_cast<size_t>(dstW) * dstH;
        for (size_t i = 0; i < count; ++i) {
            outRgba[i * 4u + 1] = static_cast<uint8_t>(255u - outRgba[i * 4u + 1]);
        }
    }
    const auto t2 = Clock::now();
    if (downsampleMs != nullptr) {
        *downsampleMs = std::chrono::duration<double, std::milli>(t2 - t1).count();
    }
    info.width = dstW;
    info.height = dstH;
    info.mipCount = static_cast<uint32_t>(
        std::floor(std::log2(static_cast<double>(std::max(dstW, dstH))))) + 1;
    info.vramBytes = mipChainBytes(dstW, dstH);
    return true;
}

uint32_t loadTextureFile(const std::string& path, Bindless& bindless, VkSampler sampler,
                         const TextureFileLoadOptions& options, TextureFileLoadInfo& info,
                         std::string& error) {
    std::vector<uint8_t> pixels;
    if (!decodeTextureFile(path, options, pixels, info, error)) {
        return UINT32_MAX;
    }
    uint32_t slot = UINT32_MAX;
    if (options.dataBc4) {
        // Single-channel data map (POM height): BC4 keeps the POM ray march
        // cache-friendly (8 bytes per 4x4 block vs 64 for RGBA8).
        Bindless::BindlessTextureUpload up;
        up.rgba = pixels.data();
        up.width = info.width;
        up.height = info.height;
        up.srgb = false;
        up.sampler = sampler;
        up.kind = 2u;
        const std::vector<uint32_t> slots = bindless.addTexturesBatch(std::vector<Bindless::BindlessTextureUpload>{up});
        if (slots.size() == 1u) slot = slots[0];
    } else {
        slot = bindless.addTexture(pixels.data(), info.width, info.height,
            options.srgb, sampler);
    }
    if (slot == UINT32_MAX) {
        error = "bindless addTexture failed";
        return UINT32_MAX;
    }
    return slot;
}
