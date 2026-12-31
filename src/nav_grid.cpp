#include "nav_grid.h"

#include "sdf_world.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <functional>
#include <limits>
#include <queue>
#include <thread>
#include <tuple>
#include <utility>

namespace {

constexpr float kInf = std::numeric_limits<float>::max();

struct QuantizedBox {
    int a = 0;
    int b = 0;
    int c = 0;
    int d = 0;
    bool operator<(const QuantizedBox& o) const {
        return std::tie(a, b, c, d) < std::tie(o.a, o.b, o.c, o.d);
    }
    bool operator==(const QuantizedBox& o) const {
        return a == o.a && b == o.b && c == o.c && d == o.d;
    }
};

QuantizedBox quantizeBox(const NavGrid::Obstacle& o) {
    return {static_cast<int>(std::lround(o.min.x * 20.0f)),
        static_cast<int>(std::lround(o.min.y * 20.0f)),
        static_cast<int>(std::lround(o.max.x * 20.0f)),
        static_cast<int>(std::lround(o.max.y * 20.0f))};
}

std::vector<QuantizedBox> quantizeBoxes(const std::vector<NavGrid::Obstacle>& list) {
    std::vector<QuantizedBox> keys;
    keys.reserve(list.size());
    for (const NavGrid::Obstacle& o : list) keys.push_back(quantizeBox(o));
    std::sort(keys.begin(), keys.end());
    return keys;
}

} // namespace

void NavGrid::configure(const glm::vec3& center, float halfExtent, float cellSize,
                        float maxSlopeDeg) {
    const float he = std::clamp(halfExtent, 4.0f, 256.0f);
    const float cs = std::clamp(cellSize, 0.25f, 4.0f);
    const float sl = std::clamp(maxSlopeDeg, 5.0f, 75.0f);
    const int newDim = std::max(4, static_cast<int>(std::ceil(2.0f * he / cs)));
    const int newTiles = (newDim + kTileCells - 1) / kTileCells;
    const bool geometryChanged = dim_ != newDim || tilesPerSide_ != newTiles ||
        cellSize_ != cs || center_ != center;
    center_ = center;
    halfExtent_ = he;
    cellSize_ = cs;
    maxSlopeDeg_ = sl;
    if (!geometryChanged) return;
    dim_ = newDim;
    tilesPerSide_ = newTiles;
    const size_t count = static_cast<size_t>(dim_) * dim_;
    heights_.assign(count, 0.0f);
    solid_.assign(count, 0u);
    cells_.assign(count, 0u);
    tileState_.assign(static_cast<size_t>(tilesPerSide_) * static_cast<size_t>(tilesPerSide_), 0u);
    dirtyTiles_ = totalTiles();
    unbuiltTiles_ = totalTiles();
    lastRebuiltTiles_ = 0;
    walkableCount_ = 0;
}

NavGrid::Sample NavGrid::sampleColumn(const SdfWorld& sdf, const std::vector<const CsgOp*>& ops,
                                      float x, float z, float yBottom, float yTop) const {
    Sample out;
    out.height = yBottom;
    out.solid = false;
    float prevY = yTop;
    float prevD = sdf.sdfGlobalWithOps(glm::vec3(x, yTop, z), ops);
    if (prevD < 0.0f) {
        out.height = yTop;
        out.solid = true;
        return out;
    }
    // Sphere-trace down: the SDF value is a conservative distance to the
    // surface, so jump by a fraction of it instead of stepping 1 m at a time
    // through the entire height range. Full nav rebuilds were taking seconds.
    float y = yTop;
    while (y > yBottom) {
        const float jump = std::max(0.35f, std::min(prevD * 0.75f, 12.0f));
        const float nextY = std::max(y - jump, yBottom);
        const float cur = sdf.sdfGlobalWithOps(glm::vec3(x, nextY, z), ops);
        if (cur < 0.0f) {
            float a = nextY; // inside solid
            float b = prevY; // air
            for (int i = 0; i < 20; ++i) {
                const float mid = 0.5f * (a + b);
                if (sdf.sdfGlobalWithOps(glm::vec3(x, mid, z), ops) < 0.0f) {
                    a = mid;
                } else {
                    b = mid;
                }
            }
            out.height = 0.5f * (a + b);
            out.solid = true;
            return out;
        }
        prevY = nextY;
        prevD = cur;
        y = nextY;
    }
    return out;
}

