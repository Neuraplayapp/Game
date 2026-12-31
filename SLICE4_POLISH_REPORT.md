# Slice 4 — Polish, Fixes, Scan Ingestion & Closeout Report

Release build (`windows-x64-release`), 1920x1080, deterministic `--frames`, mouse delta 0.
All runs below: **0 Vulkan validation errors** on `--scene sandbox` and `--scene sponza`.

## 1. Asset inventory

### 1a. Downloaded CC0 4K props (Poly Haven, unchanged from previous pass)

| AssetID | Model | Tris | Collider | Body | Shared BLAS | Instances |
|---|---|---|---|---|---|---|
| 4005 | wine_barrel_01 | 10,820 | box | dynamic | 1 | 3 |
| 4004 | treasure_chest | 103,330 | box | dynamic | 1 | 3 |
| 4000 | Lantern_01 | 33,902 | box | anchored | 1 | 2 |
| 4001 | boulder_01 | 66,122 | convex | anchored | 1 | 4 |
| 4002 | fern_02 | 6,232 | box, foliage | anchored | 1 | 5 |
| 4003 | folding_wooden_stool | 6,324 | box | dynamic | 1 | 2 |

19 placed copies share 6 BLASes.

### 1b. User-supplied archives (Downloads -> gitignored `assets_src/imported_scans/<id>/`)

`.gitignore` now excludes `assets_src/megascans_inbox/*`, `assets_src/megascans/**`,
`assets_src/imported_scans/**` (re-including only `*.meta.json`). Raw files are never committed.
`vulkansdk-windows-X64-1.4.370.0.exe` was ignored.

| Archive | Runtime name | Format | Source tris | Loaded tris (budget 140k, meshopt_simplify) | Textures (on disk) | Uploaded @4096 / @2048 | Normal map | Collider | Shared BLAS | Placed instances |
|---|---|---|---|---|---|---|---|---|---|---|
| half_timbered_pack_1_gltf.zip (89.8 MB) | scan_half_timbered_pack_1 | glTF (FAB conversion, 18 meshes) | 1,813,892 | 139,999 | 3 x 2048 (BaseColor, ORM, Normal.png) | 64.0 / 64.0 MiB | author Normal.png, convention unknown | mesh (static) | 1 | 0 (registered, palette only) |
| eastnor_castle_gltf.zip (77.5 MB) | scan_eastnor_castle | glTF (Sketchfab, KHR_materials_unlit) | 437,066 | 139,998 | 2 x 8192 baseColor only | 170.67 / 42.67 MiB | none | mesh (static) | 1 | 0 (registered, palette only) |
| mar_saba_monastery_gltf.zip (59.7 MB) | scan_mar_saba_monastery | glTF (Sketchfab, unlit) | 854,898 | 160,658 | 2 x 8192 baseColor only | 170.67 / 42.67 MiB | none | mesh (static) | 1 | 0 (registered, palette only) |
| st_giles_cripplegate_gltf.zip (156 MB) | scan_st_giles_cripplegate | glTF (Sketchfab, unlit) | 2,822,713 | 599,792 (meshopt hit error bound on 11 material groups) | 11 mixed 2K/4K/8K baseColor | 490.67 / 234.67 MiB | none | mesh (static) | 1 | 0 (registered, palette only) |
| medieval_banquet_high.zip (938 MB) | — (skipped, inspection only) | **FBX only** | not parsed | — | 695 JPG (679 at 4K, 8 at 3K, 8 at 2K) | — | — | — | — | — |

- **medieval_banquet_high.zip inspection summary:** 842 files, 1035.2 MB uncompressed,
  77 hash-named folders, 147 FBX meshes + 695 JPG maps (Albedo/BaseColor, AO, Bump,
  Cavity, Displacement, Gloss, Normal, Opacity), **no glTF/GLB, no LODs**. The runtime
  loader is glTF-only, so the archive was not imported. Decoded RGBA8 VRAM if all 679
  4K maps were uploaded: ~42.4 GiB (no mips) / ~56 GiB (with mips) -> far above GPU
  budget even if converted. Converting a small selection of FBX through Blender 5.3
  (installed on the machine) is the recommended follow-up.
- Scan `.meta.json` sidecars written beside each glTF (`colliderType: mesh`, static,
  friction 0.85, restitution 0.02, supportTag terrain); `assets_src/ASSETS_MANIFEST.json`
  gained `importedScans[]` (source archive, format, triangles, primitives, materials,
  per-file texture dims/sizes, normal convention note) and `importedScansSkipped[]`.
