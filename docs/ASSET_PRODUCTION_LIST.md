# Asset production list — photoreal medieval armour, weapons, characters, cliffs

Status date 2026-12-30. Every asset in this list is produced by the TRELLIS.2
pipeline (`tools/trellis_generate.py` / `tools/trellis_batch.py`, prompts in
`tools/trellis_prompts.py`) and wired to the engine equipment contract
(`src/asset_contract.h`, `src/worn_armor.h`, `src/character_creation.h`).

Legend: `[J]` job already defined in `tools/trellis_jobs.json` (68 jobs) and
`tools/trellis_jobs_hd.json`; `[N]` new job to add to `tools/trellis_prompts.py`;
`[R]` Blender rig/fit work; `[E]` engine integration work; `[T]` automated test.

## 0. Safety and throughput rules (do not crash the 16 GB box)

- TRELLIS.2 runs `1024_cascade` by default (measured peak 6.1 GiB VRAM) with a
  4096 px PBR bake and 1M-vertex decimation target; `1536_cascade` (peak
  15.8 GiB) is opt-in only and never in the job lists.
- `tools/trellis_batch.py` enforces a hard headroom gate: it aborts before
  loading SD3.5 or TRELLIS.2 if less than 14 GiB GPU memory is free, and before
  every reference draw if less than 5 GiB is free. The game / engine window must
  be closed during a batch.
- One job at a time, one asset per pipeline load (flow models are freed before
  decode to keep CPU commit low).
- Timing: SD3.5 reference ~25-35 s per image (1024 px); TRELLIS.2 1024_cascade
  ~5 min per asset plus 80 s load. 68 jobs: ~45 min references, ~7 h assets
  (run in chunks of 8-12 jobs, never unattended overnight with other apps open).

## 1. Armour sets — 4 styles x 8 slots = 32 jobs `[J]`

All pieces are modular: one GLB per slot, each independently equippable and
unequippable, skinned to the knight's shared 53-joint MakeHuman skeleton
(`knight_templar` joint order), registered as `supportTag: character_part`,
`character: knight_templar`, `partCategory: armor`, `equipSlot`, `itemId`,
`displayName`.

| Slot | Piece | `equipSlot` | Item id pattern | Height |
| --- | --- | --- | --- | ---: |
| 1 | Great helm | `head` | `armor_<style>_helm` | 0.36 m |
| 2 | Cuirass + plackart + faulds | `chest` | `armor_<style>_cuirass` | 0.62 m |
| 3 | Pauldron pair | `shoulders` | `armor_<style>_pauldron` | 0.30 m |
| 4 | Gauntlet pair | `hands` | `armor_<style>_gauntlet` | 0.32 m |
| 5 | Leg harness (cuisses, poleyns, greaves) | `legs` | `armor_<style>_legs` | 0.62 m |
| 6 | Sabaton pair | `feet` | `armor_<style>_boots` | 0.30 m |
| 7 | Tasset belt | `waist` | `armor_<style>_tassets` | 0.45 m |
| 8 | Backplate | `back` | `armor_<style>_backplate` | 0.60 m |

Styles (`<style>`):

| Style key | Period inspiration | Metal | Details |
| --- | --- | --- | --- |
| `gilded_cross` | Gothic 14th-century knight | Black oil-quenched steel | Raised polished gold cross, gold filigree scrollwork, gilt rivets |
| `black_sun` | Gothic 15th-century knight | Blackened satin steel | Golden sunburst emblem, radiating chased rays, antique brass trim |
| `royal_lion` | Ceremonial 15th-century paladin | Dark mirror-polished steel | Golden heraldic lion rampant, gold filigree borders |
| `bright_steel` | Ornate 15th-century field armour | Bright polished silver steel | Raised gold heraldic ornaments, gold grapevine filigree, gold-inlaid borders |

## 2. Helmet variations — 5 jobs `[J]` + more `[N]`

Bright steel + gold, same period forms (all `equipSlot: head`, item ids
`armor_bright_steel_helm_<form>`):

