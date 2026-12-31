# vk\_triangle master plan: a breakable photoreal world and its editor

23 dec. 2026 · @Sammy

## The plan in brief

Make one wall, one roof and one barrel break perfectly and survive save and load, then scale that to every asset. Breakability decides how assets are cooked, saved, edited and ray traced, so it comes before importing more rooms.

- **One rule for the world:** anything within the player’s reach is solid and breakable. Anything that cannot be made solid stays out of reach as a distant view.
- **One rule for the editor:** every change goes through one command system. That gives undo, multi-select, save, autosave and scripted tests from the same code.
- **One rule for assets:** nothing enters the game without passing the breakable asset cook described below.
- **Order:** fix what is broken, build the foundations, prove destruction in a test yard, finish the editor, then build the courtyard and inn. Library, palace, dungeon and horizon follow.
- **Parked until the courtyard and inn are done:** language-model NPCs, speech, frame generation, 8K textures everywhere, and the boss.

The existing asset plan starts by cooking the castle, fort, dungeon and gates. This plan changes that order: those files would need cooking again once the fracture format exists.

Sound, effects, fire, water, weather, foliage, gameplay, diagnostics and shipping are specified in World systems, using the same phases and gates.

The editor and game screens, and a fix for every gap in the interface audit, are in Interface.

The specification for photorealism and beauty, with a decision on every gap in the renderer summary, is in Visual fidelity.

All open work, with status and order, is in Backlog. Start there.

## What done means

These are proposed targets for one NVIDIA RTX card with 16 GB of memory, output at 4K through DLSS. Phase 0 measures today’s numbers and adjusts them once.

| Area | Target | Today (from the audit) |
| --- | --- | --- |
| Frame rate in the courtyard | 60 fps, 16.6 ms worst case in normal play | Not measured |
| Frame with a wall breaking | No frame above 25 ms | Not measured |
| First visible response to a hit | Same frame as the impact | Works for the pickaxe |
| Moving debris bodies | 1,000 awake, 8,000 asleep | 128 cap |
| Damage after save and load | Identical, down to each missing piece | Not saved |
| Editor undo | Every action, at least 500 steps | Terrain only, plus one delete |
| Longest editor freeze | 100 ms, any map size | Full rebuild blocks the screen |
| Crash recovery | Lose at most 60 seconds of work | Rotating autosave, no recovery prompt |
| Graphics memory | 13 GB peak, 3 GB spare | Not measured |

**“Totally breakable” has a floor.** Pieces down to about 10 cm are physics bodies. Smaller fragments, dust and splinters are particles that settle into decals or a rubble heap. No engine can keep every chip as a body, and players cannot tell the difference.

## Foundations

Four systems carry everything else. Each one closes several audit gaps at once. Phase 1 also adds two shared data layers, break events and world fields, so sound, dust, fire and weather can react to damage.

### 1. Stable IDs and one command system

- Every placed object gets a permanent 64-bit ID that survives save, load and undo. Pointers and array positions never leave their own system.
- Every edit is a command with `apply`, `revert`, `serialize` and `merge`. Dragging a gizmo merges into one step.
- Terrain CSG undo becomes a command type in the same history, so `Ctrl+Z` always undoes the last thing done.
- The editor UI, hotkeys, scripts and tests all issue the same commands. A test can then replay a building session without a mouse.

### 2. Versioned scene format

- A project folder holds the scene, its terrain operations, damage state, environment settings and a thumbnail.
- Every section carries a version number and an upgrade function. A saved scene from each version stays in the test set.
- Save writes to a temporary file, checks it, then swaps it in. Autosave runs every 60 seconds and keeps the last ten.
- Weather, sky and lighting are stored per scene. Personal settings such as key bindings and hotbar pins stay in config files.

### 3. Background jobs

