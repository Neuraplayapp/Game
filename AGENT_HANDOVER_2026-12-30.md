# Agent handover — user request stream 2026-12-30 (Hemlock Forest code and systems)

This file is the working contract for the next agent. It records every user
instruction from the 2026-12-30 session, what already exists in the repository,
what was written in this session, and what still has to be built, wired and
proven. Read `AGENTS.md` and `.rules` first; they still override everything
here (chat is never code, one tool call per message, tracker evidence, axis
and grounding rules, road and landscape rules).

## 1. User instructions (verbatim intent, in order)

1. Give me the code for hands.
2. Give me the code for blending rocks into pond, roots into trees, etc.
3. Available assets and things for Hemlock Forest.
4. Why do stutters exist in the game's wooded areas?
5. List code for all player animations, available animations and available models.
6. Also code for aligning blocks, animation code for breaking blocks and the
   actual block break animations, i.e. the cracked lines.
7. Take all instructions and produce a file for agent handover (this file).
8. Add code for the castle gate and its opening animation.
9. List all available resources for house building and the castle code in the
   Hemlock Forest scene.
10. Add code for horses, mounting animations, etc.
11. Add in the armor system and menu system equip systems.
12. Also for player arms, did you add that as well? (Yes: the hands module
    covers both hands, forearms and sleeves through the same camera-space
    animation frame.)
13. Add the systems these rely on, such as picking up a block after breaking,
    systems pertinent to equipping armor, menus, etc.

## 2. Hard rules reminder

- Visible message: one plain-English sentence, at most 12 words, no code,
  no paths in backticks, no implementation steps.
- At most ONE tool call per assistant message.
- Do not retry a rejected or cancelled tool call; change approach.
- Every item needs: code + Release build + named test/capture + tracker row in
  `BACKLOG_STATUS.md` and checkbox in `TODO.md`. Snippets without build and
  test are not progress.
- World axes: right-handed, +Y up, +Z forward; yaw 0 looks along +Z.
  Camera/viewmodel local: +X right, +Y up, +Z toward viewer (view = -Z).
- Mount pieces (rider, mount, camera forward) must agree within 1 degree and
  carry an automated dot-product assertion.
- Sockets: tools/weapons/hands attach through one named transform, never
  hand-built hold matrices.
- Landscape: no boxes/slabs/rectilinear blockouts. Roads are baked into the
  terrain. No flat box road tiles. Road assets must be detected (floor_cobble
  is the castle street road).
- Noisy game windows must be launched muted. Never kill a user-launched game
  window for a build; use an isolated work build dir.
- Debug builds of main.cpp may need `-m:1` to avoid MSVC C1060.

## 3. Repository facts already established (do not re-research)

### 3.1 Hands, arms, viewmodel

- Existing first-person viewmodel is one merged rigid mesh drawn in one pass:
  `src/meshlet.cpp` `setupViewmodelMesh()` (lines ~4627-4991) builds picked
  tool + hands + sleeves into one vertex/index buffer with
  `viewmodelParts_` {indexOffset, indexCount, materialIndex}.
  Tool local frame: origin = right-hand grip; +Y along the handle; +X spans
  the head; +Z blade thickness. Grip Y constants: pickaxe right -0.187 /
  left 0.173; spade 0.520 / 0.060; axe -0.123; hammer -0.050; sword 0.146 /
  0.076. Two-handed: pickaxe, spade, sword.
- Hand sources: `projects/the_medieval_experience/assets/hands` (bare OBJ)
  and `knight_glove.obj` gauntlets; game profile `firstPersonHands` parsed in
  `src/game_profile.cpp`. Arm/sleeve material indices set in `src/main.cpp`
  initVulkan (16 arm, 22 sleeve, 23 skin).
- Animation today: inline block in `src/main.cpp` `updateFrameUBO()`
  (~lines 5780-5950): walk/run bob, look sway, swing curve (windup 0.22,
  strike 0.42, hold 0.56), dodge tuck, per-tool framing table; then
  `meshlet_.setViewmodel(true, world, swingNorm)` and
  `setViewmodelArmDirs(localRight, localLeft)`.
  Push constants only carry one model matrix; per-part animation requires
  either per-part push constants/draws or a GPU bone palette.
- Shaders: `shaders/viewmodel.vert.glsl` (own depth range 0.02..2.5 m,
  drawn into `rainHdrImage_` before bloom) and `viewmodel.frag.glsl`.
- Draw pass: `src/meshlet.cpp recordFrame()` lines ~11107-11175.
- Known defects: D5/D16 in `DEFECTS.md` — static OBJ hands look bad and do
  not use the selected character's rigged arms; open work is a skinned
  camera-space viewmodel built from the player rig (MakeHuman skeleton:
  upperarm/lowerarm/wrist/finger joints, 53 joints).
- New in this session (see section 4): `src/first_person_hands.h/.cpp` and
  `tests/first_person_hands_test.cpp`. It covers hands, both forearms and
  sleeves: tool spec table, swing curve, two-bone arm IK, hand sockets that
  aim along the camera view, grip curls, bob/sway/landing spring, and a
  viewmodel-to-world matrix helper. Not yet wired into `main.cpp`, not yet
  compiled.

