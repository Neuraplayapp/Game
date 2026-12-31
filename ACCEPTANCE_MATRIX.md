# Acceptance matrix

Answers audit finding P0-1 (Phase 0 baseline used a configuration that did not
match the product targets). Every future performance, validation and visual
claim must name a row from this table, with the log and capture paths.

## Performance rows

| Row | Scene | Resolution | DLSS / RR | Texture cap | Frames | Metric threshold |
| --- | --- | --- | --- | --- | --- | --- |
| PERF-1080 | sandbox or keep_courtyard | 1920x1080 | DLAA (ratio 1.0), RR on | 2048 | 180 | avg <= 16.6 ms, p95 <= 16.6 ms, max <= 25 ms |
| PERF-4K-Q | keep_courtyard and sponza | 3840x2160 | DLSS Quality, RR on | 2048 | 180 | avg <= 16.6 ms, p95 <= 16.6 ms, max <= 25 ms |
| PERF-4K-N | sandbox and sponza | 3840x2160 | off, GI + NRD + volumetric on | 2048 | 180 | avg <= 16.6 ms, p95 <= 16.6 ms, max <= 25 ms |
| PERF-4K-H | same as PERF-4K-Q | 3840x2160 | Quality mode high, bloom on | 2048 | 180 | `phase4_bloom.json` style: p95 <= 16.6 ms, max <= 25 ms |
| PERF-BREAK | PERF-4K-Q scene | 3840x2160 | Quality, RR on | 2048 | break at frame 30 | max frame <= 25 ms, first break CPU <= 25 ms Release / 45 ms Debug |
| PERF-EDIT | large scene (>= 500 bodies) | editor viewport | any | 2048 | full rebuild | longest freeze <= 100 ms |

Idle-GPU check before a row run: no other Vulkan app, GPU util below 15% for
10 s, and record the GPU name in the log header.

Gate tooling (2026-12-25):
- `python tools/perf_gate.py --row PERF-4K-N` enforces the idle-GPU check
  (nvidia-smi utilisation sampled 6x2 s below 15%, GPU name recorded, other
  `vk_triangle.exe` processes listed and blocking), runs the row scenarios
  with the thresholds injected as `numeric` assertions, prints the readings,
  writes `build/tests/perf_gate_<row>.json` and exits 0 PASS / 1 FAIL /
  2 BLOCKED. `--allow-busy` forces a run and records `forced=true`.
- A scenario `numeric` list holds `{"label", "regex" (one capture group),
  "min", "max"}` entries with inclusive bounds; the runner prints
  `[numeric] <name>: label=value(ok|FAIL)` and fails out of range. Run
  `python tools/run_scripted_test.py --self-test` for the parser check.
- Perf rows run through `perf_gate.py`, not `ci_check.py`, because they fail
  whenever another engine or compiler shares the GPU.

## Memory and capacity thresholds

- GPU memory peak: <= 13 GB, at least 3 GB spare.
- Dynamic bodies: 1000 awake and 8000 asleep supported without exceeding the frame budget.
- Streaming soak: 512 m world, one hour, RSS/VRAM stable, damaged cell crater survives stream-out and stream-in.
- Save: atomic replace, read-back validated; a failed save keeps the previous file.

## Validation and test rules

- Release validation: use `VK_TRIANGLE_VALIDATION=1` (or `--validation on`) for any run that claims 0 validation errors; check the log contains `validation layers: ON`.
- Debug validation: layers are always on; every renderer/asset/editor item requires a Debug smoke with exit 0, 0 `VUID-`, 0 `Validation Error`.
- Scripted tests fail on any `VUID-`, `Validation Error`, `failed to load`, `tamper check failed`, `-> FAIL` unless the scenario explicitly opts into `allowErrors`.
- Captures used as visual evidence must be at least 1280x720, with the editor UI overlay off unless the test is about the UI itself.
- Visual evidence must name the acceptance check (silhouette, material match, no grid-aligned fracture, dust softness, reflection readability, fire flame/smoke/char).

## Audio acceptance rows

| Row | Scope | Check | Evidence |
| --- | --- | --- | --- |
| AUD-AMB-1 | Ambience beds (7), point sounds (4), ducking, bird silence, 3 music layers, 16-voice cap | Standalone self-test prints `[ambience-test] beds=7 distinct=1 blend=1 point=1 birds=1 duck=1 music=1 voices=1 -> PASS` and `[ambience-names] beds=7 music=3 point=4 unique=1 -> PASS` | `build/tests/l11c_ambience_selftest.log`, re-run 2026-12-25 from `build/windows-x64-release/ambience_audio_test.exe` -> PASS |
| AUD-GAME-1 | Material-pair impact banks and acoustic gain through a broken wall in live gameplay | `tools/tests/phase5_gameplay_audio.json`: pair/break sound lines, `acoustic_gain` rises after the hole opens (0.31 -> 0.58), 0 VUID | `build/tests/phase5_gameplay_audio_release.log`, `build/tests/phase5_gameplay_audio_debug.log` |

AUD-AMB-1 proves the procedural mix logic only (headless, no audio device needed); audible stereo output, the shared 64-voice mixer, spatial panning and low-pass occlusion have no acceptance row yet.

## Current gaps (2026-12-25)