- `[J]` `bascinet` with hinged snout visor and mail aventail
- `[J]` `armet` close helmet with hinged cheekpieces and bellows visor
- `[J]` `sallet` with long swept tail and visor bar
- `[J]` `barbute` with Y-shaped face opening
- `[J]` `kettlehat` with wide brim
- `[N]` `houndskull` bascinet (pointed visor), `close_helm`, `frogmouth`,
  `nasal_helm`, `spangenhelm`, `visored_sallet`, `tournament_helm`
- `[N]` same seven forms in `gilded_cross`, `black_sun`, `royal_lion`

## 3. Beards, hair and face parts — list `[N]` + `[R]` + `[E]`

Modular character parts, `partCategory: hair`, `equipSlot: face` (`[E]` needs a
dedicated face/hair layer so a beard can coexist with a helmet; currently the
engine has one item per armour slot and `head` is taken by the helm).

- `[N]` `beard_short_stubble`, `beard_short_boxed`, `beard_full`,
  `beard_full_forked`, `beard_braided_ring`, `beard_braided_long`,
  `moustache_handlebar`, `moustache_imperial`, `goatee`, `sideburns`
- `[N]` character-specific: `dark_magician_long_beard` (black, forked),
  `dark_magician_goatee`, `wizard_grey_beard`, `viking_braided_ginger`,
  `dwarf_braided_beard` (dwarf_hair already exists), `townsman_stubble`
- `[N]` hair: `hair_long`, `hair_short`, `hair_bald_crown`, `hair_ponytail`,
  `hair_topknot`, `hair_hood_under` (hidden under hoods)
- `[R]` rig each beard/hair piece 100% to `head` bone, root at the skull base,
  same transform as the MakeHuman head so it drops onto any of the 8 bodies.
- `[T]` verify jaw/chin clearance in pose (head nod, talk) with capture.

## 4. First-person-view (FPV) arms — list `[N]` + `[R]` + `[E]`

Sets for `projects/the_medieval_experience/game.json` `firstPersonHands.sets`;
each set = right/left gauntlet-arm OBJ + sleeve OBJ in the canonical palm frame
(origin palm centre, +X to shoulder, +Z out of palm, +Y across palm) with
texture sets, roughness, metallic, twoHanded flags.

- `[N]` `gilded_cross_gauntlets` (blackened plate + gold cross, mail sleeve)
- `[N]` `black_sun_gauntlets` (blackened plate + brass sunburst)
- `[N]` `royal_lion_gauntlets` (polished steel + gold lion, red cloth sleeve)
- `[N]` `bright_steel_gauntlets` (polished silver plate + gold trim)
- `[N]` `viking_bracers` (leather + iron), `archer_leather_gloves` (exists as
  `knight_gloves_1` base, needs variants), `monk_sleeves`, `wizard_sleeves`,
  `dark_magician_sleeves` (black robe + gold runes), `dwarf_arms` (matches the
  dwarf rig; arms are separate from body)
- `[N]` pose variants in the closed grip for sword, axe, mace, poleaxe, spear,
  shield strap (left), torch (reuse `export_hands_grip.py` pattern)
- `[E]` add the new sets to `game.json` `firstPersonHands.sets`, map each armour
  style -> hand set, verify in-game viewmodel capture at 720p.

## 5. Weapons — 8 jobs `[J]` + planned `[N]`

Current `[J]` weapons:

| Item | Style | Class | Height |
| --- | --- | --- | ---: |
| `weapon_gilded_cross_longsword` | gilded_cross | Longsword | 1.20 m |
| `weapon_black_sun_battleaxe` | black_sun | Battle axe | 0.95 m |
| `weapon_black_sun_flanged_mace` | black_sun | Flanged mace | 0.85 m |
| `weapon_royal_lion_dagger` | royal_lion | Rondel dagger | 0.45 m |
| `weapon_royal_lion_spear` | royal_lion | Knightly spear | 1.90 m |
| `weapon_gilded_cross_warhammer` | gilded_cross | War hammer | 0.95 m |
| `weapon_bright_steel_longsword` | bright_steel | Longsword | 1.25 m |
| `weapon_bright_steel_poleaxe` | bright_steel | Poleaxe | 1.70 m |

Planned class list (`[N]`, name `weapon_<style>_<class>` for the 4 styles):

