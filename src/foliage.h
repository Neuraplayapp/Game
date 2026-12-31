// E20: rule-based foliage and rock brush.
//
// The brush paints intent, not individual plants: a sparse grid of painted
// cells stores palette, density and size bias while a stored seed drives a
// deterministic generator. Rule masks (slope, altitude, roads, erase zones,
// locked plants) filter the result, so digging, building or moving a road only
// regenerates the affected cells and the same seed always produces the same
// plants. Hand edits (locked plants, erase zones) stay as overrides on top.
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include <glm/glm.hpp>

namespace foliage {

enum class BrushMode { Paint, Erase, Thin, Resize, ReapplyRules, SinglePlant, Lock };

const char* brushModeName(BrushMode mode);
bool brushModeFromName(const std::string& name, BrushMode& out);

struct Species {
    std::string asset;
    float weight = 1.0f;
    float sizeMin = 0.85f;
    float sizeMax = 1.20f;
};

struct Palette {
    std::string name;
    float spacing = 2.4f;   // metres between plant slots inside a cell
    float clump = 0.45f;    // 0 uniform .. 1 strongly clustered
    float densityScale = 1.0f;
    bool rocks = false;
    float rockSink = 0.15f; // fraction of the plant size sunk into the slope
    bool alignToSlope = false;
    std::vector<Species> species; // placement order: trees first, then shrubs/grass/debris
};

const std::vector<Palette>& palettes();
const Palette* paletteByName(const std::string& name);
int paletteIndexOf(const std::string& name);

struct Rules {
    float slopeMaxDeg = 32.0f;
    float altitudeMin = -1000.0f;
    float altitudeMax = 1000.0f;
    float roadShoulder = 1.5f; // clear of the road edge by this much
    bool respectRoads = true;
    float lockClearRadius = 1.2f;
};

struct FoliageCell {
    int palette = 0;       // index into palettes()
    float density = 1.0f;  // 0..1 intent density
    float sizeScale = 1.0f;
};

struct RoadStrip {
    glm::vec2 a{0.0f};
    glm::vec2 b{0.0f};
    float halfWidth = 2.5f;
};

struct LockedPlant {
    std::string asset;
    glm::vec3 position{0.0f}; // x, ground y, z
    float yawDeg = 0.0f;
    float scale = 1.0f;
    float pitchDeg = 0.0f;
    float rollDeg = 0.0f;
    float sink = 0.0f;
    bool rock = false;
};

struct EraseZone {
    glm::vec2 center{0.0f};
    float radius = 1.5f;
};

// Terrain height sampler supplied by the engine (or a test).
using HeightFn = std::function<float(float x, float z)>;
using AssetAvailableFn = std::function<bool(const std::string& asset)>;

int64_t cellKey(int cx, int cz);
int cellX(int64_t key);
int cellZ(int64_t key);
int64_t cellOfPoint(float cellSize, float x, float z);

struct Layer {
    uint32_t seed = 20261225u;
    float cellSize = 8.0f;
    std::map<int64_t, FoliageCell> cells;
    std::vector<RoadStrip> roads;
    std::vector<LockedPlant> locks;
    std::vector<EraseZone> erases;
    bool empty() const { return cells.empty() && locks.empty(); }
};

struct Plant {
    std::string asset;
    glm::vec3 position{0.0f}; // x, ground y, z
    float yawDeg = 0.0f;
    float scale = 1.0f;
    float pitchDeg = 0.0f;
    float rollDeg = 0.0f;
    float sink = 0.0f;
    bool rock = false;
    bool locked = false;
    int64_t cell = 0;
};

struct PreviewStats {
    int cells = 0;
    int slots = 0;
    int plants = 0;
    int rocks = 0;
    int locked = 0;
    int rejectedSlope = 0;
    int rejectedAltitude = 0;
    int rejectedRoad = 0;
    int rejectedErase = 0;
    int rejectedLock = 0;
    int rejectedUnavailable = 0;
};

float slopeDegAt(const HeightFn& heightAt, float x, float z, float eps = 0.75f);

float distanceToRoad(const RoadStrip& road, float x, float z);
bool pointOnRoad(const Layer& layer, float x, float z, float shoulder);
// Cells touched by a road corridor (expanded by the shoulder plus one cell
// margin so the road edge can regrow).
std::vector<int64_t> affectedCells(const Layer& layer, const RoadStrip& road, float shoulder);

// Deterministic generator. When onlyCells != nullptr only those cells (and no
// locked plants outside them) are generated, which is what regrowth uses.
std::vector<Plant> generate(const Layer& layer, const Rules& rules, const HeightFn& heightAt,
                            const AssetAvailableFn& assetAvailable,
                            const std::vector<int64_t>* onlyCells = nullptr,
                            PreviewStats* stats = nullptr);

struct StrokeResult {
    std::vector<int64_t> changedCells;
    int planted = 0;
    int removed = 0;
};

// Brush strokes. One call is one undo step for the caller.
StrokeResult applyStroke(Layer& layer, BrushMode mode, float x, float z, float radius, int palette,
                         float density);
StrokeResult eraseAt(Layer& layer, float x, float z, float radius);
StrokeResult addLockedPlant(Layer& layer, const std::string& asset, const glm::vec3& position,
                            float yawDeg, float scale);
StrokeResult lockPlantsInRadius(Layer& layer, const std::vector<Plant>& plants, float x, float z,
                                float radius);
StrokeResult addEraseZone(Layer& layer, float x, float z, float radius);
StrokeResult resizeAt(Layer& layer, float x, float z, float radius, float factor);

// Regrowth: move a road and report every cell that must regenerate (cells the
// road left, cells it now covers, and their edges).
StrokeResult moveRoad(Layer& layer, size_t roadIndex, const RoadStrip& updated, const Rules& rules);
StrokeResult addRoad(Layer& layer, const RoadStrip& road, const Rules& rules);
StrokeResult removeRoad(Layer& layer, size_t roadIndex, const Rules& rules);

// Save / load the rule layer as a small JSON text file (stored next to the
// scene manifest; plants themselves are never saved).
std::string serializeLayer(const Layer& layer);
bool parseLayer(const std::string& text, Layer& out, std::string& error);

// Pure self-test: determinism, masks, road clearing, moved-road edge regrowth,
// locks surviving regeneration, rock sink/slope alignment, strokes.
bool selfTest(std::string& report);

} // namespace foliage
