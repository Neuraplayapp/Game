# Master Vertical Slice Pass — Execution Tracker (Phases 1–8, Witcher/Cyberpunk bar)

Hardware: RTX 5080 16 GB, Ryzen 7 7800X3D, 64 GB DDR5.
Gates: 3840x2160, 60+ FPS DLSS Quality (0.67x), < 10.5 GB VRAM, 0 engine Vulkan
validation errors in `windows-x64-debug`.
Legend: `[ ]` open · `[~]` in progress · `[x]` done/verified · `[!]` blocked.
Update after every step; record evidence (logs, screenshots, timings).

## Reference
- Build Release: `cmake --build --preset windows-x64-release --target vk_triangle`
- Build Debug:   `cmake --build --preset windows-x64-debug --target vk_triangle`
- Configure:     `cmake --preset windows-x64-release -DVULKAN_SDK=C:/VulkanSDK/1.4.370.0`
- Kill app:      `taskkill //IM vk_triangle.exe //F`
- Headless: `vk_triangle.exe --scene sandbox --frames N --width W --height H --max-tex-size 4096 [--eye x,y,z --look x,y,z] [--tool name] [--populate-world on] [--weather rain] [--optics k=v,...] [--script-hotkeys "k@f,..."] [--screenshot out.png]`

## Already done (earlier sessions / this pass so far)
- [x] Rigged 8 MakeHuman humanoids + 5 animals + 91-clip `anim_library.glb`; scenario runner (duel/brawl/sit/jump/emote/archer), hotkeys g/l/i/o/p/c/q/h.
- [x] Streamline 2.14.16 + NGX 310.9.16 manual-hook DLSS SR at DLAA (`evaluate ok=60 errors=0`), DLLs copied to `<exe>/streamline`, 3 real root-cause fixes (export name, abs path, projectId).
- [x] Hotbar digit mapping fix in `dispatchHotkeyChar`; all slots 1-9/0 verified headless; viewmodel mesh resolution verified for all 4 tools (`build/p1_vm_*.png`).
- [x] Phase 0 asset audit (eastnor 437k tris, mar_saba 855k, st_giles 2.8M, half_timbered 1.8M, 24 sliced chunks ~22-24k tris, kit 11 pcs, 41 textures, Blender 5.3 present, LM Studio offline).
- [x] 6-tier texture registry in `asset_contract.{h,cpp}` (Soil 7 / Rock 8 / Paving 11 / Masonry 8 / Roofing 6 / Timber 1), set on terrain/kit materials; tier log.
- [x] PBR sword/shield (steel mat 10 / oak mat 11); kit pad3 porosity wired into `resolve.frag.glsl` wetness; POM defaults 0.048 / 16-24 layers / fade 10-25 / shadow 16 / derive fallback on.
- [x] Undulating subdivided `cobble_slab` (+-5.8 cm windowed), `stone_kerb` piece, expanded courtyard x[-7..5] z[0..8], border kerbs, perimeter dressing (moss rocks/grass/dandelion/bark), scan sink 0.18 m, synthesized BC4 heights for sets lacking height.jpg (6 sets).
- [x] Breakable courtyard tiles: 2-hit cobble slab (crack decal + 5 chips -> pooled cobble rubble 6-10 chunks + 0.15 m SDF CarveSphere), rubble cap 128.
- [~] Low-angle test render `build/courtyard_low_test.png`: POM relief/undulation/curbs visible; pending seam fix (stone kit per-instance UV hash `pad2=2` still on; cobble hash off) + 4K captures review + debug validation.
- [~] DLSS/Streamline diagnosis (details in `DIAGNOSIS.md` Section 2): "SDK not found" = relative path hint + missing `build/windows-x64-debug/streamline` DLL copy + legacy hook status printed under runtime status; DLSS 4.5 (Streamline 2.14.16/NGX 310.9.16) works at native DLAA only; quality/balanced/performance/ultra presets still dispatch `eDLAA`; RR/FG/Reflex unwired; DLSS 5 plugin `sl.dlss_nr.dll` not shipped in this SDK bundle (enum `kFeatureDLSS_NR=1004` exists; old probe looked for wrong DLL names).
- [x] Asset inventory + recent Downloads audit written to `DIAGNOSIS.md` Section 5 (includes the 1.6 GB `realistic-horse-*.zip` with 454-joint GLB + 4 FBX clips, new Climbing*/Torch*/Door*/combat FBX clips, Longbow and Sword&Shield packs already imported).

---

## Sprint 1 — Mandatory fixes (latest user request; do NOT change cobblestone UV scale)
- [x] 1. Lantern volumetric scattering: `volumetric.comp.glsl` point-light gain 6.0 -> 1.5 (~75% reduction) + per-light in-scatter clamp 0.30; `composite.comp.glsl` strict scene-depth rejection (`zt > zc + max(0.03*zc, 0.08)` skipped) + vol clamp; lifted blacks fixed in `tonemap.frag.glsl` (0.012 black-point removal after AgX/LUT). Verified in `build/verify_courtyard_macro_4k.png` (lantern halo gone, deeper blacks).
- [x] 2. Stone seams: stone kit material `pad2 = 0` (continuous world-aligned UVs); added keep-facade plinth kerbs (front x=-6, aligned door threshold x=-4, side walls x=-7.08/-2.92, back wall z=-4.08). Visual check: wall seams gone and plinth transition visible in macro capture.
- [x] 3. Retargeting + grounding: `tools/retarget_mixamo_to_mh.py` now uses rotation-only shortest-arc swing for `spine_01/02/03`, `neck_01`, `head` (no location/scale keys); rebuilt `anim_library.glb` (91 clips, 16.0 MB). Skinned bodies lifted +0.06 m (`0.06 - boundsMin.y`) so boots rest on cobbles. Verified in macro capture (boots planted, neck normal).
- [x] 4. Character PBR audit: `SceneLoader::materialSlot` classifies untextured-MR character materials by name (helmet/armor/sword -> metallic 0.88 / rough 0.36; tunic/pants -> rough 0.92; boots/leather -> 0.70; skin 0.55; hair 0.72; eyes 0.22; teeth 0.38) and sets `pad1 |= 4`; `resolve.frag.glsl` contact AO darkens ambient near ground (0.35 -> 1 over 0.55 m). Verified in macro capture: metallic helmet sheen, matte cloth tunic, grounded boots.
- [x] Regression: Release 4K DLSS Quality 14.888 ms/frame (macro view; overview view refreshed 13.665 ms/frame, `build/verify_courtyard_macro_4k.png` + `build/verify_courtyard_overview_4k.png`); Debug validation ON smoke with DLSS Quality 0 VUID / 0 Validation Error; cobblestone UV scale untouched.