- Swords: `arming_sword`, `longsword`, `bastard_sword`, `greatsword`
- Daggers: `rondel_dagger`, `baselard`, `stiletto`
- Axes: `battleaxe`, `bearded_axe`, `dane_axe`
- Blunt: `flanged_mace`, `spiked_mace`, `war_hammer`, `bec_de_corbin`
- Polearms: `spear`, `pike`, `halberd`, `poleaxe`, `glaive`, `bill`
- Ranged: `longbow`, `recurve_bow`, `crossbow`, `quiver_bolts` (bow/crossbow
  need string + arrow handling `[E]`)
- Staves (magician/NPC): `dark_magician_staff` (black shaft, gold serpent curl,
  glowing orb), `wizard_staff`, `quarterstaff`, `shepherd_crook`
- `[E]` weapon socket: item id -> weapon asset GLB, attach to the hand socket
  on the rigged character (`rigged_model.h` named attachment sockets), grip
  offset constant + forward dot-product test (`<1 deg`) per weapon.

## 6. Shields — 4 jobs `[J]` + planned `[N]`

- `[J]` `shield_gilded_cross_kite` (1.00 m), `shield_black_sun_heater` (0.82 m),
  `shield_royal_lion_round` (0.80 m), `shield_bright_steel_heater` (0.86 m)
- `[N]` `buckler_small` (0.35 m, every style), `pavise_tall` (1.3 m, town
  guard / archer), `tower_shield` (1.2 m), `huscarl_round` (0.9 m, viking),
  `crusader_kite` and `teardrop_kite` variants for each style
- `[E]` shield arm socket + first-person shield placement (`setPlayerShield`).

## 7. Characters and NPCs

### 7.1 The knight (assembly target, `[R]` + `[E]` + `[T]`)
- Base body: `knight_templar` (existing, 53-joint MakeHuman `game_engine` rig,
  `anim_library.glb` 92 clips).
- Equip any combination of the 32 armour pieces (3 black/gold/dark sets + the
  bright steel set), 5 bright-steel helmets and 4 shields.
- `[R]` Blender script `tools/rig_knight_parts.py`: import each piece GLB and
  the `knight_templar` GLB, bind the piece to the same armature (skinning:
  rigid plates 100% to their bone; cuirass -> spine02/chest, pauldrons ->
  clavicle/upper-arm with 50/50 blend, gauntlets -> hand, legs -> thigh + shin
  with knee blend, sabatons -> foot, tassets -> pelvis/thigh, backplate ->
  spine02/chest, helm -> head), verify joint list/order identical to
  `knight_templar`, export GLB with one skin.
- `[R]` `tools/assemble_knight_preview.py`: render the full knight in each set
  (4 views), plus mixed set, for acceptance captures.
- `[T]` engine scripted test: all pieces attach (`[part] attached ... slot=...
  item=...`), toggle each slot off/on (unequip/equip) and confirm the part
  disappears and returns; walk/idle/attack animation with full set (no
  interpenetration in log/capture).
- `[E]` `projects/the_medieval_experience/character_creation.json`: add the
  armour options to `knight_templar` (kind `part`, slot, item) and weapon
  options (kind `weapon`).

### 7.2 Dark magician (new rigged character, `[N]` + `[R]` + `[E]`)
- `[N]` `dark_magician` body: MakeHuman male, pale gaunt skin, black robe; keep
  the same 53-joint rig and anim library (so it can be a player/NPC model).
- `[N]` parts: `dark_magician_hood`, `dark_magician_robe`, `dark_magician_mantle`
  (gold-embroidered black), `dark_magician_sash`, `dark_magician_bracers`,
  `dark_magician_boots`, `dark_magician_collar`, `dark_magician_orb` (hand prop),
  `dark_magician_staff` (weapon).
- `[N]` FPV sleeves set (section 4).

### 7.3 NPC roster (additions beyond the existing 8 players + dwarf)
Existing: `knight_templar`, `viking_warrior`, `archer_forester`, `wizard`, `monk`,
`noblewoman`, `peasant_woman`, `townsman_blacksmith` (+ `dwarf`).
New NPC archetypes (`[N]` body + outfit parts + 1 weapon, same rig):

