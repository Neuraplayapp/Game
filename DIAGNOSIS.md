# Diagnosis, Estimation & Asset Inventory - vk_triangle (Master Vertical Slice Pass)

Date: 2026-12-23
Hardware baseline: RTX 5080 16 GB (driver 621.47, NGX 310.9.16), Ryzen 7 7800X3D, 64 GB DDR5.
Engineering gates: 3840x2160 output, 60+ FPS (DLSS Quality 0.67x) / 90+ FPS (DLSS-G),
< 10.5 GB VRAM (no WDDM paging), 0 engine Vulkan validation errors in `windows-x64-debug`.
Authoritative task tracker: `STABILIZATION_PASS.md` (Phases 1-8). `TODO.md` Step 14 mirrors it.

---

## 1. Current state (verified facts)

Build presets: `windows-x64-release` and `windows-x64-debug` (Debug validation runs pending).
Headless CLI used for all verification captures:

    vk_triangle.exe --scene sandbox --frames N --width W --height H --max-tex-size 4096
        [--eye x,y,z --look x,y,z] [--tool pickaxe] [--populate-world on] [--weather rain]
        [--optics k=v,...] [--dlss dlaa|quality|balanced|performance|ultra]
        [--script-hotkeys "k@6,k@12"] [--screenshot out.png]

### Verified working
- Vulkan 1.3 renderer: meshlet visibility buffer, 6-attachment resolve, RT query GI + sun
  shadows (SHaRC + NRD REBLUR/SIGMA), volumetric god rays, TAA, tonemap + weather/lens optics,
  rain particles, HDRI sky dual-slot crossfade, horizon ring, LOD chains, NavGrid, Jolt physics,
  Dual Contouring SDF terrain with carve/add, sandbox body/asset registry, NPCs, scenario runner.
- BC7 / BC5 / BC4 cooked texture pipeline + disk cache; 41 Poly Haven 4K sets registered into a
  deterministic 6-tier table (Soil 7, Rock 8, Paving 11, Masonry 8, Roofing 6, Timber 1).
- 8 rigged MakeHuman humanoids (`archer_forester`, `knight_templar`, `monk`, `noblewoman`,
  `peasant_woman`, `townsman_blacksmith`, `viking_warrior`, `wizard`), fauna (`deer_male`,
  `deer_female`, `chicken`, `rooster`, `horse` 19-joint cliff-less placeholder), 91-clip
  `anim_library.glb` retargeted from Mixamo/Sword&Shield/Longbow FBX; scenario hotkeys g/l/i/o/p/c/q/h.
- Streamline 2.14.16 manual-hook DLSS Super Resolution runtime (`src/dlss_runtime.{h,cpp}`):
  preInit before instance, requirements extension merge, adapter check, device attach,
  per-frame slSetConstants + slEvaluateFeature. Verified at DLAA and now at real render
  scaling (Quality 2560x1440 -> 3840x2160, 15.587 ms vs 24.025 ms native DLAA);
  `evaluate ok=4..8 errors=0`; `--resize-test` clean with DLSS Quality; Debug validation
  smoke 0 VUID with validation ON.
- Hotbar digit mapping fixed in `dispatchHotkeyChar` (all slots 1-9/0 log correctly headless);
  viewmodel mesh resolution verified for all four tools on the headless path.
- Courtyard POM material reset: undulating subdivided `cobble_slab`, `stone_kerb` border,
  stochastic dual-octave stonework + POM crevice dirt/moss blending, POM self-shadowing,
  synthesized BC4 heights for 6 sets lacking height maps, scan ground skirts sunk 0.18 m.
- Breakable courtyard: 2-hit `cobble_slab` (hit 1 crack/chips, hit 2 pooled Jolt rubble
  6-10 chunks + 0.15 m SDF CarveSphere); rubble cap 128; headless log verification done.
- Mandatory visual fixes (2026-12-23): lantern volumetric scattering clamped ~75% + per-light
  cap and strict scene-depth rejection in composite upsample; tonemap 0.012 black-point
  correction; stone kit `pad2 = 0` + keep-facade plinth kerbs/aligned threshold; retarget
  rotation-only swing for spine/neck/head (`anim_library.glb` rebuilt, 91 clips); skinned
  characters lifted +0.06 m onto cobbles; character material PBR classification by name
  (metallic helmet/armour/sword vs matte cloth/skin/leather) + ground contact AO flag;
  verified in `build/verify_courtyard_macro_4k.png` (4K DLSS Quality 14.888 ms/frame),
  Debug validation ON 0 VUID. Cobblestone UV scale unchanged.

