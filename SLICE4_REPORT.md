# Slice 4 — Release Gate Report (`vk_triangle`)

Generated from the `windows-x64-release` executable at 1920x1080 with deterministic
`--frames` captures (`dt = 1/60`, `mouseDxPx = 0`, `mouseDyPx = 0`), plus the live
interactive Release build.

## 1. Build, dependencies and physics configuration

| Item | Value |
|---|---|
| Preset | `windows-x64-release` (MSVC 19.51 / VS 2026, Windows SDK 10.0.26100) |
| Release flags | `/O2 /Ob2 /DNDEBUG` (CMake `CMAKE_CXX_FLAGS_RELEASE`) |
| Jolt flags | `Jolt` target adds `/fp:precise` (CMakeLists `if(TARGET Jolt) target_compile_options(Jolt PRIVATE /fp:precise)`) |
| Jolt | `v5.7.0`, commit `cf16769bb0ede9c45d57d06068ff0689e9702f5c`; GPU backends DX12 / VK / MTL OFF; no removed legacy flags |
| Quaternion asserts | **zero** normalized-quaternion asserts in any Release run (sandbox headless, sandbox interactive, Sponza) |
| Dear ImGui | tag `v1.93.1` (`IMGUI_VERSION_NUM 19310`), `imgui_impl_sdl3` + `imgui_impl_vulkan`, dynamic rendering, descriptor pool 32 sets, swapchain-resize re-init |
| Physics threading | interactive: `physicsThreads = 0` -> hardware threads - 1 -> `JobSystemThreadPool (15 threads)`; `--frames` capture: `JPH::JobSystemSingleThreaded(4096)` |
| Fixed step | `physicsSubstepDt = 1/60 s`, accumulator clamped `dt <= 0.05 s`, max 4 substeps/frame |
| New CLI / cfg | `--fullscreen on\|off` (also `F11`), `--run-seconds N` (interactive auto-exit, 0 = until closed); cfg keys `fullscreen`, `runSeconds` |

## 2. Release timings @ 1920x1080

### Sandbox default (90 frames, `--scene sandbox --sandbox-body-count 0 --weather rain`)

GPU per-pass (ms/frame): **total 1.526** — cull 0.012, visibility 0.171, rain_depth 0.015,
rain_update 0.002, resolve 1.075 (incl. cloud shadows + wetness/POM), composite 0.054,
exposure 0.024, taa 0.077, rain_render 0.035, tonemap 0.027, hiz 0.033.

CPU (ms/frame): totalUpToRender **0.269** — TLAS update 0.242, Jolt step 0.027 (8 dynamic
props), DC mesh 0, MeshShape swap 0, chunk BLAS 0.

### Sandbox carve + collapse burst (120 frames, scripted frame-60 crater/tunnel + keep collapse)

14 chunks rebuilt over 4 dirty frames (max 4 dirty BLAS builds/frame, deferred destroy 14).

CPU (avg over all 120 frames): totalUpToRender **0.840** — DC mesh 0.266 (= ~31.9 ms total
for 14 chunks, ~2.3 ms/chunk avg), MeshShape swap 0.086 (~10.3 ms / 14 = 0.74 ms/chunk),
chunk BLAS build 0.043 (~5.2 ms / 14 = 0.37 ms/chunk), Jolt step 0.210 (26 dynamic bodies),
TLAS update 0.234. `blasBuilds=102`, `tlasBuilds=121`, `activateAABoxCalls=82`,
`rainDepthDirtyHooks=5`, `deferredDestroyed=14`, `maxDirtyBlasPerFrame=4`.

GPU per-pass (ms/frame): **total 1.393** — cull 0.012, visibility 0.112, rain_depth 0.017,
rain_update 0.003, resolve 0.977, composite 0.040, exposure 0.020, taa 0.072,
rain_render 0.034, tonemap 0.076, hiz 0.029.

### Sponza regression (`--scene sponza --weather rain --lens-drops on`, 60 frames)

GPU per-pass (ms/frame): **total 1.366** — cull 0.015, visibility 0.113, rain_depth 0.009,
rain_update 0.001, resolve 0.775, composite 0.239, exposure 0.023, **taa 0.091**,
rain_render 0.038, tonemap 0.027, hiz 0.035; visible draws 2622 / 3480; 69 textures
preloaded in 2.3 s total process time (incl. 60 frames + screenshot).

### Prior Debug Sponza `taa` outlier (0.529 ms)