| NPC | Outfit | Weapon / shield |
| --- | --- | --- |
| `dark_magician` | black/gold robe, hood, mantle | dark staff, orb |
| `dark_acolyte` | hooded black tunic, cloth mask | dagger, cursed orb |
| `town_guard` | bright steel helm + cuirass + tabard | halberd, heater shield |
| `bandit_brigand` | leather jerkin, hood, wraps | bearded axe, buckler |
| `merchant` | rich wool coat, cap, pouch | dagger |
| `innkeeper` | apron, rolled sleeves | club |
| `beggar` | ragged cloak, hood | none |
| `bard` | feathered cap, doublet | lute (prop) |
| `hermit` | rough fur cloak, long grey beard | wooden staff |
| `gravedigger` | dark coat, shovel | spade |
| `knight_black_sun` | black sun set | flanged mace, heater shield |
| `knight_gilded_cross` | gilded cross set | longsword, kite shield |
| `knight_royal_lion` | royal lion set | spear, round shield |
| `knight_bright_steel` | bright steel set | poleaxe, bright heater |

Each NPC: `[T]` verify idle/walk/run/death in the engine and that parts attach
with `[part] attached`.

## 8. Cliffs, coast, valleys, outcrops, seabed — 19 jobs `[J]` + planned `[N]`

Existing 15 `[J]`: `cliff_sea_stack_a` (9 m), `cliff_wall_a` (5.5), `cliff_outcrop_a`
(2.8), `cliff_arch_a` (5), `cliff_ledge_a` (3.5), `cliff_boulder_cluster_a` (2.4),
`cliff_shore_headland_a` (8), `cliff_shore_low_shelf_a` (2.2),
`cliff_shore_tide_pool_a` (1.8), `cliff_valley_gorge_a` (7),
`cliff_valley_slope_b` (4.5), `cliff_outcrop_granite_b` (3), `cliff_outcrop_c`
(2.6), `seabed_reef_a` (2), `seabed_boulder_cluster_a` (1.6).

New large cliff walls `[J]` (kept separate from the smaller rocks):

| Job | Height | Form |
| --- | ---: | --- |
| `cliff_wall_giant_a` | 15 m | Towering sandstone cliff wall, deep fissures, ledges, buttresses |
| `cliff_wall_coastal_b` | 12 m | Coastal slate/greywacke wall, wave-cut notch, barnacles, kelp, salt |
| `cliff_wall_gorge_c` | 10 m | Gorge wall of limestone/shale slices, overhangs, ferns |
| `cliff_escarpment_d` | 14 m | Stepped sandstone escarpment, towers, fallen boulders |

Further environment `[N]`: `cliff_arch_coastal` (wave-cut arch, 8 m),
`cliff_wall_giant_b` (layered granite, 18 m), `cliff_overhang_cave`, `sea_stack_pair`,
`cliff_shore_cove` (curved beach cove wall), `seabed_kelp_rock`, `seabed_pebble_bed` (2x2 m
flat), `cliff_snowline_crag`, `cliff_basalt_columns_b` (columnar basalt wall).

`[T]` per cliff: grounding test (base pivot on y=0, footprint footprint radius
logged in meta, no slab look), placement capture in the engine; road/edge blend
rules do not apply (these are terrain objects, placed on terrain like `boulder_01`).

## 9. Engine contract checklist for every shipped asset

- Root: `assets_src/models/<name>/<name>.glb` (props) or
  `assets_src/rigged/<name>/<name>.glb` (characters/parts), meta sidecar, entry
  in `assets_src/ASSETS_MANIFEST.json`.
- Axes: glTF +Y up, front +Z, pivot base contact centre on y=0, metres.
- Static props: `verify_glb` (POSITION/NORMAL/TEXCOORD_0, `baseColorTexture` +
  `metallicRoughnessTexture`, non-degenerate footprint, base/height/pivot).
- Character parts: `supportTag: character_part`, `character`, `partCategory`,
  `equipSlot`, `itemId`, `displayName`, `rigged: true`, joint order identical to
  the owner character, `maxTriangles: 300000` (or 600000 for full characters).
- Props: `supportTag` weapon/shield/terrain_cliff/terrain_seabed, collider
  convex for weapons/shields/armour, mesh for cliffs, `snapGridMeters`.
- Tests: `tools/tests/verify_trellis_asset.json` (loads the regenerated chest
  and checks PBR), add `verify_knight_parts.json` (attach + unequip all slots),
  `verify_cliff_wall.json` (grounding/placement), and an NPC roster smoke.