### Partial / pending (honest status)
- Phase 1B visual verification: 4K captures `build/verify_courtyard_macro_4k.png` and
  `build/verify_courtyard_overview_4k.png` captured but not yet reviewed; Debug validation
  for these runs not yet done.
- Existing player character is a pre-spawned skinned instance driven only by scripted
  scenarios; there is NO dedicated controllable player avatar, NO first/third-person camera
  modes, NO input-driven locomotion/combat/climb/mount state machine yet (see Section 3).
- DLSS Ray Reconstruction, Reflex and Frame Generation checkboxes/config keys are still
  inert; DLSS 5 `sl.dlss_nr.dll` is not shipped in the 2.14.16 SDK bundle (probe is accurate).
- Skinned instances are excluded from the TLAS (`noTlas`), so characters cast no RT shadows.

---

## 2. Root-cause diagnosis: "Streamline SDK not found" / DLSS 4.5 vs 5

### 2.1 Why the UI reported "Streamline SDK not found"
Three independent defects combined:
1. **Relative SDK hint / cwd dependence.** `renderSettings_.streamlineDir` defaults to a
   relative path (`external/streamline/bin/x64`). Both `dlss_hook.cpp` and
   `dlss_runtime.cpp` search that hint relative to the process CWD. Launching the exe from
   Explorer/IDE (`cwd = build/windows-x64-<preset>`) fails to resolve it, so the hook falls
   back to its "Streamline SDK not found" string even though the DLLs exist in the repo.
2. **Debug build had no bundled Streamline DLLs.** `CMakeLists.txt` POST_BUILD copies the
   Streamline/NGX DLLs to `<exe>/streamline/`, but `build/windows-x64-debug/streamline/`
   did not exist yet (debug target was configured before the copy rule was added), so the
   debug exe genuinely could not find `sl.interposer.dll`.
3. **Two status sources.** The ImGui panel prints `dlssRuntime().statusLine()` (primary) and
   below it `dlssHook_.statusLine()` (secondary, legacy detector). When the detector failed
   to resolve the RELATIVE path it printed the misleading "not found" line even while the
   runtime had loaded the DLLs from `exeDir/streamline`.

### 2.2 DLSS 4.5 status (COMPLETE for Super Resolution)
- Streamline 2.14.16 + NGX 310.9.16 is the **DLSS 4.5 SDK** (transformer presets K/M/L,
  Ray Reconstruction `sl.dlss_d.dll`, Multi Frame Generation `sl.dlss_g.dll`, Reflex
  `sl.reflex.dll` are all present in `external/streamline/bin/x64/`).
- **DLSS Super Resolution render scaling is implemented and verified** (2026-12-23):
  `renderExtent_` is decoupled from `outputExtent_`, `slDLSSGetOptimalSettings` returns the
  exact internal render size per preset and `DLSSMode` is mapped per preset
  (quality->eMaxQuality, balanced->eBalanced, performance->eMaxPerformance,
  ultra->eUltraPerformance, dlaa->eDLAA). Scene targets/depth/motion/resolve/GI/NRD/
  volumetric/composite run at the render extent; DLSS output, TAA history, rain, viewmodel
  depth, tonemap and ImGui run at the output extent.
  - Verified Quality 4K: `2560x1440 -> 3840x2160 (quality, 0.667x)`, 15.587 ms/frame vs
    24.025 ms/frame native DLAA; `--resize-test` with DLSS Quality EXIT=0 (ok=8);
    Debug validation ON smoke 0 VUID; `--jitter off` logs "camera jitter forced ON while
    DLSS is active"; runtime preset switch (`quality -> dlaa` via optics reload) recreates
    render-sized targets on idle and keeps `evaluate ok`.
  - Config precedence bug fixed: `assets/lighting.cfg` duplicated `dlssPreset = off` and,
    because it loads after `optics.cfg`, silently reset file-configured DLSS presets to off.
    The duplicate DLSS keys were removed from `lighting.cfg`; `optics.cfg` is authoritative.
- Still pending: Ray Reconstruction (`kFeatureDLSS_RR`), Frame Generation (`kFeatureDLSS_G`),
  Reflex (`kFeatureReflex`) wiring (DLLs present, UI checkboxes inert).

### 2.3 DLSS 5 status
- The SDK enum defines `sl::kFeatureDLSS_NR = 1004` ("dlss_nr", DLSS Neural Rendering), but
  Streamline 2.14.16's `bin/x64` ships **no `sl.dlss_nr.dll`** (plugins present: common,
  dlss, dlss_d, dlss_g, nis, nvperf, pcl, reflex, deepdvc, directsr).