## Modular replaceable armor system (user request, added — not started)
Goal: shared skeleton + swappable skinned sub-meshes, keeping ONE batched BLAS refit per character.
- [ ] 1. Refactor `SkinnedInstance` into a shared `CharacterRig` (owns ozz skeleton, animation state machine, IK, single `skinMatrices` palette) + array of `ArmorSlot` (`BaseBody`, `Head`, `Torso`, `Arms`, `Legs`, `Boots`, `Cloak`).
- [ ] 2. Load-time joint-name remapper (`jointRemap[localJoint] -> canonicalOzzJoint`) so any modular `.glb` rigged to the same base skeleton reads directly from `CharacterRig::skinMatrices`.
- [ ] 3. Support `hideBodyMask` in armor `.meta.json` so equipped armor hides underlying body/hair sub-meshes (prevents clipping during combat).
- [ ] 4. Pack all active `ArmorSlot` sub-meshes per character into one contiguous skinned vertex/index buffer with per-slot material/draw ranges: normal frames CPU-skin active slots from shared `skinMatrices` and run ONE in-frame `recordBlasUpdate` (`MODE_UPDATE_KHR`) per character; on `equipArmor()` / `unequipArmor()` re-pack the character buffer and trigger ONE full BLAS rebuild (`MODE_BUILD_KHR`) that frame.
- [ ] 5. Add Equipment swap section to the `Esc` UI and `--equip slot=asset` CLI flag for headless verification; verify 0 Vulkan validation errors in `windows-x64-debug` when hot-swapping armor pieces mid-animation.

## Resume point (next session)
- Finished & verified: docs sync, cleanup (streamline zips, LM Studio prune ~2.4 GB C: + ~158 GB D:,
  Gemma GGUF kept), DLSS 4.5 SR render scaling + preset switch + jitter override + resize test +
  Debug 0 VUID, stone pad2=0 + plinth kerbs, four mandatory visual fixes (lantern fog clamp/depth
  reject, tonemap black point, rotation-only spine/neck/head retarget, foot lift, character PBR +
  contact AO), 4K macro/overview recaptured (14.888 / 13.665 ms DLSS Quality).
- Next in order: (1) Phase 1.2 batched in-frame skinned BLAS refit (`AccelStructManager::recordBlasUpdate`
  with ALLOW_UPDATE + UPDATE mode, persistent scratch, remove `noTlas`, 80 m cull, TLAS recorded in
  frame cmd; verify 0 VUID + <1.0 ms 4K); (2) Phase 4 player 1P/3P avatar, T/V rebind, orbit boom,
  FP arms, state machine, climbing; (3) Phase 4 horse import via Blender 5.3 headless + mount/ride;
  (4) Phase 5 combat/sparks/parry/combat director; (5) remaining DLSS RR/Reflex/MFG; then Phases 3/6/7/8.
  Open Sprint 1 items are the large Phase 1.2/4/5 features above; do not start llama.cpp/TTS/audio yet.

---

## Phase 1 — Cyberpunk-Tier Rendering & Global 4K Material Refinement
### 1.1 DLSS 4.5 SR upscaling, RR, FG
- [x] Diagnose SDK-not-found + DLSS 4.5/5 mismatch (see `DIAGNOSIS.md` 2): exe-anchored absolute SDK discovery (works from any cwd), Debug DLL copy verified (`build/windows-x64-debug/streamline`), single authoritative status, correct `sl.dlss_nr.dll` probe, DLSS 5 feature request only when plugin present.
- [x] Decoupled `renderExtent_` (DLSSMode per preset) vs `swapchainExtent_`; exact render size via `slDLSSGetOptimalSettings` (fallback ratios 0.67/0.58/0.50/0.33); depth created at render extent; targets split render vs output (`taaOut`/`taaHistory`/`rainHdr`/`viewmodelDepth` output); UBO `screen` (render) + `screenOutput` (output, used by `tonemap.frag.glsl`); device `privateData` feature enabled (Streamline); `slFreeResources` wired on resize/scale-change/shutdown (fixes SL teardown crash after resize).
- [x] Verified: `[dlss] render scale: 2560x1440 -> 3840x2160 (quality, 0.667x)`, `first evaluate ok ... quality`, 4K GPU 15.587 ms/frame vs 24.025 ms native DLAA; `--resize-test` with DLSS Quality EXIT=0, `evaluate ok=8 errors=0`; Debug validation ON with DLSS Quality 0 VUID (smoke 640x360).
- [ ] Force jitter override: implemented (`camera jitter forced ON while DLSS is active` log); verify with `--jitter off`.
- [ ] Recreate targets on preset change: implemented in main loop (extent-change detection + `recreateRenderTargetsForScale`); needs interactive visual check.
- [ ] DLSS Ray Reconstruction (`sl.dlss_d`) selectable denoiser replacing NRD (wet cobbles/armor/foliage speculars) - DLL present, not wired yet.
- [ ] Optional Reflex (`sl.reflex`) + Frame Generation (`sl.dlss_g`) toggle after render-scale verified (90+ FPS goal).
- [ ] DLSS 5: feature request path reserved (`kFeatureDLSS_NR` requested only if `sl.dlss_nr.dll` exists); UI truthfully states plugin not shipped in Streamline 2.14.16.

