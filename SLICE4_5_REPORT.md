# Slice 4.5 — 4K UHD, Lazy Scan Boot, Banquet FBX Bridge, Editor Reads (Partial)

Target build: `windows-x64-release`, **3840x2160 UHD**, **`maxTextureUploadSize = 4096`**
default, 0 Vulkan validation errors on `--scene sandbox` and `--scene sponza`.

Scope delivered in this pass is the **runtime/pipeline half** of Slice 4.5:
4K capture path, lazy load-on-place boot, all-5-archive data pipeline (incl. Blender
5.3 FBX bridge + 3 converted banquet props), 4K ImGui DPI scaling and the quick polish
items. The full in-engine editor workspace (toolbar, outliner, inspector tabs, gizmo,
undo/redo, Play/Stop, viewport picking, asset-browser drawer, Zip/FBX browser modal,
native file dialog + drag-drop, sub-mesh splitting, unlit/normal toggles) is **not yet
implemented** — see section 4 for the exact gap list.

## 1. 4K UHD rendering and capture

- `--width 3840 --height 2160` works directly on this machine: the swapchain is created
  at 3840x2160 and headless `--screenshot` writes full 3840x2160 PNGs, so no separate
  offscreen path was required (works regardless of monitor resolution on this setup;
  an explicit offscreen target is still needed for machines whose surface caps clamp
  the swapchain below 4K).
- `maxTextureUploadSize` default and both cfgs are **4096**; `2048` stays available via
  `--max-tex-size 2048`.
- ImGui 4K legibility: default font is rasterised at `13 px * uiScale` with
  `ScaleAllSizes(uiScale)`, `uiScale = clamp(height/1080, 1, 2)` -> **2.00x at 2160p**;
  panel/button/palette sizes scale with it (verified in
  `build/slice4_5_editor_overview_4k.png`, `build/slice4_5_settings_panel_4k.png`).

### GPU timings at 3840x2160 vs 1920x1080 (Release)

| Scene | 4K total | 4K resolve | 4K vis | 4K taa | 4K composite | 1080p total (prev pass) | 1080p resolve |
|---|---|---|---|---|---|---|---|
| Sandbox courtyard | 6.323 ms | 4.893 | 0.212 | 0.467 | 0.218 | 2.592 ms | 1.901 |
| Sandbox interior (banquet, 13 assets) | 6.810 ms | 4.964 | 0.507 | 0.490 | 0.321 | 1.537 ms | 1.139 |
| Sandbox cave | 5.299 ms | 3.590 | 0.144 | 0.439 | 0.422 | 1.671 ms | 1.052 |
| Sandbox editor UI open | 5.369 ms | 4.292 | 0.180 | — | — | 1.777 ms | 1.121 |
| Sponza | **4.504 ms** | **2.744** | 0.294 | **0.379** | 0.441 | 1.201 ms | 0.667 |

4K is ~2.4–4.0x the 1080p cost (pixel count is 4x; visibility is sub-linear). Resolve
includes the POM binary refinement and weather; no separate POM/triplanar A/B timers
were instrumented (open item). Sponza 4K `taa` = 0.379 ms (0.077 ms at 1080p), 0
validation errors.

## 2. Lazy load-on-place boot (default `--scene sandbox`, 0 placed scans)

- `imported_scans/<id>/` folders are no longer decoded at startup. Boot reads only
  `.meta.json` presence and logs `[scan] lazy (not loaded): <id>` for all 7 scan assets
  (4 archives + 3 converted banquet GLBs). Full decode + meshopt simplify + 4K upload
  happens only when `--preload-scans on` is passed or when a loaded scene manifest is
  present (`--scene-file ...`, which auto-enables scan loading for placed scenes).
- `RenderSettings.preloadImportedScans` (default false, cfg key `preloadImportedScans`,
  CLI `--preload-scans on|off`, F5 reload).

