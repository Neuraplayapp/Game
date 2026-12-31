# Independent code audit - vk_triangle Breakable World & Editor

Snapshot: 2026-12-25, 07:40-08:00 local time. Reviewer: code/methods audit,
read-only. No source files were modified by this audit; the only file written
is this report.

Companion to `audit_2026-12-25/PHASE_AUDIT.html` (project-manager / red-team
review at 01:06). This report re-checks that earlier verdict against the code
after the 2026-12-25 remediation session and adds a deeper code-level review:
actual defects, structural debt, duplication, test-oracle weaknesses, build
hygiene, security of the shipping format, and the concrete work that remains
per phase.

## 0. Snapshot caveat - the tree moved during this audit

This working directory was being edited by at least one other process while
this audit ran. Observed directly:

- 07:41-07:43: `src/main.cpp` line count and layout changed (`class App` was
  observed at line 15615, then at line 1139; file grew 17668 -> 17812 lines).
- 07:44-07:47: new files `src/audio_mixer.{h,cpp}`, `src/light_meter.{h,cpp}`,
  new tests `phase7_local_destruction.json`, `phase4_perf_4k_native.json`,
  `phase3_spline*`, `phase3_launcher_editor_view.json`, `phase5_ambience_music.json`,
  `phase5_npc_reactions.json`, `phase4_fire_spread.json` appeared in
  `tools/tests`, and `CMakeLists.txt` changed (07:44:39).
- `BACKLOG_STATUS.md` / `TODO.md` timestamps: 07:41 / 07:40; they already
  include new rows (D1, E12 IES, E17, E20, E21, L7, L11c) that did not exist
  at 01:06.

All line numbers below are from the 07:40-08:00 snapshot and must be treated
as approximate if the files change again. The systemic findings are
structural and do not depend on line numbers.

## 1. Executive summary

1. The most important problem from the 01:06 audit is unchanged: the
   project's evidence pipeline proves that the engine printed text, not that
   the game behaves correctly. Of 100 scene scenarios in `tools/tests`
   (JSON files with `scene` and `frames`), 88 run at 640x360, 6 at 320x180,
   3 at 1280x720, 2 at 3840x2160, 1 at 480x270. Zero use a golden reference.
   Three use `expectRegex`, zero use `rejectRegex`, four set
   `requireValidation`. The assertions are substrings the engine itself
   prints, including 32 scenarios whose expectation is literally a `PASS`
   string. The runner cannot express a numeric threshold, so no performance
   gate (16.6 ms / 25 ms) is enforceable by CI.
2. The codebase is three god objects. `src/main.cpp` is 17812 lines, ~16,100
   of them one `App` class (line 1139 to `main` at 17236) with methods of
   994, 953, 876, 713, 630, 587 and 571 lines. `src/meshlet.cpp` is 16283
   lines with a 1863-line `buildSandboxGeometry`, a 997-line `recordFrame`
   and a 616-line `updateSkinnedBodies`. `MeshletRenderer` declares ~542
   private data members, ~229 public declarations and 114 distinct
   `sandbox*` methods; `RenderSettings` has ~245 fields. Every new feature
   multiplies these numbers, and the tracker already records merge-free
   concurrent edits to the same two files by different agents.
3. The production binary contains the test harness. There are 199 `--flags`
   in `main.cpp` (only 88 are documented in the usage string; 111 are
   missing), 136 `strcmp(argv[i], ...)` branches, ~91 script tokens handled
   by a 953-line `if`-chain, 15 explicit test/audit methods (~1337 lines:
   `runL8Test` 508, `runCombatTest` 213, `runCarryPinTest` 157,
   `runAcousticsTest`, `splineCheck`, `logOneHomeAudit`, ...) compiled into
   Release, plus 13 modules that expose `selfTest()` in their production
   headers. Engine-self-reported `PASS` appears 41 times in `main.cpp` and
   7 times in `meshlet.cpp`.
4. Rendering and gameplay are not single-sourced where the project's own
   rules require it. GPU structs exist in C++ and in two GLSL files
   (`GpuInstance` in `meshlet.h:34-50`, `visibility.vert.glsl:52-64`,
   `hybrid_common.glsl:83-95`); descriptor set 1 uses 156 literal binding
   numbers in GLSL and matching literals in C++; BRDF functions are copied
   in `pbr.frag.glsl`, `resolve.frag.glsl`, `point_lights.glsl` and
   `brdf_lut.frag.glsl`; the 64-light limit, the 8x16x8 IES table and the
   fracture grid cap are separate literals in C++ and GLSL. The project rule
   "single socket transform, no caller-built hold matrix" is violated
   directly in `meshlet.cpp:5532-5590`.
5. The fracture model is still a grid of shrunken copies of a generic chunk
   mesh, not a split of the hit mesh: `computeFractureLayout`
   (`meshlet.cpp:12632`) divides the AABB into at most 64 cells, shrinks each
   to 0.86-0.92 of the cell (`12659-12664`), and
   `spawnProceduralFractureChunks` (`14686`) instantiates the shared chunk
   asset per cell, skipping cells outside the original mesh and silently
   dropping chunks when the 10000-body cap is hit (`14735`). This is the
   root cause of the "grid cubes / floating blocks" captures and of the
   still-open P2-1 visual finding.
6. New concrete defects found in this pass (details in section 4):
   the manifest hash used as the undo/save/load oracle does not include
   `persistentId`, `customName`, `locked`, `damage`, `health` or
   `lightExtinguished`, so rename/lock undo results are invisible to it;
   the manifest loader never reads the `"version"` field and silently
   defaults malformed entries; an LLM network failure returns
   `ok = true` (mock) and the game then executes the mock's action;
   the private Ed25519 release signing key is in the repository;
   the symmetric pack key is embedded in the executable and duplicated in
   the Python packer; the vertex compaction helper leaves out-of-range
   indices intact.
7. Several 01:06 findings were genuinely fixed and are confirmed in code:
   pack parser bounds (P6-4), manifest temp write -> read-back -> atomic
   replace (P1-4), spawn without a shell (X-2), Debug first-break budget
   scaling (G11), geometry checks in the cook (P1-5), audio calls wired into
   break paths (P5-4), scenario runner rejecting `FAIL`/VUID by default,
   Release validation via `VK_TRIANGLE_VALIDATION`, acceptance matrix
   document (P0-1), CI script (X-3). Each fix still leaves the gaps listed
   in section 3.

