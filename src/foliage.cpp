#include "foliage.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <sstream>

namespace foliage {

namespace {

uint64_t mix64(uint64_t v) {
    v += 0x9E3779B97F4A7C15ull;
    v = (v ^ (v >> 30)) * 0xBF58476D1CE4E5B9ull;
    v = (v ^ (v >> 27)) * 0x94D049BB133111EBull;
    return v ^ (v >> 31);
}

float rnd01(uint64_t& state) {
    state = mix64(state + 0x9E3779B97F4A7C15ull);
    return static_cast<float>((state >> 40) & 0xFFFFFFu) / 16777216.0f;
}

bool assetIsTreeLike(const std::string& asset) {
    static const char* const kTrees[] = {"tree", "fir", "oak", "pine", "jacaranda", "cypress",
        "birch", "willow", "spruce"};
    for (const char* t : kTrees) {
        if (asset.find(t) != std::string::npos) return true;
    }
    return false;
}

bool cellTouchesCircle(int cx, int cz, float cs, float x, float z, float radius) {
    const float x0 = static_cast<float>(cx) * cs;
    const float z0 = static_cast<float>(cz) * cs;
    const float px = std::clamp(x, x0, x0 + cs);
    const float pz = std::clamp(z, z0, z0 + cs);
    const float dx = x - px;
    const float dz = z - pz;
    return dx * dx + dz * dz <= radius * radius;
}

std::vector<int64_t> cellsInCircle(const Layer& layer, float x, float z, float radius, bool touches) {
    std::vector<int64_t> out;
    const float cs = std::max(layer.cellSize, 1.0f);
    const int cx0 = static_cast<int>(std::floor((x - radius) / cs)) - 1;
    const int cx1 = static_cast<int>(std::floor((x + radius) / cs)) + 1;
    const int cz0 = static_cast<int>(std::floor((z - radius) / cs)) - 1;
    const int cz1 = static_cast<int>(std::floor((z + radius) / cs)) + 1;
    for (int cz = cz0; cz <= cz1; ++cz) {
        for (int cx = cx0; cx <= cx1; ++cx) {
            if (!cellTouchesCircle(cx, cz, cs, x, z, radius)) continue;
            const int64_t key = cellKey(cx, cz);
            if (!touches || layer.cells.count(key) != 0) out.push_back(key);
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

Palette makeForestEdge() {
    Palette p;
    p.name = "forest_edge";
    p.spacing = 2.8f;
    p.clump = 0.55f;
    p.densityScale = 1.0f;
    p.species = {
        {"zz_fir_tree_01", 0.34f, 0.85f, 1.25f},
        {"zz_tree_small_02", 0.30f, 0.85f, 1.20f},
        {"zz_island_tree_02", 0.16f, 0.85f, 1.15f},
        {"fern_02", 0.42f, 0.80f, 1.25f},
        {"zz_grass_medium_01", 0.46f, 0.80f, 1.30f},
        {"zz_celandine_01", 0.16f, 0.85f, 1.15f},
        {"zz_dandelion_01", 0.14f, 0.85f, 1.15f},
        {"zz_dry_branches_medium_01", 0.10f, 0.70f, 1.05f},
    };
    return p;
}

Palette makeMeadow() {
    Palette p;
    p.name = "meadow";
    p.spacing = 1.8f;
    p.clump = 0.35f;
    p.densityScale = 1.0f;
    p.species = {
        {"zz_grass_medium_01", 0.50f, 0.80f, 1.25f},
        {"zz_grass_bermuda_01", 0.44f, 0.80f, 1.25f},
        {"zz_dandelion_01", 0.20f, 0.85f, 1.15f},
        {"zz_celandine_01", 0.20f, 0.85f, 1.15f},
        {"fern_02", 0.16f, 0.75f, 1.15f},
        {"zz_single_root", 0.05f, 0.70f, 1.00f},
        {"zz_tree_stump_02", 0.04f, 0.75f, 1.05f},
    };
    return p;
}

Palette makeRockScatter() {
    Palette p;
    p.name = "rock_scatter";
    p.spacing = 3.0f;
    p.clump = 0.50f;
    p.densityScale = 1.0f;
    p.rocks = true;
    p.rockSink = 0.22f;
    p.alignToSlope = true;
    p.species = {
        {"boulder_01", 0.40f, 0.70f, 1.30f},
        {"mossy_rock", 0.28f, 0.70f, 1.25f},
        {"zz_namaqualand_boulder_02", 0.26f, 0.70f, 1.30f},
        {"zz_rock_moss_set_01", 0.34f, 0.75f, 1.25f},
        {"zz_rock_moss_set_02", 0.32f, 0.75f, 1.25f},
        {"zz_sand_rocks_small_01", 0.30f, 0.80f, 1.30f},
    };
    return p;
}

} // namespace

const char* brushModeName(BrushMode mode) {
    switch (mode) {
        case BrushMode::Paint: return "paint";
        case BrushMode::Erase: return "erase";
        case BrushMode::Thin: return "thin";
        case BrushMode::Resize: return "resize";
        case BrushMode::ReapplyRules: return "reapply";
        case BrushMode::SinglePlant: return "single";
        case BrushMode::Lock: return "lock";
    }
    return "paint";
}

bool brushModeFromName(const std::string& name, BrushMode& out) {
    for (BrushMode m : {BrushMode::Paint, BrushMode::Erase, BrushMode::Thin, BrushMode::Resize,
             BrushMode::ReapplyRules, BrushMode::SinglePlant, BrushMode::Lock}) {
        if (name == brushModeName(m)) {
            out = m;
            return true;
        }
    }
    return false;
}

const std::vector<Palette>& palettes() {
    static const std::vector<Palette> kPalettes = {makeForestEdge(), makeMeadow(),
        makeRockScatter()};
    return kPalettes;
}

const Palette* paletteByName(const std::string& name) {
    for (const Palette& p : palettes()) {
        if (p.name == name) return &p;
    }
    return nullptr;
}

int paletteIndexOf(const std::string& name) {
    const std::vector<Palette>& all = palettes();
    for (size_t i = 0; i < all.size(); ++i) {
        if (all[i].name == name) return static_cast<int>(i);
    }
    return -1;
}

int64_t cellKey(int cx, int cz) {
    return (static_cast<int64_t>(cx) << 32) | static_cast<uint32_t>(cz);
}

int cellX(int64_t key) { return static_cast<int>(key >> 32); }

int cellZ(int64_t key) { return static_cast<int>(static_cast<int32_t>(key & 0xFFFFFFFFll)); }

int64_t cellOfPoint(float cellSize, float x, float z) {
    const float cs = std::max(cellSize, 1.0f);
    return cellKey(static_cast<int>(std::floor(x / cs)), static_cast<int>(std::floor(z / cs)));
}

float slopeDegAt(const HeightFn& heightAt, float x, float z, float eps) {
    if (!heightAt) return 0.0f;
    const float dx = (heightAt(x + eps, z) - heightAt(x - eps, z)) / (2.0f * eps);
    const float dz = (heightAt(x, z + eps) - heightAt(x, z - eps)) / (2.0f * eps);
    return glm::degrees(std::atan(std::sqrt(dx * dx + dz * dz)));
}

float distanceToRoad(const RoadStrip& road, float x, float z) {
    const glm::vec2 p(x, z);
    const glm::vec2 ab = road.b - road.a;
    const float len2 = glm::dot(ab, ab);
    float t = 0.0f;
    if (len2 > 1e-8f) t = std::clamp(glm::dot(p - road.a, ab) / len2, 0.0f, 1.0f);
    const glm::vec2 closest = road.a + ab * t;
    return glm::length(p - closest);
}

bool pointOnRoad(const Layer& layer, float x, float z, float shoulder) {
    for (const RoadStrip& road : layer.roads) {
        if (distanceToRoad(road, x, z) <= road.halfWidth + std::max(shoulder, 0.0f)) return true;
    }
    return false;
}

std::vector<int64_t> affectedCells(const Layer& layer, const RoadStrip& road, float shoulder) {
    std::vector<int64_t> out;
    const float cs = std::max(layer.cellSize, 1.0f);
    const float reach = road.halfWidth + std::max(shoulder, 0.0f) + cs;
    const float minX = std::min(road.a.x, road.b.x) - reach;
    const float maxX = std::max(road.a.x, road.b.x) + reach;
    const float minZ = std::min(road.a.y, road.b.y) - reach;
    const float maxZ = std::max(road.a.y, road.b.y) + reach;
    const int cx0 = static_cast<int>(std::floor(minX / cs));
    const int cx1 = static_cast<int>(std::floor(maxX / cs));
    const int cz0 = static_cast<int>(std::floor(minZ / cs));
    const int cz1 = static_cast<int>(std::floor(maxZ / cs));
    for (int cz = cz0; cz <= cz1; ++cz) {
        for (int cx = cx0; cx <= cx1; ++cx) out.push_back(cellKey(cx, cz));
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::vector<Plant> generate(const Layer& layer, const Rules& rules, const HeightFn& heightAt,
                            const AssetAvailableFn& assetAvailable,
                            const std::vector<int64_t>* onlyCells, PreviewStats* statsOut) {
    PreviewStats stats;
    std::vector<Plant> out;
    auto inScope = [&](int64_t key) {
        if (onlyCells == nullptr) return true;
        return std::find(onlyCells->begin(), onlyCells->end(), key) != onlyCells->end();
    };
    auto available = [&](const std::string& asset) {
        if (assetAvailable && !assetAvailable(asset)) {
            ++stats.rejectedUnavailable;
            return false;
        }
        return true;
    };
    const float cs = std::max(layer.cellSize, 1.0f);
    // Locked hand edits survive every regeneration (and keep other plants clear).
    for (const LockedPlant& lock : layer.locks) {
        const int64_t key = cellOfPoint(cs, lock.position.x, lock.position.z);
        if (!inScope(key)) continue;
        if (!available(lock.asset)) continue;
        ++stats.locked;
        Plant p;
        p.asset = lock.asset;
        p.position = lock.position;
        p.yawDeg = lock.yawDeg;
        p.scale = lock.scale;
        p.pitchDeg = lock.pitchDeg;
        p.rollDeg = lock.rollDeg;
        p.sink = lock.sink;
        p.rock = lock.rock;
        p.locked = true;
        p.cell = key;
        out.push_back(std::move(p));
    }
    const std::vector<Palette>& all = palettes();
    for (const auto& entry : layer.cells) {
        const int64_t key = entry.first;
        if (!inScope(key)) continue;
        const FoliageCell& cell = entry.second;
        const Palette& pal = all[static_cast<size_t>(std::clamp(cell.palette, 0,
            static_cast<int>(all.size()) - 1))];
        ++stats.cells;
        const int cx = cellX(key);
        const int cz = cellZ(key);
        const float x0 = static_cast<float>(cx) * cs;
        const float z0 = static_cast<float>(cz) * cs;
        float totalWeight = 0.0f;
        for (const Species& sp : pal.species) totalWeight += std::max(sp.weight, 0.0f);
        if (totalWeight <= 0.0f) continue;
        const float spacing = std::max(pal.spacing, 0.4f);
        const int n = std::max(1, static_cast<int>(std::floor(cs / spacing)));
        const float start = (cs - static_cast<float>(n - 1) * spacing) * 0.5f;
        const uint64_t cellSeed = mix64(static_cast<uint64_t>(layer.seed) ^ mix64(
            static_cast<uint64_t>(key)));
        uint64_t clumpState = mix64(cellSeed + 0x51ull);
        const glm::vec2 clumpCenter(x0 + rnd01(clumpState) * cs, z0 + rnd01(clumpState) * cs);
        const float clumpRadius = cs * 0.40f;
        // Tall trees place first, then shrubs, grass and debris: candidates are
        // collected per cell and ordered by species layer before leaving the cell.
        std::vector<std::pair<int, Plant>> cellPlants;
        for (int sz = 0; sz < n; ++sz) {
            for (int sx = 0; sx < n; ++sx) {
                const int slotIndex = sz * n + sx;
                ++stats.slots;
                uint64_t s = mix64(cellSeed + 0x1000ull +
                    static_cast<uint64_t>(slotIndex) * 0x9E3779B1ull);
                // Density thins the slot grid deterministically.
                if (rnd01(s) > std::clamp(cell.density, 0.0f, 1.0f)) continue;
                float pick = rnd01(s) * totalWeight;
                size_t pickIdx = 0;
                for (size_t i = 0; i < pal.species.size(); ++i) {
                    pick -= std::max(pal.species[i].weight, 0.0f);
                    if (pick <= 0.0f) {
                        pickIdx = i;
                        break;
                    }
                    pickIdx = i;
                }
                const Species& sp = pal.species[pickIdx];
                const float jx = rnd01(s) - 0.5f;
                const float jz = rnd01(s) - 0.5f;
                float x = x0 + start + (static_cast<float>(sx) + jx * 0.6f) * spacing;
                float z = z0 + start + (static_cast<float>(sz) + jz * 0.6f) * spacing;
                x = std::clamp(x, x0 + 0.05f, x0 + cs - 0.05f);
                z = std::clamp(z, z0 + 0.05f, z0 + cs - 0.05f);
                if (rnd01(s) < std::clamp(pal.clump, 0.0f, 1.0f)) {
                    const float ang = rnd01(s) * 6.2831853f;
                    const float rad = std::sqrt(rnd01(s)) * clumpRadius;
                    x = std::clamp(clumpCenter.x + std::cos(ang) * rad, x0 + 0.05f, x0 + cs - 0.05f);
                    z = std::clamp(clumpCenter.y + std::sin(ang) * rad, z0 + 0.05f, z0 + cs - 0.05f);
                }
                if (!available(sp.asset)) continue;
                const float ground = heightAt ? heightAt(x, z) : 0.0f;
                if (ground < rules.altitudeMin || ground > rules.altitudeMax) {
                    ++stats.rejectedAltitude;
                    continue;
                }
                const float slope = heightAt ? slopeDegAt(heightAt, x, z) : 0.0f;
                const float slopeLimit = pal.rocks ? rules.slopeMaxDeg * 1.8f : rules.slopeMaxDeg;
                if (slope > slopeLimit) {
                    ++stats.rejectedSlope;
                    continue;
                }
                if (rules.respectRoads && pointOnRoad(layer, x, z, rules.roadShoulder)) {
                    ++stats.rejectedRoad;
                    continue;
                }
                bool erased = false;
                for (const EraseZone& zone : layer.erases) {
                    const float dx = x - zone.center.x;
                    const float dz = z - zone.center.y;
                    if (dx * dx + dz * dz <= zone.radius * zone.radius) {
                        erased = true;
                        break;
                    }
                }
                if (erased) {
                    ++stats.rejectedErase;
                    continue;
                }
                bool blockedByLock = false;
                for (const LockedPlant& lock : layer.locks) {
                    const float lr = rules.lockClearRadius * std::max(0.5f, lock.scale);
                    const float dx = x - lock.position.x;
                    const float dz = z - lock.position.z;
                    if (dx * dx + dz * dz < lr * lr) {
                        blockedByLock = true;
                        break;
                    }
                }
                if (blockedByLock) {
                    ++stats.rejectedLock;
                    continue;
                }
                Plant p;
                p.asset = sp.asset;
                p.position = glm::vec3(x, ground, z);
                p.yawDeg = rnd01(s) * 360.0f;
                p.scale = (sp.sizeMin + (sp.sizeMax - sp.sizeMin) * rnd01(s)) *
                    std::max(0.1f, cell.sizeScale);
                p.rock = pal.rocks;
                if (pal.rocks) {
                    p.sink = pal.rockSink * p.scale;
                    if (pal.alignToSlope && heightAt) {
                        const float e = 0.75f;
                        const float dx = (heightAt(x + e, z) - heightAt(x - e, z)) / (2.0f * e);
                        const float dz = (heightAt(x, z + e) - heightAt(x, z - e)) / (2.0f * e);
                        p.rollDeg = glm::degrees(std::atan(dx));
                        p.pitchDeg = -glm::degrees(std::atan(dz));
                    }
                }
                p.cell = key;
                cellPlants.emplace_back(static_cast<int>(pickIdx), std::move(p));
            }
        }
        std::stable_sort(cellPlants.begin(), cellPlants.end(),
            [](const std::pair<int, Plant>& a, const std::pair<int, Plant>& b) {
                return a.first < b.first;
            });
        for (auto& entry : cellPlants) {
            if (entry.second.rock) ++stats.rocks;
            out.push_back(std::move(entry.second));
        }
    }
    stats.plants = static_cast<int>(out.size());
    if (statsOut != nullptr) *statsOut = stats;
    return out;
}

StrokeResult applyStroke(Layer& layer, BrushMode mode, float x, float z, float radius, int palette,
                         float density) {
    StrokeResult result;
    const float r = std::max(radius, 0.5f);
    switch (mode) {
        case BrushMode::Paint: {
            const std::vector<int64_t> keys = cellsInCircle(layer, x, z, r, false);
            const int pal = std::clamp(palette, 0, static_cast<int>(palettes().size()) - 1);
            for (int64_t key : keys) {
                auto it = layer.cells.find(key);
                if (it == layer.cells.end()) {
                    layer.cells[key] = FoliageCell{pal, std::clamp(density, 0.05f, 1.0f), 1.0f};
                } else {
                    it->second.palette = pal;
                    it->second.density = std::max(it->second.density, std::clamp(density, 0.05f, 1.0f));
                }
                result.changedCells.push_back(key);
                ++result.planted;
            }
            break;
        }
        case BrushMode::Erase: {
            const std::vector<int64_t> keys = cellsInCircle(layer, x, z, r, true);
            for (int64_t key : keys) {
                if (layer.cells.erase(key) != 0) {
                    result.changedCells.push_back(key);
                    ++result.removed;
                }
            }
            // Erasing removes locked hand edits inside the brush too.
            for (auto it = layer.locks.begin(); it != layer.locks.end();) {
                const float dx = it->position.x - x;
                const float dz = it->position.z - z;
                if (dx * dx + dz * dz <= r * r) {
                    result.changedCells.push_back(cellOfPoint(layer.cellSize, it->position.x,
                        it->position.z));
                    it = layer.locks.erase(it);
                } else {
                    ++it;
                }
            }
            break;
        }
        case BrushMode::Thin: {
            const std::vector<int64_t> keys = cellsInCircle(layer, x, z, r, true);
            for (int64_t key : keys) {
                auto it = layer.cells.find(key);
                it->second.density *= 0.5f;
                if (it->second.density < 0.06f) layer.cells.erase(it);
                result.changedCells.push_back(key);
            }
            break;
        }
        case BrushMode::Resize: {
            const std::vector<int64_t> keys = cellsInCircle(layer, x, z, r, true);
            for (int64_t key : keys) {
                FoliageCell& cell = layer.cells[key];
                cell.sizeScale = std::clamp(cell.sizeScale * 1.25f, 0.35f, 3.0f);
                result.changedCells.push_back(key);
            }
            break;
        }
        case BrushMode::ReapplyRules: {
            result.changedCells = cellsInCircle(layer, x, z, r, true);
            result.planted = static_cast<int>(result.changedCells.size());
            break;
        }
        case BrushMode::SinglePlant:
        case BrushMode::Lock:
            // Handled by addLockedPlant / lockPlantsInRadius with the live plants.
            break;
    }
    std::sort(result.changedCells.begin(), result.changedCells.end());
    result.changedCells.erase(std::unique(result.changedCells.begin(), result.changedCells.end()),
        result.changedCells.end());
    return result;
}

StrokeResult eraseAt(Layer& layer, float x, float z, float radius) {
    const StrokeResult r = applyStroke(layer, BrushMode::Erase, x, z, radius, 0, 1.0f);
    StrokeResult out = r;
    out.planted = 0;
    return out;
}

StrokeResult addLockedPlant(Layer& layer, const std::string& asset, const glm::vec3& position,
                            float yawDeg, float scale) {
    StrokeResult result;
    for (const LockedPlant& existing : layer.locks) {
        if (existing.asset == asset) {
            const float dx = existing.position.x - position.x;
            const float dz = existing.position.z - position.z;
            if (dx * dx + dz * dz < 0.35f * 0.35f) return result;
        }
    }
    const bool rock = asset.find("rock") != std::string::npos ||
        asset.find("boulder") != std::string::npos;
    LockedPlant lock;
    lock.asset = asset;
    lock.position = position;
    lock.yawDeg = yawDeg;
    lock.scale = scale;
    lock.rock = rock;
    if (rock) lock.sink = 0.22f * scale;
    layer.locks.push_back(lock);
    result.changedCells.push_back(cellOfPoint(layer.cellSize, position.x, position.z));
    result.planted = 1;
    return result;
}

StrokeResult lockPlantsInRadius(Layer& layer, const std::vector<Plant>& plants, float x, float z,
                                float radius) {
    StrokeResult result;
    const float r2 = radius * radius;
    for (const Plant& p : plants) {
        if (p.locked) continue;
        const float dx = p.position.x - x;
        const float dz = p.position.z - z;
        if (dx * dx + dz * dz > r2) continue;
        bool already = false;
        for (const LockedPlant& lock : layer.locks) {
            const float lx = lock.position.x - p.position.x;
            const float lz = lock.position.z - p.position.z;
            if (lx * lx + lz * lz < 0.35f * 0.35f) {
                already = true;
                break;
            }
        }
        if (already) continue;
        LockedPlant lock;
        lock.asset = p.asset;
        lock.position = p.position;
        lock.yawDeg = p.yawDeg;
        lock.scale = p.scale;
        lock.pitchDeg = p.pitchDeg;
        lock.rollDeg = p.rollDeg;
        lock.sink = p.sink;
        lock.rock = p.rock;
        layer.locks.push_back(lock);
        result.changedCells.push_back(cellOfPoint(layer.cellSize, p.position.x, p.position.z));
        ++result.planted;
    }
    std::sort(result.changedCells.begin(), result.changedCells.end());
    result.changedCells.erase(std::unique(result.changedCells.begin(), result.changedCells.end()),
        result.changedCells.end());
    return result;
}

StrokeResult addEraseZone(Layer& layer, float x, float z, float radius) {
    StrokeResult result;
    const float r = std::max(radius, 0.25f);
    layer.erases.push_back(EraseZone{glm::vec2(x, z), r});
    for (const int64_t key : cellsInCircle(layer, x, z, r, true)) {
        result.changedCells.push_back(key);
    }
    for (auto it = layer.locks.begin(); it != layer.locks.end();) {
        const float dx = it->position.x - x;
        const float dz = it->position.z - z;
        if (dx * dx + dz * dz <= r * r) {
            result.changedCells.push_back(cellOfPoint(layer.cellSize, it->position.x,
                it->position.z));
            it = layer.locks.erase(it);
        } else {
            ++it;
        }
    }
    std::sort(result.changedCells.begin(), result.changedCells.end());
    result.changedCells.erase(std::unique(result.changedCells.begin(), result.changedCells.end()),
        result.changedCells.end());
    result.removed = 1;
    return result;
}

StrokeResult resizeAt(Layer& layer, float x, float z, float radius, float factor) {
    StrokeResult result;
    for (const int64_t key : cellsInCircle(layer, x, z, std::max(radius, 0.5f), true)) {
        FoliageCell& cell = layer.cells[key];
        cell.sizeScale = std::clamp(cell.sizeScale * factor, 0.35f, 3.0f);
        result.changedCells.push_back(key);
    }
    std::sort(result.changedCells.begin(), result.changedCells.end());
    result.changedCells.erase(std::unique(result.changedCells.begin(), result.changedCells.end()),
        result.changedCells.end());
    result.planted = static_cast<int>(result.changedCells.size());
    return result;
}

namespace {

void appendUnion(std::vector<int64_t>& dst, const std::vector<int64_t>& src) {
    dst.insert(dst.end(), src.begin(), src.end());
    std::sort(dst.begin(), dst.end());
    dst.erase(std::unique(dst.begin(), dst.end()), dst.end());
}

} // namespace

StrokeResult addRoad(Layer& layer, const RoadStrip& road, const Rules& rules) {
    StrokeResult result;
    layer.roads.push_back(road);
    result.changedCells = affectedCells(layer, road, rules.roadShoulder);
    return result;
}

StrokeResult removeRoad(Layer& layer, size_t roadIndex, const Rules& rules) {
    StrokeResult result;
    if (roadIndex >= layer.roads.size()) return result;
    result.changedCells = affectedCells(layer, layer.roads[roadIndex], rules.roadShoulder);
    layer.roads.erase(layer.roads.begin() + static_cast<long>(roadIndex));
    return result;
}

StrokeResult moveRoad(Layer& layer, size_t roadIndex, const RoadStrip& updated,
                      const Rules& rules) {
    StrokeResult result;
    if (roadIndex >= layer.roads.size()) return result;
    result.changedCells = affectedCells(layer, layer.roads[roadIndex], rules.roadShoulder);
    layer.roads[roadIndex] = updated;
    appendUnion(result.changedCells, affectedCells(layer, updated, rules.roadShoulder));
    return result;
}

std::string serializeLayer(const Layer& layer) {
    std::ostringstream out;
    out.precision(6);
    out << "vkfoliage 1\n";
    out << "seed " << layer.seed << "\n";
    out << "cellsize " << layer.cellSize << "\n";
    for (const auto& entry : layer.cells) {
        out << "cell " << cellX(entry.first) << " " << cellZ(entry.first) << " "
            << entry.second.palette << " " << entry.second.density << " "
            << entry.second.sizeScale << "\n";
    }
    for (const RoadStrip& road : layer.roads) {
        out << "road " << road.a.x << " " << road.a.y << " " << road.b.x << " " << road.b.y << " "
            << road.halfWidth << "\n";
    }
    for (const LockedPlant& lock : layer.locks) {
        out << "lock " << lock.asset << " " << lock.position.x << " " << lock.position.y << " "
            << lock.position.z << " " << lock.yawDeg << " " << lock.scale << " " << lock.pitchDeg
            << " " << lock.rollDeg << " " << lock.sink << " " << (lock.rock ? 1 : 0) << "\n";
    }
    for (const EraseZone& zone : layer.erases) {
        out << "erase " << zone.center.x << " " << zone.center.y << " " << zone.radius << "\n";
    }
    return out.str();
}

bool parseLayer(const std::string& text, Layer& out, std::string& error) {
    error.clear();
    Layer loaded;
    std::istringstream in(text);
    std::string line;
    bool header = false;
    while (std::getline(in, line)) {
        if (line.empty()) continue;
        std::istringstream ls(line);
        std::string tag;
        ls >> tag;
        if (tag == "vkfoliage") {
            int version = 0;
            if (!(ls >> version) || version != 1) {
                error = "unsupported foliage layer version";
                return false;
            }
            header = true;
        } else if (tag == "seed") {
            ls >> loaded.seed;
        } else if (tag == "cellsize") {
            ls >> loaded.cellSize;
        } else if (tag == "cell") {
            int cx = 0, cz = 0, pal = 0;
            float density = 1.0f, sizeScale = 1.0f;
            if (!(ls >> cx >> cz >> pal >> density >> sizeScale)) {
                error = "bad cell line";
                return false;
            }
            loaded.cells[cellKey(cx, cz)] = FoliageCell{pal, density, sizeScale};
        } else if (tag == "road") {
            RoadStrip road;
            if (!(ls >> road.a.x >> road.a.y >> road.b.x >> road.b.y >> road.halfWidth)) {
                error = "bad road line";
                return false;
            }
            loaded.roads.push_back(road);
        } else if (tag == "lock") {
            LockedPlant lock;
            int rockInt = 0;
            if (!(ls >> lock.asset >> lock.position.x >> lock.position.y >> lock.position.z >>
                    lock.yawDeg >> lock.scale >> lock.pitchDeg >> lock.rollDeg >> lock.sink >>
                    rockInt)) {
                error = "bad lock line";
                return false;
            }
            lock.rock = rockInt != 0;
            loaded.locks.push_back(lock);
        } else if (tag == "erase") {
            EraseZone zone;
            if (!(ls >> zone.center.x >> zone.center.y >> zone.radius)) {
                error = "bad erase line";
                return false;
            }
            loaded.erases.push_back(zone);
        } else {
            error = "unknown foliage layer tag: " + tag;
            return false;
        }
    }
    if (!header) {
        error = "missing vkfoliage header";
        return false;
    }
    loaded.cellSize = std::clamp(loaded.cellSize, 1.0f, 64.0f);
    out = std::move(loaded);
    return true;
}

bool selfTest(std::string& report) {
    int checks = 0;
    int fails = 0;
    auto expect = [&](bool ok, const char* what) {
        ++checks;
        if (!ok) {
            ++fails;
            std::printf("[foliage-pure] FAIL %s\n", what);
        }
    };

    const int forest = paletteIndexOf("forest_edge");
    const int rocks = paletteIndexOf("rock_scatter");
    expect(forest >= 0 && rocks >= 0 && palettes().size() >= 3, "palettes");

    HeightFn flat = [](float, float) { return 0.0f; };
    HeightFn hill = [](float x, float z) {
        return 0.25f * x + 0.12f * z + 1.5f * std::sin(x * 0.2f);
    };
    HeightFn cliff = [](float x, float) { return x > 4.0f ? 1.4f * (x - 4.0f) : 0.0f; };
    AssetAvailableFn any = [](const std::string&) { return true; };

    // 1. Paint cells across a 4x2 cell area (32 m x 16 m with 8 m cells).
    Layer layer;
    layer.seed = 777u;
    layer.cellSize = 8.0f;
    layer.cells[cellKey(0, 0)] = FoliageCell{forest, 1.0f, 1.0f};
    layer.cells[cellKey(1, 0)] = FoliageCell{forest, 1.0f, 1.0f};
    layer.cells[cellKey(2, 0)] = FoliageCell{forest, 1.0f, 1.0f};
    layer.cells[cellKey(3, 0)] = FoliageCell{forest, 1.0f, 1.0f};
    layer.cells[cellKey(0, 1)] = FoliageCell{forest, 1.0f, 1.0f};
    layer.cells[cellKey(1, 1)] = FoliageCell{forest, 1.0f, 1.0f};
    layer.cells[cellKey(2, 1)] = FoliageCell{forest, 1.0f, 1.0f};
    layer.cells[cellKey(3, 1)] = FoliageCell{forest, 1.0f, 1.0f};
    Rules rules;
    rules.respectRoads = true;
    rules.roadShoulder = 1.0f;
    PreviewStats stats;
    const std::vector<Plant> base = generate(layer, rules, flat, any, nullptr, &stats);
    expect(stats.cells == 8, "painted cell count");
    expect(base.size() >= 16, "base plant count");
    expect(stats.plants == static_cast<int>(base.size()), "plant stat");
    // Trees place before ground flora: once a cell emits a non-tree plant no tree follows.
    bool orderOk = true;
    bool sawNonTree = false;
    bool sawTree = false;
    int64_t orderCell = 0;
    for (const Plant& p : base) {
        if (p.cell != orderCell) {
            orderCell = p.cell;
            sawNonTree = false;
        }
        if (assetIsTreeLike(p.asset)) {
            sawTree = true;
            if (sawNonTree) orderOk = false;
        } else {
            sawNonTree = true;
        }
    }
    expect(sawTree, "trees generated");
    expect(orderOk, "trees place before ground flora");

    // 2. Determinism: same seed gives identical plants, another seed differs.
    const std::vector<Plant> again = generate(layer, rules, flat, any);
    bool identical = again.size() == base.size();
    for (size_t i = 0; identical && i < base.size(); ++i) {
        identical = again[i].asset == base[i].asset &&
            glm::length(again[i].position - base[i].position) < 1e-6f &&
            std::fabs(again[i].scale - base[i].scale) < 1e-6f;
    }
    expect(identical, "same seed identical");
    Layer reseeded = layer;
    reseeded.seed = 778u;
    const std::vector<Plant> other = generate(reseeded, rules, flat, any);
    bool differs = other.size() != base.size();
    for (size_t i = 0; !differs && i < base.size(); ++i) {
        differs = other[i].asset != base[i].asset ||
            glm::length(other[i].position - base[i].position) > 1e-3f;
    }
    expect(differs, "seed changes result");

    // 3. Road clearing: a road through the middle cells removes plants inside
    // the corridor and shoulder.
    RoadStrip road;
    road.a = glm::vec2(16.0f, -2.0f);
    road.b = glm::vec2(16.0f, 18.0f);
    road.halfWidth = 3.5f;
    const StrokeResult roadAdd = addRoad(layer, road, rules);
    expect(!roadAdd.changedCells.empty(), "road affects cells");
    const std::vector<Plant> withRoad = generate(layer, rules, flat, any, nullptr, &stats);
    expect(stats.rejectedRoad > 0, "road rejections counted");
    bool onRoad = false;
    for (const Plant& p : withRoad) {
        if (distanceToRoad(road, p.position.x, p.position.z) <= road.halfWidth + rules.roadShoulder -
                1e-3f) {
            onRoad = true;
        }
    }
    expect(!onRoad, "no plants on road");
    expect(withRoad.size() < base.size(), "road clears plants");

    // 4. Move the road away: the old corridor edges regrow (live regrowth).
    RoadStrip moved = road;
    moved.a = glm::vec2(-2.0f, 4.0f);
    moved.b = glm::vec2(34.0f, 4.0f);
    const StrokeResult movedRes = moveRoad(layer, 0, moved, rules);
    const std::vector<int64_t> oldCells = affectedCells(layer, road, rules.roadShoulder);
    const std::vector<Plant> regrownOld = generate(layer, rules, flat, any, &oldCells, &stats);
    bool oldCorridorPlanted = false;
    for (const Plant& p : regrownOld) {
        if (distanceToRoad(road, p.position.x, p.position.z) <= road.halfWidth) {
            oldCorridorPlanted = true;
            break;
        }
    }
    expect(oldCorridorPlanted, "moved road regrows old corridor");
    expect(!movedRes.changedCells.empty(), "moved road reports cells");
    // New corridor is cleared, old corridor edges outside the new road have plants.
    bool newRoadClear = true;
    for (const Plant& p : generate(layer, rules, flat, any)) {
        if (distanceToRoad(moved, p.position.x, p.position.z) <= moved.halfWidth +
                rules.roadShoulder - 1e-3f) {
            newRoadClear = false;
            break;
        }
    }
    expect(newRoadClear, "new road corridor cleared");
    // Old road region (outside new road) regains plants.
    int oldCorridorPlants = 0;
    for (const Plant& p : generate(layer, rules, flat, any)) {
        if (distanceToRoad(road, p.position.x, p.position.z) <= road.halfWidth) ++oldCorridorPlants;
    }
    expect(oldCorridorPlants > 0, "regrown plants in old corridor");

    // 5. Rule masks: slope rejects plants on a cliff face, altitude rejects high ground.
    Layer slopeLayer;
    slopeLayer.cells[cellKey(1, 0)] = FoliageCell{forest, 1.0f, 1.0f};
    Rules steep;
    steep.slopeMaxDeg = 10.0f;
    PreviewStats slopeStats;
    const std::vector<Plant> onCliff = generate(slopeLayer, steep, cliff, any, nullptr, &slopeStats);
    expect(slopeStats.rejectedSlope > 0, "slope mask rejects");
    expect(onCliff.size() < 16, "slope mask thins plants");
    Layer hiLayer;
    hiLayer.cells[cellKey(0, 0)] = FoliageCell{forest, 1.0f, 1.0f};
    Rules highOnly;
    highOnly.altitudeMin = 100.0f;
    PreviewStats altStats;
    const std::vector<Plant> noAlt = generate(hiLayer, highOnly, flat, any, nullptr, &altStats);
    expect(altStats.rejectedAltitude > 0 && noAlt.empty(), "altitude mask rejects");

    // 6. Rock scatter: rocks sink into terrain and align to the slope.
    Layer rockLayer;
    rockLayer.seed = 4242u;
    rockLayer.cells[cellKey(0, 0)] = FoliageCell{rocks, 1.0f, 1.0f};
    PreviewStats rockStats;
    const std::vector<Plant> rockPlants = generate(rockLayer, rules, hill, any, nullptr, &rockStats);
    expect(!rockPlants.empty(), "rocks generated");
    bool allRocks = true;
    bool sunk = true;
    bool tilted = false;
    for (const Plant& p : rockPlants) {
        allRocks = allRocks && p.rock;
        sunk = sunk && p.sink > 0.0f;
        if (std::fabs(p.pitchDeg) > 1.0f || std::fabs(p.rollDeg) > 1.0f) tilted = true;
    }
    expect(allRocks && rockStats.rocks == static_cast<int>(rockPlants.size()), "rock flag");
    expect(sunk, "rocks sink");
    expect(tilted, "rocks align to slope");

    // 7. Hand overrides: locked plants survive regeneration and keep their slot.
    Layer lockLayer = hiLayer;
    hiLayer.cells[cellKey(0, 0)] = FoliageCell{forest, 1.0f, 1.0f};
    const std::vector<Plant> beforeLock = generate(lockLayer, rules, flat, any);
    expect(!beforeLock.empty(), "plants before lock");
    const StrokeResult lockRes = addLockedPlant(lockLayer, "zz_fir_tree_01",
        glm::vec3(3.5f, 0.0f, 3.5f), 42.0f, 1.1f);
    expect(lockRes.planted == 1, "locked plant added");
    const std::vector<Plant> afterLock = generate(lockLayer, rules, flat, any, nullptr, &stats);
    int lockedCount = 0;
    bool lockKept = false;
    for (const Plant& p : afterLock) {
        if (p.locked) {
            ++lockedCount;
            if (p.asset == "zz_fir_tree_01" && std::fabs(p.position.x - 3.5f) < 1e-4f &&
                std::fabs(p.position.z - 3.5f) < 1e-4f && std::fabs(p.yawDeg - 42.0f) < 1e-4f) {
                lockKept = true;
            }
        }
    }
    expect(lockedCount == 1 && lockKept, "locked plant survives regrowth");
    bool lockSpacing = true;
    for (const Plant& p : afterLock) {
        if (p.locked) continue;
        const float dx = p.position.x - 3.5f;
        const float dz = p.position.z - 3.5f;
        if (dx * dx + dz * dz < rules.lockClearRadius * rules.lockClearRadius * 0.81f) {
            lockSpacing = false;
        }
    }
    expect(lockSpacing, "locked plant keeps spacing");

    // 8. Erase zone override removes plants inside the radius only.
    Layer eraseLayer = hiLayer;
    StrokeResult eraseRes = addEraseZone(eraseLayer, 4.0f, 4.0f, 2.0f);
    expect(!eraseRes.changedCells.empty(), "erase zone touches cells");
    bool erased = true;
    const std::vector<Plant> afterErase = generate(eraseLayer, rules, flat, any);
    for (const Plant& p : afterErase) {
        const float dx = p.position.x - 4.0f;
        const float dz = p.position.z - 4.0f;
        if (dx * dx + dz * dz <= 4.0f) erased = false;
    }
    expect(erased, "erase zone clears plants");

    // 9. Brush strokes: paint, thin, resize, erase each touch cells.
    Layer stroke;
    stroke.cellSize = 8.0f;
    const StrokeResult paintRes = applyStroke(stroke, BrushMode::Paint, 3.0f, 3.0f, 2.5f, forest,
        1.0f);
    expect(paintRes.planted >= 1 && !stroke.cells.empty(), "paint stroke");
    const size_t cellsAfterPaint = stroke.cells.size();
    const StrokeResult thinRes = applyStroke(stroke, BrushMode::Thin, 3.0f, 3.0f, 2.5f, forest,
        1.0f);
    expect(!thinRes.changedCells.empty(), "thin stroke");
    expect(stroke.cells.begin()->second.density < 1.0f, "thin lowers density");
    const StrokeResult resizeRes = applyStroke(stroke, BrushMode::Resize, 3.0f, 3.0f, 2.5f,
        forest, 1.0f);
    expect(!resizeRes.changedCells.empty() && stroke.cells.begin()->second.sizeScale > 1.0f,
        "resize stroke");
    const StrokeResult eraseStroke = applyStroke(stroke, BrushMode::Erase, 3.0f, 3.0f, 12.0f,
        forest, 1.0f);
    expect(eraseStroke.removed >= 1 && stroke.cells.empty(), "erase stroke");
    expect(cellsAfterPaint == 1, "one cell touched by stroke");

    // 10. Serialize / parse round trip preserves rules and overrides.
    Layer original = layer;
    original.locks.push_back(LockedPlant{"zz_tree_small_02", glm::vec3(1.0f, 0.0f, 2.0f), 15.0f,
        1.05f, 0.0f, 0.0f, 0.0f, false});
    original.erases.push_back(EraseZone{glm::vec2(5.0f, 5.0f), 1.5f});
    const std::string text = serializeLayer(original);
    Layer parsed;
    std::string error;
    const bool okParse = parseLayer(text, parsed, error);
    expect(okParse, "layer parse");
    if (!okParse) std::printf("[foliage-pure] parse error: %s\n", error.c_str());
    expect(okParse && parsed.seed == original.seed && parsed.cells.size() == original.cells.size() &&
            parsed.roads.size() == original.roads.size() &&
            parsed.locks.size() == original.locks.size() &&
            parsed.erases.size() == original.erases.size(), "layer round trip counts");
    expect(okParse && serializeLayer(parsed) == text, "layer round trip text");
    Layer broken;
    expect(!parseLayer("not a layer\n", broken, error), "rejects bad layer");

    // 11. Availability filter skips missing assets.
    Layer availLayer;
    availLayer.cells[cellKey(0, 0)] = FoliageCell{forest, 1.0f, 1.0f};
    PreviewStats availStats;
    AssetAvailableFn none = [](const std::string&) { return false; };
    const std::vector<Plant> noPlants = generate(availLayer, rules, flat, none, nullptr, &availStats);
    expect(noPlants.empty() && availStats.rejectedUnavailable > 0, "unavailable assets skipped");

    char buf[192];
    std::snprintf(buf, sizeof(buf), "[foliage-pure] checks=%d fails=%d -> %s", checks, fails,
        fails == 0 ? "PASS" : "ISSUE");
    report = buf;
    return fails == 0;
}

} // namespace foliage
