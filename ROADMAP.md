# ROADMAP — Photorealistic "Bodycam" FPS Engine

Living build plan for this repo (`vk_triangle` is the Step 0 foundation).
Verified API/environment details live in `PROJECT_CONTEXT.md`; this file is
the "what and in what order".

## Status at a glance

| Phase | Scope | Status |
|---|---|---|
| 0. Foundation | Window, Vulkan 1.3 instance/device, dynamic rendering, swapchain, single RGB triangle | Done |
| 1. Bindless + assets | Bindless descriptors, fastgltf2 glTF loader, PBR mesh rendering | Done |
| 2. Geometry | Meshlets, GPU frustum/Hi-Z culling, indirect draws, visibility buffer | Done |
| 3. Lighting | Ray tracing (BLAS/TLAS), ReSTIR DI + GI, NRD denoising, HDRI sky/IBL | In progress (3A + 3B done) |
| 4. Optics | Auto-exposure, AgX tonemap, lens distortion/CA, motion blur, grain | Done |
| 5. Camera & feel | Spring-damper FPS camera, inertia/sway/head bob, physics, audio | In progress (play slice landed; audio prototype) |
| 6. Content & polish | KTX2/Basis textures, streaming, profiling | In progress (terrain cell streaming done; texture streaming open) |

---

## Phase 0 — Foundation (done)

- C++20 + SDL3 + vk-bootstrap + VMA; Vulkan 1.3 with dynamic rendering.
- Single-frame swapchain loop, resize handling, VMA vertex buffer, RGB triangle
  from GLSL 4.50 shaders compiled by `glslc` at build time.
- Build/run: see `README.md`. Exe: `build/windows-x64-debug/vk_triangle.exe`.

## Phase 1 — Bindless + assets (done)

**Libraries:** fastgltf2, GLM, stb_image

1. **Descriptor indexing features**: `VkPhysicalDeviceVulkan12Features`
   enables `descriptorIndexing`, `runtimeDescriptorArray`,
   `descriptorBindingSampledImageUpdateAfterBind`,
   `descriptorBindingPartiallyBound`, `descriptorBindingVariableDescriptorCount`,
   `shaderSampledImageArrayNonUniformIndexing`, `bufferDeviceAddress`; each
   printed by the capability probe.
2. **Bindless descriptor manager**: persistent `UPDATE_AFTER_BIND` pool,
   global set 0 = binding 0 `sampler2D textures[]`, binding 1 storage-buffer
   array of `GpuMaterial`, binding 2 `FrameUBO`; free-list for texture slots.
3. **Texture upload path**: VMA images, mip generation, barrier to
   `SHADER_READ_ONLY_OPTIMAL`, write into array slot.
4. **fastgltf2 loader**: parses `.gltf`/`.glb` into merged mesh primitives
   and PBR materials (base color, metallic-roughness, normal, occlusion,
   emissive), uploads vertices/indices to VMA device-local buffers.
5. **3D scene render**: `D32_SFLOAT` depth attachment, per-vertex attributes +
   material index via push constant, Cook-Torrance GGX BRDF with one
   directional light, orbit/free-look camera, optional PNG screenshot.

**Exit check:** PASSED — `assets/DamagedHelmet.glb` loads and renders
textured + lit in the orbit camera (`--frames 5 --screenshot
 build/phase1_check.png`); resize recreates swapchain/depth/pipeline;
 validation layers clean.

## Phase 2 — Geometry (Nanite-equivalent) (done)

**Libraries:** meshoptimizer v0.22

1. **Meshlet builder + `.vmeshlet` cache**: `meshopt_buildMeshletsBound` /
   `meshopt_buildMeshlets` (max 64 verts, 124 tris) /
   `meshopt_optimizeMeshlet`; bounding spheres + per-meshlet triangle ranges
   packed into a binary `.vmeshlet` cache
   (`build/windows-x64-debug/assets/meshlet_cache.vmeshlet`), reloaded on
   subsequent runs.