## 10. Order of work (next runnable steps)

1. `--stage refs` for the 68 jobs (45 min, guard active): 68 reference PNGs into
   `D:/ASSETS/trellis_assets/refs`. Review sheet per group.
2. TRELLIS.2 asset batch, armour first (`--only` group names are not supported;
   use the job list order and `--only` names): 32 armour pieces + 5 helms
   (~3 h), then weapons/shields (12, ~1 h), then cliffs (19, ~1.5 h).
3. Blender rig of the 37 character parts (`tools/rig_knight_parts.py`) and the
   full-knight render + unequip test.
4. Dark magician + NPC bodies and outfits; FPV arm sets; beards/hair layer.
5. Large cliff walls + remaining environment variants; engine placement tests.

## 11. Expansion request 2026-12-30 (recorded; all jobs now in `tools/trellis_jobs.json`, 112 jobs total)

Every item below is already a job in `tools/trellis_prompts.py` / `tools/trellis_jobs*.json`
(all `1024_cascade`, 4096 px PBR, 1M target, terrain/tool jobs `remesh: false`).
Status `[R]` = reference image generated, `[3]` = 3D GLB done, blank = queued.

| Request | Job ids | Status |
| --- | --- | --- |
| Plain steel (silver-ish shiny) armour set | `armor_plain_steel_{helm,cuirass,pauldron,gauntlet,legs,boots,tassets,backplate}` (group `05_armor_set_plain_steel`) | queued |
| Shoreline stones, 2 photoreal styles | `stones_shore_granite_a` (wet rounded granite/barnacles), `stones_shore_slate_b` (angular slate shingle) | queued |
| Photoreal canyon cliffs, vertical ridges (gray + brown), game placement | `cliff_canyon_gray_a` (18 m), `cliff_canyon_brown_b` (16 m), `cliff_canyon_gray_c` (14 m) | queued |
| Swords, 5 variations | `weapon_plain_steel_sword_{arming,longsword,bastard,greatsword,falchion}` | queued |
| Spears, 3 variations | `weapon_plain_steel_spear_{short,boar,pike}` | queued |
| Tools: axe, pickaxe, rake, scythe, anvil, blacksmith oven, cooking pot, apron | `tool_wood_axe`, `tool_pickaxe`, `tool_rake_wood`, `tool_scythe`, `tool_blacksmith_anvil`, `tool_blacksmith_forge`, `tool_cooking_pot` (group `08_tools`); blacksmith apron `wardrobe_09_apron_blacksmith` (group `11_wardrobes`) | queued |
| Bow and arrow, leather quiver, crossbow | `weapon_longbow_yew`, `ammo_arrows_medieval`, `quiver_leather_medieval`, `weapon_crossbow_steel` (group `13_ranged`) | refs done, 3D queued |
| 8 medieval wardrobe sets (leather, tan leather, cloth, noble) | `wardrobe_01_wool_tunic`, `_02_linen_shirt`, `_03_leather_jerkin`, `_04_tan_leather`, `_05_traveler_cloak`, `_06_merchant_coat`, `_07_noble_doublet`, `_08_noble_gown` (group `11_wardrobes`) | queued |
| Knight base body, male, photoreal detailed face/body/arms/legs, nude | `char_knight_male_base` (group `12_characters`) | queued |
| Female equivalent, nude | `char_knight_female_base` | queued |
| One full knight in the generated armour | `char_knight_full_bright_steel` + Blender assembly of the real pieces (`tools/assemble_knight_preview.py` to write) | queued |

Note on the tools list: the request sent "axe" twice; covered by `tool_wood_axe`
(felling axe) plus the existing battle axe `weapon_black_sun_battleaxe`. The
blacksmith apron is `wardrobe_09_apron_blacksmith` (leather apron, sleeveless,
bib and crossed straps) in the wardrobe group.

3D done so far (2026-12-30): bright-steel great helm, bascinet, armet, sallet,
barbute, kettle hat, cuirass (7 armour GLBs) + storage chest; references done
for 5 more bright-steel pieces (gauntlet, legs, boots, tassets, backplate,
spaulder, poleaxe, heater shield), 4 cliff walls, longsword.
