// Phase 2 geometry renderer:
//   - meshoptimizer meshlets built from the loaded scene
//   - GPU frustum + Hi-Z occlusion culling (compute) writing indirect draws
//   - visibility buffer pass (64-bit per pixel: triangle ID + instance ID)
//   - fullscreen resolve pass (visibility buffer -> HDR PBR target)
//   - tonemap pass (HDR -> swapchain)
#pragma once

#include "worn_armor.h"
#include "mesh_fracture.h"
#include "scene.h"
#include "weapon_model.h"
#include "nrd_vk.h"
#include "asset_contract.h"
#include "sdf_world.h"
#include "accel_struct_manager.h"
#include "sandbox_physics.h"
#include "sky_pipeline.h"
#include "hand_rig.h"
#include "nav_grid.h"
#include "npc.h"
#include "rigged_model.h"
#include "traversal.h"
#include "motion.h"
#include "destruction.h"
#include "ies_profile.h"

#include <vulkan/vulkan.h>

#include <functional>
#include <vk_mem_alloc.h>

#include <glm/glm.hpp>

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

struct GpuInstance {
    glm::mat4 model;
    uint32_t materialIndex;
    uint32_t meshletStart;
    uint32_t meshletCount;
    uint32_t triangleBase;
    glm::vec4 lodParams;
    glm::vec4 damageParams;
    // Localized Crack -> Detach -> Collapse impact stamps (world space, strictly
    // clamped to radius in the shaders): xyz = hitPos, w = radius;
    // (shownDamage, seed, 0, active). crackE/crackF carry the hit surface normal
    // for the crack tangent frame. Two most recent local stamps per instance.
    glm::vec4 crackA;
    glm::vec4 crackB;
    glm::vec4 crackC;
    glm::vec4 crackD;
    glm::vec4 crackE;
    glm::vec4 crackF;
    // x = 1 when any mesh material is a foliage card (wind sway), else 0.
    glm::vec4 windParams;
};
static_assert(sizeof(GpuInstance) == 224, "GpuInstance layout mismatch");

struct GpuDrawCandidate {
    uint32_t instanceIndex;
    uint32_t meshletIndex;
};
static_assert(sizeof(GpuDrawCandidate) == 8, "GpuDrawCandidate layout mismatch");

struct FrameUBO {
    glm::mat4 viewProj;                  // jittered view-projection (rasterization + resolve)
    glm::vec4 cameraPos;
    glm::vec4 lightDir;   // xyz = normalized direction TO the light, w = intensity
    glm::vec4 lightColor; // rgb = linear color
    glm::vec4 frustumPlanes[6];
    glm::vec4 screen;     // width, height, near, far
    glm::mat4 invViewProj;               // inverse of the jittered viewProj
    glm::mat4 prevViewProj;              // previous frame (jittered) view-projection
    glm::mat4 viewProjUnjittered;        // unjittered current view-projection (motion vectors)
    glm::mat4 prevViewProjUnjittered;    // unjittered previous view-projection
    glm::mat4 view;                      // world -> view (for linear viewZ)
    glm::mat4 prevView;                  // previous world -> view (for prevViewZ)
    glm::vec4 jitterPixels;              // xy = current sub-pixel jitter, zw = previous
    glm::vec4 weatherTime;               // x = elapsed time, y = rain, z = wetness, w = puddle
    glm::vec4 weatherWind;               // xy = wind dir XZ, z = wind speed, w = cloud speed
    glm::vec4 weatherSky;                // x = cloud coverage, y = density, z = turbidity, w = fog anisotropy
    glm::vec4 weatherFog;                // x = fog density, y = fog start, z = fog max opacity, w = LUT strength
    glm::vec4 weatherExtra;              // x = cloud shadow strength, y = wet albedo darken, z = wet roughness min, w = wet roughness max
    glm::vec4 weatherExtra2;             // x = ripple strength, y = ripple speed, z = puddle roughness, w = cloud height
    glm::vec4 pomParams0;                // x = enabled, y = scale, z = min layers, w = max layers
    glm::vec4 pomParams1;                // x = fade start dist, y = fade end dist, z = self shadow, w = shadow steps
    glm::vec4 pomParams2;                // x = shadow strength, y = invert height, z = puddle height bias, w = derive fallback
    glm::vec4 weatherExtra3;             // x = rain occlusion softness, y = rain near fade, z = rain fall speed, w = rain streak max pixels
    glm::vec4 weatherExtra4;             // x = rain streak width, y = rain streak alpha, z = rain streak length, w = unused
    glm::vec4 weatherExtra5;             // rgb = rain streak color, a = unused
    glm::vec4 lensParams0;               // x = dropStrength, y = scale, z = speed, w = refraction
    glm::vec4 lensParams1;               // x = blurStrength, y = condensationWetness, z = enabled, w = beadSupply
    glm::vec4 lensParams2;               // xy = damped shakeVel (p/s), zw = persistent shakeOffset (p)
    glm::vec4 lensParams3;               // x = shakeLean, y = shakeStretch, z = maxLeanCol, w = microSlideScale
    glm::vec4 lensParams4;               // x = dropClock (s), y = winMin (s), z = winMax (s), w = drainY (p)
    glm::vec4 terrainParams0;       // x = triplanarScale, y = slopeThreshold, z = cavityStrength, w = sandboxMode
    glm::vec4 slice5Params0;        // x = hemisphereAmbientFloor, y = volumetricEnabled, z = density, w = scattering
    glm::vec4 slice5Params1;        // x = anisotropy, y = heightFalloff, z = sunBoost, w = steps
    glm::vec4 slice5Params2;        // x = dlss5Enabled, y = dlss5Intensity, z = dlss5Tone, w = dlss5MaskMode
    glm::vec4 skyTint;              // rgb = HDRI horizon tint (linear), w = sky blend weight (0..1)
    glm::vec4 paintParams;          // x = terrain paint dab count (PaintLayer CSG ops)
    glm::vec4 screenOutput;         // output (swapchain) width, height, near, far
    glm::vec4 foliageWindParams;    // x = previous weather time, y = dt, z = sway enabled, w = unused
};

struct LensDropsSettings {
    bool lensDropsEnabled = false;
    float lensDropsStrength = 0.70f;      // 0..1
    float lensDropsScale = 1.0f;
    float lensDropsSpeed = 1.0f;
    float lensDropsRefraction = 0.035f;
    float lensDropsBlurStrength = 0.25f;  // 0..1
    float lensDropsBuildRate = 0.35f;
    float lensDropsDryRate = 0.15f;
    bool lensDropsRequireSkyExposure = true;
    bool lensDropsFirstPersonOnly = true;
    float lensDropsShakeLean = 0.015f;
    float lensDropsShakeStretch = 0.35f;
    float lensDropsMaxLeanCol = 0.12f;
    float lensDropsMicroSlide = 1.0f;
    float lensDropsDrainSpeed = 0.45f;
    float lensDropsShakeStiffness = 18.0f;
    float lensDropsShakeDamping = 6.5f;
    float lensDropsShakeGain = 1.0f;
    float lensDropsShakeMouseGain = 1.0f;
    float lensDropsShakeMaxOffset = 0.12f;
    float lensDropsShakeMaxVel = 1.5f;
    float lensDropsBeadSupply = 1.0f;
    float lensDropsDrainMax = 1.6f;
};

// Persistent lens-drop simulation state. Survives F5 settings reloads so wetness,
// drop clock, drain progress and shake motion continue uninterrupted.
struct LensDropRuntimeState {
    float wetness = 0.0f;
    float dropClock = 0.0f;
    float winMin = 0.0f;
    float winMax = 7.0f;
    float drainY = 0.0f;
    bool rainActive = false;
    float rainStartClock = 0.0f;
    float rainEndClock = 0.0f;
    glm::vec2 shakeVel{0.0f};
    glm::vec2 shakeOffset{0.0f};
    glm::vec2 mouseDelta{0.0f};
    glm::mat4 prevView{1.0f};
    bool prevViewValid = false;
    float lastCamExposed = 1.0f;
};

struct ParallaxSettings {
    bool pomEnabled = true;
    float pomScale = 0.048f; // relief depth in world METRES (was: fraction of one UV tile)
    int pomMinLayers = 16;
    int pomMaxLayers = 40;
    float pomFadeStartDist = 10.0f;
    float pomFadeEndDist = 25.0f;
    bool pomSelfShadow = true;
    int pomShadowSteps = 16;
    float pomShadowStrength = 0.80f;
    bool pomInvertHeight = false;
    float pomHeightPuddleBias = 0.15f;
    bool pomDeriveHeightFallback = true;
};

// Dynamic weather state (target values blended smoothly at runtime).
struct WeatherState {
    float timeOfDay = 10.0f;
    float sunElevation = 0.1381f;
    float sunAzimuth = 0.948f;
    glm::vec3 sunColor{1.0f, 0.697f, 0.2f};
    float sunAngularRadius = 0.00465f;
    float skyTurbidity = 1.0f;
    float cloudCoverage = 0.0f;   // 0..1
    float cloudDensity = 0.0f;
    float cloudSpeed = 0.0f;
    glm::vec2 windDirXZ{0.8f, 0.6f};
    float windSpeed = 0.0f;
    float fogDensity = 0.0006f;
    float fogStartDist = 18.0f;
    float fogAnisotropy = 0.6f;
    float rainIntensity = 0.0f;   // 0..1
    float lightningFlash = 0.0f;  // L16b: 0..1 pulse envelope during storm lightning
    float wetness = 0.0f;         // 0..1
    float puddleAmount = 0.0f;    // 0..1
    float lutStrength = 0.0f;     // 0..1
    float cloudShadowStrength = 0.92f;
    float wetAlbedoDarken = 0.38f;
    float wetRoughnessMin = 0.055f;
    float wetRoughnessMax = 0.20f;
    float puddleRoughness = 0.025f;
    float rainRippleStrength = 0.0032f;
    float rainRippleSpeed = 1.0f;
    float cloudHeight = 180.0f;
    float rainOcclusionSoftness = 2.0f;   // world-space PCF radius in meters
    float rainNearFade = 2.5f;            // meters; near-camera streak fade distance
    float rainFallSpeed = 11.0f;          // m/s used for streak length and wind slant
    float rainStreakMaxPixels = 2.0f;     // clamp screen-space streak width
    float rainStreakWidth = 0.004f;       // world-space half-width at distance
    float rainStreakAlpha = 0.30f;
    float rainStreakLength = 0.35f;       // meters
    glm::vec3 rainStreakColor{0.72f, 0.80f, 0.92f};
    int rainMapResolution = 512;
    int rainParticleCount = 24576;
    float weatherBlendTime = 3.0f;
    glm::vec3 horizonColor{0.62f, 0.68f, 0.78f}; // HDRI horizon tint for fog / haze alignment
    std::string lutPath;          // empty or "none" = identity LUT
};

// Single source of truth for all tunable options (defaults -> config file ->
// CLI overrides). Intended to be bound directly to an ImGui debug panel later.
struct RenderSettings {
    // ---- Exposure / optics ----
    bool autoExposure = true;
    bool useAgx = true;
    bool motionBlur = false;
    bool distortion = false;
    bool chromaticAberration = false;
    bool grain = false;
    bool vignette = false;
    float exposureKey = 0.18f;
    float exposureBias = 1.0f;
    float adaptBrightSpeed = 2.5f;
    float adaptDarkSpeed = 1.2f;
    float histogramMinLog = -10.0f;
    float histogramMaxLog = 6.0f;
    float distortionK1 = 0.03f;
    float distortionK2 = 0.006f;
    float chromaticAberrationStrength = 0.004f;
    float motionBlurStrength = 1.0f;
    int motionBlurSamples = 6;
    float grainStrength = 0.02f;
    float vignetteStrength = 0.25f;
    // ---- Phase 4 (L4): bloom, first grading and quality modes ----
    bool bloomEnabled = true;
    float bloomStrength = 0.04f;     // share of HDR light spread by bloom (0.02-0.05)
    std::string gradePreset = "neutral"; // neutral | courtyard | inn | cool
    std::string qualityMode = "high";    // low | medium | high | ultra
    // Non-DLSS spatial scaling: when DLSS is off, outputs whose pixel count
    // exceeds this budget render the lighting pipeline at a reduced internal
    // resolution and are Catmull-Rom upscaled to the output (0 = native).
    float spatialPixelBudgetMp = 2.5f;   // megapixels
    float spatialRenderScale = 0.0f;     // >0 explicit internal scale (0 = auto budget)
    float frameGuardFps = 60.0f;         // rate to hold by lowering the least visible settings (0 = off)
    float fireBurnSeconds = 6.0f;          // L6a2: burn duration per ignited element
    bool fireSpread = true;                // L16: first burn milestone ignites neighbours
    float fireSpreadRadius = 2.2f;         // metres around a burning body
    bool lightningEnabled = true;          // L16b: storm lightning flashes
    float lightningInterval = 5.0f;        // average seconds between flashes
    // L12: height-based water surface and swimmer test switches.
    bool waterEnabled = false;
    float waterLevel = 0.0f;
    float waterHalfExtent = 12.0f;
    int waterTestMode = 0;
    // ---- Phase 6 photo mode (L17): depth of field, final grade, slow motion ----
    bool photoMode = false;
    bool photoDof = true;
    float photoFocusDistance = 4.0f; // metres
    float photoFstop = 2.0f;         // lower = shallower focus
    std::string photoGrade = "none"; // none | warm | cool | film | mono
    float photoSlowMotion = 0.25f;   // simulation time scale while photo mode is on

    // ---- Lighting / ray tracing ----
    bool rtShadowsEnabled = true;
    bool rtAlphaTest = true; // light passes between leaf-card texels (off = solid cards, faster)
    bool giEnabled = true;
    bool denoiserEnabled = true;
    bool physicalSky = false;  // default = photographed HDRI backdrop; --sky physical uses analytic sky
    bool hazeEnabled = true;   // --haze on|off
    bool taaEnabled = true;    // --taa on|off
    float sunAzimuth = 0.948f;
    float sunElevation = 0.1381f;
    float sunIntensity = 4.0f;
    float sunColorR = 1.0f;
    float sunColorG = 0.697f;
    float sunColorB = 0.2f;
    float sunAngularRadius = 0.00465f;
    float iblIntensity = 1.0f;
    float skyRotation = 0.0f;
    float giIntensity = 1.0f;
    float rtMaxDistance = 10000.0f;
    int giSamplesPerPixel = 1;
    float temporalHistoryWeight = 0.9f;

    // ---- Slice 2: sky / haze / GI / NRD / TAA ----
    float hazeDensity = 0.0005f;
    float hazeMaxOpacity = 0.10f;
    float skyTurbidity = 1.0f;
    float skyMultiScatter = 1.0f;
    float skyDiscIntensity = 80.0f;
    int froxelGridX = 32;
    int froxelGridY = 32;
    int froxelGridZ = 32;
    float giSpecularGate = 0.35f;
    float giShadowSampleCount = 4.0f;
    float foliageTranslucency = 0.35f;
    float fabricSheen = 0.2f;
    float denoiserBlend = 0.9f;
    float taaBlend = 0.08f;
    float taaVarianceGamma = 1.0f;

    // ---- Slice 3 / hybrid lighting: SHaRC ----
    bool sharcEnabled = false;
    int sharcCapacityPow2 = 22;
    float sharcSceneScale = 25.0f;
    float sharcLevelBias = 0.0f;
    int sharcStaleFrameNumMax = 60;
    float specularRoughnessGate = 0.35f;
    int sharcUpdateTileSize = 5;
    float subSampleGi = 1.0f;

    // ---- Slice 5: RT GI / volumetric god rays / point lights / DLSS hook ----
    float hemisphereAmbientFloor = 0.012f; // conservative floor (RT GI supplies bounce)
    bool volumetricEnabled = true;
    float volumetricDensity = 0.008f;
    float volumetricScattering = 1.0f;
    float volumetricAnisotropy = 0.80f;
    float volumetricHeightFalloff = 0.055f;
    int volumetricSteps = 28;
    float volumetricSunBoost = 3.0f;
    float volumetricTemporalBlend = 0.12f;
    bool pointLightsEnabled = true;
    bool pointLightsAutoAttach = true;
    float pointLightIntensity = 9.0f;
    float pointLightRadius = 10.0f;
    bool pointLightShadows = true;
    float pointLightFlicker = 0.14f;
    float pointLightColorR = 1.0f;
    float pointLightColorG = 0.62f;
    float pointLightColorB = 0.28f;
    bool dlssEnabled = false;
    std::string dlssPreset = "off";         // off | dlaa | quality | balanced | performance | ultra
    bool dlssRayReconstruction = false;
    std::string dlssFrameGen = "off";        // off | 2x | 3x | 4x | 6x | dynamic
    std::string skyPath = "assets_src/skies/kloppenheim_06_puresky_4k.hdr";
    bool skyAutoSun = true;                    // align sun az/el to brightest sky texel
    bool dlss5Enabled = false;
    float dlss5Intensity = 0.65f;
    float dlss5Tone = 0.10f;
    int dlss5MaskMode = 0;                   // 0 all | 1 structures | 2 foliage
    std::string streamlineDir = "external/streamline";

