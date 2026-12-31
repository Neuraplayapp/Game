# Code examples — 2026-12-30 request stream

Short, copy-ready examples for every requested topic. Code lives here, never in
chat (repository rule). Marked `existing` when the API is already in the tree,
`new module` for the files added this session, `sketch` when it is a wiring
pattern to implement next. World axes: right-handed, +Y up, +Z forward; camera
local +X right, +Y up, +Z toward viewer.

## 1. Hands and player arms (new module `src/first_person_hands.h`)

```cpp
#include "first_person_hands.h"

// Replace the inline viewmodel block in src/main.cpp updateFrameUBO().
fph::HandAnimator handAnim;          // keep as an App member, reset on tool swap

fph::HandInput in;
in.dt = dt;
in.toolKey = meshlet_.viewmodelToolKey();   // "pickaxe", "axe", "hammer", "spade", "sword"
in.walk = vmLocoWalk;
in.run = vmLocoRun;
in.lookYawRate = /* yaw delta / dt, rad/s */ 0.0f;
in.lookPitchRate = /* pitch delta / dt */ 0.0f;
in.dodgeTuck = dodgeTuck;
in.swingTime = viewmodelSwingActive_ ? viewmodelSwingTime_ : -1.0f;
in.swingDuration = viewmodelSwingDuration_;
in.landingImpulse = playerJustLanded ? 1.0f : 0.0f;

const fph::HandFrame hf = handAnim.update(in);
meshlet_.setViewmodelArmDirs(hf.rightArmDirLocal, hf.leftArmDirLocal);
const glm::mat4 world = fph::viewmodelWorldMatrix(camPos, right, up, fwd, hf.toolLocal);
meshlet_.setViewmodel(true, world, hf.swingProgress);
// hf.rightWristCam / hf.leftWristCam / hf.rightElbowCam / hf.leftElbowCam drive
// rigged MakeHuman arm IK if you swap the static OBJ hands for skinned arms;
// hf.rightCurl / hf.leftCurl drive finger joint curls (0 open .. 1 closed).
```

Rigged arm from the selected character (sketch, reuses `rigged_model.h`):

```cpp
// Arm submesh vertices weighted to upperarm/lowerarm/wrist joints are skinned
// on the CPU into the viewmodel vertex buffer (same path as rigSkinVertices).
const int wristR = rigFindJoint(rig, "wrist_r");
RigSocket grip;
grip.joint = wristR;
grip.local = glm::mat4(1.0f);          // calibrated once per hand mesh
grip.gripOffset = hf.rightGripLocal;   // from the hands module
const glm::mat4 wristWorld = rigBoneModelMatrix(rig, skinMatrices, wristR);
```

The test `tests/first_person_hands_test.cpp` asserts the 1-degree aim contract:
`hf.aimDot >= cos(1 deg)` at rest, bone lengths preserved by IK, and rest
return after a full swing.

## 2. Blending rocks into a pond and roots into trees

Rock seating (new module `src/surface_blend.h`):

```cpp
#include "surface_blend.h"

blend::RockPondInput rock;
rock.baseCenter = glm::vec3(x, 0.0f, z);
rock.height = 0.9f;          // visible rock height
rock.radius = 0.45f;         // footprint half extent
rock.waterLevel = 0.0f;      // pond/stream surface Y
rock.bedHeight = -0.65f;     // LOWEST terrain sample under the footprint
rock.slopeRise = 0.20f;      // terrain rise across the footprint
rock.targetEmerge = 0.22f;   // target fraction of height above water
const blend::RockPondSeat seat = blend::seatRockInPond(rock);
// place the rock with its bottom at seat.bottomY; collider = seat.colliderMin/Max
// shader inputs: wetlineLocalY, wetBand, foamRadius, mossBias
```

Root ring at a hemlock base:

```cpp
blend::RootAttachInput roots;
roots.treeBase = treeBasePivot;       // lowest walkable contact point
roots.trunkRadius = 0.42f;
roots.count = 5;
roots.seed = 20261230u;
roots.flareHeight = 0.40f;
for (const blend::RootTransform& r : blend::attachRootsToTree(roots)) {
    // r.position, r.direction (outward horizontal), r.pitchDeg (negative = dives down),
    // r.embedDepth, r.blendBand for the moss/soil feather
}
```

Shader contact blend twin (`shaders/contact_blend.glsl`, to add):

```glsl
#include "contact_blend.glsl"
blend::ContactWeights c = contactWeights(heightAboveWater, wetBand,
                                         heightAboveGround, contactBand, noise);
// wet = 1 - smoothstep(0, wetBand, heightAboveWater)
// foam ring, silt below water, moss within contactBand of the soil line
albedo = mix(albedo, albedo * vec3(0.55, 0.58, 0.60), c.wet * 0.6);
albedo = mix(albedo, vec3(0.20, 0.26, 0.12), c.moss * 0.35);
```

GLSL side must keep the same smoothstep bands as `blend::contactWeights`:
wet `1 - smoothstep(0, wetBand, h)`, silt `1 - smoothstep(-0.35*band,
0.65*band, h)`, foam `smoothstep(-0.10*band, 0, h) * (1 - smoothstep(0,
0.45*band, h))`, moss `(1 - smoothstep(0, contactBand, hAboveGround)) *
(0.75 + 0.25*noise) + 0.25*wet`.

## 3. Hemlock Forest assets and house-building resources

Scene placement example (`tools/gen_castle_town.py` conventions):

```python
# hemlock trees stand on the sampled terrain height, base slightly sunk
place_ue('zzzz_ue_sm_hemlock_forest_2a', x, z, h, yaw, sc, sink=-0.12 * sc)
# understory cluster around the clearing (grass / ferns / flowers)
place_ue('zzzz_ue_sm_fern_1a', x, z, h, yaw, sc, sink=-0.03)
place_ue('zzzz_ue_sm_grass_lush', x, z, h, yaw, sc, sink=-0.05)
# water plane tile on the carved stream
place(3103, x, water_y, z)                      # asset 3103 = 24 m water plane
```

Asset inventory snapshot (full list in `AGENT_HANDOVER_2026-12-30.md` §3.3):

| Use | Assets |
| --- | --- |
| Hemlocks | `zzzz_ue_sm_hemlock_forest_1a/2a/3a`, `hemlock_field_1a/1b/2a`, `hemlock_sapling_1a/1b/2a`, `hemlock_seedling_1a/1b`, `zzzz_hemlock_fir_a/b/c` |
| Understory | `ue_sm_fern_1a (+cluster1/gold/lush)`, `grass`, `grass_gold`, `grass_lush`, `talldrygrass`, `nettle`, `clovers`, `dandelion`, `poppy`, `eldenplant_01/02`, `plantcover_01`, `vibirnum`, `violetdead`, `pinesneedles`, `waterlily` |
| Rocks / logs | `ue_sm_rock_01..07`, `ue_sm_rockbulk1_lod0`, `zzzz_mh_rock_01/02`, boulder 5014, `zzzz_log_fallen`, `zzzz_log_mossy`, `ue_sm_log_lod1`, `ue_sm_log_mossy_lod1` |
| Roots / stumps | `zz_root_cluster_01`, `zzzz_root_cluster_01`, `zz_single_root`, `zzzz_single_root`, `zz_tree_stump_02`, `zzzz_tree_stump_02` |
| Grounds / water | `zzzz_floor_cobble` (street road), `zzzz_floor_pebble`, `zzzz_floor_flagstone`, `zzzz_floor_marble`, asset 3103 water |
| Houses (kit) | 42-piece building kit, `zzzz_mh_house_01/03/05/08`, `zzzz_mh_shelter_01/02`, `zzzz_mh_door_l`, `zzzz_mh_02_door_l`, `zzzz_mh_03_door_l`, 22 `Props.blend` props, `zzzzzz_stairs_stone`, `zzzzzz_stairs_classic`, 24 house height maps |
| Castle | `zzzz_castle_keep` (from `Castle+Build.blend`, 67.7k tris), `zzzz_castle_gate` (`tools/build_castle_gate.py`), foundation extension (`tools/extend_castle_foundation.py`), hall doorway (`tools/castle_hall_door.py`), fort kit copies 8250-8255 |

House placement example (`projects/templates/hemlock_castle_town.scene.json`):

```json
{ "asset": "zzzz_mh_house_03", "x": -18.0, "y": 4.16, "z": 2.51,
  "yaw": 90.0, "scale": 1.0, "name": "house_03" }
```

## 4. Why wooded areas can stutter (measurement example)

```cpp
// Existing perf line in src/meshlet.cpp printStats():
std::printf("[perf] cpu over %llu frames: world_update %.2f ms (npc %.2f, "
    "skin %.2f [%.0f verts, %.1f inst], tlas %.2f), record %.2f ms\n", ...);

// Wrap the suspects in updatSandboxInstancesAndTlas / syncTraversalElements:
const auto t0 = std::chrono::steady_clock::now();
updateSandboxInstancesAndTlas();
cpuTlasMs_ += std::chrono::duration<double, std::milli>(
    std::chrono::steady_clock::now() - t0).count();
```

Scenario evidence uses `tools/tests/tmp_walk_perf.json` (40 s walk) and
`tmp_walk_auto.json`; compare a walk on the open bank against a walk through
the hemlock stand, and repeat with `rtAlphaTest` off and
`lodDistanceScale` halved to separate the alpha-tested foliage ray cost from
the per-frame instance/TLAS rebuild. Full ranked analysis: handover §3.5.

## 5. Player animations, available animations and models

Play a clip on the player (existing):

```cpp
// src/meshlet.cpp playerPlayClip("slash1", false) or through a script token.
const int clipIdx = rigClipIndexForKey(entry, "openDoor");
// key table in meshlet.cpp kKeyDefs[] maps game keys -> anim_library clip names
// ("idle" -> sword_and_shield_idle, "walk" -> walking, "openDoor" ->
// opening_door_inwards, "openDoorOut" -> open_door_outwards, "opening" -> opening,
// "equip" -> sheathing_sword, "unequip" -> sheath_sword_1, ...).
```

Procedural pose outside clips (existing `rigged_model.h`):

```cpp
RigPoseWeights w;
w.idle = 0.0f; w.walk = 1.0f; w.run = 0.0f; w.climb = 0.0f; w.ride = 0.0f;
rigEvaluatePose(rig, -1, animTime, w, walkPhase, skinMatrices);
```

92 clips live in `assets_src/rigged/anim_library.glb`; full name list is in
handover §3.4. Player roster: knight_templar, viking_warrior, archer_forester,
wizard, monk, noblewoman, peasant_woman, townsman_blacksmith; non-player:
dwarf + 10 parts, iron_stalker, chicken, rooster, deer_male, deer_female,
horse, horse_realistic, knight_hands (details in `docs/PLAYER_MODELS.md`).

## 6. Aligning blocks (new module `src/block_align.h`)

```cpp
#include "block_align.h"

blockalign::BlockBox target{glm::vec3(0.0f), glm::vec3(1.0f, 1.0f, 0.5f), 0.0f};
blockalign::BlockBox moving{glm::vec3(4.0f, -2.0f, 7.0f), glm::vec3(0.5f), 0.0f};
const blockalign::FaceSnap snap =
    blockalign::snapFaceToFace(moving, target, glm::vec3(0.0f, 1.0f, 0.0f), 0.002f);
// snap.position -> new centre, snap.yawRad -> inherited target yaw,
// snap.gap == 0.002 (surface-to-surface), snap.valid

blockalign::RowSpec row;
row.count = 5; row.bayWidth = 2.0f; row.bayDepth = 0.4f; row.bayHeight = 3.0f;
row.lineStart = glm::vec3(10.0f, 0.0f, -3.0f);
row.lineDir = glm::vec3(0.0f, 0.0f, 1.0f);   // local +X follows this
row.baseBottomY = 1.25f;
const std::vector<blockalign::BlockBox> bays = blockalign::alignBaysAlongLine(row);

const float floorSamples[4] = {-0.2f, 0.0f, 0.3f, 0.7f};
const blockalign::GroundSnap g =
    blockalign::snapBaseToGround(floorSamples, 4, 1.0f, 0.02f);
// g.baseY = lowest sample - sinkMargin (downhill rim never floats)
```

