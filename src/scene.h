#pragma once

#include <vulkan/vulkan.h>

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

class Bindless;
struct RiggedModel;

struct Vertex {
    float position[3];
    float normal[3];
    float uv[2];
};
static_assert(sizeof(Vertex) == 32, "Vertex must match the pipeline input layout");

// Matches GpuMaterial in shaders/pbr.frag.glsl (std430 storage buffer).
struct GpuMaterial {
    glm::vec4 baseColorFactor{1.0f, 1.0f, 1.0f, 1.0f};
    glm::vec4 emissiveFactor{0.0f, 0.0f, 0.0f, 0.0f}; // rgb = factor * emissiveStrength
    float metallicFactor = 1.0f;
    float roughnessFactor = 1.0f;
    uint32_t baseColorTexture = 0;
    uint32_t metallicRoughnessTexture = 0;
    uint32_t normalTexture = 0;
    uint32_t occlusionTexture = 0;
    uint32_t emissiveTexture = 0;
    uint32_t reserved = 0;
    uint32_t heightTexture = 0xFFFFFFFFu; // UINT32_MAX = no authored heightmap
    uint32_t pad1 = 0;
    uint32_t pad2 = 0;
    uint32_t pad3 = 0;
    // Second triplanar layer (steep slopes / carved cave rock); unused unless pad1 bit 0 set.
    uint32_t altBaseColorTexture = 0xFFFFFFFFu;
    uint32_t altMetallicRoughnessTexture = 0xFFFFFFFFu;
    uint32_t altNormalTexture = 0xFFFFFFFFu;
    uint32_t altOcclusionTexture = 0xFFFFFFFFu;
    uint32_t altHeightTexture = 0xFFFFFFFFu;
    // Layers 3 and 4 for the height-blended SDF terrain (cobble/strata rock).
    uint32_t alt2BaseColorTexture = 0xFFFFFFFFu;
    uint32_t alt2MetallicRoughnessTexture = 0xFFFFFFFFu;
    uint32_t alt2NormalTexture = 0xFFFFFFFFu;
    uint32_t alt2OcclusionTexture = 0xFFFFFFFFu;
    uint32_t alt2HeightTexture = 0xFFFFFFFFu;
    uint32_t alt3BaseColorTexture = 0xFFFFFFFFu;
    uint32_t alt3MetallicRoughnessTexture = 0xFFFFFFFFu;
    uint32_t alt3NormalTexture = 0xFFFFFFFFu;
    uint32_t alt3OcclusionTexture = 0xFFFFFFFFu;
    uint32_t alt3HeightTexture = 0xFFFFFFFFu;
    // E22 texture density view: base-colour texture width in texels (0 = unknown).
    uint32_t pad4 = 0;
};
static_assert(sizeof(GpuMaterial) == 144, "GpuMaterial must match std430 layout in pbr.frag.glsl");
static_assert(offsetof(GpuMaterial, metallicFactor) == 32, "GpuMaterial offset parity");
static_assert(offsetof(GpuMaterial, baseColorTexture) == 40, "GpuMaterial offset parity");
static_assert(offsetof(GpuMaterial, reserved) == 60, "GpuMaterial offset parity");
static_assert(offsetof(GpuMaterial, heightTexture) == 64, "GpuMaterial offset parity");
static_assert(offsetof(GpuMaterial, altBaseColorTexture) == 80, "GpuMaterial offset parity");

struct ScenePrimitive {
    uint32_t firstIndex = 0;
    uint32_t indexCount = 0;
    uint32_t materialIndex = 0;
    glm::mat4 model{1.0f};
};

struct DefaultTextures {
    uint32_t whiteSrgb = UINT32_MAX;
    uint32_t whiteLinear = UINT32_MAX;
    uint32_t flatNormal = UINT32_MAX;
    uint32_t waterNormal = UINT32_MAX;
    uint32_t bannerAlbedo = UINT32_MAX; // L6b procedural heraldic banner cloth
    uint32_t ropeAlbedo = UINT32_MAX;   // L6b procedural hemp rope strands
    uint32_t decalAlbedo[6] = {UINT32_MAX, UINT32_MAX, UINT32_MAX, UINT32_MAX, UINT32_MAX, UINT32_MAX}; // E21 manual decals
    uint32_t chartAlbedo = UINT32_MAX; // E22 fidelity colour chart texture
    float maxAnisotropy = 1.0f;
};

struct SceneData {
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    std::vector<GpuMaterial> materials;
    std::vector<ScenePrimitive> primitives;
    std::vector<VkSampler> samplers;
    glm::vec3 boundsMin{0.0f};
    glm::vec3 boundsMax{0.0f};
};