int NavGrid::toCellX(float x) const {
    return static_cast<int>(std::floor((x - (center_.x - halfExtent_)) / cellSize_));
}

int NavGrid::toCellZ(float z) const {
    return static_cast<int>(std::floor((z - (center_.z - halfExtent_)) / cellSize_));
}

glm::vec2 NavGrid::cellCenter(int ix, int iz) const {
    const float x = center_.x - halfExtent_ + (static_cast<float>(ix) + 0.5f) * cellSize_;
    const float z = center_.z - halfExtent_ + (static_cast<float>(iz) + 0.5f) * cellSize_;
    return glm::vec2(x, z);
}

bool NavGrid::blockedAt(int ix, int iz, const std::vector<const Obstacle*>* list) const {
    if (obstacles_.empty()) return false;
    const glm::vec2 c = cellCenter(ix, iz);
    if (list != nullptr) {
        for (const Obstacle* o : *list) {
            if (c.x >= o->min.x && c.x <= o->max.x && c.y >= o->min.y && c.y <= o->max.y) {
                return true;
            }
        }
        return false;
    }
    for (const Obstacle& o : obstacles_) {
        if (c.x >= o.min.x && c.x <= o.max.x && c.y >= o.min.y && c.y <= o.max.y) return true;
    }
    return false;
}

void NavGrid::setWalkable(size_t idx, bool walk) {
    const uint8_t v = walk ? 1u : 0u;
    if (cells_[idx] == v) return;
    cells_[idx] = v;
    if (v != 0u) {
        ++walkableCount_;
    } else {
        --walkableCount_;
    }
}