### 3.2 Blending rocks into ponds, roots into trees

- Existing placement code lives in `tools/gen_castle_town.py`:
  `seat` / `ground_min(x,z,rx,rz)` helper, `bed_rock_at(x,z,...)`,
  `bank_rock_at(x,z,h)`, rock scatter Poisson sections (~lines 810-980),
  root clusters near hemlock bases (~lines 1092-1151), shoreline overhang
  plants (~1217-1245), terrain paint dabs (~1417-1560). Rocks are buried by
  fractions; roof/root loops use hand formulas only.
- Water shading (`shaders/resolve.frag.glsl` ~1135-1728): refraction and
  reflection ray composite, foam from traced bed depth (`shoreFoam`), water
  line POM flooding at ~1236-1242. No mesh contact blend for stones yet.
- Known open TODO item: "Foliage variation and blending to reference: dense
  layered ferns/grasses/flowers ... mossy roots/stumps/logs" plus bank/seam
  blend notes (D30) and no artificial slab edges.
- New in this session: `src/surface_blend.h/.cpp` with
  `seatRockInPond()` (sink margin from slope, emergent/ submerged fractions,
  wetline local height, foam radius, moss bias, collider matching visible
  base) and `attachRootsToTree()` (deterministic radial ring, outward
  direction, downhill drop from ground normal, burial depth, blend band,
  flare angle), plus `contactWeights()` and a planned GLSL twin
  `shaders/contact_blend.glsl` (not written yet). Not yet called from the
  generator or shaders; not yet compiled.

### 3.3 Hemlock Forest assets and house-building resources

Scene: `projects/templates/hemlock_castle_town.scene.json`, generated by
`tools/gen_castle_town.py`; demo scene `hemlock_castle_town` in
`projects/the_medieval_experience/game.json`. Reference notes:
`docs/references/hemlock_forest/REFERENCE.md`. Layout: 5412 instances after
D33 door fix.

Hemlock Forest Unreal export (`tools/ue_export_hemlock.py`,
`tools/pack_hemlock_ue.py`, `build/tests/hemlock_ue_assets.json`,
`build/tests/hemlock_layout.json`): 39 packs under `assets_src/packs/`:

- Hemlocks: `zzzz_ue_sm_hemlock_forest_1a/2a/3a` (7.45x19.83x7.07 m,
  26.5k tris, 18 MB each; 6.99x24.04x7.17, 35.8k tris; 7.10x21.96x5.95,
  34.1k tris), `hemlock_field_1a/1b/2a` (13.8/12.6/15.3 m, 17-21k tris),
  `hemlock_sapling_1a/1b/2a` (3.05/3.66/7.69 m), `hemlock_seedling_1a/1b`
  (1.27/0.97 m, ~1k tris).
- Also Poly Haven firs `zzzz_hemlock_fir_a/b/c` (177k/128k/69k tris LODs)
  and built-in fir 5014-adjacent entries; old UE hemlocks thinned 70% in
  generator.
- Logs: `ue_sm_log_lod0/lod1`, `ue_sm_log_mossy_lod0/lod1` (8.0 m, LOD0
  209k tris — avoid dense use), self-built `zzzz_log_fallen`,
  `zzzz_log_mossy` (676 tris) with bark texture.
- Rocks: `ue_sm_rock_01..07` (8-10k tris, 53 MB textures each, source dims
  ~0.1 m), `ue_sm_rockbulk1_lod0` (88k tris, 9.5x2.7x6.2 m, skipped by
  generator as sky-line scale), `zzzz_mh_rock_01/02` (damp-grey tinted),
  built-in boulder 5014, sand rocks 5023 (tinted grey, mostly buried),
  coast rocks 03/05, namaqualand boulder 02, rock moss sets 5019/5020 (do
  not place; carry giant flat moss sheets).
- Understory: `ue_sm_fern_1a` (1.7k tris), `fern_1a_cluster1` (21.5k),
  gold/lush variants, `grass` (2.9k), `grass_gold`, `grass_lush`,
  `talldrygrass`, `talldrygrass_spring`, `nettle`, `nettle_lush`, `clovers`,
  `clovers_spring`, `dandelion`, `poppy`, `eldenplant_01/02`,
  `eldenplant_02_gold/lush`, `plantcover_01`, `plantcover_01_lush`,
  `vibirnum`, `vibirnum_gold`, `violetdead`, `pinesneedles`, `waterlily`,
  `ue_sm_road` (1.3k tris, 4.2x0.4x3.2 m).
- Built-in/other forest props: `zz_root_cluster_01`, `zzzz_root_cluster_01`,
  `zz_single_root`, `zzzz_single_root`, `zz_tree_stump_02`,
  `zzzz_tree_stump_02`, `zz_fir_tree_01`, `zz_tree_small_02`,
  `zz_island_tree_02`, `zz_jacaranda_tree`, `zzzz_mh_tree_01..04`,
  `zzzz_mh_grass_01..03`, `zzzz_mh_firewood`, `zz_grass_bermuda_01`,
  `zz_grass_medium_01`, `zz_coast_rocks_03/05`,
  `zz_namaqualand_boulder_02`, `zz_sand_rocks_small_01`.