2. **Hi-Z depth pyramid**: compute pass building an `R32_SFLOAT` mip chain
   from the previous frame's depth (`hiz_build.comp`, per-mip dispatches).
3. **GPU culling**: `cull.comp` tests every instance/meshlet pair against the
   frustum planes and Hi-Z pyramid (AABB projection + max-depth tile fetch),
   appends to a compacted visible list + `VkDrawIndexedIndirectCommand`
   buffer with an atomic counter, and the visibility pass issues one
   `vkCmdDrawIndexedIndirectCount`.
4. **Visibility buffer + resolve**: `R32G32_UINT` visibility target
   (triangle ID + instance ID) with `D32_SFLOAT` depth; fullscreen resolve
   pass reconstructs barycentrics/vertices/materials via storage buffers and
   shades Cook-Torrance PBR into an `R16G16B16A16_SFLOAT` HDR target; tonemap
   pass applies ACES to the swapchain.

**Exit check:** PASSED — 81 instances x 15,452 triangles = 1,251,612
 triangles rendered through one indirect call (248 meshlets, 20,088
 candidate draws, ~18.4k surviving culling); GPU timestamps over 12 frames:
 total ~0.56 ms/frame (cull ~0.16, visibility ~0.37, resolve ~0.01, tonemap
 ~0.004, hiz ~0.013) on an RTX 5080 in a Debug build; validation clean;
 `--resize-test` confirms swapchain + target recreation.

## Phase 3 — Lighting (split into 3A-3D)

### Phase 3A — HDRI Sky + IBL (done)

- Load an equirectangular `.hdr` sky with stb_image (`stbi_loadf`).
- Startup GPU generation: environment cubemap, GGX-prefiltered specular
  cubemap (mip chain), diffuse irradiance cubemap, BRDF integration LUT.
- Resolve pass: skybox background rays + IBL ambient (irradiance diffuse,
  prefiltered specular, BRDF LUT) replacing the heuristic ambient term.
  **Exit check:** PASSED — procedural `assets/sky.hdr` (generated by
  `tools/gen_sky.py`) visible behind the grid and reflected in the PBR
  materials; validation clean.

### Phase 3B — RT setup + BLAS/TLAS + 1-SPP ray-traced shadows (done)

- Request `VK_KHR_acceleration_structure`, `VK_KHR_ray_query`,
  `VK_KHR_deferred_host_operations`; probe
  `VkPhysicalDeviceAccelerationStructureFeaturesKHR` /
  `RayQueryFeaturesKHR`.
- One BLAS per mesh (device-address vertex/index buffers) and a TLAS for the
  81 instances, scratch buffers via VMA.
- Resolve pass traces a single `rayQueryEXT` shadow ray toward the sun to
  gate direct lighting. **Exit check:** PASSED — BLAS (15,452 triangles) +
  TLAS (81 instances) built, shadow ray trace active in resolve, zero
  validation errors; screenshot `build/phase3ab_check.png`, close-up
  `build/phase3ab_closeup.png`.

### Phase 3C — GI

- Simple 1-SPP path-traced diffuse bounce with temporal accumulation, OR a
  DDGI probe grid (pick by measured quality/cost).

### Phase 3D — NRD Denoising & ReSTIR DI

- Plug in NVIDIA NRD (optional CMake toggle) once raw shadow/GI buffers are
  verified; add ReSTIR DI with shadow-ray ray queries, reservoirs and
  spatio-temporal reuse.

**Phase 3 exit check:** dynamic scene with ray-traced shadows and indirect
bounce, denoised; sky/IBL visible; record real fps at 1080p in this file.

## Phase 4 — Optics (bodycam realism) (done)

**Libraries:** custom GLSL

1. **Auto exposure**: 256-bin log-luminance histogram compute pass
   (`exposure_histogram.comp`, histogram zeroed every frame via
   `vkCmdFillBuffer`), temporal adaptation compute pass
   (`exposure_adapt.comp`, skips bin 0, separate bright/dark speeds), state in
   a GPU buffer read by the final pass.