int NavGrid::buildTile(const SdfWorld& sdf, int tx, int tz, bool reuseHeights) {
    int delta = 0;
    const int ox = tx * kTileCells;
    const int oz = tz * kTileCells;
    const int cw = std::min(kTileCells, dim_ - ox);
    const int ch = std::min(kTileCells, dim_ - oz);
    const int pw = cw + 2;
    const int ph = ch + 2;
    const float yBottom = sdf.boundsMin().y - 2.0f;
    const float yTop = sdf.boundsMax().y + 4.0f;
    std::vector<float> padH(static_cast<size_t>(pw) * ph, yBottom);
    std::vector<uint8_t> padSolid(static_cast<size_t>(pw) * ph, 0u);
    // Evaluate only the edits that can touch this tile. Large scenes carry hundreds of
    // terrain edits, and testing all of them for every sample dominated the rebuild.
    std::vector<const CsgOp*> ops;
    if (!reuseHeights) {
        const glm::vec2 lo = cellCenter(ox - 1, oz - 1);
        const glm::vec2 hi = cellCenter(ox + cw, oz + ch);
        sdf.collectChunkOps(glm::vec3(lo.x, yBottom, lo.y), glm::vec3(hi.x, yTop, hi.y), ops);
    }
    for (int pz = 0; pz < ph; ++pz) {
        const int gz = oz + pz - 1;
        if (gz < 0 || gz >= dim_) continue;
        for (int px = 0; px < pw; ++px) {
            const int gx = ox + px - 1;
            if (gx < 0 || gx >= dim_) continue;
            if (reuseHeights) {
                const size_t gi = static_cast<size_t>(gz) * dim_ + gx;
                padH[static_cast<size_t>(pz) * pw + px] = heights_[gi];
                padSolid[static_cast<size_t>(pz) * pw + px] = solid_[gi];
                continue;
            }
            const glm::vec2 c = cellCenter(gx, gz);
            const Sample s = sampleColumn(sdf, ops, c.x, c.y, yBottom, yTop);
            padH[static_cast<size_t>(pz) * pw + px] = s.height;
            padSolid[static_cast<size_t>(pz) * pw + px] = s.solid ? 1u : 0u;
        }
    }
    for (int z = 0; z < ch && !reuseHeights; ++z) {
        for (int x = 0; x < cw; ++x) {
            const size_t gi = static_cast<size_t>(oz + z) * dim_ + (ox + x);
            heights_[gi] = padH[static_cast<size_t>(z + 1) * pw + (x + 1)];
            solid_[gi] = padSolid[static_cast<size_t>(z + 1) * pw + (x + 1)];
        }
    }
    // Obstacles overlapping the padded tile region.
    std::vector<const Obstacle*> nearby;
    if (!obstacles_.empty()) {
        const float x0 = center_.x - halfExtent_ + static_cast<float>(ox - 1) * cellSize_;
        const float x1 = center_.x - halfExtent_ + static_cast<float>(ox + cw) * cellSize_;
        const float z0 = center_.z - halfExtent_ + static_cast<float>(oz - 1) * cellSize_;
        const float z1 = center_.z - halfExtent_ + static_cast<float>(oz + ch) * cellSize_;
        for (const Obstacle& o : obstacles_) {
            if (o.max.x < x0 || o.min.x > x1 || o.max.y < z0 || o.min.y > z1) continue;
            nearby.push_back(&o);
        }
    }
    const float maxStep = std::tan(glm::radians(maxSlopeDeg_)) * cellSize_;
    for (int z = 0; z < ch; ++z) {
        for (int x = 0; x < cw; ++x) {
            const int ix = ox + x;
            const int iz = oz + z;
            const int pIdx = (z + 1) * pw + (x + 1);
            const size_t gi = static_cast<size_t>(iz) * dim_ + ix;
            bool walk = padSolid[static_cast<size_t>(pIdx)] != 0u && ix > 0 && iz > 0 &&
                ix + 1 < dim_ && iz + 1 < dim_;
            if (walk) {
                const float h = padH[static_cast<size_t>(pIdx)];
                const int nb[4] = {pIdx - 1, pIdx + 1, pIdx - pw, pIdx + pw};
                for (int k = 0; k < 4; ++k) {
                    if (padSolid[static_cast<size_t>(nb[k])] == 0u ||
                        std::fabs(h - padH[static_cast<size_t>(nb[k])]) > maxStep) {
                        walk = false;
                        break;
                    }
                }
            }
            if (walk && !nearby.empty()) walk = !blockedAt(ix, iz, &nearby);
            const uint8_t v = walk ? 1u : 0u;
            if (cells_[gi] != v) {
                cells_[gi] = v;
                delta += walk ? 1 : -1;
            }
        }
    }
    return delta;
}

void NavGrid::recomputeCell(int ix, int iz) {
    if (ix < 0 || iz < 0 || ix >= dim_ || iz >= dim_) return;
    const size_t gi = static_cast<size_t>(iz) * dim_ + ix;
    bool walk = solid_[gi] != 0u && ix > 0 && iz > 0 && ix + 1 < dim_ && iz + 1 < dim_;
    if (walk) {
        const float maxStep = std::tan(glm::radians(maxSlopeDeg_)) * cellSize_;
        const float h = heights_[gi];
        const size_t nb[4] = {gi - 1, gi + 1, gi - static_cast<size_t>(dim_),
            gi + static_cast<size_t>(dim_)};
        for (size_t n : nb) {
            if (solid_[n] == 0u || std::fabs(h - heights_[n]) > maxStep) {
                walk = false;
                break;
            }
        }
    }
    if (walk && !obstacles_.empty()) walk = !blockedAt(ix, iz, nullptr);
    setWalkable(gi, walk);
}

void NavGrid::refreshTileBorder(int tx, int tz, int side) {
    const int ox = tx * kTileCells;
    const int oz = tz * kTileCells;
    const int cw = std::min(kTileCells, dim_ - ox);
    const int ch = std::min(kTileCells, dim_ - oz);
    if (side == 0) {
        for (int z = 0; z < ch; ++z) recomputeCell(ox, oz + z);
    } else if (side == 1) {
        for (int z = 0; z < ch; ++z) recomputeCell(ox + cw - 1, oz + z);
    } else if (side == 2) {
        for (int x = 0; x < cw; ++x) recomputeCell(ox + x, oz);
    } else {
        for (int x = 0; x < cw; ++x) recomputeCell(ox + x, oz + ch - 1);
    }
}