## 2. Method and limits

Reviewed directly: `BACKLOG_STATUS.md`, `TODO.md`,
`MASTER_PLAN_BREAKABLE_WORLD_AND_EDITOR.md` (Backlog + "What done means"),
`ACCEPTANCE_MATRIX.md`, `packaging/README.md`, `packaging/package_content.json`,
`CMakeLists.txt`, `CMakePresets.json`, `.gitignore`, all `tools/tests/*.json`
(counted programmatically), `tools/run_scripted_test.py`,
`tools/ci_check.py`, `tools/quality_benchmark.py`,
`tools/cook_asset.py` (validation helpers), `tools/package_release.py`
(key and signing sections), `src/main.cpp` (structure, CLI, script
dispatch, LLM path, settings, UI budget), `src/meshlet.{h,cpp}` (structure,
fracture, skinned update, rebuild paths, recordFrame head, point lights),
`src/asset_contract.{h,cpp}`, `src/asset_pack.cpp`, `src/llm_client.cpp`,
`src/game_profile.{h,cpp}`, `src/job_system.{h,cpp}`, `src/scene.cpp`
(compaction), `src/rigged_model.{h,cpp}`, `src/combat.h`, `src/editor_command.cpp`,
`src/ies_profile.h`, `shaders/resolve.frag.glsl`, `shaders/point_lights.glsl`,
`shaders/ies_lookup.glsl`, `shaders/hybrid_common.glsl`,
`shaders/visibility.vert.glsl`, `shaders/pbr.frag.glsl`,
`shaders/brdf_lut.frag.glsl`, `shaders/tonemap.frag.glsl`,
`tests/*.cpp`.

Not done, deliberately: no engine build or scenario was launched, because
another process was writing `src/main.cpp`, `src/meshlet.cpp`,
`CMakeLists.txt` and the build binary during the audit; running the binary
or building would have violated the project rule not to disturb a running
work tree and would itself have derailed the concurrent session. Build
claims below therefore come from the tracker and last logs, not from a fresh
build.

## 3. Phase status, what is wrong, what remains

Counts from `BACKLOG_STATUS.md` at 07:57 by table-row parse: about 92
tracked rows, 70 marked DONE, 12 PARTLY/PARTIAL, 10 OPEN (E17, E20, E21,
L2e, L3, L6a, L6b, L7, L16, L17b, L18 - some of these are mid-flight in the
concurrent session, see caveat). The 01:06 audit's substantive verdicts for
the Phase 3-6 gates (no two-storey editor session, no hand-leveled inn, no
ten-minute playthrough, no one-hour 512 m soak) still stand: nothing in the
tree or tracker demonstrates them.

### Phase 0 - repair and measure

- What is fixed: `ACCEPTANCE_MATRIX.md` now defines PERF-1080, PERF-4K-Q,
  PERF-4K-N, PERF-4K-H, PERF-BREAK, PERF-EDIT, memory/capacity thresholds,
  validation rules and capture rules. It is the right document.
- What is still wrong: the matrix is documentation, not enforcement.
  `tools/run_scripted_test.py` has no numeric threshold support (only
  `expect`, `expectRegex`, `reject`, `rejectRegex`, `golden`), so a 4K row
  cannot fail on `avg > 16.6`. The new `tools/tests/phase4_perf_4k_native.json`
  expects only the string `[meshlet] GPU profile over 180 frames` and a
  screenshot; nothing checks the numbers. `PERF-EDIT` (500-body rebuild
  freeze <= 100 ms) and the one-hour soak have no scenario. The matrix's
  own rules (captures >= 1280x720, visual evidence named) are contradicted
  by 97 of 100 scenarios running at 640x360 or smaller.
- What is suboptimal: baseline and acceptance data live in three unrelated
  places (`ACCEPTANCE_MATRIX.md`, `PHASE0_DECISIONS.md`, the `[meshlet] GPU
  profile` log line), and `tools/quality_benchmark.py` (which does parse and
  enforce a target, line 92) is not invoked by `tools/ci_check.py`.
- Needed: teach the runner numeric assertions (parse the profile line and
  compare avg/p95/max against thresholds from the scenario JSON); add the
  missing PERF-EDIT and soak scenarios; wire `quality_benchmark.py` and the
  standalone test executables into CI; lower per-scenario runtime so a
  full 4K row can be run, or add a dedicated perf CI job.

### Phase 1 - foundations

- What is fixed: job system exists (`src/job_system.{h,cpp}`), manifest save
  is temp + read-back + `MoveFileExW(REPLACE_EXISTING|WRITE_THROUGH)`
  (`asset_contract.cpp:746-775`), cook has winding/thickness/UV overlap
  checks (`cook_asset.py:229-330, 487-512`), and the tracker is honest that
  `JobSystem` powers only quick-save/autosave.
- What is wrong:
  - `loadSceneManifest` never reads `"version"` (`asset_contract.cpp:788-952`
    has no `version` access) even though the writer emits `"version": 2`
    (`:583`). The "versioned scene format" foundation is therefore
    write-only. Unknown/invalid fields silently default; non-number
    transform entries become 0 (`:840-846`); bad instances/ops are skipped
    with `continue`; read-back validation only compares three sizes and the
    seed (`:757-763`); there is no checksum. The tracker itself marks
    "per-section version upgrades and checksum field" open under P1-4.
  - The manifest hash (`asset_contract.cpp:953-1088`) is the project's state
    equality oracle, yet it skips `persistentId`, `customName`, `locked`,
    `damage`, `health`, `lightExtinguished`, plus several custom asset and
    texture fields. `sandboxRunUndoStress` (`meshlet.cpp:13704-13805`)
    cycles rename/lock/material/group edits and compares only this hash, so
    two of its eight operations (rename, lock) are not actually verified by
    the oracle.
  - Hash mixing is hand-written with conditional tags (fracture group
    prefab light) per instance. Every future field must be remembered in
    this function or tests silently stop seeing it; there is no test that
    the hash covers the full serialised schema.
  - `JobSystem` is not used for world generation, asset decode/upload,
    collision cook or nav build; startup is still synchronous and the
    texture decode thread pool lives inside `main.cpp`.
  - The cook's geometry checks are sampled: `uv_overlap_pairs` inspects only
    the first 2048 triangles (`cook_asset.py:229`), `min_thickness_estimate`
    samples 48 triangles and a reduced set (`:262`) - fine as a smoke test,
    not as a claim of complete mesh validation.
  - `tools/package_release.py` duplicates the pack key and format logic of
    `src/asset_pack.cpp` with no shared schema/version test beyond one
    self-test; the two implementations already diverge in structure
    (header-first vs payload parse), so a format change must be made twice.