2. **AgX tonemap** in the final fullscreen pass (with legacy ACES fallback
   toggle).
3. **Lens/sensor**: barrel distortion, radial chromatic aberration, velocity
   motion blur (depth reprojection with previous viewProj), film grain,
   vignette.
4. **Adjustable settings**: `OpticsSettings` GPU buffer (set 1 binding 21),
   defaults in `assets/optics.cfg`, `--optics key=value` overrides,
   F5 hot-reload.

**Exit check:** PASSED — first frame renders clean, auto-exposure adapts over
 time (exposure 0.6 -> 1.53 over 120 frames on the sky scene); screenshots
 `build/phase4_check.png`, `build/phase4_adapted.png`; validation clean.

## Phase 5 — Camera & feel

**Libraries:** GLM, Jolt Physics, SDL3 audio streams (procedural synthesis; no audio assets yet)

1. **Spring-damper FPS camera**: damped rotational lag, head bob, footstep
   impulse curves, weapon/hand sway; SDL3 input.
2. **Physics**: Jolt static colliders from scene, kinematic character
   controller.
3. **Audio**: SDL3 audio streams with runtime procedural synthesis (no audio
   assets on disk). Landed: 48 material-pair impact banks plus collapse banks and
   acoustic gain/reverb through broken walls, 7 ambience beds, 4 point-sound kinds,
   ducking, bird silence and 3 crossfaded music layers. Acceptance: AUD-AMB-1 and
   AUD-GAME-1 in `ACCEPTANCE_MATRIX.md`; self-test `build/tests/l11c_ambience_selftest.log`.
   Open: unified threaded stereo mixer with a 64-voice cap, spatial panning,
   low-pass occlusion, reachable bus volumes, footstep/hoof/foley recordings,
   scene-geometry acoustics and a real music score (current layers are short synth
   drone loops).

**Exit check:** walk a level with inertia camera, physical collision, and
audio; movement feels weighted, not raw.

## Phase 6 — Content & polish

KTX2/Basis texture compression, async asset loading/streaming, timestamp-based
GPU profiling overlay, packaging.

---

## Immediate next actions (start of Phase 3)

1. Request ray tracing extensions/features (`VK_KHR_acceleration_structure`,
   `VK_KHR_ray_query`, `VK_KHR_deferred_host_operations`) and probe them.
2. Build BLAS per mesh and a per-frame TLAS via VMA scratch buffers.
3. Add ReSTIR DI shadow rays via ray query + reservoir buffers.
4. Pick GI approach (DDGI probes vs ReSTIR GI) and add HDRI sky/IBL.

## Completed lately

- Slice 1 temporal foundation, Slice 2 sky/haze/TAA/GI/NRD, hybrid SHaRC,
  dynamic weather (presets, clouds/cloud shadows, sky-occluded wetness and
  puddles, rain particles, 3D LUT) and POM with self-shadowing plus
  height-coupled puddles. Details, timings and validation notes are in
  `ISSUES.md`.

## Slice 3 — Dynamic World (Stage A + B implemented)

- Stage A: thin asset/scene contract (`AssetRegistry`, `.meta.json`, `SceneManifest`),
  32^3 chunked SDF (6x3x6, 33^3 samples), runtime CSG edits, Dual Contouring with
  Surface Nets fallback, triplanar terrain PBR, live chunk BLAS/TLAS updates with
  deferred destruction, rain-depth/SHaRC dirty hooks, config/CLI/F5 reload.
- Stage B: Jolt Physics v5.7.0 CPU-only integration, static chunk MeshShapes with
  `FavorBuildSpeed`, `ActivateBodiesInAABox` on dirty chunks, 128 dynamic bodies
  from `.meta.json` colliders, deterministic headless stepping, per-frame TLAS
  updates and exact rigid motion vectors.
