#include "sdf_world.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <thread>

namespace {

float smoothstepf(float e0, float e1, float x) {
    // Support both ascending (rising) and descending (falling) edges.
    const float d = e1 - e0;
    if (std::fabs(d) < 1e-6f) {
        return x < e0 ? 0.0f : 1.0f;
    }
    const float t = std::clamp((x - e0) / d, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

float hashLattice(int ix, int iz, int seed) {
    uint32_t h = static_cast<uint32_t>(ix) * 374761393u +
        static_cast<uint32_t>(iz) * 668265263u +
        static_cast<uint32_t>(seed) * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return static_cast<float>(h & 0xFFFFFFu) / 16777215.0f;
}

float valueNoise2(float x, float z, int seed) {
    const int ix = static_cast<int>(std::floor(x));
    const int iz = static_cast<int>(std::floor(z));
    const float fx = x - static_cast<float>(ix);
    const float fz = z - static_cast<float>(iz);
    const float ux = fx * fx * (3.0f - 2.0f * fx);
    const float uz = fz * fz * (3.0f - 2.0f * fz);
    const float a = hashLattice(ix, iz, seed);
    const float b = hashLattice(ix + 1, iz, seed);
    const float c = hashLattice(ix, iz + 1, seed);
    const float d = hashLattice(ix + 1, iz + 1, seed);
    const float ab = a + (b - a) * ux;
    const float cd = c + (d - c) * ux;
    return ab + (cd - ab) * uz;
}

// Ridged multi-octave FBM in [0, 1]; sharp creases at noise midpoints give crags.
float ridgedFbm(float x, float z, int seed, int octaves) {
    float sum = 0.0f;
    float amp = 0.55f;
    float freq = 1.0f;
    float norm = 0.0f;
    for (int o = 0; o < octaves; ++o) {
        float n = valueNoise2(x * freq, z * freq, seed + o * 17);
        n = 1.0f - std::fabs(n * 2.0f - 1.0f);
        sum += n * n * amp;
        norm += amp;
        amp *= 0.5f;
        freq *= 2.03f;
    }
    return norm > 0.0f ? sum / norm : 0.0f;
}

float sdfBox(const glm::vec3& p, const glm::vec3& bmin, const glm::vec3& bmax) {
    const glm::vec3 center = (bmin + bmax) * 0.5f;
    const glm::vec3 half = glm::abs(bmax - bmin) * 0.5f;
    const glm::vec3 q = glm::abs(p - center) - half;
    const glm::vec3 qmax = glm::max(q, glm::vec3(0.0f));
    return glm::length(qmax) + std::min(std::max(q.x, std::max(q.y, q.z)), 0.0f);
}

bool solve3x3(double A[3][3], double b[3], double out[3]) {
    const double a = A[0][0], b0 = A[0][1], c0 = A[0][2];
    const double d0 = A[1][0], e = A[1][1], f = A[1][2];
    const double g = A[2][0], h = A[2][1], i = A[2][2];
    const double det = a * (e * i - f * h) - b0 * (d0 * i - f * g) + c0 * (d0 * h - e * g);
    if (std::fabs(det) < 1e-12 || !std::isfinite(det)) {
        return false;
    }
    const double inv = 1.0 / det;
    out[0] = (b[0] * (e * i - f * h) - b0 * (b[1] * i - f * b[2]) + c0 * (b[1] * h - e * b[2])) * inv;
    out[1] = (a * (b[1] * i - f * b[2]) - b[0] * (d0 * i - f * g) + c0 * (d0 * b[2] - b[1] * g)) * inv;
    out[2] = (a * (e * b[2] - b[1] * h) - b0 * (d0 * b[2] - b[1] * g) + b[0] * (d0 * h - e * g)) * inv;
    return std::isfinite(out[0]) && std::isfinite(out[1]) && std::isfinite(out[2]);
}

} // namespace

void SdfWorld::init(const SdfGridConfig& config, int terrainSeed,
                    const std::vector<CsgOp>& initialOps) {
    config_ = config;
    gridX_ = std::max(config.gridX, 1);
    gridY_ = std::max(config.gridY, 1);
    gridZ_ = std::max(config.gridZ, 1);
    config_.gridX = gridX_;
    config_.gridY = gridY_;
    config_.gridZ = gridZ_;
    config_.chunkSize = std::max(config.chunkSize, 2);
    config_.voxelSize = std::max(config.voxelSize, 0.05f);
    terrainSeed_ = terrainSeed;
    terrainPreset_ = config.terrainPreset.empty() ? "valley_ridge" : config.terrainPreset;
    config_.terrainPreset = terrainPreset_;
    chunkWorld_ = static_cast<float>(config_.chunkSize) * config_.voxelSize;
    origin_ = glm::vec3(-0.5f * static_cast<float>(gridX_) * chunkWorld_,
        -chunkWorld_,
        -0.5f * static_cast<float>(gridZ_) * chunkWorld_);
    boundsMin_ = origin_;
    boundsMax_ = origin_ + glm::vec3(static_cast<float>(gridX_) * chunkWorld_,
        static_cast<float>(gridY_) * chunkWorld_,
        static_cast<float>(gridZ_) * chunkWorld_);

    csgOps_ = initialOps;
    ++revision_;
    const int count = chunkCount();
    const size_t samplesPerChunk = static_cast<size_t>(kSampleDim) * kSampleDim * kSampleDim;
    samples_.assign(static_cast<size_t>(count) * samplesPerChunk, 0.0f);
    dirtyFlag_.assign(count, 1u);
    dirtyOrder_.clear();
    dirtyOrder_.reserve(count);
    for (int i = 0; i < count; ++i) {
        dirtyOrder_.push_back(i);
    }
    // The first chunk cache fill happens lazily in resampleChunk; resample all
    // now so initial meshing and bounds are immediately valid. Chunks are
    // independent (disjoint sample slabs), so fill them across worker threads.
    {
        const int workers = std::max(1, std::min<int>(static_cast<int>(std::thread::hardware_concurrency()), 16));
        if (workers > 1 && count > 8) {
            std::vector<std::thread> pool;
            pool.reserve(static_cast<size_t>(workers));
            for (int w = 0; w < workers; ++w) {
                pool.emplace_back([this, w, workers, count]() {
                    for (int i = w; i < count; i += workers) resampleChunk(i);
                });
            }
            for (std::thread& t : pool) t.join();
        } else {
            for (int i = 0; i < count; ++i) resampleChunk(i);
        }
    }
    dirtyOrder_.clear();
    std::printf("[sdf] volume %dx%dx%d chunks, %dx%dx%d samples/chunk, voxel %.2fm, "
        "world bounds (%.1f %.1f %.1f)..(%.1f %.1f %.1f), seed %d, ops %zu\n",
        gridX_, gridY_, gridZ_, kSampleDim, kSampleDim, kSampleDim, config_.voxelSize,
        boundsMin_.x, boundsMin_.y, boundsMin_.z, boundsMax_.x, boundsMax_.y, boundsMax_.z,
        terrainSeed_, csgOps_.size());
}

glm::ivec3 SdfWorld::chunkCoord(int index) const {
    const int cx = index % gridX_;
    const int rem = index / gridX_;
    const int cy = rem % gridY_;
    const int cz = rem / gridY_;
    return glm::ivec3(cx, cy, cz);
}

glm::vec3 SdfWorld::chunkBoundsMin(const glm::ivec3& coord) const {
    return origin_ + glm::vec3(coord) * chunkWorld_;
}

glm::vec3 SdfWorld::chunkBoundsMax(const glm::ivec3& coord) const {
    return origin_ + glm::vec3(coord + 1) * chunkWorld_;
}

void SdfWorld::chunkWorldAabb(int index, glm::vec3& bmin, glm::vec3& bmax) const {
    const glm::ivec3 c = chunkCoord(index);
    bmin = chunkBoundsMin(c);
    bmax = chunkBoundsMax(c);
}

float SdfWorld::sampleStored(int chunkIndexValue, int i, int j, int k) const {
    const size_t perChunk = static_cast<size_t>(kSampleDim) * kSampleDim * kSampleDim;
    const size_t idx = static_cast<size_t>(chunkIndexValue) * perChunk +
        (static_cast<size_t>(k) * kSampleDim + static_cast<size_t>(j)) * kSampleDim +
        static_cast<size_t>(i);
    return samples_[idx];
}

float SdfWorld::sampleLocal(int chunkIndexValue, const glm::ivec3& coord,
                            int i, int j, int k) const {
    if (i >= 0 && i < kSampleDim && j >= 0 && j < kSampleDim && k >= 0 && k < kSampleDim) {
        return sampleStored(chunkIndexValue, i, j, k);
    }
    const glm::vec3 p = origin_ + glm::vec3(
        static_cast<float>(coord.x * config_.chunkSize + i),
        static_cast<float>(coord.y * config_.chunkSize + j),
        static_cast<float>(coord.z * config_.chunkSize + k)) * config_.voxelSize;
    return sdfGlobal(p);
}

float SdfWorld::terrainBaseSdf(const glm::vec3& p) const {
    if (heightmapActive_ && hmWidth_ >= 2 && hmHeight_ >= 2 &&
        hmHeights_.size() >= static_cast<size_t>(hmWidth_) * static_cast<size_t>(hmHeight_)) {
        const float spanX = std::max(hmMaxX_ - hmMinX_, 1e-4f);
        const float spanZ = std::max(hmMaxZ_ - hmMinZ_, 1e-4f);
        const float u = std::clamp((p.x - hmMinX_) / spanX, 0.0f, 1.0f) *
            static_cast<float>(hmWidth_ - 1);
        const float v = std::clamp((p.z - hmMinZ_) / spanZ, 0.0f, 1.0f) *
            static_cast<float>(hmHeight_ - 1);
        const int x0 = static_cast<int>(std::floor(u));
        const int z0 = static_cast<int>(std::floor(v));
        const int x1 = std::min(x0 + 1, hmWidth_ - 1);
        const int z1 = std::min(z0 + 1, hmHeight_ - 1);
        const float fx = u - static_cast<float>(x0);
        const float fz = v - static_cast<float>(z0);
        const float h00 = hmHeights_[static_cast<size_t>(z0) * hmWidth_ + x0];
        const float h10 = hmHeights_[static_cast<size_t>(z0) * hmWidth_ + x1];
        const float h01 = hmHeights_[static_cast<size_t>(z1) * hmWidth_ + x0];
        const float h11 = hmHeights_[static_cast<size_t>(z1) * hmWidth_ + x1];
        const float h0 = h00 + (h10 - h00) * fx;
        const float h1 = h01 + (h11 - h01) * fx;
        return p.y - (h0 + (h1 - h0) * fz);
    }
    const float s = static_cast<float>(terrainSeed_) * 0.137f;
    const float x = p.x;
    const float z = p.z;
    const float padDist = std::sqrt(x * x + z * z);

    if (terrainPreset_ == "flat") {
        float h = 0.05f * std::sin(x * 0.07f + s) * std::cos(z * 0.06f - s);
        h *= smoothstepf(9.0f, 15.5f, padDist);
        return p.y - h;
    }
    if (terrainPreset_ == "rolling") {
        float h = 2.4f * std::sin(x * 0.09f + s) * std::cos(z * 0.08f - s * 0.7f) +
                  1.3f * std::sin((x + z) * 0.13f + s * 0.3f) +
                  0.55f * std::sin(x * 0.27f - z * 0.21f + s);
        h *= smoothstepf(9.0f, 16.0f, padDist);
        return p.y - h;
    }
    if (terrainPreset_ == "cliffside") {
        float h = 1.9f * std::sin(x * 0.10f + s) * std::cos(z * 0.08f - s * 0.7f) +
                  0.9f * std::sin((x + z) * 0.14f + s * 0.3f);
        // Ridged FBM carves crags into the cliff wall face and the side scarp
        // instead of a single smooth ramp.
        const float cliffCrag = ridgedFbm(x * 0.055f + 2.3f, z * 0.055f - 1.1f,
            terrainSeed_ + 101, 4);
        const float cliff = 12.0f * smoothstepf(14.0f, 26.0f, x) *
            (0.82f + 0.18f * std::sin(z * 0.11f + s)) *
            (0.68f + 0.64f * cliffCrag);
        h += cliff;
        const float sideCrag = ridgedFbm(x * 0.07f + 3.1f, z * 0.07f - 1.7f,
            terrainSeed_ + 211, 3);
        const float side = 4.0f * smoothstepf(18.0f, 34.0f, -z) *
            (0.8f + 0.2f * std::cos(x * 0.09f - s)) *
            (0.70f + 0.60f * sideCrag);
        h += side;
        // Low rolling crags across the plateau so no single oval saddle reads.
        h += 0.55f * (ridgedFbm(x * 0.09f + 7.3f, z * 0.09f + 2.1f,
            terrainSeed_ + 307, 3) - 0.30f) * smoothstepf(6.0f, 14.0f, padDist);
        h *= smoothstepf(9.0f, 16.0f, padDist);
        return p.y - h;
    }

    // Default "valley_ridge" showcase terrain.
    float h = 1.25f * std::sin(x * 0.11f + s) * std::cos(z * 0.09f - s * 0.7f) +
              0.65f * std::sin((x + z) * 0.17f + s * 0.3f) +
              0.30f * std::sin(x * 0.31f - z * 0.23f + s);

    // A steep ridge along Z with an overhanging rock shelf above it. The crest
    // is broadened and capped over the tunnel corridor (x 15.5..20.5,
    // z -20..20) so the carved tunnel keeps a continuous solid roof of at
    // least 1.35 m (2-3 voxels) instead of an open-top slot.
    const float ridgeCrag = ridgedFbm(x * 0.07f + 1.9f, z * 0.07f - 4.2f,
        terrainSeed_ + 401, 4);
    const float ridge = 8.5f * std::exp(-((x - 16.5f) * (x - 16.5f)) / (2.0f * 6.5f * 6.5f)) *
        (0.78f + 0.22f * std::sin(z * 0.13f + s)) * (0.72f + 0.56f * ridgeCrag);
    h += ridge;
    // Undulating crags away from the keep pad and tunnel cap.
    h += 0.45f * (ridgedFbm(x * 0.085f - 2.7f, z * 0.085f + 5.4f,
        terrainSeed_ + 503, 3) - 0.32f) * smoothstepf(10.0f, 16.0f, padDist);

    h *= smoothstepf(9.0f, 15.5f, padDist);
    // Blend a broad dome over the tunnel corridor (x 15.5..20.5, z -20..20)
    // so the carved tunnel keeps a continuous solid roof of 1.25 m or more
    // while the hillside stays rounded rather than a hard-edged mesa.
    const float capX = smoothstepf(10.0f, 4.4f, std::fabs(x - 18.0f));
    // Full dome thickness right up to the tunnel portals (|z| = 20) and a sharp
    // drop over the next half metre so the carved openings stay open while the
    // tunnel roof keeps >= 1.25 m (2-3 voxels) of solid rock everywhere inside.
    const float capZ = smoothstepf(20.45f, 19.95f, std::fabs(z));
    const float capW = capX * capZ;
    const float capH = 9.15f + 0.30f * std::sin(z * 0.09f + s);
    h = h * (1.0f - capW) + std::max(h, capH) * capW;

    float sdf = p.y - h;

    // Overhang shelf (ellipsoid solid unioned into the ridge).
    const glm::vec3 q = (p - glm::vec3(18.0f, 8.2f, 0.0f)) / glm::vec3(7.5f, 2.8f, 16.0f);
    const float shelf = (glm::length(q) - 1.0f) * 2.8f;
    sdf = std::min(sdf, shelf);
    return sdf;
}

float SdfWorld::sdfGlobal(const glm::vec3& p) const {
    float d = terrainBaseSdf(p);
    for (const CsgOp& op : csgOps_) {
        if (op.type == CsgOpType::PaintLayer) continue;
        if (op.type == CsgOpType::CarveSphere || op.type == CsgOpType::AddSphere) {
            const float sphere = glm::length(p - op.center) - op.radius;
            if (op.type == CsgOpType::CarveSphere) {
                d = std::max(d, -sphere);
            } else {
                d = std::min(d, sphere);
            }
        } else if (op.type == CsgOpType::FlattenPad) {
            const float dx = std::max(op.bmin.x - p.x, p.x - op.bmax.x);
            const float dz = std::max(op.bmin.z - p.z, p.z - op.bmax.z);
            const float outX = std::max(dx, 0.0f);
            const float outZ = std::max(dz, 0.0f);
            const float boxDist = (outX > 0.0f || outZ > 0.0f)
                ? std::sqrt(outX * outX + outZ * outZ)
                : std::max(dx, dz);
            const float plane = p.y - op.center.y;
            if (boxDist <= 0.0f) {
                d = plane;
            } else if (op.radius > 0.0f && boxDist < op.radius) {
                const float w = 1.0f - smoothstepf(0.0f, op.radius, boxDist);
                d = d * (1.0f - w) + plane * w;
            }
        } else {
            const float box = sdfBox(p, op.bmin, op.bmax);
            d = std::max(d, -box);
        }
    }
    return d;
}

void SdfWorld::collectChunkOps(const glm::vec3& chunkMin, const glm::vec3& chunkMax,
                               std::vector<const CsgOp*>& out) const {
    out.clear();
    out.reserve(16);
    const float margin = config_.voxelSize * 2.0f + 0.75f;
    const glm::vec3 lo = chunkMin - glm::vec3(margin);
    const glm::vec3 hi = chunkMax + glm::vec3(margin);
    for (const CsgOp& op : csgOps_) {
        if (op.type == CsgOpType::PaintLayer) continue;
        glm::vec3 rmin;
        glm::vec3 rmax;
        if (op.type == CsgOpType::CarveSphere || op.type == CsgOpType::AddSphere) {
            rmin = op.center - glm::vec3(op.radius);
            rmax = op.center + glm::vec3(op.radius);
        } else if (op.type == CsgOpType::FlattenPad) {
            const float r = std::max(op.radius, 0.0f);
            rmin = glm::vec3(glm::min(op.bmin.x, op.bmax.x) - r, lo.y, glm::min(op.bmin.z, op.bmax.z) - r);
            rmax = glm::vec3(glm::max(op.bmin.x, op.bmax.x) + r, hi.y, glm::max(op.bmin.z, op.bmax.z) + r);
        } else {
            rmin = glm::min(op.bmin, op.bmax);
            rmax = glm::max(op.bmin, op.bmax);
        }
        if (rmax.x < lo.x || rmin.x > hi.x || rmax.y < lo.y || rmin.y > hi.y ||
            rmax.z < lo.z || rmin.z > hi.z) {
            continue;
        }
        out.push_back(&op);
    }
}

float SdfWorld::sdfGlobalWithOps(const glm::vec3& p, const std::vector<const CsgOp*>& ops) const {
    float d = terrainBaseSdf(p);
    for (const CsgOp* opPtr : ops) {
        const CsgOp& op = *opPtr;
        if (op.type == CsgOpType::CarveSphere || op.type == CsgOpType::AddSphere) {
            const float sphere = glm::length(p - op.center) - op.radius;
            if (op.type == CsgOpType::CarveSphere) {
                d = std::max(d, -sphere);
            } else {
                d = std::min(d, sphere);
            }
        } else if (op.type == CsgOpType::FlattenPad) {
            const float dx = std::max(op.bmin.x - p.x, p.x - op.bmax.x);
            const float dz = std::max(op.bmin.z - p.z, p.z - op.bmax.z);
            const float boxDist = (dx > 0.0f || dz > 0.0f)
                ? std::sqrt(std::max(dx, 0.0f) * std::max(dx, 0.0f) +
                            std::max(dz, 0.0f) * std::max(dz, 0.0f))
                : std::max(dx, dz);
            const float plane = p.y - op.center.y;
            if (boxDist <= 0.0f) {
                d = plane;
            } else if (op.radius > 0.0f && boxDist < op.radius) {
                const float w = 1.0f - smoothstepf(0.0f, op.radius, boxDist);
                d = d * (1.0f - w) + plane * w;
            }
        } else {
            const float box = sdfBox(p, op.bmin, op.bmax);
            d = std::max(d, -box);
        }
    }
    return d;
}

float SdfWorld::heightAt(float x, float z) const {
    constexpr float kCell = 8.0f;
    if (columnCacheRevision_ != revision_) {
        columnOps_.clear();
        columnCacheRevision_ = revision_;
    }
    const int cx = static_cast<int>(std::floor(x / kCell));
    const int cz = static_cast<int>(std::floor(z / kCell));
    const uint64_t key = (static_cast<uint64_t>(static_cast<uint32_t>(cx)) << 32) |
        static_cast<uint32_t>(cz);
    const auto [it, inserted] = columnOps_.try_emplace(key);
    if (inserted) {
        collectChunkOps(
            glm::vec3(static_cast<float>(cx) * kCell, boundsMin_.y, static_cast<float>(cz) * kCell),
            glm::vec3(static_cast<float>(cx + 1) * kCell, boundsMax_.y,
                static_cast<float>(cz + 1) * kCell), it->second);
    }
    const std::vector<const CsgOp*>& ops = it->second;
    const float step = std::max(config_.voxelSize * 0.5f, 0.05f);
    const float bottom = boundsMin_.y;
    float y = boundsMax_.y;
    float prevY = y;
    float prevD = sdfGlobalWithOps(glm::vec3(x, y, z), ops);
    if (prevD <= 0.0f) return y;
    while (y > bottom) {
        const float jump = std::max(step, std::min(prevD * 0.75f, 8.0f));
        const float nextY = std::max(y - jump, bottom);
        const float d = sdfGlobalWithOps(glm::vec3(x, nextY, z), ops);
        if (d <= 0.0f) {
            float lo = nextY;
            float hi = prevY;
            for (int i = 0; i < 24; ++i) {
                const float mid = 0.5f * (lo + hi);
                if (sdfGlobalWithOps(glm::vec3(x, mid, z), ops) <= 0.0f) lo = mid;
                else hi = mid;
            }
            return 0.5f * (lo + hi);
        }
        prevY = nextY;
        prevD = d;
        y = nextY;
    }
    return bottom;
}

glm::vec3 SdfWorld::sdfGradient(const glm::vec3& p, float eps) const {
    const float e = std::max(eps, 1e-4f);
    const float gx = sdfGlobal(p + glm::vec3(e, 0.0f, 0.0f)) - sdfGlobal(p - glm::vec3(e, 0.0f, 0.0f));
    const float gy = sdfGlobal(p + glm::vec3(0.0f, e, 0.0f)) - sdfGlobal(p - glm::vec3(0.0f, e, 0.0f));
    const float gz = sdfGlobal(p + glm::vec3(0.0f, 0.0f, e)) - sdfGlobal(p - glm::vec3(0.0f, 0.0f, e));
    const glm::vec3 g(gx, gy, gz);
    const float len = glm::length(g);
    if (len < 1e-8f) {
        return glm::vec3(0.0f, 1.0f, 0.0f);
    }
    return g / len;
}

void SdfWorld::markChunkDirty(int index) {
    if (index < 0 || index >= static_cast<int>(dirtyFlag_.size())) return;
    if (dirtyFlag_[index] != 0u) return;
    dirtyFlag_[index] = 1u;
    dirtyOrder_.push_back(index);
}

void SdfWorld::requestChunkRemesh(int chunkIndexValue) {
    markChunkDirty(chunkIndexValue);
}

bool SdfWorld::markOpDirty(const CsgOp& op) {
    if (op.type == CsgOpType::PaintLayer) return false;
    glm::vec3 opMin(std::numeric_limits<float>::max());
    glm::vec3 opMax(std::numeric_limits<float>::lowest());
    if (op.type == CsgOpType::CarveBox || op.type == CsgOpType::FlattenPad) {
        opMin = glm::min(op.bmin, op.bmax);
        opMax = glm::max(op.bmin, op.bmax);
        if (op.type == CsgOpType::FlattenPad) {
            const float r = std::max(op.radius, 0.0f);
            opMin -= glm::vec3(r, 0.0f, r);
            opMax += glm::vec3(r, 0.0f, r);
            opMin.y = boundsMin_.y;
            opMax.y = boundsMax_.y;
        }
    } else {
        const glm::vec3 r(op.radius);
        opMin = op.center - r;
        opMax = op.center + r;
    }
    const float margin = config_.voxelSize * 2.0f;
    opMin -= glm::vec3(margin);
    opMax += glm::vec3(margin);
    int marked = 0;
    for (int i = 0; i < chunkCount(); ++i) {
        glm::vec3 cmin, cmax;
        chunkWorldAabb(i, cmin, cmax);
        if (cmax.x < opMin.x || cmin.x > opMax.x ||
            cmax.y < opMin.y || cmin.y > opMax.y ||
            cmax.z < opMin.z || cmin.z > opMax.z) {
            continue;
        }
        const bool wasDirty = dirtyFlag_[i] != 0u;
        markChunkDirty(i);
        if (!wasDirty) ++marked;
    }
    return marked > 0;
}

bool SdfWorld::applyOp(const CsgOp& op) {
    csgOps_.push_back(op);
    ++revision_;
    return markOpDirty(op);
}

bool SdfWorld::popLastOp() {
    if (csgOps_.empty()) return false;
    const CsgOp op = csgOps_.back();
    csgOps_.pop_back();
    ++revision_;
    markOpDirty(op);
    return true;
}

bool SdfWorld::flattenPad(const glm::vec3& center, float halfX, float halfZ, float blendRadius) {
    CsgOp op;
    op.type = CsgOpType::FlattenPad;
    op.center = center;
    op.radius = std::max(blendRadius, 0.0f);
    op.bmin = glm::vec3(center.x - std::max(halfX, 0.05f), center.y, center.z - std::max(halfZ, 0.05f));
    op.bmax = glm::vec3(center.x + std::max(halfX, 0.05f), center.y, center.z + std::max(halfZ, 0.05f));
    return applyOp(op);
}

bool SdfWorld::carveSphere(const glm::vec3& center, float radius) {
    CsgOp op;
    op.type = CsgOpType::CarveSphere;
    op.center = center;
    op.radius = std::max(radius, 0.0f);
    return applyOp(op);
}

bool SdfWorld::addSphere(const glm::vec3& center, float radius) {
    CsgOp op;
    op.type = CsgOpType::AddSphere;
    op.center = center;
    op.radius = std::max(radius, 0.0f);
    return applyOp(op);
}

bool SdfWorld::carveBox(const glm::vec3& bmin, const glm::vec3& bmax) {
    CsgOp op;
    op.type = CsgOpType::CarveBox;
    op.bmin = bmin;
    op.bmax = bmax;
    return applyOp(op);
}

void SdfWorld::applyHeightField(int width, int height, const std::vector<float>& heights,
                                float minX, float maxX, float minZ, float maxZ) {
    if (width < 2 || height < 2) return;
    const size_t need = static_cast<size_t>(width) * static_cast<size_t>(height);
    if (heights.size() < need) return;
    hmWidth_ = width;
    hmHeight_ = height;
    hmMinX_ = minX;
    hmMaxX_ = maxX;
    hmMinZ_ = minZ;
    hmMaxZ_ = maxZ;
    hmHeights_ = heights;
    heightmapActive_ = true;
    csgOps_.clear();
    ++revision_;
    const int count = chunkCount();
    for (int ci = 0; ci < count; ++ci) {
        resampleChunk(ci);
        markChunkDirty(ci);
    }
}

void SdfWorld::resampleChunk(int chunkIndexValue) {
    const glm::ivec3 coord = chunkCoord(chunkIndexValue);
    const float vs = config_.voxelSize;
    // Only the ops whose region reaches this chunk can move its surface; the
    // scene template carries ~110 geometry ops spread over the whole valley, so
    // filtering here cuts the per-sample op count by an order of magnitude.
    std::vector<const CsgOp*> active;
    collectChunkOps(chunkBoundsMin(coord), chunkBoundsMax(coord), active);
    const size_t perChunk = static_cast<size_t>(kSampleDim) * kSampleDim * kSampleDim;
    const size_t base = static_cast<size_t>(chunkIndexValue) * perChunk;
    for (int k = 0; k < kSampleDim; ++k) {
        for (int j = 0; j < kSampleDim; ++j) {
            for (int i = 0; i < kSampleDim; ++i) {
                const glm::vec3 p = origin_ + glm::vec3(
                    static_cast<float>(coord.x * config_.chunkSize + i),
                    static_cast<float>(coord.y * config_.chunkSize + j),
                    static_cast<float>(coord.z * config_.chunkSize + k)) * vs;
                const size_t idx = base +
                    (static_cast<size_t>(k) * kSampleDim + static_cast<size_t>(j)) * kSampleDim +
                    static_cast<size_t>(i);
                samples_[idx] = sdfGlobalWithOps(p, active);
            }
        }
    }
}

void SdfWorld::clearDirty(int chunkIndexValue) {
    if (chunkIndexValue >= 0 && chunkIndexValue < static_cast<int>(dirtyFlag_.size())) {
        dirtyFlag_[chunkIndexValue] = 0u;
    }
    for (size_t i = 0; i < dirtyOrder_.size(); ++i) {
        if (dirtyOrder_[i] == chunkIndexValue) {
            dirtyOrder_.erase(dirtyOrder_.begin() + static_cast<std::ptrdiff_t>(i));
            break;
        }
    }
}

bool SdfWorld::meshChunk(int chunkIndexValue, std::vector<Vertex>& outVertices,
                         std::vector<uint32_t>& outIndices,
                         glm::vec3& outBoundsMin, glm::vec3& outBoundsMax) const {
    outVertices.clear();
    outIndices.clear();
    const glm::ivec3 coord = chunkCoord(chunkIndexValue);
    const glm::vec3 chunkMin = chunkBoundsMin(coord);
    const float vs = config_.voxelSize;

    // Local sample grid covering cells 0..32 plus a one-sample ghost ring for
    // central-difference gradients at chunk borders. Index = local + 1.
    constexpr int kTmpDim = 36;
    constexpr int kTmpOffset = 1;
    std::vector<float> tmp(static_cast<size_t>(kTmpDim) * kTmpDim * kTmpDim, 0.0f);
    auto tmpIdx = [&](int i, int j, int k) -> size_t {
        return (static_cast<size_t>(k + kTmpOffset) * kTmpDim +
                static_cast<size_t>(j + kTmpOffset)) * kTmpDim +
               static_cast<size_t>(i + kTmpOffset);
    };
    // Interior samples come straight from the stored 33^3 volume (indexed by
    // loop counters 0..32, no combined range test). The one-sample ghost ring
    // on all six faces is evaluated with the global SDF. Keeping these two
    // passes separate avoids a Release /O2 miscompile of the merged
    // `i>=0 && ... && k>=0 && k<33` test (it dropped the k>=0 check and read
    // samples_ with k=-1).
    for (int k = 0; k < kSampleDim; ++k) {
        for (int j = 0; j < kSampleDim; ++j) {
            for (int i = 0; i < kSampleDim; ++i) {
                tmp[tmpIdx(i, j, k)] = sampleStored(chunkIndexValue, i, j, k);
            }
        }
    }
    const glm::ivec3 chunkBase(coord.x * config_.chunkSize, coord.y * config_.chunkSize,
        coord.z * config_.chunkSize);
    std::vector<const CsgOp*> active;
    collectChunkOps(chunkMin, chunkBoundsMax(coord), active);
    auto sampleGlobalOffset = [&](int i, int j, int k) -> float {
        const glm::vec3 p = origin_ + glm::vec3(static_cast<float>(chunkBase.x + i),
            static_cast<float>(chunkBase.y + j),
            static_cast<float>(chunkBase.z + k)) * config_.voxelSize;
        return sdfGlobalWithOps(p, active);
    };
    for (int k = -1; k <= 34; ++k) {
        const bool kInside = (k >= 0 && k < kSampleDim);
        for (int j = -1; j <= 34; ++j) {
            const bool jInside = kInside && (j >= 0 && j < kSampleDim);
            for (int i = -1; i <= 34; ++i) {
                if (!(jInside && i >= 0 && i < kSampleDim)) {
                    tmp[tmpIdx(i, j, k)] = sampleGlobalOffset(i, j, k);
                }
            }
        }
    }
    auto tmpAt = [&](int i, int j, int k) -> float {
        i = std::clamp(i, -1, 34);
        j = std::clamp(j, -1, 34);
        k = std::clamp(k, -1, 34);
        return tmp[tmpIdx(i, j, k)];
    };
    auto gradAtLocal = [&](int i, int j, int k, int axis) -> float {
        if (axis == 0) return (tmpAt(i + 1, j, k) - tmpAt(i - 1, j, k)) / (2.0f * vs);
        if (axis == 1) return (tmpAt(i, j + 1, k) - tmpAt(i, j - 1, k)) / (2.0f * vs);
        return (tmpAt(i, j, k + 1) - tmpAt(i, j, k - 1)) / (2.0f * vs);
    };
    auto gradAt = [&](int i, int j, int k) -> glm::vec3 {
        return glm::vec3(gradAtLocal(i, j, k, 0), gradAtLocal(i, j, k, 1),
            gradAtLocal(i, j, k, 2));
    };

    constexpr int kCells = SdfWorld::kSampleDim; // 33 cells per axis (incl. +1 ghost)
    std::vector<int> cellVertex(static_cast<size_t>(kCells) * kCells * kCells, -1);
    auto cellIdx = [&](int i, int j, int k) -> size_t {
        return (static_cast<size_t>(k) * kCells + static_cast<size_t>(j)) * kCells +
               static_cast<size_t>(i);
    };
    auto cellWorldMin = [&](int i, int j, int k) -> glm::vec3 {
        return chunkMin + glm::vec3(static_cast<float>(i), static_cast<float>(j),
            static_cast<float>(k)) * vs;
    };

    static const int kEdge[12][2] = {
        {0, 1}, {2, 3}, {4, 5}, {6, 7},
        {0, 2}, {1, 3}, {4, 6}, {5, 7},
        {0, 4}, {1, 5}, {2, 6}, {3, 7}
    };

    for (int k = 0; k < kCells; ++k) {
        for (int j = 0; j < kCells; ++j) {
            for (int i = 0; i < kCells; ++i) {
                float v[8];
                float vmin = std::numeric_limits<float>::max();
                float vmax = std::numeric_limits<float>::lowest();
                for (int c = 0; c < 8; ++c) {
                    const int cx = (c & 1) ? 1 : 0;
                    const int cy = (c & 2) ? 1 : 0;
                    const int cz = (c & 4) ? 1 : 0;
                    v[c] = tmpAt(i + cx, j + cy, k + cz);
                    vmin = std::min(vmin, v[c]);
                    vmax = std::max(vmax, v[c]);
                }
                const bool insideAny = vmin < 0.0f;
                const bool outsideAny = vmax >= 0.0f;
                if (!(insideAny && outsideAny)) {
                    continue;
                }

                struct Crossing { glm::vec3 pos; glm::vec3 normal; };
                Crossing crossings[12];
                int crossingCount = 0;
                for (int e = 0; e < 12; ++e) {
                    const int a = kEdge[e][0];
                    const int b = kEdge[e][1];
                    if ((v[a] < 0.0f) == (v[b] < 0.0f)) continue;
                    const float denom = v[a] - v[b];
                    const float t = std::fabs(denom) > 1e-8f ? std::clamp(v[a] / denom, 0.0f, 1.0f) : 0.5f;
                    const glm::vec3 ca(static_cast<float>((a & 1) ? 1 : 0),
                        static_cast<float>((a & 2) ? 1 : 0), static_cast<float>((a & 4) ? 1 : 0));
                    const glm::vec3 cb(static_cast<float>((b & 1) ? 1 : 0),
                        static_cast<float>((b & 2) ? 1 : 0), static_cast<float>((b & 4) ? 1 : 0));
                    const glm::vec3 localRel = glm::mix(ca, cb, t) * vs;
                    const glm::vec3 pWorld = cellWorldMin(i, j, k) + localRel;
                    const glm::vec3 ga = gradAt(i + ((a & 1) ? 1 : 0), j + ((a & 2) ? 1 : 0),
                        k + ((a & 4) ? 1 : 0));
                    const glm::vec3 gb = gradAt(i + ((b & 1) ? 1 : 0), j + ((b & 2) ? 1 : 0),
                        k + ((b & 4) ? 1 : 0));
                    glm::vec3 n = glm::mix(ga, gb, t);
                    const float nlen = glm::length(n);
                    if (nlen > 1e-9f) n /= nlen;
                    else n = glm::vec3(0.0f, 1.0f, 0.0f);
                    if (crossingCount < 12) {
                        crossings[crossingCount].pos = pWorld;
                        crossings[crossingCount].normal = n;
                        ++crossingCount;
                    }
                }
                if (crossingCount == 0) continue;

                glm::vec3 averageRel(0.0f);
                for (int c = 0; c < crossingCount; ++c) {
                    averageRel += crossings[c].pos - cellWorldMin(i, j, k);
                }
                averageRel /= static_cast<float>(crossingCount);

                glm::vec3 rel = averageRel;
                bool usedQef = false;
                if (crossingCount >= 3) {
                    double A[3][3] = {{0, 0, 0}, {0, 0, 0}, {0, 0, 0}};
                    double b[3] = {0, 0, 0};
                    for (int c = 0; c < crossingCount; ++c) {
                        const glm::vec3 relP = crossings[c].pos - cellWorldMin(i, j, k);
                        const glm::vec3 n = crossings[c].normal;
                        const double px = relP.x, py = relP.y, pz = relP.z;
                        const double nx = n.x, ny = n.y, nz = n.z;
                        A[0][0] += nx * nx; A[0][1] += nx * ny; A[0][2] += nx * nz;
                        A[1][0] += ny * nx; A[1][1] += ny * ny; A[1][2] += ny * nz;
                        A[2][0] += nz * nx; A[2][1] += nz * ny; A[2][2] += nz * nz;
                        const double dot = nx * px + ny * py + nz * pz;
                        b[0] += nx * dot; b[1] += ny * dot; b[2] += nz * dot;
                    }
                    const double trace = A[0][0] + A[1][1] + A[2][2];
                    const double lambda = 0.02 * trace + 1e-4;
                    for (int d = 0; d < 3; ++d) {
                        A[d][d] += lambda;
                        b[d] += lambda * (d == 0 ? averageRel.x : (d == 1 ? averageRel.y : averageRel.z));
                    }
                    double sol[3] = {0, 0, 0};
                    if (solve3x3(A, b, sol)) {
                        const glm::vec3 candidate(static_cast<float>(sol[0]),
                            static_cast<float>(sol[1]), static_cast<float>(sol[2]));
                        if (std::isfinite(candidate.x) && std::isfinite(candidate.y) &&
                            std::isfinite(candidate.z)) {
                            rel = glm::clamp(candidate, glm::vec3(0.0f),
                                glm::vec3(vs));
                            usedQef = true;
                        }
                    }
                }
                (void)usedQef;
                const glm::vec3 worldPos = cellWorldMin(i, j, k) + rel;
                if (!std::isfinite(worldPos.x) || !std::isfinite(worldPos.y) ||
                    !std::isfinite(worldPos.z)) {
                    continue;
                }

                glm::vec3 normal = sdfGradient(worldPos, vs * 0.5f);
                float occ = 0.0f;
                for (int s = 1; s <= 3; ++s) {
                    const float dist = vs * static_cast<float>(s);
                    const float sd = sdfGlobal(worldPos + normal * dist);
                    if (sd < 0.0f) {
                        occ += std::clamp(-sd / dist, 0.0f, 1.0f);
                    }
                }
                const float cavity = std::clamp(1.0f - occ * 0.28f, 0.25f, 1.0f);

                Vertex vertex{};
                vertex.position[0] = worldPos.x;
                vertex.position[1] = worldPos.y;
                vertex.position[2] = worldPos.z;
                vertex.normal[0] = normal.x;
                vertex.normal[1] = normal.y;
                vertex.normal[2] = normal.z;
                vertex.uv[0] = cavity;
                vertex.uv[1] = 0.0f;
                cellVertex[cellIdx(i, j, k)] = static_cast<int>(outVertices.size());
                outVertices.push_back(vertex);
            }
        }
    }

    auto vertexOfCell = [&](int i, int j, int k) -> int {
        if (i < 0 || i >= kCells || j < 0 || j >= kCells || k < 0 || k >= kCells) return -1;
        return cellVertex[cellIdx(i, j, k)];
    };
    auto emitQuad = [&](int a, int b, int c, int d, const glm::vec3& grad) {
        if (a < 0 || b < 0 || c < 0 || d < 0) return;
        glm::vec3 p0(outVertices[a].position[0], outVertices[a].position[1], outVertices[a].position[2]);
        glm::vec3 p1(outVertices[b].position[0], outVertices[b].position[1], outVertices[b].position[2]);
        glm::vec3 p2(outVertices[c].position[0], outVertices[c].position[1], outVertices[c].position[2]);
        glm::vec3 p3(outVertices[d].position[0], outVertices[d].position[1], outVertices[d].position[2]);
        glm::vec3 n = glm::cross(p1 - p0, p2 - p0);
        if (glm::dot(n, grad) < 0.0f) {
            std::swap(b, d);
            std::swap(p1, p3);
            n = -n;
        }
        const float area1 = glm::length(glm::cross(p1 - p0, p2 - p0));
        const float area2 = glm::length(glm::cross(p2 - p0, p3 - p0));
        if (area1 > 1e-9f) {
            outIndices.push_back(static_cast<uint32_t>(a));
            outIndices.push_back(static_cast<uint32_t>(b));
            outIndices.push_back(static_cast<uint32_t>(c));
        }
        if (area2 > 1e-9f) {
            outIndices.push_back(static_cast<uint32_t>(a));
            outIndices.push_back(static_cast<uint32_t>(c));
            outIndices.push_back(static_cast<uint32_t>(d));
        }
    };

    // Emit each sign-change edge exactly once, owned by the chunk containing
    // the lower surrounding cell coordinate.
    // X edges.
    for (int k = 1; k <= 32; ++k) {
        for (int j = 1; j <= 32; ++j) {
            for (int i = 0; i < 32; ++i) {
                const float v0 = tmpAt(i, j, k);
                const float v1 = tmpAt(i + 1, j, k);
                if ((v0 < 0.0f) == (v1 < 0.0f)) continue;
                const int c00 = vertexOfCell(i, j - 1, k - 1);
                const int c10 = vertexOfCell(i, j, k - 1);
                const int c11 = vertexOfCell(i, j, k);
                const int c01 = vertexOfCell(i, j - 1, k);
                emitQuad(c00, c10, c11, c01, gradAt(i, j, k));
            }
        }
    }
    // Y edges.
    for (int k = 1; k <= 32; ++k) {
        for (int j = 0; j < 32; ++j) {
            for (int i = 1; i <= 32; ++i) {
                const float v0 = tmpAt(i, j, k);
                const float v1 = tmpAt(i, j + 1, k);
                if ((v0 < 0.0f) == (v1 < 0.0f)) continue;
                const int c00 = vertexOfCell(i - 1, j, k - 1);
                const int c10 = vertexOfCell(i, j, k - 1);
                const int c11 = vertexOfCell(i, j, k);
                const int c01 = vertexOfCell(i - 1, j, k);
                emitQuad(c00, c10, c11, c01, gradAt(i, j, k));
            }
        }
    }
    // Z edges.
    for (int k = 0; k < 32; ++k) {
        for (int j = 1; j <= 32; ++j) {
            for (int i = 1; i <= 32; ++i) {
                const float v0 = tmpAt(i, j, k);
                const float v1 = tmpAt(i, j, k + 1);
                if ((v0 < 0.0f) == (v1 < 0.0f)) continue;
                const int c00 = vertexOfCell(i - 1, j - 1, k);
                const int c10 = vertexOfCell(i, j - 1, k);
                const int c11 = vertexOfCell(i, j, k);
                const int c01 = vertexOfCell(i - 1, j, k);
                emitQuad(c00, c10, c11, c01, gradAt(i, j, k));
            }
        }
    }

    if (outIndices.empty()) {
        outVertices.clear();
        outBoundsMin = glm::vec3(0.0f);
        outBoundsMax = glm::vec3(0.0f);
        return false;
    }

    outBoundsMin = glm::vec3(std::numeric_limits<float>::max());
    outBoundsMax = glm::vec3(std::numeric_limits<float>::lowest());
    for (const Vertex& v : outVertices) {
        const glm::vec3 p(v.position[0], v.position[1], v.position[2]);
        outBoundsMin = glm::min(outBoundsMin, p);
        outBoundsMax = glm::max(outBoundsMax, p);
    }
    return true;
}