- Suboptimal: the manifest is serialised by hand-emitted JSON strings with
  a hand-rolled parser (`asset_contract.cpp:29-270`, 1931-line file);
  there is a second JSON parser in `game_profile.cpp:11-130` and a third,
  string-search pseudo-parser in `llm_client.cpp:44-140`. Three JSON
  implementations in one project, none with a schema or round-trip fuzzing.

### Phase 2 - destruction gate

- What is fixed/verified: Debug budget 45 ms (`meshlet.cpp:15683-15690`),
  `spawnFractureChips`, dust pool, light-history reset hooks, audio banks,
  G11 warm particle, gate film chain.
- What is wrong:
  - Visual fracture is a grid of shrunken chunk-asset copies (section 1 and
    D-6). The fracture editor (E13) now exposes density/seed/locks on top of
    this same model; the density multiplier is effectively capped by the
    64-cell clamp (`meshlet.cpp:12669-12672`).
  - `spawnProceduralFractureChunks` drops chunks silently at the body cap
    (`meshlet.cpp:14735 continue;`), and the unseeded path mixes
    `frameCounter_` into the hash (`:14690-14692`), so the same break at a
    different frame produces different debris (fine for feel, bad for
    deterministic comparisons/captures).
  - 4K budget: `PERF-4K-N` remains a known open fail (20.35 ms sandbox /
    27.05 ms Sponza in G2, recorded in the matrix as an accepted gap), and
    the run is not automatically enforced.
  - Dust is still a CPU billboard pool with fixed lifetimes; no volumetric
    dust or point-light response (acknowledged in G8).
- Needed: replace grid-of-copies with per-fragment or pre-cut fracture of
  the actual mesh (or at least material-matched irregular chunks with
  interior faces and matched UVs); remove silent cap drops (fail/log with
  a counter); make unseeded breaks deterministic per session; enforce the
  4K row in CI; visual acceptance capture per material at >= 1280x720.

### Phase 3 - editor

- What is fixed since 01:06: E13 first slice (per-body fracture settings,
  preview/recook, undo kind `Property::Fracture`, manifest persistence),
  E24 fixed cameras/reference mode, one-home audit now computes masks
  instead of printing a literal (`main.cpp:15822-15860`).
- State at snapshot: tracker still lists E17 (launcher uses editor view),
  E20 (foliage/rock brush) and E21 (splines/decals) as OPEN, yet the tree
  already contains large implementations wired into `App` (`main.cpp:1498-1501`
  spline state, `:1544-1563` foliage state, `:9188-9335` spline tool,
  `EditorCommandId::Spline*`/`*Foliage*` in `editor_command.cpp:175-187`,
  `src/foliage.cpp` 980 lines + `foliage_test`, `src/spline_tool.cpp` 256
  lines + self-test) and new scenario files (`phase3_spline.scene.json`,
  `phase3_launcher_editor_view.json`). Either the concurrent session has
  landed them without updating the rows (tracker lag), or they are
  incomplete in ways not recorded. This is the same tracker-drift problem
  X-4 was meant to close, recurring in real time.
- What is still wrong/suboptimal:
  - Editor UI, world state and scripting are in `App` (`main.cpp:1139-17236`):
    257 methods, `drawWorldControls` 713 lines, `buildImGuiLauncher` 587
    lines, `buildImGuiHud` 208 lines, 896 `ImGui::` calls. There is no UI
    model/view separation, so editor logic cannot be unit-tested without
    ImGui.
  - All editor operations are string- and token-driven through
    `dispatchScriptAction` (`main.cpp:10891`, 953 lines, 91 tokens) and a
    173-case switch with `default: break;` (`main.cpp:9748-10628`), so a
    missing handler is a silent no-op (no compiler warning, because of the
    default).
  - The UI budget bar hardcodes a body cap of 1536 (`main.cpp:12174`) while
    the renderer enforces 10000 (`meshlet.cpp:64`) and the plan asks for
    1000 awake + 8000 asleep. Three different numbers for the same budget.
  - Full scene rebuild path: `rebuildSandboxRenderGeometry`
    (`meshlet.cpp:3008`) copies every terrain chunk and body vertex into
    new CPU vectors and recreates buffers; many edit paths call it directly
    (`11327, 11460, 12276, 13001, 13035, 13322, 13740, 14463, 15539...`),
    some guarded by `refreshSandboxRenderGeometry()` fallback. No 500-body
    freeze measurement exists (PERF-EDIT open). The persistent-ID
    renumbering block is copy-pasted verbatim in both functions
    (`meshlet.cpp:3015-3027` and `3504-3516`).
  - The outliner virtualization is via `ImGuiListClipper`; the earlier
    tracker note accepts a 1536-body cap for the 50k-row requirement, so
    the E8 "50,000 objects scroll smoothly" acceptance is unproven.
- Needed: update tracker rows to reality (E17/E20/E21/E12/E22); split the
  editor world model and command handlers out of `App`/`MeshletRenderer`
  into testable units; measure PERF-EDIT; fix the body-cap mismatch; add
  exhaustive-enum or registration checks so missing command handlers fail.

### Phase 4 - courtyard and inn

- What is fixed: L4 quality modes + bloom + grade + benchmark; L5b night
  sky in `lighting_seams.glsl` with `phase4_sky_night` PASS; L6a2 rain
  extinguish; new tests landing for fire spread, IES, 4K native probe.
- Open per tracker: L2e (reflection/RR error metric, temporal stability,
  non-NVIDIA fallback fault injection), L3 (many lights / RTXDI blocked by
  Q1), L4b (4K re-measure of the sponza/default set, low-quality grounding
  capture), L5b (4K storm performance), L6b (banners/cloth/rope), L7 (nav
  for large maps; 44 m span limit).