- Water: asset 3103 (24 m water plane), 8 tiles in scene; river carved CSG
  from (4.2, 56) to (-6.4, 1.0). Floor packs: `zzzz_floor_cobble` (4K POM
  cobble road), `zzzz_floor_pebble`, `zzzz_floor_flagstone`,
  `zzzz_floor_marble` (inside keep only).

House-building resources (Medieval Houses pack + kits):
- 42-piece building kit preloaded in the interactive editor (see E25 row),
  modular fort pieces copied as custom assets 8250-8255 in `castle_village`.
- Prefab houses `zzzz_mh_house_01/03/05/08` built by
  `tools/build_medieval_assets.py` (60/104/69/112 parts: walls, gables,
  roofs, floors, stairs, furniture), parsed by
  `tools/parse_medieval_house_prefabs.py`; door leaves `zzzz_mh_door_l`,
  `zzzz_mh_02_door_l`, `zzzz_mh_03_door_l` (openable, D33 hinge logic);
  `zzzz_mh_shelter_01/02`, 22 props from `Props.blend`, pebbles, fence etc.
- Texture sets: 41 PBR sets in `assets_src/textures`; house height maps in
  `assets_src/textures/house/*_height.png` (24 architectural materials via
  `tools/build_house_heightmaps.py`; timber POM depth 0.15x, stone 1.0x).
- Roofs: 100% complete roofs/gables/floors/furniture in houses; roof
  materials `Roof_Slate`, `Roof_Wood`, `roof_circle`, `roof_square`.
- Stairs: `zzzzzz_stairs_stone` (14,539 tris), `zzzzzz_stairs_classic`
  (20,490 tris) in Structures tab.
- Asset browser tabs (12): All, Structures, Buildings, Paths & Ground,
  Hemlock Forest, Trees & Plants, Rocks & Cliffs, Props & Furniture, Food &
  Decor, Tools & Weapons, Characters & Creatures, Lights, Water & FX. The
  Hemlock Forest tab has 55 assets; `w17_asset_tabs.log` is authoritative
  for exact membership.
- Built-in Poly Haven previews used by generator: fern_02 4007, boulder 5014,
  roots 5021, sand rocks 5023, water 3103.

Castle code in the Hemlock scene:
- `tools/build_castle_gate.py` builds `zzzz_castle_gate` (dressed-stone
  round-arched portal + closed oak double gate, gate_wood/gate_iron/gate_stone
  materials; single merged GLB, not split for opening yet). Placed in
  `tools/gen_castle_town.py` at `gate_front_z -60.72`, bottom at pad 21.5.
- `tools/extend_castle_foundation.py` extrudes the masonry base band 13 m
  downward into the hill (79.4k tris); `tools/castle_hall_door.py` cuts the
  great hall doorway and stone surround; `zzzz_castle_keep` from
  `Castle+Build.blend` (67.7k tris, scale 0.70 at (0, 16.5, -63)); hill
  sculpted with radius-14 terrain spheres, pad +-25.5 m blend 10 m.
- Courtyard: `zzzz_floor_flagstone` 16x16 over bailey + gate apron, marble
  only inside keep, `zzzz_floor_pebble` landing row at gate.
- Gate runtime does not exist yet: `syncTraversalElements()` in
  `src/main.cpp` (~13043) handles `_door_l`/`_door_r` pairs and generic
  doors using `sandboxBodyLocalBounds` with hinge at local -X, swinging
  toward +Z (`openSign=-1`), from D33. A castle gate needs its own split
  leaves + state machine (section 5.5).

### 3.4 Player animations, available animations, available models

Code map:
- `src/rigged_model.{h,cpp}`: `RiggedModel`, `RigClip`, `RigPoseWeights`
  (idle, walk, run, talk, climb, ride), `rigEvaluatePose()` (procedural
  humanoid branch: spine/head sway, legs `sin(walkPhase)`, arms, knee flex,
  climb and ride poses, pelvis bob/breath), `rigBlendSkinMatrices()`,
  `rigBlendPoses()`, `rigSkinVertices()`, `loadRigClipLibrary()`,
  `rigAppendClipLibrary()`, `rigScaleClipJointSwing()`,
  `rigBoneModelMatrix()`, `rigFindJoint()`, `RigSocket` system
  (`hand_r.weapon`, `hand_r.tool`, `hand_l.shield`, `mount.saddle`).
- `src/meshlet.cpp`: `updateSkinnedBodies()` (~5648) — the player/NPC
  animation state machine: procedural ride pose when mounted (rideW), climb
  pose, scenario step runner, locomotion desired-key selection
  (idle/walk/run/swordIdle/swordWalk/swordRun/crouchIdle/swordCrouchBlock/
  swordBlockIdle/jump/jumpForward), clip window remapping for roll, jump,
  and door/pickup interactions (`interactionClipWindow()` ~5469),
  `playerPlayClip()` ~5493, key table `kKeyDefs[]` ~1676-1735 (maps game
  keys to anim_library clip names), clip stance speed measurement, foot IK
  grounding (~5996), pose source blending (procedural walk/idle vs clips),
  skinned BLAS refits and prev-position motion vectors in recordFrame.
