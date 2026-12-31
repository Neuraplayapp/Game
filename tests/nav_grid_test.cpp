// L7 navigation unit test: tiled dirty rebuild, 256 m span, obstacles and holes.
#include "nav_grid.h"
#include "sdf_world.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <vector>

namespace {

float pathLength(const std::vector<glm::vec3>& path) {
    float len = 0.0f;
    for (size_t i = 1; i < path.size(); ++i) len += glm::length(path[i] - path[i - 1]);
    return len;
}

bool pathInsideBox(const std::vector<glm::vec3>& path, const glm::vec2& mn, const glm::vec2& mx) {
    for (size_t i = 1; i < path.size(); ++i) {
        const glm::vec3 a = path[i - 1];
        const glm::vec3 b = path[i];
        const float len = glm::length(b - a);
        const int steps = std::max(1, static_cast<int>(std::ceil(len / 0.1f)));
        for (int s = 0; s <= steps; ++s) {
            const glm::vec3 p = glm::mix(a, b, static_cast<float>(s) / static_cast<float>(steps));
            if (p.x > mn.x + 0.25f && p.x < mx.x - 0.25f && p.z > mn.y + 0.25f &&
                p.z < mx.y - 0.25f) {
                return true;
            }
        }
    }
    return false;
}

} // namespace

