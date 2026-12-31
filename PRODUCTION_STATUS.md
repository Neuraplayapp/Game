# Production Status — vk_triangle

**Status date:** 2026-12-23
**Master tracker:** `STABILIZATION_PASS.md` (Phases 1-8 + Breakable World & Editor plan)
**Authoritative plan (2026-12-23):** `MASTER_PLAN_BREAKABLE_WORLD_AND_EDITOR.md` — breakable world/editor order supersedes older phases where they conflict; tasks also tracked in `TODO.md` Step 15. Language-model NPCs, speech/TTS, frame generation, 8K textures everywhere and boss are parked until Courtyard + Inn are done.
**Diagnosis / estimates / asset inventory:** `DIAGNOSIS.md`, `ASSETS_LIST.md`, `CAPABILITIES.md`
**Build:** `windows-x64-release` and `windows-x64-debug` both build cleanly.
**Overall:** Partial. Rendering/material/DLSS foundations are working and verified; world
content, playable 1st/3rd-person character, horse, combat, embedded LLM/TTS, audio and final
capture matrix are pending (see `STABILIZATION_PASS.md`).

---

## Latest verified work (2026-12-23 session)

### 1. Documentation synced
- `DIAGNOSIS.md` rewritten: root-cause diagnosis for the Streamline/DLSS issues, player
  1P/3P gap analysis and implementation plan, phase-by-phase effort estimates (~190-280 h
  remaining), full on-disk asset inventory with planned usage, and recent `Downloads`
  inventory including the 1.6 GB realistic rigged horse pack and new Mixamo FBX clips.
- `TODO.md` Step 12/14 and `STABILIZATION_PASS.md` updated with verified checkmarks.

### 2. DLSS / Streamline fix (verified)
- **Root causes fixed:**
  - Relative SDK hint / cwd-dependent search produced the misleading "Streamline SDK not
    found"; both runtime and legacy hook now search absolute exe-anchored locations
    (env -> exe dir -> exe dir ancestors -> repo `external/streamline/bin/x64`).
  - Debug build had no bundled Streamline DLLs; now built with
    `build/windows-x64-debug/streamline/`.
  - DLSS 5 probe looked for non-existent DLL names; now probes the real SDK plugin name
    `sl.dlss_nr.dll` and reports truthfully that it is not shipped in Streamline 2.14.16.
  - `privateData` device feature enabled (Streamline `sl.common` creates a private data
    slot); `TRANSFER_DST` added to DLSS-tagged images; `slFreeResources` wired on
    resize/scale-change/shutdown (fixes Streamline teardown crash after resize); BC mip copy
    extent clamped to actual mip dimensions (fixes pre-existing non-power-of-two BC7 VUID).
- **Real DLSS 4.5 Super Resolution render scaling implemented:**
  - `renderExtent_` decoupled from `outputExtent_`; exact render size queried from
    `slDLSSGetOptimalSettings` (presets mapped to `DLSSMode`; fallback ratios 0.67/0.58/0.50/0.33).
  - Scene targets, depth, motion vectors, resolve, GI, NRD, volumetric, composite at render
    extent; DLSS output, TAA history, rain buffer, viewmodel depth, tonemap, ImGui at output
    extent. Tonemap uses new UBO `screenOutput`.
  - Main creates depth at render extent and recreates depth + targets when the DLSS preset
    changes; camera jitter is forced ON while DLSS is active.
- **Measured results (Release, 3840x2160):**
  - Quality preset: internal 2560x1440 -> 3840x2160 (0.667x), `first evaluate ok`, GPU
    **15.587 ms/frame** vs **24.025 ms/frame** native DLAA (macro courtyard view, 4 frames).
  - Capture: `build/verify_dlss_quality_4k.png`; 1080p probe
    `build/verify_dlss_quality_probe.png` visually inspected (clean).
  - `--resize-test` with DLSS Quality: EXIT=0, scale updates 1280x720 (853x480) -> 960x540
    (640x360), `evaluate ok=8 errors=0`.
  - Debug validation ON smoke with DLSS Quality: **0 VUID / 0 Validation Error**.
- **Still pending in DLSS:** Ray Reconstruction (`sl.dlss_d`) selectable denoiser, Reflex
  (`sl.reflex`) and MFG (`sl.dlss_g`) toggles, interactive preset-change check,
  `--jitter off` override log check. DLSS 5 requires `sl.dlss_nr.dll` (not in SDK bundle).

