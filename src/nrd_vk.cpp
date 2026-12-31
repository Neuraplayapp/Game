#include "nrd_vk.h"

#include <NRD.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <utility>
#include <vector>

namespace {

uint64_t alignUp(uint64_t value, uint64_t alignment) {
    return (value + alignment - 1) / alignment * alignment;
}

uint32_t vkFormatBytes(VkFormat format) {
    switch (format) {
        case VK_FORMAT_R8_UNORM: case VK_FORMAT_R8_SNORM: case VK_FORMAT_R8_UINT: case VK_FORMAT_R8_SINT:
            return 1;
        case VK_FORMAT_R8G8_UNORM: case VK_FORMAT_R8G8_SNORM: case VK_FORMAT_R8G8_UINT: case VK_FORMAT_R8G8_SINT:
        case VK_FORMAT_R16_UNORM: case VK_FORMAT_R16_SNORM: case VK_FORMAT_R16_UINT: case VK_FORMAT_R16_SINT: case VK_FORMAT_R16_SFLOAT:
            return 2;
        case VK_FORMAT_R8G8B8A8_UNORM: case VK_FORMAT_R8G8B8A8_SNORM: case VK_FORMAT_R8G8B8A8_UINT:
        case VK_FORMAT_R8G8B8A8_SINT: case VK_FORMAT_R8G8B8A8_SRGB:
        case VK_FORMAT_R16G16_UNORM: case VK_FORMAT_R16G16_SNORM: case VK_FORMAT_R16G16_UINT:
        case VK_FORMAT_R16G16_SINT: case VK_FORMAT_R16G16_SFLOAT:
        case VK_FORMAT_R32_UINT: case VK_FORMAT_R32_SINT: case VK_FORMAT_R32_SFLOAT:
        case VK_FORMAT_A2B10G10R10_UNORM_PACK32: case VK_FORMAT_A2B10G10R10_UINT_PACK32:
        case VK_FORMAT_B10G11R11_UFLOAT_PACK32: case VK_FORMAT_E5B9G9R9_UFLOAT_PACK32:
            return 4;
        case VK_FORMAT_R16G16B16A16_UNORM: case VK_FORMAT_R16G16B16A16_SNORM:
        case VK_FORMAT_R16G16B16A16_UINT: case VK_FORMAT_R16G16B16A16_SINT:
        case VK_FORMAT_R16G16B16A16_SFLOAT:
        case VK_FORMAT_R32G32_SFLOAT: case VK_FORMAT_R32G32_UINT: case VK_FORMAT_R32G32_SINT:
            return 8;
        case VK_FORMAT_R32G32B32_SFLOAT: case VK_FORMAT_R32G32B32_UINT: case VK_FORMAT_R32G32B32_SINT:
            return 12;
        case VK_FORMAT_R32G32B32A32_SFLOAT: case VK_FORMAT_R32G32B32A32_UINT: case VK_FORMAT_R32G32B32A32_SINT:
            return 16;
        default: return 4;
    }
}

VkFormat vkFormatFromNrd(nrd::Format format) {
    switch (format) {
        case nrd::Format::R8_UNORM: return VK_FORMAT_R8_UNORM;
        case nrd::Format::R8_SNORM: return VK_FORMAT_R8_SNORM;
        case nrd::Format::R8_UINT: return VK_FORMAT_R8_UINT;
        case nrd::Format::R8_SINT: return VK_FORMAT_R8_SINT;
        case nrd::Format::RG8_UNORM: return VK_FORMAT_R8G8_UNORM;
        case nrd::Format::RG8_SNORM: return VK_FORMAT_R8G8_SNORM;
        case nrd::Format::RG8_UINT: return VK_FORMAT_R8G8_UINT;
        case nrd::Format::RG8_SINT: return VK_FORMAT_R8G8_SINT;
        case nrd::Format::RGBA8_UNORM: return VK_FORMAT_R8G8B8A8_UNORM;
        case nrd::Format::RGBA8_SNORM: return VK_FORMAT_R8G8B8A8_SNORM;
        case nrd::Format::RGBA8_UINT: return VK_FORMAT_R8G8B8A8_UINT;
        case nrd::Format::RGBA8_SINT: return VK_FORMAT_R8G8B8A8_SINT;
        case nrd::Format::RGBA8_SRGB: return VK_FORMAT_R8G8B8A8_SRGB;
        case nrd::Format::R16_UNORM: return VK_FORMAT_R16_UNORM;
        case nrd::Format::R16_SNORM: return VK_FORMAT_R16_SNORM;
        case nrd::Format::R16_UINT: return VK_FORMAT_R16_UINT;
        case nrd::Format::R16_SINT: return VK_FORMAT_R16_SINT;
        case nrd::Format::R16_SFLOAT: return VK_FORMAT_R16_SFLOAT;
        case nrd::Format::RG16_UNORM: return VK_FORMAT_R16G16_UNORM;
        case nrd::Format::RG16_SNORM: return VK_FORMAT_R16G16_SNORM;
        case nrd::Format::RG16_UINT: return VK_FORMAT_R16G16_UINT;
        case nrd::Format::RG16_SINT: return VK_FORMAT_R16G16_SINT;
        case nrd::Format::RG16_SFLOAT: return VK_FORMAT_R16G16_SFLOAT;
        case nrd::Format::RGBA16_UNORM: return VK_FORMAT_R16G16B16A16_UNORM;
        case nrd::Format::RGBA16_SNORM: return VK_FORMAT_R16G16B16A16_SNORM;
        case nrd::Format::RGBA16_UINT: return VK_FORMAT_R16G16B16A16_UINT;
        case nrd::Format::RGBA16_SINT: return VK_FORMAT_R16G16B16A16_SINT;
        case nrd::Format::RGBA16_SFLOAT: return VK_FORMAT_R16G16B16A16_SFLOAT;
        case nrd::Format::R32_UINT: return VK_FORMAT_R32_UINT;
        case nrd::Format::R32_SINT: return VK_FORMAT_R32_SINT;
        case nrd::Format::R32_SFLOAT: return VK_FORMAT_R32_SFLOAT;
        case nrd::Format::RG32_UINT: return VK_FORMAT_R32G32_UINT;
        case nrd::Format::RG32_SINT: return VK_FORMAT_R32G32_SINT;
        case nrd::Format::RG32_SFLOAT: return VK_FORMAT_R32G32_SFLOAT;
        case nrd::Format::RGB32_UINT: return VK_FORMAT_R32G32B32_UINT;
        case nrd::Format::RGB32_SINT: return VK_FORMAT_R32G32B32_SINT;
        case nrd::Format::RGB32_SFLOAT: return VK_FORMAT_R32G32B32_SFLOAT;
        case nrd::Format::RGBA32_UINT: return VK_FORMAT_R32G32B32A32_UINT;
        case nrd::Format::RGBA32_SINT: return VK_FORMAT_R32G32B32A32_SINT;
        case nrd::Format::RGBA32_SFLOAT: return VK_FORMAT_R32G32B32A32_SFLOAT;
        case nrd::Format::R10_G10_B10_A2_UNORM: return VK_FORMAT_A2B10G10R10_UNORM_PACK32;
        case nrd::Format::R10_G10_B10_A2_UINT: return VK_FORMAT_A2B10G10R10_UINT_PACK32;
        case nrd::Format::R11_G11_B10_UFLOAT: return VK_FORMAT_B10G11R11_UFLOAT_PACK32;
        case nrd::Format::R9_G9_B9_E5_UFLOAT: return VK_FORMAT_E5B9G9R9_UFLOAT_PACK32;
        default: return VK_FORMAT_UNDEFINED;
    }
}

std::string permutationFromShaderIdentifier(const char* shaderIdentifier) {
    if (shaderIdentifier == nullptr) {
        return {};
    }
    const std::string id(shaderIdentifier);
    const size_t bar = id.find('|');
    if (bar == std::string::npos) {
        return {};
    }
    std::vector<std::pair<std::string, std::string>> constants;
    size_t pos = bar + 1;
    while (pos <= id.size()) {
        const size_t next = id.find('|', pos);
        const std::string token = id.substr(pos, next == std::string::npos ? std::string::npos : next - pos);
        const size_t eq = token.find('=');
        if (eq != std::string::npos) {
            constants.emplace_back(token.substr(0, eq), token.substr(eq + 1));
        } else if (!token.empty()) {
            constants.emplace_back(token, "");
        }
        if (next == std::string::npos) {
            break;
        }
        pos = next + 1;
    }
    std::sort(constants.begin(), constants.end(),
        [](const auto& a, const auto& b) { return a.first < b.first; });
    std::string key;
    for (size_t i = 0; i < constants.size(); ++i) {
        if (i != 0) {
            key += ' ';
        }
        key += constants[i].first + "=" + constants[i].second;
    }
    return key;
}

// NRD embeds its SPIR-V shaders as ShaderMake permutation blobs ("NVSP"
// header + entries). Resolve the entry matching the pipeline's permutation.
bool extractSpirv(const nrd::PipelineDesc& pipelineDesc, const void** outData, size_t* outSize) {
    const uint8_t* blob = static_cast<const uint8_t*>(pipelineDesc.computeShaderSPIRV.bytecode);
    const size_t blobSize = static_cast<size_t>(pipelineDesc.computeShaderSPIRV.size);
    if (blob == nullptr || blobSize < 4) {
        return false;
    }
    const std::string key = permutationFromShaderIdentifier(pipelineDesc.shaderIdentifier);
    if (std::memcmp(blob, "NVSP", 4) != 0) {
        // NRD's FillSPIRV already resolved the permutation; raw SPIR-V here.
        if (blobSize % 4 != 0) {
            return false;
        }
        uint32_t magic = 0;
        std::memcpy(&magic, blob, 4);
        if (magic != 0x07230203u) {
            return false;
        }
        *outData = blob;
        *outSize = blobSize;
        return true;
    }
    const uint8_t* cursor = blob + 4;
    size_t remaining = blobSize - 4;
    while (remaining >= 8) {
        uint32_t permSize = 0;
        uint32_t dataSize = 0;
        std::memcpy(&permSize, cursor, 4);
        std::memcpy(&dataSize, cursor + 4, 4);
        if (dataSize == 0) {
            break;
        }
        if (remaining < 8 + static_cast<size_t>(permSize) + static_cast<size_t>(dataSize)) {
            break;
        }
        const char* perm = reinterpret_cast<const char*>(cursor + 8);
        const std::string entryPerm(perm, permSize);
        if (entryPerm == key) {
            const uint8_t* binary = cursor + 8 + permSize;
            if (dataSize % 4 != 0) {
                return false;
            }
            uint32_t magic = 0;
            std::memcpy(&magic, binary, 4);
            if (magic != 0x07230203u) {
                return false;
            }
            *outData = binary;
            *outSize = dataSize;
            return true;
        }
        const size_t step = 8 + static_cast<size_t>(permSize) + static_cast<size_t>(dataSize);
        cursor += step;
        remaining -= step;
    }
    return false;
}

}  // namespace

