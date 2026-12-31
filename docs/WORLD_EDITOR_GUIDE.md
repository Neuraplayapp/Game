# World Editor guide: asset tabs, precise placement, projects, fly view

## Opening the editor

Launch `vk_triangle.exe` and pick a world in the World Creator hub, then press
`Launch Editor` (or `Tab` in the editor to open the Workspace drawer). The
drawer has four top tabs: `Assets`, `Terrain`, `Break`, `Projects`.

## Asset browser (Assets tab)

Twelve ordered categories cover every placeable asset (procedural kit, building
kit, Poly Haven packs, Hemlock Forest pack, Medieval Houses pack, stair packs,
characters, lights/water/decals):

1. All
2. Structures - walls, floors, roofs, doors, fences, kit pieces, stairs
3. Buildings - houses, great hall, library, palace, dungeon, keep, pier
4. Paths & Ground - flagstone, cobble, pebble, road, pathway, ground tiles
5. Hemlock Forest - UE Hemlock Forest hemlocks, ferns, grass, flowers, logs, rocks, scatter
6. Trees & Plants
7. Rocks & Cliffs
8. Props & Furniture
9. Food & Decor
10. Tools & Weapons
11. Characters & Creatures
12. Lights, Water & FX

The tab strip wraps so every category is visible at once; the selected tab's
count and description show under the tabs. Use `Search` to filter inside a
category, click a card to select (LMB places at the crosshair, RMB opens the
context menu, Ctrl+click toggles a favourite).

In the interactive editor the whole 42-piece courtyard/inn/cannon building kit
is preloaded so those pieces are in the Structures/Props tabs. Scripted
`--frames` runs keep the lazy manifest-only load.

## Precise placement

Open `Precise placement` in the Assets tab:

- Tick `Exact transform` to move the placement ghost to the numeric fields
  instead of the crosshair raycast. LMB then commits that exact ghost.
- `Base X Y Z` is the asset's bottom-centre contact point (the lowest point of
  the rotated/scaled bounds), so `Y` is the floor height for that spot.
- `Yaw deg`, `Pitch deg`, `Roll deg`, `Scale` set the orientation and size.
- `Place at exact transform` commits directly; `Copy from selected` loads the
  base position, yaw and scale of the currently selected object into the fields.

Script token: `placeat <asset> <x> <y> <z> [yaw] [pitch] [roll] [scale]`.

## Stairs

The downloaded staircases were moved to `D:/Assets/stairs/` and imported as
packs:

- `zzzzzz_stairs_stone` - `stairs_stone`, 1.93 x 0.82 x 2.09 m, 14,539 tris,
  BaseColor/Metallic-Roughness/Normal maps.
- `zzzzzz_stairs_classic` - `stairs_classic`, 7.38 x 4.49 x 3.27 m, 20,490
  tris, two stone materials.

Both are in the `Structures` tab (search `stairs`). Re-import with
`tools/import_stairs_assets.py` (Blender 5.3 headless).

## Projects and save state (Projects tab)

Saved worlds live in `projects/worlds/<slug>.scene.json` with a
`<slug>.project.json` metadata sidecar (name, description, created/modified
time, object count, terrain summary). They also appear in the hub's scene
list.

- `Save project` writes the current world to the named project (overwrites
  when the same name exists).
- `Save as copy` writes a new project with a unique `_copy` name.
- `New world` resets to a fresh starter world with an empty project name.
- `Open selected` / double-click a row loads a saved world.
- `Duplicate`, `Rename selected`, `Delete selected` (two clicks to confirm).
- The header shows the active project and a live `saved` / `UNSAVED CHANGES`
  state computed from the world manifest hash, plus objects, undo steps, last
  save time and the quick-save path.
- `F6` saves the active project (metadata and save state included); `F7`
  reloads it from disk; `F8` resets the starter site.

Script tokens: `projectlist`, `projectstatus [tag]`, `projectsave <name>[|description]`,
`projectsavecopy <name>[|description]`, `projectopen <slug>`, `projectnew <name>`,
`projectdelete <slug>`, `projectrename <slug> <new name>`, `projectduplicate <slug> <new name>`.

## Fly view

The editor/hub fly camera never draws the rigged player avatar or the first-person
hand/tool viewmodel; the avatar is parked while hidden. The viewmodel is only
shown in walk mode with the first-person camera. `flycheck` logs the state for
scripted checks.