- Wrong/suboptimal in code:
  - Many-lights path: `evalLocalLights` loops up to 64 lights per fragment
    (`shaders/point_lights.glsl:42,51`) and can issue one ray-query shadow
    ray per light per fragment (`:84-92`). That is the obvious reason L3
    cannot simply "turn on more lights"; it needs clustered/culled light
    lists and a shadow budget, not a higher literal.
  - Attenuation has an unexplained clamp `max(dist2, 0.60)` (`:106`).
  - IES out-of-range profile silently returns 1.0 (`shaders/ies_lookup.glsl:33-34`),
    and the 8x16x8 limits are duplicated as literals in GLSL
    (`ies_lookup.glsl:12-14`) and C++ (`src/ies_profile.h:13-15`).
  - L6 fire is still sprites + point light (tracker honest): no flame
    volume, smoke column, charring material change or spread across grass;
    L16 is open.
  - L2d RR relies on NVIDIA Streamline plugins (`external/streamline`);
    no non-NVIDIA path exists and the RR fallback is log-only, which is why
    L2e is open.
- Needed: clustered light culling and a measured light budget before L3;
  a reference/pt error metric and a moving-camera temporal capture for L2e;
  one scripted, thresholded 4K row per PERF row; L7 nav tile rebuild and
  larger span; L6b cloth/rope.

### Phase 5 - play

- What is fixed since 01:06: `playImpactPair`/`playImpactSoundAt`/
  `impactAudioBreakWall` are called from `spawnProceduralFractureChunks`,
  kit/shard breaks, land impacts and the pickaxe path (`meshlet.cpp:3962,
  12248, 15206, 15543, 15625, 15657, 15757`), acoustic gain after a break
  is logged and tested; ambience/music self-test landed in
  `src/ambience_audio.cpp` with `ambience_audio_test`; a threaded mixer
  test target exists (`tests/audio_mixer_test.cpp`).
- Still wrong/suboptimal:
  - **Sockets/attachments violate the project's own hard rule.** Equipped
    weapons and tools are placed by `makeHandGripFrame` (`meshlet.cpp:5177`)
    with literal blade/width axes `(0.734, 0.329, 0.594)` and
    `(-0.449, 0.891, 0.062)` taken from one knight asset (`:5532-5534`),
    a literal grip shift `-0.125` (`:5541-5542`), a three-transform shield
    mount (`:5554-5556`) and a hardcoded per-tool offset table
    `{0.187, 0.360, 0.123, 0.050}` (`:5577-5585`). These are applied to
    every rigged player/NPC regardless of rig. Joints are found by hardcoded
    names (`"hand_r"`, `"hand_l"`, `"foot_l"`, `"foot_r"`, and Blender-style
    `"DEF-f_hoof.L"` for the horse) with a linear string search
    (`rigged_model.cpp:416-421`). The rule says: one socket transform per
    named bone, no caller-built hold matrix; this is the opposite.
  - **Animation is ad-hoc timer surgery inside the renderer.**
    `updateSkinnedBodies` (`meshlet.cpp:5187`, 616 lines) selects clips by
    substring of the clip key (`find("run")`, `find("walk")`), measures
    stance speed per clip, remaps roll and jump clips with fraction
    constants (`meshlet.cpp:5160-5164`: 0.84, 0.38, 0.94, 1.40, 2.17),
    runs foot-plant correction with raycasts and magic thresholds
    (`:5447-5515`: soleLift 0.075, near 0.11, 0.22/0.34, 0.08/0.26), all
    inside the render update. There are no animation events at the impact
    apex; combat time is independent from clip time. No joint-flip test
    exists per the rules (only a mount forward dot product inside
    `runL8Test`, `main.cpp:8044-8045`).
  - Combat remains a 2D horizontal cone (`combat.h:13-16`), no LOS or
    occlusion, single target; carry/pin tests are state-machine-level.
  - L10 (scripting, game screens, settings, saves), L12 (floating bodies,
    swimming) and L13b (NPC reactions to breaks/noise, herd/panic) remain
    open; NPC routine is one hardcoded steward schedule.
  - L18 LLM: network failure silently becomes a mock success and drives
    gameplay actions (D-3); action interpretation is substring matching
    with hardcoded world coordinates (`main.cpp:7397 (-5.0, 0.0, 1.0)`).
- Needed: a real socket table (bone name -> local transform per attachment
  kind, per rig/asset) and remove literals; move animation state/events
  into `rigged_model`/`traversal` modules with unit tests (clip markers,
  impact events, foot lock, joint-flip assertions); add LOS/multi-target
  to combat with a test scene; finish L10/L12/L13b; replace the LLM mock
  fallback with a distinguishable error state and a validated action grammar.

### Phase 6 - expand and finish

- What is fixed: L14a-d imported scenes; L15a terrain cell streaming;
  L17a photo mode; L19 pack format loader bounds (P6-4), Ed25519 signing
  for manifest/update, package ships three scene templates and boots them
  (P6-3 partial).
- Still open: L15b (8K hero texture streaming; 512 m one-hour soak - P6-1),
  L16 (spreading fire, flooding, snow/lightning, volumetric clouds), L17b
  (frame generation - DLLs staged, no pass), L18 (embedded model/TTS),
  P6-3 remainder (demo game profile/hands; large imported scenes - disk
  limited), P6-2 imported scene defects (horizon monastery slab, etc.),
  X-1 monolithic split, X-3 warnings//WX, X-5 asset provenance.
- Wrong/risky in code:
  - `packaging/release_signing_key.pem` is present in the working tree
    (122 bytes). `package_release.py:41-42` defaults to it; the README
    correctly says it never enters the package, but a signing key stored
    next to the code with no passphrase protects nothing if the tree leaks,
    and update verification trusts the public key shipped in that same
    tree. There is no rotation and no key custody story.
  - Pack encryption/integrity is a 32-byte constant `kKey` compiled into
    `vk_triangle.exe` (`asset_pack.cpp:14-18`), duplicated verbatim as
    `PACK_KEY` in `package_release.py:37`. The README calls it obfuscation;
    that is honest, but the release package treats it as integrity, and the
    same key is used for HMAC and the XOR keystream, so anyone with the
    binary can forge a pack that passes "tamper check". A separate public
    key scheme does not exist for packs.
  - `tools/package_release.py` is 1052 lines doing build, cook, resize,
    pack, sign, verify, smoke, delta and self-test; it shells out to
    `cmake`, the engine, and `openssl` (`OPENSSL_BIN`), and its
    `--verify` depends on the repository-side public key file. Works, but
    it is a monolith with no unit tests beyond `--self-test`.