| Metric | Before (eager scans) | After (lazy, default) | With `--preload-scans on` |
|---|---|---|---|
| Boot+4 frames process time | 11.0 s | **5.0 s** (-6.0 s) | 12.2 s |
| Terrain textures @4096 | 2389.33 MiB | 2389.33 MiB | 2389.33 MiB |
| Poly Haven props (19 maps) @4096 | 1621.33 MiB | 1621.33 MiB | 1621.33 MiB |
| glTF scans (18 maps) @4096 | 896.01 MiB | **0 MiB** | 896.01 MiB |
| Banquet GLBs (9 maps) @4096 | — | **0 MiB** | 768.00 MiB (3 x 256) |
| **Total texture VRAM @4096** | 4906.67 MiB | **4010.66 MiB (~3.92 GiB)** | 5674.67 MiB |
| Meshes / BLAS | 132 / 92 | 128 / 88 | 135 / 95 |

- Render-target VRAM at 4K is not separately instrumented yet (the requested
  `Render Targets / Terrain / Props / Scans / Banquet` gauge is part of the pending
  editor UI). The terrain + prop + scan + banquet texture numbers above are exact from
  the `[tex] summary` / `[model] loaded` logs.
- `maxImportedTriangles = 140000` (per-material meshopt_simplify) stays wired through
  RenderSettings/cfg/`--max-scan-tris`; overrides per asset are not yet exposed.

## 3. All 5 user archives + Poly Haven pipeline status

| Archive / asset | Runtime name | Format | Raw -> loaded tris | Textures | Normal / unlit | Status this pass |
|---|---|---|---|---|---|---|
| half_timbered_pack_1_gltf.zip | scan_half_timbered_pack_1 | glTF, 18 meshes | 1,813,892 -> 139,999 | 3 x 2K (BaseColor, ORM, Normal.png) | author Normal.png (polarity unknown), PBR | lazy-registered; decode+decimate works; sub-mesh split / normalFlipG toggle **pending** |
| eastnor_castle_gltf.zip | scan_eastnor_castle | glTF, unlit, 2 materials | 437,066 -> 139,998 | 2 x 8K baseColor -> 4K | KHR_materials_unlit, no normal | lazy-registered; decode+decimate works; Fit Size / forceLitFallback UI **pending** |
| mar_saba_monastery_gltf.zip | scan_mar_saba_monastery | glTF, unlit, 2 materials | 854,898 -> 160,658 | 2 x 8K baseColor -> 4K | unlit, no normal | lazy-registered; decode+decimate works; UI **pending** |
| st_giles_cripplegate_gltf.zip | scan_st_giles_cripplegate | glTF, unlit, 11 materials | 2,822,713 -> 599,792 (meshopt error bound) | 11 mixed 2K/4K/8K | unlit, no normal | lazy-registered; decode+decimate works (~3.2 s when preloaded); aggressive-simplify UI **pending** |
| medieval_banquet_high.zip | banquet_* (3 converted) | **FBX** (70 folders, 147 FBX incl. LOD0..LOD3 variants, 695 JPG maps) | converted props: 5,050 / 5,006 / 7,036 tris | 3 x 4K per prop (BaseColor/Normal/Gloss/AO rebuilt) | original JPG normal, rebuilt PBR | `tools/fbx_to_glb.py` (Blender 5.3 headless) written + 3 props converted to GLB (11-12 MB each), registered + placed inside keep when loaded; Zip/FBX browser UI **pending** |
| Poly Haven 4000-4005 (6 props) | unchanged | glTF | 10,820–103,330 tris | 4K sets | OpenGL +Y, G flipped | intact, 6 shared BLAS, 19 instances, grounded at kCourt 0.12 |

- Implementation notes for the pending editor pieces that already have data support:
  `.meta.json` sidecars and `ASSETS_MANIFEST.json` entries exist for every scan/GLB
  (`importedScans[]`, `banquetConversion`); `.gitignore` still excludes
  `assets_src/imported_scans/**`, `assets_src/megascans/**`, `assets_src/megascans_inbox/*`
  (only `*.meta.json` re-included). Raw extracted files are not tracked.

## 4. Quick polish items landed