## 7. Breaking blocks: cracked lines and break animation

Existing cracked-line path (source of truth):

```cpp
// 1. Hit: Graph::applyImpact adds/merges a local ImpactStamp and advances growT.
destruction::ImpactResult r = graph.applyImpact(hitPos, hitNormal, force);
// 2. Per frame: advance the crack growth front (kCrackGrowSeconds = 0.22 s).
graph.advanceStamps(dt);
// 3. fillCrackParams() in src/meshlet.cpp copies the two newest stamps:
//    inst.crackA = (pos, radius), inst.crackB = (shownDamage, seed, 0, 1),
//    inst.crackE = normal; same for crackC/D/F.
// 4. Shaders evaluate shaders/local_damage.glsl localCrackField():
//    lid = localCrackField(worldPos, crackA.xyz, crackE.xyz, crackA.w,
//                          crackB.x, crackB.y);
//    gl_FragColor = alpha-cutout when lid.open > 0.5; darken by lid.shade / rim.
```

Crack animation timeline (sketch matching `destruction::shownDamage`):

```cpp
const float t = std::clamp(stamp.growT, 0.0f, 1.0f);
const float ease = 1.0f - (1.0f - t) * (1.0f - t);        // ease-out front
const float shown = stamp.growFrom + (stamp.damage - stamp.growFrom) * ease;
const float front = 0.10f + 0.90f * std::pow(shown, 1.25f); // == ldCrackFront
```

Chunk detach animation sketch (to put behind `applyDetachedChunks`):

```cpp
// delay per chunk so the collapse ripples outward instead of popping at once
const float delay = 0.04f + static_cast<float>(chunkIndex) * 0.030f;
const float tChunk = timelineTime - delay;
if (tChunk < 0.0f) {
    // pre-break shudder from the hit normal, amplitude ~1.2 cm, freq ~24 Hz
} else {
    const float u = std::clamp(tChunk / 0.10f, 0.0f, 1.0f);
    const float e = u * u * (3.0f - 2.0f * u);
    const glm::vec3 kick = glm::normalize(impulse + vec3(0.0f, 1e-6f, 0.0f)) *
        (0.035f * glm::length(impulse)) * e;
    const glm::mat4 xf = glm::translate(glm::mat4(1.0f), chunkCenter + kick) *
        glm::rotate(glm::mat4(1.0f), 0.06f * e, glm::vec3(0.0f, 1.0f, 0.0f)) *
        glm::translate(glm::mat4(1.0f), -chunkCenter) * restTransform;
}
```

## 8. Castle gate and opening animation (sketch `src/castle_gate.h`)

```cpp
struct GateSpec {
    float openingWidth = 3.6f;   // between hinge posts
    float leafHeight = 4.2f;
    float maxOpenAngleDeg = 105.0f;
    float boltLiftSeconds = 0.45f;
    float swingSeconds = 2.1f;
    float closeSeconds = 1.8f;
};
enum class GatePhase { Closed, Unlocking, Opening, Open, Closing };
struct GateState { GatePhase phase = GatePhase::Closed; float progress = 0.0f; float time = 0.0f; };

// Gate-local plane: opening along X, gate normal +Z (outside), courtyard -Z.
// Left hinge at (-w/2, 0, 0), leaf extends +X; right hinge at (+w/2, 0, 0),
// leaf mirrored with scale(-1, 1, 1). Inward open = left rotY(+theta),
// right rotY(-theta); free edges meet at x=0 when closed.
inline glm::mat4 leafMatrix(bool rightLeaf, float halfWidth, float theta) {
    const float sx = rightLeaf ? -1.0f : 1.0f;
    const float hx = rightLeaf ? halfWidth : -halfWidth;
    const float ang = rightLeaf ? -theta : theta;
    return glm::translate(glm::mat4(1.0f), glm::vec3(hx, 0.0f, 0.0f)) *
        glm::rotate(glm::mat4(1.0f), ang, glm::vec3(0.0f, 1.0f, 0.0f)) *
        glm::scale(glm::mat4(1.0f), glm::vec3(sx, 1.0f, 1.0f));
}
// clear width = w * (1 - cos(theta)); passable when clearWidth >= 0.9 m.
```

Asset split: `tools/build_castle_gate.py` currently writes one merged
`zzzz_castle_gate`. Split it into the static dressed-stone portal and two oak
leaf GLBs (left leaf authored hinge-at-origin, extends +X; right leaf uses
`leafMatrix(true, ...)`), register both bodies with the traversal runtime and
the `GateState` timeline above.

## 9. Horses and mounting animations (sketch `src/horse_mount.h`)

```cpp
enum class MountPhase { Dismounted, Mounting, Mounted, Dismounting };
struct MountState {
    MountPhase phase = MountPhase::Dismounted;
    float time = 0.0f;
    float blend = 0.0f;      // 0 rider on ground .. 1 seated in saddle
};
// Rider seat comes from the named socket in src/rigged_model.cpp:
RigSocket saddle;
rigFindSocket(horseRig, "mount.saddle", saddle);
const glm::mat4 seatWorld = rigSocketWorld(horseRig, horseSkin, horseBody, saddle);
// Directionality assertion (must pass for every mount):
const glm::vec3 riderFwd = glm::vec3(std::sin(riderYaw), 0.0f, std::cos(riderYaw));
const glm::vec3 horseFwd = glm::vec3(std::sin(horseYaw), 0.0f, std::cos(horseYaw));
const float fwdDot = glm::dot(riderFwd, horseFwd);   // >= cos(1 deg)
// Ride pose: RigPoseWeights{ idle=0, walk=0, run=0, talk=0, climb=0, ride=blend }
// Gait cadence from ground speed (existing nominal walk 1.6, run 7.0 m/s):
const float rate = horseSpeed > 4.0f ? std::clamp(horseSpeed / 7.0f, 0.65f, 1.5f)
                                     : std::clamp(horseSpeed / 1.6f, 0.5f, 1.8f);
```

Mounting animation: 0.7 s vault (blend 0 -> 1, hand reaches saddle horn, leg
swings over), dismount 0.6 s to the horse left side, hoof grounding uses the
skinned minimum vertex (existing `phase3_mount_audit`).

## 10. Armor system, menu and equip (sketch `src/armor_system.h`)

```cpp
enum class ArmorSlot { Head, Shoulders, Chest, Hands, Legs, Feet, Waist, Back, Count };
struct ArmorPiece {
    std::string id;            // "knight_gloves_1", "dwarf_belt", "steel_cuirass"
    ArmorSlot slot = ArmorSlot::Chest;
    std::string partAsset;     // attached skinned part asset name (dwarf_*)
    std::string handSet;       // "knightGloves" switches the first-person set
    float protection = 0.0f;   // damage reduction 0..1
    float weight = 0.0f;
};
struct ArmorLoadout {
    std::array<std::string, static_cast<size_t>(ArmorSlot::Count)> equipped;
    bool equip(const ArmorPiece& piece) { equipped[slotIndex(piece.slot)] = piece.id; return true; }
    bool unequip(ArmorSlot slot) { equipped[slotIndex(slot)].clear(); return true; }
    float totalProtection(const Registry& r) const { /* sum of equipped pieces */ }
};
// Wiring in src/main.cpp:
//  - inventory 8 slots already exist; call setPlayerPartsVisible for partAsset,
//  - Hands slot -> game.json firstPersonHands set (already drives knight gloves),
//  - Chest/Head/... need modular meshes for MakeHuman characters (asset task),
//  - persist equipped ids in scene/project manifest; undo via editor command.
```

Menu hook example (each control is one command, per rules):

```cpp
{EditorCommandId::EquipItem, "equip_item", "Equip", ...}  // runCommand -> armor_.equip(...)
// main menu pages: mainMenuPage_ 0 main / 1 single player / 2 character creation /
// 3 world creator hub; add an "Armor" tab inside the inventory/equipment panel.
```

## 11. Pickup after breaking and supporting systems

```cpp
// When a chunk detaches in applyDetachedChunks() (src/meshlet.cpp):
struct GroundDrop {
    uint64_t dropId = 0;
    std::string itemId;      // e.g. "block_plank_door" or broken block asset name
    int quantity = 1;
    float mass = 1.0f;
    glm::vec3 position{0.0f};
    uint64_t sourcePersistentId = 0;
};
// Register one drop per detached chunk (or merge nearby chunks of one block);
// spawn a small visible rubble body (isRubble = true, anchored = false), tag
// its persistent id so save/load restores the drop.

// E-interact pickup already exists for inventory drops (nearest within 2.8 m):
// find nearest ground drop in front of the camera, add stack to inventory,
// remove the rubble body, log "[pickup] item=... qty=... stack=...".
// Re-place uses the existing placement command (undoable) so a picked-up
// block can be placed back as a building piece.
```

Save/load of equipped items, drops and gate state uses the existing versioned
scene manifest and `saveSceneManifest()` path; every mutation goes through the
command registry so undo/redo and scripted tests cover it (see
`AGENT_HANDOVER_2026-12-30.md` §5.2 for the ordered work list and required
named tests/captures).

<!-- ASSET-INVENTORY-BEGIN -->

## Appendix A - complete asset and pack inventory (generated 2026-12-30)

Generated by `tools/build_asset_inventory_doc.py` from the repository files:
every pack folder under `assets_src/packs` with every file/GLB item inside,
scene usage from all `projects/**/*.scene.json`, rigged GLB headers,
`character_creation.json`, `game.json` and `anim_library.glb`.

### A.1 Assets placed in the Hemlock Castle Town scene

Scene: `projects/templates/hemlock_castle_town.scene.json` (5412 instances, 69 custom asset definitions).

