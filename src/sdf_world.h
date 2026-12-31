#pragma once

#include "asset_contract.h"
#include "scene.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

struct SdfGridConfig {
    int gridX = 6;
    int gridY = 3;
    int gridZ = 6;
    int chunkSize = 32;
    float voxelSize = 0.5f;
    // Relief preset: "flat" | "rolling" | "valley_ridge" | "cliffside".
    std::string terrainPreset = "valley_ridge";
};

// 32^3 chunked SDF volume sampled at 33^3 (one shared voxel plane of overlap).
// Terrain is seeded procedurally; runtime CSG edits mark touched chunks and
// border neighbors dirty so their apron samples resample before meshing.
class SdfWorld {
public:
    static constexpr int kSampleDim = 33;

    void init(const SdfGridConfig& config, int terrainSeed,
              const std::vector<CsgOp>& initialOps = {});

    bool carveSphere(const glm::vec3& center, float radius);
    bool addSphere(const glm::vec3& center, float radius);
    bool carveBox(const glm::vec3& bmin, const glm::vec3& bmax);
    // Stamps a level horizontal pad at `center.y` over the XZ footprint
    // [center ± (halfX, halfZ)] with a smooth blend of `blendRadius` outside.
    bool flattenPad(const glm::vec3& center, float halfX, float halfZ, float blendRadius);
    bool applyOp(const CsgOp& op);
    // Replaces the procedural terrain with a bilinearly sampled height field
    // covering [minX..maxX] x [minZ..maxZ] (heights in metres, row-major z*width+x).
    void applyHeightField(int width, int height, const std::vector<float>& heights,
                          float minX, float maxX, float minZ, float maxZ);
    // Removes the most recent CSG op and re-dirties the chunks it touched.
    bool popLastOp();
    const std::string& terrainPreset() const { return terrainPreset_; }

    int chunkCount() const { return gridX_ * gridY_ * gridZ_; }
    const SdfGridConfig& config() const { return config_; }
    int terrainSeed() const { return terrainSeed_; }
    const glm::vec3& origin() const { return origin_; }
    const glm::vec3& boundsMin() const { return boundsMin_; }
    const glm::vec3& boundsMax() const { return boundsMax_; }
    const std::vector<CsgOp>& csgOps() const { return csgOps_; }
    // Changes whenever the terrain edits or the base terrain change.
    uint64_t revision() const { return revision_; }
    // Ground height of a column (top-most surface), or boundsMin().y when there is none.
    // Only edits near the column are evaluated; the lists are cached per 8 m cell.
    // Main thread only.
    float heightAt(float x, float z) const;

    glm::ivec3 chunkCoord(int chunkIndex) const;
    glm::vec3 chunkBoundsMin(const glm::ivec3& coord) const;
    glm::vec3 chunkBoundsMax(const glm::ivec3& coord) const;
    void chunkWorldAabb(int chunkIndex, glm::vec3& bmin, glm::vec3& bmax) const;

    const std::vector<int>& dirtyChunks() const { return dirtyOrder_; }
    bool isChunkDirty(int chunkIndex) const { return dirtyFlag_[chunkIndex] != 0; }
    void resampleChunk(int chunkIndex);
    void clearDirty(int chunkIndex);
    // Queues a chunk for re-meshing without changing its stored samples (cell streaming reload).
    void requestChunkRemesh(int chunkIndex);

    // Global SDF evaluator (negative inside solid) and central-difference normal.
    float sdfGlobal(const glm::vec3& p) const;
    glm::vec3 sdfGradient(const glm::vec3& p, float eps) const;

    // Extract a watertight-per-chunk dual-contoured mesh with consistent
    // outward winding. Returns false if the chunk has no surface.
    bool meshChunk(int chunkIndex, std::vector<Vertex>& outVertices,
                   std::vector<uint32_t>& outIndices,
                   glm::vec3& outBoundsMin, glm::vec3& outBoundsMax) const;

    // Edits that can affect a world box, and evaluation restricted to such a list.
    void collectChunkOps(const glm::vec3& chunkMin, const glm::vec3& chunkMax,
                         std::vector<const CsgOp*>& out) const;
    float sdfGlobalWithOps(const glm::vec3& p, const std::vector<const CsgOp*>& ops) const;

private:
    int chunkIndex(int cx, int cy, int cz) const {
        return cx + gridX_ * (cy + gridY_ * cz);
    }
    float sampleStored(int chunkIndexValue, int i, int j, int k) const;
    float sampleLocal(int chunkIndexValue, const glm::ivec3& coord, int i, int j, int k) const;
    float terrainBaseSdf(const glm::vec3& p) const;
    // Evaluates the base terrain plus only the given CSG ops (per-chunk subset).
    // Collects the ops whose region can touch the AABB (sphere/carve box extents, pad
    // footprint + blend radius). Ops outside their region cannot move the zero crossing.
    void markChunkDirty(int index);
    bool markOpDirty(const CsgOp& op);

    SdfGridConfig config_{};
    std::string terrainPreset_ = "valley_ridge";
    int gridX_ = 6;
    int gridY_ = 3;
    int gridZ_ = 6;
    int terrainSeed_ = 1337;
    float chunkWorld_ = 16.0f;
    glm::vec3 origin_{0.0f};
    glm::vec3 boundsMin_{0.0f};
    glm::vec3 boundsMax_{0.0f};
    std::vector<CsgOp> csgOps_;
    uint64_t revision_ = 1;
    mutable uint64_t columnCacheRevision_ = 0;
    mutable std::unordered_map<uint64_t, std::vector<const CsgOp*>> columnOps_;
    std::vector<float> samples_;
    bool heightmapActive_ = false;
    int hmWidth_ = 0;
    int hmHeight_ = 0;
    float hmMinX_ = 0.0f;
    float hmMaxX_ = 1.0f;
    float hmMinZ_ = 0.0f;
    float hmMaxZ_ = 1.0f;
    std::vector<float> hmHeights_;
    std::vector<int> dirtyOrder_;
    std::vector<uint8_t> dirtyFlag_;
};