    // ---- Dynamic weather ----
    WeatherState weather;
    bool dynamicWeatherCycle = false;
    float weatherCycleInterval = 24.0f;
    ParallaxSettings parallax;
    LensDropsSettings lensDrops;

    // ---- Slice 3: dynamic sandbox world ----
    std::string sceneMode = "sandbox";
    std::string sceneManifestPath;
    std::string sceneManifestSavePath;
    std::string assetSrcDir = "assets_src";
    std::string assetCookedDir = "assets_cooked";
    bool sandboxEnabled = false;
    float voxelSize = 0.5f;
    int chunkSize = 32;
    int chunkGridX = 6;
    int chunkGridY = 3;
    int chunkGridZ = 6;
    int terrainSeed = 1337;
    bool joltEnabled = true;
    int maxDirtyChunksPerFrame = 4;
    float physicsFixedStep = 0.0166667f;
    float physicsSubstepDt = 0.0166667f;
    int dynamicBodyCount = 128;
    int sandboxBodyCount = 0; // default startup has no untextured primitive pile; pass --sandbox-body-count N to spawn
    int maxImportedTriangles = 140000; // scan/model decimation budget per unique glTF asset (0 = off)
    int debrisStressAwake = 0;  // Phase 2 perf target: awake dynamic debris stress
    int debrisStressAsleep = 0; // sleeping/merged debris stress
    bool preloadImportedScans = false; // lazy load-on-place: scans decode only when a scene references them or on demand
    bool preloadBuildings = false;     // Phase 4: decode every assets_src/buildings piece at startup (editor palette)
    bool sandboxScriptedDemo = false;
    bool sandboxScriptedCollapse = false;
    float triplanarScale = 0.32f;
    float slopeThreshold = 0.35f;
    float cavityStrength = 0.65f;
    // ---- Slice 4: playable world / tools / ImGui ----
    std::string playerMode = "fly";
    std::string cameraMode = "third";   // first | third (persisted in optics.cfg)
    float moveSpeed = 5.0f;
    float jumpSpeed = 5.5f;
    std::string toolMode = "build";
    std::string selectedAsset = "stone_wall";
    float buildGridSize = 1.0f;
    bool snapEnabled = true;
    // Placement polish: wheel rotation step, collision-free snap search and
    // visible build grid / ghost preview.
    float rotateStepDeg = 15.0f;
    int snapSearchCells = 3;
    float snapOverlapEpsilon = 0.02f;
    float snapTerrainClearance = 0.3f;
    bool snapAlignToFace = true;
    bool buildOverlay = true;
    // ---- 3-axis snapping, auto terrain conform, launcher / world generator ----
    bool snapX = true;
    bool snapY = true;
    bool snapZ = true;
    bool snapLinked = false;
    float snapStepX = 1.0f;
    float snapStepY = 1.0f;
    float snapStepZ = 1.0f;
    float angleSnapDeg = 90.0f;
    bool snapVerticalStack = true;
    bool autoConformTerrain = true;
    float conformPadMargin = 0.15f;
    float conformBlendRadius = 0.6f;
    bool autoConformImported = false;
    bool stampIntoSdf = false; // Stamp into SDF (Diggable) for rocks/cliffs
    bool crackOverlay = true;  // procedural crack darkening on damaged pieces
    std::string terrainPreset = "valley_ridge";
    std::string primaryGroundTexture = "forrest_ground_01";
    float terrainBlendSharpness = 0.45f;
    float terrainStrataStrength = 0.8f;
    float worldSizeMeters = 96.0f;
    bool launcherEnabled = true;
    int launcherTab = 0;
    int menuTab = -1; // test/capture hook: pre-selected Settings tab (-1 = none)
    float densityStructures = 0.5f;
    float densityProps = 0.5f;
    float densityFlora = 0.5f;
    float densityFauna = 0.3f;
    bool worldgenAutoPopulate = false;
    // ---- Tool tabs: terrain manipulation + progressive breaking ----
    std::string terrainTool = "carve"; // carve | raise | flatten | smooth | paint
    float earthDepth = 3.0f;            // soil/dig depth 0.5..20 m
    float bedrockY = -8.0f;
    bool hardBedrock = true;
    float terrainBrushRadius = 3.0f;
    float terrainBrushStrength = 0.6f;
    float terrainBrushFalloff = 0.5f;
    std::string terrainBrushShape = "sphere"; // sphere | box | cylinder
    std::string terrainPaintMaterial = "mossy_cliff";
    std::string breakTool = "pickaxe"; // pickaxe | sledgehammer | demolish
    int characterFile = 1;       // the player's saved character: 0 never, 1 when playing, 2 also in captures
    int loadingScreen = 1;        // 0 never, 1 when playing, 2 also in scripted captures
    float dressingDensity = 1.0f; // share of the scene dressing's plants to place (0..1); solid things always
    int pickaxeHitsToBreak = 4;
    float pickaxeDamageRadius = 1.2f;
    float pickaxeImpulse = 3.0f;
    float toolRepeatSeconds = 0.25f; // LMB hold repeat interval for terrain/pickaxe tools
    int maxCantileverHops = 2;
    int maxRubbleBodies = 128;
    int undoStressCount = 0;
    int projectileTestShots = 0;
    int combatTestMode = 0;
    bool npcRoutinesEnabled = false;
    int routineTestMode = 0;
    bool npcReactionsEnabled = false;
    int npcReactionTestMode = 0;
    int acousticsTestMode = 0;
    int acousticAudioTestMode = 0;
    int carryTestMode = 0;
    int l8TestMode = 0;
    int l6bTestMode = 0;
    bool autosaveAutoRecover = false;
    float brushRadius = 3.0f;
    float throwSpeed = 12.0f;
    int physicsThreads = 0;
    bool imguiEnabled = true;
    bool imguiOpen = false;
    bool imguiMenuOpen = false;     // Esc pause/settings menu open at startup
    bool imguiInventoryOpen = false; // Tab block inventory overlay open
    bool fullscreen = false;        // interactive: start borderless fullscreen (F11 toggles)
    float runSeconds = 0.0f;        // interactive: auto-exit after N seconds (0 = until closed)
    std::string quickSavePath = "build/quicksave.scene.json";
    std::string modelsDir = "assets_src/models";
    std::string packsDir = "assets_src/packs";
    std::string buildingsDir = "assets_src/buildings"; // Phase 4 courtyard/inn kit (stable IDs 4200+)
    std::string texturesDir = "assets_src/textures";
    // Game content folder (see game_profile.h): the game's own hand/arm assets
    // and game.json live here, separate from the engine's built-in content.
    std::string gameDir = "projects/the_medieval_experience";
    // Gameplay equipment state: when armor is worn the first-person hands switch
    // from the bare-hand set to the armor set ("knight gloves 1").
    bool armorEquipped = false;
    // ---- Slice 4: texture upload budget (4K originals stay on disk for the cooker) ----
    int maxTextureUploadSize = 4096; // clamped 512..4096; box-downsampled on load (2048 fallback via --max-tex-size)
    bool textureNormalFlipY = true;  // convert OpenGL +Y normal maps to engine tangent basis
    // ---- Slice 4: weather edge / puddle controls ----
    float rainEdgeNoiseStrength = 0.25f;
    float rainEdgeNoiseScale = 0.15f;
    float puddleEdgeSoftness = 0.07f;
    // First-person hand + pickaxe viewmodel overlay (pickaxe tool active).
    bool showViewmodel = true;
    // Allow the quick-bar / hotbar HUD to render inside headless captures.
    bool hudInCapture = false;
    // ---- Shared stereo mixer bus volumes (0..2; 1 = unity), wired to the audio panel ----
    float volumeAmbience = 1.0f;
    float volumeMusic = 1.0f;
    float volumeVoice = 1.0f;
    float volumeEffects = 1.0f;
    // ---- Local Gemma LLM NPC client (OpenAI-compatible chat completions) ----
    bool llmEnabled = true;
    std::string llmEndpoint = "http://127.0.0.1:1234/v1/chat/completions";
    std::string llmModel = "auto"; // Gemma 4 when the server has it
    float llmTemperature = 0.7f;
    int llmMaxTokens = 160;
    int llmTimeoutMs = 30000;
    std::string llmPrompt; // one-shot prompt for CLI / headless capture
    // ---- Step 7: distance LOD chains, layer culling, horizon ring, physics bubble ----
    bool lodEnabled = true;
    float lodDistanceScale = 1.0f;
    float lodFarDistance = 450.0f;
    bool horizonRing = true;
    std::string shoreTexture;    // from the scene; empty = none
    bool physicsBubble = true;
    float physicsBubbleRadius = 80.0f;
    // L15 cell streaming: terrain chunks beyond this distance from the camera are
    // unloaded and re-meshed on approach. 0 keeps every chunk resident.
    float chunkStreamRadius = 0.0f;
    // Step 9: avatar selected in the World Builder before the player spawns.
    std::string playerModel = "knight_templar";
};

class MeshletRenderer {
public:
    MeshletRenderer() = default;
    MeshletRenderer(const MeshletRenderer&) = delete;
    MeshletRenderer& operator=(const MeshletRenderer&) = delete;

    void init(VkDevice device, VmaAllocator allocator, VkQueue queue, uint32_t queueFamily,
              VkPhysicalDevice physicalDevice, VkDescriptorSetLayout bindlessLayout,
              VkDescriptorSet bindlessSet, VkBuffer vertexBuffer, const SceneData& scene,
              VkImage depthImage, VkImageView depthView, VkExtent2D extent,
              VkFormat swapchainFormat, const std::string& shaderDir,
              const std::string& skyPath, const std::string& meshletCachePath);
    void recreateTargets(VkExtent2D extent, VkFormat swapchainFormat,
                         VkImage depthImage, VkImageView depthView);
    void shutdown();

    // Record all Phase 2 passes. The caller must have already transitioned the
    // swapchain image to COLOR_ATTACHMENT_OPTIMAL.
    void recordFrame(VkCommandBuffer cmd, VkImageView swapchainView, VkExtent2D extent);
    // Copies the motion-vector G-buffer to a TRANSFER_DST host buffer (after recordFrame).
    void recordMotionReadback(VkCommandBuffer cmd, VkBuffer dst);
    void printStats();
    void setSettings(const RenderSettings& settings);
    void setOptics(const RenderSettings& settings) { setSettings(settings); }
    void setLighting(const RenderSettings& settings) { setSettings(settings); }
    // Runtime HDRI sky transition. instant=false crossfades over weatherBlendTime
    // seconds; the target decodes + compresses on a worker thread into the
    // inactive slot so at most 2 sky textures stay resident in VRAM.
    bool reloadSky(const std::string& skyPath);
    bool requestSkyTransition(const std::string& skyPath, bool instant = false);
    bool skyMetaForPath(const std::string& skyPath, SkyMeta& out) const;
    const SkyMeta& activeSkyMeta() const { return skySlots_[skyActiveSlot_].meta; }
    float skyBlendWeight() const { return skyBlend_; }
    size_t skyVramBytes() const;
    void setDebugView(int view) { debugView_ = view; }
    // First-person viewmodel (camera-anchored hand/pickaxe overlay pass).
    void setViewmodel(bool visible, const glm::mat4& worldModel, float swing = 0.0f) {
        viewmodelVisible_ = visible;
        viewmodelModel_ = worldModel;
        viewmodelSwing_ = swing;
    }
    // Canonical layout key for the active first-person tool: pickaxe, spade, axe,
    // hammer, sword or unarmed. Used by the caller for per-tool framing.
    const std::string& viewmodelToolKey() const { return viewmodelToolKey_; }
    // Forearm direction in the current tool's local space (the caller converts
    // its camera-space arm pose through the active tool basis so the real sleeve
    // meshes always leave the frame at the bottom corners). Rebuilds the
    // viewmodel once when the direction changes with a tool/framing switch.
    void setViewmodelArmDirs(const glm::vec3& localRight, const glm::vec3& localLeft);
    // Posable hands (hand_rig.h): aims the arms for this frame. Directions are in tool
    // space. Returns false when the current hands are rigid meshes, which use
    // setViewmodelArmDirs instead.
    bool poseViewmodelArms(const glm::vec3& foreRight, const glm::vec3& upperRight,
                           const glm::vec3& foreLeft, const glm::vec3& upperLeft,
                           float leftFree = 0.0f, const glm::mat4& leftFreeLocal = glm::mat4(1.0f));
    // "set" = the hand meshes of the game profile, "character" = the arms of the selected
    // player model including the armour it wears.
    void setViewmodelHandSource(const std::string& source);
    void setNrdCamera(const glm::mat4& view, const glm::mat4& prevView,
                      const glm::mat4& proj, const glm::mat4& prevProj,
                      const glm::vec4& jitterPixels) {
        nrdView_ = view;
        nrdPrevView_ = prevView;
        nrdProj_ = proj;
        nrdPrevProj_ = prevProj;
        nrdJitterPixels_ = jitterPixels;
        nrdCameraValid_ = true;
    }
    void setInstanceGrid(int grid) { instanceGridSize_ = grid; }
    void setHeadlessCapture(bool headless) { headlessCapture_ = headless; }
    // True when the last recorded frame ran DLSS Super Resolution instead of native TAA.
    bool dlssActive() const { return dlssActive_; }
    bool dlssRayReconstructionActive() const { return dlssRrActive_; }
    // DLSS Frame Generation inputs for the last recorded frame. Final layouts
    // at present time: depth = SHADER_READ_ONLY_OPTIMAL, mvec = GENERAL.
    VkImage dlssDepthImage() const { return depthImage_; }
    VkImageView dlssDepthImageView() const { return depthView_; }
    VkFormat dlssDepthFormat() const;
    uint32_t dlssDepthUsage() const;
    VkImage dlssMvecImage() const { return dlssMvecImage_; }
    VkImageView dlssMvecImageView() const { return dlssMvecView_; }
    VkFormat dlssMvecFormat() const;
    uint32_t dlssMvecUsage() const;
    // Frame index the next recordFrame() call will use (Streamline frame token).
    uint32_t frameCounter() const { return frameCounter_; }
    // Internal render extent (may be smaller than the swapchain extent when a
    // DLSS super-resolution preset is active) and the swapchain output extent.
    VkExtent2D currentRenderExtent() const { return renderExtent_; }
    VkExtent2D currentOutputExtent() const { return outputExtent_; }
    // Computes the render extent that createTargets() would use for the given
    // swapchain extent under the current DLSS settings.
    VkExtent2D desiredRenderExtent(VkExtent2D outputExtent) const;
    // Slice 3 hook: reset cached radiance inside a dirty world AABB.
    void invalidateWorldAABB(const glm::vec3& bmin, const glm::vec3& bmax);
    void requestLightHistoryReset(const glm::vec3& center, float radius);
    // Drops temporal history (TAA/DLSS/NRD/volumetrics) quietly: used on fast
    // camera swings so no previous-view trails survive a quick mouse flick.
    void requestTemporalHistoryReset() { lightHistoryResetFrames_ = 2; }
    void spawnDustCloud(const glm::vec3& center, float radius, int count, uint32_t tintKind);
    void updateSandboxFire(float dt);
    void spawnClashSparks(const glm::vec3& position, const glm::vec3& direction, int count = 16);
    void setClashLight(const glm::vec3& position, const glm::vec3& color, float intensity,
        float duration);
    size_t activeDustParticleCount() const { return dustParticles_.size(); }
    void updateDust(float dt);
    void setDeltaTime(float seconds);
    const RenderSettings& settings() const { return settings_; }
    const WeatherState& liveWeather() const { return weatherLive_; }
    float weatherClock() const { return weatherClock_; }
    void updateLensState();
    void setLensMouseDelta(const glm::vec2& delta) { lensRuntime_.mouseDelta = delta; }
    const LensDropRuntimeState& lensRuntime() const { return lensRuntime_; }
    float lensWetness() const { return lensRuntime_.wetness; }
    float lensDropClock() const { return lensRuntime_.dropClock; }
    float lensWinMin() const { return lensRuntime_.winMin; }
    float lensWinMax() const { return lensRuntime_.winMax; }
    float lensDrainY() const { return lensRuntime_.drainY; }
    const glm::vec2& lensShakeVel() const { return lensRuntime_.shakeVel; }
    const glm::vec2& lensShakeOffset() const { return lensRuntime_.shakeOffset; }

    const glm::vec3& boundsMin() const { return boundsMin_; }
    const glm::vec3& boundsMax() const { return boundsMax_; }
    uint32_t instanceCount() const { return instanceCount_; }
    uint32_t meshletCount() const { return static_cast<uint32_t>(meshlets_.size()); }
    uint32_t triangleCount() const { return triangleCount_; }
    bool isSandbox() const { return sandboxActive_; }
    void updateSandboxWorld(float dt, const glm::vec3& cameraPos);
    bool captureSandboxManifest(SceneManifest& out) const;
    bool saveSandboxManifest(const std::string& path);
    bool consumeLoadedManifestEnvironment(RenderSettings& out);
    const AssetRegistry& sandboxAssets() const { return assets_; }
    const SdfWorld& sandboxWorld() const { return sdfWorld_; }
    const SceneManifest& sandboxManifest() const { return activeManifest_; }
    uint32_t sandboxActiveChunkCount() const;
    uint32_t sandboxBodyCount() const { return static_cast<uint32_t>(sandboxBodies_.size()); }