| Asset / pack | Instances | Used in scenes |
| --- | ---: | --- |
| `zzzz_ue_sm_fern_1a_lush` | 610 | hemlock_castle_town x610 |
| `zzzz_mh_rock_01` | 498 | hemlock_castle_town x498 |
| `zzzz_ue_sm_fern_1a` | 429 | hemlock_castle_town x429 |
| `zzzz_mh_rock_02` | 309 | hemlock_castle_town x309 |
| `boulder_01 (built-in Poly Haven boulder preview, asset 5014)` | 266 | hemlock_castle_town x266 |
| `zzzz_floor_flagstone` | 262 | hemlock_castle_town x262 |
| `zzzz_ue_sm_grass_lush` | 253 | hemlock_castle_town x253 |
| `zzzz_ue_sm_fern_1a_gold` | 215 | hemlock_castle_town x215 |
| `zzzz_ue_sm_violetdead` | 189 | hemlock_castle_town x189 |
| `zzzz_ue_sm_grass` | 148 | hemlock_castle_town x148 |
| `zzzz_ue_sm_dandelion` | 124 | hemlock_castle_town x124 |
| `zzzz_ue_sm_nettle_lush` | 116 | hemlock_castle_town x116 |
| `zzzz_ue_sm_clovers` | 111 | hemlock_castle_town x111 |
| `zzzz_ue_sm_clovers_spring` | 110 | hemlock_castle_town x110 |
| `zzzz_ue_sm_eldenplant_02_lush` | 103 | hemlock_castle_town x103 |
| `zzzz_ue_sm_talldrygrass` | 103 | hemlock_castle_town x103 |
| `zzzz_ue_sm_plantcover_01_lush` | 102 | hemlock_castle_town x102 |
| `zzzz_ue_sm_vibirnum` | 98 | hemlock_castle_town x98 |
| `zzzz_ue_sm_eldenplant_02_gold` | 93 | hemlock_castle_town x93 |
| `zzzz_ue_sm_nettle` | 91 | hemlock_castle_town x91 |
| `zzzz_ue_sm_vibirnum_gold` | 91 | hemlock_castle_town x91 |
| `zzzz_ue_sm_talldrygrass_spring` | 86 | hemlock_castle_town x86 |
| `zzzz_ue_sm_grass_gold` | 84 | hemlock_castle_town x84 |
| `zzzz_ue_sm_hemlock_field_1b` | 79 | hemlock_castle_town x79 |
| `zzzz_ue_sm_hemlock_field_2a` | 77 | hemlock_castle_town x77 |
| `zzzz_ue_sm_poppy` | 77 | hemlock_castle_town x77 |
| `zzzz_ue_sm_hemlock_sapling_2a` | 74 | hemlock_castle_town x74 |
| `zzzz_ue_sm_hemlock_sapling_1a` | 72 | hemlock_castle_town x72 |
| `zzzz_ue_sm_eldenplant_02` | 69 | hemlock_castle_town x69 |
| `zzzz_ue_sm_hemlock_field_1a` | 68 | hemlock_castle_town x68 |
| `zzzz_ue_sm_hemlock_seedling_1b` | 48 | hemlock_castle_town x48 |
| `zzzz_floor_cobble` | 46 | hemlock_castle_town x46 |
| `zzzz_ue_sm_hemlock_seedling_1a` | 45 | hemlock_castle_town x45 |
| `zzzz_ue_sm_hemlock_forest_2a` | 40 | hemlock_castle_town x40 |
| `zzzz_ue_sm_hemlock_forest_1a` | 39 | hemlock_castle_town x39 |
| `zzzz_ue_sm_hemlock_forest_3a` | 33 | hemlock_castle_town x33 |
| `zzzz_ue_sm_waterlily` | 25 | hemlock_castle_town x25 |
| `zzzz_ue_sm_eldenplant_01` | 14 | hemlock_castle_town x14 |
| `editor_light_fire (built-in light asset 3105)` | 13 | castle_village x21; gothic_library x14; hemlock_castle_town x13 |
| `zzzz_floor_marble` | 12 | hemlock_castle_town x12 |
| `zzzz_mh_bush_01` | 10 | hemlock_castle_town x10 |
| `zzzz_root_cluster_01` | 9 | hemlock_castle_town x9 |
| `zzzz_tree_stump_02` | 9 | hemlock_castle_town x9 |
| `water_plane (built-in 24 m water plane, asset 3103)` | 8 | pier_shore x12; hemlock_castle_town x8 |
| `zzzz_mh_door_l` | 7 | hemlock_castle_town x7 |
| `zzzz_ue_sm_hemlock_sapling_1b` | 7 | hemlock_castle_town x7 |
| `zzzz_log_mossy` | 5 | hemlock_castle_town x5 |
| `zzzz_log_fallen` | 3 | hemlock_castle_town x3 |
| `zzzz_mh_fence_b` | 3 | hemlock_castle_town x3 |
| `zzzz_mh_house_01` | 3 | hemlock_castle_town x3 |
| `zzzz_mh_house_05` | 3 | hemlock_castle_town x3 |
| `zzzz_mh_02_door_l` | 2 | hemlock_castle_town x2 |
| `zzzz_mh_barrel_01` | 2 | hemlock_castle_town x2 |
| `zzzz_mh_trunk` | 2 | hemlock_castle_town x2 |
| `zzzz_castle_gate` | 1 | hemlock_castle_town x1 |
| `zzzz_castle_keep` | 1 | hemlock_castle_town x1 |
| `zzzz_mh_03_door_l` | 1 | hemlock_castle_town x1 |
| `zzzz_mh_bench_01` | 1 | hemlock_castle_town x1 |
| `zzzz_mh_bucket_01` | 1 | hemlock_castle_town x1 |
| `zzzz_mh_cart_01` | 1 | hemlock_castle_town x1 |
| `zzzz_mh_crate_01` | 1 | hemlock_castle_town x1 |
| `zzzz_mh_firewood` | 1 | hemlock_castle_town x1 |
| `zzzz_mh_house_03` | 1 | hemlock_castle_town x1 |
| `zzzz_mh_house_08` | 1 | hemlock_castle_town x1 |
| `zzzz_mh_lamppost_01` | 1 | hemlock_castle_town x1 |
| `zzzz_mh_shelter_01` | 1 | hemlock_castle_town x1 |
| `zzzz_mh_shelter_02` | 1 | hemlock_castle_town x1 |
| `zzzz_mh_signpost_02` | 1 | hemlock_castle_town x1 |
| `zzzz_mh_tree_01` | 1 | hemlock_castle_town x1 |
| `zzzz_mh_tree_02` | 1 | hemlock_castle_town x1 |
| `zzzz_ue_sm_plantcover_01` | 1 | hemlock_castle_town x1 |

### A.2 Every pack in assets_src/packs with all pack items

152 packs total, grouped by type. Items column lists every GLB in the pack with triangle count; other files (meta, textures) are counted in the size column. Used = placement counts in project scenes.

#### Hemlock trees (UE) (11 packs)

| Pack | Items (GLB files: tris) | Other files | Tris total | Size MB | Tag | Used in scenes |
| --- | --- | ---: | ---: | ---: | --- | --- |
| `zzzz_ue_sm_hemlock_field_1a` | `sm_hemlock_field_1a.glb` (20318 tris) | 1 | 20318 [2.94x13.82x3.16] | 17.27 | foliage | hemlock_castle_town x68 |
| `zzzz_ue_sm_hemlock_field_1b` | `sm_hemlock_field_1b.glb` (20713 tris) | 1 | 20713 [2.83x12.62x2.69] | 18.23 | foliage | hemlock_castle_town x79 |
| `zzzz_ue_sm_hemlock_field_2a` | `sm_hemlock_field_2a.glb` (17109 tris) | 1 | 17109 [4.00x15.34x3.97] | 16.77 | foliage | hemlock_castle_town x77 |
| `zzzz_ue_sm_hemlock_forest_1a` | `sm_hemlock_forest_1a.glb` (26104 tris) | 1 | 26104 [7.45x19.83x7.07] | 17.58 | foliage | hemlock_castle_town x39 |
| `zzzz_ue_sm_hemlock_forest_2a` | `sm_hemlock_forest_2a.glb` (35434 tris) | 1 | 35434 [6.99x24.04x7.17] | 19.56 | foliage | hemlock_castle_town x40 |
| `zzzz_ue_sm_hemlock_forest_3a` | `sm_hemlock_forest_3a.glb` (33912 tris) | 1 | 33912 [7.10x21.96x5.95] | 20.13 | foliage | hemlock_castle_town x33 |
| `zzzz_ue_sm_hemlock_sapling_1a` | `sm_hemlock_sapling_1a.glb` (13528 tris) | 1 | 13528 [1.22x3.05x1.40] | 15.64 | foliage | hemlock_castle_town x72 |
| `zzzz_ue_sm_hemlock_sapling_1b` | `sm_hemlock_sapling_1b.glb` (12996 tris) | 1 | 12996 [1.31x3.66x1.33] | 15.84 | foliage | hemlock_castle_town x7 |
| `zzzz_ue_sm_hemlock_sapling_2a` | `sm_hemlock_sapling_2a.glb` (15049 tris) | 1 | 15049 [3.74x7.69x3.84] | 16.07 | foliage | hemlock_castle_town x74 |
| `zzzz_ue_sm_hemlock_seedling_1a` | `sm_hemlock_seedling_1a.glb` (1020 tris) | 1 | 1020 [0.60x1.27x0.59] | 12.42 | foliage | hemlock_castle_town x45 |
| `zzzz_ue_sm_hemlock_seedling_1b` | `sm_hemlock_seedling_1b.glb` (1082 tris) | 1 | 1082 [0.59x0.97x0.49] | 12.43 | foliage | hemlock_castle_town x48 |

#### Understory / foliage (UE) (27 packs)

| Pack | Items (GLB files: tris) | Other files | Tris total | Size MB | Tag | Used in scenes |
| --- | --- | ---: | ---: | ---: | --- | --- |
| `zzzz_ue_sm_clovers` | `sm_clovers.glb` (176 tris) | 1 | 176 [1.25x0.02x1.06] | 4.13 | foliage | hemlock_castle_town x111 |
| `zzzz_ue_sm_clovers_spring` | `clovers_spring.glb` (176 tris) | 1 | 176 [1.25x0.02x1.06] | 1.19 | foliage | hemlock_castle_town x110 |
| `zzzz_ue_sm_dandelion` | `sm_dandelion.glb` (700 tris) | 1 | 700 [0.57x0.31x0.54] | 4.46 | foliage | hemlock_castle_town x124 |
| `zzzz_ue_sm_eldenplant_01` | `sm_eldenplant_01.glb` (19716 tris) | 1 | 19716 [3.34x1.67x3.36] | 5.93 | foliage | hemlock_castle_town x14 |
| `zzzz_ue_sm_eldenplant_02` | `sm_eldenplant_02.glb` (7387 tris) | 1 | 7387 [2.46x0.85x2.01] | 5.09 | foliage | hemlock_castle_town x69 |
| `zzzz_ue_sm_eldenplant_02_gold` | `eldenplant_02_gold.glb` (7387 tris) | 1 | 7387 [2.46x0.85x2.01] | 1.92 | foliage | hemlock_castle_town x93 |
| `zzzz_ue_sm_eldenplant_02_lush` | `eldenplant_02_lush.glb` (7387 tris) | 1 | 7387 [2.46x0.85x2.01] | 1.90 | foliage | hemlock_castle_town x103 |
| `zzzz_ue_sm_fern_1a` | `sm_fern_1a.glb` (1748 tris) | 1 | 1748 [2.08x1.23x2.14] | 7.20 | foliage | hemlock_castle_town x429 |
| `zzzz_ue_sm_fern_1a_cluster1` | `sm_fern_1a_cluster1.glb` (21465 tris) | 1 | 21465 [5.81x1.21x5.72] | 8.69 | foliage | - |
| `zzzz_ue_sm_fern_1a_cluster1_lush` | `fern_1a_cluster1_lush.glb` (21465 tris) | 1 | 21465 [5.81x1.21x5.72] | 3.67 | foliage | - |
| `zzzz_ue_sm_fern_1a_gold` | `fern_1a_gold.glb` (1748 tris) | 1 | 1748 [2.08x1.23x2.14] | 2.21 | foliage | hemlock_castle_town x215 |
| `zzzz_ue_sm_fern_1a_lush` | `fern_1a_lush.glb` (1748 tris) | 1 | 1748 [2.08x1.23x2.14] | 2.19 | foliage | hemlock_castle_town x610 |
| `zzzz_ue_sm_grass` | `sm_grass.glb` (2923 tris) | 1 | 2923 [2.61x0.54x2.54] | 4.82 | foliage | hemlock_castle_town x148 |
| `zzzz_ue_sm_grass_gold` | `grass_gold.glb` (2923 tris) | 1 | 2923 [2.61x0.54x2.54] | 1.77 | foliage | hemlock_castle_town x84 |
| `zzzz_ue_sm_grass_lush` | `grass_lush.glb` (2923 tris) | 1 | 2923 [2.61x0.54x2.54] | 1.74 | foliage | hemlock_castle_town x253 |
| `zzzz_ue_sm_nettle` | `sm_nettle.glb` (2010 tris) | 1 | 2010 [1.69x0.14x1.51] | 4.48 | foliage | hemlock_castle_town x91 |
| `zzzz_ue_sm_nettle_lush` | `nettle_lush.glb` (2010 tris) | 1 | 2010 [1.69x0.14x1.51] | 1.36 | foliage | hemlock_castle_town x116 |
| `zzzz_ue_sm_pinesneedles` | `sm_pinesneedles.glb` (509 tris) | 1 | 509 [0.85x0.01x0.85] | 1.15 | foliage | - |
| `zzzz_ue_sm_plantcover_01` | `sm_plantcover_01.glb` (10443 tris) | 1 | 10443 [1.78x0.28x1.86] | 3.75 | foliage | hemlock_castle_town x1 |
| `zzzz_ue_sm_plantcover_01_lush` | `plantcover_01_lush.glb` (10443 tris) | 1 | 10443 [1.78x0.28x1.86] | 1.47 | foliage | hemlock_castle_town x102 |
| `zzzz_ue_sm_poppy` | `sm_poppy.glb` (7392 tris) | 1 | 7392 [1.04x0.24x0.99] | 2.21 | foliage | hemlock_castle_town x77 |
| `zzzz_ue_sm_talldrygrass` | `sm_talldrygrass.glb` (3910 tris) | 1 | 3910 [2.48x0.71x2.40] | 4.34 | foliage | hemlock_castle_town x103 |
| `zzzz_ue_sm_talldrygrass_spring` | `talldrygrass_spring.glb` (3910 tris) | 1 | 3910 [2.48x0.71x2.40] | 1.27 | foliage | hemlock_castle_town x86 |
| `zzzz_ue_sm_vibirnum` | `sm_vibirnum.glb` (3833 tris) | 1 | 3833 [1.60x0.17x1.78] | 3.36 | foliage | hemlock_castle_town x98 |
| `zzzz_ue_sm_vibirnum_gold` | `vibirnum_gold.glb` (3833 tris) | 1 | 3833 [1.60x0.17x1.78] | 1.29 | foliage | hemlock_castle_town x91 |
| `zzzz_ue_sm_violetdead` | `sm_violetdead.glb` (38 tris) | 1 | 38 [0.16x0.88x0.17] | 1.84 | foliage | hemlock_castle_town x189 |
| `zzzz_ue_sm_waterlily` | `sm_waterlily.glb` (226 tris) | 1 | 226 [1.39x0.54x1.74] | 3.04 | foliage | hemlock_castle_town x25 |

