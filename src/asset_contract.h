#pragma once

#include "scene.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

struct RiggedModel;

// Thin Asset & Scene Data Contract for Slice 3.
// Unifies procedural SDF chunks, Sponza meshes, sandbox primitive props and
// future imported modular pieces behind one AssetID / MeshHandle registry.

using AssetID = uint32_t;
using MeshHandle = uint32_t;
constexpr AssetID kInvalidAssetId = 0u;
constexpr MeshHandle kInvalidMeshHandle = 0u;

enum class ColliderType {
    Box,
    Capsule,
    Convex,
    Mesh,
    NodeCol,
};

struct AssetMeta {
    ColliderType colliderType = ColliderType::Box;
    float mass = 1.0f;
    float friction = 0.5f;
    float restitution = 0.1f;
    bool destructible = false;
    float snapGridMeters = 0.5f;
    std::string supportTag = "ground";
    int maxTriangles = 0; // optional per-asset decimation budget (0 = renderer default)
    int maxTextureSize = 0; // optional per-asset texture size (0 = the setting for all)
    std::string breakStageAssetId;
    // Step 11: rigged glTF actors (animals / MakeHuman characters).
    bool rigged = false;
    bool proceduralHumanoid = false;
    std::string animIdle;
    std::string animWalk;
    std::string animRun;
    std::string animEat;
    // False: use the procedural humanoid cycles only (rigs whose bone rest frames
    // are not compatible with the retargeted clip library, e.g. UE-style exports).
    bool animLibrary = true;
    // Material extras consumed by the renderer/material pipeline.
    float porosity = 0.0f;
    float pomScaleOverride = -1.0f;
    bool isFoliageOrFabric = false;
    // Normal-map handedness for this asset's tangent-space maps. True = source
    // uses OpenGL (+Y) and must be flipped for the engine's +V tangent basis;
    // false = DirectX-style maps are uploaded untouched (e.g. horse pack).
    bool normalFlipY = true;
    // Phase 4: explicit stable asset id for external building kit folders.
    AssetID stableAssetId = kInvalidAssetId;
    // Pre-sliced structure chunks (sliced_<scan>_cXX): the scan id groups the
    // chunks into one destructible bond graph and `grounded` marks anchors.
    std::string slicedScanId;
    int slicedChunkIndex = -1;
    int slicedTier = 0;
    bool grounded = false;
    // Character creation: modular part labels. `character` names the owner model
    // (e.g. "dwarf"); a piece with supportTag "character_part" shares the owner's
    // rig and is spawned as an attached skinned instance driven by the owner pose.
    std::string character;
    std::string partCategory; // "hair" | "armor" | "weapon" | "tattoo"
    std::string equipSlot;    // head|shoulders|chest|hands|legs|feet|waist|back
    std::string itemId;       // inventory / equip item id (e.g. "dwarf_belt")
    std::string displayName;
    bool defaultEquipped = false;
    int partTriangles = 0;    // display only (exported piece size)
    // A plain model without a skeleton that can be worn ("equip": {...}). It is fitted to the
    // wearer's body and bound to it when the character is made.
    bool wearable = false;
    float equipYaw = 0.0f;    // degrees, when the model does not face +Z
    float equipSize = 1.0f;   // on top of the fitted size
    float equipLift = 0.0f;   // metres up, on top of the fitted place
    bool isCharacterPart() const { return supportTag == "character_part" && !character.empty(); }
};

const char* colliderTypeName(ColliderType type);
ColliderType parseColliderType(const std::string& text);
bool loadAssetMeta(const std::string& path, AssetMeta& out, std::string& error);

// Context-aware worldgen classification helpers (shared by the World Builder and
// the terrain-conform rules in the renderer). All matching is lowercase and
// name-based so newly imported CC0 packs classify without extra metadata.
enum class AssetPlacementClass {
    Unclassified,
    LoosePart,      // single modular kit piece (wall/door/roof block) - never scattered
    Prefab,         // complete building/ruin/scan assembly
    IndoorProp,     // furniture/food - only inside structures, never on hills
    OutdoorProp,    // barrels/carts/lanterns/tools - only near a structure/courtyard
    Flora,          // trees/bushes/ferns/grass tufts
    Rock,           // boulders/rocks/cliff chunks
    Fauna,
    Character,      // rigged MakeHuman actors (players / NPCs)
};
AssetPlacementClass classifyAssetForWorldgen(const std::string& name, const AssetMeta& meta);
bool assetIsLooseBuildingPart(const std::string& name);
bool assetIsPrefabStructure(const std::string& name);
bool assetIsTreeFlora(const std::string& name);