- Gate captures: `build/slice3_before_carve.png`, `build/slice3_after_carve.png`,
  `build/slice3_tunnel_gi.png`, `build/sponza_regression.png`; manifest round-trip
  `build/sandbox_carved.scene.json`; 0 validation errors on sandbox and Sponza.
- Pending: 2B-1/2B-2 hit-material GI + NRD runtime dispatch; future headless
  fastgltf/meshoptimizer/KTX2 cooker consuming `assets_src/` -> `assets_cooked/`.

## Slice 4 — Playable Medieval Showcase Sandbox (implemented, Release-verified)

- Release build `windows-x64-release`, Jolt v5.7.0 `/fp:precise`, JobSystemThreadPool
  interactive (15 threads) / single-thread headless, zero quaternion asserts.
- Real CC0 4K Poly Haven props (barrel, chest, lantern, boulder, fern, stool) loaded
  through the shared glTF path with shared BLAS per AssetID; procedural stand-ins removed.
- Closed ridge cave roof (1.25-1.85 m rock), camExposed=0 inside keep and cave,
  lens-drop gate/drain verified, rain streak depth test against scene viewZ.
- POM enabled by default; texture load 1002.66 MiB @2048 / 4010.66 MiB @4096.
- Dear ImGui v1.93.1 panel, hotkeys, F11 fullscreen, `--run-seconds`, SceneManifest round-trip
  (`build/slice4_roundtrip.scene.json`, resting drift 0.0 m) and Slice 3 manifest compat.
- Captures: `build/slice4_showcase_outside.png`, `slice4_showcase_inside_keep.png`,
  `slice4_showcase_cave.png`, `slice4_collapse.png`, `slice4_imgui.png`,
  `slice4_props_4k_closeup.png`, `slice4_release_sponza.png`. Details in `SLICE4_REPORT.md`.
- Still pending: Slice 5 2B-1/2B-2 GI + NRD + SHaRC; Slice 6 KTX2/BCn cooker.

## Slice 4 Polish Pass (Release gate)

- Ingestion: 4 glTF scan archives extracted to gitignored `assets_src/imported_scans/` and
  registered once each (scan_half_timbered_pack_1, scan_eastnor_castle,
  scan_mar_saba_monastery, scan_st_giles_cripplegate) with `.meta.json` sidecars +
  `ASSETS_MANIFEST.json` entries; meshopt decimation budget `maxImportedTriangles=140000`.
  `medieval_banquet_high.zip` inspected and skipped (FBX-only, 147 FBX + 695 4K JPGs, no LODs).
  `.gitignore` excludes megascans_inbox / megascans / imported_scans raw files.
- Sky: periodic integer-hash noise + quintic interpolation removes cloud grid shards;
  smooth cloud-plane projection + horizon fade removes horizon seam; circular sun glow/disc.
- POM: grazing-angle taper (`smoothstep(0.10,0.40,ndotv)`), 5-step binary refinement,
  biased/faded self-shadow, defaults `pomScale 0.028`, `pomShadowStrength 0.55`.
- Defaults: `sandboxBodyCount = 0`, `maxTextureUploadSize = 4096` (2048 fallback),
  wetness masked by `smoothstep(0.05,0.35,geoN.y)`.
- VRAM: 4906.67 MiB textures at 4096 (4096 stays active), 1386.67 MiB at 2048.
- Round-trip `build/slice4_roundtrip.scene.json` (customAssets=10) resting drift 0.0 m.
- Details and still-open items: `SLICE4_POLISH_REPORT.md`.

## Slice 4.5 (partial — pipeline/4K half)

- 4K UHD 3840x2160 capture verified (swapchain + PNG), maxTextureUploadSize default 4096,
  ImGui 2x DPI scaling. 4K GPU: sandbox total 5.3-6.8 ms (resolve 4.3-5.0, taa 0.47),
  Sponza total 4.50 ms (resolve 2.74, taa 0.379); 0 validation errors.