Root cause: not a shader/weather/POM/lens-drop bug. The 0.529 ms value came from a Debug
(validation-enabled) run at 1080p with cold GPU clocks; at 1280x720 the same pass was
0.041 ms. In Release at 1080p `taa` is 0.091 ms on Sponza and 0.072–0.104 ms on sandbox,
i.e. linear in resolution (~2.25x pixels vs 720p -> ~0.09 ms) and stable across the
weather/lens/POM paths, so no fix was required beyond the Release build.

## 3. Inside / outside transitions (lens drops gate + rain occlusion)

Logged `[lens] frame N` values (`--weather rain --lens-drops on`):

| Camera | camExposed | wetness | drop window [winMin,winMax] | drainY |
|---|---|---|---|---|
| Courtyard outside (5, 4.6, 14) f30 / f60 | 1.00 / 1.00 | 0.175 / 0.350 | [0.00, 0.48] / [0.00, 0.98] | 0.00 (accumulating) |
| Inside keep (-4.4, 1.7, -2.6) f0 / f30 / f60 | 0.00 / 0.00 / 0.00 | 0 / 0 / 0 | [t, t] gate closed | 0.01 / 0.23 / 0.46 |
| Inside cave mouth (18, 6.2, 14) f0 / f30 / f60 | 0.00 / 0.00 / 0.00 | 0 / 0 / 0 | [t, t] gate closed | 0.01 / 0.23 / 0.46 |

- `camExposed` comes from the overhead `rain_depth.comp.glsl` ray-query probe against the
  live TLAS. Both `roof_slope`/`wood_floor` and the carved rock roof return `0.00`
  immediately (frame 0), i.e. shelter is recognised right at the cave mouth, not only
  deep under the rear overhang.
- Gate closed means no new droplets spawn (`winMin == winMax`); existing drops drain
  (`drainY` ramps 0 -> 1.6 max) and `wetness` decays to 0. Stepping outside flips
  `camExposed` to 1.0, the window grows and wetness builds.
- Cave roof thickness: ridge dome `capH = 9.15 + 0.30*sin(...)` = 8.85..9.45 m over the
  tunnel ceiling at 7.6 m -> **1.25..1.85 m solid rock roof (2.5–3.7 voxels)** continuously
  for |z| <= 19.95 inside the corridor (x 15.5..20.5, z -20..20). The dome drops steeply
  over the last 0.5 m so both portals stay open; no thin translucent shell.
- `rain_depth` refresh: `onChunkDirty` -> `invalidateWorldAABB` + `rainDepthDirty_`; the
  rain-depth compute pass runs every frame while rain is active and counts refreshes
  (`rainDepthDirtyHooks` in the final log). Carved chunks raise the count (5 hooks in the
  carve run), so the dry cave / wet new ground update live.
- Rain streak depth test added (`rain.frag.glsl` samples `viewZTex`): particles in open
  air behind walls/roofs/hills are discarded, so sheltered interiors stay dry while the
  view through the doorway / cave mouth still shows rain outside.

## 4. Texture pipeline (2048 vs 4096) and real CC0 4K props

### Texture load breakdown (Release, terrain 28 maps + 6 prop models / 19 maps)

| | `--max-tex-size 2048` (default) | `--max-tex-size 4096` |
|---|---|---|
| Terrain 28 maps load | 909–964 ms (parallel decode 806–829 ms on 8 threads; sum_decode 3839–3986 ms; sum_downsample 1673–1820 ms; batch_upload 97–129 ms) | 1125 ms (parallel decode 650 ms; sum_decode 3824 ms; sum_downsample/flip 615 ms; batch_upload 468 ms) |
| Prop models (6 glTF, 19 maps) | 1395 ms total (157–359 ms per model) | 1212 ms total (131–283 ms per model) |
| Terrain texture VRAM | 597.33 MiB | 2389.33 MiB |
| Prop texture VRAM | 405.33 MiB | 1621.33 MiB |
| **Combined texture VRAM** | **1002.66 MiB** | **4010.66 MiB** |
| Whole process (4–12 frames) | ~4.1 s | ~3.8 s |

4096 loads slightly faster because CPU box-downsampling is skipped (the remaining
615 ms "down" time at 4096 is the normal-map green-channel flip pass). Optimisations
landed: byte-LUT box downsample (sRGB->linear 256-entry LUT, linear->sRGB 4096-entry LUT,
no per-sample `pow`), parallel decode across 4 workers per model, one batched bindless
upload + mip chain per model, persistent shared default sampler (fixed 12 leaked
`VkSampler` objects and the `VUID-vkDestroyDevice-device-05137` error), image-based
texture dedupe (Lantern_01 6 -> 4 uploads), normal maps re-normalised after downsample
and G-flipped (`textureNormalFlipY`), albedo/emissive in `VK_FORMAT_R8G8B8A8_SRGB`,
data maps in `VK_FORMAT_R8G8B8A8_UNORM`. No OOM, 0 validation errors.