- `src/traversal.{h,cpp}`: climb/ladder/rope, doors, horse ride state,
  foot-plant math used by animations; `animation_pose_test` target.
- `src/combat.{h,cpp}`: melee sweep, dodge timings (`kDodgeActionTime`),
  block/kick; combat clips mapped in kKeyDefs.
- `src/game_profile.{h,cpp}`: firstPersonHands sets from game.json.
- `src/character_creation.{h,cpp}`: character creation roster/options.
- Tests: `phase5_l8`, `phase3_mount_audit`, `phase3_mount_tool_audit`,
  `verify_player_door_anim`, `verify_player_interaction_clips`,
  `verify_player_equip_anim`, `verify_walk_stride`, `phase6_cathedral_door`.

Available animation clips: `assets_src/rigged/anim_library.glb` has 92 clips
on the MakeHuman 53-joint skeleton:
center_block, crouch_to_stand, falling_to_roll, fighting_idle, fist_fight_a,
forward_jump, hook_punch, jump, jumping_down, old_man_idle,
open_door_outwards, opening_door_inwards, opening, praying, punching_bag,
punching_bag, reaction, run_to_stop, running, sheathing_sword,
shooting_arrow, shoved_reaction_with_spin, stand_to_roll,
standing_idle_to_fight_idle, standing_run_forward,
standing_taunt_battlecry, standing_torch_idle_01, standing_torch_jump,
standing_torch_turn_left_180, standing_up, taunt, walking, sheath_sword_1,
sheath_sword_2, sword_and_shield_180_turn, sword_and_shield_180_turn_2,
sword_and_shield_attack, sword_and_shield_attack_2,
sword_and_shield_attack_3, sword_and_shield_attack_4,
sword_and_shield_block, sword_and_shield_block_2,
sword_and_shield_block_idle, sword_and_shield_casting,
sword_and_shield_casting_2, sword_and_shield_crouch,
sword_and_shield_crouch_2, sword_and_shield_crouch_3,
sword_and_shield_crouch_block, sword_and_shield_crouch_block_2,
sword_and_shield_crouch_block_idle, sword_and_shield_crouch_idle,
sword_and_shield_crouching, sword_and_shield_crouching_2,
sword_and_shield_crouching_3, sword_and_shield_death,
sword_and_shield_death_2, sword_and_shield_idle,
sword_and_shield_idle_2, sword_and_shield_idle_3,
sword_and_shield_idle_4, sword_and_shield_impact,
sword_and_shield_impact_2, sword_and_shield_impact_3,
sword_and_shield_jump, sword_and_shield_jump_2, sword_and_shield_kick,
sword_and_shield_power_up, sword_and_shield_run, sword_and_shield_run_2,
sword_and_shield_slash, sword_and_shield_slash_2,
sword_and_shield_slash_3, sword_and_shield_slash_4,
sword_and_shield_slash_5, sword_and_shield_strafe,
sword_and_shield_strafe_2, sword_and_shield_strafe_3,
sword_and_shield_strafe_4, sword_and_shield_turn,
sword_and_shield_turn_2, sword_and_shield_walk,
sword_and_shield_walk_2, bow_standing_idle_01, bow_standing_run_back,
bow_standing_run_forward, bow_standing_run_forward_stop,
bow_standing_run_left, bow_standing_run_right, bow_standing_turn_90_left,
bow_standing_turn_90_right, bow_standing_walk_back,
bow_standing_walk_forward, bow_standing_walk_left,
bow_standing_walk_right. (Count is 92 in the GLB; list above from the GLB
JSON chunk, duplicates shown if present — re-extract if exact order matters.)

Available models:
- Player roster (8 MakeHuman humanoids, 53 joints, anim library, full detail
  `maxTriangles: 600000`): `knight_templar` 311,808 tris, `viking_warrior`
  243,720, `archer_forester` 187,176, `wizard` 149,184, `monk` 241,688,
  `noblewoman` 481,488, `peasant_woman` 210,648, `townsman_blacksmith`
  202,224. Details in `docs/PLAYER_MODELS.md`.
- Non-player rigged: `dwarf` + parts (`dwarf_hair`, `dwarf_pants`,
  `dwarf_boots`, `dwarf_belt`, `dwarf_bracelet_1/2`, `dwarf_bag`,
  `dwarf_fabric`, `dwarf_warpaint`; 71-joint skeleton, 10 pieces),
  `iron_stalker` (298 joints, 9 clips), fauna `chicken`, `rooster`,
  `deer_male`, `deer_female`, `horse`, `horse_realistic` (supportTag fauna,
  ride pose is procedural; hoof grounding uses skinned vertex minimum),
  `knight_hands` (raw FBX/blend for first-person gauntlets).
- Equipment generated procedurally in `meshlet.cpp`: longsword, round
  shield, leather-wrap grip; attached through `RigSocket`.
- Player state today: only the Hands armor slot changes visuals (switches
  first-person viewmodel to Knight gloves 1); other slots store items only.
  No modular knight armor exists (see `docs/PLAYER_MODELS.md` modular knight
  status). `Knight.FBX/obj` on D:/ASSETS is unrigged 140-object source.

### 3.5 Stutters in wooded areas - diagnosis and evidence