- Runtime ingestion: `loadGltfPropMesh()` now accepts `maxTriangles` (RenderSettings
  `maxImportedTriangles`, default 140000, CLI `--max-scan-tris N`, cfg key, F5 reload);
  per-material meshopt_simplify keeps per-triangle material indices valid and logs
  `[model] decimated ...`. Scans are registered once in `AssetRegistry` (assetIds
  4006–4009, runtime names `scan_<id>`), shown in ImGui Content tab and palette scroll
  list, and placed on demand via `sandboxPlaceSelected` which now registers a static
  Jolt MeshShape on demand. They are **not auto-placed** in the starter layout: the
  architectural scans are 30–120 m wide/unit-inconsistent (e.g. eastnor bounds
  ±1681 x ±418 x ±1409) and half_timbered chunk is 1 m scale; auto-placing them would
  dwarf or bury the keep. Sandbox totals: 132 meshes -> **92 BLAS**, 134 TLAS instances
  (scans contribute 4 unused BLASes, 0 TLAS instances).

## 2. Root causes found and fixed

**(a) Cloud grid rectangles / seams and sun disc**
- Root cause: `weatherHash21` used `fract(p * vec2(123.34, 456.21))` and squared the
  result; at cloud-plane coordinates (thousands of metres * 0.02..0.2 wind drift) the
  float32 product lost precision, so the hash became locally constant -> flat rectangular
  and diagonal shards with hard lattice edges (reproduced in the pre-fix overcast capture).
  A second seam came from `evalPhysicalSky` projecting clouds with
  `cloudHeight / max(dir.y, 0.06)`: the `max()` kink at `dir.y = 0.06` (elevation ~3.4 deg)
  produced a hard horizontal band around the sun disc region.
- Fix (`shaders/weather_common.glsl`, `shaders/lighting_seams.glsl`): periodic integer-mix
  lattice hash wrapped to 512 cells (no precision loss, exact periodic tiling), quintic
  interpolation in value noise, Worley using the same wrapped hash; smooth cloud-plane
  projection `cloudHeight / max(dir.y, 0.02)` with `smoothstep(0.004, 0.085, dir.y)`
  horizon fade; sky gradient with blue-grey zenith depth and warm low-horizon scattering;
  sun rendered as circular smooth glow terms + `smoothstep(0.99975, 0.99990, dot)` disc.
  Verified in `build/slice4_final_sky.png` (smooth clouds, no rectangles/seams) and
  `build/slice4_final_courtyard.png`.

**(b) POM wall slicing / corrugated comb stripes**
- Root cause: no grazing-angle taper (lateral offset grew as 1/z with clamp 0.12),
  linear-only hit refinement between layers, unbounded self-shadow penetration
  (`pen * 8` with no bias) and an aggressive global `pomScale = 0.06`.
- Fix (`shaders/resolve.frag.glsl`, `assets/lighting.cfg`, `meshlet.h`):
  `pomGrazing = smoothstep(0.10, 0.40, ndotv)` scales parallax offset and self-shadow to
  zero at oblique views (height is still sampled un-displaced for puddle waterlines);
  lateral denominator clamp raised to 0.22; 5-step binary refinement after the linear
  crossing; self-shadow ray bias +0.02 / `(pen - 0.01) * 5.0`, sun-direction denominator
  clamp 0.30, shadow strength scaled by grazing; defaults `pomScale 0.06 -> 0.028`,
  `pomShadowStrength 0.80 -> 0.55`. Derivatives were already computed once and passed to
  `textureGrad()` in every POM sample (verified, no implicit `texture()` in loops).
- A/B captures: `build/slice4_pom_off.png`, `build/slice4_pom_fixed.png`,
  `build/slice4_pom_noshadow.png` (45-degree masonry corner + narrow gap).

**(c) `aged_oak` wood flatness**
- Audit: `wood_floor`, `timber_beam`, `wood_stairs` already use material 5 which binds
  `aged_oak` albedo/normal/roughness/AO (`old_wood_floor`, 4K CC0) – the earlier "flat"
  look was the keep interior being lit only by the hemisphere ambient floor plus the
  noisy stone captures. `build/slice4_final_interior.png` now clearly shows plank grain
  and normal relief on the stairs and mezzanine. UV repeat remains 3.0 m per tile
  (`medievalUvScale(5)`); tightening to ~1.8 m is left as a cosmetic tweak.

**(d) Wall bevel stripes / corner mirroring**
- Partially addressed: POM grazing fade removes the stretched POM strips on 45-degree
  bevel faces (verified in `slice4_pom_fixed.png` – wall corners are clean).
- Not implemented: per-instance UV origin hashing for mirrored inner corners; bevel UV
  projection (`planarBoxUv` dominant-axis) is unchanged.