### 1.2 Skinned characters, doors, rubble in RT
- [x] Batched in-frame skinned BLAS refit landed: `AccelStructManager::recordBlasUpdate` (persistent scratch, ALLOW_UPDATE + MODE_UPDATE, no immediateSubmit/queue wait) + `recordTlasUpdate` (persistent mapped staging, AS_BUILD_WRITE->AS_BUILD_READ + visibility barriers), called from `recordFrame` after skinning; skinned bodies removed from `noTlas` with 80 m TLAS cull; updatable BLAS for skinned meshes created at init/runtime spawn. Verified: `tlasBuilds=4` in-frame, Release+Debug build clean, Debug validation ON smoke `g@2,l@3` DLSS Quality 0 VUID / 0 Validation Error; 4K DLSS Quality macro 15.259 ms/frame vs 14.888 ms pre-refit (~0.37 ms overhead, within <1.0 ms budget), `tlasInstances=189` including skinned.
- [ ] TLAS transform updates for hinged doors + pooled rubble chunks; grounded RT shadows + GI bounce.

### 1.3 Global 41-texture 6-tier PBR/POM/wetness + destruction profiles
- [x] Tier registry data + tier log + pad3 porosity + 6 synthesized heights.
- [ ] Fix tier fallback override bug (only apply fallback when table misses) -> verify Soil=7/Paving=11/Masonry=8.
- [ ] Tier destruction profiles: Tier 3/4 2-hit crack->rubble (cobble done; masonry generic path needs material-matched chunks), Tier 5 roof tiles shatter, Tier 6 timber splinter particles + wood shards, Tier 2 pickaxe-carvable rock.
- [ ] OpenGL green-channel audit across all 41 BC5 normals (flip if inverted vs sun); ground skirts of scans sunk (done 0.18 m for scan_*).
- [ ] Cinematic post: physical HDR bloom (sparks/lanterns/sun rim), local eye-adaptation (sunlit courtyard -> dark cellar), depth-aware separable bokeh DoF, weather-synced exposure + LUT grading for all 4 HDRI presets.

## Phase 2 — Streaming, Memory, Input/UI Stabilization
- [ ] Metadata-only boot + unload-unused release for packs/scans; LOD0-LOD3 chains for heavy flora/rocks/scans; horizon_ring blend into HDRI horizon fog.
- [~] Hotbar/cursor/viewmodel verification (code + headless done; interactive check pending).
- [ ] Disk cleanup: delete `external/streamline-sdk.zip` + `external/streamline-src` (~460 MB).

## Phase 3 — Living Medieval World (Grand Castle, Furnished Keep, Wine Cellar)
- [x] Asset audit (Phase 0), sunken scan ground skirts, courtyard POM + curbs + dressing, breakable cobble.
- [ ] Grand Castle outer curtain walls/towers/gatehouse skyline + village backdrop from verified scans (`eastnor_castle`, `half_timbered_pack_1`, sliced chunks) + kit.
- [ ] Scenic spawn on `stone_pathway` overlook framing castle: trees, alpha grass, mossy boulders, deer, saddled 4K realistic horse ready to ride through gatehouse.
- [ ] Courtyard forge (`townsman_blacksmith`), sparring ring (`viking_warrior`), chicken/rooster flocks, hitching post, lantern posts.
- [ ] Interactive hinged doors (`aged_oak` + iron trim) in every `stone_wall_door` frame; `E` within 2.2 m plays `openDoor`, swings door + Jolt collider 90 deg, TLAS updated.
- [ ] Furnished banquet hall: oak table, stools, banquet scans, candleholders/goblets/bowl/bananas, chests, barrels, lanterns.
- [ ] Climbable aged_oak ladders: Wine Cellar <-> Great Hall <-> Battlements (+ watchtower).
- [ ] Vaulted subterranean Wine Cellar via SDF subtraction: `dark_brick_wall`/`ashlar_stone`, `cobblestone_floor_04`, destructible barrel racks, chests, flickering lanterns, rats; raw earthen rear alcove with propped spade+pickaxe; diggable escape tunnel under courtyard walls.
- [ ] Global material-aware destruction: radial crack mask Hit 1 (material-matched chips/splinters), Hit 2 shatter into pooled dynamic rubble (max 128, TLAS-updated) using piece PBR material; exposed SDF soil under broken cobbles (done for cobble).