Fixed already (D32, 2026-12-30): `npcSyncNavObstacles()` ran every 0.5 s
calling `sandboxTerrainHeightAt` (fixed-step SDF march over all CSG ops) for
~5400 bodies plus linear asset/mesh scans, and the nav grid rebuilt all 1089
tiles serially. Now: nav rebuild runs before obstacle sync, obstacle sync
hashes body flags + quantized positions and skips when unchanged, doors/
windows/gates skipped early, ground height from `navGrid_.heightAt` O(1);
`NavGrid::rebuildDirty` rebuilds dirty tiles on up to 16 threads;
`AssetRegistry` has hash indices; `sandboxTerrainHeightAt` and
`NavGrid::sampleColumn` use conservative sphere tracing; `updateTraversalElements`
throttled. Evidence: `tmp_walk_perf.json` world_update 4.49 ms (npc 0.15,
skin 2.77, tlas 0.73) vs before 10.98-36.3 ms NPC with 37-59 ms periodic
frames; `tmp_walk_auto.json` PASS.

Residual stutter suspects for wooded areas, ranked, with exact code:

1. Per-frame full instance + TLAS rebuild over every body:
   `MeshletRenderer::updateSandboxInstancesAndTlas()` (`src/meshlet.cpp`
   ~3847-3959) runs every frame, allocates new `std::vector<GpuInstance>`,
   `prevModels`, `tlasInstances`, iterates ALL `sandboxBodies_` (hemlock town
   has ~5412), loops over `skinnedInstances_` inside that body loop, runs
   `fillCrackParams()` (unordered_map mesh lookup) per body, writes the full
   mapped instance buffers, then `recordTlasUpdate()` rebuilds the whole
   TLAS every frame (`src/accel_struct_manager.cpp` ~747-844, MODE_BUILD,
   PREFER_FAST_BUILD) with thousands of foliage/tree instances. In a forest
   the body count and instance count are at their highest, so this scales
   with the map, not the view. Fix candidates: dirty-flag/instance-buffer
   increments, TLAS MODE_UPDATE or only rebuild when transforms change,
   hoist the skinned lookup out of the loop, reserve without reallocating.
2. Alpha-tested foliage in ray tracing: leaf/fern/hemlock-needle materials
   set `kMatRtAlpha`, so `tlas.nonOpaque` is true (`meshlet.cpp` ~3937) and
   ray queries use `RT_TRAVERSE` (`shaders/rt_alpha.glsl` ~60-71) with a
   texture alpha fetch per candidate hit. Dense hemlock crowns create many
   candidates per GI/shadow/god-ray ray; GPU frame time and p95 spikes when
   the camera moves through dense stands or looks along the valley. Verify
   by timing the same walk with `rtAlphaTest` off / density reduced; fix
   candidates: cheaper alpha hash/LOD alpha proxy, cheaper far foliage RT
   proxy, fewer alpha-test cards in TLAS beyond ~60 m, budget ray counts.
3. Skinned player/NPC uploads on the CPU: `updateSkinnedBodies()`
   (`meshlet.cpp` ~5648+) skins the full bind mesh every frame with
   `rigSkinVertices()` (scalar 3x4 accumulation), copies into mapped staging
   buffers and refits skinned BLAS (`recordFrame` ~10357-10368). The
   481k-tri noblewoman at full detail costs ~2.77 ms skin in D32's log
   (`[perf] cpu ... skin 2.77 [verts, inst]`), and the 177k/128k/69k-tri
   hemlock firs are heavy static geometry. If an NPC/horse enters range the
   skin cost adds up. Candidates: LOD for skinned player near camera or
   bone-palette vertex shader; only skin when pose changes.
4. Periodic `syncTraversalElements()` scan: `src/main.cpp` ~13134-13144
   calls `syncTraversalElements()` every 0.5 s (full body scan, string
   names, erase/remove) whenever the body count changes, plus the door/
   ladder loops. In the town/forest this is thousands of `sandboxBodyName`
   calls; candidate to hash/cache and only rescan on add/remove/rename.
5. Nav obstacle hash pass every 0.5 s loops all `sandboxBodies_`
   (`npcSyncNavObstacles()` ~6392-6470) even when it skips the heavy pass;
   any real change (rubble settles, door opens, CSG edit) triggers
   `navGrid_.setObstacles()` + dirty tile rebuilds. Wooded areas have many
   anchored flora bodies in the hash. Candidate: only hash dynamic bodies,
   or maintain a dirty list.
6. First-use shader/pipeline/texture work in new areas: scene assets are
   lazy-loaded on demand in `buildSandboxSceneData()` (~4734-4790), and
   on-demand texture BC compression exists (`main.cpp` ~3763). Entering a
   new wooded area for the first time can hitch on asset decode/upload.
   Warm the hemlock packs and their textures during load (G11 shader warming
   precedent) and keep uploads off the walk frames.
7. GPU ray-tracing load from dense vegetation (GI bounce + sun visibility +
   volumetric god rays through trees) rises in woods even with opaque-only
   geometry; combined with (1)-(3) it explains spikes when turning the
   camera into the treeline. Measure with `[perf] cpu over N frames:
   world_update (npc, skin, tlas)` plus `tools/tests/tmp_walk_perf.json`
   scenario and per-pass GPU timestamps; compare open bank vs dense stand.