    // ---- Slice 4: interactive hooks (hotkeys / ImGui / live rebuild) ----
    const std::vector<std::pair<std::string, AssetID>>& sandboxPalette() const {
        return sandboxPalette_;
    }
    void requestSandboxRebuild() { sandboxNeedsRebuild_ = true; }
    bool sandboxRebuildPending() const { return sandboxActive_ && sandboxNeedsRebuild_; }
    // Rebuilds the world now if that was asked for. Call it with no swapchain image acquired.
    void rebuildSandboxIfRequested();
    // Hears how far a world build has come: 0..1 and what is being done.
    void setLoadingCallback(std::function<void(float, const char*)> fn) { onLoading_ = std::move(fn); }
    void setPlayerPose(const PlayerPose& pose) { playerPose_ = pose; }
    const PlayerPose& playerPose() const { return playerPose_; }
    // The world on screen was just saved to this file: it is that world now, nothing to load.
    void adoptManifestPath(const std::string& path) { builtManifestPath_ = path; }
    // The dead stay dead in a saved world.
    void setPersonGone(size_t i) { if (i < personGone_.size()) personGone_[i] = true; }
    // What stands in the world, for the game: name, size in the world, whether it is still whole.
    struct Thing {
        uint32_t index = 0;
        uint64_t id = 0;
        const std::string* name = nullptr;
        glm::vec3 lo{0.0f}, hi{0.0f};
        float yaw = 0.0f;
        float scale = 1.0f;
        bool whole = true;
        glm::vec3 middle() const { return 0.5f * (lo + hi); }
    };
    void sandboxThings(const std::function<void(const Thing&)>& see) const;
    bool sandboxThing(uint32_t index, Thing& out) const;
    // Animals of the scene. The game decides where they are and what they do.
    struct AnimalDraw {
        glm::vec3 pos{0.0f};
        float yaw = 0.0f;
        float speed = 0.0f;
        bool eating = false;
        float fall = 0.0f; // 1 = lies on its side
    };
    struct AnimalInfo {
        uint64_t id = 0;
        std::string model;
        glm::vec3 pos{0.0f};
        float yaw = 0.0f;
    };
    std::vector<AnimalInfo> sandboxAnimals() const;
    void setAnimal(uint64_t id, const AnimalDraw& draw);
    // Per-material ray-tracing flags (index = scene material): bit 0 = alpha-cutout,
    // bit 1 = road surface. Call whenever the scene material table is (re)uploaded.
    static constexpr uint8_t kMatRtAlpha = 1u;
    static constexpr uint8_t kMatRtRoad = 2u;
    static constexpr uint8_t kMatRtFoliage = 4u;
    static constexpr uint8_t kMatRtWater = 8u;
    // Names from the model files, by material index (empty for built-in ones). Breaking goes
    // by what was hit: a beam in a house splinters, its plaster flakes, its roof slates crack.
    void setMaterialNames(std::vector<std::string> names);
    // The last tool strike was handled by the breaking code: what came off lies around for real.
    bool sandboxBrokeIntoPieces() const { return brokeIntoPieces_; }
    // Shaking of the ground since the last call (falling trees and walls), 0..1.
    float takeGroundShake() { const float s = groundShake_; groundShake_ = 0.0f; return s; }
    void setMaterialRtFlags(std::vector<uint8_t> flags) {
        materialRtFlags_ = std::move(flags);
        meshRtFlags_.clear();
    }
    // Runtime-imported glTF props (real CC0 models from assets_src/models/).
    // Must be called before init()/buildSandboxGeometry(); each unique model is
    // registered once in the AssetRegistry and owns exactly one shared BLAS.
    void setSandboxImportedModels(std::vector<SandboxImportedModel> models) {
        importedModels_ = std::move(models);
    }
    // The same without plants: for feet, cameras and lines of sight.
    bool sandboxRaycastSolid(const glm::vec3& origin, const glm::vec3& dir, float maxDist, glm::vec3& hitPos,
                             glm::vec3& hitNormal) const;
    bool sandboxRaycast(const glm::vec3& origin, const glm::vec3& dir, float maxDist,
                        glm::vec3& hitPos, glm::vec3& hitNormal) const;
    // Resolved placement candidate: snapped/rotated transform plus overlap and
    // terrain-embed validation used by both the ghost preview and the commit path.
    struct SandboxPlacementPreview {
        bool hasTarget = false;
        bool valid = false;
        std::string reason;
        std::string assetName;
        glm::vec3 position{0.0f};
        glm::vec3 localBoundsMin{0.0f};
        glm::vec3 localBoundsMax{0.0f};
        float yawDeg = 0.0f;
        float pitchDeg = 0.0f;
        float rollDeg = 0.0f;
        float autoYawDeg = 0.0f;
        bool alignedToFace = false;
        int searchRing = 0;
        glm::vec3 basePoint{0.0f};
        glm::mat4 model{1.0f};
        // E21: spline pieces follow the slope, so they skip conform pads.
        bool noConform = false;
    };
    bool sandboxComputePlacement(const std::string& assetName, const glm::vec3& rayOrigin,
                                 const glm::vec3& rayDir, float yawDeg, bool snap,
                                 SandboxPlacementPreview& out, float pitchDeg = 0.0f,
                                 float rollDeg = 0.0f) const;
    bool sandboxPlaceComputed(const SandboxPlacementPreview& preview);
    // Precise placement: ghost/commit preview at an exact world transform
    // (position is the asset pivot; no cursor raycast, snapping or overlap search).
    bool sandboxBuildExactPreview(const std::string& assetName, const glm::vec3& position,
                                  float yawDeg, float pitchDeg, float rollDeg, float scale,
                                  SandboxPlacementPreview& out) const;
    bool sandboxPlaceExact(const std::string& assetName, const glm::vec3& position,
                           float yawDeg, float pitchDeg, float rollDeg, float scale);
    // ---- E20 foliage brush: generated plants grouped into one undo step ----
    // While a foliage edit is open, placements mark bodies foliageGenerated
    // (skipped by manifest capture: only rules and overrides are saved), skip
    // per-body undo and optionally collect into one PlaceBatch undo step.
    void sandboxBeginFoliageEdit(bool recordUndoStep);
    size_t sandboxEndFoliageEdit(const char* label);
    size_t sandboxFoliageGeneratedCount() const;
    bool sandboxBodyIsFoliageGenerated(uint64_t persistentId) const;
    int sandboxDeleteFoliageBodies(const std::vector<uint64_t>& ids);
    // E21: places a whole spline stroke as separate breakable bodies in one undo step.
    int sandboxPlacePreviewBatch(const std::vector<SandboxPlacementPreview>& previews);
    bool sandboxPlaceSelected(const std::string& assetName, const glm::vec3& groundPoint,
                              float yawDeg, bool snap);
    int sandboxPlaceSelectedIndex(const std::string& assetName, const glm::vec3& groundPoint,
                                  float yawDeg, bool snap);
    std::string sandboxBodyAssetName(uint32_t bodyIndex) const;
    bool sandboxConvertBodyToDynamic(uint32_t bodyIndex);
    struct L8AnimationReport {
        bool masterSkeleton = false;
        bool footPlacement = false;
        bool noFloatOrSlide = false;
        bool lookAt = false;
        bool bodyMask = false;
        bool climbPose = false;
        size_t humanoids = 0;
        size_t skeletonJoints = 0;
        float beforeFloat = 0.0f;
        float maxFloat = 0.0f;
        float maxSlide = 0.0f;
        float rawSlide = 0.0f;
        float headYawDeg = 0.0f;
        float headPitchDeg = 0.0f;
        size_t maskedVerts = 0;
        size_t headVerts = 0;
    };
    L8AnimationReport runL8AnimationCheck();
    glm::vec3 liveSunDirection() const;
    // Undo / redo for terrain CSG operations (auto-conform pads, sculpt tools).
    bool sandboxUndoCsg();
    bool sandboxRedoCsg();
    // Unified editor command history (CSG + place + delete + transform).
    bool sandboxUndo();
    bool sandboxRedo();
    bool sandboxRunUndoStress(int count);
    bool sandboxWriteCommandLog(const std::string& path) const;
    size_t sandboxUndoCount() const { return editUndo_.size(); }
    size_t sandboxRedoCount() const { return editRedo_.size(); }
    void sandboxClearRedo() { editRedo_.clear(); }
    std::vector<std::string> sandboxUndoHistory() const;
    bool sandboxUndoToCount(size_t count);
    uint64_t sandboxBodyPersistentId(uint32_t bodyIndex) const;
    int sandboxBodyIndexById(uint64_t id) const { return findBodyIndexByPersistentId(id); }
    bool sandboxBodyIsPiece(uint32_t bodyIndex) const {
        return bodyIndex < sandboxBodies_.size() && (sandboxBodies_[bodyIndex].looseParent != 0 ||
            (sandboxBodies_[bodyIndex].isRubble && sandboxBodies_[bodyIndex].breakSource != kInvalidAssetId));
    }
    bool sandboxSetBodyTransformById(uint64_t id, const glm::mat4& transform,
                                     bool conformTerrain);
    bool sandboxRecordTransform(uint64_t id, const glm::mat4& before, const glm::mat4& after);
    bool sandboxRecordBatchTransform(const std::vector<uint64_t>& ids,
                                     const std::vector<glm::mat4>& before,
                                     const std::vector<glm::mat4>& after);
    int sandboxCreateArray(const std::vector<uint64_t>& ids, const glm::vec3& step, int copies,
                           float arcDeg = 0.0f, float radius = 0.0f);
    size_t sandboxCsgOpCount() const { return sdfWorld_.csgOps().size(); }
    size_t sandboxCsgRedoCount() const { return redoCsgOps_.size(); }
    float sandboxTerrainHeightAt(float x, float z) const;
    // Body picking and transform editing for the 3D Move/Rotate/Scale gizmo.
    int sandboxRaycastBodyIndex(const glm::vec3& origin, const glm::vec3& dir,
                                float maxDist, float* outDistance = nullptr,
                                glm::vec3* outNormal = nullptr) const;
    int sandboxFireProjectile(const glm::vec3& origin, const glm::vec3& dir, float speed,
                              float mass, float maxDistance, bool breakBodies,
                              bool& outStopped, int& outBroken);
    void sandboxRunProjectileTest(int shots, const glm::vec3& origin, const glm::vec3& dir,
                                  float speed, float mass);
    int sandboxFireCannon();
    int sandboxCutGroundPosts();
    int sandboxValidateMaterialProfiles();
    // L6a first fire: ignite the nearest burnable body to pos (returns 1 on success).
    int sandboxIgniteNearest(const glm::vec3& pos, float maxDist = 12.0f);
    // L11c: number of currently burning bodies (drives the fire ambience bed).
    int sandboxBurningBodyCount() const;
    // L6b test helper: advance the fire simulation by `seconds` in 50 ms steps.
    void sandboxStepFireForTest(float seconds);
    bool sandboxGetBodyTransform(uint32_t bodyIndex, glm::mat4& outTransform) const;
    AssetID sandboxBodyAssetId(uint32_t bodyIndex) const;
    bool sandboxSetBodyTransform(uint32_t bodyIndex, const glm::mat4& transform,
                                 bool conformTerrain);
    // Foliage LOD distance audit (script token lodcheck): verifies small plants
    // keep their full draw distance, detail thresholds and RT range.
    struct SandboxLodAudit {
        int floraCount = 0;
        int treeCount = 0;
        int lodFloraCount = 0;
        float minFloraCull = 0.0f;
        float minFloraTlas = 0.0f;
        float minFloraD1 = 0.0f;
        float minFloraD2 = 0.0f;
        bool ok = false;
    };
    SandboxLodAudit sandboxAuditFloraLod() const;
    // Terrain tools (Tab 2) and progressive pickaxe breaking (Tab 3).
    bool sandboxApplyTerrainTool(const glm::vec3& hitPos, const glm::vec3& hitNormal);
    bool sandboxCarveBoxRecorded(const glm::vec3& bmin, const glm::vec3& bmax);
    // E21: spline road dab: shallow ground-following carve plus a terrain layer paint.
    bool sandboxApplySplineRoadDab(const glm::vec3& center, float halfWidth, float depth,
                                   int layer, float strength);
    bool sandboxImportHeightmap(const std::string& pngPath, float minY, float maxY, std::string& error);
    bool sandboxClearHeightmap();
    int sandboxPickaxeAt(const glm::vec3& origin, const glm::vec3& dir, float maxDist);
    // Localized Crack -> Detach -> Collapse entry point. `entity` is obtained
    // from sandboxEntityForBody(); damage is strictly clamped to a tight local
    // radius around hitPos and never shrinks or destabilises far geometry.
    struct ImpactDamageReport {
        int entity = -1;
        int bondsCracked = 0;
        int bondsBroken = 0;
        int chunksDetached = 0;
        int chunksCracked = 0;
        float radius = 0.0f;
    };
    // Real pieces out of whatever stands there: explosions, thrown rocks, heavy weapons.
    bool sandboxBreakAt(size_t bodyIndex, const glm::vec3& hitPos, const glm::vec3& hitNormal,
                        const glm::vec3& dir, float power, float radius);
    // Loose pieces the player can pick up. The item name depends on the material only
    // ("stone_rubble", "wood_scrap", ...). Returns the body index or -1.
    int sandboxFindPiece(const glm::vec3& origin, const glm::vec3& dir, float reach,
                         std::string& item, float& massKg) const;
    // Puts one piece of such an item back into the world.
    bool sandboxDropPiece(const std::string& item, const glm::vec3& position, const glm::vec3& velocity);
    ImpactDamageReport applyImpactDamage(int entity, const glm::vec3& hitPos,
                                         const glm::vec3& hitNormal, float force);
    int sandboxEntityForBody(uint32_t bodyIndex) const;
    int sandboxDestructEntityCount() const { return static_cast<int>(destructGraphs_.size()); }
    int sandboxDestructBondCount(int entity) const;
    // Physics ball (sphere rigid body with CCD) routed through applyImpactDamage.
    int sandboxSpawnPhysicsBall(const glm::vec3& origin, const glm::vec3& dir, float speed,
                                float mass, float radius);
    int sandboxPhysicsBallCount() const { return static_cast<int>(physicsBalls_.size()); }
    // Deterministic in-engine destruction self-check (locality, rips, collapse).
    bool sandboxRunDestructionTest();
    int sandboxBodyHealth(uint32_t bodyIndex) const;
    // Editor-mode delete of placed objects (undoable) + rubble pool statistics.
    bool sandboxDeleteBody(uint32_t bodyIndex, bool recordUndo = true);
    bool sandboxDeleteBodyByPersistentId(uint64_t id, bool recordUndo = true);
    int sandboxFindBodyIndex(uint64_t id) const;
    bool sandboxUndoDeleteBody();
    bool sandboxSetBodyName(uint32_t bodyIndex, const std::string& name);
    std::string sandboxBodyName(uint32_t bodyIndex) const;
    bool sandboxSetBodyLocked(uint32_t bodyIndex, bool locked);
    bool sandboxBodyLocked(uint32_t bodyIndex) const;
    bool sandboxSetBodyGroup(uint32_t bodyIndex, const std::string& group);
    std::string sandboxBodyGroup(uint32_t bodyIndex) const;
    int sandboxSetBodiesGroup(const std::vector<uint64_t>& ids, const std::string& group);
    bool sandboxMakePrefab(uint32_t bodyIndex);
    int sandboxPlacePrefabCopy(uint32_t bodyIndex);
    bool sandboxReplaceBodyAsset(uint32_t bodyIndex, AssetID assetId);
    uint64_t sandboxPrefabSourceId(uint32_t bodyIndex) const;
    int sandboxPrefabCopyCount(uint64_t rootId) const;
    bool sandboxSetBodyMaterialOverride(uint32_t bodyIndex, int materialId);
    int sandboxBodyMaterialOverride(uint32_t bodyIndex) const;
    // E13 fracture editor: per-body chunk layout settings (material profile
    // override, density multiplier, seed) recooked in place without breaking.
    struct SandboxFractureSettings {
        int materialOverride = -1; // BreakMaterial value, -1 = classify from asset
        float density = 1.0f;      // chunk density multiplier (1.0 = material default)
        uint32_t seed = 0;         // 0 = per-break random seed
        uint64_t lockBits = 0;     // painted cells that survive the break (anchored chunks)
        std::vector<uint8_t> strong; // per-cell 1 = stronger chunk (2x mass, low kick)
        std::vector<uint8_t> dense;  // per-cell 1 = dense chunk (cell splits in two)
    };
    struct SandboxFracturePreview {
        bool valid = false;
        int material = 0;
        const char* profileName = "";
        int gridX = 0;
        int gridY = 0;
        int gridZ = 0;
        int inside = 0;
        int maxChunks = 0;
        int pieces = 0;
        int locked = 0;
        int strong = 0;
        int dense = 0;
        float chunkMass = 0.0f;
    };
    bool sandboxBodyFractureSettings(uint32_t bodyIndex, SandboxFractureSettings& out) const;
    bool sandboxSetBodyFractureSettings(uint32_t bodyIndex, const SandboxFractureSettings& settings);
    SandboxFracturePreview sandboxPreviewFracture(uint32_t bodyIndex) const;
    SandboxFracturePreview sandboxPreviewFractureSettings(uint32_t bodyIndex, int materialOverride,
                                                          float density) const;
    bool sandboxSetFractureCell(uint32_t bodyIndex, int cellIndex, int mode);
    bool sandboxClearFracturePaint(uint32_t bodyIndex);
    // materialOverride -999 and density <= 0 use the body's stored fracture settings;
    // callers pass the Inspector pick values so the 3D boxes match the live preview.
    int sandboxSetFractureBoxesPreview(uint32_t bodyIndex, bool on, int materialOverride = -999,
                                       float density = -1.0f);
    int sandboxClearFractureBoxesPreview();
    int sandboxFractureGhostCount() const;
    int sandboxPlaceWaterPlane(const glm::vec3& center);
    int sandboxWaterPlaneCount() const;
    // L16c flooding: move every placed water plane (asset 3103) to the flood
    // surface height without touching undo history; returns the number of planes.
    int sandboxSetWaterPlaneLevel(float level);
    // E21 manual decals: alpha-tested tiled patch bodies owned by the body they
    // sit on (or the terrain sentinel); tiles split across fracture chunks.
    int sandboxPlaceDecal(const glm::vec3& origin, const glm::vec3& dir, float maxDist, int type,
                          float size, float yawDeg, float wrap);
    int sandboxClearDecals();
    int sandboxDecalTileCount() const;
    int sandboxDecalPlacementCount() const;
    uint64_t sandboxBodyDecalOwner(uint32_t bodyIndex) const;
    uint64_t sandboxBodyDecalPlacement(uint32_t bodyIndex) const;
    glm::vec3 sandboxBodyDecalStartPos(uint32_t bodyIndex) const;
    // E22 fidelity reference props: grey card, chrome ball and colour chart placed
    // as anchored unbreakable bodies (assets 3200..3202, materials 32..34).
    int sandboxPlaceFidelityProps(const glm::vec3& basePos, float yawDeg);
    int sandboxFidelityPropCount() const;
    // World-space luminous origin and spot axis (body local -Z) for spot metering.
    bool sandboxBodyLightPose(uint32_t bodyIndex, glm::vec3& outOrigin,
                              glm::vec3& outAxis) const;
    bool horseSkinAudit(int& jointsOut, int& maxJointOut, float& motionOut, bool& trackedOut) const;
    // Directionality/grounding audit for the mounted pair: hoof contact, saddle
    // pelvis projection, rider/horse forward agreement and active tool socket.
    struct MountAudit {
        bool horseValid = false;
        bool riderValid = false;
        float hoofMinY = 0.0f;
        float terrainY = 0.0f;
        float hoofGap = 0.0f;
        float horseBackY = 0.0f;
        float riderPelvisY = 0.0f;
        float pelvisGap = 0.0f;
        float riderScale = 0.0f;
        float riderHeight = 0.0f;
        float horseHeight = 0.0f;
        float riderForwardDot = 0.0f;
        int activeToolBody = -1;
        float toolToHand = 0.0f;
        glm::vec3 toolWorld{0.0f};
        glm::vec3 handWorld{0.0f};
    };
    bool mountAudit(MountAudit& out) const;
    struct SandboxLightParams {
        int type = 0; // 0 point, 1 spot, 2 fire
        float lumens = 0.0f;
        float kelvin = 0.0f;
        float radius = 0.0f;
        float coneDeg = 35.0f;
        float flicker = -1.0f;
        bool castShadow = true;
        int iesProfile = 0; // 1..8 = loaded IES web slot, 0 = none
    };
    bool sandboxBodyLightParams(uint32_t bodyIndex, SandboxLightParams& out) const;
    bool sandboxSetBodyLightParams(uint32_t bodyIndex, const SandboxLightParams& params);
    // IES photometric web library (E12): loaded once at startup, uploaded to the
    // GPU table bound with the point light block.
    void setIesProfiles(const std::vector<ies::Profile>& profiles);
    int sandboxIesProfileCount() const;
    std::string sandboxIesProfileName(int slot) const;
    int sandboxLastLightBodyIndex() const;
    int sandboxPointLightActiveCount() const { return static_cast<int>(pointLightActiveCount_); }
    // Phase 3 reuse: duplicate a body beside itself (first free offset) as an undoable Place.
    int sandboxDuplicateBody(uint32_t bodyIndex);
    bool sandboxRepairBody(uint32_t bodyIndex);
    struct SandboxStructureReport {
        uint32_t anchored = 0;
        uint32_t supported = 0;
        uint32_t pending = 0;
        std::vector<uint32_t> unsupportedBodyIndices;
        std::vector<std::string> unsupportedNames;
    };
    SandboxStructureReport sandboxStructureReport() const;
    size_t sandboxRubbleCount() const;
    bool sandboxSetBodyLight(uint32_t bodyIndex, bool on);
    bool sandboxBodyLightOn(uint32_t bodyIndex) const;
    int sandboxApplyImpulseAt(const glm::vec3& center, float radius, float strength);
    // L9c pinning and carrying: body mass queries, kinematic carry/throw and
    // overhead rubble load detection for trapping the character.
    bool sandboxBodyAnchored(uint32_t bodyIndex) const;
    float sandboxBodyMass(uint32_t bodyIndex) const;
    // World-space centre and a horizontal half-extent radius for a body (used by combat).
    bool sandboxBodyBounds(uint32_t bodyIndex, glm::vec3& outCenter, float& outRadius) const;
    // Local-space AABB of a body's mesh (recentred bounds); used for door hinge placement.
    bool sandboxBodyLocalBounds(uint32_t bodyIndex, glm::vec3& outMin, glm::vec3& outMax) const;
    bool sandboxCarryBodyTo(uint32_t bodyIndex, const glm::vec3& holdPos,
                            const glm::vec3& linearVelocity);
    bool sandboxDropBody(uint32_t bodyIndex);
    bool sandboxThrowBody(uint32_t bodyIndex, const glm::vec3& velocity,
                          const glm::vec3& angularVelocity);
    float sandboxOverheadLoadAt(const glm::vec3& footPos, float radius,
                                int ignoreBodyIndex = -1) const;
    int sandboxPushOffLoadAt(const glm::vec3& footPos, float radius, float strength);
    // Step 4: procedural skinned NPC + dynamic navigation grid.
    bool npcMoveTo(const glm::vec3& worldPos, bool run = false);
    void npcStop();
    void npcSpeak(float seconds = 3.0f);
    void npcReact(const std::string& clip = "react", float seconds = 1.2f);
    glm::vec3 npcPosition() const { return npcPos_; }
    float npcYaw() const { return npcYaw_; }
    // P5-2: square the NPC up toward a point (instant skips the per-frame smoothing).
    void npcFaceToward(const glm::vec3& worldPos, bool instant = false) {
        const float dx = worldPos.x - npcPos_.x;
        const float dz = worldPos.z - npcPos_.z;
        if (dx * dx + dz * dz < 1e-6f) return;
        npcYawTarget_ = std::atan2(dx, dz);
        if (instant) npcYaw_ = npcYawTarget_;
    }
    bool npcActive() const { return npcActive_; }
    void npcRebuildNav();
    size_t npcPathCount() const { return npcPath_.size(); }
    uint64_t npcNavRebuilds() const { return navGrid_.rebuildCount(); }
    struct NpcNavStats {
        float span = 0.0f;
        int dim = 0;
        int tileCells = 0;
        int tiles = 0;
        int dirtyTiles = 0;
        int lastRebuiltTiles = 0;
        size_t walkable = 0;
        size_t obstacles = 0;
        uint64_t rebuilds = 0;
        uint64_t tileRebuilds = 0;
    };
    NpcNavStats npcNavStats() const;
    // Plans a route without moving the NPC (tile rebuild + A* + obstacles).
    bool npcPlanRoute(const glm::vec3& worldPos, std::vector<glm::vec3>& out);
    // Distance the NPC has travelled from its first navigation origin.
    float npcNavDistance() const;
    // Step 11: rigged glTF actors (animals + MakeHuman characters).
    void setPlayerModel(std::string name) { pendingPlayerModel_ = std::move(name); }
    // Character creation: modular parts (dwarf hair/beard/armor pieces) that hang
    // off the player avatar's rig. `itemIds` is the complete set of part item ids
    // that should render; every other registered part of the same character is
    // parked underground. Safe to call any time (live toggle + next world build).
    void setPlayerPartsVisible(std::vector<std::string> itemIds);
    // Items the player can wear. One without a modelled part for the current character is
    // formed from that character's own mesh (worn_armor.h). Applies at the next world build.
    void setWornArmor(std::vector<std::string> itemIds, const worn::Materials& materials) {
        wornArmorItems_ = std::move(itemIds);
        wornMaterials_ = materials;
    }
    bool playerPartVisible(const std::string& itemId) const;
    std::vector<std::string> playerPartItems() const;
    // True when the player's current skinned model has registered parts (dwarf).
    bool playerHasParts() const;
    void setViewmodelArmMaterial(uint32_t index) { viewmodelArmMaterialIndex_ = index; }
    void setViewmodelSleeveMaterial(uint32_t index) { viewmodelSleeveMaterialIndex_ = index; }
    void setWaterfallMaterial(uint32_t index) { waterfallMaterial_ = index; }
    void setViewmodelSkinMaterial(uint32_t index) { viewmodelSkinMaterialIndex_ = index; }
    // Game hand assets (resolved from the game profile; empty = engine defaults).
    void setGameHandAssets(std::string bareRight, std::string bareLeft, float bareScale,
                           std::string gloveMesh, std::string sleeveRight,
                           std::string sleeveLeft);
    void setPlayerArmorEquipped(bool equipped);
    bool playerArmorEquipped() const { return playerArmorEquipped_; }
    void setViewmodelBareRollDeg(float deg) { gameBareRollDeg_ = deg; }
    // Drives the renderer-owned player avatar (position, heading, locomotion state).
    void setPlayerState(const glm::vec3& footPos, float yaw, float speed, bool grounded);
    // Parks/restores the player avatar (hidden in first-person so the camera never
    // sits inside its own head).
    void setPlayerHidden(bool hidden) { playerHidden_ = hidden; }
    void setLightHandlesHidden(bool hidden) { lightHandlesHidden_ = hidden; }
    bool sandboxPlayerHidden() const { return playerHidden_; }
    void setPlayerSwordEquipped(bool equipped);
    // The game's weapons and shields; set before the world is built. The first model of each that is
    // installed is used, whatever way round and size it was made.
    void setGameWeapons(std::vector<weapon::Decl> weapons) { weaponDecls_ = std::move(weapons); }
    void setPlayerWeapon(const std::string& item);
    void setPlayerShieldItem(const std::string& item);
    bool playerSwordEquipped() const;
    // The shield is its own item. "view" places it in front of a first-person camera; null leaves it on the arm.
    void setPlayerShield(bool equipped, const glm::mat4* view);
    // One spadeful out of the ground, or put back.
    bool sandboxDigScoop(const glm::vec3& at, float radius, bool putBack);
    // Dark, loose soil.
    void sandboxTillSoil(const glm::vec3& at, float radius);
    float sandboxAssetHeight(const std::string& name) const;
    bool sandboxNamedBodyNear(const glm::vec3& at, float radius, const std::string& part) const;
    void setPlayerCrouching(bool crouching) { playerCrouching_ = crouching; }
    // What the body is doing this frame (crouch, reach, roll, swing); the renderer adds the
    // tool and lays it over whatever the character is playing.
    void setPlayerBody(const motion::Body& body) { playerBody_ = body; }
    // The people of the scene. Who is drawn where is set every frame by the game.
    struct ActorDraw {
        glm::vec3 pos{0.0f};
        float yaw = 0.0f;
        float speed = 0.0f;
        motion::Body body;
        bool blade = false;
        bool shield = false;
        float fall = 0.0f;    // 0 on its feet .. 1 lying down
        float fallYaw = 0.0f; // the way it went down
    };
    const std::vector<PersonDecl>& people() const { return people_; }
    // Characters and what they carry: not things that stand in the world.
    bool sandboxBodyIsActor(uint32_t i) const { return i < sandboxBodies_.size() && sandboxBodies_[i].runtimeActor; }
    bool hasActor(size_t i) const { return i < actorInstance_.size() && actorInstance_[i]; }
    void setActor(size_t i, const ActorDraw& draw);
    // How hard the player strikes (strength, skill, tiredness); 1 = an ordinary person.
    void setStrikePower(float power) { strikePower_ = power; }
    int takeLastBreakMaterial() { return std::exchange(lastBreakMaterial_, -1); } // BreakMaterial, -1 = nothing hit
    float playerModelHeight() const;
    void setPlayerClimbing(bool climbing) { playerClimbing_ = climbing; }
    void setPlayerMounted(bool mounted) { playerMounted_ = mounted; }
    bool playerMounted() const { return playerMounted_; }
    bool playerPlayClip(const std::string& key, bool loop);
    void setPlayerBlocking(bool blocking) { playerBlocking_ = blocking; }
    void setPlayerPoseLock(bool locked) { playerActionTimer_ = locked ? 1e9f : 0.0f; }
    bool horseAvailable() const { return horseSkinnedIndex_ >= 0 && horseBodyIndex_ < sandboxBodies_.size(); }
    glm::vec3 horsePosition() const { return horsePos_; }
    glm::vec3 playerFootPosition() const { return playerFootPos_; }
    float horseYaw() const { return horseYaw_; }
    void setHorseState(const glm::vec3& pos, float yaw, float speed, float pitch = 0.0f,
                       bool airborne = false);
    size_t skinnedInstanceCount() const { return skinnedInstances_.size(); }
    size_t riggedModelCount() const { return skinnedModels_.size(); }
    bool npcStartScenario(const std::string& name);
    bool npcPlayClip(const std::string& key, bool loop = false);
    bool npcSwordEquipped() const;
    void npcSetSword(bool equipped);
    size_t npcClipCount() const;
    int npcRiggedModelIndex() const { return npcSkinnedIndex_ >= 0 &&
        npcSkinnedIndex_ < static_cast<int>(skinnedInstances_.size())
        ? skinnedInstances_[static_cast<size_t>(npcSkinnedIndex_)].modelIndex : -1; }
    // BFS structural connectivity pass: converts every anchored piece that is
    // no longer connected to a foundation/terrain support into a dynamic Jolt
    // body (gravityFactor 1.0, activated) so it falls, and wakes dynamic bodies
    // within `radius` of the impact centre.
    int sandboxApplyStructuralCollapse(const glm::vec3& impactCenter, float radius);
    bool sandboxStepCharacter(const glm::vec3& footPos, bool resetPosition, float dt,
                              const glm::vec3& desiredVel, float jumpSpeed,
                              bool& outGrounded, glm::vec3& outFootPos);
    void sandboxResetCharacter();
    void scriptedCollapseKeep();
    size_t sandboxAnchoredCount() const;
    size_t sandboxDynamicCount() const;
    struct PerfSnapshot {
        double cpuMeshMs = 0.0;
        double cpuPhysicsMs = 0.0;
        double cpuMeshShapeMs = 0.0;
        double cpuBlasMs = 0.0;
        double cpuTlasMs = 0.0;
        double gpuTotalMs = 0.0;
        double gpuCullMs = 0.0;
        double gpuVisibilityMs = 0.0;
        double gpuResolveMs = 0.0;
        double gpuGiMs = 0.0;
        double gpuDenoiseMs = 0.0;
        double gpuVolumetricMs = 0.0;
        double gpuExposureMs = 0.0;
        double gpuTaaMs = 0.0;
        double gpuTonemapMs = 0.0;
        double gpuHizMs = 0.0;
        double gpuRainDepthMs = 0.0;
        uint64_t frames = 0;
        double lastExposure = 1.0;
        double lastAvgLuminance = 0.0;
        double lensWetness = 0.0;
        double camExposed = 1.0;
    };
    PerfSnapshot perfSnapshot() const;
    struct RtBudget {
        uint32_t blasCount = 0;
        uint32_t tlasInstances = 0;
        double vramMiB = 0.0;
    };
    RtBudget rtBudget() const;

private:
    struct GpuMeshletCpu {
        glm::vec4 centerRadius;
        uint32_t triangleStart = 0;
        uint32_t triangleCount = 0;
        uint32_t materialIndex = 0;
    };