### 2b. Mandatory visual fixes (verified 2026-12-23)
- Lantern volumetric scattering reduced ~75% (gain 6.0 -> 1.5, per-light in-scatter clamp 0.30);
  composite volumetric upsample now strictly rejects samples behind the pixel scene depth;
  tonemap applies a 0.012 black-point correction to remove lifted blacks.
- Stone kit per-instance UV hash removed (`pad2 = 0`); keep-facade plinth kerbs added (front,
  aligned door threshold, side walls, back wall).
- Mixamo->MakeHuman retarget uses rotation-only shortest-arc swing for spine/neck/head;
  `anim_library.glb` rebuilt (91 clips). Skinned characters lifted +0.06 m so boots rest
  on the cobbles.
- Character materials classified by name in `SceneLoader::materialSlot`: helmet/armour/sword
  metallic (0.88/0.36), tunic/pants matte (0.92), boots/leather 0.70, skin 0.55, hair 0.72,
  eyes 0.22, teeth 0.38; contact AO flag (`pad1 |= 4`) darkens ambient near the ground in
  the resolve shader.
- Verified in `build/verify_courtyard_macro_4k.png` (4K DLSS Quality 14.888 ms/frame);
  Debug validation ON with DLSS Quality: 0 VUID / 0 Validation Error; cobblestone UV scale
  unchanged.

### 3. Materials / courtyard (previous part of this pass, verified code + captures)
- 6-tier registry for all 41 Poly Haven 4K sets (Soil 7 / Rock 8 / Paving 11 / Masonry 8 /
  Roofing 6 / Timber 1) with porosity/wetness defaults; 6 missing height maps synthesized
  as BC4.
- Courtyard rework: undulating subdivided `cobble_slab`, kerbs, perimeter dressing, scan
  ground skirts sunk 0.18 m, stochastic dual-octave stonework, POM self-shadowing, crevice
  dirt/moss blending in `resolve.frag.glsl`.
- Breakable courtyard: 2-hit cobble slab (crack + chips -> pooled rubble 6-10 chunks +
  0.15 m SDF carve), rubble pool cap 128.
- 4K captures exist: `build/verify_courtyard_macro_4k.png`,
  `build/verify_courtyard_overview_4k.png` (visual review pending).
- PBR steel sword / aged oak shield stand-ins (mat 10/11).

### 4. Not done yet (explicit)
- Player first/third-person avatar, camera modes, input-driven locomotion/combat/climb,
  foot IK/head look-at/body masks: **not implemented** — currently only a scenario-driven
  placed skinned character exists. Tracked in `TODO.md` Step 13 and `STABILIZATION_PASS.md`
  Phase 4; plan and estimate in `DIAGNOSIS.md` Section 3.
- Skinned characters excluded from TLAS (`noTlas`): no RT shadows/bounce from characters yet
  (Phase 1.2 pending).
- Remaining DLSS phases (RR/Reflex/MFG), remaining destruction profiles, bloom/DoF/exposure
  post, streaming/LOD polish, Grand Castle world, keep interior/cellar, horse import/riding,
  combat + sparring AI, embedded llama.cpp Gemma-4 + dialogue mode, CPU TTS, spatial audio,
  routines, final 8 master captures and full validation matrix.

---

## Hardware baseline and gates
- RTX 5080 16 GB (driver 621.47, NGX 310.9.16, Streamline 2.14.16), Ryzen 7 7800X3D, 64 GB.
- Gates: 3840x2160, 60+ FPS (DLSS Quality 0.67x), 90+ FPS (DLSS-G), < 10.5 GB VRAM,
  0 engine Vulkan validation errors in `windows-x64-debug`.

## Useful commands
- Build Release: `cmake --build --preset windows-x64-release --target vk_triangle`
- Build Debug:   `cmake --build --preset windows-x64-debug --target vk_triangle`
- Configure:     `cmake --preset windows-x64-release -DVULKAN_SDK=C:/VulkanSDK/1.4.370.0`
- Kill app:      `taskkill //IM vk_triangle.exe //F`
- Headless run:  `vk_triangle.exe --scene sandbox --frames N --width W --height H --max-tex-size 4096 [--eye x,y,z --look x,y,z] [--optics dlssPreset=quality] [--resize-test] [--script-hotkeys "k@6,k@12"] [--screenshot out.png]`

## Historical notes (superseded)
- Earlier status statements that "Streamline SDK plugins are absent / DLSS is a detection
  hook only" are obsolete: Streamline 2.14.16 + NGX 310.9.16 are bundled and DLSS 4.5 SR
  render scaling is active as of 2026-12-23.
- Earlier mentions of missing `build/.../streamline` DLLs are fixed by the CMake POST_BUILD
  copy (both presets built and verified).