### 3.6 Existing armor/menu/inventory systems

- Main menu pages: `mainMenuPage_` 0 main menu, 1 single player, 2 character
  creation, 3 world creator hub (`src/main.cpp` CC1 row, script token
  `menupage`). Character creation: `projects/the_medieval_experience/
  character_creation.json` + `src/character_creation.{h,cpp}` screen page 2
  with roster, category tabs, live avatar preview; options wired to equip
  slots / sword state (`charcreate`, `charoption`, `charcam`, `charstatus`).
- Inventory (I key, `src/main.cpp`): left pane item list + ground drops
  aimed with HUD "[E] Pick up" markers (nearest within 2.8 m), right pane
  3D model preview with orbit/zoom and 8 armor slots; seeded items
  (`iron_helm`, `iron_pauldrons`, `steel_cuirass`, `knight_gloves_1`,
  `iron_greaves`, `leather_boots`, dwarf parts). Script tokens `invadd`,
  `invpickup`, `invtoggle`, `invequip`, `invremove`, `invstatus`.
- Equip: `AssetMeta` part fields (`supportTag character_part`, `character`,
  `partCategory`, `equipSlot`, `itemId`, `displayName`, `defaultEquipped`)
  in `src/asset_contract.{h,cpp}`; part attach/spawn/pose-copy/visibility
  in `meshlet.{h,cpp}` (`setPlayerPartsVisible`, `[part] attached`);
  only the Hands slot drives the first-person viewmodel; dwarf parts are
  real attached skinned pieces; MakeHuman characters have no modular armor
  meshes.
- UI framework: `src/game_ui.{h,cpp}` strings/prompts/conflicts/settings,
  `src/input_context.{h,cpp}` named input contexts, `src/editor_command.*`
  command registry, `src/project_manager.*` projects.
- Pickup after breaking (existing, to extend): rubble/chunk bodies become
  anchored=false, isRubble=true with `rubbleSeq` and `brokenMaterialFor()`
  material override (`meshlet.cpp applyDetachedChunks` ~16705+); drops
  currently come from inventory/door pickup flow, not yet from broken
  chunks. Need: every detached chunk registers a pickup drop (item id,
  material, mass, persistentId, stack), E picks up nearest, inventory stack,
  re-place as block through the command system, save/load persistence.

## 4. Files written in this session (state at handover time)

Created and saved successfully:

- `src/first_person_hands.h` / `src/first_person_hands.cpp` — camera-space
  procedural hands/forearms/sleeves module (tool specs for pickaxe, spade,
  axe, hammer, sword; swing evaluator; two-bone arm IK; hand sockets aiming
  at the camera view; grip curls; bob/sway/landing spring; world matrix
  helper). Axes documented at the top of the header.
- `tests/first_person_hands_test.cpp` — standalone unit test covering spec
  validity, orthonormal tool basis, swing curve continuity/return, IK bone
  lengths, 1-degree aim agreement, two-handed vs one-handed curls, bounded
  locomotion/look/landing, swing return, camera/world composition.
- `src/surface_blend.h` / `src/surface_blend.cpp` — rock-in-pond seating and
  root-tree attachment math plus contact blend weights and smoothstep.
- `tests/surface_blend_test.cpp` — standalone unit test (pond rock grounded/
  emergent/wetline/foam/collider, shallow/deep/dry/degenerate cases, root
  ring determinism/outward/even spacing/burial, contact weights bounds).

Written earlier in the session but CANCELLED by the user, therefore NOT on
disk (verify before assuming): `src/break_animation.h` (partial content was
sent, cancelled). Not yet created: `src/break_animation.cpp`,
`tests/break_animation_test.cpp`, `src/castle_gate.{h,cpp}`,
`tests/castle_gate_test.cpp`, `src/horse_mount.{h,cpp}`,
`tests/horse_mount_test.cpp`, `src/armor_system.{h,cpp}`,
`tests/armor_system_test.cpp`, `shaders/contact_blend.glsl`, CMake target
entries, docs/HEMLOCK_FOREST_ASSETS.md, docs/WOODED_AREA_STUTTER_ANALYSIS.md,
docs/PLAYER_ANIMATIONS_MODELS_AND_HANDS.md, and tracker rows.

Nothing from this session has been compiled, tested, or wired into the
engine yet. CMakeLists.txt has no new targets yet.

## 5. Work plan for the next agent (ordered, each needs build + test)

### 5.1 Finish the pending code modules

1. `src/break_animation.{h,cpp}` + `tests/break_animation_test.cpp`
   (links `src/destruction.cpp`): crack ease matches
   `destruction::Graph::shownDamage`; `crackFront` mirrors `ldCrackFront`
   (0.10 + 0.90 * pow(damage, 1.25)); timeline duration from crack +
   staggered detach; `sampleShudder` decays to zero by `crackSeconds`;
   `sampleChunkMotion` is continuous at detach delay, uses hitNormal fallback
   and per-chunk stagger, bounded kick/spin; dust/sound cue times.