## Phase 4 — Playable 1st/3rd Person Character, IK, Climbing, 4K Horse Riding
- [~] Dedicated player skinned avatar from `playerModel` (default `knight_templar`, excluded from NPC/LLM): renderer-owned `SkinnedInstance` with `isPlayer`, spawned in `buildSandboxGeometry` at (-2.6, ground, 4.4) facing the keep, `meshlet_.setPlayerState(pos, yaw, speed, grounded)` syncs body transform (with +0.06 foot lift), idle/walk/run clip selection from speed; verifed `[player] rigged avatar 'knight_templar' spawned`, 4K capture `build/verify_3p_player_4k.png` (13.035 ms DLSS Quality). Launcher idle preview still pending.
- [~] Third-person over-shoulder orbit: mouse yaw/pitch, wheel zoom 1.5-5.0 m (`cameraDistance_`), 0.35 m shoulder offset, terrain/SDF collision boom (6-step ground check + min height), cameraMode persisted in `assets/optics.cfg` (`third` default); `V` toggles first/third (logs `[camera] view -> ...`), fly/walk moved to `T`, LLM chat moved to `Y`; HUD/World controls labels updated. First-person currently hides the avatar body (parks it) and keeps the tool viewmodel; rigged FP arms in viewmodel pass still pending.
- [x] Tool/sword/shield attach to player `hand_r`/`hand_l`: player sword/shield SandboxBody gear slots created at spawn, follow `hand_r`/`hand_l` via `rigBoneModelMatrix` using the player body transform; `H` toggles player equipment in walk mode (`[player] sword equipped`/`sheathed`, NPC toggle kept in fly mode); sword grip now includes a +90 deg local Y rotation so the blade points forward/outward instead of clipping across the torso (verified in `build/probe_sword.png`); 4K `build/sprint1_3p_player_rt_4k.png` refreshed (15.464 ms DLSS Quality, player back view with forward-held sword + round shield, grounded on cobbles, skinned TLAS).
- [ ] Player locomotion state machine extras: jump/fall/roll/getup, crouch, foot IK, head look-at, crossfade tuning (0.15-0.25 s).
- [ ] Climbing state (ladder/ledge) + retargeted climbing clips.
- [ ] Horse import/riding (below).
- [ ] Dedicated player skinned avatar from `playerModel` (default `knight_templar`, 8 choices, launcher idle preview), excluded from NPC/LLM.
- [ ] Third-person over-shoulder orbit (zoom 1.5-5.0 m, shoulder offset, Jolt/terrain collision boom); tool/sword/shield on `hand_r`/`hand_l`.
- [ ] First-person: head/torso culled, rigged arms + weapons in viewmodel depth pass (no wall clip).
- [ ] `V` toggle persisted in `optics.cfg` (`cameraMode`).
- [ ] Retarget remaining clips (Start/Climbing Ladder, Climbing, Climbing A Rope, Climbing To Top, Standing Torch*, Open Door*, Opening*, Walking/Running/Jump/Falling To Roll/Stand To Roll/Crouch To Stand/Old Man Idle/Taunt/Hook Punch/Sheathing Sword/Punching Bag/Shooting Arrow/Reaction/etc. - see Downloads table in `DIAGNOSIS.md` 5.8) into `assets_src/rigged/anim_library.glb`.
- [ ] ozz-style animation realism: 0.15-0.25 s crossfades, upper/lower body masks, 2-bone foot IK + pelvis adjust on slopes/cobbles/stairs, subtle head LookAt.
- [ ] Climbing: Space/E latch ladder/ledge (slope > 65 deg, raycast < 0.9 m), W/S climb, mantle top lip, C/Ctrl drop -> fall/roll.
- [x] Horse import (Blender 5.3 headless, merge 4 FBX clips, 30-40k tris, alpha MASK mane/tail, BC7/BC5/BC4) -> `assets_src/rigged/horse_realistic/horse_realistic.glb`; replace old horse. Landed: `tools/import_horse.py` extracts only `glb_files.zip` + `fbx_files.zip` (temp dir removed after export), normalizes height 6.69 m -> 1.85 m, keeps eyes/teeth protected, 21.5k tris total, 454-joint rig with 4 clips (`horse_idle`, `horse_eat`, `horse_walk`, `horse_run`, retargeted as world-delta from each clip's first frame so frame 0 == GLB rest pose), `Hairs` material patched to `alphaMode: MASK` (0.4), meta maps animIdle/Walk/Run/Eat; engine loads `joints=454 clips=4 animal=1 idle=0 walk=2 run=3 eat=1`, rigged texture cap raised to 4096, worldgen fauna prefers `horse_realistic` over legacy `horse`; showcase horse spawned at (1.6, 5.2), verified `build/probe_horse_scene.png`. Mount/ride landed in code (needs interactive verification): `meshlet_.setHorseState(pos, yaw, speed)` drives horse body + clip selection (`walk` >0.15 m/s, `run` >4.0 m/s, else idle/eat), walk-mode `E` within 2.5 m toggles mount/dismount, mounted controls W/S throttle (3.2 / 7.5 gallop Shift), A/D steer, rider seated at saddle offset (sit/crouchIdle clip), 3P mounted orbit 3.5-6.0 m or 1P over-neck view via V, dismount 1.2 m side offset onto terrain. Release build clean; interactive test pending.
- [ ] Mount/ride: E/F within 2.5 m, seated rider on saddle bone, horse Jolt controller (W/S pace, A/D steer, Shift gallop, Space jump, slope pitch); V toggles 3P 3.5-6 m / 1P neck-eye with gallop bob; dismount 1.5 m side raycast.

## Phase 5 — Witcher Melee Combat, Sparks, Parrying, Combat AI
- [~] Player combat input landed: walk-mode LMB `doPlayerAttack()` chains `slash1..slash5` (armed) or `punch1..punch3` (unarmed) via `playerPlayClip` (one-shot lock timer); RMB hold sets `setPlayerBlocking(true)` -> `swordBlockIdle` loop; F triggers `swordKick`; Alt triggers `roll` dodge clip; H already toggles sword/shield. Verified headless `[combat] player attack 'slash1'`, `slash2` (armed). Melee sweep, parry window/stagger, i-frames, sparks/clash light/hit-stop, and combat AI pending.
- [ ] H equip/unequip sword+shield (PBR steel/oak) or unarmed; LMB combo slash1..5 / punch1..3 with 2.2 m sweep at impact apex (Jolt impulse, NPC hit/reaction).
- [ ] RMB hold block clips; RMB timed parry (0.22 s) negates damage, staggers attacker 1.2 s; Alt/double-tap WASD dodge/roll 0.35 s i-frames; F swordKick guard-break.
- [ ] Sword-clash sparks: exact capsule contact point; 30-45 GPU velocity-stretched HDR spark streaks (3200-5500K) with gravity/drag/bounce; transient 0.12 s orange point light at clash; 0.07 s hit-stop + camera kick.
- [ ] 60 FPS combat director utility AI for viking_warrior + escalated NPCs: spacing (3.5-5.5 walk, 2.0-3.2 strafe/block), telegraphed 1-3 hit combos, kick vs turtle, punch brawl, stamina recovery; brawl yield < 15% HP -> fall/getup + yield line.

## Phase 6 — Baked-In Gemma-4 (llama.cpp), CPU TTS, Witcher Dialogue
- [ ] llama.cpp vendored via CMake (GGML_VULKAN=ON, examples/tests off), linked into exe.
- [ ] `assets_src/llm/gemma-4-4b-q4.gguf` auto-discovered from LM Studio cache / copied.
- [ ] Async worker (llama_model_load_from_file / llama_init_from_model / llama_decode), llmGpuLayers=0 default (UI slider), llmThreads=8, llmContextSize=4096, llmMaxTokens=160.
- [ ] GBNF grammar JSON `{speech, emotion, disposition_delta, escalation: calm|warn|brawl|duel|yield, action, target}`; token streaming + cancel.
- [ ] Dialogue Mode (E/T): alternating rule-of-thirds over-shoulder/medium two-shots, collision-checked, bokeh DoF; characters face each other; dark-slate bottom UI with quick replies + free text; conversation->fight escalation (brawl/duel, camera pull-back, spectator ring).
- [ ] `src/tts_client.{h,cpp}` + `tools/setup_local_tts.py` (Kokoro-82M ONNX / Piper ONNX into `assets_src/tts/`, CPU-only), per-archetype voices, async SDL2 audio, `ttsEnabled`, silent fallback.

## Phase 7 — Spatial Audio & Living World Cohesion
- [ ] 3D spatial audio (SDL2/miniaudio): tier-matched footsteps/hooves (soil/rock/cobble/wood), combat/destruction SFX (parry ring, whoosh, shield thud, punch, stone crack/shatter, dig scrape, door creak), weather wind/rain crossfade synced to 4 presets, interior low-pass/reverb attenuation.
- [ ] NPC/fauna routines from NavGrid velocity: blacksmith forge hammering, monk praying/wandering, noblewoman/steward hall talk, deer graze/flee, chickens peck, cellar rats scurry.

## Phase 8 — Final Verification Matrix & Docs
- [ ] `build/master_courtyard_horse_4k.png` (mounted horse + rider into courtyard, RT shadows)
- [ ] `build/master_pbr_pom_macro_4k.png` (low-angle cobbles + wall: POM relief/self-shadow/crevice dirt/zero tiling)
- [ ] `build/master_keep_banquet_4k.png` (furnished hall, open door god rays, lantern RT shadows, NPCs)
- [ ] `build/master_wine_cellar_dig_4k.png` (cellar + dug SDF tunnel)
- [ ] `build/master_ladder_climb_4k.png` (player mid-climb)
- [ ] `build/master_sword_clash_sparks_4k.png` (1P arms parry, HDR sparks, orange clash light, RT shadows)
- [ ] `build/master_dialogue_gemma_4k.png` (over-shoulder two-shot, bokeh, Gemma reply + TTS active)
- [ ] `build/master_dlss_quality_rain_4k.png` (DLSS Quality 0.67x Overcast Rain wet reflections, GPU ms vs DLAA)
- [ ] `--resize-test` clean with DLSS Quality; Debug validation 0 engine VUID (sandbox hotkeys + Sponza).
- [ ] `TODO.md`, `PRODUCTION_STATUS.md`, `DIAGNOSIS.md` synced with timings/VRAM/checkmarks.

## Progress log
- 2026-12-23: Tracker moved to Phase 1-8 master spec. Courtyard POM/undulation/curbs/breakable-cobble code landed and first low-angle capture checked; pending: tier fallback fix + stone-kit UV hash seam removal + 4K macro/overview captures review; then Phase 1 DLSS render-scale/TLAS refit, then world/character/combat/LLM/audio phases.
- 2026-12-23 (latest session): 4K capture files exist (`build/verify_courtyard_macro_4k.png`, `build/verify_courtyard_overview_4k.png`), not yet reviewed. `DIAGNOSIS.md` rewritten with full root-cause diagnosis (Streamline/DLSS), player 1P/3P gap analysis and plan, phase-by-phase estimates (approx 190-280 h remaining), full on-disk asset inventory with planned usage, and recent Downloads list including the realistic rigged horse pack. `TODO.md` Step 12/14 synced.
- 2026-12-23 (DLSS fix landed): exe-anchored SDK discovery both runtime+hook; Debug DLL copy built; `sl.dlss_nr.dll` probe; privateData feature enabled (VUID 0); `taaOut`/`composite`/`mvec` TRANSFER_DST; BC mip extent clamp; `slFreeResources` on resize/scale/shutdown (resize test EXIT=0, ok=8); real render scaling verified 2560x1440 -> 3840x2160 Quality 15.587 ms vs 24.025 ms native DLAA; runtime switch quality->dlaa verified via `--reload-at 150` (`[render] recreating targets ... 213x120 -> 320x180`, ok=500 errors=0); config precedence fixed (`lighting.cfg` duplicate DLSS keys removed); `--jitter off` override logged; streamline zips/old LM Studio files cleaned (~2.4 GB C:, ~158 GB D: models removed), keeping Gemma GGUF; stone kit `pad2 = 0`.
- 2026-12-23 (latest): Added four mandatory Sprint 1 visual fixes to this tracker (lantern fog clamp + depth occlusion + lifted blacks; stone plinth/curb seams; Mixamo retarget spine/neck/head rotation-only + foot-ground offset; character PBR metallic/matte audit + contact AO). Cobblestone UV scale is NOT to be changed.

---

# AUTHORITATIVE ADDITION — Breakable Photoreal World & Editor Master Plan (added 2026-12-23)

Source plan: `MASTER_PLAN_BREAKABLE_WORLD_AND_EDITOR.md` (copied from Downloads
`vk_triangle master plan a breakable photoreal world and its editor.md`).
This plan supersedes the ordering of Phases 1-8 below where they conflict. The guiding rule:
make ONE wall, ONE roof and ONE barrel break perfectly and survive save/load, then scale to
every asset. Anything within player reach is solid and breakable; anything not solid is a
distant view. Every edit goes through one command system. Nothing ships without cook v1.
**Parked until Courtyard + Inn are done:** language-model NPCs, speech/TTS, frame generation,
8K textures everywhere, boss. Full details/targets/risks/decisions live in the copied plan and
`CAPABILITIES.md` (gap audit); open tasks also added as Step 15 in `TODO.md`.

## Plan targets (adjust after Phase 0 baseline)
- [ ] 60 fps / 16.6 ms courtyard; no frame > 25 ms while a wall breaks
- [ ] Debris: 1,000 awake + 8,000 asleep; damage identical after save/load
- [ ] Editor undo >= 500 steps; longest freeze <= 100 ms any map size; crash loss <= 60 s
- [ ] Peak graphics memory 13 GB / 3 GB spare

## Phase 0 — Repair and measure
- [x] Scripted test runner: `tools/run_scripted_test.py` + `tools/tests/walk_terrain_carve.json` (loads scene, recorded inputs, capture, assertions, pass/fail exit)
- [x] Baseline frame time/memory/load for 64/256/512 m maps -> `build/baseline_metrics.md` (64m 30.6s wall, 2.885 ms GPU, 408.39 MiB tex VRAM, 29/48 chunks; 256m 30.3s, 3.098 ms, 128/192 chunks; 512m 30.4s, 3.085 ms, 128/192 chunks)
- [x] Failing Walk-mode terrain carve test then fix routing: `applyTerrainToolAtCrosshair` helper, pending swing action distinguishes terrain vs pickaxe; scenario PASS 27.2 s
- [~] Named input contexts (`InputContext` enum Launcher/Menu/Chat/Build/Terrain/Walk/Mounted), modifier-first Ctrl+Z/Y + Alt fixes, generated binding-table help; full SDL event switch refactor pending
- [~] Conflicts: Ctrl+Z/Y swallowed from fly descend, Alt cursor only in Build, Alt dodge in Walk; E horse mount works, E door target waits for doors
- [x] Scan `D:\ASSETS` + `assets_src/` into metadata table -> `ASSETS_METADATA.md` + `assets_metadata.json` (838 rows; solid/open pending cook v1)
- [x] Delete 14 unfinished `.crdownload` files from `D:\ASSETS`
- [x] Decisions recorded in `PHASE0_DECISIONS.md` (RTX 5080 16 GB target, plain Vulkan RT fallback, fantasy medieval with out-of-period props excluded, cooked assets/IDs only)
- [~] Gate: failing terrain test now passes, baseline recorded, help generated from bindings; remaining = full context dispatch + shared interaction prompt

## Phase 1 — Foundations
- [x] Stable 64-bit object IDs surviving save/load: `SandboxBody.persistentId` + manifest `id` string; 136 IDs saved in round-trip manifest, hash `2584c64b18b024d4` identical on load (undo/command integration pending)
- [x] Command system: unified `EditorCommand` history covers CSG, Place, Delete, Transform; continuous transforms merge; F6 writes `<save>.commands.json`; UI/hotkeys/script share `sandboxUndo`/`sandboxRedo`. Verified terrain undo/redo, place/delete/undo/redo, command log, and 500 mixed edits undo byte-for-byte (`--undo-stress 500`: pushed=500 undone=500 hash0=hash1=`1036dd1e8fc6bddb`, PASS); placement horizon-ring blocker fixed
- [~] Versioned scene format v2: manifest version 2; temp-file save + verify + swap, 60 s rotating autosave (`build/autosave/`, 10 slots), per-instance damage/health/light-extinguished persistence, and per-scene environment persistence (skyPath/sun/wetness/rain/puddles/clouds/fog, applied on load: `[scene] applied saved environment ...`) landed; still pending project-folder sections/fracture damage state/recovery prompt/binds split
- [~] Background jobs: `JobSystem` (`src/job_system.{h,cpp}`) with worker thread, progress/cancel/done status wired into CMake; manifest autosave snapshot now written asynchronously by worker. Pending worldgen/asset/texture/collision/nav jobs, progress UI, old-world swap, Jolt prepared bodies
- [~] Breakable asset cook v1: `tools/cook_asset.py` emits `assets_cooked/vkasset/<id>.vkasset/asset.json` (normalize bounds/units, validate edge-manifold solidity/UVs/missing textures, element split, existing shard discovery + approx AABB bond graph, licence/source/runtime metadata). Cooked `wine_barrel_01` (10820 tris, 8 shards, 28 bonds) + `folding_wooden_stool` (6324 tris, 6 shards, 11 bonds); pending uncut fracture generation, wall/beam/roof cooks, strict failure blocking, runtime consumption/meshlets/LOD/collision/RT/thumbnail
- [~] Move input/editor/save out of `src/main.cpp`: extracted `src/input_context.{h,cpp}` and `src/job_system.{h,cpp}`; editor/save/autosave orchestration and full event dispatch still in main.cpp
- [~] Gate: 500 random edits undo byte-for-byte PASS (`--undo-stress 500` hash identical); 60 s atomic autosave + background worker landed (timed crash test pending); metadata table 838 rows; 512 m load no freeze > 100 ms still blocked by synchronous startup

## Phase 2 — Prove destruction in the test yard (decision point)
- [~] Cook 11-piece medieval kit + `wine_barrel_01` + `folding_wooden_stool` shards first (barrel + stool cooked; kit/wall/beam/roof pending)
- [~] Hit pipeline: barrel/stool final hits swap to pre-cut shard sets (8/6) as dynamic Jolt bodies with stored recenter offsets, radial velocities, chips and impulse; medieval kit pieces fracture into material-matched chunk grids (point-in-mesh occupancy, world-scale UV chunk meshes for ashlar/timber/slate/cobble); unsupported pieces are scheduled through a multi-frame load solver (nearest fail first); landing re-break chips and static rubble merge landed. `phase2_barrel_shards.json`, `phase2_rubble_merge.json`, `phase2_load_solver.json`, `phase2_beam_fracture.json`, `phase2_gate_wall_save.json`, `phase2_gate_wall_load.json` PASS. Still pending splinters/dust/sound and cooked bond-graph consumption
- [ ] Broken faces: world-space interior PBR (no unwrap/stretch), chipped edges/displacement, dust/grime, wetness/moss, light through holes, reset lighting history only around break
- [~] Material profiles: all ten profiles defined in `src/material_profile.{h,cpp}` with chip count/scale, impulse/mass scales, interior material, shatter/bend flags; wired into pickaxe damage/chips/impulse/mass/logs and cook v1 `materialClass` (barrel `plank_door` verified in shard test). Pending per-profile chunk geometry/interior faces and validation of all ten
- [ ] RT: per-element BLAS rebuild on break, chunk BLAS reuse for falling groups; test `VK_NV_partitioned_acceleration_structure` then `VK_NV_cluster_acceleration_structure`; plain fallback
- [ ] Jolt Blast fixed-scenario test + decision; 1,000 awake / 8,000 asleep; no frame > 25 ms while breaking
- [ ] Streaming memory: 1K default / 4K close / 8K hero only; 8K sky visible + small filtered light copy
- [~] Gate: barrel break -> F6 save -> reload -> break second barrel verified (`phase2_gate_break_save.json` PASS 30.5 s + `phase2_gate_load_break.json` PASS 38.8 s); wall/timber frame/roof photoreal breaks, frame budget measurement and final gate film pending

## Phase 3 — World-class editor
- [~] Selection: click select + Outliner tree with asset-name filter + selected-object panel; add/box/paint multi-select pending
- [~] Transforms: gizmo + typed Position/Yaw/Uniform scale + Apply/Drop to surface; multi-object axes/pivots/align pending
- [~] Reuse: Ctrl+D/F9 undoable duplicate beside selection; copy/paste, arrays, groups, prefab overrides pending
- [~] Asset browser: class chips + break-material filter chips; favourites/drag/licence-memory cards/cook tags pending
- [~] Materials: searchable all-41 texture-set browser with lazy upload + paint select; per-object overrides and layer rules pending
- [~] Lights: placeable warm/cool editor light assets wired to point lights + shadows (`phase3_light_place.json` PASS); spot/fire units and per-scene presets pending
- [ ] Heightmap import/export, water plane, cave/cellar brushes, voxel settings GUI
- [~] Project handling: Save As, Load path, Save current as template into `projects/templates/`, 60 s autosave + atomic save; recovery prompt and launcher-as-editor merge pending
- [~] Special tools: repair tool (F10) + structure check with unsupported warnings (F11) + live budget meter; load-colour rendering, smart wall pieces, fracture editor, damage sandbox pending
- [ ] Gate: build furnished two-storey house without code/config; all 41 sets searchable/paintable; heightmap roundtrip within one voxel; room lit/dressed

## Phase 4 — Courtyard and inn
- [ ] Courtyard from `modular_fort_01_8k`, castle kitbash Fbx, `large_castle_door_4k`, `large_iron_gate_8k`, `half_timbered_pack_1`, modular houses; `cannon_01` breaches rampart
- [ ] Inn from `Medieval_Inn` split into elements, `stone_fire_pit_4k`, tavern props; cut ground-floor posts drops upper storey
- [ ] All ten material profiles complete; furniture/food fracture; trees snap/fall; reachable rocks terrain-carved
- [ ] Incremental nav rebuild in broken tiles; lift 44 m nav limit (NPC crosses 256 m map)
- [ ] Add DLSS Ray Reconstruction and measure gain
- [ ] Gate: two complete furnished fully breakable zones; level inn by hand at target frame rate, no floating pieces

## Phase 5 — Play
- [ ] Player body + hands: `knight_templar.glb` + `cgtrader_optimized_Medieval_Hands.fbx`; one master skeleton retargets 91 clips + climbing clips; female set later
- [ ] Dwarf at smithy with `townsman_blacksmith`; 3 outfits with body hidden under clothes; animals flee loud breaks; Iron-Stalker held
- [ ] Doors/ladders/stairs as breakable elements; ladder top support breaks -> falls with climber; climb courtyard to rampart
- [ ] Combat: hits land 2.2 m at impact frame; parry staggers; FP hands drawn before tonemap in world lighting with separate FOV/depth range
- [ ] Horse: mount, ride slope, jump, dismount into clear space
- [ ] Foot placement, look-at, body masks; place and repair pieces while walking
- [ ] Scripted NPC routines first; model NPCs only choose allowed scripted actions; Reflex
- [ ] Gate: ten minutes play scripted and by hand with no blockers; player climbs courtyard to rampart

## Phase 6 — Expand and finish
- [ ] Dungeon, Great Hall, library/palace, pier/shore, horizon (out of reach)
- [ ] One-hour 512 m world streaming with stable memory/frame budgets; 8K hero surfaces streamed
- [ ] Final image: bloom, eye adaptation, DoF, grading; frame generation last
- [ ] Finish parked AI after courtyard+inn; final capture matrix
- [ ] Gate: 512 m world inside memory/frame budgets for one hour; final side-by-side captures approved

## First tasks (from source plan, in order)
- [x] Add scripted test mode (load scene, recorded input, capture, pass/fail exit)
- [x] Record baseline frame time, memory and load time for 64 / 256 / 512 m maps
- [x] Write failing Walk-mode carve test, then fix routing
- [~] Add input contexts and generate help screen from bindings (context enum + generated help done; legacy event branches remain)
- [x] Scan `D:\ASSETS` and `assets_src/` into one metadata table (solid/open pending cook v1)
- [x] Delete the 14 unfinished `.crdownload` files; redownload if needed
- [~] Add permanent object IDs and move place/move/delete onto commands (IDs + command records landed; scripted place/delete/transform coverage pending)
- [x] Join terrain undo to the same history (`applyCsgOpRecorded` -> unified command stack; verified terrain carve undo/redo)
- [~] Write scene format v2 with safe saving and autosave (atomic temp swap, 60 s rotating autosave, ID persistence verified hash `2584c64b18b024d4`; versioned sections/damage/env/recovery prompt pending)
- [~] Build cook v1 and run wall, beam, roof, barrel through it (barrel + stool cooked; wall/beam/roof pending)
- [ ] Test Blast with Jolt on that wall for one fixed scenario, record decision
- [ ] Film the test wall breaking, saving, loading and breaking further (Phase 2 gate)

## Progress log (breakable world plan)
- 2026-12-23: Phase 0 landed — scripted test runner (`tools/run_scripted_test.py`), Walk-mode carve regression test + routing fix PASS, baseline metrics (`build/baseline_metrics.md`), metadata scan (`ASSETS_METADATA.md`, 838 rows), 14 `.crdownload` removed, decisions recorded (`PHASE0_DECISIONS.md`).
- 2026-12-23: Phase 2 in progress — kit pieces exported to GLB and cooked (12 pieces solid=True; cook welds positions, treats touching closed sub-shells as watertight; roof gable geometry and cobble slab rim T-junctions fixed); procedural chunk fracture for kit pieces (ashlar 26-40 blocks/wall, timber 12 splinters/beam, slate 18 tiles/roof, cobble stones; occupancy ray test skips door/window/crenel voids; world-scale UV chunk meshes); multi-frame load solver schedules unsupported pieces with distance-based delays and converts them via `[load]` logs; material classification precedence fixed. Wall save/load gate and stacked load test PASS. Debug validation 0 VUID on shard break.
- 2026-12-23: Phase 2 in progress — material profiles (all 10) wired to pickaxe mass/impulse/chips; barrel/stool final hits swap to pre-cut shard sets as dynamic Jolt bodies with recenter offsets and radial velocities; falling rubble landing re-break spawns chips (prevLinearVelY threshold -1.8 m/s); settled rubble merges into static Jolt bodies after 3 s (static shape pre-registered); Phase 2 gate break/save/load/break scenarios PASS. Release build clean.
- 2026-12-23: Phase 2 break-path optimization — cached body-mesh instance refresh + forced-resident chunk/chip meshes cut kit fracture CPU from ~90 ms to 0.7-2.4 ms Release (11.4 ms Debug); beveled chunk boxes + material-matched fracture chips replace white spheres; chunk burst velocities/spin tuned so wall panels scatter instead of holding column stacks. Captures in `build/screenshots/` (wall breach, roof shatter, beam fracture, load collapse, barrel shatter). Debug validation wall shatter 0 VUID; decisions in `PHASE2_DECISIONS.md` (Blast deferred, GPU budget re-measure needed on idle GPU).
- 2026-12-23: Phase 2 broken faces + audio — chunk meshes now beveled with per-triangle interior materials (12 broken masonry / dark brick, 13 raw splintered wood, 14 exposed earth) while skin faces keep kit PBR; `src/impact_audio.{h,cpp}` synthesizes procedural stone/timber/slate/cobble impact sounds over SDL3 audio (420 ms stone voice, throttled) and is wired to kit breaks, shard breaks, generic breaks and landing events. All Phase 2 scripted tests still PASS; headless audio init logs ready on this machine.
- 2026-12-23: Phase 3 editor pass — Selected Object panel with typed Position/Yaw/Uniform scale + Apply/Drop to surface, collapsible Outliner with asset-name filter, Ctrl+D/F9 undoable duplication (`sandboxDuplicateBody`), F10 repair tool restoring intact transform/health saved at first damage (`sandboxRepairBody`), F12 structure check listing unsupported anchored pieces (`sandboxStructureReport`), warm/cool editor light assets (3101/3102, emissive material 15, auto point light + ray-query shadows), break-material filter chips in asset browser, searchable all-41 texture-set paint browser with lazy upload, Project Save As/Load path/Save template into `projects/templates/`, and live budget meter (GPU vs 16.6/25 ms, body/rubble caps, RT BLAS/TLAS/VRAM, chunks/anchors/dynamic/sky VRAM). Tests PASS: `phase3_duplicate_undo.json`, `phase3_light_place.json`, `phase3_repair_tool.json`, `phase3_structure_check.json`; Debug validation 0 VUID on duplicate/repair/structure smoke.
- 2026-12-23: Phase 3 editor pass 2 — Ctrl+C copies selected asset, Ctrl+V pastes at crosshair through normal placement validation (`phase3_copy_paste.json` PASS with scripted Ctrl+C/V hotkeys), Ctrl descend suppressed while Ctrl combos are swallowed; structure check bound to F12 to avoid the F11 fullscreen conflict (`phase3_structure_check.json` PASS).
- 2026-12-23: Phase 3 editor pass 3 — Destruction tab damage sandbox buttons (Hit/Break/Repair selected), launcher Terrain seed + Voxel size controls with chunk/world readout and Regenerate button; Release build clean.
- 2026-12-23: Phase 3 editor pass 4 — Shift+click multi-selection by persistent id (viewport + outliner), multi-delete via `sandboxDeleteBodyByPersistentId`, multi-duplicate (`phase3_multiselect.json` PASS), scripted Shift+S / Ctrl+C / Ctrl+V hotkeys; damage sandbox buttons (Hit/Break/Repair selected) and launcher terrain seed/voxel controls landed. Release + Debug build clean; Debug wall shatter 0 VUID.
- 2026-12-23: Phase 2 debris stress target reached — `--debris-stress 1000,8000` spawns 1,000 awake + 8,000 asleep material chips (9,124 bodies total) after raising the body cap to 10,000 and Jolt PhysicsSystem limits to maxBodies 16,384 / maxBodyPairs 32,768 / maxContactConstraints 32,768; explicit `--physics-threads 8` now enables the thread pool even in headless runs. Measured 6.29 ms average Jolt step at 640x360 with 8 threads (single-thread deterministic headless was 32.8 ms), GPU 2.39 ms/frame; `phase2_debris_stress.json` PASS. Sleeping stress bodies are excluded from the TLAS.
- 2026-12-23: Phase 3 terrain — cellar brush (`sandboxCarveBoxRecorded`, Terrain tab button / Ctrl+E) carves an undoable 5 x 2.8 x 5 m chamber at the crosshair; `phase3_cellar_brush.json` PASS (CSG ops 1 -> 2, dirty chunks rebuilt).
- 2026-12-23: Phase 1 in progress — permanent 64-bit body IDs + manifest ID persistence (round-trip hash identical), atomic temp save + 60 s rotating autosave, unified `EditorCommand` undo/redo covering CSG/Place/Delete/Transform (terrain undo/redo scripted test PASS), placement blocked-by-horizon-ring bug fixed, place/delete/undo/redo scripted test PASS, per-instance damage/health/light persistence, `JobSystem` background worker + async autosave, `src/input_context.{h,cpp}` extracted from main.cpp, cook v1 (`tools/cook_asset.py`) cooked test-yard barrel + stool with shard/bond discovery. Release + Debug build clean; Debug validation 0 VUID with unified undo path.