// ---- Phase 1: logical 6-tier ordering over the Poly Haven 4K texture sets ----
// Tier 1 Soil (7), Tier 2 Rock (8), Tier 3 Paving (11), Tier 4 Masonry (8),
// Tier 5 Roofing (6), Tier 6 Timber (1). Each tier carries porosity / POM /
// wetness-gain defaults used by terrain and kit materials.
enum class TextureTier : int { Soil = 1, Rock = 2, Paving = 3, Masonry = 4, Roofing = 5, Timber = 6 };
struct TextureTierInfo {
    TextureTier tier = TextureTier::Soil;
    const char* name = "Soil";
    float porosity = 0.90f;   // wet-albedo darkening response (0..1)
    float pomScale = 0.022f;  // default POM depth multiplier
    float wetnessGain = 1.0f; // roughness lowering gain on rain
};
const char* textureTierName(TextureTier tier);
TextureTierInfo textureSetTierInfo(const std::string& setName);
std::vector<std::string> sortTextureSetsByTier(const std::vector<std::string>& names);

struct MeshAsset {
    MeshHandle handle = kInvalidMeshHandle;
    std::string name;
    std::string sourcePath;
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    glm::vec3 boundsMin{0.0f};
    glm::vec3 boundsMax{0.0f};
    glm::vec3 centerOffset{0.0f};
    uint32_t materialIndex = 0;
    // Optional per-triangle material indices; empty = uniform materialIndex.
    std::vector<uint32_t> triangleMaterials;
    // Key used by AccelStructManager; one BLAS per unique static mesh.
    uint32_t blasKey = 0;
    // Bumped by AssetRegistry::findMeshMutable so the renderer can tell which resident
    // copies in the shared vertex/index buffers are out of date.
    uint32_t revision = 1;
};

constexpr AssetID kFirstRuntimeAsset = 0x40000000u;

struct AssetRecord {
    AssetID id = kInvalidAssetId;
    std::string name;
    MeshHandle mesh = kInvalidMeshHandle;
    AssetMeta meta;
    std::string sidecarPath;
    bool runtime = false; // made while playing (broken pieces): never listed, never saved
};

class AssetRegistry {
public:
    MeshHandle addMesh(const std::string& name, std::vector<Vertex> vertices,
                       std::vector<uint32_t> indices, uint32_t materialIndex,
                       const std::string& sourcePath);
    // Assets made while playing. Their ids start at kFirstRuntimeAsset and are not saved.
    AssetID addRuntimeAsset(const std::string& name, MeshHandle mesh, const AssetMeta& meta);
    AssetRecord* findAssetMutable(AssetID id);
    AssetID addAsset(AssetID requestedId, const std::string& name, MeshHandle mesh,
                     const AssetMeta& meta, const std::string& sidecarPath);

    const MeshAsset* findMesh(MeshHandle handle) const;
    const AssetRecord* findAsset(AssetID id) const;
    MeshAsset* findMeshMutable(MeshHandle handle);

    const std::vector<MeshAsset>& meshes() const { return meshes_; }
    const std::vector<AssetRecord>& assets() const { return assets_; }
    size_t meshCount() const { return meshes_.size(); }
    size_t assetCount() const { return assets_.size(); }

private:
    std::vector<MeshAsset> meshes_;
    std::vector<AssetRecord> assets_;
    AssetID nextRuntimeAsset_ = kFirstRuntimeAsset;
    // O(1) lookup indices (assets/meshes are append-only).
    std::unordered_map<MeshHandle, size_t> meshIndex_;
    std::unordered_map<AssetID, size_t> assetIndex_;
    MeshHandle nextMesh_ = 1u;
    AssetID nextAsset_ = 1000u;
};

// Runtime CSG edit description stored in the scene manifest.
enum class CsgOpType {
    CarveSphere,
    AddSphere,
    CarveBox,
    FlattenPad,
    PaintLayer, // terrain biome layer paint dab (no geometry change)
};

struct CsgOp {
    CsgOpType type = CsgOpType::CarveSphere;
    glm::vec3 center{0.0f};
    float radius = 0.0f;
    glm::vec3 bmin{0.0f};
    glm::vec3 bmax{0.0f};
    int layer = 0;        // PaintLayer: 0..3 biome layer index
    float strength = 1.0f; // PaintLayer: blend strength
};