2. `src/castle_gate.{h,cpp}` + `tests/castle_gate_test.cpp`: GateSpec
   (openingWidth, leafHeight, maxOpenAngleDeg ~105, boltLift 0.45 s, swing
   2.1 s, close 1.8 s), GatePhase {Closed, Unlocking, Opening, Open,
   Closing}, updateGate(st, spec, toggleRequest, dt) state machine (ignore
   toggle while moving), evaluateGateFrame (left/right leaf hinge matrices:
   hinge at x = -/+ w/2, y=0, z=0 in gate-local space on the threshold
   plane; left leaf local +X from hinge, rotY(+theta); right leaf mirrored
   with rotY(-theta) * scale(-1,1,1); verify free edges meet at x=0,z=0 when
   closed and separate by clearWidth = w*(1-cos(theta)), passable when
   clearWidth >= 0.9 m; inward rotation moves free edges toward -Z which is
   courtyard side when the gate faces +Z/outside), boltLift 0..1, cue times
   for unlock/impact/settle, deterministic easing with damped settle.
3. `src/horse_mount.{h,cpp}` + `tests/horse_mount_test.cpp`: mount state
   machine (Approach, Mounting over ~0.7 s vault from left stirrup,
   Mounted, Dismounting ~0.6 s), saddle socket from RigSocket
   (`mount.saddle`), rider scale 0.92, rider/horse/camera forward dot >=
   cos(1 deg) assertions (world +Z forward, yaw -> (sin, 0, cos)), gait
   selection by speed (idle <0.15, walk <2.0, trot <4.5, gallop >=4.5),
   cadence matched to ground speed (nominal walk 1.6, run 7.0 m/s from
   `updateSkinnedBodies` ~5713-5718), rein/steer yaw rate, jump arc and
   landing, hoof grounding tolerance, dismount side offset and collider
   clear check, animation event times for mount/dismount (no mount/dismount
   clips exist in anim_library; produce procedural pose blend weights and
   optionally author clips later).
4. `src/armor_system.{h,cpp}` + `tests/armor_system_test.cpp`: ArmorSlot
   enum matching the existing 8 slots (Head, Shoulders, Chest, Hands, Legs,
   Feet, Waist, Back), ArmorPiece {id, slot, partAsset, materialOverride,
   protection, weight, handSetOverride}, equip/unequip with slot rules,
   total protection/weight, save/load struct (string list, deterministic),
   hand set choice (bare vs knight gloves), integration hooks for
   `setPlayerPartsVisible` / viewmodel material swap.
5. `shaders/contact_blend.glsl`: GLSL twin of `surface_blend.cpp`
   `contactWeights` (wet, silt, foam, moss) with the same smoothstep bands,
   compile check with `glslc -I shaders -fshader-stage=frag` via a tiny
   test shader; add to shader DEPENDS only when included by a real shader
   (then full shader rebuild is required).
6. `CMakeLists.txt`: add standalone test targets using the existing test
   pattern (include `src`, link `glm::glm`, runtime output `CMAKE_BINARY_DIR`):
   `first_person_hands_test`, `surface_blend_test`, `block_align_test`,
   `break_animation_test` (also `src/destruction.cpp`),
   `castle_gate_test`, `horse_mount_test`, `armor_system_test`.

Compile command suggestion (isolated work build, do not touch a running
shared build): `cmake --preset windows-x64-release-work` then build each
target. If configure fails, reuse the existing configured build dir or
compile standalone with MSVC + `build/windows-x64-release/_deps/glm-src`.

### 5.2 Wire modules into the engine (each with named test + capture)

- Hands: replace the inline viewmodel transform block in `src/main.cpp`
  (~5780-5950) with `fph::HandAnimator`, pass tool key from
  `meshlet_.viewmodelToolKey()`, feed walk/run/look/dodge/swing/landing
  inputs; use `rightArmDirLocal`/`leftArmDirLocal` for
  `setViewmodelArmDirs`; build world matrix with `viewmodelWorldMatrix`.
  For rigged player arms from the selected character, extract the arm
  submesh from the MakeHuman rig, pose upperarm/lowerarm/wrist/finger joints
  with the same IK targets in camera space, skin on CPU
  (`rigSkinVertices`) into the viewmodel vertex buffer and draw with
  `viewmodel.frag` skin material. Keep the existing OBJ paths as fallback.
  Update `phase5_viewmodel_grip_audit`, `phase5_viewmodel_bare_audit`.
- Blending: call `blend::seatRockInPond()` from `tools/gen_castle_town.py`
  via a small Python mirror or emit values from a helper; add
  `blend::contactWeights` + `shaders/contact_blend.glsl` to rock/water
  shading so the wetline/moss band is soft and noise-broken (not a hard
  line). Add `attachRootsToTree()` usage when placing root clusters at
  hemlock bases. Evidence: `hc_stream`-style named capture from the river
  clearing showing no floating stone rim and soft root/soil transitions;
  numeric assertions in the generator log.
- Block alignment: call `blockalign::snapFaceToFace` /
  `alignBaysAlongLine` / `snapBaseToGround` from the editor placement and
  align commands (`alignSelectedBodies` in main.cpp, `snapAlignToFace`
  setting) and keep `w17_precise_place` green; add a named test verifying
  20-block wall row flush with epsilon gaps.