### Downloaded prop models (`assets_src/models/<id>/<id>_4k.gltf`, 4K textures kept on disk)

All from Poly Haven, license **CC0-1.0**, normal maps `nor_gl` = OpenGL +Y (G flipped on
load to match the engine tangent basis), glTF units metres. Recorded in
`assets_src/ASSETS_MANIFEST.json` (`models[]`) with source URL, triangles, bounds, file
sizes and `.meta.json` path.

| AssetID | Model | URL | Tris | Collider (`.meta.json`) | Body | Disc tex | Upload @2048 | Shared BLAS | Instances |
|---|---|---|---|---|---|---|---|---|---|
| 4005 | wine_barrel_01 | https://polyhaven.com/a/wine_barrel_01 | 10,820 | `box` (mass 32, fric 0.55) | dynamic | 3 x 4096² | 2048² | 1 | 3 (2 courtyard, 1 keep) |
| 4004 | treasure_chest | https://polyhaven.com/a/treasure_chest | 103,330 | `box` (mass 40) | dynamic | 3 x 4096² | 2048² | 1 | 3 (2 courtyard, 1 keep) |
| 4000 | Lantern_01 | https://polyhaven.com/a/Lantern_01 | 33,902 | `box` (mass 2.5) | anchored static | 4 x 4096² (inc. glass BLEND) | 2048² | 1 | 2 (flank doorway, 1.6x) |
| 4001 | boulder_01 | https://polyhaven.com/a/boulder_01 | 66,122 | `convex` (mass 900) | anchored static | 3 x 4096² | 2048² | 1 | 4 (cave mouth, 1.15–1.8x) |
| 4002 | fern_02 | https://polyhaven.com/a/fern_02 | 6,232 | `box`, `isFoliageOrFabric=true` | anchored static | 3 x 4096² | 2048² | 1 | 5 (stone edges + cave mouth) |
| 4003 | folding_wooden_stool | https://polyhaven.com/a/folding_wooden_stool | 6,324 | `box` (mass 5) | dynamic | 3 x 4096² | 2048² | 1 | 2 (1 keep, 1 courtyard) |

- 19 placed copies share **6 unique BLASes**. Sandbox totals: 128 unique meshes ->
  88 BLAS (68 active SDF chunks + 11 medieval kit pieces + 3 sandbox primitives +
  6 glTF models), 134 TLAS instances default (262 in interactive with the 128 primitives).
- `.meta.json` sidecars: `assets_src/models/<id>/<id>.meta.json`; procedural sidecars in
  `assets_src/medieval/*.meta.json`, `assets_src/sandbox/*.meta.json`.
- Procedural stand-ins removed: `brazier`, `urn`, `barrel`, `boulder` lathe meshes were
  deleted from `makeMedievalPieceMesh` and their sidecars removed; the courtyard, keep
  interior and cave mouth now use only the downloaded CC0 models above.
- Note: `fern_02` glTF is authored `alphaMode=MASK` but references JPG diffuse without an
  alpha channel (Poly Haven ships the cutout in a separate `Alpha` map not referenced by
  the glTF), so the foliage renders as solid frond geometry; `isFoliageOrFabric=true` and
  alpha-mask support in `visibility.frag`/`resolve.frag` are in place for future cutout
  textures.
- POM: enabled by default (`pom=1 scale=0.06 layers 12..40 fade 14..42 selfShadow=1 steps 12 strength=0.80`),
  skipped on triplanar terrain and `isFoliageOrFabric` surfaces (flag check in resolve).

## 5. Dear ImGui, hotkeys and SceneManifest round-trip

- ImGui panel (`F1` / backtick) renders via dynamic rendering after the meshlet frame
  (`build/slice4_imgui.png` shows 155.4 FPS, live Release timings, World & Builder,
  Weather & Lens Drops, Graphics & Optics, Terrain & Perf Stats, palette buttons 1-0,
  Save F6 / Load F7 / Reset F8, Reload F5; Slice 5 GI/NRD/SHaRC controls marked pending).
- Input isolation: `WantCaptureMouse` / `WantCaptureKeyboard` gate mouse-look, click
  sculpting, prop spawning and game hotkeys while the panel is open (code path in
  `updateInteractiveCamera` / SDL event switch); headless captures cannot exercise
  real cursor input, so this is verified by inspection rather than by a scripted click.
- Hotkeys: `Tab` fly/walk, `R` rotate 90 deg, `1-9`/`0` palette, `F1` ImGui, `F5`
  reload cfg (keeps `LensDropRuntimeState` — settings only, runtime object untouched),
  `F6` save manifest, `F7` load manifest live, `F8` reset starter site, `F11` fullscreen,
  `Esc` quit. `--script-hotkeys "F6@118"` exercised the save path in the gate run.
