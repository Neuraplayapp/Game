# Player models and interaction animations

Audit and cleanup pass, 2026-12-28.

## Player roster (8 selectable humanoids)

The player-character selector now lists only the texturable MakeHuman humanoids that share the 53-joint rig and the retargeted animation library. Fauna (`chicken`, `rooster`, `deer_male`, `deer_female`, `horse`, `horse_realistic`), the creature `iron_stalker`, and the untextured `dwarf` (which keeps `animLibrary: false`) no longer appear in the player roster.

![Player model contact sheet](player_models/contact_sheet.png)

| Model | Role / outfit | Source GLB | Vertices | Triangles | Textures | PNG |
| --- | --- | --- | ---: | ---: | ---: | --- |
| `knight_templar` | Templar knight: nasal helm, mail-look tunic, boots; baked crude sword stripped at load | `assets_src/rigged/knight_templar/knight_templar.glb` | 163,556 | 311,808 | 11 | ![knight_templar](player_models/knight_templar.png) |
| `viking_warrior` | Viking warrior: horned helm, mail tunic, beard, war hammer | `assets_src/rigged/viking_warrior/viking_warrior.glb` | 141,999 | 243,720 | 14 | ![viking_warrior](player_models/viking_warrior.png) |
| `archer_forester` | Forester/archer: leather helm, tunic and sash, bow and dagger | `assets_src/rigged/archer_forester/archer_forester.glb` | 102,703 | 187,176 | 17 | ![archer_forester](player_models/archer_forester.png) |
| `wizard` | Elder wizard: blue robe, pointed hat, beard, orb sceptre | `assets_src/rigged/wizard/wizard.glb` | 83,127 | 149,184 | 14 | ![wizard](player_models/wizard.png) |
| `monk` | Hooded monk: brown robe with rope belt, leather shoes | `assets_src/rigged/monk/monk.glb` | 128,868 | 241,688 | 11 | ![monk](player_models/monk.png) |
| `noblewoman` | Noblewoman: red gown, braided bun | `assets_src/rigged/noblewoman/noblewoman.glb` | 252,289 | 481,488 | 12 | ![noblewoman](player_models/noblewoman.png) |
| `peasant_woman` | Peasant woman: patterned blouse, long skirt, braided hair | `assets_src/rigged/peasant_woman/peasant_woman.glb` | 119,678 | 210,648 | 11 | ![peasant_woman](player_models/peasant_woman.png) |
| `townsman_blacksmith` | Townsman/blacksmith: flat cap, tunic and sash, hammer | `assets_src/rigged/townsman_blacksmith/townsman_blacksmith.glb` | 110,113 | 202,224 | 13 | ![townsman_blacksmith](player_models/townsman_blacksmith.png) |

All eight use the MakeHuman `game_engine` skeleton (53 joints, A-pose bind), `assets_src/rigged/anim_library.glb` (92 clips), and embed their own 1K-2K PBR atlases.

### Non-player rigged assets (still in the project, not selectable as player)

| Asset | Why it is not a player model |
| --- | --- |
| `dwarf` | Textures are missing in the source FBX (flat colours only); `animLibrary: false`. Left in the asset library as an NPC/pipeline candidate, not offered as a player. |
| `iron_stalker` | Non-humanoid creature with its own 298-joint rig and 9 clips. |
| `chicken`, `rooster`, `deer_male`, `deer_female`, `horse`, `horse_realistic` | Fauna rigs (`supportTag: fauna`), not humanoid player rigs. |
| `knight_hands` | Raw FBX/blend/ZIP source for the first-person gauntlets; not a rigged third-person character. |

## Eye diagnosis and fix

**Do we have eye files?** Yes:

- Every humanoid GLB embeds `brown_eye`, a 1024x1024 sclera + brown iris + black pupil atlas. The same image is now also extracted once to `assets_src/textures/eyes/brown_eye.png` (610,817 bytes).
- The eye geometry is the `high-poly` primitive (4,187 vertices before cleanup): two textured eyeballs plus two outer cornea shells.

**Why all models looked eyeless:** the cornea shells map entirely into a transparent white disc in the bottom-right corner of `brown_eye` (alpha 0). They rely on glTF alpha blending, which the engine does not apply; they rendered opaque white and covered the real irises. Even the original Cycles previews in `D:/ASSETS/medieval/characters/rigged_makehuman/previews` show white eyes.

**Fix:**
- New `tools/fix_character_eyes.py` removes the 3,920 cornea triangles from each of the eight humanoid GLBs (eye primitive 8,160 -> 4,240 triangles), renames the material to `Human.eyes` and the mesh to `eyes`, and extracts the atlas to `assets_src/textures/eyes/brown_eye.png`.
- `src/scene.cpp` now recognises `hammer` as metal, `hat` as cloth, and `beard` / `moustache` / `braid` as hair; `Human.eyes` uses roughness 0.16.
- Originals are backed up under `build/tests/rigged_backup/`.

![Eyes close-ups](player_models/eyes_closeups.png)

Close-up verification: `build/tests/verify_player_eyes.png` (Viking Warrior, brown irises and pupils visible). Automated GLB check: `tools/tests/player_models/verify_eyes.py` -> PASS for all eight (`build/tests/verify_players_eyes_unit.log`).

## Full-detail rendering