#### Trees (16 packs)

| Pack | Items (GLB files: tris) | Other files | Tris total | Size MB | Tag | Used in scenes |
| --- | --- | ---: | ---: | ---: | --- | --- |
| `zz_fir_tree_01` | `zz_fir_tree_01.glb` (44998 tris) | 1 | 44998 | 112.77 | flora | gothic_library x39; pier_shore x24; castle_village x14 |
| `zz_island_tree_02` | `zz_island_tree_02.glb` (45000 tris) | 1 | 45000 | 150.74 | flora | gothic_library x24; castle_village x10; pier_shore x8 |
| `zz_jacaranda_tree` | `zz_jacaranda_tree.glb` (97542 tris) | 1 | 97542 | 145.03 | flora | - |
| `zz_street_rat` | `zz_street_rat.glb` (14286 tris) | 1 | 14286 | 30.38 | fauna | - |
| `zz_tree_small_02` | `zz_tree_small_02.glb` (44957 tris) | 1 | 44957 | 159.83 | flora | gothic_library x14; castle_village x9; pier_shore x8 |
| `zz_tree_stump_02` | (no GLB) `textures/tree_stump_02_arm_4k.jpg`, `textures/tree_stump_02_diff_4k.jpg`, `textures/tree_stump_02_nor_gl_4k.jpg`, `tree_stump_02.bin`, `tree_stump_02_4k.gltf`, `zz_tree_stump_02.meta.json` | 6 | 0 | 41.25 | flora | pier_shore x2 |
| `zzzz_fort_fire_pit` | `fort_fire_pit.glb` (3887 tris) | 1 | 3887 | 5.60 | prop | castle_village x1 |
| `zzzz_hemlock_fir_a` | `hemlock_fir_a.glb` (177444 tris) | 1 | 177444 [6.58x6.47x18.95] | 31.66 | foliage | - |
| `zzzz_hemlock_fir_b` | `hemlock_fir_b.glb` (128464 tris) | 1 | 128464 [5.63x6.08x14.08] | 26.46 | foliage | - |
| `zzzz_hemlock_fir_c` | `hemlock_fir_c.glb` (68879 tris) | 1 | 68879 [6.35x6.01x14.55] | 20.92 | foliage | - |
| `zzzz_mh_firewood` | `mh_firewood.glb` (996 tris) | 1 | 996 [0.88x0.52x0.38] | 0.53 | prop | hemlock_castle_town x1 |
| `zzzz_mh_tree_01` | `mh_tree_01.glb` (1854 tris) | 1 | 1854 [6.32x6.44x8.46] | 2.77 | prop | hemlock_castle_town x1 |
| `zzzz_mh_tree_02` | `mh_tree_02.glb` (2055 tris) | 1 | 2055 [6.38x5.57x7.39] | 2.79 | prop | hemlock_castle_town x1 |
| `zzzz_mh_tree_03` | `mh_tree_03.glb` (4987 tris) | 1 | 4987 [12.69x12.21x23.80] | 6.55 | prop | - |
| `zzzz_mh_tree_04` | `mh_tree_04.glb` (2797 tris) | 1 | 2797 [8.91x9.14x23.18] | 6.38 | prop | - |
| `zzzz_tree_stump_02` | `tree_stump_02.glb` (62345 tris) | 1 | 62345 [1.52x1.39x0.52] | 2.72 | prop | hemlock_castle_town x9 |

#### Rocks / cliffs (16 packs)

| Pack | Items (GLB files: tris) | Other files | Tris total | Size MB | Tag | Used in scenes |
| --- | --- | ---: | ---: | ---: | --- | --- |
| `zz_coast_rocks_03` | (no GLB) `coast_rocks_03.bin`, `coast_rocks_03_4k.gltf`, `textures/coast_rocks_03_arm_4k.jpg`, `textures/coast_rocks_03_diff_4k.jpg`, `textures/coast_rocks_03_nor_gl_4k.jpg`, `zz_coast_rocks_03.meta.json` | 6 | 0 | 56.51 | prop | pier_shore x2 |
| `zz_coast_rocks_05` | (no GLB) `coast_rocks_05.bin`, `coast_rocks_05_4k.gltf`, `textures/coast_rocks_05_arm_4k.jpg`, `textures/coast_rocks_05_diff_4k.jpg`, `textures/coast_rocks_05_nor_gl_4k.jpg`, `zz_coast_rocks_05.meta.json` | 6 | 0 | 59.34 | prop | pier_shore x3 |
| `zz_namaqualand_boulder_02` | `zz_namaqualand_boulder_02.glb` (12245 tris) | 1 | 12245 | 42.66 | rock | gothic_library x14; pier_shore x9 |
| `zz_namaqualand_cliff_01` | (no GLB) `namaqualand_cliff_01.bin`, `namaqualand_cliff_01_4k.gltf`, `textures/namaqualand_cliff_01_arm_4k.jpg`, `textures/namaqualand_cliff_01_diff_4k.jpg`, `textures/namaqualand_cliff_01_nor_gl_4k.jpg`, `zz_namaqualand_cliff_01.meta.json` | 6 | 0 | 35.47 | prop | pier_shore x4 |
| `zz_namaqualand_cliff_02` | (no GLB) `namaqualand_cliff_02.bin`, `namaqualand_cliff_02_4k.gltf`, `textures/namaqualand_cliff_02_arm_4k.jpg`, `textures/namaqualand_cliff_02_diff_4k.jpg`, `textures/namaqualand_cliff_02_nor_gl_4k.jpg`, `zz_namaqualand_cliff_02.meta.json` | 6 | 0 | 39.45 | prop | - |
| `zz_rock_moss_set_01` | `zz_rock_moss_set_01.glb` (12000 tris) | 1 | 12000 | 18.63 | rock | gothic_library x28; castle_village x18; pier_shore x4 |
| `zz_rock_moss_set_02` | `zz_rock_moss_set_02.glb` (9826 tris) | 1 | 9826 | 22.76 | rock | gothic_library x24; castle_village x16; pier_shore x3 |
| `zz_sand_rocks_small_01` | (no GLB) `sand_rocks_small_01.bin`, `sand_rocks_small_01_4k.gltf`, `textures/sand_rocks_small_01_arm_4k.jpg`, `textures/sand_rocks_small_01_diff_4k.jpg`, `textures/sand_rocks_small_01_nor_gl_4k.jpg`, `zz_sand_rocks_small_01.meta.json` | 6 | 0 | 53.24 | prop | gothic_library x18; pier_shore x3 |
| `zzzz_ue_sm_rock_01` | `sm_rock_01.glb` (9826 tris) | 1 | 9826 [0.10x0.04x0.07] | 50.78 | prop | - |
| `zzzz_ue_sm_rock_02` | `sm_rock_02.glb` (8000 tris) | 1 | 8000 [0.06x0.03x0.05] | 50.52 | prop | - |
| `zzzz_ue_sm_rock_03` | `sm_rock_03.glb` (7894 tris) | 1 | 7894 [0.08x0.03x0.05] | 50.51 | prop | - |
| `zzzz_ue_sm_rock_04` | `sm_rock_04.glb` (8000 tris) | 1 | 8000 [0.11x0.04x0.08] | 50.52 | prop | - |
| `zzzz_ue_sm_rock_05` | `sm_rock_05.glb` (8000 tris) | 1 | 8000 [0.10x0.05x0.07] | 50.52 | prop | - |
| `zzzz_ue_sm_rock_06` | `sm_rock_06.glb` (7999 tris) | 1 | 7999 [0.08x0.04x0.07] | 50.52 | prop | - |
| `zzzz_ue_sm_rock_07` | `sm_rock_07.glb` (7928 tris) | 1 | 7928 [0.10x0.06x0.06] | 50.51 | prop | - |
| `zzzz_ue_sm_rockbulk1_lod0` | `sm_rockbulk1_lod0.glb` (88432 tris) | 1 | 88432 [9.46x2.68x6.22] | 20.28 | prop | - |

#### Logs (6 packs)

| Pack | Items (GLB files: tris) | Other files | Tris total | Size MB | Tag | Used in scenes |
| --- | --- | ---: | ---: | ---: | --- | --- |
| `zzzz_log_fallen` | `log_fallen.glb` (1470 tris) | 1 | 1470 [7.20x1.74x1.84] | 0.26 | prop | hemlock_castle_town x3 |
| `zzzz_log_mossy` | `log_mossy.glb` (1470 tris) | 1 | 1470 [7.18x1.74x1.84] | 0.26 | prop | hemlock_castle_town x5 |
| `zzzz_ue_sm_log_lod0` | `sm_log_lod0.glb` (209280 tris) | 1 | 209280 [8.00x1.81x1.44] | 26.93 | prop | - |
| `zzzz_ue_sm_log_lod1` | `sm_log_lod1.glb` (20340 tris) | 1 | 20340 [8.00x1.80x1.42] | 8.50 | prop | - |
| `zzzz_ue_sm_log_mossy_lod0` | `sm_log_mossy_lod0.glb` (209280 tris) | 1 | 209280 [8.00x1.81x1.44] | 27.10 | prop | - |
| `zzzz_ue_sm_log_mossy_lod1` | `sm_log_mossy_lod1.glb` (20340 tris) | 1 | 20340 [8.00x1.80x1.42] | 8.63 | prop | - |

