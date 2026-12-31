# Slice 3 Verification Report — Dynamic World

Build: `windows-x64-debug` (Debug, MSVC 19.51 / Windows SDK 10.0.26100).
Verification environment: NVIDIA GeForce RTX 5080, Vulkan validation ON.

## 1. Jolt Physics

- Tag: `v5.7.0`
- Commit: `cf16769bb0ede9c45d57d06068ff0689e9702f5c`
- FetchContent: `SOURCE_SUBDIR Build`, `JPH_BUILD_SHARED_LIBS=OFF`,
  `INTERPROCEDURAL_OPTIMIZATION=OFF`.
- GPU backends disabled: `JPH_USE_DX12=OFF`, `JPH_USE_VK=OFF`, `JPH_USE_MTL=OFF`.
- No removed legacy flags (`JPH_NO_DEBUG`, `JPH_USE_STD_VECTOR`,
  `mDeterministicSimulation`) were passed.
- MSVC: `/fp:precise` is applied to the `Jolt` target. This gate ran in Debug
  (no `/O2 /fp:fast` normalized-quaternion assert was hit); no v5.6.0 fallback
  was needed.
- Determinism: `JPH::JobSystemSingleThreaded(4096)` and fixed `1/60 s` substeps
  in headless capture mode (`--frames` forces deterministic `dt`).
- Shape build: per active chunk static `MeshShape` with
  `MeshShapeSettings::EBuildQuality::FavorBuildSpeed`; dynamic bodies use
  `.meta.json` collider descriptors (`box`, `convex` sphere, `capsule`).

## 2. Thin Asset & Scene Data Contract

- Registry: `src/asset_contract.{h,cpp}` (`AssetID`, `MeshHandle`,
  `AssetRegistry`, `AssetMeta`, `SceneManifest`, `sceneManifestHash`).
- Sandbox registry summary (final 108-chunk world):
  - `uniqueMeshes = 111` (108 procedural SDF chunks + 3 prop meshes)
  - `assets = 111` (108 chunk assets + box/sphere/capsule assets)
  - `renderInstances = 197` (69 active chunks + 128 dynamic bodies)
- Shared BLAS count vs instances:
  - `BLAS = 72` active (69 active chunk BLAS + 3 shared prop BLAS)
  - 3 prop BLASes are shared by 128 placed body instances; every terrain chunk
    has its own unique BLAS (empty chunks have no BLAS).
  - `TLAS instances = 197`, rebuilt every frame; one BLAS per unique static mesh.
- `.meta.json` sidecars:
  - `assets_src/sandbox/box.meta.json`
  - `assets_src/sandbox/sphere.meta.json`
  - `assets_src/sandbox/capsule.meta.json`
  Loaded and printed by the sandbox as `[asset] meta ...` lines.
- Directory separation: `assets_src/` (raw assets + sidecars) and
  `assets_cooked/` (reserved for future headless cooker); both are copied next
  to the executable by CMake.
- `SceneManifest` round-trip:
  - Saved post-frame-60 manifest: `build/sandbox_carved.scene.json`
  - Save line: `saved manifest ... ops=2 instances=128 hash=99878e6fecb53e39`
  - Reload via `--scene-file build/sandbox_carved.scene.json`:
    `loaded manifest ... ops=2 instances=128 hash=99878e6fecb53e39`
  - Reconstructed world: `activeChunks=69/108`, `uniqueTriangles=107010`,
    `renderInstances=197`, `bodies=128`, `csgOps=2` — identical to the carved
    runtime world. (Round-trip check ran with `--jolt off` so body transforms
    stayed exactly at manifest values.)
- Config/CLI/F5: `sceneMode`, `sceneManifestPath`, `sceneManifestSavePath`,
  `assetSrcDir`, `assetCookedDir`, `chunkGridSize`/`chunkGridX/Y/Z`,
  `chunkSize`, `voxelSize`, `terrainSeed`, `maxDirtyChunksPerFrame`,
  `sandboxBodyCount`, `physicsSubstepDt`, `sandboxScriptedDemo`,
  `triplanarScale`, `slopeThreshold`, `cavityStrength` are wired through
  defaults -> `assets/optics.cfg` -> `assets/lighting.cfg` ->
  `--render-config` -> CLI overrides -> F5 reload. A live config change from
  `2x2x2`/8 bodies to `3x2x3`/12 bodies rebuilt buffers, BLAS/TLAS and
  descriptor set in place with 0 validation errors.

## 3. Chunks, Mesh, Memory, Live BLAS/TLAS

Terrain SDF: 6x3x6 grid, 32^3 chunks sampled at 33^3 with shared seam apron,
0.5 m voxels, world bounds (-48,-16,-48)..(48,32,48).

| Metric | Before carve (frame 55) | After carve + reload |
|---|---|---|
| Active chunks | 69 / 108 | 69 / 108 |
| Unique vertices | 62,490 | 65,148 |
| Unique triangles | 101,980 | 107,010 |
| Render instances | 197 | 197 |
| Dynamic bodies | 128 | 128 |
| AS/manager VRAM | 8.68 MB | 9.09 MB |
| Active BLAS | 72 | 72 |
| Max dirty chunk BLAS builds/frame | 0 | 4 |
| Deferred AS/buffer destroys | 0 | 14 |

- Runtime CSG edits: `carveSphere` crater at `(0,-2.5,0)` radius `5.5` and
  `carveBox` tunnel `(15.5,4.8,-20)..(20.5,9.2,20)` at frame 60; 14 dirty
  chunks (including border neighbors) were processed over 4 frames, never
  exceeding 4 dirty chunk BLAS builds/frame.
