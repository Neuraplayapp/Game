# Code that produces the first-person longsword + knight gloves view

This is the exact code path behind `build/tests/game_demo_keep.png` /
`game_armor_sword.png`: game data -> profile load -> mesh build -> per-frame
placement -> viewmodel draw pass -> shaders.

## 1. Game data (what is drawn) — `projects/the_medieval_experience/game.json`

```json
"knight_gloves_1": {
  "label": "Knight gloves 1",
  "kind": "gloves",
  "rightMesh": "assets/hands/knight_glove.obj",
  "leftMesh": "assets/hands/knight_glove.obj",
  "sleeveRightMesh": "assets/hands/knight_sleeve_r.obj",
  "sleeveLeftMesh": "assets/hands/knight_sleeve_l.obj",
  "textureSet": "assets/textures/hands_knight",
  "sleeveTextureSet": "assets/textures/knight_sleeve",
  "roughness": 1.0,
  "metallic": 0.42,
  "sleeveRoughness": 0.88,
  "sleeveMetallic": 0.0,
  "scale": 1.0,
  "twoHanded": true,
  "mirroredGlove": true
}
```

The `demo` block starts the Keep Courtyard scene first-person with
`armorEquipped = false` (bare hands); the `armor` token (or
`--optics armorEquipped=true`) switches to `knight_gloves_1`.

## 2. Profile loading — `src/game_profile.{h,cpp}`, `src/main.cpp`

- `loadGameProfile()` parses `game.json` (hand sets, progression, armor set, demo scenes).
- `App::reloadRenderSettings()` loads the profile and calls
  `App::applyGameHandAssetsToMeshlet()` (`src/main.cpp` ~1604), which resolves the
  OBJ paths and pushes them into the renderer:

```cpp
meshlet_.setGameHandAssets(bareR, bareL, bareScale, glove, slvR, slvL);
meshlet_.setPlayerArmorEquipped(renderSettings_.armorEquipped);
```

- Texture jobs for the game sets (`src/main.cpp` ~2729): `@` prefix means
  "relative to the game folder" (`addTexJob` resolves `gameDir + "/" + path`).
- Materials (`src/main.cpp` ~3282–3395):
  - Index 16 = Knight gloves: `hands_knight` albedo/normal/roughness/AO, `metallicFactor` 0.42.
  - Index 22 = Knight tunic sleeves: `knight_sleeve/albedo.png`, roughness 0.88.
  - Index 23 = bare-hands skin: `hands_skin/albedo.png` (4K), roughness 0.58.
- `meshlet_.setViewmodelArmMaterial(16)`, `setViewmodelSleeveMaterial(22)`,
  `setViewmodelSkinMaterial(23)` (`src/main.cpp` ~1849).

## 2b. Gloves ("Knight gloves 1") — everything that puts the gauntlets on screen

**Assets** (game folder `projects/the_medieval_experience/assets/`):

- `hands/knight_glove.obj` — the instructed cgtrader medieval gauntlet
  (`assets_src/rigged/knight_hands/cgtrader_optimized_Medieval_Hands.fbx`,
  exported by `tools/export_hands_obj.py`). It is ONE closed gauntlet mesh:
  fingers/thumb wrap a grip channel at local `(0.01964, 0.00826, -0.00206)` and
  the cuff sits at `-X`. 1954 verts / 2155 quads, UVs span the hand atlas.
- `textures/hands_knight/{albedo.jpg,normal.png,roughness.jpg,ao.jpg}` — the
  authored knight-hand atlas (steel-blue plates, brown leather palm, rivets,
  embossed cuff) taken from `medieval-vr-hands.zip` (lambert2 set).
- `hands/knight_sleeve_{l,r}.obj` + `textures/knight_sleeve/albedo.png` — the
  knight character's tunic sleeves extracted from `knight_templar.glb` at bind
  pose by `tools/export_arm_sleeve.py` (wrist at origin, +X toward shoulder,
  elbow straightened, real UVs), so the armor arms are real modelled cloth.

