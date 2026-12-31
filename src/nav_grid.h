// Step 4 — Dynamic tiled navigation grid sampled from the SDF terrain heightfield.
// L7: the grid is split into 16 x 16 cell tiles so a CSG edit, a break or a
// rubble obstacle change only re-samples the tiles it touches, and the grid
// covers whole 256 m maps.
#pragma once

#include <glm/glm.hpp>

#include <cstdint>
#include <vector>

class SdfWorld;
struct CsgOp;

class NavGrid {
public:
    // Axis-aligned XZ blocker (rubble chunk, wall, building footprint).
    struct Obstacle {
        glm::vec2 min{0.0f};
        glm::vec2 max{0.0f};
    };
    static constexpr int kTileCells = 16;

    void configure(const glm::vec3& center, float halfExtent, float cellSize, float maxSlopeDeg);
    // Full rebuild of every tile.
    void rebuild(const SdfWorld& sdf);
    // Rebuilds tiles marked dirty (or never built); returns the tile count. With
    // maxTerrainTiles >= 0 at most that many already-built tiles re-sample the terrain
    // per call, so a big edit is spread over frames instead of freezing one; queries keep
    // using the previous data of a tile until its turn comes. Tiles where only obstacles
    // changed reuse their sampled heights and are always finished in the same call.
    int rebuildDirty(const SdfWorld& sdf, int maxTerrainTiles = -1);
    void markDirty();
    // Marks the tiles overlapping an XZ box (padded by one cell for slope borders).
    void markDirtyRegion(const glm::vec3& bmin, const glm::vec3& bmax);
    // Replaces the obstacle set; only tiles of added, removed or moved obstacles
    // are marked dirty. Returns the number of newly dirty tiles.
    int setObstacles(const std::vector<Obstacle>& obstacles);

    bool dirty() const { return dim_ == 0 || dirtyTiles_ > 0; }
    // Every tile has data. Dirty tiles still answer queries with their previous state.
    bool ready() const { return dim_ > 0 && unbuiltTiles_ == 0 && !cells_.empty(); }
    float cellSize() const { return cellSize_; }
    int dim() const { return dim_; }
    const glm::vec3& center() const { return center_; }
    float halfExtent() const { return halfExtent_; }
    int tilesPerSide() const { return tilesPerSide_; }
    int tileCells() const { return kTileCells; }
    int totalTiles() const { return tilesPerSide_ * tilesPerSide_; }
    int dirtyTileCount() const { return dirtyTiles_; }
    int lastRebuiltTiles() const { return lastRebuiltTiles_; }
    uint64_t tileRebuildCount() const { return tileRebuildCount_; }
    size_t obstacleCount() const { return obstacles_.size(); }
    float span() const { return static_cast<float>(dim_) * cellSize_; }

    bool walkableAt(const glm::vec3& p) const;
    float heightAt(const glm::vec3& p) const;
    glm::vec3 snapToNav(const glm::vec3& p) const;
    // A* over 8-connected walkable cells + greedy line-of-sight string pulling.
    bool findPath(const glm::vec3& from, const glm::vec3& to, std::vector<glm::vec3>& out) const;
    uint64_t rebuildCount() const { return rebuildCount_; }
    size_t walkableCount() const { return walkableCount_; }

private:
    struct Sample {
        float height = 0.0f;
        bool solid = false;
    };

    int toCellX(float x) const;
    int toCellZ(float z) const;
    glm::vec2 cellCenter(int ix, int iz) const;
    bool lineWalkable(const glm::vec2& a, const glm::vec2& b) const;
    bool blockedAt(int ix, int iz, const std::vector<const Obstacle*>* list) const;
    Sample sampleColumn(const SdfWorld& sdf, const std::vector<const CsgOp*>& ops, float x,
                        float z, float yBottom, float yTop) const;
    // reuseHeights: only obstacles changed, keep the sampled terrain.
    int buildTile(const SdfWorld& sdf, int tx, int tz, bool reuseHeights);
    void refreshTileBorder(int tx, int tz, int side);
    void recomputeCell(int ix, int iz);
    void setWalkable(size_t idx, bool walk);
    void markTile(int tx, int tz, uint8_t state);
    void markRegion(const glm::vec3& bmin, const glm::vec3& bmax, uint8_t state);

    glm::vec3 center_{0.0f};
    float halfExtent_ = 44.0f;
    float cellSize_ = 0.5f;
    float maxSlopeDeg_ = 42.0f;
    int dim_ = 0;
    int tilesPerSide_ = 0;
    std::vector<float> heights_;
    std::vector<uint8_t> solid_;
    std::vector<uint8_t> cells_;
    std::vector<uint8_t> tileState_; // 0 unbuilt, 1 clean, 2 terrain dirty, 3 obstacles dirty
    std::vector<Obstacle> obstacles_;
    int dirtyTiles_ = 0;
    int unbuiltTiles_ = 0;
    int lastRebuiltTiles_ = 0;
    uint64_t tileRebuildCount_ = 0;
    uint64_t rebuildCount_ = 0;
    size_t walkableCount_ = 0;
};