- Chunk replacement BLASes use `VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR`.
  Empty chunks remove their BLAS; superseded vertex/index/AS allocations are
  retired after `MAX_FRAMES_IN_FLIGHT = 2` frames (`deferredDestroyed=14`,
  zero in-flight validation errors).
- TLAS is rebuilt every frame from active chunks + shared-BLAS prop instances.
- Dual Contouring: QEF solve with central-difference gradients, Surface Nets
  averaging fallback for degenerate/edge cells, outward winding, degenerate
  triangle culling, seam edges emitted exactly once by lower-cell owner.
- Triplanar terrain PBR is driven by `FrameUBO.terrainParams0` (scale, slope
  threshold, cavity strength) with baked SDF cavity carried in vertex UV.x;
  POM is skipped for triplanar and `isFoliageOrFabric` materials.

## 4. Timings

### GPU timings (ms/frame, timestamp profile from final gate logs)

| Pass | Before (55f) | After (120f) | Tunnel (179f) | Sponza regression (60f) |
|---|---:|---:|---:|---:|
| cull | 0.009 | 0.010 | 0.011 | 0.011 |
| visibility | 0.036 | 0.035 | 0.037 | 0.083 |
| rain_depth | 0.000 | 0.001 | 0.000 | 0.009 |
| rain_update | 0.000 | 0.000 | 0.000 | 0.001 |
| resolve | 0.461 | 0.455 | 0.291 | 1.743 |
| gi_query | 0.000 | 0.000 | 0.000 | 0.000 |
| reblur / sigma | 0.000 | 0.000 | 0.000 | 0.000 |
| composite | 0.046 | 0.073 | 0.033 | 0.138 |
| exposure | 0.017 | 0.019 | 0.019 | 0.026 |
| taa | 0.067 | 0.069 | 0.076 | 0.529 |
| rain_render | 0.000 | 0.000 | 0.000 | 0.060 |
| tonemap | 0.027 | 0.028 | 0.027 | 0.075 |
| hiz | 0.029 | 0.038 | 0.031 | 0.032 |
| **total** | **0.692** | **0.728** | **0.524** | **2.707** |

### CPU timings (avg/frame, Debug build, includes carve bursts in averages)

| Item | Before (55f) | After (120f) | Tunnel (179f) |
|---|---:|---:|---:|
| DC meshing | 0.000 | 5.296 | 3.416 |
| Jolt step | 8.034 | 8.834 | 9.037 |
| MeshShape swap | 0.000 | 0.934 | 0.606 |
| chunk BLAS builds | 0.000 | 0.130 | 0.059 |
| TLAS update | 0.584 | 0.701 | 0.574 |
| total up to render | 8.618 | 15.894 | 13.692 |

Rain-depth refresh is measured by the GPU `rain_depth` pass and triggered by
the `rainDepthDirty_` hook (5 refreshes in the carved runs: initial + 4 dirty
frames). CPU timings are Debug/optimized-off; DC meshing is concentrated in
the 14-chunk carve burst across frames 60-63.

## 5. Hooks / Waking / Seams / Validation

- `ActivateBodiesInAABox`: `activateAABoxCalls` went from 69 initial chunk
  shape registrations to 83 after the 14 dirty chunk swaps; bodies in the
  crater were woken and fell (`craterBodies=56` at frame 120, `57` at frame
  179, where crater bodies are below y=-0.15 within 6 m of the pad center).
- Chunk-seam check: seam edges are owned once by the lower-cell chunk and the
  shared 33^3 sample plane provides identical corner values/gradients;
  `slice3_after_carve.png` and `slice3_tunnel_gi.png` show continuous terrain
  and tunnel walls with no visible cracks or holes at chunk seams.
- `onChunkDirty(bmin, bmax)` is called for every remeshed dirty chunk; it
  forwards the AABB to `invalidateWorldAABB` (SHaRC invalidation queue) and
  sets `rainDepthDirty_`, causing the overhead rain-depth map to refresh on
  the next recorded frame. This is what keeps carved caves dry / exposed
  ground wet and updates lens-drop sky exposure when entering/leaving caves.
- Vulkan validation errors: **0** in `run_slice3_before.log`,
  `run_slice3_after.log`, `run_slice3_tunnel.log`, `run_slice3_roundtrip.log`,
  `run_sponza_regression.log`, and `run_sandbox_reload_f5.log` (live rebuild).

## 6. Captures and Pending Items

- `build/slice3_before_carve.png` — frame 55, 1920x1080, deterministic dt,
  `--lens-drops off`, camera `eye 0,9,30 look 2,3,0`.
- `build/slice3_after_carve.png` — frame 120, same camera, crater visible with
  fallen bodies.
- `build/slice3_tunnel_gi.png` — frame 179, camera `eye 18,7,30 look 18,6.8,0`
  looking into/through the carved tunnel.
- `build/sponza_regression.png` — `--scene sponza`, frame 60, rain/wetness/POM/
  lens drops enabled, camera `eye 3,1.65,0 look -8.5,1.65,0`.
- `build/sandbox_carved.scene.json` — post-frame-60 manifest for round-trip.

Pending / honest status: **2B-1 / 2B-2** (hit-material GI and NRD runtime
dispatch) are still pending in this tree; default `assets/lighting.cfg` keeps
`giEnabled=false`, `denoiserEnabled=false`, `sharcEnabled=false`. The tunnel
capture therefore shows live TLAS-updated ray-traced sun shadows and direct
shading, not denoised GI bounce. The Slice 3 TLAS/onChunkDirty hooks are in
place for GI/SHaRC/NRD when those passes are enabled.
