#pragma once

// E21 manual decals: procedural decal textures (grime, scorch, moss, blood,
// cracks, puddle), tiled patch geometry (2x2 tiles so a decal splits and
// travels with fracture chunks), placement frames and budget eviction.
// Headless: no renderer or Vulkan dependency, unit-tested by decal_test.

#include <glm/glm.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace decal {

enum class Type : int {
    Grime = 0,
    Scorch = 1,
    Moss = 2,
    Blood = 3,
    Cracks = 4,
    Puddle = 5,
    Count = 6
};

constexpr int kTypeCount = 6;
constexpr int kTiles = 4;           // 2x2 tiles per decal placement
constexpr int kWrapVariants = 3;    // flat, medium, curved
constexpr int kTextureSize = 256;
constexpr int kMaxTiles = 128;      // fixed budget of tile bodies
constexpr int kSubdivisions = 4;    // grid per tile (curvature + smooth UVs)
constexpr uint64_t kWorldOwner = 0xFFFFFFFFFFFFFFFFull; // terrain / non-body owner
constexpr int kFirstMaterial = 26;  // scene material index for Grime; + type
constexpr uint32_t kFirstAssetId = 3110; // + wrapVariant * kTiles + tile

const char* typeName(Type type);
bool parseType(const std::string& text, Type& out); // name or 0..5

float wrapAmount(int variant);  // 0, 0.5, 1.0
int wrapVariant(float wrap);    // nearest variant 0..2
float alphaCutoff(Type type);   // visibility.frag alpha-test threshold

struct PatchVertex {
    float px, py, pz;
    float nx, ny, nz;
    float u, v;
};

// One tile of the unit patch in [-0.5, 0.5] x [-0.5, 0.5] local XY (normal +Z).
// Tile 0 = lower-left, 1 = lower-right, 2 = upper-left, 3 = upper-right; UVs
// cover the matching quarter of the decal texture. wrapVariant bends corner
// vertices below the surface so the patch tucks into walls/terrain edges.
void buildTilePatch(int wrapVariant, int tile, std::vector<PatchVertex>& verts,
                    std::vector<uint32_t>& indices);

// Procedural RGBA8 decal texture (alpha = shape mask).
void buildTexture(Type type, int size, std::vector<uint8_t>& rgba);

// Owner-local transform shared by all four tiles of one placement. hitWorld is
// lifted along hitNormal so the patch sits just above the surface.
glm::mat4 localFrame(const glm::mat4& ownerWorld, const glm::vec3& hitWorld,
                     const glm::vec3& hitNormal, float yawDeg, float size,
                     float lift = 0.008f);

struct EvictionCandidate {
    uint64_t placementId = 0;
    float size = 1.0f;
    uint64_t sequence = 0; // placement order (older = smaller)
};

// Oldest small decal first ("the oldest small ones fade first"), then oldest.
// Returns the index into groups, or -1 when empty.
int pickEviction(const std::vector<EvictionCandidate>& groups, float smallSize = 0.9f);

bool selfTest(std::string& report);

} // namespace decal