- Break animation: drive `sampleShudder` / `sampleChunkMotion` from
  `applyDetachedChunks` / `updateSandboxWorld` for the frames before Jolt
  takes over; keep `fillCrackParams` + `local_damage.glsl` as the visible
  cracked lines and keep `Graph::advanceStamps`/`shownDamage` as the source
  of truth for `crackB.x`. Existing tests to extend:
  `phase2_pickaxe_one_click_one_hit`, destruction tests.
- Gate: split `zzzz_castle_gate` into static stone portal + left/right oak
  leaf assets (Blender script like `tools/build_castle_gate.py`), register
  both leaves with the door/traversal runtime using `castle_gate` state,
  hinge placement from the arch jambs (gate-local plane), E-interact opens
  inward with the timeline, collider toggles at passable threshold, add
  script token `gateopen` / `gatestatus`, named test with capture
  (closed, mid-open, open walk-through), Debug validation smoke.
- Horse mount: add `horse_mount` runtime in main.cpp around
  `updateMountedHorse`, use `RigSocket` saddle, film mount/dismount with
  captures, assert forward dot products.
- Armor + menu: add Armor menu/inventory integration: menu page or tab
  listing the 8 slots, equip/unequip commands through `editor_command`,
  persistence in project/scene state, arm/viewmodel set switch, attached
  parts for dwarf, future MakeHuman armor assets. Extend
  `verify_inventory` / `verify_character_creation` or add
  `verify_armor_menu`.
- Pickup after breaking: on chunk detach, register a ground drop item with
  block material and mass (persistentId); nearest drop within 2.8 m shows
  "[E] Pick up"; picking adds to inventory stack and removes the rubble
  body; re-place through the command system; persist in save/load; named
  test (break block -> pick up -> inventory count -> save -> load ->
  re-place).

### 5.3 Docs still to write (can be brief, but factual)

- `docs/HEMLOCK_FOREST_ASSETS.md`: hemlock pack table with dims/tris/size,
  understory list, rocks/logs, house-building resource inventory, castle
  asset list, scene generator entry points, licence note (no licence file
  found in Hemlock archive — user to confirm).
- `docs/WOODED_AREA_STUTTER_ANALYSIS.md`: content of section 3.5 with code
  line references and measurement plan.
- `docs/PLAYER_ANIMATIONS_MODELS_AND_HANDS.md`: code map, 92-clip table
  (from the GLB), 8 player models + non-player rigs, hands module API,
  armor/menu/pickup gaps.

### 5.4 Tracker rows required after evidence

- `BACKLOG_STATUS.md`: add D35 row (this request stream: modules + tests +
  captures), honest note that engine wiring remains until captures pass.
- `TODO.md`: new section "User request 2026-12-30: forest code handover"
  with checkboxes for each delivered module/test and open integration items.
- Update `MASTER_PLAN_BREAKABLE_WORLD_AND_EDITOR.md` only when an item lands
  per protocol; do not invent status.

## 6. Quick reference: key paths

- Build: `CMakeLists.txt`, `CMakePresets.json` (presets windows-x64-debug,
  windows-x64-release, windows-x64-release-work).
- Engine: `src/main.cpp` (viewmodel ~5780-5950, traversal sync ~13043,
  updateTraversalElements ~13134, updateMountedHorse ~13269),
  `src/meshlet.cpp` (setupViewmodelMesh ~4627, updateSandboxInstancesAndTlas
  ~3847, updateSkinnedBodies ~5648, fillCrackParams ~16666,
  applyDetachedChunks ~16705, recordFrame viewmodel ~11107-11175),
  `src/accel_struct_manager.cpp` (recordTlasUpdate ~747),
  `src/destruction.{h,cpp}`, `src/rigged_model.{h,cpp}`,
  `src/traversal.{h,cpp}`, `src/combat.{h,cpp}`,
  `src/game_profile.{h,cpp}`, `src/character_creation.{h,cpp}`,
  `src/game_ui.{h,cpp}`, `src/editor_command.{h,cpp}`.
- Shaders: `shaders/viewmodel.{vert,frag}.glsl`, `shaders/local_damage.glsl`,
  `shaders/rt_alpha.glsl`, `shaders/foliage_sway.glsl`,
  `shaders/resolve.frag.glsl`, `shaders/contact_blend.glsl` (to add).
- Generators/tools: `tools/gen_castle_town.py`, `tools/build_castle_gate.py`,
  `tools/build_medieval_assets.py`, `tools/ue_export_hemlock.py`,
  `tools/pack_hemlock_ue.py`, `tools/build_hemlock_firs.py`,
  `tools/build_forest_assets.py`, `tools/build_log_assets.py`,
  `tools/build_house_heightmaps.py`, `tools/extend_castle_foundation.py`.
- Data: `assets_src/packs/` (152 packs), `assets_src/rigged/` (roster +
  `anim_library.glb`), `projects/templates/hemlock_castle_town.scene.json`,
  `build/tests/hemlock_ue_assets.json`, `build/tests/hemlock_layout.json`.
- Docs: `docs/PLAYER_MODELS.md`, `docs/references/hemlock_forest/REFERENCE.md`,
  `BACKLOG_STATUS.md`, `TODO.md`, `DEFECTS.md`.