- Lazy scan boot: default sandbox registers no scans (logs `[scan] lazy`), boot 11.0s -> 5.0s,
  texture VRAM 4906.67 -> 4010.66 MiB @4096; `--preload-scans on` or a scene manifest loads them.
- `tools/fbx_to_glb.py` (Blender 5.3 headless) + 3 converted banquet GLBs (5.0k/5.0k/7.0k tris,
  3x 4K each) registered in manifest/importedScans and placed inside the keep when loaded.
- Quick polish: slabs raised +5cm, aged_oak UV 1.8 m, per-instance kit UV origin hash.
- Full editor workspace (toolbar/outliner/inspector/gizmo/undo/play-stop/picking/asset drawer/
  zip-FBX browser/templates) is still pending; see SLICE4_5_REPORT.md.

## Placement System Pass (done)

- [x] Rotation: R (+90 deg), Shift+R (-90 deg), mouse wheel in `rotateStepDeg` steps,
      face-aligned auto-yaw when mounting against vertical faces, click places with ghost yaw.
- [x] Visible build grid on the targeted floor plane (minor/major lines every 4 cells,
      axis highlight) + translucent green/red ghost box with edges and reticle.
- [x] Overlap-free snapping: OBB SAT against every placed body, SDF terrain-embed rejection,
      downward-ray support height seating, spiral ring search (`snapSearchCells`) for the
      nearest valid cell, blocked ghost when none found.
- [x] Tab block inventory quick menu: 4-column preview-thumbnail cards (real mesh
      silhouettes), search, number-key badges, click-to-select, input isolation.
- [x] Knobs wired through RenderSettings <-> lighting.cfg/optics.cfg <-> CLI
      (`--build-overlay`, `--rotate-step`, `--snap-search-cells`, `--inventory-open`) and ImGui.
- [x] Release build + Debug validation (0 VUIDs) across sandbox and sponza.
- [x] Pitch/roll/flip orientation: X pitch 90, Z roll 90 (stands a lying beam), F flip 180,
      Shift variants reverse; 3D OBB overlap + ghost box follow the full rotation.
- [x] Level, gap-free snapping: hit-body-aware face mounts (flush on the hit body's own
      axis, bottoms aligned to the hit wall), exact top-plane stacking on the hit body's
      local lattice, piece-sized ground steps (2 m walls on even centres), and flush
      footprint-extent ring search (no grid gaps).

## Phase 6 — Packaging and release build (L19, done 2026-12-24)

- [x] Encrypted `.vkasset` packs (image/HDR/blob) with HMAC-SHA256 tamper checks and
      runtime loaders for cooked textures, model GLBs and the HDR sky.
- [x] One-command packer `python tools/package_release.py --smoke`: cooks seed content,
      produces a signed manifest (source, licence, order number) and fails on missing or
      unverified provenance; package contains no source or editor files.
- [x] Delta updates via `--make-update`; old v2 save tested in the packaged runtime;
      Debug validation smoke 0 VUID. Evidence: `build/tests/l19_package_*.log`,
      `build/package/vk_triangle`, `packaging/README.md`.

## Phase 6 — Photo mode, depth of field and final grading (L17a, done 2026-12-24)

- [x] View-Z golden-angle disc depth of field in tonemap with focus distance and f-stop,
      five display-space grades (none/warm/cool/film/mono), graphics/optics UI controls,
      P toggle with HUD-hiding overlay, and slow-motion simulation scale.
- [x] Evidence: `tools/tests/phase6_photo_mode.json` PASS, sharpness and warmth
      comparisons in `build/tests/phase6_photo_mode*.png/.log`, Debug validation smoke
      0 VUID. Frame generation (L17b) stays open.

## Phase 6 — Pier and shore content (L14a, done 2026-12-24)

- [x] Imported the CC0 modular wooden pier pack (1024 px textures) and authored
      `projects/templates/pier_shore.scene.json` with a carved wet basin and water puddles.