- PERF-4K-N: 2026-12-25 output-identical optimizations (see `BACKLOG_STATUS.md` Perf-2) brought the 4K native courtyard scenario `tools/tests/phase4_perf_4k_native.json` to 15.53 ms avg / p95 16.47 / max 17.56 at tex cap 1024 (PASS) and 17.41 ms avg / p95 18.50 / max 19.24 at the 2048 cap (avg/max pass, p95 still over; logs `build/tests/phase4_perf_4k_native.log` and `phase4_perf_4k_native_2048.log`). Sponza 4K native now exists as `tools/tests/phase4_perf_4k_sponza.json` (2048 cap, 180 frames, DLSS off, GI+NRD+volumetric) and measures 25.65 ms avg / p95 28.58 / max 36.71, still over the native 4K budget (open failure; log `build/tests/phase4_perf_4k_sponza.log`). Default interactive window on the 2560x1440 display runs 9.64 ms avg / p95 10.07 (no DLSS, ~75 fps) and 5.47 ms avg / p95 6.06 (DLSS Quality, ~116 fps).
- PERF-4K-Q / PERF-1080 / PERF-4K-H: Sponza 4K DLSS Quality (`tools/tests/phase4_perf_4k_sponza_dlss.json`) measures 13.85 ms avg / p95 14.99 / max 15.46 PASS and Sponza 4K DLSS Quality + RR (`phase4_perf_4k_sponza_rr.json`) measures 13.76 ms avg / p95 15.19 / max 16.28 PASS (logs `build/tests/phase4_perf_4k_sponza_dlss.log`, `phase4_perf_4k_sponza_rr.log`). Still open: courtyard 4K DLSS/RR and high+bloom scenarios under the matrix texture cap, 1080p DLAA+RR scenario, and `tools/quality_benchmark.py` 4K rows. Low-quality grounding capture exists as `tools/tests/phase4_quality_low_grounding.json` (1280x720, rtShadows=0 gi=0, 0.962 ms avg, capture `build/tests/phase4_quality_low_grounding.png`).
- Storm 4K (L5b, not a matrix row): `tools/tests/phase4_perf_4k_storm.json` at 2048 cap, 180 frames, no DLSS measures 17.69 ms avg / p95 18.61 / max 19.51 (slightly over the 16.6 ms budget at this cap, max under 25 ms; log `build/tests/phase4_perf_4k_storm.log`); with DLSS Quality `phase4_perf_4k_storm_dlss.json` measures 10.23 ms avg / p95 11.97 / max 12.48 PASS (log `build/tests/phase4_perf_4k_storm_dlss.log`).
- DLSS MFG + Reflex (L17b, 2026-12-26): named Release test `tools/tests/l17b_frame_gen.json` PASS (`build/tests/l17b_frame_gen.log`: presented 3742 over 1871 app frames, avg multiplier 2.00x, last=2, state=ok at 1280x720 DLSS Quality, hudless=1 ui=1 recomposition=1). 4x MFG at 1920x1080 (`build/tests/l17b_mfg4x_1080.log`): presented 3960 over 990 app frames, avg 4.00x, GPU 3.902 ms/frame, VRAM estimate 345.4 MiB. 4K DLSS Quality headless capture (`build/tests/l17b_4k_capture.log`): render 2560x1440 -> 3840x2160, VRAM estimate 1109.8 MiB, GPU 10.277 ms/frame, captures `build/tests/l17b_4k_hud.png` and `build/tests/l17b_4k_hud_hudless.png` (hidden window = 1.00x because DLSS-G pauses unfocused). Debug validation smoke without FG: exit 0, validation layers ON, 0 VUID (`build/tests/l17b_debug_validation.log`); with FG, remaining VUIDs are on Streamline-owned plugin images only (upstream issue family NVIDIA-RTX/Streamline#112). Open: true 4K presentation needs a 4K display (test panel is 2560x1440); Reflex/FrameView latency number; dynamic MFG unsupported on this Vulkan driver. Track B DLSS 4.5 preset sweep at 3840x2160 (sponza, 90 frames, tex cap 2048, `tools/dlss_preset_sweep.py`, `build/tests/dlss_preset_sweep_4k.json`): DLAA 30.84 ms, Quality 14.67 ms, Balanced 11.70 ms, Performance 9.74 ms, Ultra Performance 5.35 ms per rendered frame (90/90 evaluates ok, 0 VUID); captures `build/tests/trackb_dlss_4k_<preset>.png`. Review: Performance is the aggressive gameplay pick, Balanced is the lowest preset with clean banner/foliage detail at 4K, Ultra visibly smears embroidery/foliage; defaults kept unchanged pending panning-motion comparison.
- PERF-BREAK: Release first break 2.46 ms PASS, Debug 10.65 ms PASS (build-scaled 45 ms budget).
- PERF-EDIT: no 500-body rebuild timing recorded yet.
- Streaming: terrain cell streaming (L15a) passes the 600-frame 192 m smoke; 8K hero texture streaming, the one-hour 512 m soak (L15b/P6-1) and the streaming scene in the demo list and release package are open.
- Audio/music: procedural ambience/point/music self-test passes (AUD-AMB-1) and gameplay impact audio passes (AUD-GAME-1); shared threaded stereo mixer, 64-voice cap, spatial panning, low-pass occlusion, reachable bus volumes, footstep/foley recordings, scene-geometry acoustics and a real music score are open.
- Embedded Gemma: HTTP LM Studio prototype only (the 4K capture was made with the offline mock); embedded llama.cpp Gemma 4 GGUF, GBNF actions, token streaming/cancel, dialogue mode and CPU TTS are open.
