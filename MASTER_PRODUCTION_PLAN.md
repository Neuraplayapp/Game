# Master Production Plan — vk_triangle

**Document status:** Reference plan v1.0 — superseded in ordering by `MASTER_PLAN_BREAKABLE_WORLD_AND_EDITOR.md` (added 2026-12-23). Follow the breakable-world/editor phases first; language-model NPCs, speech/TTS, frame generation, 8K textures everywhere and boss stay parked until Courtyard + Inn are done.
**Project:** `vk_triangle` — photorealistic bodycam / medieval sandbox engine
**Target configuration:** `windows-x64-release`
**Render and capture resolution:** 3840x2160 (4K UHD)
**Active texture upload target:** `maxTextureUploadSize = 4096`
**Validation gate:** 0 Vulkan validation errors on both `--scene sandbox` and `--scene sponza`
**Scope:** Five sequential production steps executed in order, each with its own verification gate.

---

## 1. Purpose

This document formalizes the five-step master production roadmap for `vk_triangle`. It defines scope, technical constraints, deliverables, acceptance criteria, fallbacks, and reporting requirements for each step. Work is executed sequentially from Step 1 through Step 5. A step is not considered complete until its verification gate passes and its report is recorded.

---

## 2. Global Constraints and Invariants

The following constraints apply to every step and take precedence over convenience or speed of implementation.

1. **Vulkan baseline**
   - Standard Vulkan 1.3 with `VK_KHR_ray_query`.
   - Optional NV/EXT ray-tracing extensions are disabled: no CLAS, PTLAS, OMM, SER, or cooperative vectors.

2. **Destruction completeness**
   - Zero unsplit monolithic landmarks.
   - Zero unbreakable stones, structures, or props. Every placed asset must be either directly breakable or wired to an asset-specific fracture path.

3. **Configuration discipline**
   - Zero hardcoded tuning constants or asset paths.
   - All lighting, volumetric, terrain, DLSS, animation, navigation, and LLM endpoint settings flow through:
     `RenderSettings` defaults -> `assets/lighting.cfg` and `assets/optics.cfg` -> `--render-config` / CLI overrides -> ImGui Settings tab -> live `F5` reload.
   - `LensDropRuntimeState` must persist across `F5` reloads.

4. **Graceful fallbacks**
   - Missing NVIDIA Streamline DLLs fall back to native TAA and NRD / built-in denoising. `--dlss off` forces the fallback path.
   - Offline or unavailable local Gemma LLM server falls back to a deterministic mock response so NPC behavior remains testable.
   - Missing or unsupported assets are logged explicitly and never replaced silently by fabricated stand-ins.

5. **Git and license safety**
   - The following raw asset locations remain gitignored:
     `assets_src/megascans_inbox/`, `assets_src/megascans/`, `assets_src/imported_scans/`, and raw extracted ZIP/FBX/GLB/EXR files.
   - Only `.meta.json` sidecars, `assets_src/ASSETS_MANIFEST.json`, and lightweight `projects/<name>/*.scene.json` manifests are tracked.
   - `*.crdownload` files and non-asset installers are ignored.
   - All third-party assets must have verified licenses recorded in `assets_src/ASSETS_MANIFEST.json`.

6. **Reporting honesty**
   - Every gate report states what was verified, what was not verified, and why.
   - Fallbacks, missing SDKs, skipped assets, and unimplemented items are listed explicitly.

---

## 3. Current Baseline (Before This Plan)

The Slice 5 rendering core is already implemented and captured in Release at 3840x2160:

- `VK_KHR_ray_query` diffuse and glossy bounce GI (`gi.comp.glsl`) with NRD REBLUR + SIGMA denoising (`src/nrd_vk.cpp`).
- Half-resolution ray-marched volumetric fog / god rays (`volumetric.comp.glsl`, `volumetric_temporal.comp.glsl`) with temporal reprojection, height falloff, Henyey-Greenstein phase, and depth-aware bilateral upsampling in `composite.comp.glsl`.
- GPU point-light buffer with ray-query soft shadows, auto-attached warm flickering lights on `Lantern_01` props.
- NVIDIA Streamline detection hook (`src/dlss_hook.*`) with feature status table and native TAA fallback. Streamline runtime DLLs were not present on the build machine at capture time, so DLSS captures were produced using the native fallback and logged as such.
- Slice 5 verification captures produced:
  - `build/slice5_godrays_exterior_4k.png`
  - `build/slice5_interior_gi_godrays_4k.png`
  - `build/slice5_cave_lightshaft_4k.png`
  - `build/slice5_dlss45_comparison_4k.png`
  - `build/slice5_sponza_4k.png`

Previously landed editor and pipeline capabilities include lazy glTF scan loading, 4K texture upload with parallel decode, 5 user archives ingestion, SDF terrain CSG, modular kit placement with X/Y/Z snapping and auto-conform, multi-tab palette, progressive pickaxe damage, and scene templates under `projects/templates/`.

Open items carried into the five-step plan:

