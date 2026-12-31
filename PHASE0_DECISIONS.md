# Phase 0 Decisions — Breakable World & Editor Master Plan

Recorded 2026-12-23 against `MASTER_PLAN_BREAKABLE_WORLD_AND_EDITOR.md`.

1. **Target GPU and memory budget**
   - Target: one NVIDIA RTX 5080 with 16 GB VRAM, Ryzen 7 7800X3D, 64 GB DDR5
     (matches the hardware baseline already used for 4K verification).
   - Working budget from plan: 13 GB peak graphics memory, 3 GB spare; review after
     the Phase 0 baseline and the Phase 2 destruction gate.

2. **Non-NVIDIA support**
   - Keep the plain Vulkan ray-query path and native TAA fallback working; do not
     require NVIDIA-only extensions for core world/destruction correctness.
   - Optimize and gate primary performance on the RTX 5080 target. Vendor
     extensions (`VK_NV_partitioned_acceleration_structure`,
     `VK_NV_cluster_acceleration_structure`) are optional accelerators with the
     plain per-element/chunk BLAS path as fallback.
   - DLSS remains an optional upscaler; native/plain path must stay playable.

3. **Setting: historical or fantasy**
   - Fantasy medieval is allowed: the cast includes wizard, dwarf and
     Iron-Stalker candidates, and the project already uses them.
   - Out-of-period modern props in the asset library (avocado, sweet potato,
     hamburger buns, microscope, pocket watch, grandfather clock, modern sofas)
     are excluded from canonical medieval scenes unless a scene explicitly opts
     into a fantasy/modern mix.
   - Dwarf (`SK_Dwarf` / `SK_Dwarf_Low`) is approved as a smithy pipeline test;
     Iron-Stalker stays parked until combat works.

4. **Scene/mod sharing rules**
   - Ship cooked `.vkasset` content only; do not bundle source files inside scene
     exports.
   - Scene manifests reference assets by stable IDs and never embed source model
     or texture files.
   - Keep bought/subscription assets out of any AI training, texture generation
     or upscaling pipeline; record licence per asset and refuse assets with an
     empty licence field in the cook.

## Baseline snapshot (Phase 0, 2026-12-23)

Source: `build/baseline_metrics.md` (sandbox starter site, 1280x720, max texture
upload 1024, 20 frames, DLSS off, fly mode). Load wall time includes cold texture
decode/upload and is dominated by startup (~30 s for all presets on this run).

| Map | Wall load+run (s) | GPU ms/frame | Texture VRAM (MiB) | Scene VRAM (MiB) | Active chunks | Triangles |
|---|---:|---:|---:|---:|---:|---:|
| 64 m | 30.6 | 2.885 | 408.39 | 187.55 | 29/48 | 842,826 |
| 256 m | 30.3 | 3.098 | 408.39 | 197.73 | 128/192 | 954,470 |
| 512 m | 30.4 | 3.085 | 408.39 | 197.78 | 128/192 | 950,524 |

Notes:
- These are starter-site numbers at 720p/1K texture cap, not the final 4K scene
  targets; they establish a repeatable shell (`tools/benchmark_baseline.py`).
- 256 m and 512 m share chunk grid `8x3x8`; resolution changes from 1.0 m to
  2.0 m voxels, so chunk counts match.
- Wall time is currently synchronous startup; Phase 1 background jobs should
  separate load time from render frames.

## Phase 0 code/tooling landed

- `tools/run_scripted_test.py` + `tools/tests/walk_terrain_carve.json`:
  scenario runner with recorded input, capture, log assertions, pass/fail exit.
- Walk-mode terrain routing fixed (shared `applyTerrainToolAtCrosshair`, pending
  swing action distinguishes pickaxe vs terrain at impact); regression test passes.
- Input contexts (`InputContext`), modifier-first fixes for Ctrl+Z/Y and Alt
  cursor/dodge, generated binding-table help screen.
- `tools/scan_assets_metadata.py` -> `ASSETS_METADATA.md` (838 rows) and
  `assets_metadata.json`; solid/open validation remains for cook v1.
- Deleted 14 unfinished `.crdownload` files from `D:\ASSETS`.
- Baseline metrics in `build/baseline_metrics.md`.
