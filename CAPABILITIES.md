# Editor & In-Game Map-Building Capabilities — vk_triangle

Audit based on the current source (`src/main.cpp`, `src/meshlet.cpp`,
`src/accel_struct_manager.cpp`, `shaders/`) and verified runs. This is intentionally
critical: working features and missing/broken pieces are separated.

Status legend: **WORKING** (implemented and exercised), **PARTIAL** (code exists,
incomplete or not validated end-to-end), **GAP** (missing or regressed).

---

## 1. Launcher / World Builder (pre-spawn editor)

The launcher hub opens before entering the sandbox and owns a live 3D preview.

### World generation
- **WORKING** — Scene template list (`projects/templates/*.scene.json` and saved
  projects); clicking a template loads it into the preview.
- **WORKING** — Open external asset file (`.glb` / `.gltf` / `.zip` / `.fbx`).
- **WORKING** — Map size presets: 64 m, 128 m, 256 m, 512 m (regenerates world).
- **WORKING** — Relief presets: Flat, Rolling Hills, Valley & Ridge, Cliffside.
- **WORKING** — Orbit / Elevation / Distance preview camera sliders.
- **WORKING** — Terrain stats readout (chunk grid, voxel size, world size, focus height).
- **WORKING** — Content density sliders: Structures, Props, Flora, Fauna.
- **WORKING** — "Populate Selected Pools" scatters generated content around preview.
- **PARTIAL** — Changing map size / relief / pooling triggers a fresh generated
  world in the preview, but there is no dedicated "Save As Template" action in the
  launcher bar; saving a template still goes through the in-game manifest tools.
- **GAP** — No preview undo/redo for launcher placement/scatter steps.
- **GAP** — No preview box-select / delete / duplicate / numeric coordinates.

### Asset & environment selection
- **WORKING** — Asset selector tabs: Trees, Grass, Stone, Assets, Ground, Sky,
  Textures, Animals, People, with thumbnail cards and swatch previews.
- **WORKING** — Place at focus, Scatter 8, plus category quick actions
  (scatter trees / grass tufts / rocks / animals).
- **WORKING** — Painter mode: drag in the live preview with Brush radius and
  Density sliders; works for grass, plants, trees and selected assets.
- **WORKING** — Ground texture swatches apply live to the terrain material.
- **WORKING** — HDRI sky cards crossfade the preview sky and (when auto-sun is on)
  pull sun elevation/azimuth/color and horizon tint from sky metadata.
- **WORKING** — Avatar picker: 8 rigged humanoid characters + `npc_humanoid` +
  `street_rat`; `playerModel` rebuilds the world with the chosen avatar.
- **PARTIAL** — Ground tab filters with a hard-coded keyword heuristic rather than
  the full 41-texture 6-tier registry; many texture sets are not reachable from
  the swatch list.
- **PARTIAL** — Paint/scatter in the launcher operates on the preview; there is no
  explicit "commit preview edits to a manifest" button, so persistence depends on
  entering the sandbox and saving there.
- **GAP** — No metadata editor for collider type, mass, tags, LODs, or material
  overrides. Asset class filters are substring heuristics, not real metadata tags.
- **GAP** — No preview lighting controls beyond sky/sun auto-apply; weather
  runtime is configured after launch.

### Launch boundary
- **WORKING** — One launch action enters the sandbox; banquet template can spawn
  the player inside the keep.
- **PARTIAL** — World rebuild is synchronous and blocks the UI; 512 m worlds and
  heavy scan sets are slow to regenerate.
- **PARTIAL** — Terrain cell streaming (L15a) unloads and reloads SDF chunks by distance (`chunkStreamRadius`, damage kept); no async generation/progress UI and no streaming boot, and 8K hero texture streaming is still missing, so oversized maps can still stall or exceed memory.

---

## 2. In-game editor (fly/sandbox mode)

### HUD and navigation
- **WORKING** — Top quick-bar: scene switch, fly/walk mode, snap toggles, grid
  size, Auto-Conform, Undo/Redo, sun sliders, FPS, save, settings.
- **WORKING** — `F1` / backtick quick control panel; `Esc` pause/settings menu;
  `Tab` block/asset drawer with three tabs (Assets, Terrain, Break).
- **WORKING** — Bottom hotbar `1-9` / `0`: slot 0 Place, slot 1 Terrain, slot 2
  Pickaxe, slots 3-8 pinned assets; mouse click, digit keys and script hotkeys
  share `activateHotbarSlot`.
- **WORKING** — Cursor policy: OS cursor in launcher, menus, inventory, LLM chat,
  ImGui hover and Alt-hold; relative look only during live play.