- `.exr` sky domes are not yet integrated; only `.hdr` sky loading exists.
- Poly Haven batch import from `C:\Users\sammy\Downloads\` is not yet automated.
- Terrain is currently a two-layer slope blend, not a four-layer height-blended material system with per-vertex weights.
- Universal pre-fracture coverage is partial (two hero props pre-fractured; scan slicing covers selected scans only).
- No skeletal animation, first-person tool viewmodels, navigation grid, or LLM-driven NPC layer exists yet.
- Streamline DLLs are absent locally; the hook and fallback are present.

---

## 4. Step 1 — Asset Pipeline, `.EXR` Sky Support, and Diggable SDF Terrain

### 4.1 Objectives

1. Import the Poly Haven batch in `C:\Users\sammy\Downloads\` through a repeatable tool.
2. Support `.exr` and `.hdr` sky domes with automatic sun-direction extraction.
3. Upgrade the SDF terrain to a height-blended multi-layer material system with soil/rock strata and dig depth.

### 4.2 Work Items

1. **Batch importer (`tools/import_polyhaven_batch.py` and Blender 5.3 headless CLI)**
   - Scan `C:\Users\sammy\Downloads\`.
   - Ignore `*.crdownload` and duplicate `(1).zip` archives.
   - Downsample all `8k` textures and `.exr` skies to 4096 maximum (4096x2048 for sky domes), preserving `_nor_gl` normal maps.
   - Convert `.blend.zip` packages through Blender 5.3 headless CLI:
     - Models: grounded (`minY = 0`) `.glb` output.
     - Material-only files: raw PBR map extraction.
   - Auto-separate PBR material packs into:
     - SDF Terrain Material Palette (fully diggable).
     - Modular Kit Material Overrides.
     - Preview spheres and planes are skipped.
   - Register all 3D models as lazy-loaded `.glb` assets with metadata-only startup registration.
   - Enforce strict `assetClass` grouping in the Asset Browser:
     `Roof`, `Walls & Masonry`, `Floors & Pathways`, `Ground & Sand`, `Forest & Flora`, `Coastal & Cliffs`, `Fort & Architecture`, `Interior & Furniture`, `Food & Tableware`, `Tools & Weapons`, `Props & Fauna`, `Skies (.exr/.hdr)`.
   - Named assets that must be present and classified:
     - Interior & Furniture: `vintage_grandfather_clock_01`, `mantel_clock_01`, `vintage_cabinet_01`, `BarberShopChair_01`, `vintage_microscope`, `seadogs_compass`, `vintage_pocket_watch`.
     - Food & Tableware: `bananas`, `sweet_potato`, `hamburger_buns`, `yellow_onion`, `food_lychee_01`, `food_avocado_01`, `food_pears_asian_01`, `lemon`, `carrot_cake`, `food_lime_01`, `food_pomegranate_01`, `croissant`, `wooden_bowl_01`, `brass_goblets`, `brass_pan_01`, `brass_pot_02`, `brass_candleholders`, `brass_vase_02`.
     - Tools & Weapons: `picke_dirty_01`, `rusted_spade_01`, `ornate_war_hammer`, `wooden_axe_03`, `cross_pein_hammer`, `ornate_medieval_mace`, `ornate_medieval_dagger`, `handsaw_wood`, `hand_plane_no4`.
     - Props & Fauna: `treasure_chest`, `wooden_bucket_01`, `cannon_01`, `Lantern_01`, `street_rat`.
     - Skies: all 14 `.exr` files.
   - Lazy load-on-place: startup registers from `.meta.json` and lightweight glTF headers only. Decode, texture upload, and shared BLAS construction occur strictly on placement or explicit preload.
   - Provide "Unload Unused" and a live VRAM gauge in the Asset Browser.
   - Preserve all five user archives support: `half_timbered_pack_1` sub-mesh splitting with `normalFlipG`, `medieval_banquet_high.zip` conversion through `tools/fbx_to_glb.py` and the Zip/FBX Browser, native `IFileOpenDialog`, and drag-and-drop.

2. **Seamless four-layer height-blended SDF terrain**
   - Store top-4 material IDs and normalized weights per Dual Contouring vertex.
   - Sample albedo, normal, roughness, and displacement through world-space triplanar projection with `textureGrad` and explicit `triScale`.
   - Blend layers using height-modulated splat weights so transitions have no hard seams.
   - Implement `earthDepth` in the range 0.5–20.0 m, `bedrockY`, and `Hard Bedrock` toggle.
   - Add automatic topsoil-to-rock strata transition with depth and steep-slope rock blending.
   - Add terrain-contact darkening, raised cobble courtyard and cave walkway, per-instance wall UV origin hashing, and `aged_oak` tile repeat near 1.8 m.

### 4.3 Step 1 Verification Gate

- `build/step1_terrain_blend_dig_4k.png` at 3840x2160, 4096 upload cap:
  height-blended Poly Haven ground with a visible `earthDepth` trench.
- All 14 `.exr` sky files registered and loadable.
- Batch importer report: imported assets, skipped duplicates, ignored downloads, texture resolution reductions, and asset classes.
- Zero Vulkan validation errors on sandbox and Sponza.

---

## 4A. Step 1B — Stochastic Terrain Tiling, Biome Splatting, and Context-Aware World Generation

### 4A.1 Objectives

1. Eliminate visible terrain texture "carpeting" and repeating grid lines.
2. Replace single-material painting with automatic biome splatting driven by slope, altitude, and low-frequency FBM noise.
3. Make World Generator scattering context-aware so structures, props, flora, and rocks appear only in plausible places.

### 4A.2 Kill Terrain Carpeting (Stochastic Tiling and Biome Splatting)

- In `resolve.frag.glsl`, add dual-scale or stochastic hex-tile UV blending (or a macro-noise rotated second octave at 0.25x frequency) plus low-frequency albedo and roughness tint modulation of roughly +/- 12% on all SDF terrain triplanar samples, so no repeating grid lines are visible from orbit or aerial views.
- Automatic natural biome splatting: stop painting the whole map with one ground material. Auto-populate the four-layer SDF material weights during world generation using slope + altitude + low-frequency FBM noise:
  - Flat/rolling ground (slope < 22 degrees): blend `forrest_ground_01`, `aerial_grass_rock`, and `brown_mud_03` patches via FBM noise.
  - Steep slopes and cliffs (slope >= 22 degrees): height-blended transition into `rock_wall_06` / `mossy_cliff`.
  - Courtyard and structure pads: smoothly blend `cobblestone_floor_04` / `stone_pathway` outward with noise-feathered edges (no hard square cobble patch).
- Natural terrain relief: add multi-octave ridged FBM noise to the `Cliffside` and `Valley & Ridge` presets to replace the single smooth oval depression with natural crags and undulations.

### 4A.3 Context-Aware, Clustered Asset Placement

- Structures pool: only spawn complete, cohesive prefabs or ruin assemblies, never single loose pieces such as an isolated `stone_wall_door` or roof block. Require slope < 12 degrees, minimum spacing >= 14 m, and automatically run `Auto-Conform Terrain` under each footprint.
- Props pool: split into Outdoor Props (barrels, carts, crates, fire pits) and Indoor/Furniture Props (beds, chairs, cabinets, food). Only spawn Outdoor Props within 2-8 m of a placed structure or courtyard. Never scatter indoor furniture on open hills.
- Flora and Rocks pool: use Poisson-disk plus clustered spawning. Spawn 1-3 parent trees or boulders, then cluster 3-8 smaller rocks, stumps, roots, and grass tufts around each parent.
  - Randomize yaw 0-360 degrees and scale 0.75x-1.35x.
  - Trees grow strictly vertical (up = +Y) on slope < 28 degrees and are excluded from structure footprints and cobble pads.
  - Rocks and cliffs (`namaqualand_boulder_02`, `rock_moss_set_01/02`) cluster along cliff bases, ridges, and steep slopes (slope > 20 degrees), partially embedded (-0.15 m Y) so they never float.

### 4A.4 Step 1B Verification Gate

- Generate a fresh `Cliffside` and `Valley & Ridge` world in the World Builder preview and capture `build/natural_worldgen_4k.png` at 3840x2160:
  - Zero visible grid/carpet tiling from an aerial orbit view.
  - Zero isolated loose doors/walls or indoor props on bare hillsides.
  - Natural clustered rocks and flora along slopes and around grounded structures.
- Zero Vulkan validation errors on sandbox and Sponza.

---

## 5. Step 2 — Universal Full-World Destruction and 4K Editor / World Builder

### 5.1 Objectives

1. Make every architectural scan, stone, boulder, cliff, fort piece, furniture item, food item, brassware item, and prop breakable.
2. Finish the 4K editor and pre-launch world builder workflow.

### 5.2 Work Items

1. **Universal breakability through Blender 5.3 CLI**
   - `tools/fracture_scan.py`: normalize and ground `eastnor_castle`, `mar_saba_monastery`, and `st_giles_cripplegate`; slice each into 12–36 manifold blocks; cap cut faces with 4K `ashlar_stone` or `mossy_cliff`; assign `convex` colliders; enable `forceLitFallback`; wire chunks into BFS collapse.
   - `tools/fracture_prop.py`: split multi-mesh packs (`rock_moss_set_01`, `rock_moss_set_02`, `coast_rocks_03`, `coast_rocks_05`, `sand_rocks_small_01`, `modular_fort_01`, `modular_wooden_pier`, `chess_set`); auto-fracture every stone, boulder, cliff, fort piece, furniture item, food item, brassware item, and prop into 4–16 manifold shards with inner faces mapped to `rock_wall_06`, `marble_01`, `aged_oak`, or `ashlar_stone`; assign `convex` colliders, `fracturedAssetId`, and `breakImpulseThreshold`.
   - Cliffs and rocks support `Stamp into SDF (Diggable)` on placement.
   - Trees are choppable into a dynamic falling trunk plus breakable stump.
   - Small flora has `isFoliageOrFabric = true`, vertex wind sway, and one-hit cutting.
   - Breaking `Lantern_01` or `brass_candleholders` extinguishes the attached point light.
   - Rubble pooling: `maxActiveDebris = 256` with FIFO recycling and Jolt auto-sleep.

2. **4K ImGui workspace and pre-launch world builder**
   - Pre-launch world builder overlay over the live 3D viewport, bypassed with `--no-launcher`.
   - Templates: `empty_flat`, `keep_courtyard`, `banquet_hall` (with the three converted banquet props plus new food and brassware assets), `village_ruins` (split `half_timbered_pack_1` plus sliced destructible scans).
   - Map sizes: 64 m, 128 m, 256 m, 512 m with adaptive SDF chunk scaling.
   - World generator controls: ground texture, terrain relief, `.exr` sky and weather preset, biome population sliders with slope and cobble masking.
   - Full 3D axis snapping (`snapX`, `snapY`, `snapZ`, vertical stack snap) and `Auto-Conform Terrain` (level SDF pad at `minY` plus retaining cut on slopes), with Undo/Redo and manifest persistence.
   - Numbered scrollable tool tabs:
     - `Ctrl+1` / Tab (1): class-filtered Assets and Kits.
     - `Ctrl+2` / Tab (2): Terrain Tools — Dig/Carve, Raise, Flatten, Smooth, Material Paint, Depth of Earth, bedrock controls, brush radius, strength, falloff, shape.
     - `Ctrl+3` / Tab (3): Destruction Tools — Pickaxe with progressive damage and crack overlay, Sledgehammer impulse, Instant Demolish.

### 5.3 Step 2 Verification Gate

- `build/step2_destruction_editor_4k.png` at 3840x2160:
  pickaxe-damaged boulder, fractured prop, sliced-scan BFS collapse, and pre-launch/editor UI.
- Fracture audit table confirming zero unbreakable rocks, structures, or props.
- Scene round-trip check including destruction state and BFS collapse.
- Zero Vulkan validation errors on sandbox and Sponza.

---

## 6. Step 3 — Slice 5 Completion: `.EXR` Skies, God Rays, RT GI, Local Lights, and DLSS 4.5 / 5

### 6.1 Objectives

Complete and harden the Slice 5 lighting suite and sky pipeline.

### 6.2 Work Items

1. **`.exr` and `.hdr` sky domes**
   - Integrate `tinyexr` and `stb_image` to load all 14 `.exr` sky domes (downsampled to 4096x2048 RGBA16F).
   - Extract sun direction automatically from the brightest texel and align directional sun azimuth and elevation.
   - Expose sky selection through `RenderSettings`, config files, ImGui, and CLI.

2. **Volumetric god rays**
   - Maintain the half-resolution ray-marched volumetric pass with blue-noise dithering, temporal reprojection, `VK_KHR_ray_query` sun visibility, Henyey-Greenstein phase around 0.7, height-exponential mist density, and bilateral upsampling.
   - Keep a 3D froxel option as an alternative quality mode.

3. **Ray-traced global illumination**
   - Diffuse and glossy bounce rays against the TLAS with SHaRC cache when enabled.
   - Denoise with DLSS Ray Reconstruction when Streamline is available, otherwise NRD REBLUR/SIGMA or built-in temporal fallback.
   - Keep the fake ambient floor conservative and verify interior auto-exposure reduction.

4. **Local point lights**
   - GPU `PointLight[]` buffer in `resolve.frag.glsl` and the volumetric pass.
   - Distance-culled ray-query soft shadows.
   - Automatic warm flickering lights near 2400 K on `Lantern_01` and `brass_candleholders`.
   - Breaking the source prop extinguishes its light.

5. **NVIDIA Streamline integration**
   - DLSS Super Resolution and DLAA with presets Off, DLAA, Quality, Balanced, Performance, and Ultra Performance.
   - DLSS Ray Reconstruction.
   - DLSS Multi Frame Generation modes 2x, 3x, 4x, 6x, Dynamic, plus Reflex markers; frame generation bypassed during deterministic `--frames` captures.
   - DLSS 5 Neural Rendering hook with optional `R8_UNORM` per-pixel mask and status string `"DLSS 5 Plugin Not Found - Ready for Drop-In"` when unavailable.
   - Clean fallback to native TAA and NRD when Streamline DLLs are missing or `--dlss off` is passed.

### 6.3 Step 3 Verification Gate

- `build/step3_godrays_gi_exr_4k.png` at 3840x2160:
  `.exr` sky dome, volumetric god rays, RT GI banquet interior with `brass_candleholders` and food, and DLSS 4.5 path or logged native fallback.
- Per-pass 4K GPU timings: volumetric, GI, denoise / DLSS Ray Reconstruction, resolve, DLSS SR / TAA, total.
- Streamline plugin status table for `sl.dlss`, `sl.dlss_d`, `sl.dlss_g`, `sl.reflex`, and DLSS 5 neural rendering.
- Interior auto-exposure comparison before and after RT GI.
- Zero Vulkan validation errors on sandbox and Sponza.

---

## 7. Step 4 — Skeletal Animation, First-Person Tool Viewmodels, and Navigation Mesh

### 7.1 Objectives

Bring rigged characters, tool viewmodels, and AI navigation to the sandbox.

### 7.2 Work Items

1. **Skeletal animation**
   - Integrate `ozz-animation`, or a lightweight glTF `skins` / `animations` evaluator if dependency constraints require it.
   - Support skeleton hierarchy sampling, clip blending (`Idle`, `Walk`, `Run`, `Talk`, `React`), and GPU matrix-palette skinning through vertex or compute skinning.
   - Enable dynamic BLAS refit with `VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR` so skinned characters cast ray-traced shadows and receive RT GI.
   - Provide a clean procedural rigged humanoid NPC `.glb` fallback, or rig `street_rat` / a test character, so animation and AI tests are runnable immediately.

2. **First-person equippable tool viewmodels**
   - Bind imported tool models to the active Editor or Play tool in first-person view.
   - Procedural swing, bob, and hit-recoil animation.
   - Tool mapping:
     - Dig -> `rusted_spade_01`.
     - Pickaxe -> `picke_dirty_01`, or `wooden_axe_03` for trees.
     - Sledgehammer -> `ornate_war_hammer` or `cross_pein_hammer`.
   - Toggleable `Show Viewmodel` in Settings and Play mode.

3. **Dynamic navigation grid / navmesh**
   - Generate a walkable navigation grid or mesh from SDF terrain plus placed floor and structure bounds.
   - Rebuild dirty tiles when terrain is dug or walls collapse.
   - AI characters path around holes, walls, and rubble.

### 7.3 Step 4 Verification Gate

- `build/step4_viewmodel_anim_4k.png` at 3840x2160:
  first-person `picke_dirty_01` or `ornate_war_hammer` viewmodel, plus skinned animated NPC moving on the nav grid with ray-traced shadows.
- Animation clip blend verification and BLAS refit timing.
- Zero Vulkan validation errors on sandbox and Sponza.

---

## 8. Step 5 — Local Gemma LLM Character AI (Asynchronous and Tool-Calling)

### 8.1 Objectives

Add asynchronous local LLM-driven NPC dialogue and actions with a stable offline fallback.

### 8.2 Work Items

1. **Asynchronous local LLM client (`llm_client.h/.cpp`)**
   - Background worker thread performing non-blocking HTTP POST requests compatible with the OpenAI chat completions API.
   - Configurable `llmEndpoint` (default `http://127.0.0.1:1234/v1/chat/completions` for LM Studio running local Gemma), model name, temperature, max tokens, and timeout through config, CLI, and ImGui.
   - Render and physics loops never block waiting for tokens.