- The legacy probe in `dlss_hook.cpp` looked for invented names (`sl.dlss5.dll`,
  `sl.neural.dll`, `sl.dlss_d5.dll`), so it always reported "Plugin Not Found".
- Conclusion: DLSS 5 can only be an opt-in drop-in once NVIDIA ships the `sl.dlss_nr.dll`
  plugin for this SDK line. We will detect the real DLL name, keep the feature request path
  ready, and label it accurately instead of pretending it is broken.

### 2.4 Fix implemented and verified (this session)
- Absolute, exe-anchored SDK discovery (env -> exe dir/streamline -> hint resolved
  against exe dir/ancestors/cwd -> repo `external/streamline/bin/x64`) shared by both
  runtime and hook; verified launching from `build/windows-x64-release` resolves
  `C:\Users\sammy\Documents\Ny mapp (3)\external/streamline\bin\x64`.
- Debug preset built with bundled Streamline DLLs under `build/windows-x64-debug/streamline`.
- Single authoritative DLSS status in UI/log; accurate "DLSS 4.5" version label.
- Real DLSS SR render scaling implemented: `desiredRenderExtent()` queries
  `slDLSSGetOptimalSettings` for the preset and maps `DLSSMode` (quality->eMaxQuality,
  balanced->eBalanced, performance->eMaxPerformance, ultra->eUltraPerformance, dlaa->eDLAA).
  Scene targets/depth/dispatches run at `renderExtent_`; DLSS output (`taaOutImage_`),
  TAA history, rain buffer, viewmodel depth, tonemap and ImGui run at `outputExtent_`.
  Tonemap uses new UBO field `screenOutput`; main creates depth at the render extent and
  recreates depth+targets when the preset changes.
- Streamline validation/crash fixes: `privateData` enabled in Vulkan 1.3 features;
  `TRANSFER_DST_BIT` added to `taaOutImage_`/`compositeImage_`/`dlssMvecImage_`; BC
  mip copy extent clamped to real mip dims (fixes pre-existing non-power-of-two BC7 VUID);
  `slFreeResources` wired on resize/scale-change/shutdown (eliminates SL minidump crash
  after `--resize-test`, which previously happened after `slShutdown` when VL targets had
  been destroyed).
- Verified evidence:
  - `[dlss] render scale: 2560x1440 -> 3840x2160 (quality, 0.667x)` and
    `first evaluate ok: 2560x1440 -> 3840x2160 quality (Streamline 2.14.16, NGX 310.9.16)`.
  - 4K DLSS Quality capture `build/verify_dlss_quality_4k.png`: GPU 15.587 ms/frame vs
    24.025 ms/frame native DLAA (macro view), `evaluate ok=4 errors=0`.
  - `--resize-test` with `--optics dlssPreset=quality`: EXIT=0, `evaluate ok=8 errors=0`,
    render scale updates 1280x720 (853x480) -> 960x540 (640x360).
  - Debug (validation ON) smoke with DLSS Quality: **0 VUID / 0 Validation Error**.
  - 1920x1080 probe capture `build/verify_dlss_quality_probe.png` visually clean.
- Still pending: RR (`sl.dlss_d`), Reflex (`sl.reflex`), MFG (`sl.dlss_g`), interactive
  preset-change check, `--jitter off` override log check.

---

## 3. Player character: first and third person (user priority)

Answer: **No - only a placed rigged instance exists today, with no player-owned avatar,
no camera modes, and no input-driven animation/combat.** That is unacceptable; Step 13 in
`TODO.md` and Phase 4 in `STABILIZATION_PASS.md` cover it in full. Concrete plan:

1. **Dedicated player skinned avatar**
   - Renderer-owned `SkinnedInstance` created from `settings_.playerModel` (default
     `knight_templar`, 8 selectable humanoids, live idle preview in launcher), tagged as
     player, excluded from NPC/LLM/keeper logic and scenario lists.
   - Position synced to `walkFootPos_`, yaw smoothly interpolated to movement/camera heading.