struct ManifestInstance {
    uint64_t persistentId = 0;
    AssetID assetId = kInvalidAssetId;
    glm::mat4 transform{1.0f};
    glm::vec3 linearVelocity{0.0f};
    glm::vec3 angularVelocity{0.0f};
    bool awake = true;
    bool sleeping = false;
    bool anchored = false;
    int materialOverrideId = -1;
    // E13 fracture editor per-body settings (defaults omitted from manifests).
    int fractureMaterial = -1;
    float fractureDensity = 1.0f;
    uint32_t fractureSeed = 0;
    uint64_t fractureLockBits = 0;
    std::string fractureStrongHex; // one hex byte per chunk cell (01 = stronger)
    std::string fractureDenseHex;  // one char per chunk cell ('1' = dense split)
    // Localized destruction bond state for this instance's chunk graph:
    // comma-separated "<neighborPersistentIdHex>:<hpPercentHex>" entries (00 = broken),
    // written only for non-default bonds where this instance id is the lower endpoint.
    // Empty for intact structures so existing manifests stay byte-identical.
    std::string destructBondsHex;
    std::string breakRecipe; // how this piece was broken out of its asset (breakage.cpp)
    float damage = 0.0f;
    int health = -1;
    bool lightExtinguished = false;
    std::string customName;
    std::string group;
    uint64_t prefabSourceId = 0;
    bool locked = false;
    // Light source properties (E12): 0 point, 1 spot, 2 fire. Zero/false defaults
    // keep existing manifests byte-identical when no light settings were edited.
    int lightType = 0;
    float lightLumens = 0.0f;
    float lightKelvin = 0.0f;
    float lightRadius = 0.0f;
    float lightConeDeg = 0.0f;
    float lightFlicker = -1.0f;
    bool lightCastShadow = true;
    // IES photometric web index (0 = none, 1..8 = profile slot loaded at startup).
    int lightIesProfile = 0;
    // E21 manual decal tile: owner body persistent id (0 = not a decal tile,
    // 0xFFFFFFFFFFFFFFFF = terrain/world) so the tile follows its owner/chunk.
    uint64_t decalOwnerPid = 0;
};

struct CustomAssetDecl {
    AssetID assetId = kInvalidAssetId;
    std::string sourcePath;
    std::string metaPath;
    float unitScale = 1.0f;
};

struct MaterialOverride {
    std::string target;
    std::string albedo;
    std::string normal;
    std::string roughness;
    std::string metallic;
    std::string height;
    float pomScale = -1.0f;
    float porosity = -1.0f;
    float triplanarScale = -1.0f;
    bool isFoliageOrFabric = false;
};

struct PlayerPose {
    bool present = false;
    glm::vec3 position{0.0f};
    float yaw = 0.0f;
    float pitch = 0.0f;
    std::string mode = "fly";
};

// A road following the ground. Any floor asset can lend its material.
struct RoadDecl {
    std::string name;
    std::string surface;    // model folder that lends its material; empty or missing: surfaceAsset
    AssetID surfaceAsset = kInvalidAssetId;
    float width = 2.5f;     // metres
    float uvMeters = 2.5f;  // metres per texture repeat
    std::vector<glm::vec2> points; // control points, world x/z
};

// "Put this model about here": height, spacing and room come from the model and the ground
// when the scene loads. Models that are not installed are skipped.
struct DressingPart {
    std::string asset;       // e.g. the door of a house
    glm::vec3 offset{0.0f};  // from the middle of the main model, in its own units
    float yaw = 0.0f;
};

struct DressingDecl {
    std::string asset;       // folder name of the model
    glm::vec2 at{0.0f};      // world x/z
    glm::vec2 to{0.0f};      // with line: repeat end to end up to here
    bool line = false;
    float yaw = 0.0f;
    float scale = 1.0f;
    float height = 0.0f;     // > 0: scale to this many metres
    float sink = 0.02f;      // share of the height below the ground
    float lift = 0.0f;       // metres above the ground, for things resting on others
    float pitch = 0.0f;      // degrees, lean along its own length
    float middle = -1e6f;    // set: the middle of the model stands at this height (bridges, piers, things on floors)
    float above = 0.15f;     // lowest ground level allowed (keeps things out of water)
    bool solid = true;       // needs free room; plants and litter do not
    std::vector<DressingPart> parts; // placed with it, moving parts that are models of their own
};