    struct SandboxChunkRender {
        MeshHandle meshHandle = kInvalidMeshHandle;
        AssetID assetId = kInvalidAssetId;
        bool hasMesh = false;
        bool streamedOut = false; // unloaded by the distance cell streamer
        uint32_t streamExpectedTris = 0; // tris before the cell was streamed out
        bool streamReload = false; // next mesh result is a stream reload (verify tris)
        glm::vec3 bmin{0.0f};
        glm::vec3 bmax{0.0f};
        uint32_t meshletIndex = 0;
        uint32_t triangleStart = 0;
        uint32_t triangleCount = 0;
        uint32_t renderInstanceIndex = 0;
        uint32_t residentRevision = 0; // mesh revision currently in the render buffers
    };

    struct SandboxBody {
        uint64_t persistentId = 0;
        AssetID assetId = kInvalidAssetId;
        MeshHandle mesh = kInvalidMeshHandle;
        uint32_t blasKey = 0;
        uint32_t renderInstanceIndex = 0;
        uint32_t meshletIndex = 0;
        uint32_t triangleBase = 0;
        uint32_t materialIndex = 0;
        int materialOverrideId = -1;
        int fractureMaterial = -1;
        float fractureDensity = 1.0f;
        uint32_t fractureSeed = 0;
        uint64_t fractureLockBits = 0;
        std::vector<uint8_t> fractureStrong;
        std::vector<uint8_t> fractureDense;
        bool fracturePreviewGhost = false; // E13 on-screen chunk preview body (never saved)
        bool hiddenByFracturePreview = false; // source body hidden while its chunks are shown
        // Set while building the instance list. The per-frame instance refresh must emit
        // exactly the same bodies in the same order, or every later index is shifted.
        bool inInstanceList = false;
        int health = -1;
        std::string customName;
        std::string group;
        uint64_t prefabSourceId = 0;
        bool locked = false;
        glm::mat4 current{1.0f};
        glm::mat4 previous{1.0f};
        glm::vec3 linearVelocity{0.0f};
        glm::vec3 angularVelocity{0.0f};
        bool awake = true;
        bool sleeping = false;
        bool anchored = false;
        int physicsIndex = -1;
        int staticIndex = -1;
        glm::vec3 halfExtents{0.5f};
        // Distance LOD / layer culling state (filled by rebuildSandboxRenderGeometry).
        uint32_t lodInstanceCount = 1;
        uint32_t lodMeshletStart[3] = {0u, 0u, 0u};
        uint32_t lodTriangleBase[3] = {0u, 0u, 0u};
        uint32_t lodBlasKey[3] = {0u, 0u, 0u}; // LOD proxy BLAS keys (LOD2 used in TLAS beyond 60 m)
        glm::vec4 lodParams{0.0f, 0.0f, 0.0f, 3.0f}; // x=d1 y=d2 z=cull w=lodLevel(3 none)
        float drawCullDistance = 0.0f;
        float tlasCullDistance = 0.0f;
        bool noTlas = false; // dynamic skinned NPC: excluded from ray-tracing TLAS
        bool runtimeActor = false; // auto-spawned showcase actor: respawned on rebuild, not saved
        bool foliageGenerated = false; // E20 brush plant: recreated from foliage rules, not saved
        bool roadGenerated = false; // draped road ribbon: recreated from SceneManifest::roads
        // E21 manual decal tile: owner persistent id (0 = not a decal; kDecalWorldOwner
        // = terrain/static), owner-local transform, placement group and size.
        uint64_t decalOwnerPid = 0;
        glm::mat4 decalLocal{1.0f};
        uint64_t decalPlacementId = 0;
        float decalSize = 0.0f;
        glm::vec3 decalStartPos{0.0f};
        int lightType = 0; // 0 point, 1 spot, 2 fire
        float lightLumens = 0.0f;
        float lightKelvin = 0.0f;
        float lightRadius = 0.0f;
        float lightConeDeg = 35.0f;
        float lightFlicker = -1.0f;
        bool lightCastShadow = true;
        int lightIesProfile = 0; // IES web slot (1..8), 0 = none
        // Destruction state: crack overlay damage (0..1), light extinguish,
        // rubble pool membership (FIFO eviction by rubbleSeq).
        float damage = 0.0f;
        bool lightExtinguished = false;
        bool isRubble = false;
        uint64_t rubbleSeq = 0;
        float rubbleRestTime = 0.0f;
        float prevLinearVelY = 0.0f;
        // Load solver: unsupported piece waiting its turn to fail.
        bool pendingCollapse = false;
        float collapseDelay = 0.0f;
        // Repair tool: intact transform saved at first damage.
        glm::mat4 intactTransform{1.0f};
        bool hasIntactTransform = false;
        // L6a first fire state: burning timers, fuel and char progress.
        bool burning = false;
        float burnTime = 0.0f;
        float burnFuel = 1.0f;
        float burnChar = 0.0f;
        int burnNextMilestone = 1;
        // Localized destruction graph membership + physics ball marker.
        int destructEntity = -1;
        int destructChunk = -1;
        bool impactBall = false;
        float impactBallRadius = 0.1f;
        // Persisted localized-destruction bond state loaded from a scene manifest
        // (consumed once by restoreDestructionState after the graph is rebuilt).
        std::string destructBonds;
        // Broken bodies (breakage.cpp). The mesh is private to the body; asset + recipe
        // rebuild it, so that is what gets saved.
        AssetID missingAsset = kInvalidAssetId; // stands in for a model that is not installed
        AssetID breakSource = kInvalidAssetId; // the asset it was before it broke
        std::string breakRecipe;
        float breakVolume = 0.0f;   // world m3, for mass and for what a piece yields
        uint64_t looseParent = 0;   // cracked free but still sitting in the hole
        uint32_t looseGroup = 0;    // pieces of one bite
        float looseTimer = -1.0f;   // falls out by itself when it runs down (<0 = holds)
    };