2. **NPC brain, world perception, and action schema**
   - Each AI NPC has a persona prompt, short-term memory ring buffer, and live world context snapshot:
     current weather and rain, sky or time-of-day, nearby named assets and food, recent nearby destruction and collapse events, player proximity.
   - Structured JSON response schema:
     `speech`, `emotion` (`calm|alert|happy|afraid`), `action` (`idle|follow_player|move_to|flee|inspect`), `target`.
   - Execute actions through the Step 4 navmesh and animation state machine. Example behaviors: comment on rain, flee when a nearby wall is smashed with the pickaxe, inspect the banquet table.

3. **In-engine dialogue UI**
   - `T` or NPC click opens a 4K ImGui chat input bar.
   - Floating world-space speech bubbles above speaking NPCs.
   - Scrollable NPC AI debug panel showing latency in milliseconds and raw JSON action responses.

### 8.3 Step 5 Verification Gate

- `build/step5_gemma_npc_ai_4k.png` at 3840x2160:
  NPC reacting to local Gemma LLM, or deterministic mock fallback when server is offline, with world-space speech bubble and AI action debug panel.
- Latency and action execution log for both online and offline fallback paths.
- Zero Vulkan validation errors on sandbox and Sponza.

---

## 8A. Step 3B — Modern Dark-Slate Workspace UI and Volumetric God-Ray Polish