// Somebody who lives in the scene (rules: people.h). The model may be left out or missing:
// one that fits the role is taken, and without any character models nobody is placed.
struct PersonDecl {
    std::string role = "villager"; // villager, guard, steward, bandit
    std::string model;
    std::string name;
    std::string about;             // who a steward is, for the language model
    glm::vec2 at{0.0f};
    float floor = -1e6f;           // height to look for the floor from; default: the terrain
    float yaw = 0.0f;              // degrees
    float roam = 6.0f;
    std::vector<glm::vec2> path;   // a round to walk
};

struct SceneManifest {
    int terrainSeed = 1337;
    glm::ivec3 chunkGridSize{6, 3, 6};
    int chunkSize = 32;
    float voxelSize = 0.5f;
    std::string terrainPreset = "valley_ridge";
    std::string heightmapPath;
    float heightmapMinY = -32.0f;
    float heightmapMaxY = 32.0f;
    std::vector<CsgOp> csgOps;
    std::vector<ManifestInstance> instances;
    std::vector<CustomAssetDecl> customAssets;
    std::vector<std::string> customTextures;
    std::vector<MaterialOverride> materialOverrides;
    std::vector<RoadDecl> roads;
    std::vector<DressingDecl> dressing;
    std::vector<PersonDecl> people;
    PlayerPose playerPose;
    bool hasEnvironment = false;
    std::string skyPath;
    std::string shoreTexture; // sand: takes the place of the dry-ground layer, on painted places only
    float sunElevation = 0.0f;
    float sunAzimuth = 0.0f;
    float wetness = 0.0f;
    float rainIntensity = 0.0f;
    float puddleAmount = 0.0f;
    float cloudCoverage = 0.0f;
    float cloudDensity = 0.0f;
    float fogDensity = 0.0f;
    // Optional scene look fields (defaults leave the global lighting.cfg values untouched).
    bool physicalSky = false;
    float fogStartDist = 18.0f;
    float sunIntensity = 0.0f; // <= 0 keeps the current sun intensity
    float volumetricDensity = 0.0f; // <= 0 keeps the current volumetric fog density
    std::string primaryGroundTexture; // empty keeps the current terrain base material
    float exposureKey = 0.0f; // <= 0 keeps the current auto-exposure key
};

bool saveSceneManifest(const std::string& path, const SceneManifest& manifest, std::string& error);
bool loadSceneManifest(const std::string& path, SceneManifest& manifest, std::string& error);
uint64_t sceneManifestHash(const SceneManifest& manifest);

// A runtime-imported glTF prop ready to be registered in the sandbox
// AssetRegistry (one shared BLAS per unique model, instanced via TLAS).
struct SandboxImportedModel {
    std::string name;
    std::string sourcePath;
    std::string metaPath;
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    std::vector<uint32_t> triangleMaterials;
    uint32_t materialIndex = 0;
    glm::vec3 boundsMin{0.0f};
    glm::vec3 boundsMax{0.0f};
    glm::vec3 centerOffset{0.0f};
    AssetMeta meta;
    AssetID assetIdHint = kInvalidAssetId; // stable registry id for pack imports
    // Step 11: shared rig data when the model was loaded as a rigged actor.
    std::shared_ptr<RiggedModel> rig;
};

// Deterministic primitive mesh generators for the sandbox props.
MeshAsset makeBoxMesh(uint32_t materialIndex);
MeshAsset makeSphereMesh(uint32_t materialIndex);
MeshAsset makeCapsuleMesh(uint32_t materialIndex);
MeshAsset makeMedievalPieceMesh(const std::string& name, uint32_t materialIndex);
MeshAsset makeChunkBoxMesh(uint32_t materialIndex, float sx, float sy, float sz,
    uint32_t interiorMaterialIndex = 0xFFFFFFFFu);

struct MedievalKitPiece {
    const char* name;
    uint32_t materialIndex;
    const char* materialName;
};
const std::vector<MedievalKitPiece>& medievalKitPieces();
// Writes a single-primitive binary glTF (GLB) from a generated MeshAsset so the
// asset cook can validate and cook procedural kit pieces like imported models.
bool writeMeshAssetGlb(const MeshAsset& mesh, const std::string& path, const std::string& materialName);