void NrdVkDenoiser::setError(const std::string& message) {
    error_ = message;
    std::fprintf(stderr, "[nrd] %s\n", message.c_str());
}

void NrdVkDenoiser::setError(const char* context, VkResult result) {
    char buffer[256];
    std::snprintf(buffer, sizeof(buffer), "%s failed (VkResult %d)", context, static_cast<int>(result));
    setError(buffer);
}

void NrdVkDenoiser::setError(const std::string& context, VkResult result) {
    char buffer[256];
    std::snprintf(buffer, sizeof(buffer), " failed (VkResult %d)", static_cast<int>(result));
    setError(context + buffer);
}

bool NrdVkDenoiser::init(VkDevice device, VmaAllocator allocator, VkQueue queue, uint32_t queueFamily,
                         VkPhysicalDevice physicalDevice) {
    shutdown();
    device_ = device;
    allocator_ = allocator;
    queue_ = queue;
    queueFamily_ = queueFamily;
    error_.clear();

    const nrd::LibraryDesc* libDesc = nrd::GetLibraryDesc();
    std::printf("[nrd] library %u.%u.%u, normalEncoding=%u (R10G10B10A2_UNORM), "
                "roughnessEncoding=%u (LINEAR), bindings s=%u b=%u u=%u t=%u\n",
        libDesc->versionMajor, libDesc->versionMinor, libDesc->versionBuild,
        static_cast<unsigned>(libDesc->normalEncoding),
        static_cast<unsigned>(libDesc->roughnessEncoding),
        libDesc->spirvBindingOffsets.samplerOffset,
        libDesc->spirvBindingOffsets.constantBufferOffset,
        libDesc->spirvBindingOffsets.storageTextureAndBufferOffset,
        libDesc->spirvBindingOffsets.textureOffset);
    samplerOffset_ = libDesc->spirvBindingOffsets.samplerOffset;
    constantBufferOffset_ = libDesc->spirvBindingOffsets.constantBufferOffset;
    storageOffset_ = libDesc->spirvBindingOffsets.storageTextureAndBufferOffset;
    textureOffset_ = libDesc->spirvBindingOffsets.textureOffset;

    nrd::DenoiserDesc denoisers[2] = {
        {kReblurIdentifier, nrd::Denoiser::REBLUR_DIFFUSE_SPECULAR},
        {kSigmaIdentifier, nrd::Denoiser::SIGMA_SHADOW},
    };
    nrd::InstanceCreationDesc creationDesc{};
    creationDesc.denoisers = denoisers;
    creationDesc.denoisersNum = 2;
    nrd::Instance* instance = nullptr;
    const nrd::Result createResult = nrd::CreateInstance(creationDesc, instance);
    if (createResult != nrd::Result::SUCCESS || instance == nullptr) {
        setError("CreateInstance failed");
        return false;
    }
    instance_ = instance;
    const nrd::InstanceDesc* instDesc = nrd::GetInstanceDesc(*instance_);
    samplersNum_ = instDesc->samplersNum;
    constantBufferMaxSize_ = instDesc->constantBufferMaxDataSize;
    std::printf("[nrd] instance: spaces(cb+samplers=%u, resources=%u), samplers=%u, "
                "permanentPool=%u, transientPool=%u, pipelines=%u, maxCB=%u\n",
        instDesc->constantBufferAndSamplersSpaceIndex, instDesc->resourcesSpaceIndex,
        instDesc->samplersNum, instDesc->permanentPoolSize, instDesc->transientPoolSize,
        instDesc->pipelinesNum, instDesc->constantBufferMaxDataSize);

    // Samplers
    auto makeSampler = [&](VkFilter filter) -> VkSampler {
        VkSamplerCreateInfo info{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        info.magFilter = filter;
        info.minFilter = filter;
        info.mipmapMode = (filter == VK_FILTER_LINEAR) ? VK_SAMPLER_MIPMAP_MODE_LINEAR
                                                       : VK_SAMPLER_MIPMAP_MODE_NEAREST;
        info.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        info.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        info.minLod = 0.0f;
        info.maxLod = VK_LOD_CLAMP_NONE;
        VkSampler sampler = VK_NULL_HANDLE;
        const VkResult result = vkCreateSampler(device_, &info, nullptr, &sampler);
        if (result != VK_SUCCESS) {
            setError("vkCreateSampler failed", result);
            return VK_NULL_HANDLE;
        }
        return sampler;
    };
    nearestSampler_ = makeSampler(VK_FILTER_NEAREST);
    linearSampler_ = makeSampler(VK_FILTER_LINEAR);
    if (nearestSampler_ == VK_NULL_HANDLE || linearSampler_ == VK_NULL_HANDLE) {
        shutdown();
        return false;
    }

    // Set 1: samplers + constant buffer.
    {
        std::vector<VkDescriptorSetLayoutBinding> bindings;
        for (uint32_t i = 0; i < samplersNum_; ++i) {
            VkDescriptorSetLayoutBinding b{};
            b.binding = samplerOffset_ + i;
            b.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
            b.descriptorCount = 1;
            b.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
            bindings.push_back(b);
        }
        VkDescriptorSetLayoutBinding cb{};
        cb.binding = constantBufferOffset_;
        cb.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        cb.descriptorCount = 1;
        cb.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
        bindings.push_back(cb);

        VkDescriptorSetLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        layoutInfo.bindingCount = static_cast<uint32_t>(bindings.size());
        layoutInfo.pBindings = bindings.data();
        const VkResult result = vkCreateDescriptorSetLayout(device_, &layoutInfo, nullptr, &set1Layout_);
        if (result != VK_SUCCESS) {
            setError("vkCreateDescriptorSetLayout (set1) failed", result);
            shutdown();
            return false;
        }
    }

    // Pipelines
    pipelines_.resize(instDesc->pipelinesNum);
    for (uint32_t i = 0; i < instDesc->pipelinesNum; ++i) {
        const nrd::PipelineDesc& pipelineDesc = instDesc->pipelines[i];
        Pipeline& pipeline = pipelines_[i];
        pipeline.hasConstantData = pipelineDesc.hasConstantData;
        pipeline.textureCount = 0;
        pipeline.storageCount = 0;
        for (uint32_t r = 0; r < pipelineDesc.resourceRangesNum; ++r) {
            const nrd::ResourceRangeDesc& range = pipelineDesc.resourceRanges[r];
            if (range.descriptorType == nrd::DescriptorType::TEXTURE) {
                pipeline.textureCount += range.descriptorsNum;
            } else {
                pipeline.storageCount += range.descriptorsNum;
            }
        }

        std::vector<VkDescriptorSetLayoutBinding> bindings;
        for (uint32_t t = 0; t < pipeline.textureCount; ++t) {
            VkDescriptorSetLayoutBinding b{};
            b.binding = textureOffset_ + t;
            b.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
            b.descriptorCount = 1;
            b.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
            bindings.push_back(b);
        }
        for (uint32_t u = 0; u < pipeline.storageCount; ++u) {
            VkDescriptorSetLayoutBinding b{};
            b.binding = storageOffset_ + u;
            b.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
            b.descriptorCount = 1;
            b.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
            bindings.push_back(b);
        }
        VkDescriptorSetLayoutCreateInfo set0Info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        set0Info.bindingCount = static_cast<uint32_t>(bindings.size());
        set0Info.pBindings = bindings.data();
        VkResult result = vkCreateDescriptorSetLayout(device_, &set0Info, nullptr, &pipeline.set0Layout);
        if (result != VK_SUCCESS) {
            setError("vkCreateDescriptorSetLayout (NRD set0) failed", result);
            shutdown();
            return false;
        }

        VkDescriptorSetLayout setLayouts[2] = {pipeline.set0Layout, set1Layout_};
        VkPipelineLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        layoutInfo.setLayoutCount = 2;
        layoutInfo.pSetLayouts = setLayouts;
        result = vkCreatePipelineLayout(device_, &layoutInfo, nullptr, &pipeline.layout);
        if (result != VK_SUCCESS) {
            setError("vkCreatePipelineLayout (NRD) failed", result);
            shutdown();
            return false;
        }

        const void* spirvData = nullptr;
        size_t spirvSize = 0;
        if (!extractSpirv(pipelineDesc, &spirvData, &spirvSize)) {
            setError(std::string("SPIR-V permutation not found for ") + pipelineDesc.shaderIdentifier);
            shutdown();
            return false;
        }
        std::vector<uint32_t> code(spirvSize / 4);
        std::memcpy(code.data(), spirvData, spirvSize);
        VkShaderModuleCreateInfo moduleInfo{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        moduleInfo.codeSize = spirvSize;
        moduleInfo.pCode = code.data();
        VkShaderModule module = VK_NULL_HANDLE;
        result = vkCreateShaderModule(device_, &moduleInfo, nullptr, &module);
        if (result != VK_SUCCESS) {
            setError("vkCreateShaderModule (NRD) failed", result);
            shutdown();
            return false;
        }
        VkComputePipelineCreateInfo pipelineInfo{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        pipelineInfo.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        pipelineInfo.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
        pipelineInfo.stage.module = module;
        pipelineInfo.stage.pName = instDesc->shaderEntryPoint;
        pipelineInfo.layout = pipeline.layout;
        result = vkCreateComputePipelines(device_, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &pipeline.pipeline);
        vkDestroyShaderModule(device_, module, nullptr);
        if (result != VK_SUCCESS) {
            setError(std::string("vkCreateComputePipelines (NRD) failed for ") + pipelineDesc.shaderIdentifier, result);
            shutdown();
            return false;
        }
        if (i < 6) {
            std::printf("[nrd] pipeline %u: %s (t=%u u=%u cb=%d)\n", i, pipelineDesc.shaderIdentifier,
                pipeline.textureCount, pipeline.storageCount, pipeline.hasConstantData ? 1 : 0);
        }
    }

    // Per-frame descriptor pool.
    {
        VkDescriptorPoolSize sizes[4] = {
            {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 256 * 32},
            {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 256 * 16},
            {VK_DESCRIPTOR_TYPE_SAMPLER, 256 * 4},
            {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 256 * 4},
        };
        VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        // Two sets per dispatch; a history reset adds one clearing dispatch per pool image.
        poolInfo.maxSets = 512;
        poolInfo.poolSizeCount = 4;
        poolInfo.pPoolSizes = sizes;
        const VkResult result = vkCreateDescriptorPool(device_, &poolInfo, nullptr, &descriptorPool_);
        if (result != VK_SUCCESS) {
            setError("vkCreateDescriptorPool (NRD) failed", result);
            shutdown();
            return false;
        }
    }

    // Constant buffer arena.
    {
        VkPhysicalDeviceProperties props{};
        vkGetPhysicalDeviceProperties(physicalDevice, &props);
        const uint64_t alignment = std::max<uint64_t>(props.limits.minUniformBufferOffsetAlignment, 64);
        const uint64_t slotSize = std::max<uint64_t>(constantBufferMaxSize_, 16);
        cbStride_ = alignUp(slotSize, alignment);
        const VkDeviceSize arenaSize = static_cast<VkDeviceSize>(cbStride_) * maxSlots_;
        VkBufferCreateInfo bufferInfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bufferInfo.size = arenaSize;
        bufferInfo.usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
        bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        VmaAllocationCreateInfo allocInfo{};
        allocInfo.usage = VMA_MEMORY_USAGE_AUTO;
        allocInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
                          VMA_ALLOCATION_CREATE_MAPPED_BIT;
        allocInfo.requiredFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                  VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        VmaAllocationInfo mappedInfo{};
        const VkResult result = vmaCreateBuffer(allocator_, &bufferInfo, &allocInfo,
            &cbArena_, &cbArenaAllocation_, &mappedInfo);
        if (result != VK_SUCCESS) {
            setError("vmaCreateBuffer (NRD constants) failed", result);
            shutdown();
            return false;
        }
        cbArenaMapped_ = static_cast<uint8_t*>(mappedInfo.pMappedData);
    }

    initialized_ = true;
    width_ = 0;
    height_ = 0;
    frameIndex_ = 0;
    resetRequested_ = true;
    std::printf("[nrd] initialised REBLUR_DIFFUSE_SPECULAR + SIGMA_SHADOW "
                "(antiFirefly=%d, dt=per-frame)\n", 1);
    return true;
}

void NrdVkDenoiser::destroyPools() {
    auto destroyPool = [&](std::vector<PoolImage>& pool) {
        for (PoolImage& image : pool) {
            if (image.view != VK_NULL_HANDLE) {
                vkDestroyImageView(device_, image.view, nullptr);
            }
            if (image.image != VK_NULL_HANDLE) {
                vmaDestroyImage(allocator_, image.image, image.allocation);
            }
        }
        pool.clear();
    };
    if (device_ == VK_NULL_HANDLE) {
        return;
    }
    destroyPool(permanentPool_);
    destroyPool(transientPool_);
}

void NrdVkDenoiser::destroyArena() {
    if (device_ == VK_NULL_HANDLE || allocator_ == VK_NULL_HANDLE) {
        return;
    }
    if (cbArena_ != VK_NULL_HANDLE) {
        vmaDestroyBuffer(allocator_, cbArena_, cbArenaAllocation_);
    }
    cbArena_ = VK_NULL_HANDLE;
    cbArenaAllocation_ = VK_NULL_HANDLE;
    cbArenaMapped_ = nullptr;
}

void NrdVkDenoiser::destroyPipelines() {
    if (device_ == VK_NULL_HANDLE) {
        return;
    }
    for (Pipeline& pipeline : pipelines_) {
        if (pipeline.pipeline != VK_NULL_HANDLE) {
            vkDestroyPipeline(device_, pipeline.pipeline, nullptr);
        }
        if (pipeline.layout != VK_NULL_HANDLE) {
            vkDestroyPipelineLayout(device_, pipeline.layout, nullptr);
        }
        if (pipeline.set0Layout != VK_NULL_HANDLE) {
            vkDestroyDescriptorSetLayout(device_, pipeline.set0Layout, nullptr);
        }
    }
    pipelines_.clear();
    if (set1Layout_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorSetLayout(device_, set1Layout_, nullptr);
        set1Layout_ = VK_NULL_HANDLE;
    }
}

void NrdVkDenoiser::shutdown() {
    if (instance_ != nullptr) {
        nrd::DestroyInstance(*instance_);
        instance_ = nullptr;
    }
    if (device_ == VK_NULL_HANDLE) {
        return;
    }
    destroyPools();
    destroyPipelines();
    if (descriptorPool_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorPool(device_, descriptorPool_, nullptr);
        descriptorPool_ = VK_NULL_HANDLE;
    }
    if (nearestSampler_ != VK_NULL_HANDLE) {
        vkDestroySampler(device_, nearestSampler_, nullptr);
        nearestSampler_ = VK_NULL_HANDLE;
    }
    if (linearSampler_ != VK_NULL_HANDLE) {
        vkDestroySampler(device_, linearSampler_, nullptr);
        linearSampler_ = VK_NULL_HANDLE;
    }
    destroyArena();
    initialized_ = false;
    width_ = 0;
    height_ = 0;
    frameIndex_ = 0;
    device_ = VK_NULL_HANDLE;
    allocator_ = VK_NULL_HANDLE;
    queue_ = VK_NULL_HANDLE;
}

bool NrdVkDenoiser::resize(uint32_t width, uint32_t height) {
    if (!initialized_ || instance_ == nullptr || width == 0 || height == 0) {
        return false;
    }
    if (width == width_ && height == height_) {
        return true;
    }
    destroyPools();
    const nrd::InstanceDesc* instDesc = nrd::GetInstanceDesc(*instance_);
    auto createPool = [&](const nrd::TextureDesc* descs, uint32_t count, std::vector<PoolImage>& out) -> bool {
        out.resize(count);
        for (uint32_t i = 0; i < count; ++i) {
            const nrd::TextureDesc& desc = descs[i];
            const VkFormat format = vkFormatFromNrd(desc.format);
            if (format == VK_FORMAT_UNDEFINED) {
                setError("unsupported NRD pool format " + std::to_string(static_cast<uint32_t>(desc.format)));
                return false;
            }
            const uint32_t ds = std::max<uint32_t>(desc.downsampleFactor, 1);
            const uint32_t w = std::max(1u, (width + ds - 1) / ds);
            const uint32_t h = std::max(1u, (height + ds - 1) / ds);
            VkImageCreateInfo imageInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
            imageInfo.imageType = VK_IMAGE_TYPE_2D;
            imageInfo.format = format;
            imageInfo.extent = {w, h, 1};
            imageInfo.mipLevels = 1;
            imageInfo.arrayLayers = 1;
            imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
            imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
            imageInfo.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT;
            imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
            imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            VmaAllocationCreateInfo allocInfo{};
            allocInfo.usage = VMA_MEMORY_USAGE_AUTO;
            allocInfo.requiredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
            VkResult result = vmaCreateImage(allocator_, &imageInfo, &allocInfo,
                &out[i].image, &out[i].allocation, nullptr);
            if (result != VK_SUCCESS) {
                setError("vmaCreateImage (NRD pool) failed", result);
                return false;
            }
            VkImageViewCreateInfo viewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
            viewInfo.image = out[i].image;
            viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
            viewInfo.format = format;
            viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            result = vkCreateImageView(device_, &viewInfo, nullptr, &out[i].view);
            if (result != VK_SUCCESS) {
                setError("vkCreateImageView (NRD pool) failed", result);
                return false;
            }
        }
        return true;
    };
    if (!createPool(instDesc->permanentPool, instDesc->permanentPoolSize, permanentPool_) ||
        !createPool(instDesc->transientPool, instDesc->transientPoolSize, transientPool_)) {
        destroyPools();
        return false;
    }
    uint64_t poolBytes = 0;
    auto sumPool = [&](const nrd::TextureDesc* descs, uint32_t count) {
        for (uint32_t i = 0; i < count; ++i) {
            const VkFormat format = vkFormatFromNrd(descs[i].format);
            const uint32_t ds = std::max<uint32_t>(descs[i].downsampleFactor, 1);
            const uint64_t w = std::max(1u, (width + ds - 1) / ds);
            const uint64_t h = std::max(1u, (height + ds - 1) / ds);
            poolBytes += w * h * vkFormatBytes(format);
        }
    };
    sumPool(instDesc->permanentPool, instDesc->permanentPoolSize);
    sumPool(instDesc->transientPool, instDesc->transientPoolSize);
    width_ = width;
    height_ = height;
    poolsNeedInit_ = true;
    resetRequested_ = true;
    std::printf("[nrd] pools resized for %ux%u (permanent %u, transient %u, %.2f MB)\n",
        width, height, instDesc->permanentPoolSize, instDesc->transientPoolSize,
        static_cast<double>(poolBytes) / (1024.0 * 1024.0));
    return true;
}

bool NrdVkDenoiser::beginFrame(const FrameParams& params) {
    if (!initialized_ || instance_ == nullptr) {
        return false;
    }
    if (params.width != width_ || params.height != height_) {
        if (!resize(params.width, params.height)) {
            return false;
        }
    }
    const VkResult resetResult = vkResetDescriptorPool(device_, descriptorPool_, 0);
    if (resetResult != VK_SUCCESS) {
        setError("vkResetDescriptorPool (NRD) failed", resetResult);
        return false;
    }
    nextSlot_ = 0;
    current_ = params;

    nrd::CommonSettings common{};
    std::memcpy(common.viewToClipMatrix, params.viewToClip, sizeof(common.viewToClipMatrix));
    std::memcpy(common.viewToClipMatrixPrev, params.prevViewToClip, sizeof(common.viewToClipMatrixPrev));
    std::memcpy(common.worldToViewMatrix, params.worldToView, sizeof(common.worldToViewMatrix));
    std::memcpy(common.worldToViewMatrixPrev, params.prevWorldToView, sizeof(common.worldToViewMatrixPrev));
    common.motionVectorScale[0] = 1.0f;
    common.motionVectorScale[1] = 1.0f;
    common.motionVectorScale[2] = 1.0f;
    common.motionVectorBias[0] = 0.0f;
    common.motionVectorBias[1] = 0.0f;
    common.motionVectorBias[2] = 0.0f;
    common.cameraJitter[0] = params.cameraJitter[0];
    common.cameraJitter[1] = params.cameraJitter[1];
    common.cameraJitterPrev[0] = params.cameraJitterPrev[0];
    common.cameraJitterPrev[1] = params.cameraJitterPrev[1];
    common.resourceSize[0] = static_cast<uint16_t>(params.width);
    common.resourceSize[1] = static_cast<uint16_t>(params.height);
    common.resourceSizePrev[0] = static_cast<uint16_t>(params.width);
    common.resourceSizePrev[1] = static_cast<uint16_t>(params.height);
    common.rectSize[0] = static_cast<uint16_t>(params.width);
    common.rectSize[1] = static_cast<uint16_t>(params.height);
    common.rectSizePrev[0] = static_cast<uint16_t>(params.width);
    common.rectSizePrev[1] = static_cast<uint16_t>(params.height);
    common.inputRectOrigin[0] = 0;
    common.inputRectOrigin[1] = 0;
    common.outputRectOrigin[0] = 0;
    common.outputRectOrigin[1] = 0;
    common.viewZScale = 1.0f;
    common.timeDeltaBetweenFrames = std::max(params.timeDeltaSeconds, 1e-4f);
    common.denoisingRange = 500000.0f;
    common.disocclusionThreshold = 0.01f;
    common.disocclusionThresholdAlternate = 0.05f;
    common.frameIndex = frameIndex_;
    common.accumulationMode = resetRequested_ ? (frameIndex_ == 0 ? nrd::AccumulationMode::CLEAR_AND_RESTART
                                                                   : nrd::AccumulationMode::RESTART)
                                              : nrd::AccumulationMode::CONTINUE;
    common.isMotionVectorInWorldSpace = false;
    common.isHistoryConfidenceAvailable = false;
    common.isDisocclusionThresholdMixAvailable = false;
    common.enableValidation = false;
    common.splitScreen = 0.0f;
    common.debug = 0.0f;
    const nrd::Result commonResult = nrd::SetCommonSettings(*instance_, common);
    if (commonResult != nrd::Result::SUCCESS) {
        setError("SetCommonSettings failed (check matrices/viewZ sign)");
        return false;
    }

    nrd::ReblurSettings reblur{};
    reblur.enableAntiFirefly = true;
    const nrd::Result reblurResult = nrd::SetDenoiserSettings(*instance_, kReblurIdentifier, &reblur);
    if (reblurResult != nrd::Result::SUCCESS) {
        setError("SetDenoiserSettings (REBLUR) failed");
        return false;
    }
    nrd::SigmaSettings sigma{};
    sigma.lightDirection[0] = params.lightDir[0];
    sigma.lightDirection[1] = params.lightDir[1];
    sigma.lightDirection[2] = params.lightDir[2];
    const nrd::Result sigmaResult = nrd::SetDenoiserSettings(*instance_, kSigmaIdentifier, &sigma);
    if (sigmaResult != nrd::Result::SUCCESS) {
        setError("SetDenoiserSettings (SIGMA) failed");
        return false;
    }

    resetRequested_ = false;
    ++frameIndex_;
    return true;
}

bool NrdVkDenoiser::recordGroup(VkCommandBuffer cmd, uint32_t identifier) {
    if (!initialized_ || instance_ == nullptr) {
        return false;
    }
    if (poolsNeedInit_) {
        std::vector<VkImageMemoryBarrier> barriers;
        barriers.reserve(permanentPool_.size() + transientPool_.size());
        auto addPool = [&](std::vector<PoolImage>& pool) {
            for (const PoolImage& image : pool) {
                VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
                b.srcAccessMask = 0;
                b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
                b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
                b.newLayout = VK_IMAGE_LAYOUT_GENERAL;
                b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                b.image = image.image;
                b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
                barriers.push_back(b);
            }
        };
        addPool(permanentPool_);
        addPool(transientPool_);
        if (!barriers.empty()) {
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, nullptr, 0, nullptr,
                static_cast<uint32_t>(barriers.size()), barriers.data());
        }
        poolsNeedInit_ = false;
    }

    const nrd::DispatchDesc* descs = nullptr;
    uint32_t descCount = 0;
    const nrd::Result dispatchResult = nrd::GetComputeDispatches(*instance_, &identifier, 1, descs, descCount);
    if (dispatchResult != nrd::Result::SUCCESS) {
        setError("GetComputeDispatches failed");
        return false;
    }
    const nrd::InstanceDesc* instDesc = nrd::GetInstanceDesc(*instance_);
    for (uint32_t di = 0; di < descCount; ++di) {
        const nrd::DispatchDesc& dispatch = descs[di];
        if (dispatch.pipelineIndex >= pipelines_.size()) {
            setError("dispatch pipeline index out of range");
            return false;
        }
        if (nextSlot_ >= maxSlots_) {
            setError("NRD constant arena slots exhausted");
            return false;
        }
        const Pipeline& pipeline = pipelines_[dispatch.pipelineIndex];

        // Stage constants.
        const VkDeviceSize cbOffset = static_cast<VkDeviceSize>(nextSlot_) * cbStride_;
        if (dispatch.constantBufferData != nullptr && dispatch.constantBufferDataSize > 0) {
            if (dispatch.constantBufferDataSize > cbStride_) {
                setError("NRD constant data exceeds arena stride");
                return false;
            }
            std::memcpy(cbArenaMapped_ + cbOffset, dispatch.constantBufferData,
                dispatch.constantBufferDataSize);
        }

        VkDescriptorSetLayout setLayouts[2] = {pipeline.set0Layout, set1Layout_};
        VkDescriptorSetAllocateInfo allocInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        allocInfo.descriptorPool = descriptorPool_;
        allocInfo.descriptorSetCount = 2;
        allocInfo.pSetLayouts = setLayouts;
        VkDescriptorSet sets[2] = {VK_NULL_HANDLE, VK_NULL_HANDLE};
        const VkResult allocResult = vkAllocateDescriptorSets(device_, &allocInfo, sets);
        if (allocResult != VK_SUCCESS) {
            setError("vkAllocateDescriptorSets (NRD) failed", allocResult);
            return false;
        }

        std::vector<VkDescriptorImageInfo> imageInfos;
        imageInfos.reserve(dispatch.resourcesNum + samplersNum_);
        std::vector<VkDescriptorBufferInfo> bufferInfos(1);
        std::vector<VkWriteDescriptorSet> writes;
        writes.reserve(dispatch.resourcesNum + samplersNum_ + 1);

        auto resolveView = [&](const nrd::ResourceDesc& resource, VkImageLayout& layout) -> VkImageView {
            switch (resource.type) {
                case nrd::ResourceType::PERMANENT_POOL:
                    layout = VK_IMAGE_LAYOUT_GENERAL;
                    return (resource.indexInPool < permanentPool_.size())
                        ? permanentPool_[resource.indexInPool].view : VK_NULL_HANDLE;
                case nrd::ResourceType::TRANSIENT_POOL:
                    layout = VK_IMAGE_LAYOUT_GENERAL;
                    return (resource.indexInPool < transientPool_.size())
                        ? transientPool_[resource.indexInPool].view : VK_NULL_HANDLE;
                case nrd::ResourceType::IN_MV:
                    layout = current_.motionLayout;
                    return current_.motionView;
                case nrd::ResourceType::IN_NORMAL_ROUGHNESS:
                    layout = current_.normalRoughLayout;
                    return current_.normalRoughView;
                case nrd::ResourceType::IN_VIEWZ:
                    layout = current_.viewZLayout;
                    return current_.viewZView;
                case nrd::ResourceType::IN_DIFF_RADIANCE_HITDIST:
                    layout = VK_IMAGE_LAYOUT_GENERAL;
                    return current_.diffInputView;
                case nrd::ResourceType::IN_SPEC_RADIANCE_HITDIST:
                    layout = VK_IMAGE_LAYOUT_GENERAL;
                    return current_.specInputView;
                case nrd::ResourceType::IN_PENUMBRA:
                    layout = VK_IMAGE_LAYOUT_GENERAL;
                    return current_.penumbraView;
                case nrd::ResourceType::OUT_DIFF_RADIANCE_HITDIST:
                    layout = VK_IMAGE_LAYOUT_GENERAL;
                    return current_.diffOutView;
                case nrd::ResourceType::OUT_SPEC_RADIANCE_HITDIST:
                    layout = VK_IMAGE_LAYOUT_GENERAL;
                    return current_.specOutView;
                case nrd::ResourceType::OUT_SHADOW_TRANSLUCENCY:
                    layout = VK_IMAGE_LAYOUT_GENERAL;
                    return current_.shadowOutView;
                default:
                    layout = VK_IMAGE_LAYOUT_GENERAL;
                    return VK_NULL_HANDLE;
            }
        };

        uint32_t textureIndex = 0;
        uint32_t storageIndex = 0;
        for (uint32_t ri = 0; ri < dispatch.resourcesNum; ++ri) {
            const nrd::ResourceDesc& resource = dispatch.resources[ri];
            VkImageLayout layout = VK_IMAGE_LAYOUT_GENERAL;
            const VkImageView view = resolveView(resource, layout);
            if (view == VK_NULL_HANDLE) {
                setError("NRD dispatch references unsupported resource type " +
                    std::to_string(static_cast<uint32_t>(resource.type)));
                return false;
            }
            VkDescriptorImageInfo info{};
            info.sampler = VK_NULL_HANDLE;
            info.imageView = view;
            info.imageLayout = layout;
            imageInfos.push_back(info);
            const bool isTexture = resource.descriptorType == nrd::DescriptorType::TEXTURE;
            if (!isTexture) {
                layout = VK_IMAGE_LAYOUT_GENERAL;
                imageInfos.back().imageLayout = layout;
            }
            VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            write.dstSet = sets[0];
            write.dstBinding = isTexture ? (textureOffset_ + textureIndex++) : (storageOffset_ + storageIndex++);
            write.descriptorCount = 1;
            write.descriptorType = isTexture ? VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE
                                             : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
            write.pImageInfo = &imageInfos.back();
            writes.push_back(write);
        }

        // Samplers (set 1).
        for (uint32_t s = 0; s < samplersNum_ && s < instDesc->samplersNum; ++s) {
            VkDescriptorImageInfo info{};
            info.sampler = (instDesc->samplers[s] == nrd::Sampler::NEAREST_CLAMP)
                ? nearestSampler_ : linearSampler_;
            info.imageView = VK_NULL_HANDLE;
            info.imageLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            imageInfos.push_back(info);
            VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            write.dstSet = sets[1];
            write.dstBinding = samplerOffset_ + s;
            write.descriptorCount = 1;
            write.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
            write.pImageInfo = &imageInfos.back();
            writes.push_back(write);
        }
        // Constant buffer (set 1).
        if (pipeline.hasConstantData) {
            bufferInfos[0].buffer = cbArena_;
            bufferInfos[0].offset = cbOffset;
            bufferInfos[0].range = std::max<VkDeviceSize>(dispatch.constantBufferDataSize, 16);
            VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            write.dstSet = sets[1];
            write.dstBinding = constantBufferOffset_;
            write.descriptorCount = 1;
            write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            write.pBufferInfo = &bufferInfos[0];
            writes.push_back(write);
        }
        // Ensure pointers are valid: imageInfos reserved exact upper bound above.
        vkUpdateDescriptorSets(device_, static_cast<uint32_t>(writes.size()), writes.data(), 0, nullptr);

        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline.pipeline);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline.layout,
            0, 2, sets, 0, nullptr);
        vkCmdDispatch(cmd, dispatch.gridWidth, dispatch.gridHeight, 1);

        VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        barrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &barrier, 0, nullptr, 0, nullptr);
        ++nextSlot_;
    }
    return true;
}
