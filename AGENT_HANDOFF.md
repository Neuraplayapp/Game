# Handoff, 30 December 2026

Two scenes were added to the menu:
- **Hemlock Forest**: only models from the project's own `assets_src`, by name. Missing ones are skipped.
- **Hemlock Forest (built-in models)**: same world with the simple models in `packs/zzzzzzzz_builtin_*`.

## Keys on foot
| Key | Does |
|---|---|
| 1-9 | take an item from the bag in hand (tools, weapon, shield, seeds, bucket) |
| Left mouse | use it: chop, break, dig, till, sow, water |
| Right mouse | spade or pickaxe: put earth back; sword or shield: block |
| E | pick up, harvest, sleep in a bed, doors, mount |
| I | bag, armour, crafting |
| B | build mode; stops placing |
| On the horse: W S A D, Shift, Space | ride, gallop, jump |

## Where things are
| What | Where |
|---|---|
| Items, recipes, crops, starting kit | `projects/the_medieval_experience/game.json`, `survival` |
| Rules for them | `src/survival.*`; in the game: "held items, crafting, farming" in `src/main.cpp` |
| Rider sway, sliding, stagger | `updateRider` in `src/main.cpp` |
| Breaking, felling, roads | `src/breakage.cpp`; cutting any mesh: `src/mesh_fracture.*`; hardness table `kindOf` |
| Forest and village layout | `tools/gen_hemlock_forest.py` (`--built-in` for the second version) |
| Placing by name with real sizes | `dressing` in a scene file, `MeshletRenderer::placeDressing` |
| Player progress | `saves/<scene>.player.txt`, every 30 s and on exit |

To place another model: change its name in `game.json` or the scene file.
`dressingDensity` (0..1) in the settings thins plants if the frame rate needs it.
Road surface: `"surface"` in `hemlock_castle_town.scene.json`; `zzzz_floor_cobble` is the old one.

## Checked
Linux, software Vulkan, simple stand-in models: both forests, the town, a start without any models,
crafting, farming, digging, placing, sleeping, riding into a wall, felling a 23 m tree (the cut also
under AddressSanitizer), 18 unit tests, all shaders compiled and validated.

## Not checked
- MSVC build, NRD and DLSS, any real GPU, frame rate.
- Any of the real models: sizes, trunk positions, horse clips, how the four views match the references.
- Mouse and keyboard play; the systems were driven by script commands (`survival ...` in `--script-hotkeys`).
- Saving a scene with broken objects and loading it again; armour on other skeletons than the tested one.
- Seven unit tests that need SDL, Lua, stb or fastgltf headers were not built here.

## Not done
- Animals stand and graze; they do not roam or flee. One horse can be ridden.
- The hoe uses the spade model. The bed, stick, sword and shield are built-in shapes.
- No saddle or reins model, no hunger, no trading.

`packaging/release_signing_key.pem` in the project is a private key: replace it and keep it out of zips.