- **PARTIAL** — Help screen is now generated from a binding table with the active
  input context highlighted (`InputContext`), and the HUD no longer advertises
  stale V/T bindings; full SDL event dispatch is still partly legacy branches.
- **GAP** — No rebindable keys, no gamepad support, no configurable hotbar beyond
  the fixed pin layout.

### Placement / build tool
- **WORKING** — Palette placement with ghost preview and build grid overlay.
- **WORKING** — Independent snap X/Y/Z, step sizes, linked snap, angle snap,
  vertical stack snap; overlap rejection; align-to-face; auto-conform terrain.
- **WORKING** — Rotate yaw / pitch / roll (`R`, `X`, `Z`, Shift reverses), flip
  (`F`), mouse-wheel yaw stepping.
- **WORKING** — Place (LMB) and secondary tool action (RMB); `1-9`/`0` and the
  inventory drawer share the same tool/asset selection state.
- **WORKING** — Select / Move / Rotate / Scale modes with a 3-axis gizmo drag.
- **WORKING** — Delete (`Delete`/`Backspace`) with a single-level "Undo Delete"
  (`Ctrl+Shift+Z`); CSG undo/redo (`Ctrl+Z` / `Ctrl+Y`).
- **PARTIAL** — Gizmo transforms and normal placements are not integrated into a
  general undo stack; only CSG operations have real undo/redo and delete has one
  restore step.
- **GAP** — No duplicate/copy-paste, multi-select, box select, group/ungroup,
  prefab library, alignment/distribution tools, numeric transform entry, or
  local/world pivot toggle.
- **GAP** — No asset drag-and-drop from inventory into the viewport; selection is
  click/crosshair-based only.

### Terrain and SDF sculpting
- **WORKING** — Dual Contouring SDF terrain with chunked dirty rebuilds.
- **WORKING** — Terrain tools: Dig/Carve, Raise, Flatten, Smooth, Material Paint.
- **WORKING** — Earth depth, bedrock floor Y, hard-bedrock clamp.
- **WORKING** — Brush radius, strength, falloff and shape (sphere / box / cylinder).
- **WORKING** — Paint material dropdown plus four Poly Haven ground swatches;
  dug cut walls transition topsoil toward mossy cliff by slope/depth.
- **WORKING** — CSG undo/redo and live op/redo/dirty-chunk counters.
- **PARTIAL** — UI exposes only 4 paint materials plus 4 swatches, while the
  project contains 41 4K texture sets; there is no full tiered material browser
  or per-layer splat weight editor.
- **GAP** — No terrain heightmap import/export, water plane/water tool, terrain
  hole/cave prefab, or terrain resolution/voxel/chunk settings in the GUI (those
  are CLI/config-only).
- **GAP** — NavGrid rebuild is configured to a fixed 44 m span near the origin;
  NPC navigation therefore does not cover the larger 64-512 m map presets.

### Destruction and physics
- **WORKING** — Break tools exposed in UI: Pickaxe, Sledgehammer, Demolish, Spade,
  Axe; configurable hits-to-break, damage radius, break impulse, hold repeat.
- **WORKING** — Progressive pickaxe damage with impact at swing apex; sledgehammer
  double damage; one-hit Demolish; BFS unsupported-piece collapse under gravity.
- **WORKING** — Dynamic rubble/transport bodies via Jolt; capped rubble pool
  (`maxRubbleBodies`, default 128) with live count readouts.
- **WORKING** — Delete selected + undo delete; terrain undo from destruction tab.
- **PARTIAL** — Cobblestone shatter exposes underlying SDF dirt, but the broader
  material-aware crack/debris profiles for masonry, roofing, timber and rock are
  not complete end-to-end.
- **GAP** — Destruction state (cracks, damaged stages, spawned rubble) is not
  saved/restored in manifests; there is no repair/rebuild tool.
- **GAP** — No structural stress model beyond unsupported/connectivity collapse;
  no object-level mass/toughness editor.

### Save / load / config
- **WORKING** — `F6` saves a scene manifest (terrain seed, SDF/CSG ops, custom
  assets, custom textures, material overrides, player pose, body instances and
  velocities) to the quick-save path.
- **WORKING** — `F7` loads the quick-save manifest (full world rebuild); `F8`
  resets the starter site; `F5` hot-reloads config files.
- **WORKING** — CLI/config knobs for most editor and rendering settings.
- **PARTIAL** — Save path is a single fixed quick-save path; no save slots,
  Save As browser, autosave, or crash-recovery file.