    struct SandboxMeshLodSet {
        MeshHandle base = kInvalidMeshHandle;
        MeshHandle mesh[3] = {kInvalidMeshHandle, kInvalidMeshHandle, kInvalidMeshHandle};
    };

    void buildSceneGeometry(const SceneData& scene);
    void buildSandboxGeometry(const SceneData& scene);
    void createCommonBuffers();
    void destroySandboxResources();
    void rebuildSandboxRenderGeometry();
    void updateSandboxInstancesAndTlas();
    void syncDecalBodies();
    void reattachDecalsAfterBreak(uint64_t ownerPid, size_t firstNewBody);
    void onChunkDirty(const glm::vec3& bmin, const glm::vec3& bmax);
    void processSandboxDirtyChunks();
    void streamSandboxChunks(const glm::vec3& cameraPos);

    // Placement solver helpers (OBB overlap + terrain clearance + support).
    struct PlacementObb {
        glm::vec3 center{0.0f};
        glm::vec3 axes[3]{};
        glm::vec3 half{0.0f};
    };
    static PlacementObb placementObbFromTransform(const glm::mat4& m, const glm::vec3& localMin,
                                                  const glm::vec3& localMax);
    static bool placementObbOverlap(const PlacementObb& a, const PlacementObb& b, float eps);
    bool placementOverlapsBodies(const PlacementObb& cand, float eps) const;
    bool placementEmbeddedInTerrain(const PlacementObb& cand, float clearance) const;
    bool resolvePaletteAsset(const std::string& assetName, AssetID& aid,
                             const AssetRecord*& rec, const MeshAsset*& mesh) const;
    bool sandboxMakeBodyDynamic(uint32_t bodyIndex);
    bool computePlacementAt(const std::string& assetName, const glm::vec3& aimPoint,
                            const glm::vec3& aimNormal, bool hasAimNormal, float yawDeg,
                            bool snap, SandboxPlacementPreview& out, float pitchDeg = 0.0f,
                            float rollDeg = 0.0f, int hitBodyIndex = -1) const;
    std::vector<CsgOp> redoCsgOps_;
    size_t csgUndoFloor_ = 0;
    bool pieceConformsToTerrain(const AssetRecord& rec) const;
    bool applyConformPad(const glm::mat4& model, const glm::vec3& localMin,
                         const glm::vec3& localMax);
    bool applyCsgOpRecorded(const CsgOp& op);
    void writeBufferImmediate(VkBuffer dst, const void* data, VkDeviceSize bytes);
    void writeMappedBuffer(VkBuffer buffer, VmaAllocation allocation, void* mapped,
                           const void* data, VkDeviceSize bytes);
    void createBuffers();
    void destroyBuffers();
    void uploadBuffer(const void* data, VkDeviceSize size, VkBufferUsageFlags usage,
                      VkBuffer& buffer, VmaAllocation& allocation);
    void createEmptyBuffer(VkDeviceSize size, VkBufferUsageFlags usage,
                           VkBuffer& buffer, VmaAllocation& allocation,
                           VmaAllocationInfo* outInfo = nullptr, VmaAllocationCreateFlags flags = 0);

    // ---- Step 10: dual-slot HDRI sky (at most 2 resident textures) ----
    struct SkySlot {
        VkImage equirectImage = VK_NULL_HANDLE;
        VmaAllocation equirectAllocation = VK_NULL_HANDLE;
        VkImageView equirectView = VK_NULL_HANDLE;
        VkImage envCubeImage = VK_NULL_HANDLE;
        VmaAllocation envCubeAllocation = VK_NULL_HANDLE;
        VkImageView envCubeView = VK_NULL_HANDLE;
        VkImage irradianceImage = VK_NULL_HANDLE;
        VmaAllocation irradianceAllocation = VK_NULL_HANDLE;
        VkImageView irradianceView = VK_NULL_HANDLE;
        VkImage prefilterCubeImage = VK_NULL_HANDLE;
        VmaAllocation prefilterCubeAllocation = VK_NULL_HANDLE;
        VkImageView prefilterCubeView = VK_NULL_HANDLE;
        std::vector<VkImageView> envFaceViews;
        std::vector<VkImageView> irradianceFaceViews;
        std::vector<VkImageView> prefilterFaceViews;
        VkDescriptorSet iblDescriptorSet = VK_NULL_HANDLE;
        std::string path;
        SkyMeta meta;
        uint32_t equirectWidth = 0;
        uint32_t equirectHeight = 0;
        size_t vramBytes = 0;
        bool valid = false;
    };

    void createSetLayout();
    void createTargets(VkExtent2D extent, VkFormat swapchainFormat);
    void destroyTargets();
    void createDescriptorSet();
    void createPipelines();
    void destroyPipelines();

    void createIblResources(const std::string& skyPath);
    void createIblShared();
    // Editor / destruction helpers.
    struct DeletedBodyRecord {
        AssetID assetId = kInvalidAssetId;
        glm::mat4 transform{1.0f};
        bool anchored = true;
        bool lightExtinguished = false;
        std::string name;
    };
    std::vector<DeletedBodyRecord> deletedBodies_;
    uint64_t rubbleSeqCounter_ = 0;
    void removeSandboxBodyAt(size_t index);
    SandboxBody makeSandboxBody(const AssetRecord& rec, const MeshAsset& mesh,
                                const glm::mat4& model, bool anchored, bool startAsleep);
    void trimRubblePool();
    void formWornArmor(int modelIndex);
    std::vector<PersonDecl> people_;
    std::vector<ActorDraw> actors_;
    std::vector<bool> actorInstance_;
    std::vector<bool> personGone_;
    void spawnPeople();
    int crowdModel(int modelIndex);
    void remapBodyIndex(size_t from, size_t to);
    std::vector<std::string> wornArmorItems_;
    worn::Materials wornMaterials_{};
    uint32_t waterfallMaterial_ = 0;
    // ---- Breaking (breakage.cpp) ----
    struct BreakJob;
    struct BreakSpot {
        uint64_t body = 0;
        glm::vec3 local{0.0f};
        float wear = 0.0f; // 1 = falls apart
    };
    // One blow with "power" (1 = pickaxe). Returns how many more it takes, 0 = came apart,
    // -1 = this body does not break into pieces.
    int breakHit(size_t bodyIndex, const glm::vec3& hitPos, const glm::vec3& hitNormal,
                 const glm::vec3& dir, float power, float radius);
    void startBite(size_t bodyIndex, const glm::vec3& hitPos, const glm::vec3& hitNormal,
                   const glm::vec3& dir, float radius, float power, bool loosenOnly);
    void updateBreaking(float dt);
    void finishBreakJob(BreakJob& job);
    void releasePiece(size_t bodyIndex, const glm::vec3& velocity, float delay);
    void dropLooseGroup(uint32_t group, const glm::vec3& around, float radius, const glm::vec3& push, bool all = true);
    AssetID makeBrokenAsset(const AssetRecord& like, fracture::MeshPart&& mesh, uint32_t materialIndex,
                            const std::shared_ptr<void>& staticShape, AssetID reuse);
    void freeBrokenAsset(const SandboxBody& body);
    float brokenPieceMass(const SandboxBody& body) const;
    bool applyBreakRecipe(SandboxBody& body, const std::string& recipe);
    std::vector<std::shared_ptr<BreakJob>> breakJobs_;
    std::vector<BreakSpot> breakSpots_;
    // Felled trees on their way down: the crash comes when they land.
    struct FallingTree {
        uint64_t body = 0;
        float age = 0.0f;
        float lastSpeed = 0.0f;
        float length = 1.0f;
        glm::vec3 hinge{0.0f}; // where it was cut, on the side it falls to
        glm::vec3 toward{0.0f, 0.0f, 1.0f};
        float turn = 0.0f;     // rad/s about the hinge
        glm::vec3 last{0.0f};
    };
    std::vector<FallingTree> fallingTrees_;
    std::vector<DressingDecl> pendingActors_; // animals named in the dressing list
    std::function<void(float, const char*)> onLoading_;
    void loading(float progress, const char* step) const { if (onLoading_) onLoading_(progress, step); }
    bool sceneLoading_ = false; // buffers are sized and filled once everything is placed
    float groundShake_ = 0.0f;
    bool playerShield_ = false;
    bool playerShieldInView_ = false;
    bool brokeIntoPieces_ = false;
    std::vector<uint8_t> thinMaterials_; // by material index: leaves and cloth
    int chopTree(size_t bodyIndex, const glm::vec3& hitPos, const glm::vec3& dir, float power, float radius);
    void fellTree(size_t bodyIndex, const glm::vec3& at, const glm::vec3& dir, float trunkRadius);
    // Ground or road under a blow; roadMaterial < 0 = bare ground. Same results as breakHit.
    int breakGround(const glm::vec3& hitPos, const glm::vec3& hitNormal, const glm::vec3& dir, float power,
                    int roadMaterial);
    void loosenFurther(uint32_t group, const glm::vec3& around, const glm::vec3& dir, float worn);
    struct LooseGroup {
        uint32_t id = 0;
        float left = 0.0f;  // blows its pieces still hold
        float whole = 0.0f;
    };
    std::vector<LooseGroup> looseGroups_;
    struct GroundSpot {
        glm::vec3 pos{0.0f};
        float wear = 0.0f;
    };
    std::vector<GroundSpot> groundSpots_;
    float pendingHold_ = 0.0f;
    int lastBreakMaterial_ = -1;
    float strikePower_ = 1.0f;
    AssetID groundPlateAssetId_ = kInvalidAssetId;
    AssetID roadPlateAssetId_ = kInvalidAssetId;
    std::vector<std::string> materialNames_;
    int breakMaterialAt(const SandboxBody& body, const glm::vec3& hitPos) const;
    std::vector<AssetID> freeBrokenAssets_;
    uint32_t nextLooseGroup_ = 1;
    void spawnDebrisChips(const glm::vec3& position, const glm::vec3& dir, int count, float scale);
    void spawnDebrisStress(int awakeCount, int asleepCount);
    void spawnFractureChips(const glm::vec3& position, const glm::vec3& dir, int count,
        float scale, uint32_t materialIndex);
    // ---- Localized Crack -> Detach -> Collapse pipeline ----
    std::vector<destruction::Graph> destructGraphs_;
    std::vector<std::string> destructGraphNames_;
    std::vector<std::vector<glm::mat4>> destructGraphRest_; // rest transforms per chunk
    std::vector<char> destructGraphDynamic_; // already-dynamic sets (shards): no anchor BFS
    std::vector<uint64_t> destructGraphGroupIds_; // same-parent collision ignore group ids
    struct PhysicsBall {
        uint64_t persistentId = 0;
        int physicsIndex = -1;
        glm::vec3 prevPos{0.0f};
        float mass = 1.0f;
        float speed = 0.0f;
    };
    std::vector<PhysicsBall> physicsBalls_;
    bool destructDirty_ = true;
    uint32_t destructNextGroupId_ = 1;
    void markDestructDirty() { destructDirty_ = true; }
    void rebuildDestructibleStructures();
    void restoreDestructionState();
    void updateDestruction(float dt);
    void fillCrackParams(const SandboxBody& body, GpuInstance& inst) const;
    void applyDetachedChunks(int graphIndex, const glm::vec3& hitPos, const glm::vec3& hitNormal,
                             float force, bool legacyLog, bool refreshGeometry = true);
    int spawnFractureShards(const std::string& assetName, const glm::mat4& parentXf,
                            const glm::vec3& hitPos, const glm::vec3& dir, float impulse);
    bool spawnStumpAt(const glm::vec3& position, float yawDeg);
    bool resolvePaletteAssetContaining(const std::string& token, AssetID& aid,
                                       const AssetRecord*& rec, const MeshAsset*& mesh) const;
    void destroyIblResources();
    void destroySkySlot(SkySlot& slot);
    void uploadSkySlot(int slotIndex, const SkyCpuData& data);
    void writeSkySlotDescriptors(int slotIndex);
    void updateSkyMainDescriptors();
    void pollSkyTransition(float dt);
    void createIblPipelines();
    void destroyIblPipelines();
    void createAccelerationStructures(const SceneData& scene);
    void destroyAccelerationStructures();
    VkAccelerationStructureKHR createBottomLevel(const SceneData& scene);
    VkAccelerationStructureKHR createTopLevel();
    VkBuffer createScratchBuffer(VkDeviceSize size, VmaAllocation& allocation, uint64_t& alignedAddress) const;