- **Raised cobble pad:** courtyard slabs y 0.01 -> 0.05 (top 0.11 m, 5 cm proud of the SDF)
  and prop ground height raised to 0.12; mud no longer pokes through slab gaps.
- **`aged_oak` UV repeat:** `medievalUvScale(5)` 1/3.0 m -> **1/1.8 m** (crisper plank
  grain on wood floor/stairs/beam).
- **Per-instance UV origin hash:** kit materials (stone/wood/slate/cobble, `pad2` bit 1)
  get a deterministic per-instance UV offset in `resolve.frag.glsl`, removing mirrored
  stone patterns where 90-degree walls meet.
- Rain depth test against `viewZ`, wetness upward mask, POM grazing fade + binary
  refinement, cloud hash fix and wetness masking from the previous pass remain active.
- Not done: cobble walkway toward the cave mouth; POM/triplanar A/B timing split.

## 5. Captures (3840x2160, Release, `maxTextureUploadSize = 4096`, 0 errors)

| File | Flags (besides `--scene sandbox --width 3840 --height 2160 --weather rain`) |
|---|---|
| `build/slice4_5_courtyard_4k.png` | `--frames 20 --eye 0,4.5,34 --look 11.2,2.6,6.2` (lazy boot, no scans, raised pad) |
| `build/slice4_5_editor_overview_4k.png` | `--frames 20 --imgui on --imgui-open on --eye 5,4,13 --look -3,3,0` (2x UI scale) |
| `build/slice4_5_settings_panel_4k.png` | `--frames 20 --imgui on --menu-open on --eye 5,4,13 --look -3,3,0` |
| `build/slice4_5_banquet_interior_4k.png` | `--frames 40 --preload-scans on --lens-drops on --eye -3.4,1.65,-0.55 --look -5.4,0.55,-2.3` (13 assets: 6 props + 4 scans + 3 banquet GLBs) |
| `build/slice4_5_cave_4k.png` | `--frames 30 --lens-drops on --eye 18,6.2,14 --look 18,5.5,30` |
| `build/slice4_5_sponza_4k.png` | `--scene sponza --width 3840 --height 2160 --frames 30 --weather rain --lens-drops on` |

Not captured (features pending): `slice4_5_scans_showcase_4k.png`,
`slice4_5_half_timbered_normal_ab_4k.png` (no placement/transform tools, no sub-mesh
split, no normalFlipG toggle yet).

## 6. Not implemented yet (Slice 4.5 editor half — next pass)

1. Project/toolbar shell: New/Open/Save As/Revert, templates in `projects/templates/`
   (`empty_flat`, `keep_courtyard`, `banquet_hall`, `village_ruins`), `projects/<name>/`
   layout (note: an empty manifest now loads as an empty world instead of falling back
   to the starter layout, which is the prerequisite for templates).
2. Edit vs. Simulate/Play with snapshot + Stop restore, Undo/Redo command stack,
   tool modes + grid/angle snap.
3. Left outliner (groups, search, visibility, lock, body-state badges, focus/duplicate/
   snap/delete), 4K viewport click-picking via visibility readback.
4. Right inspector tabs: per-instance transform/material/physics, `Fit Target Size (m)`,
   `normalFlipG`, `forceLitFallback`, per-asset `maxImportedTriangles` / meshopt error
   sliders, full engine settings tabs, VRAM gauge, profiler table, Slice 5 placeholders.
5. Bottom asset browser drawer (badges, filters, badges for `UNLIT`/`NO NORMAL`/
   `8K->4K`/`HIGH POLY`/`LAZY`), Zip/FBX browser modal driving `tools/fbx_to_glb.py`,
   `IFileOpenDialog` + drag-and-drop, `Unload Unused`, `Split Sub-Meshes`,
   `Preload`, ghost placement + random scatter, transform gizmo.
6. `resolve` POM/triplanar/weather A/B breakdown at 4K; cobble walkway to cave mouth;
   landing scene `projects/medieval_showcase/main.scene.json` with all 5 archives placed.

Slice 5 (2B-1/2B-2 RT GI, NRD, SHaRC) remains pending and disabled as before.