**Material** (`src/main.cpp` ~3282, index 16): albedo/normal/roughness/AO from
`hands_knight`, `metallicFactor = 0.42` (from `game.json`). Index 22 is the
sleeve material from `knight_sleeve/albedo.png`.

**Mesh build** (`src/meshlet.cpp` `setupViewmodelMesh()` ~4435–4495, armor branch):

```cpp
const float handScale = 7.4f;
const glm::vec3 handGripCenter(0.01964f, 0.00826f, -0.00206f);
const glm::vec3 handCuffCenter(-0.00850f, 0.00874f, 0.00387f);
auto handXf = [&](const glm::vec3& target, float yawDeg) {
    return glm::translate(glm::mat4(1.0f), target) *
        glm::rotate(glm::mat4(1.0f), glm::radians(yawDeg), glm::vec3(0.0f, 1.0f, 0.0f)) *
        glm::scale(glm::mat4(1.0f), glm::vec3(handScale)) *
        glm::translate(glm::mat4(1.0f), -handGripCenter);
};
const glm::mat4 xfR = handXf(glm::vec3(0.0f, 0.0f, 0.0f), 180.0f);      // right hand, yawed 180
const glm::mat4 xfL = handXf(glm::vec3(0.0f, leftOffset, 0.0f), 0.0f);  // left hand lower on the grip
bool handsLoaded = appendObjMesh(gameGloveObj_, xfR, false, vmVertices, vmIndices);
if (twoHanded) handsLoaded = appendObjMesh(gameGloveObj_, xfL, false, vmVertices, vmIndices) && handsLoaded;
// gauntlet part -> material 16 (viewmodelArmMaterialIndex_)
const glm::vec3 cuffR = glm::vec3(xfR * glm::vec4(handCuffCenter, 1.0f));
const glm::vec3 cuffL = glm::vec3(xfL * glm::vec4(handCuffCenter, 1.0f));
bool sleevesLoaded = appendObjMesh(gameSleeveRightObj_,
    armXf(cuffR - armDirR * 0.06f, armDirR), false, vmVertices, vmIndices);
if (twoHanded) sleevesLoaded = appendObjMesh(gameSleeveLeftObj_,
    armXf(cuffL - armDirL * 0.06f, armDirL), false, vmVertices, vmIndices) && sleevesLoaded;
// sleeve part -> material 22 (viewmodelSleeveMaterialIndex_)
```

`leftOffset = leftGripY - rightGripY` comes from the per-tool grip table; for
`sword` that is `0.076 - 0.146`. `armDirR/L` come from
`setViewmodelArmDirs()` (camera-space `(±0.55, -0.78, 0.30)` converted through
the tool basis), and `armXf()` builds the X = arm direction basis so the
sleeves leave the frame at the lower corners and tuck 6 cm inside the cuff.

**Bare hands (no armor)** (~4398–4434): same function, loads
`male_arm_{r,l}.obj` with `palmXf()` (palm centre at the grip, +X toward the
shoulder, roll 65 deg) into material 23 (`hands_skin/albedo.png`, 4K). Arm OBJs
come from `D:/assets/malehand_low.fbx` via `tools/export_male_arms.py`; skin
from MakeHuman CC0 skins via `tools/make_game_skin.py`.

**Switching** — `meshlet_.setPlayerArmorEquipped(bool)` (`src/meshlet.cpp` ~4532)
rebuilds the viewmodel mesh (device-idle first) and the script token `armor` or
`--optics armorEquipped=true` flips it. The `demo` token starts with bare hands.

## 3. Sword mesh — `src/meshlet.cpp` ~1592–1735 (`buildSandboxGeometry`, Step 11)

Procedural longsword, material 10 (steel):