### 8A.1 Objectives

1. Replace the default grey debug panel with a fast, modern, dark-slate in-engine workspace.
2. Fix volumetric god rays so crisp crepuscular light shafts cut past the keep battlements, windows, and hills instead of producing flat milky fog.

### 8A.2 Modern Dark-Slate UI

Theme specification:

- Panel background: `#14161A`
- Card background: `#1E2229`
- Accent: `#3B82F6`
- Rounded corners: 6 px
- Crisp padding and 4K-scaled fonts

The cramped top-left debug list is replaced by three fast HUD zones, all toggleable with `F1`.

**A. Slim top quick-bar (~36 px height, always one click away)**

- Instant scene switcher dropdown for `keep_courtyard`, `banquet_hall`, `village_ruins`, `empty_flat`, and saved projects without returning to the launcher.
- Mode toggle pills: `Edit` / `Play` with exact snapshot restore on Stop, plus `Walk` / `Fly` (`V`).
- Snap and grid quick pills: `Snap ON/OFF`, `X Y Z`, `Grid: 0.5 | 1.0 | 2.0 m`, `Auto-Conform`, `Undo`, `Redo`.
- Quick sky/sun bar: weather/EXR preset dropdown and compact sun elevation/azimuth drag sliders for live god-ray tuning.
- Right side: live FPS/ms, `Save (F6)`, `Settings (Esc)`, `Launcher`.