- Needed: move signing key out of the tree (env/CI secret or HSM-style
  indirection) and document rotation; separate pack integrity (public-key
  signature or per-file hash list) from obfuscation; complete P6-3 content
  when disk allows; schedule L15b soak, L16, L17b, L18; split the packer.

## 4. Defects found in code (with evidence)

### D-1 Manifest hash is blind to several persisted fields
Evidence: `src/asset_contract.cpp:953-1088` mixes `assetId`, transform,
velocities, awake/sleeping, anchored, materialOverrideId, fracture fields,
group, prefabSourceId, light fields, environment, player pose - but never
`persistentId`, `customName`, `locked`, `damage`, `health` or
`lightExtinguished`. `src/meshlet.cpp:13704-13805` uses this hash as the
sole equality check of the 8-operation undo stress loop (including rename
and lock). Impact: save/load and undo tests can pass while names, locks,
damage, health or object IDs differ; place/delete undo tests cannot detect
ID swaps. Fix: derive the hash from the serialised JSON text (or a
schema-driven serializer), or at minimum mix every field; add a test that
mutates each persisted field and asserts the hash changes.

### D-2 Manifest version is written but never validated; loader is lossy and silent
Evidence: writer `out << "  \"version\": 2,\n"` (`asset_contract.cpp:583`);
loader `loadSceneManifest` (`:788-952`) contains no `version` read; a
malformed transform entry falls back to zero (`:840-846`); bad instances/ops
use `continue` (`:815-816`, `:834-835`); read-back compares only
`instances.size()`, `csgOps.size()`, `terrainSeed` (`:757-763`); no checksum
field exists. Impact: a future version or corrupted file loads as a
partial scene instead of failing loudly; P1-4's own remaining-work note is
accurate. Fix: check `version <= kCurrentVersion` (and reject > current),
validate required types, fail on malformed entries, add a checksum.

### D-3 LLM failure returns success and mutates gameplay
Evidence: `src/llm_client.cpp:270-276` `finishMock` calls `mockResponse`,
which sets `out.ok = true; out.mock = true;` (`:249-251`); disabled config
does the same (`:202-205`). `src/main.cpp:16330-16351` logs
`ok=%d` from `resp.ok` and runs `if (resp.ok) { ... executeLlmAction(resp); }`.
`executeLlmAction` (`main.cpp:7328-7410`) turns keyword substrings
(`duel`, `attack`, `parry`, ...) into NPC scenarios and maps target words
(`fire`, `keep`, `door`) to a hardcoded point `(-5.0, 0.0, 1.0)` (`:7397`).
The reply parser is a string search for `"speech"`, `"emotion"`,
`"action"`, `"target"` (`llm_client.cpp:44-140`). Impact: with no network or
a bad endpoint, the game plays a canned "steward" line and executes its
action (`instruct`/`ready`) - indistinguishable from success in both the
UI ("ok") and automation. Fix: return `ok = false` on fallback, gate
`executeLlmAction` on `!mock`, replace string JSON search with the existing
parser, and validate model actions against a closed set before touching
NPC state.

### D-4 Hold matrices and sockets are hardcoded per asset, not per bone
Evidence: `meshlet.cpp:5174-5184` comment explicitly says the grip frame
comes from "the knight's crudesword bind pose"; literals at `:5532-5534`;
grip shift `-0.125` at `:5541-5542`; shield mount three transforms at
`:5554-5556`; tool offset table at `:5577-5585`; hand grip centre literal
at `:4545`; joint lookup by hardcoded names (`rigged_model.cpp:416-421`;
`meshlet.cpp:5448-5449, 5527, 5551, 5674-5675`). Impact: any rig with
different bind pose or naming (all MakeHuman characters, horse, future
Mixamo clips) gets a wrong or missing grip; the tool offsets are tuned to
one mesh and break on replacement. This contradicts the project rule
"sockets: position + rotation + scale + grip offset through a single
socket transform ... no caller may hand-build a hold matrix".

### D-5 Animation timing and final pose are edited inside the render update
Evidence: `updateSkinnedBodies` (`meshlet.cpp:5187`) contains the whole
animation state machine: clip choice by string search (`~5383-5396`), roll
and jump clip remap with fractions (`:5160-5164, 5408-5434`), procedural
pose weights, then foot IK with `sandboxRaycast` per foot and per-frame
pose patching (`:5447-5515`). Impact: cannot be tested headlessly, cost
scales with visible NPCs inside the render step (tracker: skinning 1.3-1.9
ms for 3 instances), and "magic time fractions" are the same class of
tweak the 01:06 audit flagged (P5-3).

### D-6 Fracture = grid of shrunken copies, capped and silently truncated
Evidence: `computeFractureLayout` (`meshlet.cpp:12632-12682`) picks fixed
cell sizes per material, applies `density` (0.25..4) then shrinks cells
until `counts.x*counts.y*counts.z <= 64` (`:12669-12672`), `shrinkBase`
0.86-0.92 (`:12659-12664`). `spawnProceduralFractureChunks`
(`:14686-14799`) keeps cells whose centre is inside the body mesh
(`fracturePointInsideMesh`, `:14713`), creates a body using the shared
chunk asset scaled to the cell (`:14737-14739`), gives random velocity
and spin, and skips cells when `sandboxBodies_.size() >= 10000` (`:14735`)
without counting them. Impact: wall silhouette/UVs/interior are lost;
chunks are uniform blocks with 8-14% gaps (floating look); density
saturates at 64 chunks; cap overflow is invisible. Root cause of P2-1.

### D-7 Per-fragment point light loop with ray-traced shadows per light
Evidence: `shaders/point_lights.glsl:42,51` loop bound 64 (duplicated as
`kMaxPointLights` in `meshlet.cpp:65`), ray query inside the per-light loop
(`:84-92`), attenuation clamp `max(dist2, 0.60)` (`:106`). Impact: with
many lights the fragment shader cost is O(64) ray queries in the worst
case, not scalable to L3/L16; the clamp is an undocumented tuning value.

### D-8 Three JSON implementations, one of them a string search
Evidence: `asset_contract.cpp:29-270` (JsonValue/JsonParser),
`game_profile.cpp:11-130` (JVal/Parser), `llm_client.cpp:44-140`
(extractJsonString). Impact: divergent escape/number handling, more code
to audit, and the weakest one (LLM) is the one facing untrusted network
input.