- [x] `tools/tests/phase6_pier_shore.json` PASS, capture `build/tests/phase6_pier_shore.png`,
      Debug validation smoke 0 VUID.

## Phase 6 — Classic Great Hall content (L14b, done 2026-12-24)

- [x] Converted the instructed Classic+Great+Hall+Exported+formats.zip GLB with
      tools/import_great_hall.py (foliage/ground removed, 400k tris, 1024 textures, 56 MB)
      and authored projects/templates/great_hall.scene.json with stable assetId 8120.
- [x] `tools/tests/phase6_great_hall.json` PASS, interior/exterior captures
      (phase6_great_hall.png, l14_great_hall.png), Debug validation smoke 0 VUID. The old
      small keep/table preview stays renamed banquet_table and is not counted.
- [x] Gothic Library: SHC+Gothic+Library+1.2+cc0.zip GLB converted to
      assets_src/packs/zzzz_gothic_library/gothic_library.glb (350k tris, 1024 textures)
      and placed by projects/templates/gothic_library.scene.json (assetId 8121);
      phase6_gothic_library.json PASS, interior/exterior captures, Debug smoke blocked by
      the parallel agent's taskkill at startup.
      the parallel agent's taskkill at startup.
- [x] Dungeon: DungeonAndPropsPack.blend converted with tools/import_dungeon_room.py to
      assets_src/packs/zzzz_dungeon/dungeon_room.glb (135690 tris, 13 materials, 40
      textures at 1024, 66 MB) and placed by projects/templates/dungeon.scene.json
      (assetId 8122, quarter-turned second copy closes the walls, stone_wall_door 3003 at
      the entry); phase6_dungeon.json PASS, captures phase6_dungeon.png and
      l14_dungeon.png, Debug validation smoke 0 VUID.
- [x] Palace: Palace+Inside+.blend converted with tools/import_palace.py (materials
      rebuilt from local CC0 sets because the source textures were missing, outer backdrop
      box dropped, UVs cube-projected at 2 m, 85452 tris, 1024 textures, 8.3 MB) and
      placed by projects/templates/palace.scene.json (assetId 8123); phase6_palace.json
      PASS, captures phase6_palace.png and l14_palace.png, Debug validation smoke 0 VUID.
      Source asset is a windowless interior shell.
- [x] Horizon landmarks: projects/templates/horizon_landmarks.scene.json seats
      eastnor_castle (assetId 8124) and mar_saba_monastery (assetId 8125) on the horizon
      ridge ring at r ~1790 m; scan metas tag them landmark and src/meshlet.cpp skips
      distance culling and LODs for landmark assets so they stay visible past the far draw
      distance; phase6_horizon.json PASS, captures phase6_horizon.png and
      l14_horizon_castle.png (castle silhouette on the ridge) plus
      l14_horizon_monastery.png (seated but slab-like cropped scan), Debug smoke 0 VUID.
      All L14 content complete (pier, great hall, library, dungeon, palace, horizon).

## Phase 6 — Terrain cell streaming (L15a, done 2026-12-24)

- [x] Distance cell streaming for terrain chunks: chunkStreamRadius setting (0 = off),
      unload past radius*1.25+8 m (mesh buffers, BLAS, physics chunk shape released) and
      budgeted re-mesh within radius+4 m, damage kept from stored SDF samples and CSG ops
      with a reload triangle-count check; --stream-orbit camera CLI for soak runs.
- [x] stream_world.scene.json (12x3x12 cells, 192 m, carveSphere crater),
      phase6_streaming.json PASS (activeChunks 142-151/432, streamedOut 476, streamedIn
      265, reloadSame=265 reloadDiff=0), Debug validation smoke 0 VUID.
- [ ] L15b: 8K hero surface textures streamed by distance; full one-hour 512 m budget soak;
      add the streaming scene to the demo list and release package (currently absent).
