# The Medieval Experience — game content pack

This folder is GAME content, not engine content. The engine (`src/`) contains no
game assets: it reads `game.json` (a generic game profile) and draws the hand
sets, textures and progression named here. Swapping this folder swaps the game.

## First-person hands progression

`game.json -> firstPersonHands`:

| id | label | when shown | meshes | textures |
| --- | --- | --- | --- | --- |
| `bare_hands` | Bare hands | default (no armor) | `assets/hands/male_arm_{l,r}.obj` | `assets/textures/hands_skin` (4K) |
| `knight_gloves_1` | Knight gloves 1 | armor equipped | `assets/hands/knight_glove.obj` + `assets/hands/knight_sleeve_{l,r}.obj` | `assets/textures/hands_knight`, `assets/textures/knight_sleeve` |

`progression` lists the stages in order (`bare_hands` -> `knight_gloves_1`).
`armorSet` names the set used when the player wears armor. In game, toggle
armor with the `armor` script token or `--optics armorEquipped=true`; the
viewmodel rebuilds with the matching hand set (weapons and tools stay the same).

## Assets

- `assets/hands/male_arm_l.obj`, `male_arm_r.obj` — bare male arms from
  `D:/assets/malehand_low.fbx` / `malehand_obj.obj`, exported in metres in a palm
  frame (origin at the palm centre, +X toward the shoulder, +Z out of the palm)
  with cylindrical skin UVs. Rebuild with `tools/export_male_arms.py` (Blender).
- `assets/textures/hands_skin/albedo.png` — 4096 skin map built from the
  MakeHuman CC0 male skin atlas by `tools/make_game_skin.py`.
- `assets/hands/knight_glove.obj` — instructed cgtrader medieval gauntlet
  (`assets_src/rigged/knight_hands/cgtrader_optimized_Medieval_Hands.fbx`).
- `assets/textures/hands_knight/` — authored gauntlet atlas (albedo, normal,
  roughness, AO).
- `assets/hands/knight_sleeve_{l,r}.obj` — knight tunic sleeves extracted from
  `knight_templar.glb` (`tools/export_arm_sleeve.py`), `assets/textures/knight_sleeve`.

## Playable demo

`game.json -> demo` lists the finished world-edited scenes that make up the
playable demo (`startScene` = `keep_courtyard`). Each entry is
`{ id, title, sceneFile }` pointing at a scene manifest under
`projects/templates/`.

- Launcher: the Scene Selector shows a highlighted "PLAYABLE DEMO" section with
  a Play button per scene.
- Script / CLI: the `demo` script token starts the `startScene`.

Starting a demo scene loads that manifest, switches to walk mode, first-person
camera and the viewmodel on, and resets equipment to the start of the
progression (bare hands). Toggling armor (`armor` token or
`--optics armorEquipped=true`) upgrades the hands to Knight gloves 1; the
weapons and tools stay the same.