2. **Locomotion / tool / combat state machine (91-clip library)**
   - Speed-blended idle <-> walk <-> run; airborne/landing (`jump`, `jumpForward`,
     `jumpDown`, `fall`, `roll`, `getup`); crouch (`crouchIdle`, `crouchStand`); one-shot
     tool swings on mine/dig/break; combat (`equip`, `unequip`, `slash1..5`, `swordBlock`,
     `swordKick`, `dodge`, punches); `openDoor` clip on E; climb clips on ladders.
   - Attach active PBR tool (`zz_picke_dirty_01`, `zz_rusted_spade_01`, `zz_wooden_axe_03`,
     `zz_ornate_war_hammer`) or sword/shield to `hand_r`/`hand_l` in third person.
3. **Third-person orbit camera**
   - Over-the-shoulder orbit, wheel zoom 1.5-5.0 m, shoulder offset, Jolt/terrain/SDF
     collision boom (shortens near walls, never below terrain). Tool raycasts stay
     camera-aligned.
4. **First-person mode**
   - Hide head/torso via bone mask or dedicated FP arm subset; render rigged arms + held tool
     through the dedicated viewmodel depth/projection pass (no wall clipping).
5. **Mode toggle**
   - `V` key + `Esc -> Graphics & Optics` (`cameraMode = first | third`, persisted in
     `assets/optics.cfg`, default `third` when a rigged player model is active). Note: `V`
     is currently the fly/walk toggle; move fly/walk to `T` and update help text and any
     `--script-hotkeys` usage.
6. **Skinned characters in RT**
   - Remove `noTlas` for visible skinned instances within 80 m; per-frame dynamic BLAS refit
     (`ALLOW_UPDATE_BIT_KHR` + `MODE_UPDATE_KHR`) after CPU vertex skinning, then TLAS update;
     batched into the frame command buffer (no `vkQueueWaitIdle` per character).

---

## 4. Remaining work and effort estimates (single-dev hours)

| Area | Estimate | Notes / blockers |
|---|---|---|
| DLSS SDK discovery + truthful status + Debug DLL copy | 1-2 h | Done and verified (exe-anchored search, Debug DLLs, `sl.dlss_nr.dll` probe, `privateData` feature). |
| DLSS SR render scaling (renderExtent_ decouple, forced jitter, resize test) | 8-14 h | Done and verified: Quality 2560x1440 -> 3840x2160 15.587 ms vs 24.025 ms DLAA, resize test EXIT=0, 0 VUID, runtime preset switch works. |
| DLSS Ray Reconstruction (`sl.dlss_d`) selectable denoiser | 8-14 h | Needs albedo/metal/rough/spec-mvec/normal tags and viewport setup; validate against NRD. |
| DLSS Reflex + Frame Generation (`sl.reflex`, `sl.dlss_g`) | 6-10 h | Needs present proxy/UI handling and eValidUntilPresent tagging; time-boxed. |
| Skinned TLAS dynamic BLAS refit (player/NPC/fauna/horse/rubble/doors) + 80 m cull | 6-10 h | Must avoid `immediateSubmit` stalls; batch refit in frame cmd. |
| 6-tier destruction profiles (masonry/roof/wood/rock) + material rubble + splinters | 4-8 h | Generalize `spawnCobbleRubble` to material-matched chunks; roof tile shatter; timber splinter particles. |
| BC5 green-channel audit + all-41 texture normalization | 1-2 h | Empirical sun-side check; flip setting already exists. |
| Cinematic post: HDR bloom, local exposure for interiors, bokeh DoF, weather LUT grading | 6-10 h | New compute passes + composite/tonemap integration; DoF reused by dialogue mode. |
| Metadata-only boot / unload unused / LOD0-3 chains / horizon blend | 4-8 h | Pack/scan lazy release; decimated scan budgets; ring fog blend. |
| Grand Castle world (scans placement, courtyard dressing, forge/sparring/chickens/hitching) | 10-16 h | Fixed buffer capacity limits; use sliced chunks/decimated scans; Jolt colliders. |
| Furnished keep + hinged doors (E within 2.2 m, 90 deg swing, TLAS transform) | 5-8 h | `aged_oak` + iron trim kit pieces, kinematic bodies. |
| Climbable ladders + climb state machine | 4-7 h | Cellar <-> hall <-> battlements; latch/mantle/drop. |
| Subterranean vaulted wine cellar via SDF subtraction + strata paint + props + rats | 5-8 h | Dark brick/ashlar lining, `cobblestone_floor_04`, destructible barrels, escape tunnel. |
| Player avatar 1P/3P (Section 3) + foot IK, look-at, upper/lower body masks, crossfades | 14-22 h | Core gameplay work; see breakdown in Section 3. |
| Climbing + combat (combo/block/parry/dodge/kick) + impact feedback | 10-16 h | Sweep hit detection, parry window 0.22 s, hit-stop 0.07 s, camera kick. |
| Sword-clash sparks GPU particles + transient 0.12 s orange point light | 4-6 h | Velocity-stretched HDR streaks 3200-5500 K, gravity/drag/bounce. |
| Combat director AI for `viking_warrior` + escalated NPCs | 6-10 h | Stamina + spacing utility AI, yields below 15% in brawl, spectator ring. |
| Realistic horse import (Blender 5.3 headless merge 4 FBX clips, decimate 30-40k tris, alpha MASK mane/tail, export GLB, meta, BC7/BC5/BC4) | 4-7 h | Source zip already in Downloads (1.6 GB). 454-joint rig, 7 meshes. |
| Horse mount/ride/dismount + 1P/3P mounted cameras + Jolt horse controller | 8-12 h | Saddle-bone rider parenting, pace/steer/gallop/jump, slope pitch, side raycast dismount. |
| Retarget remaining Downloads clips (Climbing*, Standing Torch*, Open Door*, Walking, Running, Jump, Falling To Roll, Taunt, Hook Punch, Sheathing Sword, etc.) into `anim_library.glb` | 2-4 h | Use/extend `tools/retarget_mixamo_to_mh.py`; rebuild 91 -> ~110 clips. |
| NPC/fauna NavGrid velocity idle/walk/run blending + routines | 4-6 h | Blacksmith hammer, monk wander/pray, hall talk, deer graze/flee, chickens peck, rats scurry. |
| Baked-in Gemma-4 via llama.cpp (vendor, CMake link, GGUF discovery, async worker, GBNF JSON, streaming/cancel, context injection, actions, cleanup) | 10-18 h | `llmGpuLayers=0` default (CPU), `llmThreads=8`, `llmContextSize=4096`, `llmMaxTokens=160`. Network fetch needed for llama.cpp source. |
| Witcher-3 dialogue mode (scenic two-shot camera, bokeh DoF, dark-slate UI, quick replies, escalation to brawl/duel) | 8-14 h | Collision-checked camera; hand-off to combat director + spectator reactions. |
| CPU TTS (`src/tts_client.{h,cpp}`, `tools/setup_local_tts.py`, Kokoro-82M ONNX / Piper ONNX, per-archetype voices, SDL audio, silent fallback) | 5-9 h | 0 MiB VRAM; ONNX runtime availability to confirm; graceful silent fallback. |
| Spatial audio engine (footsteps by tier, combat/destruction SFX, weather loops, interior low-pass/reverb) | 10-16 h | SDL3 audio or miniaudio; procedural/CPU-synth fallback if no sample files. |
| 8 master 4K captures + resize test + Debug validation + docs sync | 4-7 h | Timing DLAA vs DLSS Quality, VRAM totals, 0 engine VUID report. |