**(e) Gap mud/stone overlap & horizontal repeat seam**
- Not changed in this pass: courtyard slabs remain at y = 0.01 over the SDF pad and no
  cobble walkway was added between courtyard and cave. (Terrain triplanar macro noise
  from the previous pass remains the only repeat breaker.) Tracked as open.

**(f) `sum downsample` 759.9 ms at `--max-tex-size 4096`**
- Explanation: at 4096 `downsampled = 0`; the timer labelled "downsample" covers
  `t1 -> t2` in `decodeTextureFile`, i.e. the copy + normal green-channel flip pass.
  Logs confirm 613 ms summed CPU across 8 workers (~77 ms wall) and no redundant box
  resize ran. Kept as-is (correct behaviour), reported here as a timer-naming quirk.

**Additional fixes/behaviour changes in this pass**
- Default `sandboxBodyCount = 0` (`meshlet.h`, `assets/lighting.cfg`, `assets/optics.cfg`):
  the untextured Slice 3 primitive pile no longer spawns in the default sandbox; assets
  stay registered and `--sandbox-body-count N` / `sandbox_carved.scene.json` still work.
- Wetness mask: `upwardness = smoothstep(0.05, 0.35, geoN.y)` and
  `wetSurface = wetness * openSky * upwardness` (previously a 0.30 floor) so cave ceilings
  and overhang undersides stay matte and dry.
- `maxTextureUploadSize` default/CFG is now **4096** (2048 available via
  `--max-tex-size 2048`).
- ImGui palette list is scrollable and exposes all 21 palette assets (11 kit pieces,
  6 Poly Haven props, 4 scans); Content tab lists every registered asset + collider.
- Rain streak depth test against scene `viewZ` (from the previous pass) confirmed: zero
  streaks indoors / inside the cave.

## 3. Cave roof, camExposed, lens drop transitions

- Ridge dome `capH = 9.15 + 0.30*sin` over tunnel ceiling 7.6 m -> **1.25–1.85 m solid
  rock roof** along x 15.5..20.5, z -20..20; portals open with a sharp 0.5 m drop.
- Keep interior (`--lens-drops on`, frames 0/30/60): camExposed 0.00 / 0.00 / 0.00,
  wetness 0 / 0 / 0, window `[t,t]` closed, drainY 0.01 -> 0.23 -> 0.46.
- Cave mouth interior (18, 6.2, 14): identical (camExposed 0.00 at frame 0, wetness 0,
  gate closed, drain 0.01 -> 0.23 -> 0.46).
- Outside courtyard: camExposed 1.00, wetness 0.175 -> 0.350, window [0, 0.48] -> [0, 0.98].
- Keep body check frame 10: `anchored=58 dynamic=8 anchoredMoved=0 maxDynamicStep=0.0004 m`
  (collapse count 0 before scripted demo).

## 4. VRAM, load times, round-trip, timings

### Texture VRAM (uncompressed RGBA8, mip chain included)

| | @4096 (active) | @2048 (fallback) |
|---|---|---|
| Terrain 28 maps | 2389.33 MiB | 597.33 MiB |
| 6 Poly Haven props (19 maps) | 1621.33 MiB (341.33 + 5 x 256.0) | 405.33 MiB (85.33 + 5 x 64.0) |
| 4 ingested scans (18 maps) | 896.01 MiB (170.67 + 64.0 + 170.67 + 490.67) | 384.01 MiB (42.67 + 64.0 + 42.67 + 234.67) |
| **Total texture VRAM** | **4906.67 MiB (~4.79 GiB)** | **1386.67 MiB** |

4096 stayed active (no cap-back needed on the 16 GB RTX 5080; 4.79 GiB < 30% of VRAM).
Load times: terrain 1.24–1.33 s @4096 vs 0.92 s @2048; props 1.25 s vs 1.45 s; scans
6.34 s vs 6.0 s (dominated by `st_giles` 11-texture decode/upload and meshopt simplify of
2.8M tris). Total process for a 4–30 frame capture ~10–11 s at both sizes.

### SceneManifest round-trip

- `build/slice4_roundtrip.scene.json` (saved F6@118 during scripted carve+collapse):
  ops=3, instances=66 (40 anchored + 26 dynamic incl. 18 rubble), **customAssets=10**
  (6 props + 4 scans), materialOverrides=1, playerPose present, hash
  `6e8c4bcd4b9e02c4`.