- **GAP** — Weather/sky/lighting settings, hotbar pin choices, runtime rubble and
  damaged-body state, NPC paths/routines, and editor undo history are not stored
  in the scene manifest (weather/lighting live in `optics.cfg`/`lighting.cfg`).
- **PARTIAL** — Terrain cell streaming (L15a) is landed for SDF chunks; full loading/rebuilding still blocks the frame and resets runtime entities, and 8K hero texture streaming is open.

### Assets, materials, rendering in the editor
- **WORKING** — Asset palette includes the 11-piece medieval kit, 6 scanned props,
  33 PBR packs, 48 imported scans/slices/shards, rigged characters/fauna and 25
  HDRI skies.
- **WORKING** — 41 4K texture sets are organized in a 6-tier registry with BC7 /
  BC5 / BC4 compression and disk cache; POM/terrain material logic is wired.
- **WORKING** — Weather presets and HDRI crossfade, wetness/puddles, sun controls,
  DLSS preset selection and render-scale behavior.
- **PARTIAL** — DLSS Super Resolution render scaling is in place; DLSS Ray
  Reconstruction, Reflex and frame generation are not yet wired.
- **PARTIAL** — Volumetric/clamping/contact-AO fixes landed, but bloom, local
  eye adaptation, depth-of-field bokeh and weather LUT grading remain incomplete.
- **GAP** — No in-editor material instance editor (roughness/metalness/porosity
  per object beyond the sparse override fields) and no visual light-source
  placement tool (Lantern point lights are asset-driven, not an editor light).

---

## 3. In-game walk-mode play and map interaction

- **WORKING** — `T` toggles fly/walk; walk mode uses Jolt character stepping,
  gravity, jump, terrain grounding and a sprint ramp from walk to run.
- **WORKING** — Third-person orbit camera with wheel zoom, shoulder offset and
  terrain/world collision boom; first-person camera parks the avatar and shows
  the tool hand viewmodel.
- **WORKING** — Active tool/sword/shield follow hand bones in third person;
  `H` equips/unequips sword; left-click in walk mode triggers arm/tool/sword
  swings; right-click holds block when armed.
- **WORKING** — `E` mounts/dismounts the realistic horse when within range;
  scripted `n` mount path exists; horse has idle/walk/run/eat clips.
- **WORKING** — `V` toggles first/third camera (persisted in `optics.cfg`);
  `Y` toggles LLM chat; `Alt` dodge roll; `F` weapon kick; numeric hotbar works
  in walk mode.
- **PARTIAL** — Walk-mode building is intentionally limited: LMB is an arm/tool
  swing, so block placement requires switching back to fly mode; there is no
  dedicated "build reach" or placement prompt while walking.
- **WORKING** — Walk-mode terrain tools now route to the shared
  `applyTerrainToolAtCrosshair` path and the pending swing action distinguishes
  terrain from pickaxe at impact; regression test
  `tools/tests/walk_terrain_carve.json` passes.
- **WORKING** — First-person hands are the game content pack progression: bare male
  arms (4K skin atlas) and Knight gloves 1 (gauntlets plus extracted knight tunic
  sleeves), swapped by the armor toggle; per-tool framing for pickaxe, spade, axe,
  hammer and sword, GGX key/rim/sun plus horizon environment reflection into the HDR target.
- **PARTIAL** — Hands are arm/sleeve meshes rather than finger-animated rigs: no
  finger animation, shield viewmodel or hand IK yet.
- **GAP** — No climbing/ladder/mantle state, no interactive hinged doors, no
  wine cellar/keep vertical slice content, no NPC routine schedules beyond the
  single keeper and scripted scenarios.
- **WORKING** — Melee combat core (L9a/L9b/L9c): 2.2 m sweep at the impact apex,
  0.22 s parry window with 1.2 s stagger, dodge i-frames, kick guard-break, hit-stop,
  health/stamina, sword-clash sparks and transient clash light, combat director
  intents, and weight-limited carry/throw with rubble pin and escape; headless
  scenarios PASS.
- **PARTIAL** — Full combat sweep/LOS/multi-target polish and a ten-minute hand-played
  playthrough remain open (audit P5-2 and the Phase 5 gate).
- **GAP** — Horse mounting is code-only and unverified interactively: no proper
  saddle-bone parenting, no mounted slope pitch alignment, no mounted jump, and
  dismount uses a fixed side offset rather than a clear-space raycast.
- **GAP** — Animation polish: basic speed selection/crossfade only; no 2-bone
  foot IK, pelvis slope adjustment, upper/lower-body masks or head look-at.
  Climbing/rope/ladder clips are still absent from the retargeted library.