### D-9 Private release signing key inside the repository; pack key in the binary
Evidence: `packaging/release_signing_key.pem` exists (122 bytes);
`tools/package_release.py:38-42` points `SIGNING_PRIV` at it by default;
`src/asset_pack.cpp:14-18` `kKey` and `tools/package_release.py:37`
`PACK_KEY` are the same 32-byte constant (`7a3f1c...2436`); README
documents that HMAC is obfuscation. Impact: anyone with the tree/binary
can sign updates and forge packs. Treat as a process defect, not a code
bug; see section 3 Phase 6 for the fix.

### D-10 Vertex compaction leaves out-of-range indices in place
Evidence: `src/scene.cpp:135-155`, line 143:
`if (idx >= verts.size()) continue;` - the invalid index is not removed or
remapped, so it remains in `indices` pointing past the compacted vertex
array. Impact: latent GPU out-of-bounds vertex fetch (robustness-dependent)
and wrong triangles on malformed glTF. Low severity today because cooked
assets are validated by the cook, but the cook does not check index range
either. Fix: drop invalid triangles (or clamp) and count them.

### D-11 GPU layout, binding and BRDF constants are not single-sourced
Evidence: `GpuInstance` declared in `meshlet.h:34-50`,
`shaders/visibility.vert.glsl:52-64` and `shaders/hybrid_common.glsl:83-95`;
`static_assert`s in C++ only check total size (`meshlet.h:50`,
`meshlet.cpp:74,80,120,127,175,203,227,251-253`), never field offsets and
never the GLSL side. Descriptor set 1 is created from 72 literal bindings
(`meshlet.cpp:584-673, 7996-8001`), 156 literal `binding = N` lines exist in
GLSL, and new features append literal numbers (68-70 RR guides, 71-73
bloom, 74 IES). BRDF helpers are duplicated in `pbr.frag.glsl:71-86`,
`resolve.frag.glsl:212-227`, `point_lights.glsl:25-39`, `brdf_lut.frag.glsl:41-46`.
Light count 64, IES 8x16x8, fracture cap 64 all appear as separate
literals in C++ and GLSL. Impact: one changed constant in one place is a
silent ABI mismatch until validation catches it (and Release validation is
off by default). Fix: generated binding/constant header or named constants
in both languages, with a build step comparing them.

### D-12 Catalog of smaller inconsistencies
- Budget numbers disagree: UI body cap 1536 (`main.cpp:12174`), renderer
  cap 10000 (`meshlet.cpp:64`), plan 1000 awake/8000 asleep, default
  `maxRubbleBodies = 128` (`meshlet.h:418`) clamped 8..9600 in
  `meshlet.cpp:11937`.
- `RenderSettings` and `WeatherSettings` both hold `sunAzimuth` (162, 248)
  and settings parsing copies one to the other (`main.cpp:553-556`).
- Usage text lists 88 of 199 flags; `--verify-mv`, `--npc-routines`,
  `--fixed-camera`, `--stream-orbit`, `--script-hotkeys`, `--undo-stress`
  etc. are undocumented (`main.cpp:17790`).
- 5.9 GB `assets_cache`, 4.7 GB `assets_src`, 26 GB `build`, 187 root log
  files (29 MB) are kept next to sources; CMake copies the full `assets_src`
  into the runtime dir on every target build (CMakeLists.txt:539-567).

## 5. Suboptimal engineering (debt, not defects)

### S-1 God objects and giant functions
- `main.cpp`: 17812 lines; `App` class ~16,100 lines, 257 methods; largest:
  `buildSandboxSceneData` 994, `dispatchScriptAction` 953,
  `runCommand` 876, `drawWorldControls` 713, `mainLoop` 630,
  `buildImGuiLauncher` 587, `run` 571; 896 `ImGui::` calls; 437 `printf`.
- `meshlet.cpp`: 16283 lines; `buildSandboxGeometry` 1863 lines,
  `recordFrame` 997 lines, `updateSkinnedBodies` 616 lines; 191 `printf`;
  114 public `sandbox*` methods on a renderer; ~542 private data members.
- `meshlet.h`: 1982 lines, `SandboxBody` 59 fields spanning rendering,
  physics, editor, lighting, destruction, fire, foliage and prefab state.
- `RenderSettings`: ~245 fields threaded through five code paths.

This is the single biggest cost multiplier: every feature touches the same
two files, which is also why concurrent agents collide (S-8).

### S-2 Test harness compiled into the shipping engine
- 199 CLI flags (`main.cpp`), 136 `strcmp(argv[i]...)` branches; unknown
  flag prints a stale usage and exits 1 (`main.cpp:17790-17792`).
- 15 test/audit methods (~1337 lines) plus a 953-line scenario dispatcher
  (91 tokens) inside `App`; 13 modules expose `selfTest` in production
  headers (25 references); 41 `PASS` print sites in `main.cpp`, 7 in
  `meshlet.cpp`.
- There is no build option to exclude the harness; Release exe used by
  test scenarios is the same product binary.
- Consequence: self-graded oracle (engine prints PASS), larger surface to
  validate, and tests cannot evolve independently.

### S-3 The scripted-test oracle
- `tools/run_scripted_test.py:24-34` default forbidden list is a real
  improvement, but matching is plain substring search over stdout logs
  (`:109-117`); there is no state inspection, no golden image (0 of 100),
  no numeric assertion, no exit-code contract beyond the engine's own
  return value.
- 100 scenarios: 88 at 640x360, 6 at 320x180, 1 at 480x270, 3 at
  1280x720, 2 at 3840x2160; 0 `golden`, 3 `expectRegex`, 0 `rejectRegex`,
  4 `requireValidation`; 32 include a `PASS` string printed by the engine;
  97 have screenshots checked only for existence, size and mean
  luma/std (>= 1.0 / >= 0.5 - a nearly black image passes).
- Pillow missing downgrades pixel checks to a warning (`:191-192`), so the
  same scenario can pass on one machine and fail on another.
- `tools/ci_check.py` (136 lines) runs every scenario serially and never runs
  the standalone test executables. Grep shows only `asset_pack_bounds_test`
  has a runner script (`tools/test_asset_pack_bounds.py`);
  `manifest_save_test`, `nav_grid_test`, `npc_reactions_test`, `foliage_test`,
  `ambience_audio_test`, `audio_mixer_test`, `light_meter_test` and
  `destruction_graph_test` have none. No time budget or sharding; a full run
  is hours and collides with the shared `build/tests` log directory.