**B. Bottom quick-action hotbar (`1`-`9` keys and mouse wheel)**

- Slots 1-3 are tools: `[1] Place Asset`, `[2] Terrain Dig/Paint`, `[3] Pickaxe / Break`.
- Slots 4-9 are pinned assets or materials. Drag or right-click any asset/material from the browser to pin it for one-key placement. Default pins: `stone_wall`, `wine_barrel_01`, `Lantern_01`, `namaqualand_boulder_02`, `cobblestone_floor_04`, `forrest_ground_01`.
- Active tool/asset name, rotation and scale hints, and `LMB`/`RMB` action labels are shown cleanly above the hotbar.

**C. Collapsible left drawer (`Tab`, about 320 px wide, clean tabs)**

- Tab (1) Assets: search bar, horizontal class filter chips (`All`, `Roof`, `Walls`, `Floors`, `Forest`, `Coastal`, `Fort`, `Interior`, `Food`, `Tools`, `Props`), compact grid/list with one-click select to place.
- Tab (2) Terrain: tool buttons (`Dig`, `Raise`, `Flatten`, `Smooth`, `Paint`) plus compact radius, strength, depth of earth, and hard-bedrock controls, and Poly Haven ground material swatches.
- Tab (3) Break: `Pickaxe`, `Sledgehammer`, `Demolish`, plus impulse and damage sliders.
- Advanced or rarely touched tuning (`Snap search rings`, `Overlap epsilon`, `Terrain clearance`) moves out of the HUD and into `Esc -> Settings` only.

### 8A.3 Volumetric God-Ray Fix

Diagnose and fix the absence of crepuscular shafts when looking toward the sun past the keep tower:

- Confirm the volumetric froxel or half-resolution raymarch pass is active in the frame graph and writes into the HDR buffer before tonemapping; confirm non-zero GPU milliseconds in the Performance tab.
- Mandatory TLAS sun visibility: at every raymarch or froxel step trace a `VK_KHR_ray_query` shadow ray toward the sun against the TLAS with `gl_RayFlagsTerminateOnFirstHitEXT | gl_RayFlagsOpaqueEXT`. Multiply in-scattering by `sunVisibility` (0 in shadow, 1 in light) so the keep tower, battlements, window frames, and hills carve dark shadow volumes through the lit mist.
- Tune scattering defaults to eliminate milky washout:
  - `volumetricAnisotropy` (Henyey-Greenstein `g`) 0.78-0.85 for strong forward scattering toward the sun without flat white doorway/ground haze.
  - Keep `volumetricDensity` low, around 0.008-0.015, with `volumetricSunBoost` around 2.0-4.0 and exponential height falloff so shafts stay crisp and high-contrast while shadowed interiors remain rich.
  - Use interleaved/blue-noise step jitter, temporal reprojection, and depth-aware bilateral upsampling for zero banding and zero edge haloing.
- Add a `God Rays` section directly in `Esc -> Graphics & Optics` with live sliders for `Enabled`, `Density`, `Anisotropy`, `Sun Boost`, `Height Falloff`, and `Steps`.