    void collectFrameStats();
    void updateOpticsBuffer();
    void updateLightingBuffer();
    void updatePointLights();
    void createSharcResources();
    void destroySharcResources();
    void ensureSharcCapacity(int capacityPow2);
    void updateSharcParamsBuffer();
    void advanceWeather(float dt);
    void createWeatherResources();
    void destroyWeatherResources();
    void refreshLut();
    void uploadLut(const std::string& path);

    VkDevice device_ = VK_NULL_HANDLE;
    VmaAllocator allocator_ = VK_NULL_HANDLE;
    VkQueue queue_ = VK_NULL_HANDLE;
    uint32_t queueFamily_ = 0;
    VkPhysicalDevice physicalDevice_ = VK_NULL_HANDLE;

    VkDescriptorSetLayout bindlessLayout_ = VK_NULL_HANDLE;
    VkDescriptorSet bindlessSet_ = VK_NULL_HANDLE;
    VkBuffer vertexBuffer_ = VK_NULL_HANDLE;
    VkImage depthImage_ = VK_NULL_HANDLE;
    VkImageView depthView_ = VK_NULL_HANDLE;
    VkExtent2D extent_{0, 0};
    VkExtent2D outputExtent_{0, 0};
    VkExtent2D renderExtent_{0, 0};
    VkFormat swapchainFormat_ = VK_FORMAT_UNDEFINED;
    std::string shaderDir_;
    std::string meshletCachePath_;

    // Scene geometry (built once)
    std::vector<GpuMeshletCpu> meshlets_;
    std::vector<glm::mat4> instanceModels_;
    int instanceGridSize_ = 0;
    uint32_t triangleCount_ = 0;
    uint32_t instanceCount_ = 0;
    glm::vec3 boundsMin_{0.0f};
    glm::vec3 boundsMax_{0.0f};
    VkDeviceSize maxDraws_ = 0;