All eight player metas had `maxTriangles: 20000`, which decimated MakeHuman meshes from 149k-481k triangles down to 20k at load. They are now `600000`, so every player model renders at its full source geometry (the engine log shows the exact triangle counts in the table above). Full-res meshes load faster than the decimated path (no meshoptimizer pass) and keep the fine eye, eyelid, hair and cloth silhouettes.

## Interaction animations

The shared clip library already contained the Mixamo door and opening takes; they are now wired to gameplay:

| Trigger | Clip key | Source clip | Behaviour |
| --- | --- | --- | --- |
| Toggle a door that swings toward the player (pull) | `openDoor` | `opening_door_inwards` | Plays the reach/pull window (0.56-0.94 of the 6.37 s take) over 1.35 s. |
| Toggle a door that swings away (push) | `openDoorOut` | `open_door_outwards` | Plays the push window (0.00-0.34 of the 4.10 s take) over 1.10 s. |
| Close a door | `openDoorOut` / `openDoor` | same takes | Opposite push/pull clip from the opening action. |
| Pick up a ground drop | `opening` | `opening` (from `Opening.fbx`) | Plays the reach/pick-up window (0.25-0.80 of the 4.80 s take) over 1.40 s. |
| Draw / sheath the sword (`H`) | `equip` / `unequip` | `sheathing_sword` / `sheath_sword_1` | Plays the draw or sheath clip instead of snapping stance. |

The door clip choice is computed from the leaf hinge offset, `openSign`, the closed transform and the player's position relative to the door centre (`src/main.cpp`, `tryTraversalInteract`). The long Mixamo takes are trimmed to their reach window and remapped across a responsive action time in `src/meshlet.cpp` (`interactionClipWindow`), mirroring the existing roll/jump window remapping.

Existing locomotion, jump, crouch, dodge, combat, bow and climbing paths are unchanged.

### Animation evidence

All of the following ran on the rebuilt shared Release `build/windows-x64-release/vk_triangle.exe` (2026-12-28 07:14):

- `tools/tests/verify_player_door_anim.json` PASS (`build/tests/verify_player_door_anim.log`): single cathedral door (swings away) logs `[player] anim -> openDoorOut (door open push=1 toward=0 handled=1)`, door reaches `open=1.00`; captures `build/tests/verify_player_door_anim_a.png` (push pose at the door) and `_b.png` (door open).
- `tools/tests/verify_great_hall_doors.json` PASS (`build/tests/verify_great_hall_doors.log`): double great-hall doors (swing toward the player) log `[player] anim -> openDoor (door open push=0 toward=1 handled=1)` and both leaves reach `open=1.00`.
- `tools/tests/verify_player_interaction_clips.json` PASS (`build/tests/verify_player_interaction_clips.log`): direct playback of `openDoor`, `openDoorOut` and `opening`, captures `build/tests/player_clip_idle.png`, `player_clip_opendoor_a/b/c.png`, `player_clip_opendoorout.png`, `player_clip_opening.png`.
- `tools/tests/verify_player_equip_anim.json` PASS (`build/tests/verify_player_equip_anim.log`): `[player] sword equipped anim=equip handled=1` and `[player] sword sheathed anim=unequip handled=1`; capture `build/tests/player_equip_a.png` shows the drawn sword and round shield.
- `tools/tests/verify_player_eyes.json` PASS (`build/tests/verify_player_eyes.log`), capture `build/tests/verify_player_eyes.png`.
- `tools/tests/verify_inventory.json` PASS: pickup still succeeds and logs `anim_opening=1`.
- `tools/tests/phase6_cathedral_door.json` and `tools/tests/verify_walk_stride.json` PASS.
- Debug validation `tools/tests/verify_player_debug_smoke.json` PASS (`build/tests/verify_player_debug_smoke.log`, 141.3 s): validation layers ON, 0 VUID / Validation Error, `togglesword` + `playerclip opening` logged on the Debug `build/windows-x64-debug/vk_triangle.exe`.

## Modular knight status

**No, there is no working modular knight in the project.**

- `knight_templar` is one skinned MakeHuman character whose 11 submeshes (body, helmet, tunic, pants, boots, eyes, eyebrows, eyelashes, teeth, tongue, baked sword) are fixed to one 53-joint skeleton. The baked sword is stripped at load. It is not an armor-piece kit.
- The inventory UI exposes six armor slots (Head, Shoulders, Chest, Hands, Legs, Feet) with seeded items, but only the Hands slot changes anything (it swaps the first-person viewmodel to Knight gloves 1). Equipping a helm/cuirass/greaves/boots does not exchange third-person geometry yet.
- On `D:/ASSETS` there is a separate high-poly knight source: `Knight.max`, `Knight.FBX` and `Knight.obj`. The FBX contains 140 separate mesh objects (e.g. two `Gauntlet_Armor_steel` parts, `Chinstrap_001`, `Mustache_H001`, `Sideburns_001`, boxes/cylinders), 448,478 vertices, 17 materials, 53 images, 0 armatures and 2 object-level actions; the OBJ is the same 140-group, 448,351-vertex static model with wire materials. It is unrigged, not imported into the project, and not set up as interchangeable armor with weights, so it is not a modular player knight today.

## Notes

- `knight_templar` was requested for removal, then held ("wait, don't remove it yet") until the eyes were fixed. It is still present as the default player and now renders with eyes at full detail; removal is pending your go-ahead.
- Source preview renders of the MakeHuman cast intentionally show the old white eyes because the cornea-shell issue exists in the source GLBs.