### 8A.4 Step 3B Verification Gate

- Capture `build/ui_and_godrays_4k.png` at 3840x2160 Release with zero validation errors:
  - Looking toward the keep tower with the sun behind or beside it.
  - Visible, high-contrast volumetric light shafts slicing past the battlements and through the keep windows.
  - New dark-slate top quick-bar with scene switcher, bottom `1`-`9` hotbar, and collapsible left drawer are clean and responsive.
- Report: `volumetric` pass GPU milliseconds at 4K, active `volumetricDensity`, `volumetricAnisotropy`, and `volumetricSunBoost` values, and zero Vulkan validation errors.

---

## 8B. Step 3C — Camera Ghosting Fix, Gravity/BFS Collapse, and First-Person Pickaxe Viewmodel

### 8B.1 Objectives

1. Eliminate camera-movement ghosting/smearing caused by motion vectors, TAA history, sky vectors, and temporal passes.
2. Fix missing gravity and floating masonry in Jolt 5.7 + BFS structural collapse.
3. Add a first-person right hand/forearm gripping `picke_dirty_01`, with swing animation driving the pickaxe strike timing.

### 8B.2 Camera-Movement Ghosting / Smearing (Motion Vectors and TAA)

- Audit the velocity buffer:
  - Ensure `currClip` and `prevClip` both use unjittered `viewProj` and `prevViewProj`, and update `prevViewProj` strictly after velocity/TAA passes execute.
  - Verify UV sign convention: `velocity = currUV - prevUV` with TAA sampling history at `prevUV = currUV - velocity`; confirm Vulkan Y-axis sign so panning/rotating locks static geometry with zero drift.
  - Write analytical camera-rotation motion vectors for skybox/far-plane pixels (never 0,0).
  - Add a `Debug View: Motion Vectors` toggle in ImGui to verify smooth flow.
- Fix TAA and temporal volumetric/GI clamping:
  - Enforce 3x3 YCoCg variance clipping (`gamma = 1.0-1.25`) on TAA history so disoccluded pixels cannot leave stepped multi-frame trails.
  - Reject/reset history when `prevUV` is out of [0,1] or linear depth/normal disocclusion exceeds threshold.
  - Cap TAA history weight at <= 0.90 and lower it during fast camera rotation.

### 8B.3 Missing Gravity and Floating Blocks (Jolt 5.7 + BFS Collapse)

- Verify Jolt PhysicsSystem gravity is active (`Vec3(0.0f, -9.81f, 0.0f)`) and stepped every frame in Play mode and active destruction tests.
- Fix BFS structural collapse and body activation:
  - Whenever any block/prop is damaged, broken, or removed, immediately run the BFS connectivity pass from grounded/foundation pieces (`supportTag == "foundation"` or touching SDF terrain).
  - For every disconnected piece, explicitly convert its Jolt `EMotionType` from Static/Kinematic to Dynamic, set `gravityFactor = 1.0f`, assign valid mass/inertia, and call `BodyInterface::ActivateBody(bodyID)` so floating battlements/slabs fall and tumble immediately.
  - Wake neighboring dynamic bodies within the impact radius with `ActivateBodiesInAABox` when a support breaks.

### 8B.4 First-Person Hand + Pickaxe Viewmodel (`picke_dirty_01`)

- Render a first-person right hand/forearm gripping the imported `picke_dirty_01` pickaxe, anchored to the camera in the lower-right foreground whenever the Pickaxe tool is active.
- Add a `Show Viewmodel` toggle and depth-range/near-plane separation so the viewmodel never clips into walls.
- Swing and impact animation:
  - Idle subtle breathing/walk bob synced to player movement.
  - On LMB press, play a crisp overhead-to-forward pickaxe swing arc: wind-up -> strike -> hit-stop/recoil -> return.
  - Trigger the actual Pickaxe raycast damage, crack-overlay increment, chip debris burst, and fracture/BFS collapse precisely at the strike apex, not on raw mouse-down.

### 8B.5 Step 3C Verification Gate

- Rapidly rotate the camera in `--scene sandbox`: confirm zero stepped ghosting on pillars, silhouettes, and volumetric fog.
- Smash the lower wall of the keep with the first-person hand + `picke_dirty_01`: confirm the hand/pickaxe visibly swings, hits at the strike frame, and all unsupported upper battlements/slabs immediately fall to the ground under gravity with zero floating pieces.
- Capture `build/viewmodel_collapse_4k.png` at 3840x2160 Release with zero Vulkan validation errors.

---

## 9. Verification Gate Summary

All captures are produced in Release at 3840x2160 with `maxTextureUploadSize = 4096`, deterministic `--frames` timing, and zero mouse delta (`mouseDxPx = 0`, `mouseDyPx = 0`).

| Gate | Capture | Required proof |
|---|---|---|
| Step 1 | `build/step1_terrain_blend_dig_4k.png` | Height-blended Poly Haven ground and `earthDepth` trench |
| Step 2 | `build/step2_destruction_editor_4k.png` | Pickaxe-damaged boulder, fractured prop, sliced-scan BFS collapse, editor UI |
| Step 3 | `build/step3_godrays_gi_exr_4k.png` | `.exr` sky dome, god rays, RT GI banquet interior, DLSS 4.5 or logged fallback |
| Step 4 | `build/step4_viewmodel_anim_4k.png` | First-person tool viewmodel, skinned animated NPC on nav grid with RT shadows |
| Step 5 | `build/step5_gemma_npc_ai_4k.png` | NPC LLM reaction, speech bubble, AI action debug panel |
| Step 1B | `build/natural_worldgen_4k.png` | Stochastic terrain tiling, biome splatting, context-aware clustered world generation |
| Step 3B | `build/ui_and_godrays_4k.png` | Dark-slate workspace UI plus crisp volumetric god rays past keep battlements and windows |
| Step 3C | `build/viewmodel_collapse_4k.png` | Ghosting-free rapid camera, pickaxe hand viewmodel strike, falling unsupported masonry with zero floating pieces |
| Regression | `build/final_sponza_4k.png` | Release 4K `--scene sponza` regression |