int NavGrid::rebuildDirty(const SdfWorld& sdf, int maxTerrainTiles) {
    if (dim_ <= 0 || tilesPerSide_ <= 0) return 0;
    // The first build always completes: nothing can be answered without data.
    int terrainBudget = (maxTerrainTiles < 0 || unbuiltTiles_ > 0) ? totalTiles() : maxTerrainTiles;
    std::vector<int> dirty;
    dirty.reserve(static_cast<size_t>(std::min(dirtyTiles_, terrainBudget + 64)));
    for (int tz = 0; tz < tilesPerSide_; ++tz) {
        for (int tx = 0; tx < tilesPerSide_; ++tx) {
            const int ti = tz * tilesPerSide_ + tx;
            const uint8_t state = tileState_[static_cast<size_t>(ti)];
            if (state == 1u) continue;
            if (state != 3u && --terrainBudget < 0) continue;
            dirty.push_back(ti);
        }
    }
    if (dirty.empty()) {
        lastRebuiltTiles_ = 0;
        return 0;
    }
    // Tiles are independent (each writes only its own cells); sample the SDF on
    // worker threads so the full town-grid build does not freeze the frame for
    // several seconds. Borders are refreshed sequentially afterwards.
    const int dirtyCount = static_cast<int>(dirty.size());
    const unsigned hw = std::max(1u, std::thread::hardware_concurrency());
    const unsigned workers = std::min<unsigned>(std::min<unsigned>(hw, 16u),
        static_cast<unsigned>(dirtyCount));
    std::atomic<int> nextIndex{0};
    std::atomic<int> walkDelta{0};
    if (workers > 1u && dirtyCount >= 4) {
        std::vector<std::thread> pool;
        pool.reserve(workers);
        for (unsigned w = 0; w < workers; ++w) {
            pool.emplace_back([&]() {
                for (;;) {
                    const int i = nextIndex.fetch_add(1);
                    if (i >= dirtyCount) break;
                    const int ti = dirty[i];
                    const int tx = ti % tilesPerSide_;
                    const int tz = ti / tilesPerSide_;
                    walkDelta.fetch_add(buildTile(sdf, tx, tz,
                        tileState_[static_cast<size_t>(ti)] == 3u));
                    tileState_[static_cast<size_t>(ti)] = 1u;
                }
            });
        }
        for (std::thread& t : pool) t.join();
    } else {
        for (int ti : dirty) {
            const int tx = ti % tilesPerSide_;
            const int tz = ti / tilesPerSide_;
            walkDelta.fetch_add(buildTile(sdf, tx, tz,
                        tileState_[static_cast<size_t>(ti)] == 3u));
            tileState_[static_cast<size_t>(ti)] = 1u;
        }
    }
    walkableCount_ = static_cast<size_t>(
        static_cast<std::ptrdiff_t>(walkableCount_) + walkDelta.load());
    tileRebuildCount_ += static_cast<uint64_t>(dirtyCount);
    dirtyTiles_ = std::max(0, dirtyTiles_ - dirtyCount);
    unbuiltTiles_ = 0;
    for (int ti : dirty) {
        const int tx = ti % tilesPerSide_;
        const int tz = ti / tilesPerSide_;
        auto refresh = [&](int nx, int nz, int side) {
            if (nx < 0 || nz < 0 || nx >= tilesPerSide_ || nz >= tilesPerSide_) return;
            if (tileState_[static_cast<size_t>(nz * tilesPerSide_ + nx)] != 1u) return;
            refreshTileBorder(nx, nz, side);
        };
        refresh(tx - 1, tz, 1);
        refresh(tx + 1, tz, 0);
        refresh(tx, tz - 1, 3);
        refresh(tx, tz + 1, 2);
    }
    lastRebuiltTiles_ = static_cast<int>(dirty.size());
    ++rebuildCount_;
    return lastRebuiltTiles_;
}