    VkBuffer meshletIndexBuffer_ = VK_NULL_HANDLE;
    VmaAllocation meshletIndexAllocation_ = VK_NULL_HANDLE;
    VkBuffer meshletBuffer_ = VK_NULL_HANDLE;
    VmaAllocation meshletAllocation_ = VK_NULL_HANDLE;
    VkBuffer triangleMaterialBuffer_ = VK_NULL_HANDLE;
    VmaAllocation triangleMaterialAllocation_ = VK_NULL_HANDLE;
    VkBuffer prevInstanceBuffer_ = VK_NULL_HANDLE;
    VmaAllocation prevInstanceAllocation_ = VK_NULL_HANDLE;
    VkBuffer prevSkinnedPositionsBuffer_ = VK_NULL_HANDLE;
    VmaAllocation prevSkinnedPositionsAllocation_ = VK_NULL_HANDLE;
    void* prevSkinnedPositionsMapped_ = nullptr;
    uint32_t nextPrevSkinnedBase_ = 0;
    VkBuffer instanceBuffer_ = VK_NULL_HANDLE;
    VmaAllocation instanceAllocation_ = VK_NULL_HANDLE;
    VkBuffer candidateBuffer_ = VK_NULL_HANDLE;
    VmaAllocation candidateAllocation_ = VK_NULL_HANDLE;
    void* candidateMapped_ = nullptr;
    VkBuffer sandboxVertexBuffer_ = VK_NULL_HANDLE;
    VmaAllocation sandboxVertexAllocation_ = VK_NULL_HANDLE;
    VkDeviceSize sandboxVertexCapacity_ = 0;
    VkDeviceSize sandboxIndexCapacity_ = 0;
    VkDeviceSize sandboxMeshletCapacity_ = 0;
    VkDeviceSize sandboxInstanceCapacity_ = 0;
    VkDeviceSize sandboxCandidateCapacity_ = 0;
    VkDeviceSize sandboxTriangleMaterialCapacity_ = 0;
    void* meshletMapped_ = nullptr;
    void* instanceMapped_ = nullptr;
    void* prevInstanceMapped_ = nullptr;
    void* triangleMaterialMapped_ = nullptr;
    uint32_t activeCandidateCount_ = 0;
    VkBuffer visibleDrawsBuffer_ = VK_NULL_HANDLE;
    VmaAllocation visibleDrawsAllocation_ = VK_NULL_HANDLE;
    VkBuffer drawCommandsBuffer_ = VK_NULL_HANDLE;
    VmaAllocation drawCommandsAllocation_ = VK_NULL_HANDLE;
    VkBuffer drawCountBuffer_ = VK_NULL_HANDLE;
    VmaAllocation drawCountAllocation_ = VK_NULL_HANDLE;
    void* drawCountMapped_ = nullptr;
    VkBuffer histogramBuffer_ = VK_NULL_HANDLE;
    VmaAllocation histogramAllocation_ = VK_NULL_HANDLE;
    VkBuffer exposureBuffer_ = VK_NULL_HANDLE;
    VmaAllocation exposureAllocation_ = VK_NULL_HANDLE;
    void* exposureMapped_ = nullptr;
    VkBuffer opticsBuffer_ = VK_NULL_HANDLE;
    VmaAllocation opticsAllocation_ = VK_NULL_HANDLE;
    void* opticsMapped_ = nullptr;
    VkBuffer lightingBuffer_ = VK_NULL_HANDLE;
    VmaAllocation lightingAllocation_ = VK_NULL_HANDLE;
    void* lightingMapped_ = nullptr;
    VkBuffer sharcParamsBuffer_ = VK_NULL_HANDLE;
    VmaAllocation sharcParamsAllocation_ = VK_NULL_HANDLE;
    void* sharcParamsMapped_ = nullptr;
    VkBuffer sharcHashBuffer_ = VK_NULL_HANDLE;
    VmaAllocation sharcHashAllocation_ = VK_NULL_HANDLE;
    VkBuffer sharcAccumBuffer_ = VK_NULL_HANDLE;
    VmaAllocation sharcAccumAllocation_ = VK_NULL_HANDLE;
    VkBuffer sharcResolvedBuffer_ = VK_NULL_HANDLE;
    VmaAllocation sharcResolvedAllocation_ = VK_NULL_HANDLE;
    VkBuffer sharcLockBuffer_ = VK_NULL_HANDLE;
    VmaAllocation sharcLockAllocation_ = VK_NULL_HANDLE;
    uint64_t sharcHashAddress_ = 0;
    uint64_t sharcAccumAddress_ = 0;
    uint64_t sharcResolvedAddress_ = 0;
    uint64_t sharcLockAddress_ = 0;
    uint32_t sharcCapacity_ = 0;
    VkBuffer rainParticleBuffer_ = VK_NULL_HANDLE;
    VmaAllocation rainParticleAllocation_ = VK_NULL_HANDLE;
    VkBuffer dustBuffer_ = VK_NULL_HANDLE;
    VmaAllocation dustAllocation_ = VK_NULL_HANDLE;
    void* dustMapped_ = nullptr;
    uint32_t dustCapacity_ = 2048;
    uint32_t dustActiveCount_ = 0;
    VkImage rainDepthImage_ = VK_NULL_HANDLE;
    VmaAllocation rainDepthAllocation_ = VK_NULL_HANDLE;
    VkImageView rainDepthView_ = VK_NULL_HANDLE;
    VkImage rainHdrImage_ = VK_NULL_HANDLE;
    VmaAllocation rainHdrAllocation_ = VK_NULL_HANDLE;
    VkImageView rainHdrView_ = VK_NULL_HANDLE;
    VkImage lut3DImage_ = VK_NULL_HANDLE;
    VmaAllocation lut3DAllocation_ = VK_NULL_HANDLE;
    VkImageView lut3DView_ = VK_NULL_HANDLE;
    VkSampler lut3DSampler_ = VK_NULL_HANDLE;
    // First-person viewmodel overlay resources.
    VkPipelineLayout viewmodelLayout_ = VK_NULL_HANDLE;
    VkPipeline viewmodelPipeline_ = VK_NULL_HANDLE;
    VkImage viewmodelDepthImage_ = VK_NULL_HANDLE;
    VmaAllocation viewmodelDepthAllocation_ = VK_NULL_HANDLE;
    VkImageView viewmodelDepthView_ = VK_NULL_HANDLE;
    VkBuffer viewmodelVertexBuffer_ = VK_NULL_HANDLE;
    VmaAllocation viewmodelVertexAllocation_ = VK_NULL_HANDLE;
    VkBuffer viewmodelIndexBuffer_ = VK_NULL_HANDLE;
    VmaAllocation viewmodelIndexAllocation_ = VK_NULL_HANDLE;
    uint32_t viewmodelIndexCount_ = 0;
    uint32_t viewmodelPickIndexCount_ = 0;
    uint32_t viewmodelArmIndexCount_ = 0;
    uint32_t viewmodelMaterialIndex_ = 0;
    uint32_t viewmodelSkinMaterialIndex_ = 23;
    // Game content assets for the first-person hands (from the game profile).
    std::string gameBareRightObj_ = "projects/the_medieval_experience/assets/hands/male_arm_r.obj";
    std::string gameBareLeftObj_ = "projects/the_medieval_experience/assets/hands/male_arm_l.obj";
    float gameBareScale_ = 1.0f;
    float gameBareRollDeg_ = 65.0f;
    std::string gameGloveObj_ = "projects/the_medieval_experience/assets/hands/knight_glove.obj";
    std::string gameSleeveRightObj_ = "projects/the_medieval_experience/assets/hands/knight_sleeve_r.obj";
    std::string gameSleeveLeftObj_ = "projects/the_medieval_experience/assets/hands/knight_sleeve_l.obj";
    bool playerArmorEquipped_ = false;
    glm::vec3 viewmodelArmDirR_{0.55f, -0.75f, -0.35f};
    glm::vec3 viewmodelArmDirL_{-0.55f, -0.75f, -0.35f};
    glm::vec3 viewmodelArmBuiltR_{0.0f};
    glm::vec3 viewmodelArmBuiltL_{0.0f};
    bool viewmodelArmDirsValid_ = false;
    uint32_t viewmodelArmMaterialIndex_ = 9;
    uint32_t viewmodelSleeveMaterialIndex_ = 9;
    struct ViewmodelPart {
        uint32_t indexOffset = 0;
        uint32_t indexCount = 0;
        uint32_t materialIndex = 0;
        bool skin = false;
    };
    std::vector<ViewmodelPart> viewmodelParts_;
    struct ViewmodelArm {
        std::vector<Vertex> rest;
        handrig::HandRig rig;
        handrig::Pose pose;
        handrig::Pose open; // left hand off the handle
        size_t firstVertex = 0;
    };
    std::vector<ViewmodelArm> viewmodelArms_; // right first; empty = rigid hands
    std::vector<Vertex> viewmodelPosed_;
    void* viewmodelVertexMapped_ = nullptr;
    std::string viewmodelHandSource_ = "set";
    bool viewmodelLeftIdle_ = false;
    bool setupPosableArms(bool twoHanded, float leftOffset, const std::vector<Vertex>& toolVerts,
                          std::vector<Vertex>& verts, std::vector<uint32_t>& indices);
    bool characterArm(bool right, handrig::ArmMesh& out, std::string& reason) const;
    MeshHandle viewmodelToolMeshHandle_ = kInvalidMeshHandle;
    AssetID viewmodelToolAssetId_ = kInvalidAssetId;
    bool viewmodelMeshReady_ = false;
    bool viewmodelVisible_ = false;
    float viewmodelSwing_ = 0.0f;
    std::string viewmodelToolBuilt_; // tool key (toolMode/breakTool) the viewmodel mesh was built for
    std::string viewmodelToolKey_ = "pickaxe";
    glm::mat4 viewmodelModel_{1.0f};
    void setupViewmodelMesh();
    void destroyViewmodelMesh();
    // Step 4: NPC skeleton/nav state + per-frame skinned vertex upload.
    void updateNpc(float dt);
    void destroyNpcResources();
    void npcSyncNavObstacles();
    NavGrid navGrid_;
    NpcRig npcRig_;
    bool npcRigBuilt_ = false;
    bool npcActive_ = false;
    uint32_t npcBodyIndex_ = 0;
    MeshHandle npcMeshHandle_ = kInvalidMeshHandle;
    AssetID npcAssetId_ = kInvalidAssetId;
    uint32_t npcVertexOffset_ = 0;
    uint32_t npcVertexCount_ = 0;
    VkBuffer npcSkinStaging_ = VK_NULL_HANDLE;
    VmaAllocation npcSkinStagingAlloc_ = VK_NULL_HANDLE;
    void* npcSkinStagingMapped_ = nullptr;
    std::vector<Vertex> npcSkinnedVerts_;
    bool npcSkinUploadPending_ = false;
    glm::vec3 npcPos_{0.0f};
    float npcYaw_ = 0.0f;
    float npcYawTarget_ = 0.0f;
    float npcAnimTime_ = 0.0f;
    float npcSpeakTimer_ = 0.0f;
    float npcReactTimer_ = 0.0f;
    float npcPathSpeed_ = 1.5f;
    float npcWalkBlend_ = 0.0f;
    std::vector<glm::vec3> npcPath_;
    size_t npcPathIndex_ = 0;
    size_t npcNavCsgCount_ = 0;
    float npcNavObstacleTimer_ = 0.0f;
    uint64_t npcNavObstacleHash_ = 0;
    bool npcNavObstaclesValid_ = false;
    bool npcNavOriginSet_ = false;
    glm::vec3 npcNavOrigin_{0.0f};
    std::string npcLastAction_;
    // Step 11: rigged models (animals + characters) + skinned instances.
    struct SkinnedModelEntry {
        std::string name;
        std::shared_ptr<RiggedModel> rig;
        AssetID assetId = kInvalidAssetId;
        MeshHandle paletteMesh = kInvalidMeshHandle;
        std::vector<Vertex> bindVertices;
        std::vector<uint32_t> indices;
        std::vector<uint32_t> triangleMaterials;
        uint32_t materialIndex = 0;
        glm::vec3 boundsMin{0.0f};
        glm::vec3 boundsMax{0.0f};
        bool proceduralHumanoid = false;
        bool animal = false;
        bool hasAnimLibrary = false;
        bool skipAnimLibrary = false;
        // Character creation part labels (supportTag "character_part").
        bool isCharacterPart = false;
        std::string characterOwner; // owner model name, e.g. "dwarf"
        std::string partCategory;   // hair | armor | weapon | tattoo
        std::string equipSlot;      // head|shoulders|chest|hands|legs|feet|waist|back
        std::string itemId;         // inventory / equip item id
        std::string displayName;
        bool defaultEquipped = false;
        bool partMasterOk = false;  // rig joints match the owner model (set at attach)
        std::unordered_map<std::string, int> clipKeys;
        // Measured stance foot speed (m/s) per clip index, filled lazily so
        // locomotion playback matches ground speed instead of sliding.
        mutable std::unordered_map<int, float> clipStanceSpeed;
    };
    struct SkinnedAnimStep {
        std::string key;
        float hold = 0.0f; // <= 0: use clip duration
        bool loop = false;
        bool equip = false;
        bool unequip = false;
    };
    struct EditorBodySnapshot {
        uint64_t persistentId = 0;
        AssetID assetId = kInvalidAssetId;
        glm::mat4 transform{1.0f};
        bool anchored = false;
        bool lightExtinguished = false;
        int materialOverrideId = -1;
        int fractureMaterial = -1;
        float fractureDensity = 1.0f;
        uint32_t fractureSeed = 0;
        uint64_t fractureLockBits = 0;
        std::vector<uint8_t> fractureStrong;
        std::vector<uint8_t> fractureDense;
        std::string customName;
        std::string group;
        uint64_t prefabSourceId = 0;
        bool locked = false;
        glm::vec3 linearVelocity{0.0f};
        glm::vec3 angularVelocity{0.0f};
        bool awake = false;
        bool sleeping = true;
        float damage = 0.0f;
        int health = -1;
        bool foliageGenerated = false;
        std::string breakRecipe;
    };
    struct EditorCommand {
        enum class Kind { Csg, Transform, Delete, Place, BatchTransform, PlaceBatch, Group, Property };
        enum class Property { None, Name, Locked, Group, MaterialOverride, Fracture };
        Kind kind = Kind::Csg;
        EditorBodySnapshot snapshot;
        uint64_t persistentId = 0;
        glm::mat4 before{1.0f};
        glm::mat4 after{1.0f};
        std::vector<uint64_t> batchIds;
        std::vector<glm::mat4> batchBefore;
        std::vector<glm::mat4> batchAfter;
        std::vector<EditorBodySnapshot> batchSnapshots;
        std::vector<std::string> groupBefore;
        std::vector<std::string> groupAfter;
        Property property = Property::None;
        std::string propBefore;
        std::string propAfter;
        std::string label; // optional history label (foliage stroke etc.)
    };
    std::vector<EditorCommand> editUndo_;
    std::vector<EditorCommand> editRedo_;
    bool replayingCommand_ = false;
    bool propagatingPrefab_ = false;
    bool foliageEditActive_ = false;
    bool foliageEditRecordUndo_ = false;
    std::vector<EditorBodySnapshot> foliageStrokeSnapshots_;
    uint64_t nextPersistentId_ = 1;
    EditorBodySnapshot captureBodySnapshot(const SandboxBody& body) const;
    bool restoreBodySnapshot(const EditorBodySnapshot& snap);
    bool applyBodyProperty(uint64_t persistentId, EditorCommand::Property prop,
                           const std::string& value);
    void recordBodyProperty(const SandboxBody& body, EditorCommand::Property prop,
                            const std::string& before, const std::string& after);
    int findBodyIndexByPersistentId(uint64_t id) const;
    void pushEditCommand(EditorCommand cmd);
    bool removeBodyByPersistentId(uint64_t id, bool rebuild = true);
    struct SkinnedInstance {
        int modelIndex = -1;
        MeshHandle meshHandle = kInvalidMeshHandle;
        uint32_t bodyIndex = 0;
        VkBuffer staging = VK_NULL_HANDLE;
        VmaAllocation stagingAlloc = VK_NULL_HANDLE;
        void* stagingMapped = nullptr;
        uint32_t vertexOffset = 0;
        uint32_t vertexCount = 0;
        bool uploadPending = false;
        bool isNpc = false;
        bool isPlayer = false;
        int actor = -1;        // one of the scene's people
        bool driven = false;   // an animal the game moves
        AnimalDraw animal;
        float animalScale = 1.0f;
        float animalTurn = 0.0f; // the way its head points in the file
        int weaponBody = -1;
        int shieldBody = -1;
        float waited = 0.0f;   // time since its last pose; people far away move in larger steps
        bool lagged = false;   // the pose of the last frame still has to be copied
        // Attached character part: skinned with the player avatar's pose matrices.
        bool isPlayerPart = false;
        bool partVisible = true;
        float animTime = 0.0f;
        float phaseOffset = 0.0f;
        float walkPhase = 0.0f;
        float behaviorTimer = 1.5f;
        int activeClip = -1;
        int previousClip = -1;
        float clipBlend = 1.0f;
        float previousClipTime = 0.0f;
        float clipTime = 0.0f;
        std::string currentKey;
        bool loopCurrent = true;
        bool scenarioActive = false;
        std::string scenarioName;
        std::vector<SkinnedAnimStep> scenario;
        size_t scenarioIndex = 0;
        bool stepStarted = false;
        float stepTime = 0.0f;
        bool swordEquipped = false;
        std::vector<Vertex> poseVerts;
        uint32_t prevBase = 0;
        bool prevBaseValid = false;
        float lastPoseMotion = 0.0f;
        // Cross-fade between pose sources (clip / procedural walk / procedural idle /
        // climb / ride), which otherwise snap in a single frame.
        int poseSource = -1;
        float poseSourceBlend = 1.0f;
        std::vector<glm::mat4> poseFrom;
        std::vector<glm::mat4> posePrev;
        RigPoseWeights procWeights;      // smoothed procedural gait weights
        bool procWeightsValid = false;
        std::vector<glm::mat4> poseA;
        std::vector<glm::mat4> poseB;
        std::vector<glm::mat4> poseOut;
        std::vector<glm::vec4> prevPoseCpu;
        // Per-instance foot-planting locks: one shared pair made every NPC reuse the
        // last NPC's planted foot positions when more than one animated NPC exists.
        traversal::FootPlantLock footLockL;
        traversal::FootPlantLock footLockR;
    };
    std::vector<SkinnedModelEntry> skinnedModels_;
    std::vector<SkinnedInstance> skinnedInstances_;
    std::vector<std::string> playerPartsVisible_; // item ids currently shown
    std::vector<AccelTlasInstance> pendingTlasInstances_;
    int playerSkinnedIndex_ = -1;
    uint32_t playerBodyIndex_ = 0;
    glm::vec3 playerFootPos_{0.0f};
    float playerYaw_ = 0.0f;
    float playerSpeed_ = 0.0f;
    bool playerGrounded_ = true;
    bool playerGroundedPrev_ = false;
    float playerAirTime_ = 0.0f;
    bool playerHidden_ = false;
    bool lightHandlesHidden_ = false;
    bool playerCrouching_ = false;
    bool playerClimbing_ = false;
    bool playerMounted_ = false;
    int playerWeaponBodyIndex_ = -1;
    int playerShieldBodyIndex_ = -1;
    static constexpr int kPlayerTools = 6; // pickaxe, spade, axe, war hammer, stick, bucket
    int playerToolBodyIndices_[kPlayerTools] = {-1, -1, -1, -1, -1, -1};
    motion::Held playerToolHeld_[kPlayerTools];
    motion::Body playerBody_;
    float playerAirBlend_ = 0.0f;
    int playerActiveTool() const; // index above, -1 = empty hands
    float playerActionTimer_ = 0.0f;
    bool playerBlocking_ = false;
    int horseSkinnedIndex_ = -1;
    uint32_t horseBodyIndex_ = 0;
    glm::vec3 horsePos_{1.6f, 0.0f, 5.2f};
    float horseYaw_ = -1.2217f;
    float horseSpeed_ = 0.0f;
    bool horseAirborne_ = false;
    std::string pendingPlayerModel_;
    int npcSkinnedIndex_ = -1;
    int riggedModelIndexForAsset(const std::string& assetName) const;
    int spawnSkinnedInstance(int modelIndex, bool isNpc);
    bool bindPartTo(SkinnedModelEntry& part, const SkinnedModelEntry& wearer);
    void updateSkinnedBodies(float dt);
    void destroySkinnedResources();
    bool isSkinnedMeshHandle(MeshHandle handle) const;
    int rigClipIndexForKey(const SkinnedModelEntry& entry, const std::string& key) const;
    void setSkinnedClip(SkinnedInstance& inst, const SkinnedModelEntry& entry,
                        const std::string& key, bool loop);
    std::vector<SkinnedAnimStep> buildScenario(const SkinnedModelEntry& entry,
                                               const std::string& name) const;
    int npcWeaponBodyIndex_ = -1;
    int npcShieldBodyIndex_ = -1;
    MeshHandle longswordMeshHandle_ = kInvalidMeshHandle;
    struct WeaponModel { AssetID asset; MeshHandle mesh; bool made; weapon::Kind kind; };
    std::vector<weapon::Decl> weaponDecls_;
    std::unordered_map<std::string, WeaponModel> weaponModels_; // by item
    std::string playerWeaponItem_ = "longsword";
    void buildWeaponModels();
    void clearIndoorPlants(size_t firstBody);
    void settleBuildings(std::vector<ManifestInstance>& instances);
    void registerCollider(uint32_t key, const MeshAsset& mesh);
    void swapPlayerGear(int body, const std::string& item);
    uint32_t longswordGripIndexStart_ = 0;
    MeshHandle shieldMeshHandle_ = kInvalidMeshHandle;
    AssetID longswordAssetId_ = kInvalidAssetId;
    AssetID shieldAssetId_ = kInvalidAssetId;
    // Phase 1B: pooled cobblestone rubble chunks for breakable courtyard tiles.
    AssetID cobbleChunkAssetId_ = kInvalidAssetId;
    MeshHandle cobbleChunkMeshHandle_ = kInvalidMeshHandle;
    // Phase 2: per-material fracturing chunk box assets (indexed by kit material).
    AssetID fractureChunkAssetByMat_[8] = {kInvalidAssetId, kInvalidAssetId, kInvalidAssetId,
        kInvalidAssetId, kInvalidAssetId, kInvalidAssetId, kInvalidAssetId, kInvalidAssetId};
    // E21 manual decal tile meshes/assets by decal type (6), wrap variant (3) and
    // 2x2 tile index (4); each type has its own mesh materials so shading and
    // alpha cutout use the decal material without per-body overrides.
    MeshHandle decalTileMesh_[6][3][4] = {};
    AssetID decalTileAsset_[6][3][4] = {};
    // E22 fidelity reference prop meshes/assets (grey card, chrome ball, colour chart).
    MeshHandle fidelityPropMesh_[3] = {kInvalidMeshHandle, kInvalidMeshHandle, kInvalidMeshHandle};
    AssetID fidelityPropAsset_[3] = {kInvalidAssetId, kInvalidAssetId, kInvalidAssetId};
    struct CachedBodyMeshInfo {
        MeshHandle handle = 0;
        uint32_t meshletIndex[3] = {0u, 0u, 0u};
        uint32_t triangleStart[3] = {0u, 0u, 0u};
        uint32_t blasKey[3] = {0u, 0u, 0u};
        uint32_t vertexOffset = 0;
        uint32_t vertexCount = 0;
        uint32_t materialIndex = 0;
        int lodCount = 0;
        uint32_t revision = 0; // mesh revision currently in the render buffers
        uint32_t vertexRoom = 0;   // size of the slot, for replacing the mesh in place
        uint32_t triangleRoom = 0;
    };
    std::vector<CachedBodyMeshInfo> bodyMeshCache_;
    std::unordered_map<MeshHandle, size_t> bodyMeshCacheIndex_;
    // Resident geometry. Meshes stay where they are in the shared buffers; new or edited
    // meshes are appended behind geo*End_ and the old range is abandoned until the
    // buffers run full, when one full rebuild compacts them.
    bool geometryResident_ = false;
    bool geometryListDirty_ = false; // bodies/meshes changed since the last commit
    uint32_t geoVertexEnd_ = 0;
    uint32_t geoIndexEnd_ = 0;
    uint32_t geoMeshletEnd_ = 0;
    uint64_t geoFullRebuilds_ = 0;
    uint64_t geoAppends_ = 0;
    struct BufferRegion {
        VkBuffer dst = VK_NULL_HANDLE;
        VkDeviceSize offset = 0;
        const void* data = nullptr;
        VkDeviceSize bytes = 0;
    };
    void writeBufferRegions(const BufferRegion* regions, size_t count);
    void assignPersistentIds();
    // Draped roads (road_ribbon.h). refreshRoads() re-seats the ones a terrain edit touched.
    struct RoadRuntime {
        RoadDecl decl;
        MeshHandle mesh = kInvalidMeshHandle;
        AssetID asset = kInvalidAssetId;
        glm::vec3 bmin{0.0f};
        glm::vec3 bmax{0.0f};
        bool dirty = false;
    };
    std::vector<RoadRuntime> roads_;
    void createRoads(const std::vector<RoadDecl>& decls);
    void placeDressing(const std::vector<DressingDecl>& decls);
    std::vector<DressingDecl> pendingDressing_; // models not installed here; saved back unchanged
    float groundContactBand(const SandboxBody& body) const;
    mutable std::unordered_map<AssetID, int> contactKind_;
    void refreshRoads();
    bool appendSandboxGeometry();
    bool commitSandboxInstanceList();
    void rebuildSandboxGeometryFull();
    void commitSandboxFrame();
    void buildSandboxInstancesAndTlas();
    std::vector<uint8_t> materialRtFlags_;
    std::unordered_map<MeshHandle, uint8_t> meshRtFlags_; // OR of the mesh's material flags
    uint8_t meshRtFlags(MeshHandle handle);
    bool buildSandboxInstanceList(std::vector<GpuInstance>& newInstances,
        std::vector<GpuDrawCandidate>& newCandidates,
        std::vector<glm::mat4>& newPrevModels);
    bool refreshSandboxRenderGeometry();
    int spawnProceduralFractureChunks(const AssetRecord& rec, const MeshAsset& mesh,
        const SandboxBody& body, const glm::vec3& hitPos, const glm::vec3& dir, float impulse);
    bool convertAnchoredBodyToDynamic(size_t index);
    void spawnCobbleRubble(const glm::vec3& position, const glm::vec3& dir, int count, float scale);
    bool breakCourtyardSlab(uint32_t bodyIndex, const glm::vec3& hitPos, const glm::vec3& dir);
    // Step 7: scenic distant horizon skirt (radial ridge/mountain ring 300 m - 2.5 km).
    MeshHandle horizonRingMeshHandle_ = kInvalidMeshHandle;
    AssetID horizonRingAssetId_ = kInvalidAssetId;
    bool pendingEnvValid_ = false;
    SceneManifest pendingEnvManifest_;
    bool builtHorizonRing_ = true;
    VkBuffer lensExposureBuffer_ = VK_NULL_HANDLE;
    VmaAllocation lensExposureAllocation_ = VK_NULL_HANDLE;
    void* lensExposureMapped_ = nullptr;
    bool sandboxActive_ = false;
    bool sandboxNeedsRebuild_ = false;
    bool auditSandboxConfig_ = true;
    int builtGridX_ = 0;
    int builtGridY_ = 0;
    int builtGridZ_ = 0;
    int builtChunkSize_ = 0;
    float builtVoxelSize_ = 0.0f;
    int builtTerrainSeed_ = 0;
    int builtBodyCount_ = 0;
    std::string builtManifestPath_;
    std::string builtTerrainPreset_;
    bool sandboxLodGeometryDirty_ = false;
    bool builtLodEnabled_ = true;
    float builtLodScale_ = 1.0f;
    float builtLodFar_ = 450.0f;
    std::string builtPlayerModel_ = "knight_templar";
    SdfWorld sdfWorld_;
    AssetRegistry assets_;
    AccelStructManager accelManager_;
    bool accelManagerReady_ = false;
    SandboxPhysics physics_;
    bool physicsActive_ = false;
    bool headlessCapture_ = false;
    uint64_t physicsActivateCount_ = 0;
    SceneManifest activeManifest_{};
    std::vector<SandboxChunkRender> sandboxChunks_;
    std::vector<SandboxBody> sandboxBodies_;
    std::vector<SandboxMeshLodSet> sandboxMeshLods_;
    const SandboxMeshLodSet& ensureSandboxLodChain(MeshHandle baseMesh);
    std::vector<std::pair<std::string, AssetID>> sandboxPalette_;
    std::vector<SandboxImportedModel> importedModels_;
    std::vector<CustomAssetDecl> customAssets_;
    std::vector<std::string> customTextures_;
    std::vector<MaterialOverride> materialOverrides_;
    uint64_t fracturePreviewSourcePid_ = 0;
    PlayerPose playerPose_;
    std::vector<glm::mat4> sandboxInstanceModels_;
    std::vector<glm::mat4> sandboxPrevModels_;
    bool scriptedCarveDone_ = false;
    bool scriptedCollapseDone_ = false;
    bool scriptedManifestSaved_ = false;
    bool rainDepthDirty_ = false;
    uint64_t sandboxDirtyProcessedFrames_ = 0;
    uint64_t sandboxBlasBuildsThisFrame_ = 0;
    uint64_t sandboxMaxBlasBuildsPerFrame_ = 0;
    uint64_t rainDepthRefreshCount_ = 0;
    uint64_t sandboxCpuFrames_ = 0;
    uint64_t sandboxMeshChunksBuilt_ = 0;
    uint64_t sandboxChunksStreamedOut_ = 0;
    uint64_t sandboxChunksStreamedIn_ = 0;
    uint32_t sandboxChunksOutCount_ = 0;
    uint64_t sandboxChunksReloadSame_ = 0;
    uint64_t sandboxChunksReloadDiff_ = 0;
    bool sandboxStreamGeometryDirty_ = false;
    uint32_t sandboxRenderVertexCount_ = 0;
    double cpuMeshMs_ = 0.0;
    double cpuPhysicsStepMs_ = 0.0;
    double cpuMeshShapeSwapMs_ = 0.0;
    double cpuBlasBuildMs_ = 0.0;
    double cpuTlasUpdateMs_ = 0.0;
    LensDropRuntimeState lensRuntime_{};
    std::string loadedLutPath_;
    bool lutValid_ = false;
    RenderSettings settings_ = {};
    WeatherState weatherLive_{};
    WeatherState weatherTarget_{};
    bool weatherInitialized_ = false;
    float weatherClock_ = 0.0f;
    int debugView_ = 0;
    float deltaTime_ = 1.0f / 60.0f;
    float lastExposure_ = 0.6f;
    float lastAvgLuminance_ = 0.0f;