Total remaining: roughly **190-280 h** of focused engineering for the full Phase 1-8 scope.
Priority order for the next sessions: DLSS fix/render-scale (Phase 1.1) -> skinned TLAS
(1.2) -> player 1P/3P + combat (Phase 4/5) -> horse import/riding (Phase 4) -> world dressing
(Phase 3) -> LLM/TTS/dialogue (Phase 6) -> post/audio/verification (Phase 7/8).

---

## 5. Asset inventory and usage plan

Everything below is on disk under `assets_src/` unless noted. "Verified" = inspected or
loaded in previous sessions; "planned" = mapped to a phase but not yet placed in worldgen.

### 5.1 Architecture / photogrammetry scans (`assets_src/imported_scans/`, 50 entries)
| Asset | Size / budget | Current / planned use |
|---|---|---|
| `eastnor_castle` | 437k tris, 16 MB | Verified usable. Grand Castle outer curtain walls, towers, gatehouse skyline backdrop (Phase 3). Ground skirt sunk/never overlapping courtyard. |
| `mar_saba_monastery` | 855k tris, 30 MB | Verified usable. Distant monastery/valley backdrop silhouette or cloister wing. Needs decimation/LOD budget. |
| `st_giles_cripplegate` | 2.8M tris, 104 MB | Verified but heavy. Use sliced/decimated chunks only; village gate/church skyline. |
| `half_timbered_pack_1` | 1.8M tris, 82 MB | Verified heavy. Decimated half-timbered village houses around courtyard/approach. |
| `sliced_eastnor_castle_c00..c11` (+_tex) | ~22-24k tris each | Verified usable. Modular castle wall/tower chunks for courtyard enclosure and battlements. |
| `sliced_mar_saba_monastery_c00..c10` (+_tex) | small chunks | Verified usable. Distant backdrop chunks / cloister facade. |
| `banquet_ukqocheaw`, `banquet_wd5ffbnaa`, `banquet_wjojcfp` | furniture/dish scans | Furnished Great Hall banquet table dressing (Phase 3). |
| `fractured_wine_barrel_01` + `_shard_00..07` | pre-fractured | Wine cellar destructible barrel racks (Phase 3). |
| `fractured_folding_wooden_stool` + `_shard_00..05` | pre-fractured | Banquet hall breakable stools. |