### S-4 Build and packaging hygiene
- No `enable_testing()`/`add_test()` anywhere; standalone tests are manual
  targets and only one of them has a runner script (see S-3).
- `/W4 /permissive-` only on `vk_triangle` (CMakeLists.txt:569-572), no
  `/WX`, nothing on test targets; no sanitizers in any preset; Debug uses
  embedded PDB for sandbox reasons (fine) but no ASan/UBSan run exists.
- Optional dependencies silently optional: `if(TARGET NRD)` / `if(TARGET
  Jolt)` (CMakeLists.txt:417-422) - a missing library yields a build that
  compiles without the feature rather than a configure error.
- Shader `DEPENDS` omits the SHaRC headers (`SharcCommon.h`, `SharcGlsl.h`)
  (CMakeLists.txt:313-321); editing them does not rebuild SPIR-V.
- Orphan shaders `triangle.vert.glsl`/`triangle.frag.glsl` in `shaders/`
  are not in the build list.
- POST_BUILD copies `assets_src` (4.7 GB), `assets_cooked`, `projects`,
  `assets` into the runtime directory on every `vk_triangle` build/relink
  (CMakeLists.txt:539-567); `build/` is 26 GB.

### S-5 Configuration and CLI sprawl
- Settings are read in three ways simultaneously: `--optics k=v`,
  `--lighting k=v`, `--*-config` files, plus ~136 individual flags. One
  setting (e.g. `sunAzimuth`, `bloom`, `quality`, `fireBurnSeconds`)
  requires edits in `RenderSettings`, `WeatherSettings`, `applyOpticsSetting`
  (58 lines of key dispatch), `applyLightingSetting` (489 lines),
  `printLightingSettings` (96 lines), the optics/lighting GPU struct
  packing, the ImGui panel and the CLI loop.
- `applyOpticsSetting` (`main.cpp:308-366`) and `applyLightingSetting`
  (`:499-988`) each define their own `parseFloat`/`parseInt`/`parseBool`
  lambdas; duplicate aliases (`"qualityMode" || "quality"`, `"gradePreset"
  || "grade"`); `sunAzimuth` copied to two fields.

### S-6 Code duplication and scattered helpers
- Three JSON implementations (D-8); duplicated persistent-ID renumbering
  (`meshlet.cpp:3015-3027` vs `3504-3516`); duplicated BRDF (D-11);
  duplicated GPU structs (D-11); duplicated 64/8x16x8/64 constants;
  duplicated `GLM`/`PI` literals; 10 Blender import scripts each with their
  their own helper code; 70 files in `tools/` (mostly Python), many of
  them one-off audits
  (`horse_*_audit.py`, `*_probe.py`) with no shared library or tests.

### S-7 Process, concurrency, version control
- No git repository in the tree (`git status`: not a git repository) while
  `.gitignore` exists. No history, bisect, blame, or agent isolation.