#### Roots / stumps (4 packs)

| Pack | Items (GLB files: tris) | Other files | Tris total | Size MB | Tag | Used in scenes |
| --- | --- | ---: | ---: | ---: | --- | --- |
| `zz_root_cluster_01` | (no GLB) `root_cluster_01.bin`, `root_cluster_01_4k.gltf`, `textures/root_cluster_01_arm_4k.jpg`, `textures/root_cluster_01_diff_4k.jpg`, `textures/root_cluster_01_nor_gl_4k.jpg`, `zz_root_cluster_01.meta.json` | 6 | 0 | 49.15 | flora | pier_shore x2 |
| `zz_single_root` | (no GLB) `single_root.bin`, `single_root_4k.gltf`, `textures/single_root_arm_4k.jpg`, `textures/single_root_diff_4k.jpg`, `textures/single_root_nor_gl_4k.jpg`, `zz_single_root.meta.json` | 6 | 0 | 27.08 | flora | - |
| `zzzz_root_cluster_01` | `root_cluster_01.glb` (225261 tris) | 1 | 225261 [4.12x2.68x1.51] | 7.55 | prop | hemlock_castle_town x9 |
| `zzzz_single_root` | `single_root.glb` (61027 tris) | 1 | 61027 [0.56x1.84x0.18] | 2.72 | prop | - |

#### Floors / roads / stairs (6 packs)

| Pack | Items (GLB files: tris) | Other files | Tris total | Size MB | Tag | Used in scenes |
| --- | --- | ---: | ---: | ---: | --- | --- |
| `zzzz_floor_cobble` | `floor_cobble.glb` (12 tris) | 1 | 12 [4.00x0.10x4.00] | 23.70 | floor | hemlock_castle_town x46 |
| `zzzz_floor_flagstone` | `floor_flagstone.glb` (12 tris) | 1 | 12 [4.00x0.10x4.00] | 25.43 | floor | hemlock_castle_town x262 |
| `zzzz_floor_marble` | `floor_marble.glb` (12 tris) | 1 | 12 [4.00x0.10x4.00] | 0.24 | floor | hemlock_castle_town x12 |
| `zzzz_floor_pebble` | `floor_pebble.glb` (12 tris) | 1 | 12 [4.00x0.10x4.00] | 12.11 | floor | - |
| `zzzzzz_stairs_classic` | `stairs_classic.glb` (20490 tris) | 1 | 20490 | 1.12 | structure | - |
| `zzzzzz_stairs_stone` | `stairs_stone.glb` (14539 tris) | 1 | 14539 | 5.96 | structure | - |

#### Houses / buildings / props (36 packs)

| Pack | Items (GLB files: tris) | Other files | Tris total | Size MB | Tag | Used in scenes |
| --- | --- | ---: | ---: | ---: | --- | --- |
| `zzzz_great_hall_door_l` | `great_hall_door_l.glb` (1354 tris) | 1 | 1354 | 7.67 | door | great_hall x1 |
| `zzzz_great_hall_door_r` | `great_hall_door_r.glb` (1305 tris) | 1 | 1305 | 7.67 | door | great_hall x1 |
| `zzzz_mh_02_door_l` | `mh_02_door_l.glb` (1556 tris) | 1 | 1556 [1.59x0.26x2.25] | 11.06 | door | hemlock_castle_town x2 |
| `zzzz_mh_03_door_l` | `mh_03_door_l.glb` (1252 tris) | 1 | 1252 [1.60x0.21x2.26] | 11.05 | door | hemlock_castle_town x1 |
| `zzzz_mh_barrel_01` | `mh_barrel_01.glb` (3888 tris) | 1 | 3888 [0.95x0.95x1.15] | 1.33 | prop | hemlock_castle_town x2 |
| `zzzz_mh_bench_01` | `mh_bench_01.glb` (496 tris) | 1 | 496 [2.23x0.47x0.52] | 1.23 | prop | hemlock_castle_town x1 |
| `zzzz_mh_bucket_01` | `mh_bucket_01.glb` (1388 tris) | 1 | 1388 [0.51x0.48x0.54] | 1.26 | prop | hemlock_castle_town x1 |
| `zzzz_mh_bush_01` | `mh_bush_01.glb` (66 tris) | 1 | 66 [2.58x2.65x1.69] | 0.58 | prop | hemlock_castle_town x10 |
| `zzzz_mh_cart_01` | `mh_cart_01.glb` (2272 tris) | 1 | 2272 [1.82x2.91x1.23] | 1.30 | prop | hemlock_castle_town x1 |
| `zzzz_mh_cart_02` | `mh_cart_02.glb` (2276 tris) | 1 | 2276 [1.82x5.78x1.23] | 1.30 | prop | - |
| `zzzz_mh_crate_01` | `mh_crate_01.glb` (1600 tris) | 1 | 1600 [1.10x0.70x0.49] | 1.28 | prop | hemlock_castle_town x1 |
| `zzzz_mh_door_l` | `mh_door_l.glb` (1384 tris) | 1 | 1384 [1.60x0.21x2.26] | 11.05 | door | hemlock_castle_town x7 |
| `zzzz_mh_fence_a` | `mh_fence_a.glb` (724 tris) | 1 | 724 [1.99x0.08x1.32] | 0.36 | prop | - |
| `zzzz_mh_fence_b` | `mh_fence_b.glb` (2712 tris) | 1 | 2712 [3.75x0.30x1.17] | 0.40 | prop | hemlock_castle_town x3 |
| `zzzz_mh_fence_entrance` | `mh_fence_entrance.glb` (800 tris) | 1 | 800 [4.34x2.33x4.73] | 2.38 | prop | - |
| `zzzz_mh_grass_01` | `mh_grass_01.glb` (24 tris) | 1 | 24 [1.65x1.37x0.89] | 0.56 | prop | - |
| `zzzz_mh_grass_02` | `mh_grass_02.glb` (30 tris) | 1 | 30 [1.27x0.93x1.48] | 0.56 | prop | - |
| `zzzz_mh_grass_03` | `mh_grass_03.glb` (29 tris) | 1 | 29 [1.97x1.14x1.62] | 0.56 | prop | - |
| `zzzz_mh_house_01` | `mh_house_01.glb` (18650 tris) | 1 | 18650 [10.87x16.35x10.14] | 12.76 | structure | hemlock_castle_town x3 |
| `zzzz_mh_house_03` | `mh_house_03.glb` (39683 tris) | 1 | 39683 [12.92x19.05x15.11] | 13.58 | structure | hemlock_castle_town x1 |
| `zzzz_mh_house_05` | `mh_house_05.glb` (22472 tris) | 1 | 22472 [10.87x18.03x11.35] | 12.53 | structure | hemlock_castle_town x3 |
| `zzzz_mh_house_08` | `mh_house_08.glb` (50972 tris) | 1 | 50972 [11.14x20.48x15.48] | 16.42 | structure | hemlock_castle_town x1 |
| `zzzz_mh_lamppost_01` | `mh_lamppost_01.glb` (1966 tris) | 1 | 1966 [0.27x1.34x4.08] | 0.40 | prop | hemlock_castle_town x1 |
| `zzzz_mh_pebbles` | `mh_pebbles.glb` (158 tris) | 1 | 158 [1.74x0.77x0.18] | 0.61 | prop | - |
| `zzzz_mh_rock_01` | `mh_rock_01.glb` (356 tris) | 1 | 356 [0.85x0.89x0.86] | 0.62 | prop | hemlock_castle_town x498 |
| `zzzz_mh_rock_02` | `mh_rock_02.glb` (236 tris) | 1 | 236 [1.44x1.11x0.77] | 0.61 | prop | hemlock_castle_town x309 |
| `zzzz_mh_shelter_01` | `mh_shelter_01.glb` (1168 tris) | 1 | 1168 [4.34x3.32x3.72] | 2.40 | prop | hemlock_castle_town x1 |
| `zzzz_mh_shelter_02` | `mh_shelter_02.glb` (2350 tris) | 1 | 2350 [8.32x5.68x5.40] | 2.45 | prop | hemlock_castle_town x1 |
| `zzzz_mh_signpost_02` | `mh_signpost_02.glb` (342 tris) | 1 | 342 [1.32x0.25x3.09] | 1.23 | prop | hemlock_castle_town x1 |
| `zzzz_mh_stonefence_01` | `mh_stonefence_01.glb` (496 tris) | 1 | 496 [2.01x0.44x1.10] | 1.26 | prop | - |
| `zzzz_mh_table_01` | `mh_table_01.glb` (808 tris) | 1 | 808 [2.73x1.30x0.86] | 1.24 | prop | - |
| `zzzz_mh_trunk` | `mh_trunk.glb` (340 tris) | 1 | 340 [1.71x0.80x0.78] | 1.24 | prop | hemlock_castle_town x2 |
| `zzzz_mh_well_01` | `mh_well_01.glb` (1372 tris) | 1 | 1372 [2.04x2.04x0.94] | 1.56 | prop | - |
| `zzzz_mh_well_02` | `mh_well_02.glb` (3760 tris) | 1 | 3760 [2.10x2.73x3.65] | 1.63 | prop | - |
| `zzzzz_cathedral_door_l` | (no GLB)  | 0 | 0 | 0.00 | - | - |
| `zzzzz_cathedral_door_r` | (no GLB)  | 0 | 0 | 0.00 | - | - |

#### Castle / fort (7 packs)

| Pack | Items (GLB files: tris) | Other files | Tris total | Size MB | Tag | Used in scenes |
| --- | --- | ---: | ---: | ---: | --- | --- |
| `zzzz_castle_gate` | `castle_gate.glb` (4220 tris) | 1 | 4220 [2.20x0.28x2.33] | 5.33 | door | hemlock_castle_town x1 |
| `zzzz_castle_keep` | `castle_keep.glb` (85708 tris) | 1 | 85708 [90.19x94.89x39.93] | 34.32 | structure | hemlock_castle_town x1 |
| `zzzz_fort_gate` | `fort_gate.glb` (1368 tris) | 1 | 1368 | 3.55 | structure | castle_village x1 |
| `zzzz_fort_tower_round` | `fort_tower_round.glb` (4772 tris) | 1 | 4772 | 3.70 | structure | castle_village x2 |
| `zzzz_fort_wall_01` | `fort_wall_01.glb` (1076 tris) | 1 | 1076 | 3.54 | structure | castle_village x2 |
| `zzzz_fort_wall_03` | `fort_wall_03.glb` (406 tris) | 1 | 406 | 3.51 | structure | castle_village x2 |
| `zzzz_fort_wall_04` | `fort_wall_04.glb` (622 tris) | 1 | 622 | 3.52 | structure | castle_village x3 |

#### Other / props (23 packs)