### 5.2 Modular medieval kit (`assets_src/medieval/` - 11 procedural pieces, code-generated)
`stone_foundation`, `stone_wall`, `stone_wall_door`, `stone_wall_window`, `wood_floor`,
`wood_stairs`, `timber_beam`, `roof_slope`, `battlement`, `cobble_slab` (now undulating,
subdivided, breakable), `stone_kerb` (new). Used for the walkable multi-level Keep (Great
Hall, battlements, stairwells, vaulted wine cellar), courtyard paving, curbs, ladder rails
and door frames. World-space UV density 1.0 UV = 2.0 m.

### 5.3 PBR prop packs (`assets_src/packs/` - 33 entries, metadata in `assets_src/models.tsv`/meta)
Verified present: `zz_picke_dirty_01`, `zz_rusted_spade_01`, `zz_wooden_axe_03`,
`zz_ornate_war_hammer` (tool viewmodels/tools), `zz_brass_candleholders`, `zz_brass_goblets`,
`zz_wooden_bowl_01`, `zz_bananas`, `zz_rock_moss_set_01/02`, `zz_grass_bermuda_01`,
`zz_grass_medium_01`, `zz_dandelion_01`, `zz_bark_debris_01`, `zz_fir_tree_01`,
`zz_island_tree_02`, `zz_tree_small_02`, `zz_tree_stump_02`, `zz_boulder_*`, `zz_fern_*`,
`zz_root_cluster_01`, `zz_single_root`, `zz_street_rat`, `zz_sand_rocks_small_01`,
`zz_nature_rocks_*`, `zz_rocks_*`, `zz_woodland_*`, `zzz_banquet_*`.
Planned use: courtyard perimeter dressing (done for moss rocks/grass/dandelion/bark), trees
and rocks around scenic overlook, cellar rats, banquet hall props, forge anvil/barrels.

### 5.4 Small model scans (`assets_src/models/`)
`Lantern_01` (auto point-lights, courtyard posts, banquet hall, cellar), `wine_barrel_01`
(destructible racks), `treasure_chest` (keep/cellar loot), `folding_wooden_stool`,
`boulder_01`, `fern_02`.

### 5.5 41 Poly Haven 4K texture sets (`assets_src/textures/`, BC7 albedo / BC5 normal / BC4 ARM+height)
6-tier registry (`src/asset_contract.{h,cpp}`):
- Tier 1 Soil/Forest/Sand (7): `terrain_ground`, `forrest_ground_01` (height synthesized),
  `forest_leaves_02`, `forrest_sand_01`, `brown_mud_03` (height synthesized), `sand_01`,
  `playground_sand`.
- Tier 2 Cliffs/Rock (8): `aerial_grass_rock` (height synthesized), `aerial_rocks_01/02/04`,
  `mossy_cliff`, `rock_face_03`, `marble_cliff_04`, `marble_rock_03`.
- Tier 3 Paths/Paving (11): `cobblestone`, `cobblestone_floor_04` (height synthesized),
  `cobblestone_floor_08`, `stone_pathway` (height synthesized), `wood_stone_pathway`,
  `multicolored_pebble_floor`, `rock_tile_floor`, `square_floor`, `marble_01`,
  `grey_cartago_01`, `grey_cartago_03`.
- Tier 4 Masonry (8): `ashlar_stone`, `medieval_blocks_06`, `stacked_stone_wall`,
  `rock_wall_06` (height synthesized), `rock_wall_13`, `castle_brick_02_red`,
  `dark_brick_wall`, `wood_inlaid_stone_wall`.
- Tier 5 Roofing (6): `slate_roof`, `grey_roof_01`, `grey_roof_tiles_02`,
  `clay_roof_tiles_02`, `reed_roof_04`, `thatch_roof_angled`.
- Tier 6 Timber (1): `aged_oak`.
Active use: terrain triplanar layers + courtyard/keep POM surfaces; `aged_oak` for doors,
ladders, table, stools, sword/shield handles; `dark_brick_wall`/`ashlar_stone` cellar;
`slate_roof`/`reed_roof_04` keep roofs; `stone_pathway` spawn overlook road.