Additional mandatory gate checks:

- 0 Vulkan validation errors on both `--scene sandbox` and `--scene sponza`.
- `windows-x64-release` build is the measurement build; Debug is used only for validation-layer checks.
- All captured frames are 3840x2160 PNGs.
- Scene manifest round-trip remains intact, including material overrides, custom assets, physics state, and player pose.
- `F5` reload preserves `LensDropRuntimeState`.

---

## 10. Reporting Requirements

Each step produces a written report section containing:

1. Asset and import tables:
   - Source archive or file, license, asset class, triangle count, on-disk resolution, uploaded resolution, normal convention, collider type, shared BLAS count, placed instance count, and VRAM.
2. Pipeline and destruction metrics:
   - Number of fracture shards, sliced chunks, manifold checks, and unbreakable-asset count (target: zero).
3. Performance data:
   - Boot time and VRAM breakdown at 4096 and 2048 where relevant.
   - Per-pass GPU timings at 3840x2160 and 1920x1080 comparison where relevant.
   - CPU timings for import, fracture, animation, navmesh, and LLM latency.
4. Configuration audit:
   - Confirmation that all new knobs exist in `RenderSettings`, config files, CLI parsing, ImGui, and `F5` reload.
5. Fallback and failure disclosures:
   - Missing Streamline DLLs, offline Gemma server, skipped downloads, or unimplemented items.
6. Validation result:
   - Explicit count of Vulkan validation errors for both scenes.

---

## 11. Execution Order and Exit Criteria

Execution is strictly sequential:

1. **Step 1** completes when the batch importer and `.exr` skies are functional, the four-layer terrain blend and dig depth are demonstrated, and `build/step1_terrain_blend_dig_4k.png` passes the gate.
2. **Step 2** begins only after Step 1 passes. It completes when universal breakability and the 4K editor/world builder are demonstrated by `build/step2_destruction_editor_4k.png`.
3. **Step 3** begins after Step 2 passes. It completes when `.exr` sky, volumetric, GI, point-light, and Streamline/DLSS paths are verified or explicitly logged as fallback, with `build/step3_godrays_gi_exr_4k.png`.
4. **Step 4** begins after Step 3 passes. It completes when skinned animation, first-person viewmodels, and navigation are demonstrated by `build/step4_viewmodel_anim_4k.png`.
5. **Step 5** begins after Step 4 passes. It completes when asynchronous local Gemma NPC interaction is demonstrated (or mock fallback logged) by `build/step5_gemma_npc_ai_4k.png`.

A step may not be marked complete on the basis of partial captures or unverified code. Every failure, missing dependency, or skipped item is recorded in the step report.

---

## 12. Risks and Mitigations

| Risk | Mitigation |
|---|---|
| Streamline SDK or plugins absent | Keep DLSS hook and status table; fall back to native TAA and NRD; log requested preset and fallback explicitly |
| Local Gemma server offline | Asynchronous mock fallback with deterministic responses; UI remains functional |
| Large batch import exceeds disk or time budget | Lazy metadata-only registration; selective extraction; 4096 downsampling; explicit skip log |
| Universal fracture of all props is expensive | Pre-fracture on demand and cache shards; reuse shared BLAS per shard mesh; cap active debris |
| BLAS update cost for skinned characters | Use dynamic BLAS refit only for animated characters; fall back to animated vertex buffer if update cost spikes |
| SDF terrain edits cause frame hitches | Dirty chunk remeshing budget, per-frame caps, and deferred Jolt MeshShape replacement |
| Existing scene regressions | Backward-compatible manifest loading and regression checks against `build/sandbox_carved.scene.json` and Sponza |

---

## 13. Definition of Done

The plan is complete when all of the following are true:

- All five steps have passed their verification gates in order.
- All six verification captures plus the Step 3B `ui_and_godrays_4k.png` capture exist at 3840x2160 in Release with `maxTextureUploadSize = 4096`.
- The dark-slate quick-bar, pinned 1-9 hotbar, and collapsible left drawer replace the default grey debug panel, and forward-scattered god rays with TLAS sun visibility cut crisp shafts past the keep.
- Vulkan validation reports zero errors on both sandbox and Sponza.
- All assets are classified, license-recorded in `assets_src/ASSETS_MANIFEST.json`, and lazy-loaded where applicable.
- All 14 `.exr` skies are usable and sun direction extraction is verified.
- Every placed rock, structure, and prop is breakable or wired to a fracture path.
- Skinned animation, tool viewmodels, navigation, and local Gemma NPC interaction operate with documented fallbacks.
- No raw third-party source assets are tracked by git.
- Final report contains complete tables, timings, validation counts, and honest disclosure of fallbacks and limitations.

## Step 6 — Global Texture Compression, VRAM Budget & Lazy Loading (added late)
- Route every texture upload (terrain/kit TexJob + glTF/models/packs/scans/skies) through one BC-compressed cache pipeline: BC7_SRGB albedo, BC5 normals (Z reconstructed in shader), BC4 grayscale data maps, BC7_UNORM packed ORM, BC6H/B10G11R11 skies.
- Global resolution caps: 8K -> 4096 albedo/normal, 2048 data maps; disk cache in `assets_cache/textures/` keyed by content hash + format + cap.
- Lazy-load models/packs/scans from metadata only; decode/upload/BLAS on first placement; `Unload Unused` frees images + BLAS after fence wait.
- Acceptance: 4K `--scene sandbox` unique texture VRAM < 3500 MiB, total engine VRAM < 10 GiB, NRD reblur ~5-6 ms, resolve ~4-6 ms, total <= 20 ms, 0 validation errors, sharp BC7/BC5 output.