| Pack | Items (GLB files: tris) | Other files | Tris total | Size MB | Tag | Used in scenes |
| --- | --- | ---: | ---: | ---: | --- | --- |
| `zz_bananas` | (no GLB) `bananas.bin`, `bananas_4k.gltf`, `textures/bananas_arm_4k.jpg`, `textures/bananas_diff_4k.jpg`, `textures/bananas_nor_gl_4k.jpg`, `zz_bananas.meta.json` | 6 | 0 | 15.21 | prop | banquet_table x1 |
| `zz_bark_debris_01` | (no GLB) `bark_debris_01.bin`, `bark_debris_01_4k.gltf`, `textures/bark_debris_01_arm_4k.jpg`, `textures/bark_debris_01_diff_4k.jpg`, `textures/bark_debris_01_nor_gl_4k.jpg`, `zz_bark_debris_01.meta.json` | 6 | 0 | 44.69 | flora | - |
| `zz_brass_candleholders` | (no GLB) `brass_candleholders.bin`, `brass_candleholders_4k.gltf`, `textures/brass_candleholders_01_arm_4k.jpg`, `textures/brass_candleholders_01_diff_4k.jpg`, `textures/brass_candleholders_01_nor_gl_4k.jpg`, `textures/brass_candleholders_02_arm_4k.jpg`, `textures/brass_candleholders_02_diff_4k.jpg`, `textures/brass_candleholders_02_nor_gl_4k.jpg`, `textures/brass_candleholders_03_arm_4k.jpg`, `textures/brass_candleholders_03_diff_4k.jpg`, `textures/brass_candleholders_03_nor_gl_4k.jpg`, `textures/brass_candleholders_candles_arm_4k.jpg`, `textures/brass_candleholders_candles_diff_4k.jpg`, `textures/brass_candleholders_candles_nor_gl_4k.jpg`, `textures/brass_candleholders_flame_diff_4k.jpg`, `zz_brass_candleholders.meta.json` | 16 | 0 | 109.77 | prop | castle_village x16; gothic_library x12; palace x4; banquet_table x2; keep_courtyard x2; singleplayer_keep_courtyard x2; village_ruins x1 |
| `zz_brass_goblets` | (no GLB) `brass_goblets.bin`, `brass_goblets_4k.gltf`, `textures/brass_goblet_01_arm_4k.jpg`, `textures/brass_goblet_01_diff_4k.jpg`, `textures/brass_goblet_01_nor_gl_4k.jpg`, `textures/brass_goblet_02_arm_4k.jpg`, `textures/brass_goblet_02_diff_4k.jpg`, `textures/brass_goblet_02_nor_gl_4k.jpg`, `textures/brass_goblet_03_arm_4k.jpg`, `textures/brass_goblet_03_diff_4k.jpg`, `textures/brass_goblet_03_nor_gl_4k.jpg`, `zz_brass_goblets.meta.json` | 12 | 0 | 64.10 | prop | castle_village x12; palace x8; keep_courtyard x4; singleplayer_keep_courtyard x4; banquet_table x3; village_ruins x1 |
| `zz_celandine_01` | `zz_celandine_01.glb` (2041 tris) | 1 | 2041 | 19.44 | flora | castle_village x34; gothic_library x27; pier_shore x11 |
| `zz_dandelion_01` | `zz_dandelion_01.glb` (3798 tris) | 1 | 3798 | 22.24 | flora | gothic_library x19; pier_shore x10 |
| `zz_dry_branches_medium_01` | `zz_dry_branches_medium_01.glb` (16803 tris) | 1 | 16803 | 39.98 | flora | pier_shore x3 |
| `zz_grass_bermuda_01` | `zz_grass_bermuda_01.glb` (4885 tris) | 1 | 4885 | 18.83 | flora | castle_village x207; gothic_library x187; pier_shore x35 |
| `zz_grass_medium_01` | `zz_grass_medium_01.glb` (16650 tris) | 1 | 16650 | 31.69 | flora | castle_village x131; gothic_library x118; pier_shore x35 |
| `zz_ornate_war_hammer` | (no GLB) `ornate_war_hammer.bin`, `ornate_war_hammer_8k.gltf`, `textures/ornate_war_hammer_arm_8k.jpg`, `textures/ornate_war_hammer_diff_8k.jpg`, `textures/ornate_war_hammer_nor_gl_8k.jpg`, `zz_ornate_war_hammer.meta.json` | 6 | 0 | 4.76 | prop | - |
| `zz_picke_dirty_01` | (no GLB) `picke_dirty_01.bin`, `picke_dirty_01_8k.gltf`, `textures/picke_dirty_01_arm_8k.jpg`, `textures/picke_dirty_01_diff_8k.jpg`, `textures/picke_dirty_01_nor_gl_8k.jpg`, `zz_picke_dirty_01.meta.json` | 6 | 0 | 5.30 | prop | - |
| `zz_rusted_spade_01` | (no GLB) `rusted_spade_01.bin`, `rusted_spade_01_4k.gltf`, `textures/rusted_spade_01_arm_4k.jpg`, `textures/rusted_spade_01_diff_4k.jpg`, `textures/rusted_spade_01_nor_gl_4k.jpg`, `zz_rusted_spade_01.meta.json` | 6 | 0 | 1.79 | prop | - |
| `zz_wooden_axe_03` | (no GLB) `textures/wooden_axe_03_arm_4k.jpg`, `textures/wooden_axe_03_diff_4k.jpg`, `textures/wooden_axe_03_nor_gl_4k.jpg`, `wooden_axe_03.bin`, `wooden_axe_03_4k.gltf`, `zz_wooden_axe_03.meta.json` | 6 | 0 | 1.65 | prop | - |
| `zz_wooden_bowl_01` | (no GLB) `textures/wooden_bowl_01_arm_4k.jpg`, `textures/wooden_bowl_01_diff_4k.jpg`, `textures/wooden_bowl_01_nor_gl_4k.jpg`, `wooden_bowl_01.bin`, `wooden_bowl_01_4k.gltf`, `zz_wooden_bowl_01.meta.json` | 6 | 0 | 24.72 | prop | banquet_table x1 |
| `zzz_banquet_ukqocheaw` | `banquet_ukqocheaw.glb` (7036 tris) | 1 | 7036 | 9.89 | terrain | banquet_table x1 |
| `zzz_banquet_wd5ffbnaa` | `banquet_wd5ffbnaa.glb` (5006 tris) | 1 | 5006 | 10.88 | terrain | banquet_table x2 |
| `zzz_banquet_wjojcfp` | `banquet_wjojcfp.glb` (5050 tris) | 1 | 5050 | 11.82 | terrain | banquet_table x2 |
| `zzzz_classic_great_hall` | `classic_great_hall.glb` (397341 tris) | 1 | 397341 | 55.17 | structure | great_hall x1 |
| `zzzz_dungeon` | `dungeon_room.glb` (135690 tris) | 1 | 135690 | 65.56 | structure | dungeon x1 |
| `zzzz_gothic_library` | `gothic_library.glb` (350011 tris) | 1 | 350011 | 35.81 | structure | gothic_library x1 |
| `zzzz_modular_wooden_pier` | (no GLB) `modular_wooden_pier.bin`, `modular_wooden_pier_8k.gltf`, `textures/modular_wooden_pier_planks_arm_8k.jpg`, `textures/modular_wooden_pier_planks_diff_8k.jpg`, `textures/modular_wooden_pier_planks_nor_gl_8k.jpg`, `textures/modular_wooden_pier_poles_arm_8k.jpg`, `textures/modular_wooden_pier_poles_diff_8k.jpg`, `textures/modular_wooden_pier_poles_nor_gl_8k.jpg`, `zzzz_modular_wooden_pier.meta.json` | 9 | 0 | 3.60 | prop | pier_shore x1 |
| `zzzz_palace` | `palace.glb` (85452 tris) | 1 | 85452 | 7.89 | structure | - |
| `zzzz_ue_sm_road` | `sm_road.glb` (1317 tris) | 1 | 1317 [4.21x0.40x3.24] | 4.30 | prop | - |

### A.3 Built-in assets used in the Hemlock Castle Town scene

- asset 3103: water_plane (built-in 24 m water plane, asset 3103) (placed x8 here)
- asset 3104: editor_light_spot (built-in light asset 3104) (placed x0 here)
- asset 3105: editor_light_fire (built-in light asset 3105) (placed x13 here)
- asset 5014: boulder_01 (built-in Poly Haven boulder preview, asset 5014) (placed x266 here)
- Asset 3103 = 24 m procedural water plane mesh (`water_plane`), 8 tiles in the stream.
- Asset 3105 = `editor_light_fire` fire point light used for hearth/torch lights.
- Asset 5014 = `boulder_01` Poly Haven boulder preview used for bank/outcrop rocks.

### A.4 Rigged models, players, creatures, mounts and hands

| Name | Type / tag | Files | Verts | Tris | Joints | Clips | Procedural | Notes |
| --- | --- | --- | ---: | ---: | ---: | ---: | --- | --- |
| `archer_forester` | Player character (MakeHuman) | `archer_forester.glb`, `archer_forester.meta.json` | 102703 | 187176 | 53 | 0 | yes | tag=character |
| `chicken` | Fauna / mount | `chicken.glb`, `chicken.meta.json` | 1779 | 2724 | 40 | 13 | no | tag=fauna |
| `deer_female` | Fauna / mount | `deer_female.glb`, `deer_female.meta.json` | 3218 | 4784 | 31 | 11 | no | tag=fauna |
| `deer_male` | Fauna / mount | `deer_male.glb`, `deer_male.meta.json` | 3215 | 4924 | 31 | 10 | no | tag=fauna |
| `dwarf` | Dwarf model / character part | `dwarf.glb`, `dwarf.meta.json` | 19976 | 34430 | 71 | 0 | yes | tag=character; animLibrary=false |
| `dwarf_bag` | Dwarf model / character part | `dwarf_bag.glb`, `dwarf_bag.meta.json` | 800 | 1310 | 71 | 0 | yes | tag=character_part; animLibrary=false |
| `dwarf_belt` | Dwarf model / character part | `dwarf_belt.glb`, `dwarf_belt.meta.json` | 3734 | 5654 | 71 | 0 | yes | tag=character_part; animLibrary=false |
| `dwarf_boots` | Dwarf model / character part | `dwarf_boots.glb`, `dwarf_boots.meta.json` | 2544 | 3896 | 71 | 0 | yes | tag=character_part; animLibrary=false |
| `dwarf_bracelet_1` | Dwarf model / character part | `dwarf_bracelet_1.glb`, `dwarf_bracelet_1.meta.json` | 4014 | 6720 | 71 | 0 | yes | tag=character_part; animLibrary=false |
| `dwarf_bracelet_2` | Dwarf model / character part | `dwarf_bracelet_2.glb`, `dwarf_bracelet_2.meta.json` | 1338 | 2240 | 71 | 0 | yes | tag=character_part; animLibrary=false |
| `dwarf_fabric` | Dwarf model / character part | `dwarf_fabric.glb`, `dwarf_fabric.meta.json` | 741 | 1315 | 71 | 0 | yes | tag=character_part; animLibrary=false |
| `dwarf_hair` | Dwarf model / character part | `dwarf_hair.glb`, `dwarf_hair.meta.json` | 18714 | 23162 | 71 | 0 | yes | tag=character_part; animLibrary=false |
| `dwarf_pants` | Dwarf model / character part | `dwarf_pants.glb`, `dwarf_pants.meta.json` | 1064 | 1882 | 71 | 0 | yes | tag=character_part; animLibrary=false |
| `dwarf_warpaint` | Dwarf model / character part | `dwarf_warpaint.glb`, `dwarf_warpaint.meta.json` | 2180 | 3682 | 71 | 0 | yes | tag=character_part; animLibrary=false |
| `horse` | Fauna / mount | `horse.glb`, `horse.meta.json` | 11559 | 14986 | 19 | 0 | no | tag=fauna |
| `horse_realistic` | Fauna / mount | `horse_realistic.glb`, `horse_realistic.meta.json` | 14417 | 21406 | 454 | 4 | no | tag=fauna |
| `iron_stalker` | Creature | `iron_stalker.glb`, `iron_stalker.meta.json` | 222894 | 321579 | 298 | 9 | no | tag=character |
| `knight_hands` | First-person hands source | `Medieval_Hands(1).fbx`, `Medieval_Hands.blend`, `Medieval_Hands.fbx`, `cgtrader_optimized_Medieval_Hands.fbx`, `medieval-vr-hands.zip` | 0 | 0 | 0 | 0 | no | - |
| `knight_templar` | Player character (MakeHuman) | `knight_templar.glb`, `knight_templar.meta.json` | 163556 | 311808 | 53 | 0 | yes | tag=character |
| `monk` | Player character (MakeHuman) | `monk.glb`, `monk.meta.json` | 128868 | 241688 | 53 | 0 | yes | tag=character |
| `noblewoman` | Player character (MakeHuman) | `noblewoman.glb`, `noblewoman.meta.json` | 252289 | 481488 | 53 | 0 | yes | tag=character |
| `peasant_woman` | Player character (MakeHuman) | `peasant_woman.glb`, `peasant_woman.meta.json` | 119678 | 210648 | 53 | 0 | yes | tag=character |
| `rooster` | Fauna / mount | `rooster.glb`, `rooster.meta.json` | 2146 | 3452 | 46 | 12 | no | tag=fauna |
| `townsman_blacksmith` | Player character (MakeHuman) | `townsman_blacksmith.glb`, `townsman_blacksmith.meta.json` | 110113 | 202224 | 53 | 0 | yes | tag=character |
| `viking_warrior` | Player character (MakeHuman) | `viking_warrior.glb`, `viking_warrior.meta.json` | 141999 | 243720 | 53 | 0 | yes | tag=character |
| `wizard` | Player character (MakeHuman) | `wizard.glb`, `wizard.meta.json` | 83127 | 149184 | 53 | 0 | yes | tag=character |

