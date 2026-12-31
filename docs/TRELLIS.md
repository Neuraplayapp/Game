# TRELLIS.2 — image-to-3D PBR asset generation (Windows port)

[Microsoft TRELLIS.2](https://github.com/microsoft/TRELLIS.2) ("Native and Compact
Structured Latents for 3D Generation", 4B params) turns a single reference image
into a **PBR** mesh (base colour, roughness, metallic, alpha) using a field-free
O-Voxel sparse latent at 512^3 / 1024^3 / 1536^3. It replaces TRELLIS 1 in this
repo everywhere: source lives in `external/TRELLIS2`, the Python environment in
`D:/tools/trellis2`, and `tools/trellis_generate.py` / `tools/trellis_batch.py`
drive it.

Status: working end-to-end on this machine (RTX 5080 16 GB, Windows 11,
torch 2.9.1+cu128, sm_120). See "Verified results" and "16 GB tuning".

## Why a port (upstream says Linux only, 24 GB)

Upstream is tested on Linux with 24 GB+ GPUs. This box is Windows 11 with a
16 GB RTX 5080, so the TRELLIS 2 stack was rebuilt natively:

- **Python / torch**: 3.12.11 venv (uv), `torch 2.9.1+cu128` (Blackwell sm_120).
- **Attention**: prebuilt `flash-attn 2.8.3` wheel for cu128/torch 2.9/cp312
  (`bdashore3/flash-attention` releases).
- **Triton**: `triton-windows 3.5.1.post24` (FlexGEMM's default sparse conv
  backend is Triton; the CUDA hashmap/serialize kernels are built with nvcc).
- **Native CUDA extensions built from source** with MSVC 2022 Build Tools and
  the CUDA 12.8.93 nvcc unpacked at `D:/tools/trellis/cuda12.8`
  (`TORCH_CUDA_ARCH_LIST=12.0`, `NVCC_PREPEND_FLAGS=-allow-unsupported-compiler`):
  `nvdiffrast 0.4.0`, `FlexGEMM`, `CuMesh`, `o-voxel` (in-tree).
  `tools/trellis2_build_ext.bat` does this in one shot:
  `cmd /c tools\trellis2_build_ext.bat all`.
- **Windows compile fixes** (stored in `tools/patches/`):
  - `trellis2_pr100_windows_build.diff` — upstream PR #100: MSVC flags for
    o-voxel (`/std:c++17 /EHsc /permissive- /Zc:__cplusplus`) and C++ narrowing
    fixes in `flexible_dual_grid.cpp`, `filter_neighbor.cpp`, `filter_parent.cpp`,
    `svo.cpp`.
  - `trellis2_flexgemm_msvc_template_data_ptr.patch` — `.template data_ptr<T>()`
    in `sparse_neighbor_map.cu` (MSVC/nvcc rejects the bare dependent template).
  - `flexgemm_grid_sample_single_config.py` — copied over FlexGEMM's Triton
    grid-sample `config.py` after the install; its autotuner intermittently
    raised `cudaErrorInvalidConfiguration` while baking textures on sm_120 and
    the pinned `BM=8, BK=8, 2 warps` config is what it selected anyway.
- **Gated conditioner models**: upstream `pipeline.json` points at
  `facebook/dinov3-vitl16-pretrain-lvd1689m` and `briaai/RMBG-2.0`, both gated
  behind a HF login. The same weights are public under
  `camenduru/dinov3-vitl16-pretrain-lvd1689m` and `camenduru/RMBG-2.0`;
  `tools/trellis_generate.py` writes `pipeline_project.json` next to the cached
  `TRELLIS.2-4B` weights with those names substituted (override with
  `TRELLIS2_DINOV3` / `TRELLIS2_RMBG`).
- **`transformers` pinned to 4.57.1**: transformers 5.x breaks the BiRefNet
  remote code (`all_tied_weights_keys`).

## Where things live

| Path | Purpose |
| --- | --- |
| `external/TRELLIS2/` | Upstream clone (MIT) + PR #100 Windows patch applied |
| `D:/tools/trellis2/venv/` | Python 3.12 venv (torch 2.9.1+cu128, flash-attn, triton-windows) |
| `D:/tools/trellis2/src/` | FlexGEMM, CuMesh, nvdiffrast source trees (built) |
| `D:/tools/trellis/cuda12.8/` | nvcc + cudart + headers (shared with the old TRELLIS 1 env) |
| `D:/tools/trellis2/hf/` | HF cache: `microsoft/TRELLIS.2-4B` (~16 GB), DINOv3 + RMBG-2.0 mirrors, SD3.5 medium (refs stage, 16 GB) |
| `D:/tools/trellis2/requirements-lock.txt` | Frozen dependency list |
| `tools/trellis_generate.py` | Generator + asset registration CLI (single image -> PBR GLB) |
| `tools/trellis_batch.py` | SD3.5 reference sheet -> TRELLIS.2 batch for `tools/trellis_jobs*.json` |
| `tools/trellis2_build_ext.bat` | Builds nvdiffrast / FlexGEMM / CuMesh / o-voxel with MSVC + nvcc 12.8 |
| `tools/trellis2_setup.ps1` | Rebuilds the whole environment from scratch |
| `tools/patches/` | The two Windows source patches |
| `tools/tests/verify_trellis_asset.json` | Scripted engine test that loads a generated asset |

## Usage

Single asset (defaults are the max-quality settings):

```powershell
D:/tools/trellis2/venv/Scripts/python.exe tools/trellis_generate.py `
    --image external/TRELLIS2/assets/example_image/<ref>.webp `
    --name my_prop --height 0.85 --seed 1 `
    --prompt "medieval banded storage chest"
```

Key flags:

- `--pipeline-type 1536_cascade` (default), `1024_cascade`, `1024`, `512`.
  A 1536 OOM automatically retries at `1024_cascade`.
- `--steps 12` (flow steps; `--shape-steps` / `--tex-steps` override per stage).
- `--texture-size 4096` (baked PBR map edge), `--decimation-target 1000000`
  (target vertex count), `--remesh` (Dual Contouring remesh, default on; gives
  cleaner UVs / closed surfaces).
- `--cfg-ss / --cfg-shape / --cfg-tex` override CFG strengths (upstream defaults
  7.5 / 7.5 / 1.0).
- `--height` metres, `--raw-axes` (skip orientation/grounding), `--flip-vertical`,
  `--no-register`, `--no-low-vram`.

What the tool does after sampling:

1. `pipeline.run(image, seed, pipeline_type=...)` in low-VRAM mode (each
   sub-model is moved to the GPU only for its own stage).
2. `o_voxel.postprocess.to_glb(...)`: Dual Contouring remesh, CuMesh UV unwrap,
   decimation, 4096 px texture bake of base colour + metallic/roughness
   (glTF packed `G=roughness, B=metallic`, `R=0`).
3. Project axes: `to_glb` maps TRELLIS `(x, y, z) -> glTF (x, z, -y)` leaving the
   front at -Z; yaw 180 about Y puts the front on +Z. Then uniform scale to
   `--height`, base pivot on y=0, centred on X/Z.
4. `verify_glb`: asserts POSITION/NORMAL/TEXCOORD_0, `baseColorTexture` and
   `metallicRoughnessTexture` present, grounded base, height, centre pivot.
5. Writes `assets_src/models/<name>/<name>.glb` + `<name>.meta.json` and
   registers the asset in `assets_src/ASSETS_MANIFEST.json` under `generated`
   (`source: Microsoft TRELLIS.2`). `assets_src/models` is auto-scanned by the
   engine at boot.

## Prompt engineering (tools/trellis_prompts.py)

The job files are generated, not hand-edited: `tools/trellis_prompts.py` holds the
prompt spec and `tools/build_trellis_jobs.py` writes `tools/trellis_jobs.json`
and `tools/trellis_jobs_hd.json` (48 jobs each: 3 armour sets x 8 slots, 6
weapons, 3 shields, 15 cliff/coast/valley/outcrop/seabed scans).

Every prompt is assembled in a fixed order because SD3.5 conditions on CLIP
(77 tokens) for composition and T5-XXL (256) for detail:

1. **Framing first** - "isolated museum product photograph of a single X alone,
   centred and complete in frame, plain seamless neutral light-grey studio
   background, softbox product photography..." (seen by CLIP; puts background,
   isolation and camera in the image). The first test run proved this: with the
   studio sentence at the *end* CLIP dropped it and SD3.5 drew a helm on a
   cuirass and a cliff filling the frame with sky and water.
2. **Subject** - piece type, silhouette, view (straight-on front for armour and
   shields, upright full-length for weapons, three-quarter from slightly above
   for rock).
3. **Style** - one of three named sets: Gilded Cross (black oil-quenched steel,
   raised gold cross, gold filigree), Black Sun (blackened satin steel, golden
   sunburst, antique brass), Royal Lion (dark mirror steel, golden lion rampant).
4. **Isolation** - explicit "only the X alone, empty interior, no head, no
   shoulders, no cuirass, no breastplate..." so each piece stays modular and
   can be rigged as a separate character part.
5. **Surface detail** - real metal response, micro-scratches, edge nicks, tarnish
   in recesses, riveted straps; or strata/cracks/mineral flecks for rock; then a
   "4k ultra-detailed photorealistic" macro tail.

Negatives are per class (`NEG_ARMOR`, `WEAPON_NEG_EXTRA`, `SHIELD_NEG_EXTRA`,
`CLIFF_NEG`, `SEABED_NEG`) plus per-piece exclusions, and remove people,
mannequins, stands, collages, text/watermarks, sky/water/landscape, and for
seabed "spheres, balls" (the phrase "cluster of boulders" otherwise produces a
pile of spheres).

Engine contract carried in each job (and copied into the generated `meta.json`):

- armour pieces: `equip.character = knight_templar`, `partCategory = armor`,
  `equipSlot` in head/chest/shoulders/hands/legs/feet/waist/back, `itemId`,
  `displayName` - a modular piece that will be skinned to the knight's shared
  53-joint MakeHuman skeleton and registered as a `character_part`;
- weapons and shields: `equip.itemId`, `equip.displayName`,
  `equip.supportTag = weapon|shield`;
- cliffs and seabed: `supportTag = terrain_cliff|terrain_seabed`.

All jobs request `pipeline_type 1536_cascade`, `texture 4096` (4K PBR bake) and
`decimation 1000000`; the HD list adds `steps 16`. Verified reference renders
from the engineered prompts (2026-12-30): `armor_gilded_cross_helm` (single
isolated great helm, gold filigree, grey backdrop), `armor_black_sun_cuirass`
(isolated torso plate, sunburst), `cliff_shore_headland_a` (tall slate cliff
chunk, lichen), `cliff_valley_gorge_a` (layered gorge cliff spur, moss),
`seabed_reef_a` (perforated encrusted seabed rock). Samples in
`build/trellis_refs_test/refs/`.

## Batch (reference images -> GLBs)

```powershell
D:/tools/trellis2/venv/Scripts/python.exe tools/trellis_batch.py `
    --jobs tools/trellis_jobs_hd.json --stage all --out-root D:/ASSETS/trellis_assets
```

Each job carries `pipeline_type`, `texture`, `decimation`, `steps`, `seed`,
`height`; the defaults in `tools/trellis_jobs*.json` are 1536_cascade / 4096 px /
1M verts / 12 steps (16 in the HD list). `--only name,name` and `--force` work
as before. The old TRELLIS 1 drop and its 28-job list were deleted 2026-12-30;
only the reference images in `D:/ASSETS/trellis_assets/refs` were kept and are
being regenerated from the engineered prompts.

## 16 GB tuning

Measured on the RTX 5080 16 GB (game closed, 14.6 GiB free):

| Mode | Sampled res | Sample time | Peak VRAM | Postprocess |
| --- | --- | --- | --- | --- |
| `512` | 512 | 73 s | 2.7 GiB | 9 s |
| `1024_cascade` | 1024 | 98 s | 6.1 GiB | 96 s, remesh ok |
| `1536_cascade` (simple) | 1536 | 197 s | 11.9 GiB | 190 s, remesh ok |
| `1536_cascade` (chest, token-capped) | 1408 | 260 s | 15.8 GiB | 80-110 s, plain simplify |

- Default job setting is `1536_cascade` with automatic downgrade to
  `1024_cascade` on CUDA OOM (the pipeline is reloaded for the fallback).
- The **run sequence is memory-lean**: after sampling it drops the four flow
  models from CPU RAM (~13 GB), releases conditioning and sampler tensors
  before the decoders, and keeps the texture voxel volume on CPU while CuMesh
  fills holes. Without that, 1536/1408 OOMs in `Mesh.fill_holes` (upstream
  issues #188/#211).
- **Remesh rule**: Dual Contouring remesh on a 1408/1536 mesh produces
  40-55M faces and OOMs inside CuMesh simplify on 16 GB, so `bake_glb`
  automatically uses the plain simplify branch (`remesh=False`) when the voxel
  resolution is above 1024 (a remesh OOM below that also retries plain).
- Close the game/editor before a batch: the pipeline needs the GPU to itself.
  `1536_cascade` peaks at 15.8-17.3 GiB, so any other GPU process can push it
  into the 1024 fallback.
- xatlas can rarely return a collapsed UV map (its `isNormalized` debug
  asserts flood the log); `verify_glb` asserts a non-degenerate X/Z footprint
  so a bad bake fails instead of registering a flat GLB. Re-run the job.
- Every generated meta sets `maxTriangles: 300000`; the engine default
  decimation budget for imported models is 140,000, so without this the
  900k-triangle TRELLIS.2 source would be squeezed back to the old budget.

## PBR output and engine compatibility

`o_voxel.postprocess.to_glb` produces one material with two embedded images:

- `baseColorTexture` (RGBA; alpha channel is baked but `alphaMode` is OPAQUE
  unless the importer enables it),
- `metallicRoughnessTexture` (R=0, G=roughness, B=metallic), factors 1.0.

There is **no normal map** from TRELLIS.2 (geometry carries vertex normals), so
`normalConvention` is n/a for these assets. The engine's GLB loader already
reads `baseColorTexture`, `metallicRoughnessTexture` and `normalTexture`
(`src/scene.cpp`), and the material factors are per-texel, so the old TRELLIS 1
`metallicFactor` override is gone.

## Environment rebuild

```powershell
powershell -ExecutionPolicy Bypass -File tools/trellis_setup.ps1
```

Rebuilds the venv, deps, patched sources, native extensions, weights and lock.
`tools/trellis2_build_ext.bat` can be re-run alone to rebuild the extensions.

## Verified results

- `trellis_storage_chest` regenerated with TRELLIS.2 (reference
  `external/TRELLIS2/assets/example_image/typical_misc_storage_chest.png`, seed 1,
  0.85 m, default 1536_cascade): reduced to 1408 by the 49,152-token cap, 260 s
  sample + 107 s bake, peak 15.84 GiB, 968,018 tris / 699,562 verts, two 4096 px
  PNG maps, 74.3 MiB GLB, `[verify] PASS`. Engine debug test
  `tools/tests/verify_trellis_asset.json` PASS with validation layers:
  `[model] decimated ...glb: 968018 -> 300000 triangles`,
  `materials=1 textures=2`, `[scene] material ... 'trellis_storage_chest_pbr': baseColor=240 mr=241`,
  bounds (-0.46 -0.43 -0.37)..(0.46 0.43 0.37), collider=convex.
- Smoke runs: 512 (73 s, 191k tris), 1024_cascade (98 s, 933k tris, remesh on),
  1536_cascade on the example image (peak 11.88 GiB, 934,775 tris).
- Batch smoke `armor_gilded_cross_helm` (1536_cascade, 4096 px): 894,634 tris,
  1,099,554 verts, 0.35 m, 89.05 MiB GLB, `[verify] PASS`.
- The full 28-job batch (`tools/trellis_jobs.json` / `_hd.json`) is NOT re-run
  yet; `D:/ASSETS/trellis_assets` still holds the TRELLIS 1 outputs.

## Notes and limits

- Image-to-3D only (single reference image; `--prompt` is metadata). No text
  conditioning model in TRELLIS.2; the batch pipeline still uses SD3.5 to make
  the reference image first.
- Output is an unrigged, static PBR mesh at 512^3-1536^3 voxel resolution; it is
  not a substitution for rigged character parts (see the dwarf arm discussion).
- Upstream license: MIT (code + weights). `nvdiffrast` (texture baking /
  preview rendering) is under the NVIDIA Source Code License (1-Way Commercial);
  review before shipping commercially.
