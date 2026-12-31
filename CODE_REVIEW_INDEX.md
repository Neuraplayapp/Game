# Code review map

Bundle: `review_bundle_shaders_src.zip` (all of `shaders/`, all of `src/`, plus `CMakeLists.txt` and this file).
Older bundles `shadow_code_bundle.zip` and `graphics_code_bundle.zip` also exist in the repo root.

## 1. Main lit fragment shader (deferred lighting path)

The renderer is deferred. The lit fragment shader is `shaders/resolve.frag.glsl` (1637 lines);
`shaders/pbr.frag.glsl` is a small forward PBR path and is not the main scene shader.

| Topic | Location |
|---|---|
| Includes: NRD, lighting seams, local damage, point lights | `shaders/resolve.frag.glsl` lines 6-8, 149 |
| BRDF: GGX, Schlick-GGX, Fresnel | `resolve.frag.glsl` 214-230 |
| G-buffer decode helpers, normal map decode, roughness | `resolve.frag.glsl` 268-285 |
| Main lighting entry | `resolve.frag.glsl` 400 onward |
| POM height sampling | `resolve.frag.glsl` 287-309 |
| Terrain blend/splat sampling | `resolve.frag.glsl` 700-920 |
| POM heightfield self-shadow toward sun | `resolve.frag.glsl` 1199-1236 |
| Sun shadow trace (`resolveShadowBlocked`, jittered samples) | `resolve.frag.glsl` 164-196, 1241-1288 |
| Direct sun term | `resolve.frag.glsl` 1290-1300 |
| Ambient / IBL / GI single-source logic | `resolve.frag.glsl` 1302-1357 |
| Foliage card path (two-sided, transmission, sky fill) | `resolve.frag.glsl` 1359-1386 |
| Character contact AO | `resolve.frag.glsl` 1388-1394 |
| Water surface and refraction | `resolve.frag.glsl` 1400-1580 |
| POM depth adjustment for RT reprojection | `resolve.frag.glsl` 1616-1625 |
| Fog / haze application | `shaders/composite.comp.glsl` 341-345 |
| Exposure/tonemap | `shaders/tonemap.frag.glsl` (AgX 135-160, main 540) |
| Exposure histogram + adaptation | `shaders/exposure_histogram.comp.glsl`, `shaders/exposure_adapt.comp.glsl` |
| Shadow-related shared code | `shaders/hybrid_common.glsl`, `shaders/gi.comp.glsl`, `shaders/nrd_helpers.glsl` |

## 2. Parallax (POM), tangent basis, wall UVs

- Ray march + binary refinement, height-derived fallback, self-shadow: `shaders/resolve.frag.glsl` 564-700 and 1199-1236.
- Tangent basis is rebuilt in the fragment shader from the visibility-buffer triangle vertices
  (there is no per-vertex tangent attribute): `buildTangentBasis` at `resolve.frag.glsl` 231-275,
  called around line 560. `shaders/resolve.vert.glsl` is only the fullscreen triangle.
- POM parameters into the UBO: `src/main.cpp` 5552 (pomParams0..2, scale, layer count, invert, self-shadow).
- Per-material POM scale override: `src/scene.cpp` 224; meta fields and JSON sidecar in `src/asset_contract.cpp` 445-448, 784-786, 1043-1046.
- Wall piece UV generation (planar box UVs, UV scale): `src/asset_contract.cpp` 1352-1530.
- Wall placement/scaling and material setup live in `src/meshlet.cpp` (sandbox mesh build) and `src/main.cpp` (placement/scaling UI and spline pieces).

## 3. Foliage

There are no separate foliage shader files; foliage shares `resolve.frag.glsl` through a per-material flag.

- Foliage branch (transmission, wrap, sky fill, leaf AO): `shaders/resolve.frag.glsl` 1359-1386.
- Foliage/fabric material flag set on GPU material and sky-fill lift: `src/scene.cpp` 745, 797.
- `isFoliageOrFabric` meta + foliage classification: `src/asset_contract.cpp` 447, 552.
- Foliage translucency setting (`foliageTranslucency = 0.35`): `src/meshlet.h` 289, wired in `src/main.cpp` 953.
- Foliage placement brush, road clearing, regrowth: `src/foliage.h`, `src/foliage.cpp`.
- Foliage update/palette/instancing glue: `src/main.cpp` 1851-1870, 8361 onward.
- Two-sided handling: rasterization uses `VK_CULL_MODE_NONE` (`src/main.cpp` 5194, `src/meshlet.cpp` 8754, 8980, 9187); backface normal flip lives in `resolve.frag.glsl`.

## 4. Terrain shader and material blending/splat