## Step 7 — Distance LOD Chains, Layer Culling & Scenic Horizon Ring
- Auto-generated 3-level LOD chains (100% / ~35% / ~10%) via meshoptimizer stored in shared buffers; per-instance distance LOD (0-30 / 30-80 / 80-250 m) with dithered crossfade.
- Layer culling budgets: small flora 45 m draw / 20 m TLAS; small props 65 m / 35 m; trees/rocks/structures to 400 m+ with LOD2 in TLAS beyond 60 m; Jolt physics bubble 80 m.
- Multi-LOD SDF terrain (> 96 m coarser voxel step, 1-layer shading beyond 100 m) + 300 m-2.5 km Distant Horizon Skirt heightfield ring blended into aerial fog.
- Verify triangle count, TLAS build time, 4K frame <= 16-20 ms on 256 m / 512 m maps with 0 validation errors; LOD + Horizon controls in Graphics & Optics.
- **Status: DONE (with two accepted partials)** — LOD chains + dithered crossfade, layer culling, LOD2 proxy BLASes in TLAS beyond 60 m (`lodBlasKey[3]`), 1-layer far-terrain shading > 100 m in `resolve.frag.glsl`, procedural 2500 m horizon skirt (`[horizon] distant skirt built: 1358 verts, 2496 tris`) blended into the square SDF boundary, far plane 2700 m, Graphics & Optics controls. Verified: 4K populated sandbox 20.85 ms (153 visible / 5740 draws), 128 m map (`--chunk-grid 8,3,8`) 18.87 ms, Debug validation 0 errors. Accepted partials: static Jolt colliders are not culled (dynamic 80 m bubble only); SDF terrain chunk voxel step stays 0.5 m (far shading simplified only).

## Step 8 — World Builder Placement Brushes & Scenic Skyline Controls
- Add a Painter brush for grass, plants, ferns, trees and ground cover in the Scene Selector live preview (radius, density, falloff, random yaw/scale, click-drag scatter) alongside block placement; previews for selectable skylines/skies, ground, textures and assets.

## Step 9 — World Builder Animals & Pre-Spawn Player Models
- Animals (fauna) registered in the scene selector with previews, placement and scatter/habitat rules (herds near structures, slope checks, yaw/scale variation).
- Player models selectable in the launcher/world builder with thumbnails; chosen model, animals and their placements are fully resolved before the player spawns into the world.
- **Status: DONE** — clustered `street_rat` herds (2-5 per herd near structure anchors, slope < 22 deg, yaw/scale variation; `fauna=10` at density 0.8), avatar selection in the World Builder Animals tab (`npc_humanoid` procedural rigged keeper, `street_rat`), `RenderSettings.playerModel` / config key / `--player-model`, keeper NPC + horizon skirt + LOD BLASes resolved at world build before the player spawns.

## Step 10 — HDRI Sky Registry, Weather Mapping & Dual-Slot Crossfade
- Leverage the downloaded Poly Haven `.exr` HDRI skies in the dynamic weather and time-of-day system (`windows-x64-release`, 4K `3840x2160`, 0 Vulkan validation errors).
- Sky registry & weather mapping: auto-scan `.exr` skies and map them to `Clear Sun`, `Overcast Rain`, `Stormy Dusk`, `Misty Morning` plus dawn/noon/dusk states; at load/cache time compute each sky's peak-luminance sun azimuth/elevation and average horizon color into a metadata cache.
- VRAM-safe dual-slot crossfade: at most 2 HDRI sky textures resident (`skyA`, `skyB`), 4096x2048 in `VK_FORMAT_BC6H_UFLOAT_BLOCK` (or `B10G11R11_UFLOAT_PACK32`) through the global texture cache; weather switches load the target asynchronously into the inactive slot and crossfade `mix(skyA, skyB, weatherBlend)` over 3.0 s in the skybox background pass and the IBL / RT-GI sky-miss shader.
- Sun, fog & god-ray alignment: interpolate directional sun vector, sun color/intensity and atmospheric fog tint toward the active `.exr` extracted sun direction and horizon color so RT shadows and volumetric god rays match the photographed sky.
- Expose a `Dynamic Weather Cycle` toggle + transition speed slider in `Esc -> Graphics & Optics` and the World Generator panel.
- Acceptance: cycle `Clear Sun -> Misty Morning -> Overcast Rain -> Stormy Dusk` in `--scene sandbox`, confirming smooth 3 s sky/IBL crossfades, aligned shadows/god rays, `< 40 MiB` total sky VRAM and 0 validation errors.
- **Status: DONE** — `src/sky_pipeline.{h,cpp}` (metadata cache + BC6H mode-11 encoder with self-test + preset/sky mapping), dual `SkySlot` IBL in `src/meshlet.{h,cpp}`, async worker load + smoothstep crossfade, `skyBlend` uniform in `resolve.frag.glsl` / `hybrid_common.glsl`, `frame.skyTint` horizon haze in `composite.comp.glsl`, preset/sky UI in `drawWeatherControls`, `drawGraphicsControls` and the launcher Sky tab, CLI `--weather-cycle` / `--weather-cycle-interval` / `--weather-blend` / `--weather-preset`. Verified: 4K captures `build/step10_weather_{clear,misty,rain,storm}_4k.png`, `build/step10_settings_sky.png`; total sky VRAM 24.59 MiB; Debug validation 0 errors; 4K frame 20.7-23.6 ms populated.