- **PARTIAL** — Local LLM prototype: asynchronous HTTP client to LM Studio with
  persona, memory, world context, JSON speech/emotion/action parsing, NavGrid action
  execution, speech bubble, debug panel and offline mock fallback (live reply captured
  with gemma-3-4b-it in `build/npc_llm_test.log`).
- **GAP** — Embedded llama.cpp with a local Gemma 4 GGUF, GBNF-constrained action
  JSON, token streaming/cancel, dialogue camera/DoF, TTS and spatial voice are not
  started; the Step 5 4K capture was made with the offline mock.
- **PARTIAL** — Procedural audio: 48 material-pair impact banks, collapse banks and
  acoustic gain/reverb through broken walls are wired into gameplay; 7 ambience beds,
  4 point-sound kinds, ducking, bird silence and 3 music layers run in the live loop
  (standalone self-test PASS). Open: shared threaded stereo mixer (currently two mono
  SDL3 streams), 64-voice cap, spatial panning, low-pass occlusion, reachable bus
  volumes, footstep/hoof/foley recordings, scene-geometry acoustics and a real music
  score (layers are short synthesised drone loops).

---

## 4. Critical gap summary (priority order)

### P0 — broken or misleading now
1. ~~Walk-mode terrain tool click misrouted~~ — fixed and covered by the
   scripted carve regression test.
2. ~~Help/HUD text stale~~ — help table now generated from bindings; remaining
   input work is the full named-context event dispatch refactor.
3. The Step 5 Gemma 4K capture was produced with the offline mock and the
   embedded-model gate is open (see section 7).

### P1 — required for credible map building
4. General object undo/redo, multi-select, duplicate, box select, numeric
   transforms, prefab/group workflow.
5. Full 41-texture material picker/splat painting instead of 4 hard-coded swatches;
   add terrain parameter GUI and nav-grid coverage for large maps.
6. Save manifest needs editor UI for paths/slots, and should capture weather/
   lighting/pin configuration or clearly split them into `optics.cfg`.
7. Asset metadata/tag browser (replace heuristic class chips), drag-drop, delete
   and duplicate inside the launcher preview.
8. Asynchronous world rebuild/loading with progress; current synchronous rebuild
   stalls and resets runtime state on map-size/config changes.

### P1 — required for the playable medieval slice
9. Hands polish on top of the landed arm/sleeve viewmodel: finger animation,
   shield viewmodel and hand IK.
10. Retarget climbing/rope/ladder clips; add ladder/ledge climb + mantle state.
11. Combat polish on top of the landed L9a/b/c core: full sweep/LOS/multi-target
    completion and the ten-minute hand-played playthrough gate.
12. Hinged `E` doors, cellar SDF chamber, furnished keep, ladders and NPC routines.
13. Verify horse mount/ride/dismount interactively; saddle parenting, mounted
    camera, jump/slope pitch, clear-space dismount.
14. Foot IK/head look-at/body masks and remaining animation polish.

### P2 — visual and systems completion
15. DLSS RR, Reflex, frame generation; bloom, eye adaptation, dialogue bokeh DoF,
    weather LUT grading.
16. Global material-aware destruction profiles + saved damage/rubble state.
17. Audio and music: shared threaded stereo mixer with a 64-voice cap and low-pass
    occlusion, footsteps/hooves/foley and recorded impact banks, scene-geometry
    acoustics, real multi-stem music score layers; streaming acceptance (8K texture
    streaming, one-hour 512 m soak, streaming scene in demo and package).
18. Embedded llama.cpp Gemma-4, GBNF actions, local CPU TTS, Witcher-style dialogue
    mode with DoF camera, spatial audio and NPC daily routines.
19. Performance/VRAM headroom pass at 4K for large maps and dense scan sets.

---

## 5. Quick reference — current controls

| Input | Action |
|---|---|
| `W A S D` | Move / fly |
| Mouse | Orbit/look; wheel zoom in third person, yaw in build, radius in brushes |
| `Space` | Jump (walk) / up (fly) |
| `Ctrl` / `C` / `Q` | Down (fly) |
| `Shift` (walk) | Sneak/crouch |
| `T` | Toggle walk / fly |
| `V` | Toggle first / third camera |
| `Y` | Toggle LLM chat |
| `1`-`9`, `0` | Hotbar: Place, Terrain, Pickaxe, pinned assets |
| `Tab` | Inventory drawer (Assets / Terrain / Break) |
| `F1` / backtick | Toggle HUD control panel |
| `Esc` | Pause/settings menu (or close inventory) |
| `F2`/`F3`/`F4` | Open inventory tabs Assets / Terrain / Break |
| `R` / `X` / `Z` | Rotate build yaw / pitch / roll |
| `F` | Flip build piece, or sword kick when armed in walk |
| `Wheel` (build) | Step-rotate selected placement |
| `LMB` | Place/tool action in fly; arm/tool/sword swing in walk |
| `RMB` | Secondary tool action; hold block when armed in walk |
| `Delete` / `Backspace` | Delete selected body |
| `Ctrl+Z` / `Ctrl+Y` | CSG undo / redo |
| `Ctrl+Shift+Z` | Undo last delete |
| `F5` | Reload config |
| `F6` / `F7` / `F8` | Save manifest / load manifest / reset starter site |
| `F11` | Fullscreen |
| `H` | Equip/unequip player sword in walk mode |
| `E` | Mount/dismount horse in walk mode |
| `Alt` | Dodge roll in walk mode |
| `Left click` (walk) | Arm swing / tool swing / sword combo |