- Reload with `--scene-file build/slice4_roundtrip.scene.json --jolt on` 60 frames:
  loaded cleanly, hash after = `ab3f8514f4ea00ba`, frame-10 `anchored=40 dynamic=26
  anchoredMoved=0 maxDynamicStep=0.0584 m`, **max resting-body (anchored/sleeping, 47
  instances) position drift = 0.00000 m**; anchored drift 0.00000 m; still-awake rubble
  continues to settle (max 5.621 m, physically expected).
- Backward compatibility: `build/sandbox_carved.scene.json` (ops=2, instances=128, hash
  `550f28bcb3fced7e`) loads cleanly: 196 instances / 128 dynamic bodies, 0 errors.

### Release timings @ 1920x1080

| Scene | GPU total | resolve | visibility | composite | exposure | taa | rain_render | tonemap | CPU total |
|---|---|---|---|---|---|---|---|---|---|
| Sandbox courtyard (30 f) | 2.592 ms | 1.901 | 0.192 | 0.232 | 0.022 | 0.093 | 0.039 | (rest <0.2) | 0.273 ms (TLAS 0.212, Jolt 0.061) |
| Sandbox interior (70 f) | 1.537 ms | 1.139 | 0.072 | 0.082 | 0.027 | 0.092 | 0.035 | — | 0.492 ms |
| Sandbox collapse (120 f) | 1.821 ms | 1.139 | 0.163 | 0.202 | 0.021 | 0.073 | 0.047 | — | 0.778 ms (DC mesh 0.241, Jolt 0.194, MeshShape 0.085, BLAS 0.045, TLAS 0.213) |
| Sandbox @2048 (4 f) | 1.684 ms | 1.062 | 0.115 | 0.242 | 0.022 | 0.095 | 0.041 | — | 0.561 ms |
| Sponza (60 f) | 1.201 ms | 0.667 | 0.089 | 0.195 | 0.023 | **0.077** | 0.034 | — | — |

- Resolve rose from ~1.08 ms (previous pass) to ~1.9 ms at 4096 textures + the new POM
  binary refinement (5 extra height samples per POM pixel); still ~2.6 ms total frame.
- Sponza `taa` in Release at 1920x1080 is **0.077 ms** (vs. the earlier 0.529 ms Debug
  cold-clock outlier) – confirms the earlier root-cause note; no shader bug.
- CI gate from the collapse run: 14 chunks / 4 dirty frames, max 4 dirty BLAS builds per
  frame, deferredDestroyed=14, activateAABoxCalls=82, rainDepthDirtyHooks=5, csgOps=3.

## 5. Captures (all 1920x1080 Release, 0 validation errors)

- `build/slice4_final_courtyard.png` — default flags (POM on, 4K target, no primitive pile).
- `build/slice4_final_interior.png` — keep interior: aged_oak stairs/floor, clean corner,
  no indoor rain, camExposed 0. (Window sky is still bright white because interior
  auto-exposure reaches ~15; ambient-floor/exposure balance is a follow-up.)
- `build/slice4_final_sky.png` — overcast clouds without grid seams.
- `build/slice4_pom_off.png`, `build/slice4_pom_fixed.png`, `build/slice4_pom_noshadow.png`.
- `build/slice4_final_cave.png` — inside cave mouth looking out, dry, camExposed 0.
- `build/slice4_final_collapse.png` — scripted collapse/rubble.
- `build/slice4_final_imgui.png` — ImGui panel (now scrollable palette incl. scans).
- `build/slice4_release_sponza_1080p.png` — Sponza regression at full 1080p.
- `build/slice4_roundtrip.scene.json` (+ `build/roundtrip_after2.scene.json`).

## 6. Still open / not done in this pass

1. `medieval_banquet_high.zip` FBX -> glTF conversion (Blender 5.3 is installed; needs a
   curated prop subset, not all 147 meshes / 695 4K maps).
2. Per-instance UV origin hashing for inner-corner stone mirroring and bevel-UV cleanup.
3. Courtyard slab raise (~0.02–0.05 m) to stop terrain poking through slab gaps; cobble
   walkway from courtyard to cave mouth to remove the straight corridor seam.
4. `aged_oak` UV density (3.0 m -> ~1.8 m per tile).
5. Hemisphere ambient floor / auto-exposure balance so sky through keep windows is not
   clipped white while overhang undersides stay readable.
6. Slice 5 (`2B-1`/`2B-2` hit-material GI + NRD runtime dispatch + SHaRC) remains pending;
   gi/reblur/sigma/sharc timings are 0.000 ms and ImGui labels them pending.
7. New MegaScans downloads: not attempted this pass (no standalone free scan endpoints
   were probed; Unreal-only `.uasset`/Megaplants packages are explicitly out of scope).