- Round trip: `build/slice4_roundtrip.scene.json` (saved at frame 118 of the scripted
  carve + collapse run): ops=3, instances=66 (40 anchored + 26 dynamic incl. 18 collapsed
  rubble), customAssets=6, materialOverrides=1, playerPose present, hash
  `f1292e592f98f35b`. Reloaded with `--scene-file build/slice4_roundtrip.scene.json --jolt on`
  for 60 frames: loaded cleanly (68/108 chunks, 134 instances, BLAS 88), hash after =
  `ca4de5d41a52a185` (rubble keeps settling); frame-10 check `anchored=40 dynamic=26
  anchoredMoved=0 maxDynamicStep=0.0584 m`; **max resting-body position drift over 60
  frames = 0.00000 m** (47 resting/anchored instances), anchored drift 0.00000 m.
- Backward compatibility: `build/sandbox_carved.scene.json` (Slice 3, no `anchored` /
  `customAssets` / `playerPose` fields) loads cleanly: ops=2, instances=128, hash
  `550f28bcb3fced7e`, 196 render instances (128 dynamic bodies), 0 validation errors.

## 6. Captures (Release, 1920x1080, 0 Vulkan validation errors)

| File | Flags (besides `--scene sandbox --width 1920 --height 1080 --sandbox-body-count 0 --weather rain`) |
|---|---|
| `build/slice4_showcase_outside.png` | `--frames 90 --eye 0,4.5,34 --look 11.2,2.6,6.2` (default config, POM on, keep + courtyard + enclosed cave mouth) |
| `build/slice4_showcase_inside_keep.png` | `--frames 70 --lens-drops on --eye -4.4,1.7,-2.6 --look -4.0,1.5,0.4` (dry interior, camExposed 0) |
| `build/slice4_showcase_cave.png` | `--frames 70 --lens-drops on --eye 18,6.2,14 --look 18,5.5,30` (inside cave mouth, camExposed 0, clean seams) |
| `build/slice4_collapse.png` | `--frames 120 --sandbox-scripted-demo on --sandbox-collapse on --lens-drops on --eye 5,4.6,14 --look -4.5,3.2,-1.5 --quick-save build/slice4_roundtrip.scene.json --script-hotkeys F6@118` |
| `build/slice4_imgui.png` | `--frames 30 --imgui on --imgui-open on --eye 5,4,13 --look -3,3,0` |
| `build/slice4_props_4k_closeup.png` | `--frames 40 --lens-drops on --eye 5.5,1.4,8.8 --look -1.8,0.55,2.6` |
| `build/slice4_release_sponza.png` | `--scene sponza --weather rain --lens-drops on --frames 60` |
| `build/slice4_roundtrip.scene.json` | saved manifest (see section 5) |

## 7. Validation status and pending work

- Vulkan validation errors: **0** across `--scene sandbox` and `--scene sponza` in all
  headless Release runs (validation layers ON in non-interactive mode). The only
  validation output is the pre-existing `WARNING-CoreValidation-AllocateDescriptorSets-
  WrongType` warning emitted when the bindless descriptor pool is created (warning, not
  an error). Interactive Release runs with validation OFF (NDEBUG).
- Slice 5 (`2B-1` hit-material GI, `2B-2` NRD runtime dispatch, SHaRC) is still pending:
  `gi_query`, `reblur`, `sigma`, `sharc_update`, `sharc_resolve` all report 0.000 ms and
  the ImGui controls are tagged "Pending Slice 5". `slice4_showcase_cave.png` therefore
  shows raster/resolve lighting, not denoised GI.

## 8. Interactive controls (running Release build)

Launch:

```
build\windows-x64-release\vk_triangle.exe --scene sandbox --weather rain --lens-drops on --player-mode walk --imgui on --fullscreen on --run-seconds 120
```

- `W A S D` move, mouse look, `Space` jump (walk mode) / `Space` up `Ctrl` down (fly)
- `Tab` toggle fly / grounded walk, `F11` fullscreen on/off, `Esc` quit
- `LMB` primary tool (carveSphere / build / impulse depending on tool), `RMB` addSphere,
  mouse wheel brush radius, `R` rotate 90 deg, `1-9`/`0` palette select
- `F1` / backtick toggle ImGui panel (cursor unlocks, game input suppressed while open)
- `F5` reload `.cfg` (keeps lens runtime state), `F6` save quicksave manifest,
  `F7` load quicksave manifest live, `F8` reset starter site
- `--run-seconds N` auto-exits cleanly after N seconds (0 = run until closed)