void NavGrid::rebuild(const SdfWorld& sdf) {
    markDirty();
    rebuildDirty(sdf);
}

void NavGrid::markDirty() {
    if (dim_ <= 0 || tilesPerSide_ <= 0) return;
    for (uint8_t& state : tileState_) {
        if (state != 0u) state = 2u;
    }
    dirtyTiles_ = totalTiles();
}

void NavGrid::markTile(int tx, int tz, uint8_t state) {
    if (tx < 0 || tz < 0 || tx >= tilesPerSide_ || tz >= tilesPerSide_) return;
    const size_t ti = static_cast<size_t>(tz * tilesPerSide_ + tx);
    if (tileState_[ti] == 1u) {
        tileState_[ti] = state;
        ++dirtyTiles_;
    } else if (tileState_[ti] == 3u && state == 2u) {
        tileState_[ti] = 2u; // already queued; now the terrain has to be sampled too
    }
}

void NavGrid::markDirtyRegion(const glm::vec3& bmin, const glm::vec3& bmax) {
    markRegion(bmin, bmax, 2u);
}

void NavGrid::markRegion(const glm::vec3& bmin, const glm::vec3& bmax, uint8_t state) {
    if (dim_ <= 0 || tilesPerSide_ <= 0) return;
    const float pad = cellSize_;
    const float tileWorld = cellSize_ * static_cast<float>(kTileCells);
    const float x0 = center_.x - halfExtent_;
    const float z0 = center_.z - halfExtent_;
    int tx0 = static_cast<int>(std::floor((bmin.x - pad - x0) / tileWorld));
    int tx1 = static_cast<int>(std::floor((bmax.x + pad - x0) / tileWorld));
    int tz0 = static_cast<int>(std::floor((bmin.z - pad - z0) / tileWorld));
    int tz1 = static_cast<int>(std::floor((bmax.z + pad - z0) / tileWorld));
    tx0 = std::max(tx0, 0);
    tz0 = std::max(tz0, 0);
    tx1 = std::min(tx1, tilesPerSide_ - 1);
    tz1 = std::min(tz1, tilesPerSide_ - 1);
    if (tx0 > tx1 || tz0 > tz1) return;
    for (int tz = tz0; tz <= tz1; ++tz) {
        for (int tx = tx0; tx <= tx1; ++tx) markTile(tx, tz, state);
    }
}

int NavGrid::setObstacles(const std::vector<Obstacle>& obstacles) {
    std::vector<Obstacle> clean = obstacles;
    for (Obstacle& o : clean) {
        if (o.min.x > o.max.x) std::swap(o.min.x, o.max.x);
        if (o.min.y > o.max.y) std::swap(o.min.y, o.max.y);
    }
    const std::vector<QuantizedBox> oldKeys = quantizeBoxes(obstacles_);
    const std::vector<QuantizedBox> newKeys = quantizeBoxes(clean);
    if (oldKeys == newKeys) return 0;
    int marked = 0;
    auto markChanged = [&](const Obstacle& o, const QuantizedBox& key,
                           const std::vector<QuantizedBox>& other) {
        if (std::binary_search(other.begin(), other.end(), key)) return;
        const int before = dirtyTiles_;
        markRegion(glm::vec3(o.min.x, 0.0f, o.min.y), glm::vec3(o.max.x, 0.0f, o.max.y), 3u);
        marked += dirtyTiles_ - before;
    };
    for (const Obstacle& o : obstacles_) markChanged(o, quantizeBox(o), newKeys);
    for (const Obstacle& o : clean) markChanged(o, quantizeBox(o), oldKeys);
    obstacles_ = std::move(clean);
    return marked;
}

bool NavGrid::walkableAt(const glm::vec3& p) const {
    if (cells_.empty()) return false;
    const int ix = toCellX(p.x);
    const int iz = toCellZ(p.z);
    if (ix < 0 || iz < 0 || ix >= dim_ || iz >= dim_) return false;
    return cells_[static_cast<size_t>(iz) * dim_ + ix] != 0u;
}