int main() {
    bool ok = true;
    int cases = 0;
    auto check = [&](const char* name, bool cond) {
        ++cases;
        std::printf("[nav-unit] %s -> %s\n", name, cond ? "PASS" : "FAIL");
        if (!cond) ok = false;
    };

    SdfGridConfig cfg;
    cfg.gridX = 16;
    cfg.gridY = 3;
    cfg.gridZ = 16;
    cfg.chunkSize = 32;
    cfg.voxelSize = 0.5f;
    cfg.terrainPreset = "flat";
    SdfWorld world;
    world.init(cfg, 1337u);
    check("map_span_256", world.boundsMax().x - world.boundsMin().x >= 255.9f);

    NavGrid nav;
    const glm::vec3 mid = (world.boundsMin() + world.boundsMax()) * 0.5f;
    const float halfExtent = 0.5f * std::max(world.boundsMax().x - world.boundsMin().x,
        world.boundsMax().z - world.boundsMin().z) + 2.0f;
    nav.configure(glm::vec3(mid.x, 0.0f, mid.z), halfExtent, 0.5f, 42.0f);
    check("grid_covers_256", nav.span() >= 256.0f && nav.ready() == false);
    const int totalTiles = nav.totalTiles();
    check("tiled_layout", nav.tilesPerSide() >= 17 && totalTiles == nav.tilesPerSide() * nav.tilesPerSide());

    const auto t0 = std::chrono::steady_clock::now();
    nav.rebuild(world);
    const double buildMs = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - t0).count();
    std::printf("[nav-unit] full build %.1f ms, %d tiles, %d x %d cells, %zu walkable\n", buildMs,
        totalTiles, nav.dim(), nav.dim(), nav.walkableCount());
    check("full_build_ready", nav.ready() && nav.lastRebuiltTiles() == totalTiles &&
        nav.walkableCount() > 1000u && nav.tileRebuildCount() == static_cast<uint64_t>(totalTiles));

    // A fresh configure with identical parameters must not throw the built tiles away.
    nav.configure(glm::vec3(mid.x, 0.0f, mid.z), halfExtent, 0.5f, 42.0f);
    check("configure_same_keeps_grid", nav.ready() && nav.dirtyTileCount() == 0);

    // Cross-map path: opposite corners of the 256 m map.
    std::vector<glm::vec3> farPath;
    const glm::vec3 from(-110.0f, 0.0f, -110.0f);
    const glm::vec3 to(110.0f, 0.0f, 110.0f);
    const bool farOk = nav.findPath(from, to, farPath);
    const float farLen = pathLength(farPath);
    const float straight = glm::length(glm::vec2(to.x - from.x, to.z - from.z));
    std::printf("[nav-unit] cross-map path ok=%d waypoints=%zu length=%.2f straight=%.2f\n",
        farOk ? 1 : 0, farPath.size(), farLen, straight);
    check("cross_map_path", farOk && farPath.size() >= 2u && farLen < straight * 1.10f &&
        farLen > straight * 0.90f);

    // CSG hole: a carved pit only dirties the tiles around it.
    const glm::vec3 pit(40.0f, 1.0f, 40.0f);
    const float pitR = 4.0f;
    const float hBefore = nav.heightAt(glm::vec3(40.0f, 0.0f, 40.0f));
    world.carveSphere(pit, pitR);
    nav.markDirtyRegion(pit - glm::vec3(pitR), pit + glm::vec3(pitR));
    const int dirtyAfterCarve = nav.dirtyTileCount();
    const uint64_t tileCountBefore = nav.tileRebuildCount();
    const int rebuiltCarve = nav.rebuildDirty(world);
    const float hAfter = nav.heightAt(glm::vec3(40.0f, 0.0f, 40.0f));
    std::printf("[nav-unit] csg pit dirty=%d rebuilt=%d of %d height %.2f -> %.2f\n",
        dirtyAfterCarve, rebuiltCarve, totalTiles, hBefore, hAfter);
    check("csg_partial_tiles", dirtyAfterCarve > 0 && rebuiltCarve == dirtyAfterCarve &&
        rebuiltCarve <= totalTiles / 4 && nav.ready());
    check("csg_tile_counter", nav.tileRebuildCount() == tileCountBefore + rebuiltCarve);
    check("csg_hole_opens", hBefore > -0.6f && hAfter < hBefore - 2.0f);
    check("csg_hole_walkable", nav.walkableAt(glm::vec3(40.0f, 0.0f, 40.0f)));

    // Obstacle: a wall across the straight line forces a detour without a full rebuild.
    NavGrid::Obstacle wall;
    wall.min = glm::vec2(-2.0f, -6.0f);
    wall.max = glm::vec2(2.0f, 6.0f);
    const int markedAdd = nav.setObstacles({wall});
    const uint64_t tileCountBeforeWall = nav.tileRebuildCount();
    const int rebuiltWall = nav.rebuildDirty(world);
    std::vector<glm::vec3> detourPath;
    const glm::vec3 wFrom(-20.0f, 0.0f, 0.0f);
    const glm::vec3 wTo(20.0f, 0.0f, 0.0f);
    const bool detourOk = nav.findPath(wFrom, wTo, detourPath);
    const float detourLen = pathLength(detourPath);
    std::printf("[nav-unit] obstacle marked=%d rebuilt=%d detour ok=%d len=%.2f (straight 40.0)\n",
        markedAdd, rebuiltWall, detourOk ? 1 : 0, detourLen);
    check("obstacle_partial_tiles", markedAdd > 0 && rebuiltWall == markedAdd &&
        rebuiltWall < totalTiles / 4 && nav.tileRebuildCount() == tileCountBeforeWall + rebuiltWall);
    check("obstacle_blocks_cell", !nav.walkableAt(glm::vec3(0.0f, 0.0f, 0.0f)));
    check("obstacle_detour", detourOk && detourLen > 41.5f && detourLen < 60.0f &&
        !pathInsideBox(detourPath, wall.min, wall.max));

    // Identical obstacle list is a no-op.
    check("obstacle_unchanged_noop", nav.setObstacles({wall}) == 0 && nav.dirtyTileCount() == 0);

    // Removing the obstacle opens the straight route and rebuilds only its tiles.
    const int markedRemove = nav.setObstacles({});
    const int rebuiltRemove = nav.rebuildDirty(world);
    std::vector<glm::vec3> straightPath;
    const bool straightOk = nav.findPath(wFrom, wTo, straightPath);
    const float straightLen = pathLength(straightPath);
    std::printf("[nav-unit] obstacle removed marked=%d rebuilt=%d path ok=%d len=%.2f\n",
        markedRemove, rebuiltRemove, straightOk ? 1 : 0, straightLen);
    check("obstacle_remove_partial", markedRemove > 0 && rebuiltRemove == markedRemove &&
        rebuiltRemove < totalTiles / 4);
    check("obstacle_removed_route", straightOk && straightLen < 41.5f &&
        nav.walkableAt(glm::vec3(0.0f, 0.0f, 0.0f)));

    // A moved obstacle re-dirties its old and new tiles.
    const int markedFirst = nav.setObstacles({wall});
    nav.rebuildDirty(world);
    NavGrid::Obstacle moved = wall;
    moved.min += glm::vec2(6.0f, 0.0f);
    moved.max += glm::vec2(6.0f, 0.0f);
    const int markedMoved = nav.setObstacles({moved});
    const int rebuiltMoved = nav.rebuildDirty(world);
    std::printf("[nav-unit] obstacle moved first=%d re-dirty=%d rebuilt=%d\n", markedFirst,
        markedMoved, rebuiltMoved);
    check("obstacle_moved_partial", markedFirst > 0 && markedMoved > 0 &&
        rebuiltMoved == markedMoved && rebuiltMoved < totalTiles / 4 &&
        !nav.walkableAt(glm::vec3(6.0f, 0.0f, 0.0f)) && nav.walkableAt(glm::vec3(0.0f, 0.0f, 0.0f)));

    // Smaller map: reconfigure shrinks the grid and still routes.
    NavGrid small;
    small.configure(glm::vec3(0.0f, 0.0f, 0.0f), 48.0f, 0.5f, 42.0f);
    const int smallTiles = small.totalTiles();
    SdfGridConfig smallCfg = cfg;
    smallCfg.gridX = 6;
    smallCfg.gridZ = 6;
    SdfWorld smallWorld;
    smallWorld.init(smallCfg, 1337u);
    small.rebuild(smallWorld);
    std::vector<glm::vec3> smallPath;
    const bool smallOk = small.findPath(glm::vec3(-35.0f, 0.0f, -35.0f),
        glm::vec3(35.0f, 0.0f, 35.0f), smallPath);
    std::printf("[nav-unit] small map span=%.1f tiles=%d path ok=%d waypoints=%zu\n", small.span(),
        smallTiles, smallOk ? 1 : 0, smallPath.size());
    check("small_map_config", small.ready() && small.span() >= 96.0f && smallTiles > 0 &&
        smallOk && smallPath.size() >= 2u);

    // Engine-style barrier: 6 rotated stone walls at x=2 (map 192 m), agent radius
    // included in the boxes.
    NavGrid barrierNav;
    SdfGridConfig mapCfg = cfg;
    mapCfg.gridX = 12;
    mapCfg.gridZ = 12;
    SdfWorld mapWorld;
    mapWorld.init(mapCfg, 1337u);
    const float mapHalf = 0.5f * (mapWorld.boundsMax().x - mapWorld.boundsMin().x) + 2.0f;
    barrierNav.configure(glm::vec3(0.0f), mapHalf, 0.5f, 42.0f);
    std::vector<NavGrid::Obstacle> barrier;
    for (float wz : {-1.1f, 0.8f, 2.7f, 4.6f, 6.5f, 8.4f}) {
        NavGrid::Obstacle o;
        o.min = glm::vec2(2.0f - 0.2f - 0.3f, wz - 1.0f - 0.3f);
        o.max = glm::vec2(2.0f + 0.2f + 0.3f, wz + 1.0f + 0.3f);
        barrier.push_back(o);
    }
    barrierNav.setObstacles(barrier);
    barrierNav.rebuild(mapWorld);
    std::vector<glm::vec3> barrierPath;
    const bool barrierOk = barrierNav.findPath(glm::vec3(-5.0f, 0.06f, 2.8f),
        glm::vec3(6.0f, 0.03f, 2.8f), barrierPath);
    const float barrierLen = pathLength(barrierPath);
    std::printf("[nav-unit] barrier ok=%d len=%.2f waypoints=%zu blocked=%d\n", barrierOk ? 1 : 0,
        barrierLen, barrierPath.size(), barrierNav.walkableAt(glm::vec3(1.75f, 0.0f, 2.75f)) ? 0 : 1);
    check("barrier_detour", barrierOk && barrierLen > 13.2f &&
        !barrierNav.walkableAt(glm::vec3(1.75f, 0.0f, 2.75f)));

    // Terrain dome blocks the direct route; carving a channel through it opens a
    // new walkable cut with only partial tile rebuilds.
    SdfWorld domeWorld;
    CsgOp domeOp;
    domeOp.type = CsgOpType::AddSphere;
    domeOp.center = glm::vec3(60.0f, 0.0f, 0.0f);
    domeOp.radius = 12.0f;
    domeWorld.init(cfg, 1337u, {domeOp});
    NavGrid domeNav;
    domeNav.configure(glm::vec3(0.0f), 130.0f, 0.5f, 42.0f);
    domeNav.rebuild(domeWorld);
    std::vector<glm::vec3> domeBefore;
    const bool domeBeforeOk = domeNav.findPath(glm::vec3(-5.0f, 0.06f, 2.8f),
        glm::vec3(80.0f, 0.0f, 0.0f), domeBefore);
    const float domeBeforeLen = pathLength(domeBefore);
    CsgOp carveOp;
    carveOp.type = CsgOpType::CarveBox;
    carveOp.bmin = glm::vec3(46.0f, -0.35f, -14.0f);
    carveOp.bmax = glm::vec3(74.0f, 14.0f, 14.0f);
    domeWorld.applyOp(carveOp);
    domeNav.markDirtyRegion(carveOp.bmin, carveOp.bmax);
    const int domeDirty = domeNav.dirtyTileCount();
    const int domeRebuilt = domeNav.rebuildDirty(domeWorld);
    std::vector<glm::vec3> domeAfter;
    const bool domeAfterOk = domeNav.findPath(glm::vec3(-5.0f, 0.06f, 2.8f),
        glm::vec3(80.0f, 0.0f, 0.0f), domeAfter);
    const float domeAfterLen = pathLength(domeAfter);
    std::printf("[nav-unit] dome before ok=%d len=%.2f after ok=%d len=%.2f dirty=%d rebuilt=%d "
                "ratio=%.3f\n",
        domeBeforeOk ? 1 : 0, domeBeforeLen, domeAfterOk ? 1 : 0, domeAfterLen, domeDirty,
        domeRebuilt, domeAfterLen / std::max(domeBeforeLen, 0.01f));
    check("dome_blocks_direct", domeBeforeOk && domeBeforeLen > 87.0f);
    check("dome_carve_partial", domeDirty > 0 && domeRebuilt == domeDirty &&
        domeRebuilt < domeNav.totalTiles() / 16 && domeNav.ready());
    check("dome_carve_shortcut", domeAfterOk && domeAfterLen < domeBeforeLen * 0.96f &&
        domeAfterLen < 87.0f);

    std::printf("[nav-unit] cases=%d failures=%d -> %s\n", cases, ok ? 0 : 1,
        ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