```cpp
static const BladeStation kStations[] = {
    {0.245f, 0.0290f, 0.0086f}, {0.42f, 0.0280f, 0.0082f},
    {0.62f, 0.0255f, 0.0072f},  {0.80f, 0.0220f, 0.0058f},
    {0.91f, 0.0180f, 0.0044f},  {0.975f, 0.0112f, 0.0026f},
    {1.000f, 0.0020f, 0.0007f},
};
// 14-point fullered diamond section per station, flat per-facet normals,
// tip fan, crossguard bar (0.186 x 0.026 x 0.030) + end blocks, sphere pommel.
longswordGripIndexStart_ = static_cast<uint32_t>(si.size()); // leather grip appended last
```

In `setupViewmodelMesh()` the sword splits into two draw parts (steel / grip material):

```cpp
viewmodelParts_.push_back({0u, longswordGripIndexStart_, toolMaterial});
viewmodelParts_.push_back({longswordGripIndexStart_,
    viewmodelToolIndexCount - longswordGripIndexStart_, viewmodelSleeveMaterialIndex_});
```

## 4. Hands + sleeves mesh — `src/meshlet.cpp` `setupViewmodelMesh()` ~4150–4506

Sword grip points (two-handed):

```cpp
} else if (toolKey == "sword") {
    rightGripY = 0.146f;
    leftGripY = 0.076f;
    twoHanded = true;
}
```

Armor branch (the branch that produced the screenshot):

```cpp
const float handScale = 7.4f;
const glm::vec3 handGripCenter(0.01964f, 0.00826f, -0.00206f);
const glm::vec3 handCuffCenter(-0.00850f, 0.00874f, 0.00387f);
auto handXf = [&](const glm::vec3& target, float yawDeg) {
    return glm::translate(glm::mat4(1.0f), target) *
        glm::rotate(glm::mat4(1.0f), glm::radians(yawDeg), glm::vec3(0.0f, 1.0f, 0.0f)) *
        glm::scale(glm::mat4(1.0f), glm::vec3(handScale)) *
        glm::translate(glm::mat4(1.0f), -handGripCenter);
};
const glm::mat4 xfR = handXf(glm::vec3(0.0f, 0.0f, 0.0f), 180.0f);
const glm::mat4 xfL = handXf(glm::vec3(0.0f, leftOffset, 0.0f), 0.0f);
bool handsLoaded = appendObjMesh(gameGloveObj_, xfR, false, vmVertices, vmIndices);
if (twoHanded) handsLoaded = appendObjMesh(gameGloveObj_, xfL, false, vmVertices, vmIndices) && handsLoaded;
// part material: viewmodelArmMaterialIndex_ (16)
const glm::vec3 cuffR = glm::vec3(xfR * glm::vec4(handCuffCenter, 1.0f));
const glm::vec3 cuffL = glm::vec3(xfL * glm::vec4(handCuffCenter, 1.0f));
bool sleevesLoaded = appendObjMesh(gameSleeveRightObj_,
    armXf(cuffR - armDirR * 0.06f, armDirR), false, vmVertices, vmIndices);
if (twoHanded) sleevesLoaded = appendObjMesh(gameSleeveLeftObj_,
    armXf(cuffL - armDirL * 0.06f, armDirL), false, vmVertices, vmIndices) && sleevesLoaded;
// part material: viewmodelSleeveMaterialIndex_ (22)
```

Bare branch (no armor): the same function loads `male_arm_{r,l}.obj` with
`palmXf` (palm frame, roll 65 deg) and material 23.

## 5. Per-frame pose — `src/main.cpp` `updateFrameUBO()` ~4269–4340

Sword framing (camera-space anchor, handle direction, roll) and basis:

```cpp
} else if (toolKey == "sword") {
    tf = {0.60f, glm::vec3(0.285f, -0.135f, -0.60f),
        glm::vec3(-0.20f, 0.86f, -0.47f), 24.0f};
}
const glm::vec3 hd = glm::normalize(tf.handleDir);
glm::vec3 tx = glm::vec3(1.0f, 0.0f, 0.0f) - hd * hd.x;
tx = glm::normalize(tx);
const glm::vec3 tz = glm::normalize(glm::cross(tx, hd));
glm::mat4 toolBasis(1.0f);
toolBasis[0] = glm::vec4(tx, 0.0f);
toolBasis[1] = glm::vec4(hd, 0.0f);
toolBasis[2] = glm::vec4(tz, 0.0f);
toolBasis = toolBasis * glm::rotate(glm::mat4(1.0f), glm::radians(tf.rollDeg), glm::vec3(0.0f, 1.0f, 0.0f));
{
    const glm::mat3 tb = glm::transpose(glm::mat3(toolBasis));
    meshlet_.setViewmodelArmDirs(tb * glm::vec3(0.55f, -0.78f, 0.30f),
                                 tb * glm::vec3(-0.55f, -0.78f, 0.30f));
}
const glm::mat4 local =
    glm::translate(glm::mat4(1.0f), anchor) *
    glm::rotate(glm::mat4(1.0f), glm::radians(swingTilt), glm::vec3(1.0f, 0.0f, 0.0f)) *
    glm::rotate(glm::mat4(1.0f), glm::radians(swingYaw), glm::vec3(0.0f, 1.0f, 0.0f)) *
    glm::rotate(glm::mat4(1.0f), glm::radians(swingRoll), glm::vec3(0.0f, 0.0f, 1.0f)) *
    toolBasis * glm::scale(glm::mat4(1.0f), glm::vec3(tf.scale));
const glm::mat4 world = glm::translate(glm::mat4(1.0f), camPos) * camBasis * local;
meshlet_.setViewmodel(true, world, swingNorm);
```

`setViewmodelArmDirs` (`src/meshlet.cpp` ~4541) rebuilds the viewmodel mesh when
the tool/framing changes so the sleeves always point to the lower frame corners.

## 6. Draw pass — `src/meshlet.cpp` draw (~9924–9991, "3e. first-person hands")

- Barrier `rainHdrImage_` -> COLOR_ATTACHMENT, `viewmodelDepthImage_` -> DEPTH_ATTACHMENT.
- Dynamic rendering into `rainHdrView_` (loadOp LOAD) + its own cleared depth
  (0.02..2.5 m projection in the vertex shader so hands never clip into walls).
- `vkCmdBindPipeline(viewmodelPipeline_)`, bind viewmodel vertex/index buffers,
  push `{ model = viewmodelModel_, materialIndex per part, swing }`.
- For each `ViewmodelPart` (sword steel, sword grip, knight gloves, sleeves):
  `vkCmdDrawIndexed(cmd, part.indexCount, 1, part.indexOffset, 0, 0)`.
- Barrier back to SHADER_READ_ONLY; tonemap/exposure/AgX later grade the result.

## 7. Shaders — `shaders/viewmodel.vert.glsl`, `shaders/viewmodel.frag.glsl`

- Vertex: `vNormal = mat3(pc.model) * inNormal`, `gl_Position = frame.viewProjUnjittered * world`,
  `xy *= 1.12` narrows FOV, depth remapped to 0.02..2.5 m.
- Fragment: PBR-ish metal shading — `ggxLight()` (GGX + Smith + Schlick) against
  camera-locked key light, cool rim light and the world sun (with ray-query
  shadow), plus a sky/horizon/sun-lobe environment reflection so the blade bevels,
  ridge and gauntlet plates separate instead of reading flat; final soft shoulder.

## 8. Reproduce

```powershell
cmake --build --preset windows-x64-release
build\windows-x64-release\vk_triangle.exe --scene sandbox --width 960 --height 540 ^
  --optics launcherEnabled=False,playerMode=walk,cameraMode=first,toolMode=pickaxe,showViewmodel=True,dlssPreset=off ^
  --imgui off --eye -2.6,1.62,9.0 --look -2.6,0.6,4.4 --frames 24 ^
  --script-hotkeys armor@4,h@6 --screenshot build/tests/game_armor_sword.png
```