float NavGrid::heightAt(const glm::vec3& p) const {
    if (heights_.empty()) return p.y;
    const float fx = (p.x - (center_.x - halfExtent_)) / cellSize_ - 0.5f;
    const float fz = (p.z - (center_.z - halfExtent_)) / cellSize_ - 0.5f;
    const int ix = std::clamp(static_cast<int>(std::floor(fx)), 0, dim_ - 1);
    const int iz = std::clamp(static_cast<int>(std::floor(fz)), 0, dim_ - 1);
    const float h = heights_[static_cast<size_t>(iz) * dim_ + ix];
    return std::isfinite(h) ? h : p.y;
}

glm::vec3 NavGrid::snapToNav(const glm::vec3& p) const {
    if (cells_.empty()) return p;
    int cx = std::clamp(toCellX(p.x), 0, dim_ - 1);
    int cz = std::clamp(toCellZ(p.z), 0, dim_ - 1);
    if (cells_[static_cast<size_t>(cz) * dim_ + cx] != 0u) {
        const glm::vec2 c = cellCenter(cx, cz);
        return glm::vec3(c.x, heights_[static_cast<size_t>(cz) * dim_ + cx], c.y);
    }
    const int maxR = std::min(std::max(16, dim_ / 4), std::max(dim_, 1));
    for (int r = 1; r <= maxR; ++r) {
        float bestD = std::numeric_limits<float>::max();
        int bx = -1;
        int bz = -1;
        for (int dz = -r; dz <= r; ++dz) {
            for (int dx = -r; dx <= r; ++dx) {
                if (std::max(std::abs(dx), std::abs(dz)) != r) continue;
                const int x = cx + dx;
                const int z = cz + dz;
                if (x < 0 || z < 0 || x >= dim_ || z >= dim_) continue;
                if (cells_[static_cast<size_t>(z) * dim_ + x] == 0u) continue;
                const glm::vec2 c = cellCenter(x, z);
                const float d = glm::dot(c - glm::vec2(p.x, p.z), c - glm::vec2(p.x, p.z));
                if (d < bestD) {
                    bestD = d;
                    bx = x;
                    bz = z;
                }
            }
        }
        if (bx >= 0) {
            const glm::vec2 c = cellCenter(bx, bz);
            return glm::vec3(c.x, heights_[static_cast<size_t>(bz) * dim_ + bx], c.y);
        }
    }
    return p;
}

bool NavGrid::lineWalkable(const glm::vec2& a, const glm::vec2& b) const {
    const float dist = glm::length(b - a);
    const int steps = std::max(1, static_cast<int>(std::ceil(dist / (cellSize_ * 0.4f))));
    for (int i = 0; i <= steps; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(steps);
        const glm::vec2 p = glm::mix(a, b, t);
        const int ix = toCellX(p.x);
        const int iz = toCellZ(p.y);
        if (ix < 0 || iz < 0 || ix >= dim_ || iz >= dim_) return false;
        if (cells_[static_cast<size_t>(iz) * dim_ + ix] == 0u) return false;
    }
    return true;
}