- Tracker itself documents concurrent agents sharing one tree and binary;
  the 01:06 audit records evidence contamination (taskkill of Debug runs,
  mid-edit pipeline layout errors, "retried when the parallel agent held
  vk_triangle.exe"). During this audit, `main.cpp` was rewritten at 07:42
  and new headers/CMake edits landed at 07:44-07:47.
- This directly contradicts `.rules` (do not terminate a user-launched
  engine window; keep the build green; isolated agents). Root fix is
  process: git init, one worktree per agent, disjoint file ownership, one
  build/log directory per agent, build hash/timestamp in logs.

### S-8 Documentation sprawl and drift
- 24 root markdown files, several of which are status documents
  (`BACKLOG_STATUS`, `TODO`, `ROADMAP`, `PRODUCTION_STATUS`,
  `PROJECT_CONTEXT`, `CAPABILITIES`, `ACCEPTANCE_MATRIX`,
  `MASTER_PRODUCTION_PLAN`, `STABILIZATION_PASS`, `ISSUES`, `DIAGNOSIS`,
  `PHASE0/2_DECISIONS`, `SLICE*_REPORT`, plus new `GRAPHICS_ULTRA_4K_RESEARCH`),
  and 187 log files in the root.
- `MASTER_PLAN` Backlog rows are already stale relative to `BACKLOG_STATUS`
  (E24 says Open in the plan table at line 1324 while the tracker says DONE
  2026-12-25; L6a line 1342 says "follow-up L6a2 open" while L6a2 line 1343
  says done; E12/E22 wording differs). X-4 closed the 01:06 contradictions,
  but the duplication that produces them remains.

## 6. What needs doing - ordered work list mapped to phases

Priority 0 - unblock trustworthy measurement (Phase 0/1):
1. Initialise git; one worktree per session; forbid shared `build/tests`
   log paths between agents; stamp every log with build hash.
2. Teach `run_scripted_test.py` numeric assertions (avg/p95/max ms, counts,
   dot products, base-height errors) and require >= 1280x720 for visual
   evidence rows; make Pillow a hard requirement, not a warning.
3. Register standalone tests with CTest and run them from `ci_check.py`;
   add a fast (`--smoke`) CI profile and a nightly full profile; wire
   `quality_benchmark.py` in.
4. Fix the manifest oracle: either hash the serialised JSON or include
   `persistentId`, `customName`, `locked`, `damage`, `health`,
   `lightExtinguished`; validate `"version"` in the loader; add checksum.

Priority 1 - close Phase 2 visual/performance gate (Phase 2):
5. Replace grid-of-shrunken-copies with mesh-derived fragments (or
   pre-fractured material-correct pieces with interior faces); remove the
   64-cell density saturation; count/limit cap overflows; deterministic
   unseeded fracture for captures.
6. Enforce PERF-4K-Q / PERF-4K-N / PERF-BREAK rows with thresholds; record
   PERF-EDIT (500 bodies) and low-quality grounding capture; re-run 4K after
   lights/bloom/RR changes.

Priority 2 - engineer the architecture before Phase 3-5 grows further:
7. Split `App` (editor UI, script harness) and `MeshletRenderer` (world
   model, editor ops, physics, rendering) into modules; put test-only code
   behind a build option; generate or single-source GPU layouts, binding
   numbers, light/IES/fracture caps and BRDF helpers.
8. Introduce a socket table (per rig/bone/attachment) and delete the
   hardcoded grip matrices/offsets; move animation state machine, events
   and foot IK out of the render update into testable modules with
   joint-flip/mount-forward/socket assertions.
9. Unify settings and CLI: one schema, one parser, generated help; make
   the 111 undocumented flags visible or remove them.

Priority 3 - finish open phase items:
10. Phase 3: finish/reconcile E12 (IES is in code, tracker still Partly),
    E13 paint/stronger pieces, E17/E20/E21/E22 statuses, PERF-EDIT.
11. Phase 4: L2e error metric + temporal + non-NVIDIA fallback test;
    clustered light culling before L3; L4b 4K set; L5b storm perf; L6b
    cloth/rope; L7 nav span/rebuild.
12. Phase 5: combat LOS/multi-target + tests; L10 scripting/screens/saves;
    L12 floating bodies/swimming; L13b reactions; L18 real LLM path with
    closed action set, no mock-as-success.
13. Phase 6: move signing key to secret storage; separate pack integrity
    from obfuscation; P6-3 demo profile + large scenes; L15b streaming soak
    (512 m, 1 h); L16 fire spread/flood/snow/lightning/clouds; L17b frame
    generation; L18 embedded model/TTS.
14. Warnings as errors for new code; ASan/UBSan preset for the pure-logic
    modules; add SHaRC headers to shader DEPENDS; drop orphan shaders; stop
    copying 4.7 GB of `assets_src` on every build (copy on demand or via a
    separate packaging step); split `package_release.py`.

## 7. Evidence index (file:line, 07:40-08:00 snapshot)

| Area | File:line | What it shows |
| --- | --- | --- |
| Monolith | `src/main.cpp:1139, 17236` | `App` class starts; `main` starts (17812 total) |
| Monolith | `src/meshlet.cpp:1100, 3008, 9539, 5187` | 1863-line build; 997-line recordFrame; 616-line skinned update |
| Monolith | `src/meshlet.h:983-1057` | `SandboxBody` 59 mixed fields |
| Settings | `src/meshlet.h:203-481` | `RenderSettings` ~245 fields |
| Settings | `src/main.cpp:308-366, 499-988, 17790` | optics parser, lighting parser, stale usage |
| CLI | `src/main.cpp` (136 `strcmp(argv[i]`) | 199 flags, 88 documented |
| Script harness | `src/main.cpp:10891` (953 lines), `9748` (876 lines) | 91 tokens, 173-case switch with `default: break` |
| Test in product | `src/main.cpp:7219, 7778, 7935, 8443, 9276, 15822` | test/audit methods compiled in |
| Manifest | `src/asset_contract.cpp:583, 757-763, 788-952, 953-1088` | version written not read; weak read-back; partial hash |
| Undo oracle | `src/meshlet.cpp:13704-13805` | hash as only undo-stress check |
| Fracture | `src/meshlet.cpp:12632-12682, 14686-14799` | grid cap 64, shrink 0.86-0.92, silent cap skip |
| Sockets | `src/meshlet.cpp:5177-5184, 5532-5590, 5577` | literal grip axes, shield mount, tool offsets |
| Animation | `src/meshlet.cpp:5160-5164, 5383-5434, 5447-5515` | magic fractions, string clip keys, foot IK in render update |
| Point lights | `shaders/point_lights.glsl:42, 51, 84-92, 106` | 64-light loop, per-light ray query, `0.60` clamp |
| IES | `shaders/ies_lookup.glsl:12-14, 33-34`; `src/ies_profile.h:13-15` | duplicated limits; silent 1.0 fallback |
| Bindings/layouts | `src/meshlet.cpp:584-673, 7996-8001`; `meshlet.h:50`; `visibility.vert.glsl:52-64`; `hybrid_common.glsl:83-95` | literal bindings, duplicated structs, size-only asserts |
| BRDF copies | `pbr.frag.glsl:71-86`; `resolve.frag.glsl:212-227`; `point_lights.glsl:25-39`; `brdf_lut.frag.glsl:41-46` | four implementations |
| JSON copies | `asset_contract.cpp:29-270`; `game_profile.cpp:11-130`; `llm_client.cpp:44-140` | three JSON handlers |
| LLM mock | `llm_client.cpp:202-205, 249-251, 270-276`; `main.cpp:7328-7410, 16330-16351` | failure returns ok=true; mock action executed |
| Keys | `asset_pack.cpp:14-18`; `tools/package_release.py:37, 41-42`; `packaging/release_signing_key.pem` | embedded symmetric key; private key in tree |
| Compaction | `src/scene.cpp:135-155` | invalid index kept (`:143`) |
| Pass-through | `src/asset_pack.cpp:184-279` | bounds fix verified |
| Cook | `tools/cook_asset.py:229-330, 487-512` | sampled geometry validation |
| Runner | `tools/run_scripted_test.py:24-34, 47-48, 109-117, 191-192` | substring oracle, 640x360 default, Pillow warning |
| CI | `tools/ci_check.py:29-44, 109-126` | serial scenario-only gate |
| Benchmark | `tools/quality_benchmark.py:92` | threshold check exists but outside CI |
| Caps | `src/main.cpp:12174`; `src/meshlet.cpp:64`; `src/meshlet.h:418` | 1536 vs 10000 vs 128 |
| Build | `CMakeLists.txt:313-321, 417-422, 539-567, 569-572` | shader deps gap, optional deps, asset copy, warnings policy |
| Tracker | `BACKLOG_STATUS.md:8-26, 62-72, 96-108, 124-134` | remediation table, stale E rows, concurrent-agent notes |

## 8. Bottom line

The 2026-12-25 remediation fixed several real defects and the project is
building and producing captures. It has not fixed the property that makes
the tracker's "DONE" labels unreliable: the oracle is the engine's own log
text at 360p, and the product binary still contains the harness that
generates it. The hardest remaining work is not more features but (a) a
test/measurement layer that can fail on its own, (b) breaking the
`main.cpp`/`meshlet.cpp` god objects so features and parallel agents stop
colliding, (c) replacing the grid-of-copies fracture, per-asset hold
matrices and per-light ray-traced shadows at the points where the design
choices now block later phases, and (d) treating release signing and the
engine's pack key as secrets rather than source files.