- World generation, asset loading, texture upload, collision cooking and navigation builds become jobs with progress and cancel.
- The old world stays on screen until the new one is ready, then swaps between frames.
- Jolt supports this directly: [prepared bodies can be built on a background thread and added in one step](https://jrouwe.github.io/JoltPhysics/).

### 4. The breakable asset cook

One offline command turns a source file into a `.vkasset` folder. The same input and settings always give the same output.

1. **Normalize:** metres, Y-up or Z-up as the engine expects, pivot at the base, OpenGL or DirectX normals recorded per texture set.
2. **Validate:** closed solid mesh, wall thickness, flipped faces, missing textures, overlapping UVs. A failure blocks the asset and says why.
3. **Split into elements:** one wall bay, one beam, one door leaf, one roof section. An element is what the editor places and what structure is computed on.
4. **Fracture:** each element breaks into chunks by its material rules, with a hidden interior surface and interior material.
5. **Bond:** record which chunks touch, and the area of each contact. That is the structure graph.
6. **Build runtime data:** meshlets, detail levels, collision shapes, ray tracing data, thumbnail.
7. **Write metadata:** tags, material class, mass, toughness, licence, source file and what it is allowed to be used for.

The metadata file replaces the keyword guesses the asset browser uses now.

## Assets

The library has enough content for the slice, but most of it is not ready to break. This sorting is based on file names and the audit; the cook’s validation step makes the final call on each file.

### How each group is used

| Group | Files | Break treatment |
| --- | --- | --- |
| Test yard | 11-piece medieval kit, `wine_barrel_01` and `folding_wooden_stool` with their shards | First through the cook. The shards already exist, so they test the runtime early |
| Courtyard walls and gates | `modular_fort_01_8k`, `Modular+Medieval+Castle+Kitbash+Parts.fbx`, `large_castle_door_4k`, `large_iron_gate_8k` | Masonry walls, plank doors, bending iron. Best structural candidates |
| Houses | `Medieval+Houses+-+Modular.zip`, `half_timbered_pack_1` | Timber frame carries load; infill panels break out on their own |
| Inn | `Medieval_Inn.fbx.zip`, `Inn_RenderScene.zip` | Split the building into elements first (see below) |
| Dungeon | `DungeonAndPropsPack.blend` | Masonry set inside carved terrain, so broken walls expose earth |
| Hall, library, palace | `Classic+Great+Hall`, `SHC+Gothic+Library`, `Palace+Inside+` | Likely thin interior shells. Rebuild walls from the kit, keep the detail pieces |
| Scanned buildings | `eastnor_castle`, `mar_saba_monastery`, `st_giles_cripplegate` | Distant view only, unless a section passes the solid-mesh check |
| Furniture and food | Gothic, Classic and vintage sets, banquet sets | Furniture gets 5 to 15 chunks. Food and tableware get 2 to 6, or swap to a broken version |
| Trees and rocks | Fir, small trees, stumps, coast rocks, cliffs | Trunks snap and fall. Reachable rocks are carved as terrain, not as meshes |
| Animals and people | Horse, deer, hens, `SK_Dwarf`, `Iron-Stalker`, MakeHuman cast | Ragdoll and armor pieces that detach. No fracture |

### Four asset problems to solve early

- **The inn may be one fused building.** If it is the CGTrader model, [its listing](https://www.cgtrader.com/3d-models/exterior/historic-exterior/medieval-inn-with-interior) puts the modular parts only in the Unity and Unreal packages. It also has just 8,838 polygons, so close-up edges need added detail.
- **8K is too heavy to use everywhere.** One 8K material with three compressed maps takes about 256 MB; the same at 4K takes 64 MB. All 41 sets at 4K already come to about 2.6 GB. Use 8K only for a few surfaces seen at arm’s length, streamed by distance.
- **One interior material per class.** Broken faces need their own stone, brick, plaster, oak and thatch cores. Tileable sets you already have can do this without unwrapping: `dark_brick_wall_8k`, `rock_wall_13`, `aged_oak`, `thatch_roof_angled`.
- **Several props are from the wrong period.** Avocado, sweet potato, hamburger buns, microscope, pocket watch, grandfather clock and modern sofas break a medieval scene. Leave them out unless the setting is deliberately fantasy.

### Licence rules that change the design

This is a reading of [CGTrader’s terms](https://www.cgtrader.com/pages/terms-and-conditions), not legal advice.

- **Ship cooked files only.** Models must sit inside a proprietary format, with reasonable steps to stop players extracting them. Scene export must reference assets by ID and never bundle source files.
- **Do not let the subscription lapse before release.** The terms say unfinished projects do not count as completed. Buy the key models outright, or keep the plan active until launch.
- **No machine learning use.** Subscription models may not train or feed neural networks. Keep them out of any AI texture, upscaling or generation step.
- **Record the licence of every file** in its metadata. The build should refuse any asset with an empty licence field.

## Roadmap

Each phase ends at a gate that passes or fails. There are no dates, because there is no record yet of how fast this project moves; set them after Phase 0.

*Diagram: Nothing large is built until one wall breaks, saves and loads correctly (roadmap · 7 phases, each with an exit gate)*

+ Phase 0 · Repair and measure
  + Input fixes, test runner, profiler, crash dumps, baseline
  + Gate
  + Known bugs have a failing test first, then a pass; baseline recorded
+ Phase 1 · Foundations
  + IDs, commands, scene format, jobs, events, cook v1
  + Gate
  + 500 random edits, undone, give the original scene byte for byte
+ Phase 2 · Prove destruction in the test yard
  + Wall, timber frame, roof, barrel, with dust and sound
  + Gate: go or redesign
  + Photoreal broken faces, within budget, identical after save and load
+ Phase 3 · World-class editor
  + Docked layout, selection, prefabs, foliage, structure view
  + Gate
  + Build a furnished two-storey house without touching code or config
+ Phase 4 · Courtyard and inn
  + Two complete, furnished, fully breakable zones
  + Gate
  + Level the inn by hand at target frame rate, with no floating pieces left
+ Phase 5 · Play
  + Rigged hands, combat, doors, ladders, horse, NPC routes
  + Gate
  + Ten minutes of play, scripted and by hand, with no blockers
+ Phase 6 · Expand and finish
  + Dungeon, keep, pier, streaming, weather, water, image, AI
  + Gate
  + 512 m world inside memory and frame budgets for one hour
+ Phase 0 · Repair and measure → Phase 1 · Foundations
+ Phase 1 · Foundations → Phase 2 · Prove destruction in the test yard
+ Phase 2 · Prove destruction in the test yard → Phase 3 · World-class editor
+ Phase 3 · World-class editor → Phase 4 · Courtyard and inn
+ Phase 4 · Courtyard and inn → Phase 5 · Play
+ Phase 5 · Play → Phase 6 · Expand and finish

Phase 2 is the decision point. If a broken wall cannot look real and stay within budget, change the fracture design there, before any building depends on it. Editor work that does not touch destruction can start during Phase 2 if someone is free.

## Editor

The editor should be the best tool anywhere for one job: building structures that stand up, look real and fall down correctly. General engine features come second to that.

### Input repair (Phase 0)

The control table shows several keys doing two jobs at once. Replace scattered key checks with named contexts: Launcher, Build, Terrain, Walk, Mounted, Menu, Chat. Only one is active, and modifier combinations are matched before single keys.

| Conflict | What likely goes wrong | Fix |
| --- | --- | --- |
| `Ctrl` descends; `Z` rolls; `Ctrl+Z` undoes | Undo also moves the camera down or rolls the piece | Match `Ctrl+Z` first and consume it |
| `Y` opens chat; `Ctrl+Y` redoes | Redo opens the chat window | Same rule |
| `Alt` frees the cursor; `Alt` dodges | Dodge releases the mouse | Cursor on `Alt` in Build only |
| Left click in Walk goes to the pickaxe for terrain tools | Terrain tools do nothing in Walk | Route by active tool, with a scripted carve test |
| `E` mounts the horse; doors need `E` too | Mounting when opening a door | One interaction target, chosen by distance and view angle, with a prompt |

Generate the help screen from the bindings table, so it can never go stale. Rebinding and gamepad support then come almost free.

### Core editing (Phase 3)

- **Selection:** click, add, box and paint select, with filters by type and an outliner tree.
- **Transforms:** move, rotate and scale many objects, local or world axes, chosen pivot, typed values, align and distribute, drop to surface.
- **Reuse:** duplicate, copy and paste, arrays along a line or curve, groups, and prefabs whose instances follow the original while keeping local changes.
- **Asset browser:** search by tag, material, size and break class, favourites, drag into the view, licence and memory cost shown on each card.
- **Materials:** all 41 texture sets in one browser, per-object roughness, wetness and tint, and four-layer terrain painting with slope and height rules.
- **Lights:** place point, spot and fire lights with real units, plus sky, sun and weather per scene.
- **Terrain:** heightmap import and export, water plane, cave and cellar brushes, and voxel settings.
- **Project handling:** named saves, Save As, templates, autosave history and a recovery prompt.

The launcher preview becomes the same editor with a simpler toolbar. That removes a second code path and gives the preview undo, delete and saving at once.

### Tools only this editor has (Phase 3)

- **Structure view:** colour every piece by load, from idle to about to fail. Warn when a placed piece has nothing under it.
- **Smart building pieces:** draw a wall line and get bays, corners and openings that are already bonded. Adding a window rebuilds the bonds around it.
- **Fracture editor:** pick a material profile, see the chunks, paint denser or stronger areas, and lock pieces that must survive.
- **Damage sandbox:** hit, saw, burn or cannon a selection in the editor, scrub time, then reset or keep the ruin as the starting state.
- **Repair tool:** restore one element, a selection or a whole building.
- **Budget meter:** live chunk, body, memory and ray tracing cost for the area in view, with the worst offenders listed.

## Destruction

Keep the terrain system as it is, and give buildings a three-level structure: building, element, chunk. The current connectivity collapse becomes the first version of a real load model.

### What happens on a hit

1. The impact gives a point, direction, energy and tool type.
2. The material profile turns energy into bond damage and chunk damage. A hammer cracks stone widely; an axe cuts timber along the grain.
3. The intact element swaps to its pre-cut chunks in the same frame. The outside surface matches exactly, so there is no visible pop.
4. Broken bonds split the structure graph. Any group no longer connected to the ground becomes a falling body.
5. The load solver runs over the next few frames, so overloaded neighbours crack and fail in sequence instead of all at once.
6. Large falling groups break again when they land. Dust, splinters and sound follow the same event.
7. Resting debris goes to sleep, then merges into static rubble that can still be dug or picked up.

### Material profiles

| Material | How it breaks | Smaller debris |
| --- | --- | --- |
| Ashlar and block | Along mortar joints first, then through blocks | Mortar dust, chips |
| Brick | Stepped cracks, clumps of 3 to 20 bricks | Brick halves, red dust |
| Cobble and paving | Lifts out stone by stone, exposes soil | Grit |
| Timber beam | Bends, then long splinters along the grain | Splinters |
| Plank and door | Splits between boards; iron straps hold pieces together | Slivers |
| Plaster and infill | Flakes to show wattle or laths, then punches through | Powder, straw |
| Thatch | Tears in bundles, burns | Straw |
| Slate and tile | Slides and shatters one by one | Shards |
| Glass | Cracks from the hit point; lead strips hold shards | Small shards |
| Iron | Dents and bends, hinges fail, never shatters | Sparks |

### Build on existing work

- **Test NVIDIA Blast before writing a solver.** It handles [chunks, bonds and splitting](https://nvidia-omniverse.github.io/PhysX/blast/index.html) without needing PhysX. Its [stress solver](https://nvidia-omniverse.github.io/PhysX/blast/docs/api/extensions/ext_stress.html) sets separate limits for tension, compression and shear. The [PhysX repository](https://github.com/NVIDIA-Omniverse/PhysX) that contains it is BSD-3 licensed.
- **Decision rule:** use Blast if the test wall runs within budget with Jolt bodies. Otherwise keep the bond data format and write a smaller solver behind the same interface.
- **Jolt bodies:** the standing structure is static. Each loose group is one compound body, not one body per chunk. Add debris in batches, because adding bodies singly makes the broadphase inefficient.

### Where terrain and buildings meet

Digging under a wall must drop it. After each terrain edit, foundation bonds in the changed area are tested against the terrain and removed where the ground is gone. Falling rubble that settles for good can be stamped back into the terrain as a mound.

### Saving damage

Store changes, not meshes: missing chunks as bits, damaged bonds as small numbers, and only unsettled pieces as full bodies. A building with 5,000 chunks then needs a few tens of kilobytes. If an asset is cooked again with a different fracture, the save keeps the damaged area and re-applies it as impacts.

### Keeping it affordable

- Fracture work, collision cooking and ray tracing updates run as jobs with a per-frame cap; extra work waits a frame.
- Debris has a priority by size, distance and visibility. Over budget, the smallest unseen pieces turn into rubble first.
- Bodies that carry a player, block a door or hold up something else are never removed.

## Rendering a world that changes

A broken wall has to look as real as an intact one, and light must pour through the hole straight away. Three things decide that.

### Broken faces

- Interior surfaces use world-space stone, brick, plaster or timber materials, so they need no unwrapping and never stretch.
- Edges get small-scale damage from displacement and a chipped-edge mask. Perfectly flat cuts are what make fracture look fake.
- Dust and grime settle on fresh breaks over time. Wetness and moss follow the weather system you already have.

### Ray tracing updates

- Give each element its own ray tracing structure, small enough to rebuild when it breaks. The rest of the building is untouched.
- Falling groups reuse the chunk structures and only change position.
- On NVIDIA cards, test `VK_NV_partitioned_acceleration_structure`, which [updates only the changed part of the scene structure](https://developer.nvidia.com/blog/nvidia-rtx-mega-geometry-now-available-with-new-vulkan-samples). NVIDIA’s sample uses it with more than 100,000 physics objects.
- `VK_NV_cluster_acceleration_structure` pairs naturally with your meshlets. Try it after the plain version works, and keep the plain version as the fallback.
- When geometry changes, reset lighting history only around the break. That avoids ghost shadows of a wall that is gone.

### Hands, weapons and final image

- Draw first-person hands before tone mapping, in the same lighting as the world. Use a separate field of view and depth range so they do not clip into walls.
- Add Ray Reconstruction in Phase 4, because destruction creates many newly visible areas that are hard to denoise. Add Reflex in Phase 5.
- Eye adaptation already works. Add bloom and first colour grading in Phase 4, because the inn’s flames need them. Leave depth of field and final grading to Phase 6. Frame generation is last, since it hides slow frames instead of fixing them.

### Memory

- Stream textures by what is on screen. Start with 1K versions loaded, 4K up close, and 8K only for named hero surfaces.
- Skies need far less than 8K for lighting. Keep an 8K sky only for the visible background, and a small filtered copy for light.

## The medieval slice

Build the courtyard and inn to a finished standard before opening another zone. Together they use every break material, both terrain and interiors, and most of the characters.

| Zone | Phase | Build from | Signature destruction moment |
| --- | --- | --- | --- |
| Test yard | 2 | Medieval kit, barrel, stool | Undermine a wall and watch it fall |
| Courtyard | 4 | `modular_fort_01`, castle kitbash, modular houses, `half_timbered_pack_1`, `large_castle_door_4k` | `cannon_01` breaches the rampart |
| Inn | 4 | `Medieval_Inn` split into elements, `stone_fire_pit_4k`, tavern props | Cut the ground-floor posts and the upper storey comes down |
| Dungeon | 6 | `DungeonAndPropsPack` in carved terrain, `stone_wall_door` | Dig a way in through the cell wall |
| Great hall | 6 | `Classic+Great+Hall` details on kit walls, banquet sets | Chandelier drops through the table |
| Library and palace | 6 | Gothic library and palace details on kit walls | Shelves topple in a row |
| Pier and shore | 6 | `modular_wooden_pier_8k`, coast rocks, trees | Chop the piles and the deck sags |
| Horizon | 6 | `mar_saba_monastery`, `eastnor_castle` | None: always out of reach |

### Characters and animation

- **Player:** choose one body and one set of hands first. Use `knight_templar.glb` with `cgtrader_optimized_Medieval_Hands.fbx`, then add the female set once the pipeline works.
- **Skeleton:** pick one master skeleton and retarget everything to it before importing more clips. The 91 existing clips and the climbing clips must share it.
- **Dwarf:** a good pipeline test, since it comes with separated meshes and a low-detail version. Place him at the smithy with `townsman_blacksmith`.
- **Clothing:** start with three outfits, not every pack. Hide the body under clothes to stop skin poking through.
- **Animals:** the four-clip horse is enough for riding. Hens and deer flee from loud breaks, which makes destruction feel noticed.
- **Iron-Stalker:** hold until combat works.

### Moving through broken places

Doors, ladders and stairs are elements like any other. If a ladder’s top support breaks, it falls with the climber on it. Navigation is rebuilt only in the tiles a break touches, so NPCs route around rubble and through new holes.

## Gap coverage

Every gap and partial item in the audit has a phase and a test that closes it.

| Audit gap | Phase | Closed when |
| --- | --- | --- |
| Walk-mode terrain tools go to the pickaxe | 0 | Scripted carve in Walk changes the terrain |
| Stale help text, no rebinding or gamepad | 0 | Help is generated from bindings; a rebind survives restart |
| General undo, delete history, launcher undo | 1 | 500 random edits undo to the original scene |
| Single save path, no autosave or recovery | 1 | Killing the process loses at most 60 seconds |
| Weather, lighting and damage not saved | 1, 2 | Saved and reloaded scene matches the original |
| Rebuild blocks the screen, no progress | 1 | 512 m world loads with no freeze above 100 ms |
| No metadata, keyword-based filters | 1 | Every shipped asset has tags, mass, material and licence |
| Material profiles incomplete | 2, 4 | Four materials pass in Phase 2, all ten by Phase 4 |
| No load model, no repair, no mass editor | 2, 3 | Removing a post overloads its neighbours; repair restores it |
| Rubble limit of 128 | 2 | 1,000 awake bodies within the frame budget |
| Multi-select, duplicate, prefabs, numeric entry, drag and drop | 3 | House built by hand without code or config |
| Launcher preview cannot save or edit fully | 3 | Launcher uses the same commands as the editor |
| Only 4 of 41 texture sets reachable | 3 | All sets searchable and paintable |
| Heightmap, water, terrain settings | 3 | Round-trip of a heightmap matches within one voxel |
| Material and light editing | 3 | A room can be lit and dressed in the editor |
| Navigation limited to 44 m | 4 | NPC crosses a 256 m map and avoids fresh rubble |
| Placeholder hands, wrong lighting | 5 | Hands darken in shadow and match the world |
| No doors, ladders or mantling | 5 | Player climbs from courtyard to rampart |
| Combat is animation only | 5 | Hits land at 2.2 m on the impact frame; a parry staggers |
| Horse unverified | 5 | Mount, ride a slope, jump, dismount into clear space |
| Foot placement, look-at, body masks | 5 | No foot slides or floats on stairs |
| Walk-mode building limited | 5 | Place and repair pieces while walking |
| No world streaming | 6 | One hour in a 512 m world with stable memory |
| Ray Reconstruction, Reflex | 4, 5 | Measured gain in image and latency |
| Bloom, grading, depth of field, frame generation | 4, 6 | Side-by-side captures approved |
| Language-model NPCs, speech, routines | 5, 6 | Scripted routines first in Phase 5; the model only picks from allowed actions |

Closing tests for sound, fire, water, weather, foliage and shipping are in World systems. Interface gaps are in Interface.

## Risks

| Risk | Early sign | Response |
| --- | --- | --- |
| Most bought buildings fail the solid-mesh check | More than half fail in the first scan | Use them for shape and detail; rebuild walls from the modular kit |
| Collapse looks like falling blocks | Test wall fails a side-by-side with real footage | Smaller chunks near the hit, more secondary breaking, better dust |
| Collapse frames are too slow | Any frame above 25 ms in the test yard | Spread work over more frames, merge debris sooner |
| Structures fall on their own | A saved scene loses pieces while idle for ten minutes | Raise safety margins; freeze loads on undamaged buildings |
| Main source file blocks parallel work | Two tasks keep editing `src/main.cpp` | Move input, editor and save into their own files during Phase 1 |
| Import work takes over | New assets cooked before the Phase 2 gate | No new assets until the wall passes |
| Too many systems at once | More than two new systems unfinished at the same time | Finish first versions before starting full ones; move the rest a phase later |

## Decisions to make

1. Which graphics card and memory size is the target? The budgets assume an RTX card with 16 GB.
2. Is non-NVIDIA support needed? If so, the plain ray tracing path must also meet the frame target.
3. Is the setting historical or fantasy? That decides the dwarf, the Iron-Stalker and the out-of-period props.
4. Will players share scenes or mods? If so, scene files must never contain bought assets.
5. Is this single player on Windows PC only? The plan assumes so. Multiplayer or consoles would change physics, saving and memory from Phase 1.

## First tasks

Do these in order. Each one ends with a test that runs without a person watching.

- [ ] Add a scripted test mode that loads a scene, plays recorded input, saves a capture and exits with pass or fail.
- [ ] Record the baseline: frame time, memory and load time for the 64, 256 and 512 m maps.
- [ ] Add Tracy zones, named GPU passes, and CPU and GPU crash dumps. Force one crash and check that both files appear.
- [ ] Write the failing Walk-mode carve test, then fix the routing.
- [ ] Add input contexts and generate the help screen from the bindings.
- [ ] Scan all of `D:\ASSETS` and `assets_src/` into one table: polygons, solid or open, texture sizes, scale, skeleton, licence, source link.
- [ ] Delete the 14 unfinished `.crdownload` files and download them again if they are needed.
- [ ] Add permanent object IDs and move place, move and delete onto commands.
- [ ] Join terrain undo to the same history.
- [ ] Write scene format version 2 with safe saving and autosave.
- [ ] Build cook version 1 and run the wall, beam, roof and barrel through it.
- [ ] Test Blast with Jolt on that wall for one fixed scenario, then record the decision.
- [ ] Film the test wall breaking, saving, loading and breaking further. That film is the Phase 2 gate.

# World systems

## Order of work

Build a thin version of every system that a breaking wall touches before the Phase 2 gate. A silent wall that breaks without dust, or hitches on the first hit, cannot be judged fairly.

Everything else waits for the phase that needs it. Each system has a first version that proves it and a full version that finishes it.

| System | First version | Phase | Full version | Phase |
| --- | --- | --- | --- | --- |
| Profiling and crash reports | CPU and GPU timings, crash dumps, logs | 0 | Automated nightly captures | 3 |
| Shader warming | Pipeline cache saved to disk; every breakage pipeline built at load | 1 | Full pipeline list collected from playtests | 4 |
| World fields and break events | Wind, heat, wetness, water level, noise as shared data | 1 | All systems reading and writing them | 5 |
| Physics edge cases | Fast projectiles, crush damage | 2 | Pinning, carrying, throwing | 5 |
| Particles and dust | Lit dust and splinters for five materials | 2 | Effect editor and full library | 4 |
| Audio | Impacts and collapses for five materials | 2 | Acoustics that follow damage | 5 |
| Foliage and rock scatter | Brush with rule masks | 3 | Rule-based generation, burning, felling | 6 |
| Splines and decals | Roads, fences, manual decals | 3 | Rivers and walls that follow terrain | 6 |
| Weather and wind | Wetness and one wind field | 4 | Rain, snow, puddles, gusts | 6 |
| Fire and smoke | One burning timber wall | 4 | Spread across buildings and grass | 6 |
| Cloth and rope | Banners and one climbing rope | 4 | Cloaks, bridges, nets, hoists | 6 |
| Scripting and game interface | Trigger volumes, pause, settings, save browser | 5 | Quests, inventory, stealth | 6 |
| Water | Flat water with floating bodies | 5 | Cave flooding, breached dams, currents | 6 |

## Shared core

These systems must talk through shared data, never directly to each other. Direct links between fifteen systems would be impossible to test. Two shared parts carry it all, and both belong in Phase 1.

### Break events

Every impact, crack, break, collapse, splash and ignition is published once, as one event. It carries the position, object ID, material, energy, direction, size of the opened hole and cause.

| Listener | What it does with a wall break |
| --- | --- |
| Particles | Dust, chips and sparks chosen by material and scaled by energy |
| Audio | Crack, impact and settling sounds; reopens the acoustic path through the hole |
| Lighting | Marks the area so light enters the new opening |
| Fire | Opens a path for air and flame; exposes unburnt timber |
| Water | Checks whether the hole joins two bodies of water |
| Foliage | Removes ivy and moss that lost their surface; flattens grass under rubble |
| Navigation | Rebuilds the affected tiles |
| Characters | Raises a noise, a threat and a reaction |
| Saving | Records the change |

Events are ranked by energy and distance. When 500 chunks land in one frame, sound and particles merge them into a few large events.

### World fields

Fields are coarse grids around the camera that any system can read. Each has one owner that writes it.

- **Wind:** direction, strength and gusts. Explosions, large falls and fires add local pushes. Trees, grass, cloth, smoke, rain and fire all read it.
- **Heat:** raised by fire and sun. It drives ignition, charring, smoke and heat haze.
- **Wetness and snow depth:** raised by rain, splashes and shelter tests. They drive shading, footprints, friction and how easily something burns.
- **Water level:** one height for each connected body of water.
- **Noise:** how loud each place is to a listener. AI hearing uses it.
- **Disturbance:** where feet, wheels, bodies and rubble have pressed grass, mud and snow.

The editor needs an overlay for each field, or nobody can tell why a fire stopped or a guard turned round.

## World building

The foliage brush should paint intent, not individual plants. The brush stores what should grow where, and the engine generates the plants from those rules. When the ground changes, the plants update without repainting.

### Dynamic foliage and rock brush

- **Palettes:** a mix such as “forest edge” holds species, density, size range, spacing, clumping and colour variation.
- **Rule masks:** slope, altitude, wetness, sun direction, soil layer, distance to water, roads, buildings and other plants. Each mask has a live preview.
- **Brush modes:** paint, erase, thin out, resize, reapply rules, single plant, and lock. Locked plants survive every regeneration.
- **Live regrowth:** digging, building or moving a road regenerates only the affected cells. Hand edits are kept as overrides on top.
- **Same result every time:** a stored seed gives identical plants on every load, so only rules and overrides are saved.
- **Rock scatter:** the same brush for coast rocks and rubble. Rocks sink into the terrain, align to slope and pick up its colour at the base.
- **Surface growth:** ivy, moss and roots that grow over walls and stop at windows. They break with the wall.
- **Undo:** one stroke is one undo step.

### Generating whole areas

A rule-based generator runs the same masks over a full region. Tall trees place first, then shrubs in the gaps, then grass, then fallen branches and leaves. A designer paints over the result, and rerunning the generator keeps the painting.

Buildings can follow later: draw a footprint and get walls, floors, stairs and roof from the kit. Every generated piece goes through the same breakable cook.

### Foliage that reacts

- Plants bend from wind and bodies near the camera, and lie flat under rubble.
- Trees fell at the cut point, fall by weight, break branches and damage what they hit.
- Dry plants burn, char and leave stumps.
- Distant plants have no physics. A plant becomes a physical object only when something hits it.

### Splines

One spline tool serves roads, paths, rivers, fences, walls, ropes and hedges. It shapes the terrain, paints its layer, clears foliage and places repeating pieces. Fence and wall pieces stay separate breakable objects with real joints.

### Decals

- Manual placement of grime, scorch, moss, blood, cracks and puddles, with size, angle and wrap.
- A decal belongs to the chunk it sits on. When the wall breaks, the decal splits and travels with the pieces.
- Damage adds its own decals within a fixed budget, and the oldest small ones fade first.

### Seeing 512 m

- **Buildings:** merged distant versions for each cell, rebuilt in the background when damage changes the outline. A tower that fell must also be gone from far away.
- **Trees:** full mesh, then simplified mesh, then a flat image from many angles. Cross-fade between them without popping.
- **Terrain:** coarse distant rings that keep large craters visible.
- **Shadows:** cheaper distant shadows, so far trees still ground the landscape.

The library has one fir, one small tree and one stump, plus coast rocks. A believable forest needs more: see [Missing content](#missing-content).

## Effects, fire and water

Dust matters most, and it comes first. It sells the weight of a collapse and hides the instant a wall turns into chunks.

### Particles and dust

- **GPU particles:** spawn, move, sort and draw on the GPU, with one hard limit for the whole scene. Low-priority effects lose particles first.
- **Volumetric dust:** a lit volume that casts and receives shadow, drifts with the wind and flows out through openings. It also serves fog, smoke and light shafts.
- **Effect editor:** a small graph with spawn, forces, collision, colour, light and sub-effects. Changes show live in the viewport.
- **Material library:** each material has its own effect for hit, crack, break, scrape and settle.
- **Collision:** particles collide with nearby geometry, and larger chips use a cheap physics pool.
- **Upscaling:** particles write motion data, or DLSS smears them.

### Fire and smoke

Fire runs on the same elements and bonds as destruction. That makes it a cause of collapse, not only an effect.

1. Each burnable element holds heat, fuel and moisture.
2. A hot element ignites its neighbours. Wind, contact, slope and dryness set the speed.
3. Burning uses fuel, chars the surface and lowers the strength of its bonds.
4. The stress solver finds the weakened beam and the roof falls.
5. Falling embers can start new fires. Rain, water and sand put them out.

Smoke rises, fills rooms from the ceiling down and escapes through holes. Stone does not burn, but it blackens and can crack under heat. A cap on active burning elements keeps a village fire affordable.

### Water

Use a height-based surface, not a full fluid simulation. Full simulation at village scale would take the whole frame budget.

- **Floating:** Jolt has [buoyancy built in](https://github.com/jrouwe/JoltPhysics). Wood floats and stone sinks, using the density in the material table.
- **Surface:** ripples, wakes, splashes, foam at edges, and wet marks that dry.
- **Currents:** a flow map moves floating bodies and debris along rivers.
- **Swimming:** surface and diving movement, breath, and an underwater view with fog, tint and light patterns.
- **Flooding:** water is a set of connected volumes. Digging below the water table joins a cave to one, and its level rises at a rate set by the hole size.
- **Breaches:** a broken dam, moat wall or barrel drains by the same rule.
- **Damage:** fast water pushes bodies and loads weak walls.

The flooding rule gives the behaviour players expect. Water spreading freely over uneven ground is a later experiment, limited to a small area.

## Sky, weather, cloth and rope

Weather should change how the world behaves as well as how it looks. Rain that only draws streaks adds little.

### Weather

- **Rain:** streaks, splashes, ripples and roof runoff. A top-down depth map keeps rain out of rooms, and it updates when a roof is broken.
- **Puddles:** water collects in low ground using terrain height, then dries. New craters fill too.
- **Snow:** builds up on upward faces, slides off steep roofs, adds load to weak ones, and takes footprints.
- **Mud:** rain softens dirt roads, and wheels, hooves and feet leave tracks.
- **Storms:** lightning lights the scene for a moment, and strong wind can break weak joints.
- **Transitions:** wetness, sky, wind, sound and light change together from one weather setting.

### Sky and time of day

The 25 HDRI skies are fixed moments. A moving day needs a physical sky with sun, moon, stars, clouds and aerial haze. Keep the HDRIs as reference looks and for fixed scenes.

Time of day also needs exposure that adapts between a dark cellar and a bright courtyard, and night lighting that works from fire alone.

### Cloth

Jolt’s [soft bodies](https://github.com/jrouwe/JoltPhysics) cover banners, curtains, sails, tents and cloaks. Cloth tears at weak points, burns, gets wet and heavy, and falls when its support breaks. Distant cloth uses a simple wind motion in the shader.

### Rope and chain

Ropes are chains of small linked bodies with a smooth mesh drawn over them. They hold weight, swing, wrap roughly around edges, and can be cut or burned. Uses are climbing ropes, wells, hoists, chandeliers, rope bridges, drawbridges and nets.

Cutting a chandelier rope is a good first test. It joins cutting, falling, impact, sound and fire in one shot.

## Audio and acoustics

Test Steam Audio first for the acoustics. Its full source is [open under the Apache 2.0 licence](https://www.phoronix.com/news/Steam-Audio-SDK-Fully-Open), it has a [C interface](https://valvesoftware.github.io/steam-audio/doc/capi/index.html) that suits a custom engine, and it [supports dynamic geometry](https://steamcommunity.com/app/596420/allnews/). That last point is what a breakable world needs.

Steam Audio handles how sound travels. A mixer, voice limits and an event system are still needed around it.

### Impact and scrape sounds

- A table pairs materials: stone on wood, iron on stone, wood on water. Each pair has light, medium and heavy hits, plus scrape and roll.
- Energy sets loudness and choice of sample. Size sets pitch.
- A collapse is layered: warning creaks, the first crack, a low rumble, individual hits, then settling grit.
- Many small impacts merge into one rubble sound, under a fixed voice limit.

Creaks before a collapse are also gameplay. They give the player time to run.

### Sound through broken walls

- Doors and windows are openings that sound passes through. A hole in a wall becomes a new one.
- Thin timber lets muffled sound through, and thick stone blocks almost all of it.
- Room echo updates when a room loses its roof.
- Use simplified shapes for acoustics, one per building element. Update them in the background a few times a second, never per chunk.

### Ambience, voice and music

- **Beds:** wind, forest, rain, fire, tavern, crowd and cave drips, blended by place, weather and time.
- **Point sounds:** birds, creaking signs, animals and running water. Birds fall silent after an explosion.
- **Movement:** footsteps by surface and wetness, plus cloth and armour sounds by outfit.
- **Mix:** loud events briefly lower the rest. Separate volumes for effects, voice, music and ambience.
- **Music:** layers that follow danger and calm without hard cuts.

The editor needs a sound browser, attenuation spheres in the viewport and a live view of active voices.

## Physics edge cases

These decide whether the destruction feels solid. The first three belong in the test yard before the gate.

- **Fast projectiles:** a cannonball can cross a thin wall between two physics steps. Use Jolt’s [continuous collision detection](https://github.com/jrouwe/JoltPhysics) for cannonballs, arrows and thrown weapons.
- **Passing through:** compare the ball’s energy with the energy needed to break the wall. Subtract that cost and let it carry on with what remains.
- **Crushing:** damage depends on mass, speed and the body part hit. A pebble does nothing and a beam kills.
- **Pinning:** a character trapped under rubble is held until the load is lifted, broken or pushed off. A time limit or escape action prevents a permanent trap.
- **Being pushed inside a wall:** find the nearest free space and move there smoothly. Never launch the character.
- **Grab, carry and throw:** weight limits what can be lifted. Heavy items slow the player, need two hands or can only be dragged.
- **Standing on rubble:** loose chunks need steady footing. Settle and lock small piles so the player does not jitter.
- **Stacks and piles:** stable stacks sleep and wake only when disturbed. Removing a body does not wake its neighbours in Jolt, so the engine must do that.
- **Doors and hinges:** a door blocked by rubble opens partway. A door whose frame breaks falls.
- **Moving platforms:** carts, lifts and drawbridges carry characters without sliding.
- **Ragdolls:** switch between animation and physics on heavy hits, then stand up again if alive.
- **Lost objects:** anything that falls out of the world, or gets a broken position, is removed and logged.

Cannon tests use `cannon_01`: one thin timber wall, one thick stone wall, and one row of three walls at full speed.

## Characters and gameplay

Build game logic as scripts on top of the engine, so a trap or quest never needs a C++ rebuild.

### Scripting

- **Lua first:** small, easy to embed, and reloads while the game runs. A visual event graph can come later and produce the same calls.
- **Triggers:** boxes, spheres and splines that fire on enter, leave, break, burn, flood or noise.
- **Safe access:** scripts use object IDs and the same commands as the editor. They have a time limit per frame and no file or network access.
- **Debugging:** errors show the script, line and object. A broken script stops itself and leaves the game running.

### Player systems

- **Inventory and equipment:** items with weight, slots and visible gear on the shared skeleton.
- **Health, stamina and damage:** by body part and damage type, with armour that matters.
- **Stealth:** light level and noise both count. Breaking a window is loud, and digging is quieter.
- **Tools:** axe, pickaxe, hammer, torch, rope and shovel each work best on certain materials.
- **Repair:** rebuilding a broken element from materials. Destruction then becomes a choice with a cost.

### AI in a world that breaks

- Characters notice creaks, smoke, falling dust and new holes, and leave dangerous rooms.
- They use new gaps as routes, avoid unstable floors and take cover that can fail.
- They respond to damage: put out fires, flee, call guards or repair.
- Animals panic, herd and avoid fire.

### Believable people

- **Faces:** blinking, gaze, expressions and lip movement.
- **Shading:** layered skin, strand or card hair, wet eyes and cloth fuzz.
- **Body contact:** feet and hands meet uneven ground, rubble and tools exactly.
- **State:** dust, blood, soot, mud and rain build up on skin and clothes.
- **Animation blending:** choose the next pose from the movement itself, so starts, stops and turns do not slide.

### Game interface

- Main menu, pause, save and load with thumbnails, and an autosave indicator.
- Graphics settings with DLSS mode, frame limit, display mode and a live preview of cost.
- Key rebinding with conflict warnings, full gamepad use and correct button icons.
- Interaction prompts that appear only when the action is possible.
- Subtitles, text size, colour-blind options, camera shake and motion controls.
- All text in language files from the start, including Swedish and English.

Two parts must stay separate: the editor interface is for tools, and the game interface is for players. They can share the input system, not the look.

## Diagnostics and shipping

Profiling and crash reports come first, in Phase 0. Every later target depends on being able to measure it.

### Measuring

- Tracy zones on every CPU job and GPU pass, with named passes so RenderDoc captures are readable.
- An on-screen budget view: frame time, memory, awake bodies, bonds solved, particles, voices, draw calls and ray tracing updates.
- Automatic capture of any frame above 25 ms, with the events that led to it.

### Crashes

- CPU crashes write a minidump, log, engine version and the last 100 commands.
- GPU crashes write their own dump through [Nsight Aftermath](https://developer.nvidia.com/nsight-aftermath), which supports Vulkan. NVIDIA fully supports it only on [Turing or later cards](https://docs.nvidia.com/nsight-aftermath/ReleaseNotes/index.html).
- After a crash, the editor offers the last autosave and one button that packs a report. Nothing is sent without permission.

### No hitch on the first break

The first wall to break must not wait for a shader to compile.

1. Keep a list of every pipeline the game can need, including broken faces, dust, fire and wet variants.
2. Build them on the loading screen and [save the pipeline cache to disk](https://github.com/KhronosGroup/Vulkan-Samples/blob/main/samples/performance/pipeline_cache/README.adoc) between runs.
3. Rebuild the cache when the driver or game version changes.
4. Use [pipeline libraries](https://www.khronos.org/blog/reducing-draw-time-hitching-with-vk-ext-graphics-pipeline-library) for combinations that cannot be listed ahead. Check that they work with the mesh shader pipelines first.
5. Log every pipeline built during play. The target is zero.

Warm the rest too: load common break sounds and dust textures, and reserve memory for physics bodies and ray tracing structures.

### Packaging

- One build command produces a signed game folder with cooked assets only. No FBX, source texture or editor file goes in.
- `.vkasset` packs are compressed and encrypted, with a check for tampering. This supports CGTrader’s requirement to take reasonable steps against extraction.
- Encryption slows copying but cannot stop a determined person, because the game must hold the key. The proprietary format and the licence terms carry the rest.
- A manifest lists each asset’s source, licence and order number. The build fails if one is missing.
- Updates ship only changed chunks, and old saves are tested against each new version.

## Further needs for world class

The systems above make the world rich. The items below make it dependable and quick to build in, which is where most custom engines fall short.

### Needed

- **Fast iteration (Phase 1):** shaders, textures, materials and scripts reload while the engine runs. A change shows in under two seconds.
- **Play from here (Phase 3):** start at the camera in under a second, stop, and return with nothing changed. A “keep this damage” button saves a good collapse into the scene.
- **Automated image tests (Phase 1):** fixed cameras compare each build with approved pictures and flag differences.
- **Destruction soak test (Phase 2):** break random things for eight hours overnight. Memory must return to its start and nothing may crash.
- **Repeatable replays (Phase 2):** record inputs and events, then replay the same collapse. This makes physics bugs fixable and gives the trailer camera for free.
- **Structure doctor (Phase 3):** flag floating walls, unsupported roofs, missing materials and buildings that collapse on load.
- **Scene checker (Phase 3):** find holes in terrain, objects inside walls, missing collision, unlicensed assets and areas over budget.
- **Scale and realism check (Phase 3):** a 1.8 m figure, a grey-ball and chrome-ball light check, and overlays for texture density and valid material values.
- **Photo matching (Phase 4):** load a reference photo beside the view and match lens, light and exposure.
- **Camera and exposure (Phases 4 and 6):** real lens values, bloom and first colour grading in Phase 4; depth of field and HDR display support in Phase 6.
- **Quality levels (Phase 4):** four presets and a benchmark that picks one. A scene must stay playable without ray tracing.
- **World streaming (Phase 6):** load and unload cells by distance without pauses, with damaged cells kept intact.
- **Text-based scenes in version control (Phase 1):** readable differences, so two branches can be merged.
- **Command search and guided start (Phase 3):** one key finds any tool, and a short lesson covers the first wall.
- **Photo and cinematic tools (Phase 6):** camera paths, slow motion and a photo mode.

### Decide early

- **Multiplayer:** adding it later means rebuilding physics and saving. Jolt is [deterministic](https://github.com/jrouwe/JoltPhysics) within stated limits, which helps but does not solve it. The plan assumes single player.
- **Consoles and Steam Deck:** both change memory and ray tracing limits. The plan assumes Windows PC.

### Leave out for now

- Full 3D fluid simulation at village scale.
- Fracture generated at the moment of impact for every object. Prepared chunks plus local cuts look as good and cost far less.
- Seasons, erosion over time and full ecosystem simulation.
- Vehicles beyond carts.
- A plugin marketplace or public modding tools.

## Budgets and closing tests

Each system gets a limit before it is built. These are starting values to test on the target card, not measurements.

| System | Starting limit | Closed when |
| --- | --- | --- |
| Particles and volumetric dust | 2.0 ms GPU, 500,000 particles | A full inn collapse stays inside the limit and the dust is lit by torches |
| Foliage | 2.5 ms GPU, 200,000 visible plants | A road moved through forest clears and regrows its edges in under one second |
| Distant view | 1.0 ms GPU | A destroyed tower is missing from 512 m away, with no visible popping |
| Audio | 64 voices, 1.0 ms on its own thread | A voice next door becomes clearer once the wall has a hole |
| Fire | 500 burning elements | A timber wall burns through and its roof falls without a script |
| Water | 1.5 ms GPU, 200 floating bodies | A tunnel dug below the river floods to the correct level |
| Weather | 1.0 ms GPU | Rain enters a room only after its roof is broken |
| Cloth and rope | 1.0 ms CPU, 20 active cloths | A cut rope drops the chandelier, which breaks and starts a fire |
| Fast projectiles | No misses in 1,000 shots | A cannonball passes through thin walls and stops in thick stone |
| Scripts | 0.5 ms CPU | A new trap is made and tested without a rebuild |
| Shader warming | No pipelines built during play | The first wall break after a fresh install stays under 25 ms |
| Packaging | One command | A clean PC runs the build, and it contains no source asset |

The GPU limits above add up to 8.0 ms of a 16.7 ms frame. They cannot all peak together with ray tracing and DLSS, so a scheduler lowers foliage, weather and water quality first during a collapse.

### Missing content

The asset library holds models, not much for these systems. Plan for the following before each phase starts.

- **Sound (Phase 2):** the asset list shows no sound library. Start with impact, scrape, debris and creak recordings for stone, timber, plaster, iron and tile.
- **Dust, smoke and fire textures (Phase 2):** animated sheets or simulated volumes.
- **Plants (Phase 3):** six to eight tree species with several shapes each, shrubs, ferns, ivy, and three or four grasses. They need separate branches so they can bend and break.
- **Decals (Phase 3):** grime, scorch, moss, blood, cracks and leaks.
- **Character animation (Phase 5):** carry, push, pinned, swim, dive, cough and panic clips.

### The demonstration

One scene proves the systems work together. A cannonball breaks the inn wall, dust rolls out, and noise from inside becomes clear. A chandelier rope snaps and starts a fire. The beams weaken, the roof falls, and rain comes in and puts the fire out. Guards arrive through the hole.

No step is scripted. When this runs at the frame target, the engine does something very few games can.

# Interface

## Direction

Most of the controls already exist; they live in the wrong places. Give every control one home, show only what the current task needs, and let people act on the object itself.

Five rules decide every layout question:

1. **One home.** A setting appears in one panel. Everywhere else links to it.
2. **Selection first.** Click something and the inspector shows everything about it.
3. **Say why.** A disabled button, a failed action or a red number explains itself and offers a fix.
4. **Nothing is lost.** Every change can be undone, and every risky action says what it will discard.
5. **The world stays in view.** Panels frame the scene, never cover it.

## Editor screen

*Diagram: Six fixed regions give every control one home (editor screen · 6 regions)*

+ Project name, save state · Build · Terrain · Nature · Structure · Light · Test · Find a command · Play
+ Outliner · Tree, groups, locks · Filter by class, material or damage · Right-click for actions
+ Viewport · Handles, snapping and sizes on the object · Hover names the piece; right-click acts on it · Overlays for load, wetness, heat and noise
  + Settings for the active tool only
+ Inspector
  + All about the selection:
  + Transform
  + Material
  + Structure and fracture
  + Light
  + Script and triggers
  + Asset and licence
+ Assets · History · Problems · Performance
  + Assets: search, favourites, recent, licence and cost; drag into the view
  + History: named steps, jump to any. Problems: failed saves, placement and checks
+ Status bar: current hint, then frame time, memory and bodies as coloured bars

Panels dock, tab, float and move to a second monitor. Each mode has a saved layout, and one command restores the default. `Tab` hides every panel for a clean view.

### Modes

The mode switcher replaces the F1 tabs and the drawer tabs. Changing mode swaps the tool strip and layout, and keeps the selection and camera.

| Mode | Main tools | Takes over from |
| --- | --- | --- |
| Build | Place, move, align, array, prefabs, wall drawing | World and Builder tab, Assets tab |
| Terrain | Sculpt, paint, cellar, heightmap, water plane, rivers | Terrain tab |
| Nature | Foliage and rock brush, rules, regrowth | Launcher scatter and density controls |
| Structure | Load view, fracture settings, bonds, structure check | Structure view, half of the Break tab |
| Light | Lights, sky, weather, exposure, lighting presets | Light placement, Weather and Graphics tabs |
| Test | Play from here, damage sandbox, repair, replay | Other half of the Break tab, Launch Sim |

Playing and breaking in Test runs on a copy. Leaving Test restores the scene, unless “Keep this damage” is pressed.

## Core parts

### Commands

Every button, menu item, shortcut and script call uses one command list. Each command has a name, icon, shortcut, tooltip and a reason when it is unavailable. Labels then always match the real bindings.

`Ctrl+K` opens command search. Typing “drop” finds Drop to surface, shows its shortcut and runs it.

### Inspector

- Fields accept typed values, sums such as `2.4/3`, and dragging. Units are always shown.
- With several objects selected, shared fields edit all of them. Different values show as “Mixed”.
- A changed value carries a dot. Clicking it returns to the default or the prefab value.
- Copy and paste works per section: take one wall’s material and paste it to ten others.
- **Materials:** choose the set, tint, roughness, wetness and scale for this object, plus the interior material shown when it breaks.
- **Lights:** type, brightness in lumens or candela, temperature, radius, cone, shadow toggle and flicker.

### Outliner

- Filter by name, class, material, static or dynamic, damaged, hidden, or licence.
- Rename, group, lock, hide and drag to reorder. Prefabs show their source.
- A damaged object shows how much remains. An unsupported one shows a warning.
- It must stay smooth with 50,000 objects, so only visible rows are drawn.

### Right-click menu

The same menu opens in the viewport, outliner and asset cards: focus, duplicate, group, lock, repair, replace, select similar, pin, show asset and delete. It shows only actions that apply, with their shortcuts.

### History

A list of named steps, such as “Move 4 walls”. Click one to go back to it. Autosaves appear as markers in the same list.

### Messages

- **Toast:** short confirmation or failure, with an Undo or Fix button. Errors stay until closed.
- **Problems panel:** everything still wrong in the scene. Clicking an entry moves the camera to it.
- **Dialog:** only for a choice that loses work.

### Asset browser

One browser serves the launcher, the editor and the hotbar.

- Cards show a lit thumbnail, size in metres, material, break class, memory cost and licence.
- Hover turns the model. A Break button shows it falling apart before it is placed.
- Favourites, recent, collections, saved searches and “find similar”.
- Drag to the viewport, the hotbar or a material slot. A ghost shows red where it cannot stand, with the reason.

### Budget meter

Bars for GPU time, memory, bodies and ray tracing. They turn amber at 80 percent of the limit and red above it. A two-minute graph marks each break event, and a click on a spike lists what caused it.

## Working in the viewport

This is where the editor can be better than general engines, because it understands buildings.

- **Smart snapping:** pieces join at edges, corners and floor heights. Lines show what lined up.
- **Live support preview:** the ghost shows the load path before placement. It turns amber when the piece would overload what is below.
- **Direct handles:** drag a wall end to lengthen it, a window to move it, a roof ridge to raise it.
- **Sizes on the object:** length, angle and distance show while dragging, and can be typed.
- **Cutaway view:** slice the building by storey or plane, to furnish rooms without fighting the walls.
- **Selection levels:** one click picks the building, two the element, three the chunk. `Esc` steps back out.
- **X-ray picking:** hold a key to list everything under the cursor.
- **Camera:** focus, orbit, fly and saved views, with the same controls in launcher and editor.
- **Quick wheel:** hold a key for the eight most used actions at the cursor. It also makes a gamepad usable.

## Look and feel

The interface should be quiet, so the world has the colour. Use neutral dark grey with no tint, because a tinted frame changes how scene colours are judged.

| Element | Rule |
| --- | --- |
| Colour | Neutral greys and one accent for selection and active tools. Amber means warning and red means error, nothing else |
| Text | One clear font at 13 px; 11 px at the smallest; numbers in equal-width digits |
| Contrast | At least 4.5 to 1 for text and 3 to 1 for icons and borders |
| Spacing | 4 px grid, 24 px rows, 28 px minimum click height |
| Icons | One line-style set, always with a tooltip, and with text in the main toolbar |
| States | Normal, hover, pressed, active, focused, disabled and changed for every control |
| Motion | 100 to 150 ms fades only. A setting turns motion off |
| Scale | 100 to 200 percent, sharp on a 4K screen |

Warnings never rely on colour alone. Each has an icon and text as well.

Write labels in plain words: “Solid ground below” instead of “Hard bedrock clamp”. Keep raw terms such as BLAS and TLAS in the Performance panel.

## Other screens

### Launcher

- Recent projects as large thumbnails with date, map size and a recovery badge. Templates sit beside them.
- New map is a short panel: size, relief, seed, detail level, with a live preview.
- The preview is the real editor view, with the same camera, selection and undo.
- Regenerate states what will be replaced: “214 hand edits will be lost. Keep them, or start fresh?” The number is an example.
- The nine content tabs become the shared asset browser. One main button says Open; Play is second.

### In-game screen

- Building while playing keeps the hotbar, a small tool label, the ghost and one hint line. Save, sun and launcher controls leave the screen.
- In play, health, stamina and tool appear only when they change or matter.
- The interaction prompt sits near the object and names the action and key.
- The world gives the first warning: creaks, dust and cracks before any icon.

### Pause and settings

`Esc` opens a short pause menu: Resume, Save, Load, Settings, Return to launcher, Quit. Settings covers Graphics, Audio, Controls, Accessibility and Language, never scene content.

- Each graphics option shows its effect on image, speed and memory.
- Every section has its own reset, and shows whether changes are saved.
- Risky display changes revert after 15 seconds unless confirmed.

### Controls

Click an action, press a key, done. Conflicts show at once with a choice to swap. A search box finds actions by name or by pressing the key. The help screen reads the same list.

### Steward

Players see the speech bubble, name and a small thinking sign. Latency, raw JSON, model and sampling move to a developer panel that is off in release builds. A mock reply is marked only there.

## Interface gaps

This table covers all 18 gaps in the interface audit. “Step” is the build order in the next section.

| Gap | Fix | Step |
| --- | --- | --- |
| Duplicated controls | One home for each control; `Esc` is pause only | 2 |
| No docking | Dockable panels with a saved layout for each mode | 2 |
| No right-click menus | One shared menu built from the command list | 3 |
| Weak outliner | Filters, rename, groups, lock and hide | 3 |
| No multi-object editing | Shared fields, align, distribute, array, group | 3 |
| No material override | Material section in the inspector | 4 |
| Lights are palette-only | Light section and lighting presets | 4 |
| Break tab mixes two jobs | Structure mode for authoring, Test mode for damage | 4 |
| Hidden heightmap state | A chip in Terrain with name, range, Replace and Clear | 4 |
| No recovery prompt | Compare autosave and last save at start; restore or discard | 1 |
| Nothing for water | Water plane in Terrain now; rivers with the spline tool | 5 |
| No undo history | Named, clickable history panel | 3 |
| Sparse asset cards | New cards, favourites, recent, licence, drag and drop | 4 |
| Separate launcher preview | The launcher uses the editor viewport and asks before regenerating | 5 |
| No rebinding, stale labels | Rebinding screen; labels read from the command list | 5 |
| No tooltips or messages | Tooltips with reasons, toasts, Problems panel | 1 |
| Numbers-only budget meter | Bars, thresholds and history graph | 2 |
| No settings feedback | Saved indicator and reset for each section | 5 |

## Build order

Finish the Debug rebuild check first. Then build the shell before multi-object alignment. Align and shared fields belong in the inspector, so adding them to the F1 panel now means building them twice.

1. **Protect work:** recovery prompt, toasts for failed saves and placement, reasons on disabled controls.
2. **Shell:** command list, docking, inspector, mode switcher, budget bars. Remove the F1 tabs and duplicate controls in the same change.
3. **Selection:** multi-object fields, align, distribute, array, groups, outliner filters, right-click menu, history.
4. **Authoring:** materials, lights, asset cards, fracture editor, heightmap state.
5. **Finish:** launcher merge, water, rebinding, settings feedback, command search, cutaway view.
6. **Game interface:** built separately, in Phase 5.

### Technology

If the editor runs on Dear ImGui, stay with it. Its docking branch covers [docked layouts and separate windows](https://instagit.com/ocornut/imgui/implementing-docking-windows-imgui-docking-branch.md), and saves the arrangement to a file. Give it a custom theme, font and icon set, since the default look is what makes such editors feel unfinished.

For the game interface, test [RmlUi](https://github.com/mikke89/RmlUi). It is MIT licensed, uses layouts like HTML and CSS, and includes data binding and a Vulkan backend. The [renderer table](https://github.com/mikke89/RmlUi/blob/master/readme.md) shows its sample Vulkan renderer lacks some advanced effects, so expect to extend it.

### Closing tests

- A new user builds, lights and collapses a small house in 15 minutes without help.
- Any command is reachable in two clicks or one search.
- Changing one material on 20 walls takes under 10 seconds.
- The full interface costs under 1 ms of CPU time and 0.5 ms of GPU time.
- Every screen is readable at 1080p and at 4K with 200 percent scale.
- An automated check opens every panel at three window sizes and flags cut-off text.
- No setting appears in two places. A script checks this from the command list.

# Visual fidelity

## Direction

The renderer is already strong: ray-traced sun shadows, ray-traced bounce light, a visibility buffer and AgX tone mapping. The largest gains now come from correct light, reflections, flame lighting and surface detail. More post effects will not make up for those.

Work in this order. Each step makes the next one easier to judge.

1. **Correct light:** real units, one source of ambient light, and a reference image to compare with.
2. **Reflections:** ray-traced, with Ray Reconstruction.
3. **Many small lights:** every candle and torch casts light and shadow.
4. **Surfaces and edges:** real thickness, worn edges, dirt where things meet.
5. **Air:** physical sky, haze, clouds, and smoke lit by flames.
6. **Final image:** bloom, grading and lens, kept subtle.

## Check these first

Three points in the renderer summary may be making scenes look wrong today. They are read from the summary, not from the code, so confirm each one.

- **Ambient light may be counted twice.** The resolve pass uses both sky-based ambient and ray-traced bounce light. Diffuse sky light should come only from bounce rays that reach the sky. Otherwise rooms glow and shadows turn grey.
- **Sky ambient may leak indoors.** Reflections from the sky cube need blocking inside buildings. Until reflections are ray traced, trace one short ray to test whether the sky is visible.
- **Ambient may not follow the sun.** The sky is converted to lighting cubes at startup, yet the sun moves live. Update the cubes over several frames whenever sun or weather changes.

**Test:** close every door and window in a room with no lamps. It must go black. Open one shutter, and light must enter only from there.

## A reference to measure against

Add a reference mode that path traces the same scene and lets it build up over many frames. It uses the same materials and lights, with no denoiser, cache or shortcut. It answers “is this wrong, or does it only look unusual?”

- Compare live and reference images side by side, and as a difference view.
- Keep twelve fixed cameras: noon, sunset, overcast, moonlight, candlelit inn, dungeon, wet courtyard, fog, close stone, close wood, a face, and a fresh wall break.
- Match at least three of them to real photographs with known lens and exposure.
- Every rendering change saves all twelve automatically.

The same mode later powers photo mode.

## Light

### Real units

Use lux for sun and sky, lumens for lamps, and exposure in stops. Then one set of materials works at noon and by candle.

| Source | Starting value | Colour |
| --- | --- | --- |
| Clear noon sun | 100,000 lux | 5,500 K |
| Low evening sun | 5,000 to 20,000 lux | 2,500 to 3,500 K |
| Overcast sky | 5,000 to 15,000 lux | 6,500 to 7,500 K |
| Full moon | 0.1 to 0.3 lux | About 4,100 K, graded slightly cool |
| Candle | 12 lumens | 1,850 K |
| Torch | 150 to 400 lumens | 1,900 K |
| Large hearth | 1,000 to 3,000 lumens | 1,900 to 2,200 K |

The torch and hearth values are estimates to tune against photographs.

### Sun and shadows

- The sun is 0.53 degrees wide. Shadows are then sharp at the base of a wall and soft far from it.
- Use one ray per pixel with blue noise and a shadow denoiser. Four undenoised rays cost more and still look noisy.
- Do not add shadow cascades. Ray tracing already covers them.
- Leaves and thatch need partly transparent shadows, or trees cast solid blobs.

### Bounce light

- Keep the SHaRC cache. It [stores light in world space and returns it at any ray hit](https://github.com/NVIDIA-RTX/SHARC), so rays can stop early.
- Allow at least two bounces indoors. White plaster and pale stone depend on it.
- Emissive flames and embers must light the room through the same system.
- After a break, clear cached light around the hole and rebuild it within half a second.

### Contact shadows and occlusion

Ray-traced bounce light already darkens corners. Do not multiply screen-space occlusion on top. Use baked cavity maps only for detail smaller than the rays can see, and apply them to ambient light, never to direct sun.

### Many lights

A tavern may hold 40 flames, and each should cast a moving shadow. Test [ReSTIR DI from NVIDIA’s RTXDI kit](https://developer.nvidia.com/rtxdi), which picks the most important lights for each pixel. Its samples [run on Vulkan](https://github.com/NVIDIAGameWorks/RTXDI/blob/main/README.md). Read its licence before shipping.

Each flame is a small area light that flickers in brightness and position. Move the light a few millimetres, never the whole room’s brightness in step.

## Reflections

This is the most visible missing feature. Without it, wet stone, armour, glass, varnish and water all look like plastic.

- **Smooth surfaces:** one reflection ray per pixel up to a roughness of about 0.35.
- **Rough surfaces:** reuse bounce light above about 0.6, and blend between the two.
- **Hits:** shade reflected objects with full materials and shadows nearby, and with cached light far away.
- **Wetness:** a wet floor keeps its texture and gains a smooth water layer on top.
- **Broken walls:** the reflection must show the hole in the same frame as the view.

Build this together with [DLSS Ray Reconstruction](https://github.com/nvpro-samples/vk_denoise_dlssrr), which works directly with Vulkan. It replaces NRD on that path, so [turn other denoisers off](https://manuals.plus/m/d96eefdc17ab46657defaef5a75ffc758c197cdf5e8932c3cacad8990807d7ff.pdf). Keep NRD for cards that cannot run it.

It needs clean [albedo, normals, roughness, depth, motion, and reflection motion or hit distance](https://deepwiki.com/NVIDIA-RTX/Streamline/5.4-dlss-ray-reconstruction-integration). Errors in those show up as smearing, so give each one a debug view.

## Materials

Every material must look right in any light. If it only works at one time of day, the values are wrong.

### Values

- **Base colour:** no baked shadow or highlight. Keep non-metals between 0.03 and 0.85 in linear value.
- **Roughness:** the most important map for realism. It must vary across a surface; a single number looks fake.
- **Metal:** either metal or not. Rust and dirt on iron count as non-metal.
- **Reflectance:** 0.04 for stone, wood and plaster; 0.02 for water.
- **Automatic check:** the asset cook flags values outside the range and shows them in red.

### Detail at every distance

| Distance | What must be visible | How |
| --- | --- | --- |
| 50 m and beyond | Colour variation, stains, uneven rooflines | Large-scale tint and dirt over the whole building |
| 5 to 50 m | Individual stones, beams and gaps | Real geometry with its own shadows |
| 1 to 5 m | Chips, grain, mortar depth | 4K textures and displaced geometry |
| Under 1 m | Pores, fibres, dust | A repeating detail layer that fades in |

A 4K texture across 2 m gives about 2,000 pixels per metre. With a 90-degree view at 4K, that matches the screen at one metre. Spread over 4 m, it is sharp only from two metres away.

### Break the repetition

- Vary tint, rotation and wear for each object, using its permanent ID.
- Blend two or three materials by height, so mortar sits between stones and moss sits in gaps.
- Dirt gathers at the base of walls, soot sits above fireplaces, and wear shows on steps and handles.
- Rain stains run down from ledges.

### Special materials

- **Skin, wax, leaves, thin cloth:** light passes through them.
- **Wood:** highlights stretch along the grain when polished.
- **Velvet and wool:** soft bright edge.
- **Glass:** slightly wavy, tinted and dirty at the edges. Medieval panes are never perfect.
- **Gold and brass:** measured colours and small dents.

## Geometry

Perfect edges give away a game faster than low-resolution textures do.

- **Edges:** every edge has a visible bevel. Stone 5 to 20 mm, beams 3 to 10 mm, furniture 1 to 3 mm.
- **Imperfection:** walls lean slightly, beams sag, and stones sit unevenly. Nothing is fully straight or level.
- **Silhouettes:** parallax mapping looks flat at the edge of an object. Use real displaced geometry on nearby stone, cobble and roofs.
- **Thickness:** window frames, shutters, doors and tiles have depth.
- **Contact:** objects sink a few millimetres into soft ground, and grass, dust and debris gather around their base.
- **The inn:** at 8,838 polygons it needs new beams, stones and roof tiles. Textures alone will not carry it.

| Asset | Near detail to aim for | Textures |
| --- | --- | --- |
| Wall bay, 3 m | 50,000 to 200,000 triangles | 4K tileable, plus detail layer |
| Hero prop | 20,000 to 100,000 | 4K |
| Small prop | 2,000 to 15,000 | 1K to 2K |
| Main character | 100,000 to 200,000 without hair | 4K for head, body and outfit |
| Large tree | 200,000 to 1 million | 2K to 4K leaves and bark |

These are starting ranges. Meshlets make the triangle cost manageable, but memory and ray tracing updates still need measuring.

## Air, sky and weather

Air gives a scene its scale. Distant hills must lose contrast and take on the colour of the sky.

- **Sky:** replace the painted sky with a physical one. [Hillaire’s method](https://diglib.eg.org/handle/10.1111/cgf14050) allows changing weather and sun without heavy updates. Sun colour, sky, haze and ambient then always agree.
- **HDRI skies:** the asset list has 25, but the renderer uses a generated sky. Use them as targets to match, and as backgrounds for asset previews.
- **Clouds:** volumetric, lit by the sun, with shadows that move across the ground. A good painted layer is enough until Phase 6.
- **Haze and fog:** density falls with height and gathers over water and low ground.
- **Local light in fog:** torches and windows light the air around them. Limit this to the few brightest lights near the camera.
- **Dust in rooms:** a very thin haze makes window light visible. Keep it barely noticeable.
- **Rain:** splashes, ripples, drips from edges, darker porous stone, and sky reflected in puddles. Water makes surfaces smoother and slippery.
- **Storm light:** lightning uses the normal light system, so it throws real shadows through windows.

## Broken surfaces

A fresh break should be the best-looking surface in the game, because everyone will walk up to it.

- Fresh stone is lighter, rougher and cleaner than the weathered face.
- Splintered wood shows pale fibres along the grain, with thin loose pieces at the edge.
- Plaster breaks in layers: paint, plaster, then laths.
- Three sizes of debris are needed: large chunks, fist-sized pieces and grit. Skip one and it looks artificial.
- Dust stays in the air for several seconds, catches the light and settles on nearby surfaces.
- Reset light history on the new faces and around the hole. This is still on the to-do list, and it causes visible ghosting.

## Characters and hands

- Draw the first-person hands in the world’s light, before tone mapping. Until then they will look pasted on.
- Skin needs layered light scattering, pores in the roughness, oil on the nose and forehead, and slight colour changes.
- Eyes need a wet edge, a clear outer layer, and a shadow from the lids.
- Hair needs strands or good cards with soft shadows.
- Armour needs scratches, dents, straps with thickness, and accurate reflections.

## Final image

### Order of passes

1. Render the scene in linear high dynamic range at the internal resolution.
2. Upscale and denoise with DLSS and Ray Reconstruction.
3. Depth of field, then motion blur.
4. Bloom.
5. Exposure, colour grade, then AgX.
6. Lens effects and film grain at output resolution.
7. Interface last, untouched by any of it.

### Settings

- **Bloom:** spreads a small share of all light, about 2 to 5 percent. No brightness cut-off, or it looks like a glow filter.
- **Exposure:** meter mainly on the centre, ignore the brightest and darkest few percent, and limit the range. Caves must stay dark.
- **Grading:** one colour table per place and weather, blended slowly. Fix lighting first; grading only sets mood.
- **Tone mapping:** one path for normal screens and one for HDR screens. Pick AgX as the only look, so that everyone judges the same image.
- **Depth of field:** conversations and photo mode. Keep it off in normal play.
- **Barrel distortion and colour fringing:** off by default. They lower sharpness and look like a filter.
- **Vignette and grain:** barely visible.
- **Lens drops and flares:** short and rare, only when the camera faces rain or the sun.
- **Texture sharpness:** follow the mip setting in the DLSS guide, or textures look soft when upscaled.
- **Shimmer:** raise roughness where normal detail becomes too small to see. This stops sparkling on distant stone and armour.

## Beauty

Correct rendering looks real. Beauty comes from choices, and someone has to make them for every place.

- **One main light.** Each view has a clear light source and a clear dark side. Do not fill shadows to show everything.
- **Warm against cool.** Firelight inside, blue evening outside. This contrast suits the whole setting.
- **Limited colours.** Three or four per place, with one strong accent such as a red banner.
- **Quiet areas.** Plain wall makes the detailed door look better. Clutter everywhere looks cheap.
- **Depth in three layers.** Something near, a subject, and a hazy distance.
- **Signs of use.** Worn steps, a repaired roof, a half-eaten meal.
- **Arrival views.** Each place opens on a composed view: gate, stair top, doorway.

| Place | Key light | Air | Colours | View to perfect |
| --- | --- | --- | --- | --- |
| Courtyard | Low sun over the wall | Light haze, chimney smoke | Honey stone, oak, red cloth | Through the gate to the inn |
| Inn | Hearth, candles, blue window | Thin smoke near the ceiling | Amber, dark oak, brass | From the door towards the fire |
| Dungeon | One torch, one shaft from above | Damp, visible breath | Cold grey, rust, orange | Down the corridor to the light |
| Great hall | Tall windows in the afternoon | Dust in the beams | Pale stone, gold, deep green | Along the table to the throne |
| Library | Side window and reading candles | Still, faint dust | Leather, walnut, parchment | Between shelves to the desk |
| Pier | Overcast dawn | Fog on the water | Silver, wet wood, one lantern | Along the deck into fog |

## Speed against beauty

Everything here will not fit in 16.6 ms at once. The summary gives 5 to 7 ms at 4K from earlier runs, without a fresh test of bounce light and fog. The World systems limits add up to 8 ms. That leaves roughly 2 to 4 ms for reflections, many lights and bloom.

Offer three modes instead of one compromise:

| Mode | Target | Differences |
| --- | --- | --- |
| Play | 60 fps | One reflection ray, limited lights, half-resolution fog |
| Cinematic | 30 fps | More rays and bounces, full-resolution fog, denser plants |
| Photo | No limit | Reference path tracing that builds up while the camera is still |

During a collapse, Play mode lowers fog, distant plants and reflection distance first. It never lowers dust or the broken surface.

**Starting limits for new passes in Play mode:** reflections 1.5 ms, many lights 1.5 ms, bloom and grading 0.4 ms. Measure Ray Reconstruction on the target card, minus the NRD time it replaces.

## Renderer gaps

All 11 critical gaps in the renderer summary are covered here.

| Gap | Decision | Phase | Closed when |
| --- | --- | --- | --- |
| Frame budget unverified | Measure on an idle GPU, each pass separately | 0 | Twelve views recorded with timings |
| No bloom, depth of field or reflections | Reflections and bloom first, depth of field last | 4, 6 | Wet courtyard matches the reference |
| No ambient occlusion pass | Fix ambient light; do not add screen-space occlusion | 2 | Sealed room is black, corners match the reference |
| Noisy sun shadows | One blue-noise ray with a denoiser | 2 | Still shadow edges show no crawling |
| Ray Reconstruction, Reflex, frame generation | In that order | 4, 5, 6 | Moving captures show less smearing than NRD |
| Painted sky and clouds | Physical sky, then volumetric clouds | 4, 6 | Full day plays without a jump in colour |
| Weak point lights | Real units, types, size, temperature, IES profiles | 3 | Candle matches its photograph |
| Sun-only fog | Add nearby flames, then local fog volumes | 4 | Torch glow is visible and blocked by walls |
| Rain is only visual | Splashes, ripples and friction; snow and storms later | 4, 6 | Wet test matches a photograph |
| Placeholder hands | World-lit hands | 5 | Hands darken as they enter shadow |
| No grading, flares, caustics or place presets | Grading and presets first; simple caustics last | 4, 6 | Each place has an approved look |

## Approval

A place is finished when it passes all six:

1. The reference comparison shows no obvious difference in brightness or colour.
2. Every material value is inside its range.
3. It holds up at noon, sunset, night and in rain.
4. No visible repetition, floating object, razor edge or flat broken face within 20 m.
5. A slow walk and a fast turn show no smearing, shimmer or popping.
6. In a mixed set of ten real photos and ten captures, five people mistake at least three captures for photos.

The sixth test is hard on purpose. It is the only one that measures photorealism directly.

### Editor tools this needs

- Light meter in lux, and a false-colour exposure view.
- Views for base colour, roughness, normals, bounce light only, reflections only and texture density.
- Grey ball, chrome ball and colour chart to drop anywhere.
- Photo overlay with lens match.
- One button that captures all twelve reference views.

### Licence note

Neural texture compression trains a small network on the textures themselves. CGTrader’s No-AI terms may forbid that, so keep it off those assets unless CGTrader confirms it in writing. DLSS works on the finished frame, not the asset file, but ask about it in the same message.

# Backlog

## How to use this list

This is the one list of open work. The other tabs say how each item should work; this one says what is next and what counts as done.

- **Status** comes from the project audits and progress notes, not from reading the code. Correct any row that is out of date.
- **Done** needs evidence: a passing test, a capture or a timing. “Code written” is not done.
- **Order:** finish a group before starting the next. Work on at most two items at once.
- **Spec** names the tab to read before starting the item.

## Now: close the Phase 2 gate

Dust, the gate film and the timing check are still open, yet Phase 3 work has started. Pause Phase 3 until this group passes, apart from the two items that protect work. If the wall fails the gate, the fracture design changes and editor tools built on it change too.

| ID | Item | Status | Spec | Done when |
| --- | --- | --- | --- | --- |
| G1 | Debug rebuild check after heightmap changes | DONE 2026-12-24: Debug + Release clean, smokes 0 VUID | None needed | Debug and release builds pass all tests |
| G2 | Frame timings on an idle GPU, each pass | DONE 2026-12-24: 1080p 5.67 ms, 4K 20.35 ms sandbox / 27.05 ms Sponza, residual noted | Visual fidelity | Timings recorded with bounce light and fog on |
| G3 | Profiler, named passes, crash dumps | DONE 2026-12-24: forced crash wrote minidump + GPU dump | World systems | A forced crash leaves CPU and GPU dumps |
| G4 | Sealed-room test for ambient light | DONE 2026-12-24: sky IBL double count fixed; sealed room black | Visual fidelity | Cause found in code; sealed room is black |
| G5 | Ambient light follows the sun | DONE 2026-12-24: sky/IBL lookup rotates to live sun; shade capture diff verified | Visual fidelity | Shaded areas change as the sun moves |
| G6 | Light history reset on fresh breaks | DONE 2026-12-24: SHaRC/NRD/TAA/volumetric reset wired and verified | Visual fidelity | No ghost of the old wall after half a second |
| G7 | Broken-face materials | DONE 2026-12-24: stone/wood/cobble close captures approved | Main plan, Visual fidelity | Close capture approved for each tested material |
| G8 | Dust and splinter particles | DONE 2026-12-24: dust visible, settles and expires | World systems | Lit dust stays inside its time limit |
| G9 | Impact and collapse sounds | DONE 2026-12-24: stone/timber/cobble/slate banks + collapse rumbles logged | World systems | Each tested material sounds different |
| G10 | Fast projectiles and crush damage | DONE 2026-12-24: 1000-shot harness 0 misses + crush test PASS | World systems | No misses in 1,000 shots |
| G11 | Shader warming | DONE 2026-12-24: warm dust + first break 1.78 ms | World systems | First break after a fresh install stays under 25 ms |
| G12 | Gate film | DONE 2026-12-24: break/save/load/break chain + GIF/sheet captured | Main plan | Wall breaks, saves, loads and breaks further, all within budget |

**Allowed alongside:** E1 and E2 below, because they prevent lost work.

## Next: Phase 3 editor

| ID | Item | Status | Spec | Done when |
| --- | --- | --- | --- | --- |
| E1 | Autosave recovery prompt | DONE 2026-12-24: scan + modal + auto-recover verified | Interface | A killed session offers its last autosave |
| E2 | Messages for failed saves and placement | DONE 2026-12-24: toasts wired, capture shows reasons | Interface | Every failure shows a reason |
| E3 | One command list | DONE 2026-12-24: 167-command registry (including six mode commands + test keep damage + world regenerate + reset layout + spot/fire light selection), Ctrl+K search, buttons/shortcuts/scripts routed | Interface | Every button and shortcut runs from it |
| E4 | Docking, modes and one home per control | DONE 2026-12-24: one-home cleanup, six-mode bar replacing drawer tabs and filtering F1 sections, shared launcher/editor world generation settings, Test snapshot/restore with Keep test damage, ImGui v1.93.1-docking DockSpace with dockable/floating Workspace and editor panels, per-mode saved layouts and reset_layout (`phase3_docking.json` PASS) | Interface | No setting appears in two places |
| E5 | Inspector with multi-object fields | DONE 2026-12-24: shared transform + align/distribute batch edits verified | Interface | One change applies to 20 walls |
| E6 | Align, distribute, arrays, groups | DONE 2026-12-24: align/distribute, linear + curved arrays, named groups, each one undo step | Interface | Each is one undo step |
| E7 | Prefabs | DONE 2026-12-24: linked prefab copies follow root transform deltas, local copy edits kept, persisted | Main plan | Editing one updates every copy |
| E8 | Outliner filters, rename, lock | DONE 2026-12-24: filters/rename/lock + clipper list | Interface | 50,000 objects scroll smoothly |
| E9 | Right-click menus | DONE 2026-12-24: shared menu in viewport, outliner and asset cards with command shortcuts | Interface | Same menu in three places |
| E10 | Undo history list | DONE 2026-12-24: named steps list with jump-to-step | Interface | Click any step to return to it |
| E11 | Material override per object | DONE 2026-12-24: inspector combo, per-instance material index hook, manifest persistence | Interface | Override survives save and load |
| E12 | Spot and fire lights, real units, presets | DONE 2026-12-25: four presets + light meter; per-light point/spot/fire types, lumens/candela, Kelvin RGB, radius/cone/flicker/shadow toggles, manifest persistence, editor_light_spot/fire assets and Inspector Light controls tested (phase3_lights + phase3_lights_save PASS); 2026-12-25 IES LM-63 webs (`src/ies_profile.{h,cpp}`, `shaders/ies_lookup.glsl`, set 1 binding 74, per-light `lightIesProfile` manifest persistence, Inspector combo, `lighties`/`iescheck`, `--ies-profile`, `--ies-test`) and photometric calibration (`candle_lm=12 cd=0.955 lux1m=0.955 ev100=-1.39`, torch/hearth rows, inverse-square) PASS; `phase3_lights_ies.json` + beam off/on captures PASS (build/tests/phase3_lights_ies*.log/png) | Interface, Visual fidelity | Candle matches its photograph (calibrated to 0.955 cd / EV100 -1.39 at 1 m) |
| E13 | Fracture editor | DONE 2026-12-26: per-body profile/density/seed, chunk preview counts, Recook in place (keeps paint), clickable chunk map to paint stronger cells, denser cells (cell splits in two at break) and locked cells that survive the break (anchored chunks), on-screen 3D chunk boxes with 0.94 gaps that hide the source body, follow the Inspector picks and are never saved; undo + manifest + break path verified in phase3_fracture_editor (61 chunks for 60 cells with 1 dense, hash 082beb30b5da520f, boxes 61 ghosts on/verify/clear, capture phase3_fracture_editor_boxes.png), Debug validation smoke phase3_fracture_editor_debug PASS validation ON 0 VUID; manifest checksum comma and swapchain TRANSFER_DST fixes landed with manifest_save_test 26/26 PASS | Main plan, Interface | Changed settings recook one wall in place |
| E14 | Asset cards: licence, memory, favourites | DONE 2026-12-24: cards show licence/memory/favourite toggle | Interface | Every card shows licence and cost |
| E15 | Heightmap state | DONE 2026-12-24: active map name/range + clear verified | Interface | Active map is named and can be cleared |
| E16 | Water plane | DONE 2026-12-24: place_water_plane command, 24 m water plane asset, procedural ripple normal + animated ripples, manifest save/load verified, capture reviewed | Interface, World systems | Placed, saved and reloaded |
| E17 | Launcher uses the editor view | DONE 2026-12-25: hub renders the editor view with shared camera (orbit/dolly via launcherOrbitBy/launcherDolly), preview toolbar EDITOR VIEW readout, LauncherPlaceFocus/LauncherRegenerate/ReturnToLauncher commands, Ctrl+Z/Ctrl+Y in the hub through commandAllowedInLauncher, hand-edit-protected regenerate confirm (Keep edits / Start fresh), LaunchEditor/ReturnToLauncher round trip, shared Place undo on preview click; `phase3_launcher_editor_view.json` PASS (verify hub=1 commands=1 shortcuts=1 orbit=1 keptDist=1 dolly=1 place=1 undo=1 redo=1 -> PASS, roundtrip editor=1 hub=1 -> PASS), pixel identity hub preview vs editor capture `tools/compare_launcher_view.py` mean_abs=0.068 (pixels log build/tests/phase3_launcher_editor_view_pixels.log), Debug validation smoke `phase3_launcher_editor_view_debug.json` PASS 0 VUID | Interface | Same camera, undo and commands |
| E18 | Rebinding screen | DONE 2026-12-24: Controls tab rebinding, persisted bindings file, loaded on startup | Interface | A rebind survives restart |
| E19 | Budget bars and graph | DONE 2026-12-24: bars, GPU history graph and spike cause | Interface | A spike names its cause |
| E20 | Foliage and rock brush | DONE 2026-12-26: `src/foliage.{h,cpp}` rule layer + `main.cpp` brush tool, sidecar rules, per-cell regrow and script tokens; `phase3_foliage.json` Release PASS (`build/tests/phase3_foliage.log`, capture `build/tests/phase3_foliage.png`: moved road clears the new corridor and regrows the old one, locks survive, rock scatter, deterministic), Debug validation PASS 0 VUID (`build/tests/phase3_foliage_debug.log`), `foliage_test` 40 checks PASS; still open: dig/build regrow triggers, extra masks, surface growth, reacting foliage | World systems | A moved road regrows its edges |
| E21 | Splines and manual decals | DONE 2026-12-26: spline tool in `src/spline_tool.{h,cpp}` + `src/meshlet.{h,cpp}` + commands and script tokens; fence 25/25 on rolling terrain and road 27 dabs PASS in `phase3_spline.json` (`build/tests/phase3_spline.log`, capture `build/tests/phase3_spline.png`), Debug validation PASS 0 VUID (`build/tests/phase3_spline_debug.log`); manual decals in `src/decal.{h,cpp}` (6 procedural alpha-cutout textures, 2x2 tile patches x 3 wrap variants, owner-local frames, oldest-small-first budget), `sandboxPlaceDecal`/`sandboxClearDecals`, decal tiles split onto fracture chunk owners on break and persist via `decalOwnerPid`; `phase3_decals.json` and `phase3_decals_split.json` Release PASS, `phase3_decals_debug.json` Debug validation PASS 0 VUID, `decal_test` PASS | World systems | Fence and road follow terrain; decals place, persist and split with broken pieces |
| E22 | Fidelity tools: light meter, false colour, debug views | DONE 2026-12-26: false colour/base colour/bounce/tex-density views; calibrated lux light meter in `src/light_meter.{h,cpp}` (ISO 2720 EV100/lux, E12 engine scale, lamp-list illuminance, 3x3 room grid check), `lmetercheck`/`lmeterroom`/`--light-meter-test`, `phase3_light_meter.json` Release PASS 42.9 s (`build/tests/phase3_light_meter.log`, capture `build/tests/phase3_light_meter.png`), Debug validation PASS 197.0 s 0 VUID (`build/tests/phase3_light_meter_debug.log`), `light_meter_test` 10 checks PASS (`build/tests/e22_light_meter_selftest.log`); 2026-12-26 closes E22: `src/fidelity_chart.{h,cpp}` grey/chrome/24-patch colour-chart reference props (assets 3200..3202, materials 32..34), per-pixel/zone frame sampling, spot-cone metering (`sandboxBodyLightPose`) and the 8-clause full-room checklist; `fidelity_chart_test` PASS, `phase3_fidelity_room.json` Release PASS 8/8 with 8 numeric assertions (`build/tests/phase3_fidelity_room.log`, capture `phase3_fidelity_room.png`) and `phase3_fidelity_room_debug.json` Debug validation PASS (`build/tests/phase3_fidelity_room_debug.log`) | Visual fidelity | Used to check one full room |
| E23 | Material value checks in the cook | DONE 2026-12-24: cook checks flag bad material values | Visual fidelity | A bad texture is flagged |
| E24 | Twelve fixed cameras and reference mode | DONE 2026-12-25: `src/photo_cameras.{h,cpp}`, `phase3_fixed_cameras.json` + `phase3_reference_mode.json` PASS, Debug validation PASS 0 VUID (details in `BACKLOG_STATUS.md` E24 row) | Visual fidelity | Live and reference images compared |
| E25 | Ordered asset browser tabs covering every placeable asset | DONE 2026-12-29: 12 ordered tabs (All, Structures, Buildings, Paths & Ground, Hemlock Forest, Trees & Plants, Rocks & Cliffs, Props & Furniture, Food & Decor, Tools & Weapons, Characters & Creatures, Lights, Water & FX), wrapping tab strip always visible, deterministic one-tab-per-asset classifier, friendly card labels + licence tags, interactive editor preloads the full 42-piece building kit, indexed search; `w17_asset_tabs.json` / `w17_hemlock_tab.json` / `w17_stairs_browser.json` Release PASS, Debug validation PASS 0 VUID (details in `BACKLOG_STATUS.md` E25 row) | Interface | Every palette asset sits in one ordered tab and can be placed |
| E26 | Downloaded staircases imported and placeable | DONE 2026-12-29: moved ClassicStair.rar + Stone_Stair_Case.* + Stone_staircase_Textures4k.zip from Downloads to `D:/Assets/stairs/`, new `tools/import_stairs_assets.py` (Blender 5.3 headless) writes `assets_src/packs/zzzzzz_stairs_stone` (14,539 tris) and `zzzzzz_stairs_classic` (20,490 tris) with metas; both load in the Structures tab; `w17_precise_place.json` + `w17_stairs_browser.json` PASS (details in `BACKLOG_STATUS.md` E26 row) | Interface | Both staircases appear in the editor and place grounded |
| E27 | World editor project management and save state | DONE 2026-12-29: new `src/project_manager.{h,cpp}` + `tests/project_manager_test.cpp` (37 checks PASS), Projects tab in the Workspace (save, save as copy, new world, open, duplicate, rename, delete, quick-save path, live UNSAVED CHANGES hash state), `projects/worlds/<slug>.scene.json` + `.project.json` metadata, script tokens `project*`; `w17_projects.json` + `w17_projects_ui.json` Release PASS, Debug validation PASS 0 VUID (details in `BACKLOG_STATUS.md` E27 row) | Interface | Named worlds save, list, open, rename, copy and delete |
| E28 | Fly mode hides the player model and viewmodel | DONE 2026-12-29: fly/editor/hub camera parks the rigged avatar (setPlayerHidden true in updateCamera for every camera path) and the hand/tool viewmodel is restricted to first-person walk; `flycheck` token; `w17_fly_no_avatar.json` Release PASS, Debug validation PASS 0 VUID (details in `BACKLOG_STATUS.md` E28 row) | Interface | Fly view shows no player body or hands |

E24 can move earlier if G4 or G5 is hard to diagnose.

## Later: Phases 4 to 6

These stay as groups until their phase begins. Split each into items then, using what the earlier phases taught.

| ID | Group | Phase | Spec |
| --- | --- | --- | --- |
| L1 | Courtyard and inn (completed 2026-12-24; split L1a-L1f all done: wall kit, closed courtyard + cannon breach, kit bevels/thickness, inn shell, inn furniture + post-cut collapse, ten material profiles validated) | 4 | Main plan, Visual fidelity |
| L2 | Reflections with Ray Reconstruction (split: L2a roughness blend + wet reflections, L2b same-frame break reflections, L2c reflections-only debug view, L2d DLSS Ray Reconstruction wired via kFeatureDLSS_RR replacing NRD with guide buffers and NRD+SR fallback — all done 2026-12-24) | 4 | Visual fidelity |
| L3 | Many lights, flame light in fog | 4 | Visual fidelity |
| L4 | Bloom, first grading, quality modes and benchmark (done 2026-12-24: energy-conserving quarter-res gaussian bloom added pre-exposure, four slowly-blended place/weather grade presets, low/medium/high/ultra quality modes with low running without ray tracing, benchmark picks ultra at 1080p in 5.22 ms/frame) | 4 | Visual fidelity |
| L4b | 4K budget re-measure with L2/L4/L5 enabled and low-quality grounding capture (audit P4-3; 2026-12-25: output-identical optimizations land 4K native courtyard at 15.53 ms avg / p95 16.47 / max 17.56 at 1024 tex cap and 17.41 avg / p95 18.50 / max 19.24 at 2048 cap in `phase4_perf_4k_native`, default 2560x1392 interactive window 9.64 ms no-DLSS / 5.47 ms DLSS Quality; Sponza 4K 2048 cap: no DLSS 25.65 ms avg / p95 28.58 / max 36.71 open, DLSS Quality 13.85 / p95 14.99 / max 15.46 PASS, DLSS Quality + RR 13.76 / p95 15.19 / max 16.28 PASS; low-quality grounding capture `phase4_quality_low_grounding` PASS) | 4 | Visual fidelity |
| L5a | Physical sky, wind, wetness, splashes (increment done 2026-12-24: analytic physical sky verified with sun/clouds/haze, wind gust modulation, wet-surface rain splash rings/crowns in resolve) | 4 | Visual fidelity, World systems |
| L5b | Full physical sky time-of-day (moon/stars) and 4K storm performance (audit P4-4; night sky with stars/moon done 2026-12-25 in `lighting_seams.glsl` `evalPhysicalSky`, `phase4_sky_night` PASS + Debug smoke; 4K storm 2048 cap, 180 frames, DLSS off 17.692 ms avg / p95 18.609 / max 19.512, DLSS Quality 10.231 ms avg / p95 11.974 / max 12.484 PASS in `phase4_perf_4k_storm` / `phase4_perf_4k_storm_dlss`) | 4 | Visual fidelity, World systems |
| L2e | DONE 2026-12-26: `tools/reflection_metrics.py` (NRD/RR rmse vs 16-spp reference, moving-camera temporal stability, RR active), RR fault-injection + RR-off + Streamline-off fallback scenarios PASS, Debug validation fallback PASS 0 VUID (details in `BACKLOG_STATUS.md` L2e row) | 4 | Visual fidelity |
| L6a | First fire: ignite burnable element, flames/embers/smoke, char damage overlay and flickering fire light (done 2026-12-24 increment: script token `ignite`, `updateSandboxFire`, dust-pool flame sprites, warm point light, phase4_fire test PASS; sprite-only fire follow-up L6a2 open per audit P4-5) | 4 | World systems |
| L6a2 | Fire quality: volumetric flame/smoke column, visible charring, wind/rain interaction, configurable burn (audit P4-5; done 2026-12-25: `fireBurnSeconds`, denser smoke column, embers, wind drift, rain extinguish > 0.75, `phase4_fire` + `phase4_fire_rain` PASS + Debug smokes) | 4 | World systems |
| L6b | Banners (cloth) and climbing rope (DONE 2026-12-26: `banner_cloth` 3021 with wind sway in visibility.vert + `climbing_rope` 3022 climbed/mantled via the ladder runtime, cut by pickaxe and burned through dropping the anchor; `phase4_banner_rope` + `phase4_banner_rope_calm` PASS, build/tests/phase4_banner_rope*.log/png) | 4 | World systems |
| L7 | DONE 2026-12-26: tiled nav grid with per-tile dirty rebuild and 260 m span (520x520 cells, 1089 tiles), obstacle blockers, A* routing, `navcarve` footprint-base fix so carving hills opens walkable shortcuts; `l7_nav_large.json` Release PASS (reroute shrink 92.20 -> 87.07, NPC travelled 134.22 m, capture `l7_nav_large.png`), `l7_nav_debug.json` Debug validation PASS 0 VUID, `nav_grid_test` 22/22 PASS Release+Debug (details in `BACKLOG_STATUS.md` L7 row) | 4 | Main plan |
| L8 | Hands, animation, doors, ladders, horse | 5 | Main plan |
| L9 | Combat, damage, pinning, carrying | 5 | Main plan, World systems |
| L10 | Scripting, game screens, settings, saves (L10a scripting wire-in DONE 2026-12-26: sandboxed Lua runtime, triggers, editor command bridge, object lookup, `--lua-script`, `luarun`/`luareload`/`luastatus`/`luaevent`, break/noise/burn hooks, `script_runtime_test` + `phase5_lua_scripting` Release PASS and Debug validation PASS; L10b/L10c game interface, settings and thumbnail saves open) | 5 | World systems, Interface |
| L11 | Acoustics through broken walls, music, ambience (L11a/L11b done; L11c ambience beds, point sounds, music layers, ducking, scripted scenario `phase5_ambience_music` and Debug validation smoke landed 2026-12-25; crusader score landed 2026-12-26 via the offline ACE-Step 1.5 pipeline: `tools/generate_crusader_music.py` + `tools/cook_crusader_music.py` -> three 8-bar 72 BPM 26.67 s loops in `assets/audio/music/crusader_{calm,tension,danger}.wav` + `crusader_music.json`, loaded by `src/music_assets.{h,cpp}` and mixed by `src/ambience_audio.{h,cpp}` with procedural fallback; evidence `build/tests/l11c_cook_music.log`, `build/tests/l11c_crusader_music_release.log`, `build/tests/l11c_crusader_music_debug.log`, spectrogram `build/tests/l11c_crusader_spectrogram.png`, weights stay outside the repo at D:/ACE-Step-1.5; both engine runs used VK_TRIANGLE_DISABLE_STREAMLINE=1 for the unrelated Streamline startup crash; bus-volume UI, foley and 64-voice budget open) | 5 | World systems |
| L12 | Floating bodies and swimming (done 2026-12-25: `src/water_body.{h,cpp}` density-driven float targets, swimmer surface/dive/breath state and underwater view factor, live walk-mode swim hook, scripted `phase5_water` PASS + `water_body_test` + Debug validation smoke; surface ripple/wake rendering, currents and flooding remain with L16 water items) | 5 | World systems |
| L13 | NPC routines (L13a scripted daily routine + L13b reactions to breaks/smoke/noise, herd panic, yield lines, throttled background updates done 2026-12-25; language-model NPCs remain) | 5 | Main plan |
| L14 | Dungeon, great hall, library, palace, pier, horizon | 6 | Main plan |
| L15 | World streaming and distant detail | 6 | World systems |
| L16 | Spreading fire, flooding, snow, storms, clouds (L16a fire spread, L16b lightning, L16c flooding DONE 2026-12-26: `src/flood.{h,cpp}`, `sandboxSetWaterPlaneLevel`, flood optics keys, `updateFlood`, `--flood-test`, `flood_test` + `phase4_flooding` Release PASS and Debug validation PASS; snow preset present but untested, volumetric storm clouds open) | 6 | World systems, Visual fidelity |
| L17 | Depth of field, final grading, photo mode, frame generation | 6 | Visual fidelity |
| L18 | Language-model NPCs and speech (partial 2026-12-25: HTTP path integration-tested; GBNF/json_schema grammar-constrained action JSON, strict reply validator, exact enum dispatch and safe-talk gating in `src/llm_grammar.{h,cpp}`; SSE token streaming with progressive speech bubble, first-token latency and in-flight cancel with no mock fallback; still open: embedded llama.cpp Gemma weights, TTS/speech) | 6 | Main plan |
| L19 | Packaging and release build | 6 | World systems |

## Questions that block work

| ID | Question | Blocks |
| --- | --- | --- |
| Q1 | Does the RTXDI licence allow shipping it in this game? | L3 |
| Q2 | Does CGTrader allow neural texture compression and DLSS with its assets? | L2, and any use of that compression |
| Q3 | Which graphics card and memory size is the target? | G2, G12 |
| Q4 | Must it run on AMD or Intel cards? | L2, L3 |
| Q5 | Single player on Windows PC only? | L9, L10 |