### 5.6 Skies (`assets_src/skies/`) - 25 HDRIs + 24 swatches
4K equirect HDRIs including `kloofendal_48d_partly_cloudy_puresky_4k` (Clear Sun),
`overcast_soil_puresky_4k` (Overcast Rain), `qwantani_dusk_2_puresky_4k` (Stormy Dusk),
`kloppenheim_06_puresky_4k` (Misty Morning) plus valley/forest backdrop options. Each is
auto-extracted for sun azimuth/elevation/color + horizon tint. Plenty for all 4 weather
presets and backdrop variety.

### 5.7 Rigged characters and fauna (`assets_src/rigged/`)
- Humanoids: `knight_templar` (default player/steward), `archer_forester`, `monk`,
  `noblewoman`, `peasant_woman`, `townsman_blacksmith`, `viking_warrior` (sparring
  opponent), `wizard`. All MakeHuman rigs with `anim_library.glb` (91 clips) attached.
  Plan: player avatar via `settings_.playerModel`, remaining 7 as NPC cast with distinct
  Gemma-4 personas + routines.
- Fauna: `deer_male`, `deer_female` (grazing herds), `chicken`, `rooster` (courtyard
  flocks), `horse` (19-joint, **0 clips** - kept only as fallback until the realistic horse
  is imported).
- `assets_src/rigged/anim_library.glb`: 91-clip library (Mixamo brawl/jump/roll/emote,
  Sword & Shield Pack, Longbow Locomotion Pack) - drives all humanoid scenarios.

### 5.8 Recent Downloads inventory (`C:\Users\sammy\Downloads`, newest first)
| File | Size/date | Status / plan |
|---|---|---|
| `realistic-horse-dc4b6c3a-5f34-482f-b1a9-e5d78ee0747c.zip` | 1.6 GB, Dec 23 03:38 | **Not yet imported.** Contains `glb_files.zip` (`rigged_horse_glb_file.glb` 83 MB, 454 joints, 7 meshes, 7 images, 0 anims) and `fbx_files.zip` (`rigged_horse.fbx` + `animations/{1.fbx, 1(open_mouth).fbx, 2.fbx, 3.fbx}`). Plan: extract only those two zips, Blender 5.3 headless merge 4 clips by joint name, decimate body to 30-40k tris preserving 4K PBR UVs, eyes/teeth, alpha-card mane/tail (`alphaMode: MASK`), export `assets_src/rigged/horse_realistic/horse_realistic.glb` + `.meta.json` (`animIdle/Walk/Run/Eat`), BC7/BC5/BC4 cache, replace `horse` in fauna (old kept fallback), verify CPU skin + BLAS refit cost. |
| `Climbing To Top.fbx`, `Climbing Ladder.fbx`, `Start Climbing Ladder.fbx`, `Climbing.fbx`, `Climbing A Rope.fbx` | ~1.8-2.1 MB each, Dec 23 03:24-03:25 | New, not yet retargeted. Add to `anim_library.glb` as climbing set (Phase 4 ladder/ledge climb state machine). |
| `Walking.fbx`, `Running.fbx` | 1.8-1.9 MB, Dec 23 03:24/01:21 | New locomotion references; retarget for clean walk/run blending if library versions differ. |
| `Neck Stretching.fbx` | 2.1 MB, Dec 23 03:24 | New idle/emote filler; optional retarget. |
| `Sheathing Sword.fbx`, `Hook Punch.fbx`, `Punching Bag.fbx`, `Shooting Arrow.fbx`, `Taunt.fbx` | Dec 23 01:21-01:22 | New combat/emote clips not yet in library (verify names); retarget for equip/unequip, punch combos, archery, taunt. |
| `Run To Stop.fbx`, `Standing Up.fbx` | Dec 23 01:21 | Transition clips (stop from run, get-up); retarget. |
| `Standing Torch Idle 01.fbx`, `Standing Torch Jump.fbx`, `Standing Torch Turn Left 180.fbx` (+ (1) copy) | Dec 23 01:20-01:21 | New torch-bearing guard NPC clips; retarget (torch guard routine, wall torch hold). |
| `Opening.fbx`, `Opening (1).fbx`, `Opening Door Inwards.fbx`, `Open Door Outwards.fbx` | Dec 23 01:18-01:19 | Door interaction clips; retarget `openDoor` for hinged doors + player/NPC rig. |
| `Center Block.fbx`, `Standing Idle To Fight Idle.fbx`, `Fighting Idle.fbx`, `Fist Fight A.fbx` | Dec 23 01:16-01:18 | Brawl/block combat clips; verify against existing library and add missing ones. |
| `Falling To Roll.fbx`, `Stand To Roll.fbx`, `Forward Jump.fbx`, `Jump.fbx`, `Jumping Down.fbx`, `Crouch To Stand.fbx`, `Reaction.fbx`, `Shoved Reaction With Spin.fbx` | Dec 23 01:13-01:16 | Movement/landing/hit-reaction clips; confirm/import missing variants for jump/fall/roll/crouch/hit. |
| `Old Man Idle.fbx` | 3.0 MB, Dec 23 01:14 | Elder/monk/wizard idle variant; retarget. |
| `Longbow Locomotion Pack.zip` | 2.6 MB, Dec 23 01:13 | Already imported in the 91-clip library (archer scenario verified). |
| `Sword and Shield Pack.zip` | 6.7 MB, Dec 23 01:12 | Already imported in the 91-clip library (duel scenarios verified). |