    // Swapchain-sized targets
    VkImage visibilityImage_ = VK_NULL_HANDLE;
    VmaAllocation visibilityAllocation_ = VK_NULL_HANDLE;
    VkImageView visibilityView_ = VK_NULL_HANDLE;
    VkImage hdrImage_ = VK_NULL_HANDLE;
    VmaAllocation hdrAllocation_ = VK_NULL_HANDLE;
    VkImageView hdrView_ = VK_NULL_HANDLE;
    VkImage motionImage_ = VK_NULL_HANDLE;
    VmaAllocation motionAllocation_ = VK_NULL_HANDLE;
    VkImageView motionView_ = VK_NULL_HANDLE;
    VkImage viewZImage_ = VK_NULL_HANDLE;
    VmaAllocation viewZAllocation_ = VK_NULL_HANDLE;
    VkImageView viewZView_ = VK_NULL_HANDLE;
    VkImage normalRoughImage_ = VK_NULL_HANDLE;
    VmaAllocation normalRoughAllocation_ = VK_NULL_HANDLE;
    VkImageView normalRoughView_ = VK_NULL_HANDLE;
    VkImage taaOutImage_ = VK_NULL_HANDLE;
    VmaAllocation taaOutAllocation_ = VK_NULL_HANDLE;
    VkImageView taaOutView_ = VK_NULL_HANDLE;
    VkImage taaHistoryImage_ = VK_NULL_HANDLE;
    VmaAllocation taaHistoryAllocation_ = VK_NULL_HANDLE;
    VkImageView taaHistoryView_ = VK_NULL_HANDLE;
    // Streamline DLSS: RG16F motion-vector copy target + wrapper compute pipeline.
    VkImage dlssMvecImage_ = VK_NULL_HANDLE;
    VmaAllocation dlssMvecAllocation_ = VK_NULL_HANDLE;
    VkImageView dlssMvecView_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout dlssMvecSetLayout_ = VK_NULL_HANDLE;
    VkPipelineLayout dlssMvecPipelineLayout_ = VK_NULL_HANDLE;
    VkPipeline dlssMvecPipeline_ = VK_NULL_HANDLE;
    VkDescriptorPool dlssMvecPool_ = VK_NULL_HANDLE;
    VkDescriptorSet dlssMvecSet_ = VK_NULL_HANDLE;
    bool dlssActive_ = false;
    bool dlssRequestedThisFrame_ = false;
    // DLSS Ray Reconstruction guide targets (render extent).
    VkImage rrDiffuseAlbedoImage_ = VK_NULL_HANDLE;
    VmaAllocation rrDiffuseAlbedoAllocation_ = VK_NULL_HANDLE;
    VkImageView rrDiffuseAlbedoView_ = VK_NULL_HANDLE;
    VkImage rrSpecularAlbedoImage_ = VK_NULL_HANDLE;
    VmaAllocation rrSpecularAlbedoAllocation_ = VK_NULL_HANDLE;
    VkImageView rrSpecularAlbedoView_ = VK_NULL_HANDLE;
    VkImage rrSpecHitDistanceImage_ = VK_NULL_HANDLE;
    VmaAllocation rrSpecHitDistanceAllocation_ = VK_NULL_HANDLE;
    VkImageView rrSpecHitDistanceView_ = VK_NULL_HANDLE;
    bool dlssRrRequestedThisFrame_ = false;
    bool dlssRrActive_ = false;
    bool dlssRrFailed_ = false;
    // Bloom chain (quarter output extent) and first-grading blend state.
    VkExtent2D bloomExtent_{0, 0};
    VkImage bloomImageA_ = VK_NULL_HANDLE;
    VmaAllocation bloomAllocationA_ = VK_NULL_HANDLE;
    VkImageView bloomViewA_ = VK_NULL_HANDLE;
    VkImage bloomImageB_ = VK_NULL_HANDLE;
    VmaAllocation bloomAllocationB_ = VK_NULL_HANDLE;
    VkImageView bloomViewB_ = VK_NULL_HANDLE;
    VkPipeline bloomPipeline_ = VK_NULL_HANDLE;
    glm::vec3 gradeGain_{1.0f, 1.0f, 1.0f};
    float gradeSaturation_ = 1.0f;
    float gradeContrast_ = 1.0f;
    float gradeLift_ = 0.0f;
    bool postStateLogged_ = false;
    bool lastLoggedBloom_ = false;
    float lastLoggedBloomStrength_ = 0.0f;
    std::string lastLoggedGrade_;
    VkImage albedoMetalImage_ = VK_NULL_HANDLE;
    VmaAllocation albedoMetalAllocation_ = VK_NULL_HANDLE;
    VkImageView albedoMetalView_ = VK_NULL_HANDLE;
    VkImage giDiffuseImage_ = VK_NULL_HANDLE;
    VmaAllocation giDiffuseAllocation_ = VK_NULL_HANDLE;
    VkImageView giDiffuseView_ = VK_NULL_HANDLE;
    VkImage giSpecularImage_ = VK_NULL_HANDLE;
    VmaAllocation giSpecularAllocation_ = VK_NULL_HANDLE;
    VkImageView giSpecularView_ = VK_NULL_HANDLE;
    VkImage sunShadowImage_ = VK_NULL_HANDLE;
    VmaAllocation sunShadowAllocation_ = VK_NULL_HANDLE;
    VkImageView sunShadowView_ = VK_NULL_HANDLE;
    VkImage compositeImage_ = VK_NULL_HANDLE;
    VmaAllocation compositeAllocation_ = VK_NULL_HANDLE;
    VkImageView compositeView_ = VK_NULL_HANDLE;
    VkImage nrdNormalRoughImage_ = VK_NULL_HANDLE;
    VmaAllocation nrdNormalRoughAllocation_ = VK_NULL_HANDLE;
    VkImageView nrdNormalRoughView_ = VK_NULL_HANDLE;
    VkImage nrdDiffInputImage_ = VK_NULL_HANDLE;
    VmaAllocation nrdDiffInputAllocation_ = VK_NULL_HANDLE;
    VkImageView nrdDiffInputView_ = VK_NULL_HANDLE;
    VkImage nrdSpecInputImage_ = VK_NULL_HANDLE;
    VmaAllocation nrdSpecInputAllocation_ = VK_NULL_HANDLE;
    VkImageView nrdSpecInputView_ = VK_NULL_HANDLE;
    VkImage nrdPenumbraImage_ = VK_NULL_HANDLE;
    VmaAllocation nrdPenumbraAllocation_ = VK_NULL_HANDLE;
    VkImageView nrdPenumbraView_ = VK_NULL_HANDLE;
    VkImage nrdDiffOutImage_ = VK_NULL_HANDLE;
    VmaAllocation nrdDiffOutAllocation_ = VK_NULL_HANDLE;
    VkImageView nrdDiffOutView_ = VK_NULL_HANDLE;
    VkImage nrdSpecOutImage_ = VK_NULL_HANDLE;
    VmaAllocation nrdSpecOutAllocation_ = VK_NULL_HANDLE;
    VkImageView nrdSpecOutView_ = VK_NULL_HANDLE;
    VkImage nrdShadowOutImage_ = VK_NULL_HANDLE;
    VmaAllocation nrdShadowOutAllocation_ = VK_NULL_HANDLE;
    VkImageView nrdShadowOutView_ = VK_NULL_HANDLE;
    // Slice 5: volumetric god rays (half-res raw + ping-pong history) and neural mask.
    VkExtent2D volExtent_{0, 0};
    VkImage volRawImage_ = VK_NULL_HANDLE;
    VmaAllocation volRawAllocation_ = VK_NULL_HANDLE;
    VkImageView volRawView_ = VK_NULL_HANDLE;
    VkImage volHistAImage_ = VK_NULL_HANDLE;
    VmaAllocation volHistAAllocation_ = VK_NULL_HANDLE;
    VkImageView volHistAView_ = VK_NULL_HANDLE;
    VkImage volHistBImage_ = VK_NULL_HANDLE;
    VmaAllocation volHistBAllocation_ = VK_NULL_HANDLE;
    VkImageView volHistBView_ = VK_NULL_HANDLE;
    VkImage neuralMaskImage_ = VK_NULL_HANDLE;
    VmaAllocation neuralMaskAllocation_ = VK_NULL_HANDLE;
    VkImageView neuralMaskView_ = VK_NULL_HANDLE;
    VkBuffer pointLightBuffer_ = VK_NULL_HANDLE;
    VmaAllocation pointLightAllocation_ = VK_NULL_HANDLE;
    void* pointLightMapped_ = nullptr;
    VkBuffer iesProfileBuffer_ = VK_NULL_HANDLE;
    VmaAllocation iesProfileAllocation_ = VK_NULL_HANDLE;
    void* iesProfileMapped_ = nullptr;
    std::vector<ies::Profile> iesProfiles_;
    bool iesProfilesDirty_ = false;
    void uploadIesProfiles();
    uint32_t volHistoryParity_ = 0;
    bool volHistoryValid_ = false;
    bool lastVolumetricActive_ = false;
    int lightHistoryResetFrames_ = 0;
    bool clearHeightmapOnRebuild_ = false;
    bool projectileQuiet_ = false;
    bool firstBreakTimingLogged_ = false;
    uint32_t pointLightActiveCount_ = 0;
    uint32_t lastPointLightLogged_ = 0xFFFFFFFFu;

    VkImage hiZImage_ = VK_NULL_HANDLE;
    VmaAllocation hiZAllocation_ = VK_NULL_HANDLE;
    VkImageView hiZFullView_ = VK_NULL_HANDLE;
    std::vector<VkImageView> hiZViews_;
    uint32_t hiZMipCount_ = 0;
    VkSampler nearestSampler_ = VK_NULL_HANDLE;

    VkDescriptorSetLayout setLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool descriptorPool_ = VK_NULL_HANDLE;
    VkDescriptorSet descriptorSet_ = VK_NULL_HANDLE;

    VkPipelineLayout graphicsLayout_ = VK_NULL_HANDLE;
    VkPipelineLayout computeLayout_ = VK_NULL_HANDLE;
    VkPipeline cullPipeline_ = VK_NULL_HANDLE;
    VkPipeline visibilityPipeline_ = VK_NULL_HANDLE;
    VkPipeline resolvePipeline_ = VK_NULL_HANDLE;
    VkPipeline tonemapPipeline_ = VK_NULL_HANDLE;
    VkPipeline upscalePipeline_ = VK_NULL_HANDLE;
    bool spatialUpscaleActive_ = false;
    VkPipeline hiZBuildPipeline_ = VK_NULL_HANDLE;
    VkPipeline exposureHistogramPipeline_ = VK_NULL_HANDLE;
    VkPipeline exposureAdaptPipeline_ = VK_NULL_HANDLE;
    VkPipeline taaPipeline_ = VK_NULL_HANDLE;
    VkPipeline giPipeline_ = VK_NULL_HANDLE;
    VkPipeline compositePipeline_ = VK_NULL_HANDLE;
    VkPipeline volumetricPipeline_ = VK_NULL_HANDLE;
    VkPipeline volumetricTemporalPipeline_ = VK_NULL_HANDLE;
    VkPipeline neuralMaskPipeline_ = VK_NULL_HANDLE;
    VkPipeline sharcUpdatePipeline_ = VK_NULL_HANDLE;
    VkPipeline sharcResolvePipeline_ = VK_NULL_HANDLE;
    VkPipeline sharcInvalidatePipeline_ = VK_NULL_HANDLE;
    VkPipeline rainDepthPipeline_ = VK_NULL_HANDLE;
    VkPipeline rainParticlePipeline_ = VK_NULL_HANDLE;
    VkPipeline rainPipeline_ = VK_NULL_HANDLE;
    VkPipeline dustPipeline_ = VK_NULL_HANDLE;
    struct DustParticleCpu {
        glm::vec3 pos{0.0f};
        glm::vec3 vel{0.0f};
        float age = 0.0f;
        float life = 3.0f;
        float size = 0.3f;
        float alpha = 0.3f;
        float tint = 0.0f;
        float settleY = 0.0f;
        bool settled = false;
    };
    std::vector<DustParticleCpu> dustParticles_;
    glm::vec3 clashLightPos_{0.0f};
    glm::vec3 clashLightColor_{1.0f, 0.72f, 0.38f};
    float clashLightPeak_ = 0.0f;
    float clashLightStart_ = -1e9f;
    float clashLightDuration_ = 0.18f;
    uint32_t rainMapResolution_ = 512;
    uint32_t rainParticleCount_ = 24576;
    bool recreateTargetsRequested_ = false;
    bool sharcNeedsClear_ = true;
    bool lastSharcActive_ = false;
    uint32_t sharcFrameIndex_ = 0;
    struct SharcAabb { glm::vec3 min; glm::vec3 max; };
    std::vector<SharcAabb> pendingSharcInvalidations_;

    NrdVkDenoiser nrd_;
    bool lastNrdActive_ = false;
    glm::mat4 nrdView_{1.0f};
    glm::mat4 nrdPrevView_{1.0f};
    glm::mat4 nrdProj_{1.0f};
    glm::mat4 nrdPrevProj_{1.0f};
    glm::vec4 nrdJitterPixels_{0.0f};
    bool nrdCameraValid_ = false;

    // ---- Step 10: dual-slot HDRI sky state (SkySlot is declared above) ----
    // Persistent IBL resources shared by both sky slots (samplers, BRDF LUT,
    // IBL generation pipelines, descriptor pool with one set per slot).
    VkSampler equirectSampler_ = VK_NULL_HANDLE;
    VkSampler cubeSampler_ = VK_NULL_HANDLE;
    VkSampler lutSampler_ = VK_NULL_HANDLE;
    VkImage brdfLutImage_ = VK_NULL_HANDLE;
    VmaAllocation brdfLutAllocation_ = VK_NULL_HANDLE;
    VkImageView brdfLutView_ = VK_NULL_HANDLE;
    uint32_t envCubeSize_ = 256;
    uint32_t irradianceSize_ = 32;
    uint32_t prefilterSize_ = 128;
    uint32_t prefilterMipCount_ = 5;
    uint32_t brdfLutSize_ = 256;
    VkDescriptorSetLayout iblSetLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool iblDescriptorPool_ = VK_NULL_HANDLE;
    VkPipelineLayout iblLayout_ = VK_NULL_HANDLE;
    VkPipeline iblEquirectPipeline_ = VK_NULL_HANDLE;
    VkPipeline iblIrradiancePipeline_ = VK_NULL_HANDLE;
    VkPipeline iblPrefilterPipeline_ = VK_NULL_HANDLE;
    VkPipeline iblBrdfPipeline_ = VK_NULL_HANDLE;

    SkySlot skySlots_[2];
    int skyActiveSlot_ = 0;      // slot fully visible before the current transition
    int skyTargetSlot_ = -1;     // slot loading / blending toward (-1 = idle)
    float skyBlend_ = 0.0f;      // shader mix weight: 0 = slot 0, 1 = slot 1
    float skyBlendTarget_ = 0.0f;
    float skyBlendStart_ = 0.0f;
    float skyTransitionProgress_ = 0.0f;
    bool skyTransitionActive_ = false;
    std::string skyRequestedPath_;
    std::shared_ptr<struct SkyLoadJob> skyLoadJob_;
    bool skyUpdateDescriptorSetsRequested_ = false;

    // Ray tracing (Phase 3B)
    PFN_vkCreateAccelerationStructureKHR pfnCreateAccelerationStructure_ = nullptr;
    PFN_vkDestroyAccelerationStructureKHR pfnDestroyAccelerationStructure_ = nullptr;
    PFN_vkGetAccelerationStructureBuildSizesKHR pfnGetASBuildSizes_ = nullptr;
    PFN_vkCmdBuildAccelerationStructuresKHR pfnCmdBuildAS_ = nullptr;
    PFN_vkGetAccelerationStructureDeviceAddressKHR pfnGetASDeviceAddress_ = nullptr;
    VkAccelerationStructureKHR blas_ = VK_NULL_HANDLE;
    VkBuffer blasBuffer_ = VK_NULL_HANDLE;
    VmaAllocation blasAllocation_ = VK_NULL_HANDLE;
    VkAccelerationStructureKHR tlas_ = VK_NULL_HANDLE;
    VkBuffer tlasBuffer_ = VK_NULL_HANDLE;
    VmaAllocation tlasAllocation_ = VK_NULL_HANDLE;
    VkBuffer tlasInstanceBuffer_ = VK_NULL_HANDLE;
    VmaAllocation tlasInstanceAllocation_ = VK_NULL_HANDLE;
    VkDeviceSize scratchAlignment_ = 256;
    uint64_t tlasDeviceAddress_ = 0;

    // Timestamp + draw-count profiling
    VkQueryPool queryPool_ = VK_NULL_HANDLE;
    bool timingSupported_ = false;
    uint32_t timestampValidBits_ = 0;
    double timestampPeriod_ = 0.0;
    uint64_t frameCounter_ = 0;
    bool pendingFrame_ = false;

    double sumTotalMs_ = 0.0;
    double maxTotalMs_ = 0.0;
    double maxSteadyMs_ = 0.0;
    std::vector<double> frameTotalsMs_; // per-frame GPU totals for p50/p95
    uint64_t maxTotalFrame_ = 0;
    uint64_t maxSteadyFrame_ = 0;
    double sumCullMs_ = 0.0;
    double sumVisibilityMs_ = 0.0;
    double sumResolveMs_ = 0.0;
    double sumSharcUpdateMs_ = 0.0;
    double sumSharcResolveMs_ = 0.0;
    double sumGiMs_ = 0.0;
    double sumReblurMs_ = 0.0;
    double sumSigmaMs_ = 0.0;
    double sumCompositeMs_ = 0.0;
    double sumVolumetricMs_ = 0.0;
    double sumExposureMs_ = 0.0;
    double sumTaaMs_ = 0.0;
    double sumTonemapMs_ = 0.0;
    double sumViewmodelMs_ = 0.0;
    double sumBloomMs_ = 0.0;
    double sumHiZMs_ = 0.0;
    double sumRainDepthMs_ = 0.0;
    double sumRainUpdateMs_ = 0.0;
    double sumRainRenderMs_ = 0.0;
    double sumVisibleDraws_ = 0.0;
    uint64_t profiledFrames_ = 0;
    // CPU-side frame cost breakdown (ms, steady_clock) for bottleneck hunting.
    double sumCpuWorldMs_ = 0.0;
    double sumCpuSkinMs_ = 0.0;
    double sumCpuNpcMs_ = 0.0;
    double sumCpuSkinInstances_ = 0.0;
    double sumCpuSkinVertices_ = 0.0;
    double sumCpuTlasMs_ = 0.0;
    double sumCpuRecordMs_ = 0.0;
    uint64_t cpuProfileFrames_ = 0;
};