---

## 6. Update — 2026-12-23 (Phase 2 decision point + Phase 3 editor pass)

Status changes since the audit above:

- **Destruction (Phase 2)** — `wine_barrel_01`/`folding_wooden_stool` break into pre-cut shards;
  medieval kit walls, doors, windows, pillars, beams, floors, stairs, roof slopes and
  battlements fracture into material-matched beveled chunks (ashlar blocks, timber
  splinters, slate tiles, cobble stones). Occupancy ray-casting skips door/window/crenel
  voids. Chunk skin faces keep the kit PBR material while cut/bevel faces use interior
  materials (12 broken masonry, 13 raw splintered wood, 14 exposed earth). Unsupported
  pieces fail through a multi-frame load solver, landings spawn material chips, settled
  rubble merges into static Jolt bodies, and procedural SDL3 impact sounds play for stone,
  timber, slate and cobble breaks.
- **Break cost** — kit fracture CPU cost is 0.7-2.4 ms Release (spawn + collapse + cached
  instance refresh + TLAS), down from ~90 ms before the cached body-mesh refresh.
- **Save/load** — wall break -> save -> load -> second wall break passes with identical
  manifest hash; dynamic chunks are persisted as normal bodies.
- **Editor (Phase 3)** — Selected Object panel with typed Position/Yaw/Uniform scale,
  Apply transform and Drop to surface; Outliner with filter; Ctrl+D/F9 undoable duplicate;
  F10 repair (intact transform + health saved at first hit); F12 structure check with
  unsupported-piece warnings; warm/cool editor point-light assets with ray-query shadows;
  break-material filter chips in the asset browser; searchable all-41 texture-set paint
  browser; Project Save As / Load path / Save as template; live budget meter
  (GPU ms vs 16.6/25 caps, body/rubble caps, RT BLAS/TLAS/VRAM, chunks/anchors/dynamic/sky VRAM).

Still open (critical):

- Dust particles are not implemented (impact/landing sounds and chips exist).
- GPU frame-budget re-measurement for a wall break must be redone on an idle GPU; the
  session capture was contaminated by an external GPU-heavy process.
- 1,000 awake + 8,000 asleep debris stress target not yet reached (body cap 1,536).
- Photoreal broken faces still lack dust/grime settling, wetness/moss and a local
  lighting-history reset.
- Multi-select/box select, copy/paste arrays/groups/prefabs, heightmap import/export,
  water plane, smart wall-line pieces, fracture editor and damage sandbox remain to do.
- The launcher preview is still a separate path from the full editor.
- First-person rigged hands, climbing, combat, doors, horse polish and audio routines
  remained Phase 4/5 work as of 2026-12-23. Combat, first-person hands, terrain cell
  streaming and procedural ambience/music have since landed; see section 7.

---

## 7. Update — 2026-12-25 (post-audit reconciliation)

Doc reconciliation before the next engineering track. Status by area:

- **Landed:** melee combat core (L9a/b/c), first-person hands progression
  (bare hands and Knight gloves 1), terrain cell streaming (L15a), procedural
  impact/collapse/pair audio with acoustic gain through broken walls, procedural
  ambience beds + point sounds + ducking + 3 music layers (self-test PASS).
- **Prototype:** Step 5 local LLM is the LM Studio HTTP client with mock fallback
  (model name gemma-3-4b-it; live reply in `build/npc_llm_test.log`).
- **Open:** embedded llama.cpp Gemma 4 GGUF, GBNF grammar actions, token
  streaming/cancel, dialogue mode, CPU TTS; shared threaded stereo mixer, spatial
  panning, low-pass occlusion, reachable bus volumes, footstep/hoof/foley content,
  scene-geometry acoustics and a real music score; 8K hero texture streaming, the
  one-hour 512 m soak, and the streaming scene in the demo list and release package.