// Loads a .gltf/.glb file, uploads textures through the bindless heap and
// fills `scene` with one merged vertex/index buffer plus material list.
bool loadGltfScene(const std::string& path, VkDevice device, Bindless& bindless,
                   const DefaultTextures& defaults, SceneData& scene, std::string& error);

// Runtime prop/model loader: same glTF path as Sponza, but textures are
// decoded in parallel, box-downsampled to maxTextureSize (sRGB-aware for
// colour, vector re-normalised for normals with optional green flip) and
// uploaded through one batched bindless submit. Vertices are merged across all
// nodes with per-triangle material indices preserved.
struct GltfPropLoadOptions {
    uint32_t maxTextureSize = 2048; // 0 = no cap
    bool flipNormalY = false;
    bool logVerbose = true;
    // Decimation budget per unique imported mesh (0 = keep source topology).
    // Applied with meshoptimizer simplify for single-material meshes only.
    uint32_t maxTriangles = 0;
    // Directory with generated material height maps (house/<key>_height.png).
    // Empty disables the lookup.
    std::string heightMapDir;
    // Persistent sampler owned by the caller (e.g. Bindless default sampler).
    // When set, all prop textures reuse it instead of creating per-load
    // samplers that would outlive the loader.
    VkSampler sharedDefaultSampler = VK_NULL_HANDLE;
    // Rigged model capture: parse glTF skins + animation clips and store
    // per-vertex joint indices/weights alongside the mesh for CPU skinning.
    bool captureRig = false;
    // Shift the mesh so its feet rest on y=0 and its bbox is centred on XZ
    // (used for rigged actors/animals; default keeps bbox centring).
    bool groundOrigin = false;
    // Keep the glTF coordinates untouched (no per-model re-centring). Modular
    // character parts share one exported frame with their owner body so the
    // engine can skin them with the owner's pose matrices.
    bool keepOrigin = false;
};

struct GltfPropMesh {
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    std::vector<uint32_t> triangleMaterials;
    std::vector<GpuMaterial> materials;
    std::vector<std::string> materialNames; // parallel to materials (glTF names)
    glm::vec3 boundsMin{0.0f};
    glm::vec3 boundsMax{0.0f};
    uint32_t uploadedTextures = 0;
    uint64_t textureVramBytes = 0;
    uint32_t sourceTriangles = 0;
    // Rig data captured when GltfPropLoadOptions::captureRig is set.
    std::shared_ptr<RiggedModel> rig;
    glm::vec3 centerOffset{0.0f};
};

bool loadGltfPropMesh(const std::string& path, VkDevice device, Bindless& bindless,
                      const DefaultTextures& defaults, const GltfPropLoadOptions& options,
                      GltfPropMesh& out, std::string& error);

// Loads a single image file (.jpg/.png/.tga) into the bindless heap. Images
// larger than maxSize (longest edge) are box-downsampled on the CPU: sRGB-aware
// filtering for colour maps, linear averaging for data maps, and vector
// re-normalisation for normal maps (with optional green-channel flip so the
// source handedness matches the engine tangent basis). Mipmaps are generated
// on the GPU by Bindless::addTexture.
struct TextureFileLoadOptions {
    bool srgb = false;
    bool isNormal = false;
    bool flipNormalY = false;
    // Single-channel grayscale data (height maps): upload as BC4 (R) instead of
    // uncompressed RGBA8 so the POM ray march samples 8x less bandwith per tap.
    bool dataBc4 = false;
    uint32_t maxSize = 2048; // 0 = no cap; clamped by caller to 512..4096
};

struct TextureFileLoadInfo {
    uint32_t srcWidth = 0;
    uint32_t srcHeight = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t mipCount = 0;
    uint64_t vramBytes = 0;
    bool downsampled = false;
};

// CPU half of the texture loader: decode, optional box downsample (sRGB-aware
// for colour, vector re-normalised for normal maps) and green-channel flip.
// `outRgba` receives the final RGBA8 pixels ready for bindless upload.
bool decodeTextureFile(const std::string& path, const TextureFileLoadOptions& options,
                       std::vector<uint8_t>& outRgba, TextureFileLoadInfo& info,
                       std::string& error, double* decodeMs = nullptr,
                       double* downsampleMs = nullptr);

// Returns the bindless slot index, or UINT32_MAX on failure (error filled in).
uint32_t loadTextureFile(const std::string& path, Bindless& bindless, VkSampler sampler,
                         const TextureFileLoadOptions& options, TextureFileLoadInfo& info,
                         std::string& error);