- Terrain sampling (dual-scale stochastic, splat/paint dabs): `shaders/resolve.frag.glsl` 309-322, 700-920.
- Terrain paint dab GPU data layout: `shaders/resolve.frag.glsl` 44-60.
- Terrain params (triplanar scale, slope threshold, dabs): `src/main.cpp` 5581.
- SDF terrain/world generation, editing and chunk meshing: `src/sdf_world.h`, `src/sdf_world.cpp`.
- Sandbox chunk buffers, gravity-as-sandbox physics, terrain paint: `src/meshlet.cpp`.
- Terrain material preset/setup: `src/main.cpp` around 5581 and material profile code `src/material_profile.cpp`.

## 5. Road

- Spline road dabs (center + width + depth): `src/spline_tool.cpp` 126 (`roadDabs`), `src/spline_tool.h`.
- Road paint applied into terrain: `src/main.cpp` 12664-12675, `MeshletRenderer::sandboxApplySplineRoadDab` at `src/meshlet.cpp` 14404.
- Road is painted into the terrain mesh/dabs, not a separate slab; no separate road pipeline.
- Pipeline state for the geometry/visibility pass (depth test write, compare LESS, cull mode):
  `src/meshlet.cpp` 8733-8810, 8970-8995, 9180-9225; `src/main.cpp` 5194.
- Foliage/road clearing: `src/foliage.cpp` 186-213, 590-613.

## 6. Tonemap and lighting constants

- Tonemap shader: `shaders/tonemap.frag.glsl` (AgX 135-160, lens/rain/photo 461-540, main 540-718);
  `shaders/tonemap.vert.glsl`.
- Exposure adaptation: `shaders/exposure_histogram.comp.glsl`, `shaders/exposure_adapt.comp.glsl`.
- All tunables and defaults: `src/meshlet.h` 207-290.
  - autoExposure true, useAgx true, exposureKey 0.18, exposureBias 1.0 (`meshlet.h` 209-217)
  - sunIntensity 4.0, iblIntensity 1.0, giIntensity 1.0 (`meshlet.h` 266-273)
  - sunColor and weather presets: `src/main.cpp` 318-460
  - sun/IBL UBO packing: `src/main.cpp` 5462-5475, 5552-5581
  - exposure histogram range -10..6 (`meshlet.h` 220-221)
- Sky model: `shaders/hybrid_common.glsl`, `src/sky_pipeline.cpp`.

## 7. Player / NPC animation, traversal, breathing, blending

- Skeleton clip sampling, idle breathing sway, walk/run phase, pose blending: `src/rigged_model.cpp` 216-290, 448-525; `src/rigged_model.h` 35-100.
- NPC skeletal rig, clip weights, breathing sway: `src/npc.cpp` 204-280; `src/npc.h` 14-31.
- Player locomotion, jump, step, slide, ladders, clip playback rate: `src/traversal.cpp` and `src/traversal.h` (jump at header 137-146, stride rate at 192).
- First-person idle breathing and walk cycle: `src/main.cpp` 5649.
- Swimming/breath meter: `src/water_body.cpp` 82-150.
- Character physics/jump body: `src/sandbox_physics.cpp` 100+ (`updateCharacter`).
- Skinned pose/motion vectors: `src/meshlet.cpp` 6158.

## 8. Breakable world and inventory

- Destruction model, damage stamps, fragments: `src/destruction.cpp`, `src/destruction.h`.
- Voxel/SDF carving and block edits: `src/sdf_world.cpp` (init at 88, sampling/editing below).
- Physics chunks and bodies: `src/sandbox_physics.cpp` 201-450.
- Editor tools, break/pickaxe, hotbar, inventory drawer, save/load: `src/main.cpp` (UI around 7810-9200 and 18300+), `src/editor_command.cpp`, `src/game_ui.cpp`.
- Character inventory/equipment slots: `src/character_creation.cpp`, `src/asset_contract.h` 72-76.

## 9. Other graphics fidelity code

- Deferred resolve pipeline creation: `src/meshlet.cpp` 8654-8700.
- GI: `shaders/gi.comp.glsl`; NRD: `src/nrd_vk.cpp`, `shaders/nrd_helpers.glsl`.
- TAA: `shaders/taa.comp.glsl`; DLSS/motion vectors: `shaders/dlss_mvec.comp.glsl`, `src/dlss_runtime.cpp`.
- Volumetrics: `shaders/volumetric.comp.glsl`, `shaders/volumetric_temporal.comp.glsl`.
- Sky LUTs: `shaders/equirect_to_cube.frag.glsl`, `shaders/irradiance.frag.glsl`, `shaders/prefilter.frag.glsl`, `shaders/brdf_lut.frag.glsl`.
- Water, rain, dust, decals: `shaders/rain.*`, `shaders/dust.*`, `src/decal.cpp`, `src/water_body.cpp`.
- Bloom/composite: `shaders/bloom.comp.glsl`, `shaders/composite.comp.glsl`.