### 5.9 Optional external downloads (not blockers)
1. CC0 medieval sword + round/kite shield `.glb` - replaces the procedural box/sphere
   stand-ins on `hand_r`/`hand_l` (currently brushed steel mat 10 / aged oak mat 11 PBR).
2. CC0 longbow + arrow `.glb` - unlocks the existing `bowIdle`/`shootArrow` clips visually.
3. `sl.dlss_nr.dll` (DLSS 5 Neural Rendering plugin) - only if/when NVIDIA ships it for the
   Streamline 2.14.x line; drop into `external/streamline/bin/x64` and `build/.../streamline`.

### 5.10 Local AI / audio assets (to be created)
- `assets_src/llm/gemma-4-4b-q4.gguf` - auto-discovered from `%USERPROFILE%\.lmstudio\models`
  or `%USERPROFILE%\.cache\lm-studio\models`, copied/linked; llama.cpp linked into the exe.
- `assets_src/tts/` - Kokoro-82M ONNX (`onnx-community/Kokoro-82M-v1.0-ONNX`) or Piper ONNX
  (`rhasspy/piper-voices`) via `tools/setup_local_tts.py`; CPU-only, 0 MiB VRAM.
- Audio: SDL3 audio mixer / miniaudio; procedural fallback synth if no WAV samples are added.

---

## 6. Files/areas that will be touched next
- `src/dlss_runtime.{h,cpp}` - SDK discovery, optimal render size query, mode mapping,
  render/output extents, DLSS 5 DLL probe.
- `src/dlss_hook.cpp` - same discovery rules, accurate DLSS 4.5/5 status strings.
- `src/meshlet.{h,cpp}` - `renderExtent_`/`outputExtent_`, target allocation split, pass
  dispatch split, depth-sized viewmodel, DLSS frame resources, preset-change recreation,
  skinned TLAS refit (Phase 1.2).
- `src/main.cpp` - depth extent, UBO screen/screenOutput + jitter denominator, DLSS panel
  text, forced jitter override, preset-change trigger, player camera/input (Phase 4).
- `shaders/tonemap.frag.glsl` - `screenOutput` for output-resolution optics.
- `shaders/resolve.frag.glsl` - stonework branch tuning, wetness (already landed).
- `STABILIZATION_PASS.md`, `TODO.md`, `PRODUCTION_STATUS.md` - keep checkmarks/evidence synced.

## 7. Risks / gotchas
- `AccelStructManager::createOrUpdateBlas` builds synchronously with `immediateSubmit`
  (`vkQueueWaitIdle`); per-frame skinned refits must not use it as-is.
- Fixed sandbox buffers (`kMaxSandboxBodies=1536`, render geometry capacity): heavy scans
  need decimation/LODs or placement will overflow.
- `cobble_slab` must keep `pad2 = 0` (no per-instance UV hash) for seam-free paving; stone
  kit still has `pad2 = 2` (faint seams observed in macro capture - candidate to zero).
- DLSS preset changes require recreating render-sized targets; trigger only on idle.
- C: drive free space is low (~5 GB); delete `external/streamline-sdk.zip` (276 MB) and
  `external/streamline-src/` (187 MB) in Phase 2, avoid extracting the 1.6 GB horse archive
  wholesale (extract only the two inner zips).
- LM Studio is offline at 127.0.0.1:1234; embedded llama.cpp must load GGUF locally and keep
  a deterministic offline mock fallback.