bool NavGrid::findPath(const glm::vec3& from, const glm::vec3& to,
                       std::vector<glm::vec3>& out) const {
    out.clear();
    if (!ready()) return false;
    const glm::vec3 s = snapToNav(from);
    const glm::vec3 g = snapToNav(to);
    const int sx = std::clamp(toCellX(s.x), 0, dim_ - 1);
    const int sz = std::clamp(toCellZ(s.z), 0, dim_ - 1);
    const int gx = std::clamp(toCellX(g.x), 0, dim_ - 1);
    const int gz = std::clamp(toCellZ(g.z), 0, dim_ - 1);
    if (cells_[static_cast<size_t>(sz) * dim_ + sx] == 0u ||
        cells_[static_cast<size_t>(gz) * dim_ + gx] == 0u) {
        return false;
    }
    const int n = dim_ * dim_;
    std::vector<float> gScore(static_cast<size_t>(n), kInf);
    std::vector<int> parent(static_cast<size_t>(n), -1);
    std::vector<uint8_t> closed(static_cast<size_t>(n), 0u);
    auto cellIndex = [&](int x, int z) { return z * dim_ + x; };
    auto heuristic = [&](int x, int z) {
        const float dx = static_cast<float>(std::abs(x - gx));
        const float dz = static_cast<float>(std::abs(z - gz));
        return (dx + dz) + (1.41421356f - 2.0f) * std::min(dx, dz);
    };
    using Node = std::pair<float, int>;
    std::priority_queue<Node, std::vector<Node>, std::greater<Node>> open;
    const int startIdx = cellIndex(sx, sz);
    const int goalIdx = cellIndex(gx, gz);
    gScore[static_cast<size_t>(startIdx)] = 0.0f;
    open.push({heuristic(sx, sz), startIdx});
    static const int kDx[8] = {1, -1, 0, 0, 1, 1, -1, -1};
    static const int kDz[8] = {0, 0, 1, -1, 1, -1, 1, -1};
    bool found = false;
    while (!open.empty()) {
        const Node cur = open.top();
        open.pop();
        const int idx = cur.second;
        if (closed[static_cast<size_t>(idx)] != 0u) continue;
        closed[static_cast<size_t>(idx)] = 1u;
        if (idx == goalIdx) {
            found = true;
            break;
        }
        const int cx = idx % dim_;
        const int cz = idx / dim_;
        for (int k = 0; k < 8; ++k) {
            const int nx = cx + kDx[k];
            const int nz = cz + kDz[k];
            if (nx < 0 || nz < 0 || nx >= dim_ || nz >= dim_) continue;
            const int nIdx = cellIndex(nx, nz);
            if (cells_[static_cast<size_t>(nIdx)] == 0u) continue;
            // Disallow diagonal corner cutting.
            if (k >= 4) {
                if (cells_[static_cast<size_t>(cz) * dim_ + nx] == 0u ||
                    cells_[static_cast<size_t>(nz) * dim_ + cx] == 0u) continue;
            }
            const float step = (k >= 4) ? 1.41421356f : 1.0f;
            const float tentative = gScore[static_cast<size_t>(idx)] + step;
            if (tentative < gScore[static_cast<size_t>(nIdx)]) {
                gScore[static_cast<size_t>(nIdx)] = tentative;
                parent[static_cast<size_t>(nIdx)] = idx;
                open.push({tentative + heuristic(nx, nz), nIdx});
            }
        }
    }
    if (!found) {
        return false;
    }
    std::vector<glm::vec2> cellsPath;
    for (int idx = goalIdx; idx >= 0; idx = parent[static_cast<size_t>(idx)]) {
        const int cx = idx % dim_;
        const int cz = idx / dim_;
        cellsPath.push_back(cellCenter(cx, cz));
        if (idx == startIdx) break;
    }
    std::reverse(cellsPath.begin(), cellsPath.end());
    // Greedy line-of-sight string pulling.
    std::vector<glm::vec2> smooth;
    size_t anchor = 0;
    smooth.push_back(cellsPath.front());
    while (anchor + 1 < cellsPath.size()) {
        size_t faraway = anchor + 1;
        for (size_t probe = cellsPath.size() - 1; probe > anchor + 1; --probe) {
            if (lineWalkable(cellsPath[anchor], cellsPath[probe])) {
                faraway = probe;
                break;
            }
        }
        smooth.push_back(cellsPath[faraway]);
        anchor = faraway;
    }
    if (smooth.empty() || glm::length(smooth.back() - glm::vec2(g.x, g.z)) > cellSize_ * 0.5f) {
        smooth.push_back(glm::vec2(g.x, g.z));
    }
    out.reserve(smooth.size());
    for (const glm::vec2& p : smooth) {
        const glm::vec3 probe(p.x, 0.0f, p.y);
        out.push_back(glm::vec3(p.x, heightAt(probe), p.y));
    }
    return out.size() >= 2u;
}