First-person hand sets (`projects/the_medieval_experience/game.json` `firstPersonHands`):

- progression: `bare_hands` -> `knight_gloves_1`
- default armored set: `knight_gloves_1`
- set `bare_hands`: Bare hands; meshes: `assets/hands/male_arm_r.obj`, `assets/hands/male_arm_l.obj`
- set `knight_gloves_1`: Knight gloves 1; meshes: `assets/hands/knight_glove.obj`, `assets/hands/knight_glove.obj`, `assets/hands/knight_sleeve_r.obj`, `assets/hands/knight_sleeve_l.obj`

Hand OBJ files in `projects/the_medieval_experience/assets/hands`:

- `knight_glove.obj` (259 KB)
- `knight_sleeve_l.obj` (412 KB)
- `knight_sleeve_r.obj` (411 KB)
- `male_arm_l.obj` (1093 KB)
- `male_arm_r.obj` (1096 KB)

### A.5 Character creation roster and every option (armor, hair, weapons, paint)

9 characters in `projects/the_medieval_experience/character_creation.json`.

#### Dwarf (`dwarf`)

Stocky smith, high-poly body (51k tris, 71-bone procedural rig) built from the separated pack pieces: hair and beard, trousers, fur boots, wolf-skull belt, arm rings, wrist bracers, hip pouch and tabard cloth.

| Category | Item | Label | Slot | Kind | Asset | Default | Notes |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Body | `-` | Dwarf body (high-poly) | - | model | dwarf | yes | - |
| Hair & beard | `dwarf_hair` | Beard + long hair | head | part | dwarf_hair | yes | - |
| Hair & beard | `none_head` | Bald, clean-shaven | head | none | - |  | - |
| Armor pieces | `dwarf_belt` | Wolf-skull belt and kilt | waist | part | dwarf_belt |  | - |
| Armor pieces | `dwarf_boots` | Fur-trimmed boots | feet | part | dwarf_boots |  | - |
| Armor pieces | `dwarf_bracelet_1` | Upper-arm rings | shoulders | part | dwarf_bracelet_1 |  | - |
| Armor pieces | `dwarf_bracelet_2` | Wrist bracers | hands | part | dwarf_bracelet_2 |  | - |
| Armor pieces | `dwarf_bag` | Hip pouch | back | part | dwarf_bag |  | - |
| Armor pieces | `dwarf_fabric` | Tabard cloth | chest | part | dwarf_fabric |  | - |
| Armor pieces | `dwarf_pants` | Dwarf trousers | legs | part | dwarf_pants | yes | - |
| Weapons | `unarmed` | Unarmed | - | none | - | yes | - |
| Weapons | `longsword_round_shield` | Longsword + round shield | - | weapon | longsword |  | - |
| War paint & tattoos | `dwarf_tattoos` | Body tattoos (arms & back) | - | paint | dwarf_tattoos | yes | - |
| War paint & tattoos | `dwarf_warpaint` | Red war paint (eyes band) | - | paint | dwarf_warpaint |  | - |
| War paint & tattoos | `none_tattoo` | None | - | none | - |  | - |

#### Templar Knight (`knight_templar`)

Nasal helm, mail-look tunic, boots. One skinned outfit mesh with the shared 53-joint rig and 92-clip library.

| Category | Item | Label | Slot | Kind | Asset | Default | Notes |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Body & outfit | `-` | Templar knight | - | model | knight_templar | yes | - |
| Weapons | `unarmed` | Unarmed | - | none | - | yes | - |
| Weapons | `longsword_round_shield` | Longsword + round shield | - | weapon | longsword |  | - |
| War paint & tattoos | `none` | None | - | none | - | yes | - |

#### Viking Warrior (`viking_warrior`)

Horned helm, mail tunic, beard, war hammer.

| Category | Item | Label | Slot | Kind | Asset | Default | Notes |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Body & outfit | `-` | Viking warrior | - | model | viking_warrior | yes | - |
| Weapons | `unarmed` | Unarmed | - | none | - | yes | - |
| Weapons | `longsword_round_shield` | Longsword + round shield | - | weapon | longsword |  | - |
| War paint & tattoos | `none` | None | - | none | - | yes | - |

#### Archer Forester (`archer_forester`)

Leather helm, tunic and sash, bow and dagger.

| Category | Item | Label | Slot | Kind | Asset | Default | Notes |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Body & outfit | `-` | Archer forester | - | model | archer_forester | yes | - |
| Weapons | `unarmed` | Unarmed | - | none | - | yes | - |
| Weapons | `longsword_round_shield` | Longsword + round shield | - | weapon | longsword |  | - |
| War paint & tattoos | `none` | None | - | none | - | yes | - |

#### Wizard (`wizard`)

Elder wizard: blue robe, pointed hat, beard, orb sceptre.

| Category | Item | Label | Slot | Kind | Asset | Default | Notes |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Body & outfit | `-` | Wizard | - | model | wizard | yes | - |
| Weapons | `unarmed` | Unarmed | - | none | - | yes | - |
| Weapons | `longsword_round_shield` | Longsword + round shield | - | weapon | longsword |  | - |
| War paint & tattoos | `none` | None | - | none | - | yes | - |

#### Monk (`monk`)

Hooded monk: brown robe with rope belt, leather shoes.

| Category | Item | Label | Slot | Kind | Asset | Default | Notes |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Body & outfit | `-` | Monk | - | model | monk | yes | - |
| Weapons | `unarmed` | Unarmed | - | none | - | yes | - |
| Weapons | `longsword_round_shield` | Longsword + round shield | - | weapon | longsword |  | - |
| War paint & tattoos | `none` | None | - | none | - | yes | - |

#### Noblewoman (`noblewoman`)

Red gown, braided bun.

| Category | Item | Label | Slot | Kind | Asset | Default | Notes |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Body & outfit | `-` | Noblewoman | - | model | noblewoman | yes | - |
| Weapons | `unarmed` | Unarmed | - | none | - | yes | - |
| Weapons | `longsword_round_shield` | Longsword + round shield | - | weapon | longsword |  | - |
| War paint & tattoos | `none` | None | - | none | - | yes | - |

#### Peasant Woman (`peasant_woman`)

Patterned blouse, long skirt, braided hair.

| Category | Item | Label | Slot | Kind | Asset | Default | Notes |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Body & outfit | `-` | Peasant woman | - | model | peasant_woman | yes | - |
| Weapons | `unarmed` | Unarmed | - | none | - | yes | - |
| Weapons | `longsword_round_shield` | Longsword + round shield | - | weapon | longsword |  | - |
| War paint & tattoos | `none` | None | - | none | - | yes | - |

#### Townsman Blacksmith (`townsman_blacksmith`)

Flat cap, tunic and sash, hammer.

| Category | Item | Label | Slot | Kind | Asset | Default | Notes |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Body & outfit | `-` | Townsman blacksmith | - | model | townsman_blacksmith | yes | - |
| Weapons | `unarmed` | Unarmed | - | none | - | yes | - |
| Weapons | `longsword_round_shield` | Longsword + round shield | - | weapon | longsword |  | - |
| War paint & tattoos | `none` | None | - | none | - | yes | - |

### A.6 Available animation clips (`assets_src/rigged/anim_library.glb`)

92 clips on the shared MakeHuman 53-joint skeleton:

`center_block`, `crouch_to_stand`, `falling_to_roll`, `fighting_idle`, `fist_fight_a`, `forward_jump`, `hook_punch`, `jump`, `jumping_down`, `old_man_idle`, `open_door_outwards`, `opening_door_inwards`, `opening`, `praying`, `punching_bag`, `reaction`, `run_to_stop`, `running`, `sheathing_sword`, `shooting_arrow`, `shoved_reaction_with_spin`, `stand_to_roll`, `standing_idle_to_fight_idle`, `standing_run_forward`, `standing_taunt_battlecry`, `standing_torch_idle_01`, `standing_torch_jump`, `standing_torch_turn_left_180`, `standing_up`, `taunt`, `walking`, `sheath_sword_1`, `sheath_sword_2`, `sword_and_shield_180_turn_2`, `sword_and_shield_180_turn`, `sword_and_shield_attack_2`, `sword_and_shield_attack_3`, `sword_and_shield_attack_4`, `sword_and_shield_attack`, `sword_and_shield_block_2`, `sword_and_shield_block_idle`, `sword_and_shield_block`, `sword_and_shield_casting_2`, `sword_and_shield_casting`, `sword_and_shield_crouch_block_2`, `sword_and_shield_crouch_block_idle`, `sword_and_shield_crouch_block`, `sword_and_shield_crouch_idle`, `sword_and_shield_crouch`, `sword_and_shield_crouching_2`, `sword_and_shield_crouching_3`, `sword_and_shield_crouching`, `sword_and_shield_death_2`, `sword_and_shield_death`, `sword_and_shield_idle_2`, `sword_and_shield_idle_3`, `sword_and_shield_idle_4`, `sword_and_shield_idle`, `sword_and_shield_impact_2`, `sword_and_shield_impact_3`, `sword_and_shield_impact`, `sword_and_shield_jump_2`, `sword_and_shield_jump`, `sword_and_shield_kick`, `sword_and_shield_power_up`, `sword_and_shield_run_2`, `sword_and_shield_run`, `sword_and_shield_slash_2`, `sword_and_shield_slash_3`, `sword_and_shield_slash_4`, `sword_and_shield_slash_5`, `sword_and_shield_slash`, `sword_and_shield_strafe_2`, `sword_and_shield_strafe_3`, `sword_and_shield_strafe_4`, `sword_and_shield_strafe`, `sword_and_shield_turn_2`, `sword_and_shield_turn`, `sword_and_shield_walk_2`, `sword_and_shield_walk`, `bow_standing_idle_01`, `bow_standing_run_back`, `bow_standing_run_forward_stop`, `bow_standing_run_forward`, `bow_standing_run_left`, `bow_standing_run_right`, `bow_standing_turn_90_left`, `bow_standing_turn_90_right`, `bow_standing_walk_back`, `bow_standing_walk_forward`, `bow_standing_walk_left`, `bow_standing_walk_right`

Key mapping from `kKeyDefs[]` in `src/meshlet.cpp`: `idle` = sword_and_shield_idle, `walk` = walking, `run` = running, `openDoor` = opening_door_inwards, `openDoorOut` = open_door_outwards, `opening` = opening (pickup), `equip` = sheathing_sword, `unequip` = sheath_sword_1, `roll` = stand_to_roll, `jump` = jump, `jumpForward` = forward_jump, `slash1..5`, `attack1..2`, `swordBlock`, `swordDeath`, `shootArrow`, `bowIdle`, `bowWalk`, `bowRun`.

### A.7 Armor pieces, equip slots, inventory items, weapons and tools

Parsed from `armorSlotForItem`, `invDisplayName`, `isProtectiveArmorItem`, `isDwarfPartItem` and `seedPlayerArmor` in `src/main.cpp`.

| Slot | Item id | Display name | Seeded | Protective | Dwarf part |
| --- | --- | --- | --- | --- | --- |
| Head | `iron_helm` | Iron Helm | yes | yes | no |
| Head | `steel_helm` | Steel Helm | no | yes | no |
| Head | `dwarf_hair` | Dwarf beard + hair | yes | no | yes |
| Shoulders | `iron_pauldrons` | Iron Pauldrons | yes | yes | no |
| Shoulders | `dwarf_bracelet_1` | Upper-arm rings | yes | yes | yes |
| Chest | `steel_cuirass` | Steel Cuirass | yes | yes | no |
| Chest | `leather_jerkin` | Leather Jerkin | no | yes | no |
| Chest | `dwarf_fabric` | Tabard cloth | yes | no | yes |
| Hands | `knight_gloves_1` | Knight gloves 1 | yes | yes | no |
| Hands | `dwarf_bracelet_2` | Wrist bracers | yes | yes | yes |
| Legs | `iron_greaves` | Iron Greaves | yes | yes | no |
| Legs | `dwarf_pants` | Dwarf trousers | yes | no | yes |
| Feet | `leather_boots` | Leather Boots | yes | yes | no |
| Feet | `iron_boots` | Iron Boots | no | yes | no |
| Feet | `dwarf_boots` | Fur-trimmed boots | yes | yes | yes |
| Waist | `dwarf_belt` | Wolf-skull belt + kilt | yes | yes | yes |
| Back | `dwarf_bag` | Hip pouch | yes | no | yes |

Notes: the Hands slot `knight_gloves_1` switches the first-person viewmodel to the Knight gloves 1 hand set (`game.json` `firstPersonHands.armorSet`). Dwarf parts attach to the dwarf rig through `setPlayerPartsVisible`. Other slots are stored/echoed but have no MakeHuman modular mesh yet (armor asset work remains).

Weapons, tools and equipment:

| Item | Kind | Where | Notes |
| --- | --- | --- | --- |
| longsword + round shield | weapon / armor visuals | procedural mesh in `src/meshlet.cpp` (steel material 10, oak 11, leather-wrapped grip), `RigSocket` `hand_r.weapon` / `hand_l.shield` | character creation option `longsword_round_shield`; draw/sheathe clips `equip`/`unequip`; `H` toggles |
| pickaxe | break tool + viewmodel | `setupViewmodelMesh` tokens `picke`/`pickaxe`, `knight_glove.obj`/`male_arm_*` hands | default break tool |
| sledgehammer (`cross_pein_hammer` / `ornate_war_hammer`) | break tool | meshlet token lookup; `breakTool` hammer framing | break tool option |
| demolish hammer (`ornate_war_hammer`) | break tool | meshlet token lookup | break tool option |
| spade / shovel | terrain tool + break tool + viewmodel | meshlet tokens `spade`/`shovel`; D-handle grip (right 0.520, left 0.060) | terrain dig tool and break tool |
| wooden_axe / axe | break tool | meshlet tokens `wooden_axe`/`axe` | one-handed |
| editor_light_spot / editor_light_fire | built-in light props | assets 3104 / 3105 | E12 light assets |
| water_plane | built-in prop | asset 3103 | E16 water plane |

### A.8 Other source trees (non-pack assets)

- `assets_src/medieval`: 13 entries: `battlement.meta.json`, `cobble_slab.meta.json`, `roof_slope.meta.json`, `stone_foundation.meta.json`, `stone_pillar.meta.json`, `stone_wall.meta.json`, `stone_wall_door.meta.json`, `stone_wall_window.meta.json`, `timber_beam.meta.json`, `timber_fence.meta.json`, `window_shutters.meta.json`, `wood_floor.meta.json`, `wood_stairs.meta.json`
- `assets_src/buildings`: 44 entries: `_buildings_manifest.json`, `_texcache`, `cannon_01`, `inn_prop_wood_bench01`, `inn_prop_wood_bench03`, `inn_prop_wood_shelf01`, `inn_prop_wood_stool02`, `inn_prop_wood_table01`, `inn_prop_wood_tableset01`, `inn_shell_foundation`, `inn_shell_roof`, `inn_shell_stone`, `inn_shell_timber`, `inn_shell_windows`, `large_castle_door_frame`, `large_castle_door_left`, `large_castle_door_right`, `large_iron_gate`, `large_iron_gate_bolt`, `large_iron_gate_left_door`, `large_iron_gate_right_door`, `modular_fort_01_tower_round`, `modular_fort_01_wall_stairs_straight_01`, `modular_fort_01_wall_thick_corner_01`, `modular_fort_01_wall_thick_corner_02`, `modular_fort_01_wall_thick_end_01`, `modular_fort_01_wall_thick_end_02`, `modular_fort_01_wall_thick_straight_01`, `modular_fort_01_wall_thick_straight_02`, `modular_fort_01_wall_thick_thin_transition_01`, `modular_fort_01_wall_thin_corner_01`, `modular_fort_01_wall_thin_corner_02`, `modular_fort_01_wall_thin_corner_03`, `modular_fort_01_wall_thin_gate_01`, `modular_fort_01_wall_thin_straight_01`, `modular_fort_01_wall_thin_straight_02`, `modular_fort_01_wall_thin_straight_03`, `modular_fort_01_wall_thin_straight_04`, `modular_fort_01_wall_walkway_corner_01`, `modular_fort_01_wall_walkway_corner_02`, `modular_fort_01_wall_walkway_end_01`, `modular_fort_01_wall_walkway_straight_01`, `modular_fort_01_wall_walkway_straight_02`, `stone_fire_pit`
- `assets_src/models`: 7 folders: `Lantern_01`, `boulder_01`, `fern_02`, `folding_wooden_stool`, `treasure_chest`, `trellis_storage_chest`, `wine_barrel_01`
- `assets_src/medieval_kit_glb`: 17 entries: `battlement.glb`, `brick_wall.glb`, `cobble_slab.glb`, `glass_pane.glb`, `plaster_wall.glb`, `roof_slope.glb`, `stone_foundation.glb`, `stone_kerb.glb`, `stone_pillar.glb`, `stone_wall.glb`, `stone_wall_door.glb`, `stone_wall_window.glb`, `thatch_roof.glb`, `timber_beam.glb`, `window_shutters.glb`, `wood_floor.glb`, `wood_stairs.glb`
- `assets_src/sandbox`: 3 entries: `box.meta.json`, `capsule.meta.json`, `sphere.meta.json`
- `assets_src/imported_scans`: 50 entries: `_sliced_eastnor_castle.json`, `_sliced_mar_saba_monastery.json`, `banquet_ukqocheaw`, `banquet_wd5ffbnaa`, `banquet_wjojcfp`, `eastnor_castle`, `fractured_folding_wooden_stool`, `fractured_folding_wooden_stool_shard_00`, `fractured_folding_wooden_stool_shard_01`, `fractured_folding_wooden_stool_shard_02`, `fractured_folding_wooden_stool_shard_03`, `fractured_folding_wooden_stool_shard_04`, `fractured_folding_wooden_stool_shard_05`, `fractured_wine_barrel_01`, `fractured_wine_barrel_01_shard_00`, `fractured_wine_barrel_01_shard_01`, `fractured_wine_barrel_01_shard_02`, `fractured_wine_barrel_01_shard_03`, `fractured_wine_barrel_01_shard_04`, `fractured_wine_barrel_01_shard_05`, `fractured_wine_barrel_01_shard_06`, `fractured_wine_barrel_01_shard_07`, `half_timbered_pack_1`, `mar_saba_monastery`, `sliced_eastnor_castle_c00`, `sliced_eastnor_castle_c01`, `sliced_eastnor_castle_c02`, `sliced_eastnor_castle_c03`, `sliced_eastnor_castle_c04`, `sliced_eastnor_castle_c05`, `sliced_eastnor_castle_c06`, `sliced_eastnor_castle_c07`, `sliced_eastnor_castle_c08`, `sliced_eastnor_castle_c09`, `sliced_eastnor_castle_c10`, `sliced_eastnor_castle_c11`, `sliced_eastnor_castle_tex`, `sliced_mar_saba_monastery_c00`, `sliced_mar_saba_monastery_c01`, `sliced_mar_saba_monastery_c02`, `sliced_mar_saba_monastery_c03`, `sliced_mar_saba_monastery_c04`, `sliced_mar_saba_monastery_c05`, `sliced_mar_saba_monastery_c06`, `sliced_mar_saba_monastery_c07`, `sliced_mar_saba_monastery_c08`, `sliced_mar_saba_monastery_c09`, `sliced_mar_saba_monastery_c10`, `sliced_mar_saba_monastery_tex`, `st_giles_cripplegate`
- `assets_src/textures`: 47 folders: `aerial_grass_rock`, `aerial_rocks_01`, `aerial_rocks_02`, `aerial_rocks_04`, `aged_oak`, `ashlar_stone`, `brown_mud_03`, `castle_brick_02_red`, `castle_wall`, `clay_roof_tiles_02`, `cobblestone`, `cobblestone_floor_04`, `cobblestone_floor_08`, `dark_brick_wall`, `dwarf`, `eyes`, `forest_leaves_02`, `forrest_ground_01`, `forrest_sand_01`, `grey_cartago_01`, `grey_cartago_03`, `grey_roof_01`, `grey_roof_tiles_02`, `hands_medieval`, `house`, `knight_sleeve`, `marble_01`, `marble_cliff_04`, `marble_rock_03`, `medieval_blocks_06`, `mossy_cliff`, `multicolored_pebble_floor`, `playground_sand`, `reed_roof_04`, `rock_face_03`, `rock_tile_floor`, `rock_wall_06`, `rock_wall_13`, `sand_01`, `slate_roof`, `square_floor`, `stacked_stone_wall`, `stone_pathway`, `terrain_ground`, `thatch_roof_angled`, `wood_inlaid_stone_wall`, `wood_stone_pathway`
- `assets_src/animations_src`: 3 folders: `longbow`, `mixamo`, `sword_shield`

### A.9 Scene files scanned for usage

- `projects/templates/banquet_table.scene.json` (61 instances)
- `projects/templates/castle_village.scene.json` (1112 instances)
- `projects/templates/dungeon.scene.json` (5 instances)
- `projects/templates/empty_flat.scene.json` (0 instances)
- `projects/templates/gothic_cathedral.scene.json` (66 instances)
- `projects/templates/gothic_library.scene.json` (623 instances)
- `projects/templates/great_hall.scene.json` (3 instances)
- `projects/templates/hemlock_castle_town.scene.json` (5412 instances)
- `projects/templates/horizon_landmarks.scene.json` (2 instances)
- `projects/templates/keep_courtyard.scene.json` (237 instances)
- `projects/templates/palace.scene.json` (291 instances)
- `projects/templates/pier_shore.scene.json` (189 instances)
- `projects/templates/sliced_castle.scene.json` (12 instances)
- `projects/templates/stream_world.scene.json` (0 instances)
- `projects/templates/village_ruins.scene.json` (83 instances)
- `projects/worlds/singleplayer_keep_courtyard.scene.json` (237 instances)


<!-- ASSET-INVENTORY-END -->
