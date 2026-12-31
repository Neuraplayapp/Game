# PROJECT_CONTEXT — Photorealistic "Bodycam" FPS Engine

Living handoff document. Update after every milestone.

## Vision / phased plan

C++20 + Vulkan 1.3 engine aiming for a real-world "bodycam"-style FPS look.

| Phase | Scope | Libraries |
|---|---|---|
| 0. Foundation (current) | Vulkan 1.3 swapchain, dynamic rendering, single triangle | SDL3, vk-bootstrap, VMA |
| 1. Bindless + assets | Bindless descriptor array, glTF mesh/PBR loader | fastgltf2 |
| 2. Geometry | Meshlets + GPU frustum/Hi-Z culling + Visibility Buffer | meshoptimizer |
| 3. Lighting | BLAS/TLAS, Cook-Torrance PBR, HDRI sky/IBL, ReSTIR, NRD | NVIDIA NRD |
| 4. Optics | Luminance histogram auto-exposure, AgX tonemap, barrel/fisheye distortion, chromatic aberration, motion blur, film grain | custom GLSL/HLSL |
| 5. Camera | Spring-damper FPS controller with inertia, sway, footstep impulses | GLM |
| Later | Physics + audio | Jolt Physics, FMOD or miniaudio |

## Status

- **Phase 0 (foundation triangle): DONE.**
- **Phase 1 (bindless + assets): DONE.**
- **Phase 2 (geometry / meshlets / visibility buffer): DONE — builds, runs,
  validation clean.** 81 instances x 15,452 triangles = 1,251,612 triangles
  drawn through a single `vkCmdDrawIndexedIndirectCount` (248 meshlets, 20,088
  candidate draws, ~18.4k after GPU culling). GPU timestamp profile ~0.56
  ms/frame total (cull ~0.16, visibility ~0.37, resolve ~0.01, tonemap
  ~0.004, hiz ~0.013) in a Debug build on RTX 5080. `--resize-test` confirms
  target/swapchain recreation. Screenshot: `build/phase2_resize.png`.
- **Localized Crack -> Detach -> Collapse destruction (2026-12-25): DONE.**
  `src/destruction.{h,cpp}` bond graphs + `MeshletRenderer::applyImpactDamage`
  (local 1.0-2.5 m radius, 0.5-3 cm seam rips, anchor BFS detach, directional
  clamped impulse, same-parent collision ignore mask), `local_damage.glsl`
  Voronoi crack cutout discarded in `visibility.frag` and crack-aware
  shadow/GI ray queries, CCD physics balls, grouped Gothic cathedral
  (`projects/templates/gothic_cathedral.scene.json`) and sliced eastnor
  castle (`projects/templates/sliced_castle.scene.json`). Evidence:
  `build/tests/phase7_local_destruction.log`, `phase7_sliced_castle.log`.
  Bond HP persists through scene manifests since 2026-12-26
  (`ManifestInstance.destructBondsHex`, `restoreDestructionState`);
  `build/tests/phase7_bond_restore.log` (12 broken bonds restored after F6/F7,
  destruction-test PASS). Crack growth rework 2026-12-26: local stamps accumulate
  repeated nearby hits (stable seed, eased 0.22 s front growth) and
  `local_damage.glsl` draws a few jagged branching fracture lines plus a late
  jagged pit instead of a radial web; `tools/tests/phase7_crack_growth.json`
  PASS (`build/tests/phase7_crack_growth.log`, capture
  `build/tests/phase7_crack_growth.png`). Debug validation
  `phase7_crack_growth_debug.log` and `phase7_local_destruction_debug.log`
  (2026-12-26 rebuild) pass validation ON with 0 VUID.
- Files: `CMakeLists.txt`, `CMakePresets.json`, `src/main.cpp`,
  `src/bindless.{h,cpp}`, `src/meshlet.{h,cpp}`, `src/scene.{h,cpp}`,
  `src/stb_image_impl.cpp`, `src/vma_impl.cpp`,
  `shaders/{visibility,resolve,tonemap}.{vert,frag}.glsl`,
  `shaders/{cull,hiz_build}.comp.glsl`, `shaders/pbr.{vert,frag}.glsl`
  (legacy, compiled but unused), `shaders/triangle.{vert,frag}.glsl`
  (legacy, not compiled), `assets/DamagedHelmet.glb`, `README.md`,
  `ROADMAP.md`, `PROJECT_CONTEXT.md`, `.gitignore`.
- Next milestone: **Phase 5 camera & feel** — spring-damper FPS camera,
  physics (Jolt), audio (miniaudio). Phase 3A/3B (HDRI sky + IBL, RT
  BLAS/TLAS + 1-SPP shadows), Phase 4 (auto-exposure, AgX, lens/sensor),
  and adjustable optics/lighting settings with F5 hot-reload are DONE and
  verified (`build/phase4_check.png`, `build/phase4_adapted.png`, zero
  validation errors). Plan: `ROADMAP.md`.

## Phase 2 verified details (do not regress)

- meshoptimizer `v0.22` via FetchContent (`MESHOPT_BUILD_DEMO_TOOLS`,
  `MESHOPT_BUILD_GLTFPACK`, `MESHOPT_BUILD_SHARED_LIBS` OFF); target
  `meshoptimizer`.
- Meshlet build: max 64 vertices / 124 triangles (max_triangles must be
  divisible by 4), cone_weight 0, `meshopt_optimizeMeshlet` per meshlet
  with pointers offset by `vertex_offset`/`triangle_offset`.
- `meshlet_cache.vmeshlet` binary format: header magic `VMESHLT1`, version 1,
  vertexCount, indexCount, meshletCount, triangleCount, flatIndexCount;
  then `MeshletDiskRecord { float center[4]; uint triangleStart, triangleCount; }`
  per meshlet, then flat `uint32` indices. Written next to the exe under
  `assets/` on first run and reloaded when counts match.
- Extra Vulkan features required: core `multiDrawIndirect` and
  `geometryShader` (validation requires it because the visibility fragment
  shader uses `gl_PrimitiveID`), plus `VkPhysicalDeviceVulkan12Features::
  drawIndirectCount`. The bindless FrameUBO binding 2 must list
  `VK_SHADER_STAGE_COMPUTE_BIT` in its `stageFlags` (cull/hiz compute read it).
- `FrameUBO` is 352 bytes: viewProj (mat4), cameraPos, lightDir, lightColor,
  `frustumPlanes[6]` (normalized, inside when dot+w >= 0; near plane = row2
  for Vulkan ZO), `screen` (width, height, near, far), `invViewProj`,
  `prevViewProj` (mat4, for motion blur reprojection).
- Renderer module `MeshletRenderer` owns a descriptor set 1 with bindings:
  0 vertex SSBO, 1 meshlet index SSBO, 2 meshlets SSBO, 3 instances SSBO,
  4 visible draws SSBO, 5 indirect commands SSBO, 6 draw count SSBO,
  8 hiZ sampler, 9 16-entry storage-image array (per-mip hiZ views),
  10 previous depth sampler, 11 visibility usampler, 12 HDR sampler,
  13 full hiZ sampler. Pipeline layouts combine set 0 (bindless) + set 1.
- Visibility pass: `R32G32_UINT` clear (0xFFFFFFFF, 0xFFFFFFFF), D32 depth,
  one `vkCmdDrawIndexedIndirectCount`; vertex shader reads visible list via
  `gl_InstanceIndex` (firstInstance=slot), outputs meshlet triangle base +
  instance; fragment writes `(triangleStart + gl_PrimitiveID, instance)`.
- Index buffer is rebuilt in meshlet order (flat global vertex indices) so
  resolve maps triangle ID directly to `indices[tri*3 + k]`.
- Resolve pass: fullscreen fragment shader reconstructs barycentrics by
  re-projecting the 3 vertices with FrameUBO.viewProj, fetches vertex/material
  via storage buffers/bindless set 0, normal mapping from UV derivatives,
  outputs linear HDR (`R16G16B16A16_SFLOAT`); tonemap pass applies ACES to the
  sRGB swapchain. Background constant in resolve is 0.05/0.055/0.06.
- Hi-Z: `R32_SFLOAT` with `floor(dim >> mip)` mip sizes, 16 single-mip views
  bound to the storage-image array, built at end of each frame from the
  current depth (previous-frame depth for next frame's culling); frame 0
  disables occlusion via cull push constant flag. `hiz_build.comp` uses an
  if-chain over 16 constant indices to avoid dynamic image-array indexing.
- Culling: 1 thread per instance*meshlet pair (group 64); sphere frustum test,
  AABB projection + Hi-Z max-depth tile test, atomicAdd draw count, writes
  visible list + indirect command (firstIndex=triangleStart*3, firstInstance=
  slot). Draw count buffer is host-visible/mapped and read for stats.
- Pass order per frame in `recordCommandBuffer`: swapchain
  UNDEFINED->COLOR_ATTACHMENT_OPTIMAL, then `MeshletRenderer::recordFrame`
  (cull -> visibility -> resolve -> tonemap -> Hi-Z build), then existing
  screenshot copy / present barrier. Depth image now has SAMPLED usage;
  vertex/index buffers have STORAGE usage.
- Timestamps: query pool 6 timestamps (start, cull, visibility, resolve,
  tonemap, hiz) with BOTTOM_OF_PIPE writes; results collected next frame /
  at shutdown; prints `[meshlet] GPU profile ...`.
- CLI additions: `--resize-test` resizes the window to 960x540 after 3 frames
  to exercise `recreateTargets`; `--distance-scale F` changes the camera
  distance multiplier (default 2.6).

## Phase 3A/3B verified details (do not regress)

- Sky asset: `assets/sky.hdr` (512x256 procedural equirectangular Radiance
  HDR generated by `tools/gen_sky.py`; sun matches default lightDir
  `(0.4, 0.7, 0.6)`). Loaded with `stbi_loadf`, converted to RGBA16F half
  floats (manual `floatToHalf`), uploaded once.
- IBL generation at startup (`MeshletRenderer::createIblResources`): equirect
  -> env cube (256, 6 layers), diffuse irradiance cube (32), GGX prefiltered
  cube (128, 5 mips = roughness), BRDF split-sum LUT (256, RGBA16F). All
  R16G16B16A16_SFLOAT; samplers: equirect repeat-U/clamp-V linear, cube/lut
  clamp linear. Shaders: `equirect_to_cube.frag`, `irradiance.frag`,
  `prefilter.frag`, `brdf_lut.frag` (reuse `resolve.vert` fullscreen).
- Set 1 bindings 14 envCube, 15 irradianceCube, 16 prefilteredCube, 17 brdf
  LUT, 18 TLAS acceleration structure. Resolve background samples envCube via
  `FrameUBO.invViewProj` (unproject pixel ndc with z=1); surface ambient is
  diffuse irradiance + prefiltered specular * BRDF LUT * AO.
- RT device: selector adds `VK_KHR_deferred_host_operations`,
  `VK_KHR_acceleration_structure`, `VK_KHR_ray_query` with required extension
  features `accelerationStructure = true`, `rayQuery = true`. Probe prints
  `ray tracing features: accelerationStructure=1 rayQuery=1`.
- KHR functions loaded via `vkGetDeviceProcAddr`
  (`vkCreateAccelerationStructureKHR`, `vkDestroyAccelerationStructureKHR`,
  `vkGetAccelerationStructureBuildSizesKHR`,
  `vkCmdBuildAccelerationStructuresKHR`,
  `vkGetAccelerationStructureDeviceAddressKHR`). Scratch alignment from
  `minAccelerationStructureScratchOffsetAlignment` (128 on this GPU).
- BLAS: one per mesh from App's vertex buffer and `meshletIndexBuffer_`; both
  need `SHADER_DEVICE_ADDRESS` + `ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY`
  usage. primitiveCount = `triangleCount_` (15452). TLAS: 81
  `VkAccelerationStructureInstanceKHR` from `instanceModels_` (transpose glm
  column-major), flags `TRIANGLE_FACING_CULL_DISABLE | FORCE_OPAQUE`, built
  once at startup.
- Resolve shader must be GLSL `#version 460` for `rayQueryEXT` with
  `GL_EXT_ray_query` in this glslc. Shadow ray origin `worldPos + N*0.02`,
  flags `gl_RayFlagsOpaqueEXT | gl_RayFlagsTerminateOnFirstHitEXT`, cull mask
  0xFF, tmax 10000; shadow multiplies direct `Lo` only.
- Verification: `--frames 5 --screenshot build/phase3ab_check.png` -> zero
  validation errors; close-up `build/phase3ab_closeup.png` via
  `--distance-scale 0.9`.

## Phase 4 + lighting settings verified details (do not regress)

- Post chain order per frame: cull -> visibility -> depth barrier (depth now
  sampled by post/hiz) -> resolve (HDR) -> exposure histogram compute ->
  exposure adapt compute -> post/tonemap (swapchain) -> Hi-Z build. The
  final pass (`tonemap.frag`, GLSL 460) does motion blur (depth reprojection
  with prevViewProj), barrel distortion, radial CA, exposure, AgX (or ACES
  fallback), vignette, grain.
- Auto exposure: `histogramBuffer_` 256 uint bins zeroed each frame via
  `vkCmdFillBuffer` + transfer->compute barrier before
  `exposure_histogram.comp`; `exposure_adapt.comp` skips bin 0, computes
  log-average luminance, and adapts `exposureBuffer_` with
  adaptDarkSpeed when target > exposure (stepping into darkness) and
  adaptBrightSpeed when target < exposure. Initial exposure = 0.6.
  Exposure state is host-visible/mapped and reported in GPU profile line.
- Set 1 bindings now: 0-6 buffers, 8 hiZ, 9 storage-image array, 10 depth,
  11 visibility, 12 HDR, 13 hiZFull, 14 envCube, 15 irradiance, 16 prefiltered,
  17 brdfLUT, 18 TLAS, 19 histogram, 20 exposure state, 21 optics params,
  22 lighting params. Descriptor layout has 22 entries; pool sizes
  STORAGE_BUFFER=11, COMBINED_IMAGE_SAMPLER=9, STORAGE_IMAGE=16,
  ACCELERATION_STRUCTURE=1. Fragment shader reads exposure buffer as
  `readonly` (fragmentStoresAndAtomics is not enabled).
- `OpticsSettings` (meshlet.h) -> `GpuOpticsParams` 64 bytes at binding 21,
  host-mapped buffer updated from CPU every frame via `updateOpticsBuffer()`.
  Defaults in `assets/optics.cfg`; `--optics key=value` CLI overrides;
  `--optics-config path`. Keys: autoExposure, exposureKey, exposureBias,
  adaptBrightSpeed, adaptDarkSpeed, histogramMinLog, histogramMaxLog, agx,
  distortion, distortionK1/K2, chromaticAberration,
  chromaticAberrationStrength, motionBlur, motionBlurStrength,
  motionBlurSamples, grain, grainStrength, vignette, vignetteStrength.
- `LightingSettings` (meshlet.h) -> `GpuLightingParams` 64 bytes at binding 22,
  host-mapped buffer updated via `updateLightingBuffer()`. Defaults in
  `assets/lighting.cfg`; `--lighting key=value` CLI overrides;
  `--lighting-config path`. Keys: sunAzimuth, sunElevation, sunIntensity,
  sunColor (r,g,b or three space-separated), sunColorR/G/B,
  sunAngularRadius, iblIntensity, skyRotation, rtShadowsEnabled,
  rtMaxDistance, giEnabled, giIntensity, giSamplesPerPixel,
  denoiserEnabled, temporalHistoryWeight. giEnabled/giIntensity/
  giSamplesPerPixel/denoiserEnabled/temporalHistoryWeight are exposed and
  plumbed to the GPU buffer but reserved for Phase 3C/3D (no GI/NRD pass yet).
- Sun direction is computed on CPU in App::updateFrameUBO from lighting
  azimuth/elevation and written into FrameUBO.lightDir/lightColor; MeshletRenderer
  also computes it into the lighting buffer. Resolve uses lighting buffer for:
  skybox rotation (`skyRotation` around +Y), IBL ambient/skybox multiplier
  (`iblIntensity`), rt shadow toggle (flags bit 0), shadow tmax (`rtMaxDistance`),
  and soft penumbra: if `sunAngularRadius > 0.0005` it traces 4 jittered cone
  rays per pixel (hash from pixel coords); otherwise one hard ray.
- F5 in the SDL event loop sets `opticsReloadRequested_`; the next frame
  reloads BOTH `assets/optics.cfg` and `assets/lighting.cfg` (re-applying CLI
  overrides) and updates meshlet_.setOptics/setLighting, printing the reloaded
  settings. App measures real frame delta with SDL_GetPerformanceCounter and
  calls meshlet_.setDeltaTime(dt) for exposure adaptation (clamped 0.0001..0.1 s).
- CLI: `--optics`, `--optics-config`, `--lighting`, `--lighting-config`.

## Phase 1 verified details (do not regress)

- Dependencies added via FetchContent: fastgltf `v1.0.3` with
  `FASTGLTF_DOWNLOAD_SIMDJSON` + `FASTGLTF_DOWNLOAD_SIMDUTF`, GLM `1.0.3`,
  stb at commit `21866938dc8288aec83f31bb02e655a0d3847cd7`
  (`SOURCE_SUBDIR "no-cmake"`). `src/stb_image_impl.cpp` defines
  `STB_IMAGE_IMPLEMENTATION` and `STB_IMAGE_WRITE_IMPLEMENTATION`.
- Vulkan 1.2 feature chain requested at device creation:
  `bufferDeviceAddress`, `descriptorIndexing`, `runtimeDescriptorArray`,
  `descriptorBindingSampledImageUpdateAfterBind`,
  `descriptorBindingPartiallyBound`, `descriptorBindingVariableDescriptorCount`,
  `shaderSampledImageArrayNonUniformIndexing`. The capability probe prints
  each as `bindless features: ...`.
- Bindless global set 0: binding 0 `sampler2D textures[]`
  (UPDATE_AFTER_BIND, partially bound, variable count), binding 1
  `GpuMaterial` storage buffer array, binding 2 `FrameUBO`. Slots 0..2 are
  reserved for default textures (white sRGB, white linear, flat normal);
  scene textures start at slot 3.
- `GpuMaterial` is 64 bytes and matches the std430 layout in
  `pbr.frag.glsl`.
- Texture upload path: stb_image decode to RGBA8 -> VMA image -> full mip
  chain -> barrier to `SHADER_READ_ONLY_OPTIMAL` -> descriptor array slot.
- GLB embedded images arrive as `fastgltf::sources::BufferView`;
  `fastgltf::DefaultBufferDataAdapter` already returns the bufferView slice,
  so do NOT offset/subspan it a second time.
- `updateFrameUBO()` is called from `drawFrame()` before recording; if it is
  ever skipped the viewProj stays zero and the screen renders only the clear
  color.
- CLI: `--frames N`, `--model path.glb`, `--screenshot out.png` (copies the
  swapchain image to a host-visible buffer before present, writes PNG),
  `--orbit`. Camera: arrow keys orbit, W/E zoom in, S/- zoom out, Esc/close
  exits.
- SDL3 scancode is `SDL_SCANCODE_EQUALS` (not `SDL_SCANCODE_EQUAL`).
- GLM helpers used by `scene.cpp` need explicit includes:
  `glm/gtc/matrix_transform.hpp` and `glm/gtc/quaternion.hpp`.

## Verified API/version decisions (do not regress)

- Dependencies pinned via `FetchContent` (shallow git tags, network on first
  configure):
  - SDL3 `release-3.4.22` (static: `SDL_SHARED OFF`, `SDL_STATIC ON`,
    `SDL_TEST_LIBRARY OFF`, `SDL_TESTS OFF`, `SDL_EXAMPLES OFF`, `SDL_INSTALL OFF`)
  - vk-bootstrap `v1.4.371`
  - VMA `v3.5.0`
- SDL3 entry point: `#include <SDL3/SDL.h>`, `#include <SDL3/SDL_main.h>`,
  plain `int main(int, char**)`. No `SDL_MAIN_HANDLED`, no separate SDL main lib.
- SDL3 API in use: `SDL_Init(SDL_INIT_VIDEO)` (bool), `SDL_CreateWindow(...,
  SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY)`,
  `SDL_Vulkan_GetInstanceExtensions(Uint32*)` -> `const char* const*`,
  `SDL_Vulkan_CreateSurface(window, instance, nullptr, &surface)` (bool),
  `SDL_Vulkan_DestroySurface(instance, surface, nullptr)`,
  `SDL_GetWindowSizeInPixels` (bool), `SDL_PollEvent` (bool),
  `SDL_GetBasePath()` (const char*, cached, **do not free**).
- vk-bootstrap details:
  - `InstanceBuilder`: `set_app_name`, `set_engine_name`,
    `require_api_version(1,3,0)`, `enable_extensions(std::vector<const char*>)`,
    `set_headless(true)` (only to stop vk-bootstrap appending its own surface
    extensions — vk-bootstrap does not dedupe, while SDL already provides
    `VK_KHR_surface` + platform surface), `request_validation_layers`,
    `use_default_debug_messenger`.
  - `SystemInfo::get_system_info()` -> `validation_layers_available`,
    `debug_utils_available` (request validation only in Debug via `#ifndef NDEBUG`).
  - `PhysicalDeviceSelector`: `set_surface`, `set_minimum_version(1,3)`,
    `require_present(true)` (needed because instance was created "headless"),
    `set_required_features_13(VkPhysicalDeviceVulkan13Features{ dynamicRendering, synchronization2 })`,
    `prefer_gpu_device_type(discrete)`, `allow_any_gpu_device_type(true)` fallback.
  - `DeviceBuilder(phys).build()`. Do **not** add `VK_KHR_swapchain` manually:
    `DeviceBuilder` pushes it when a surface is set and would duplicate it.
  - `SwapchainBuilder{vkbDevice, surface}` (desired extent, B8G8R8A8_SRGB +
    R8G8B8A8_SRGB fallback, `FIFO`, color-attachment usage, min image count 2).
    `Swapchain::get_images()`, `get_image_views()`, `image_format`, `extent`,
    `swapchain`.
  - Swapchain image views and swapchain are destroyed manually in
    `TriangleApplication::destroySwapchain()` (do not also call
    `vkb::destroy_swapchain`, which would double-destroy the views).
  - VMA needs `VMA_IMPLEMENTATION` in exactly one TU: `src/vma_impl.cpp`.
- Shaders: GLSL 4.50 -> `glslc --target-env=vulkan1.3 -O` ->
  `build/windows-x64-debug/generated/shaders/*.spv`, copied to
  `build/windows-x64-debug/shaders/*.spv`, loaded at runtime from
  `SDL_GetBasePath() + "shaders/..."`.
- Frame model: one frame in flight (single command pool/buffer, one fence,
  `imageAvailable`/`renderFinished` semaphores). Swapchain recreated on
  `VK_ERROR_OUT_OF_DATE_KHR` / `VK_SUBOPTIMAL_KHR` / `SDL_EVENT_WINDOW_RESIZED`
  / `SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED`; zero-size (minimized) frames skipped.
  Out-of-date acquire returns before resetting the fence and leaves
  `swapchainDirty = true`; recreate waits for device idle first.
- Swapchain image barriers: `UNDEFINED -> COLOR_ATTACHMENT_OPTIMAL` before
  rendering, `COLOR_ATTACHMENT_OPTIMAL -> PRESENT_SRC_KHR` after; semaphore
  wait mask at `COLOR_ATTACHMENT_OUTPUT`.
- Swapchain format is sRGB, shaders write linear color, clear color is linear.
- Pipeline: dynamic rendering (`renderPass = VK_NULL_HANDLE`,
  `VkPipelineRenderingCreateInfo` in `pNext`), dynamic viewport + scissor,
  no depth, cull none. Recreated when the swapchain format changes.
- Multi-config exe location forced with `RUNTIME_OUTPUT_DIRECTORY[_<CONFIG>]`
  to `${CMAKE_BINARY_DIR}` (so `build/windows-x64-debug/vk_triangle.exe`).
- Validation stays on in Debug (`NDEBUG` is defined only in Release by MSVC).

## Environment notes (this machine)

- VS Build Tools 2022 (17.14) with C++ workload -> `Visual Studio 17 2022`
  generator works; MSVC 19.44, Windows SDK 10.0.26100.
- CMake 4.3.1.
- `vulkan-1.dll` present in `C:\Windows\System32` (GPU driver runtime).
- LunarG Vulkan SDK **1.4.370.0 installed system-wide** at
  `C:\VulkanSDK\1.4.370.0` (`VULKAN_SDK` set in the registry; terminal
  processes spawned by the agent may not inherit it, so pass
  `-DVULKAN_SDK=C:/VulkanSDK/1.4.370.0` when configuring from the agent).
  `CMakeLists.txt` also accepts a project-local `.tools/VulkanSDK/`.
- First configure needs github.com (FetchContent clones SDL3, vk-bootstrap,
  VMA).
- TRELLIS.2 image-to-3D toolchain: env on `D:/tools/trellis2` (venv python 3.12,
  torch 2.9.1+cu128, extracted CUDA 12.8 nvcc under `D:/tools/trellis/cuda12.8`,
  flash-attn wheel + triton-windows, nvdiffrast/FlexGEMM/CuMesh/o-voxel built
  from source with the Windows patches in `tools/patches/`), source in
  `external/TRELLIS2`; see `docs/TRELLIS.md` and `tools/trellis_setup.ps1`.

## Build commands

```powershell
cmake --preset windows-x64-debug
cmake --build --preset windows-x64-debug
.\build\windows-x64-debug\vk_triangle.exe
```

## Known pitfalls

- Never pass SDL's instance extensions **and** let vk-bootstrap add surface
  extensions (duplicates). Keep `set_headless(true)` + explicit
  `require_present(true)`.
- Never `add_required_extension(VK_KHR_SWAPCHAIN_EXTENSION_NAME)`.
- Never `SDL_free` the pointer from `SDL_GetBasePath()`.
- Do not use SDL2 APIs `SDL_Vulkan_GetDrawableSize` / 3-arg
  `SDL_Vulkan_CreateSurface`; SDL3 signatures differ (see above).
- Do not put glslc output directly in the exe dir with a copy into the same
  dir (avoid same-file copy); stage then copy.
- Empty/zero-area window: skip rendering, keep swapchain dirty.
- `glslc` needs `-fshader-stage=<vert|frag>` for `.glsl` files (it only infers
  the stage from the extension). The CMake shader rule derives the stage from
  the `triangle.vert` / `triangle.frag` name suffix.
- MSVC Debug defaults to `/Zi` + `mspdbsrv`, which fails with
  `error C1902: Program database manager mismatch` under the sandboxed
  terminal. `set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT Embedded)` in
  `CMakeLists.txt` switches to `/Z7` (no PDB server); keep it.
- FetchContent needs `GIT_SUBMODULES ""` (SDL3, vk-bootstrap, VMA): the
  default recursive submodule update spawns Git-for-Windows `sh.exe`, which
  the sandbox blocks.

## Latest milestone

- Dynamic weather system (presets, blended WeatherState, procedural clouds and
  moving cloud shadows, overhead rain-depth map for dry interiors, wetness and
  puddles, GPU rain streaks, optional 3D LUT) and parallax occlusion mapping
  with heightfield self-shadowing and height-coupled puddles are implemented.
  See `ISSUES.md` for the configurability audit, gate captures, timings and
  validation status.

## Slice 3 — Dynamic World (Stage A + Stage B landed)

- **Config/CLI/F5:** `RenderSettings` now carries `sceneMode` (`--scene sandbox|sponza`),
  `sceneManifestPath` (`--scene-file`), `sceneManifestSavePath` (`--scene-save`),
  `assetSrcDir`, `assetCookedDir`, `chunkSize`, `chunkGridSize` alias
  (`--chunk-grid X,Y,Z` -> chunkGridX/Y/Z), `terrainSeed`, `maxDirtyChunksPerFrame`,
  `sandboxBodyCount` (default 128), `physicsSubstepDt`, `sandboxScriptedDemo`,
  `triplanarScale`, `slopeThreshold`, `cavityStrength`. Wired through
  `assets/optics.cfg`, `assets/lighting.cfg`, `--render-config`, CLI overrides and
  F5 reload. Grid/chunk/voxel/seed/body-count/manifest changes rebuild sandbox
  resources and refresh the descriptor set in place.
- **Thin Asset & Scene Contract:** `src/asset_contract.{h,cpp}` adds `AssetID` /
  `MeshHandle` / `AssetRegistry`, `AssetMeta` `.meta.json` parser, primitive mesh
  generators, and deterministic `SceneManifest` JSON save/load with FNV-1a hash.
  Sidecars live in `assets_src/sandbox/{box,sphere,capsule}.meta.json`; `assets_cooked/`
  is reserved for the future headless cooker. Sandbox primitives share one BLAS per
  unique mesh via TLAS instance transforms; terrain chunks are registered as assets too.
- **Chunked SDF + DC:** `src/sdf_world.{h,cpp}` implements 6x3x6 chunks sampled at
  33^3 with overlap, seeded rolling hills + ridge/overhang + flat pad, and runtime
  `carveSphere`/`addSphere`/`carveBox` CSG appended to the manifest. Dual Contouring
  uses QEF with central-difference gradients and Surface Nets fallback, seam-owned
  face emission, outward winding, degenerate culling and baked cavity into vertex UV.x.
- **Triplanar PBR:** `resolve.frag.glsl` flags terrain material (`GpuMaterial.pad1 & 1`)
  and samples base/mr/ao/emissive/normal triplanar with `FrameUBO.terrainParams0`
  (scale, slope threshold, cavity strength); POM is skipped for triplanar and
  `isFoliageOrFabric` (`pad2 & 1`) materials.
- **Live BLAS/TLAS:** `src/accel_struct_manager.{h,cpp}` rebuilds chunk BLASes with
  `PREFER_FAST_BUILD` capped at `maxDirtyChunksPerFrame`, removes empty chunk BLASes,
  retires superseded buffers/AS after 2 frames, and rebuilds the TLAS every frame.
  `onChunkDirty` emits SHaRC invalidation AABBs and requests an overhead rain-depth refresh.
- **Jolt v5.7.0 (Stage B):** CPU-only FetchContent integration (DX12/VK/MTL OFF,
  MSVC `/fp:precise`, single-thread job system for headless determinism). Per-chunk
  static `MeshShape` (`FavorBuildSpeed`) swaps on dirty rebuild; `ActivateBodiesInAABox`
  wakes bodies for crater/tunnel CSG. 128 dynamic bodies use `.meta.json` colliders; transforms and
  previous-frame matrices feed instance buffers for exact rigid motion vectors.
- **Verified gate (1920x1080, 180 frames, deterministic dt, lens drops off):**
  `build/slice3_before_carve.png` (55), `build/slice3_after_carve.png` (120),
  `build/slice3_tunnel_gi.png` (179), `build/sponza_regression.png` (60).
  Manifest `build/sandbox_carved.scene.json` round-trips with identical hash
  `99878e6fecb53e39`, 69/108 active chunks, 107010 unique triangles, 128 bodies
  (56-57 crater bodies), max 4 dirty chunk BLAS builds/frame, 0 validation errors
  across both scenes. GI/NRD runtime dispatch remains pending (2B-1/2B-2).

## Slice 4 — Playable Medieval Showcase Sandbox (Release gate)

- **Real CC0 4K props:** `tools/fetch_cc0_models.py` downloaded 6 Poly Haven CC0 models
  with 4K `nor_gl` texture sets into `assets_src/models/<id>/` (wine_barrel_01,
  treasure_chest, Lantern_01, boulder_01, fern_02, folding_wooden_stool) plus
  `.meta.json` sidecars; manifest records URLs/tris/bounds/sizes in
  `assets_src/ASSETS_MANIFEST.json` (`models[]`). Procedural lathe stand-ins removed.
- **Runtime glTF prop path:** `loadGltfPropMesh()` in `src/scene.cpp` reuses the glTF
  loader with parallel texture decode, byte-LUT box downsample (sRGB-aware),
  normal re-normalisation + G flip, image dedupe and one batched bindless upload per
  model; shared persistent sampler; `SandboxImportedModel` -> `AssetRegistry` ->
  one shared BLAS per model, 19 placed instances share 6 BLASes (88 total BLAS,
  134 TLAS instances default). Model vertices re-centred on bounds centre for Jolt boxes.
- **Closed cave roof:** ridge dome `capH = 9.15 + 0.30*sin` over tunnel ceiling 7.6 m
  gives 1.25..1.85 m solid rock roof along x 15.5..20.5, z -20..20 with a sharp drop
  past the portals; `smoothstepf` now supports descending edges (fixes inverted cap
  regression). Rain streaks depth-test against `viewZTex` so sheltered interiors stay dry.
- **Measured gate (Release 1920x1080, 0 validation errors):** sandbox GPU total 1.526 ms
  (resolve 1.075, taa 0.077), Sponza GPU total 1.366 ms (taa 0.091 vs prior Debug 0.529
  outlier -> cold clocks, not a shader bug). Carve/collapse burst: 14 chunks over 4 dirty
  frames, max 4 BLAS/frame, deferredDestroyed=14, CPU avg 0.840 ms/frame (DC mesh 0.266,
  Jolt 0.210, MeshShape swap 0.086, BLAS 0.043, TLAS 0.234).
- **Inside/outside lens gate:** outside camExposed=1.0 wetness builds 0->0.35, window
  grows; inside keep and cave mouth camExposed=0.0 immediately, wetness 0, gate closed
  (winMin==winMax), drain ramps 0->0.46.
- **Texture budget:** 2048 default = 1002.66 MiB total texture VRAM (~2.3 s texture load),
  4096 = 4010.66 MiB (~2.3 s, faster because downsampling skipped). POM on by default.
- **Persistence:** `build/slice4_roundtrip.scene.json` (ops=3, 66 instances, customAssets=6,
  materialOverrides=1, playerPose) reloads with `--jolt on`, resting-body drift 0.00000 m
  over 60 frames; `build/sandbox_carved.scene.json` backward-compatible load OK.
- **ImGui v1.93.1** panel (F1), live hotkeys (Tab/R/1-0/F5-F8/F11), `--fullscreen on|off`,
  `--run-seconds N`. Full report: `SLICE4_REPORT.md`.
- **Pending:** Slice 5 2B-1/2B-2 hit-material GI + NRD runtime dispatch + SHaRC; Slice 6
  headless KTX2/BCn cooker consuming `assets_src/` 4K originals.

## Slice 4 Polish Pass (Release gate)

- Ingestion: 4 glTF scan archives extracted to gitignored `assets_src/imported_scans/` and
  registered once each (scan_half_timbered_pack_1, scan_eastnor_castle,
  scan_mar_saba_monastery, scan_st_giles_cripplegate) with `.meta.json` sidecars +
  `ASSETS_MANIFEST.json` entries; meshopt decimation budget `maxImportedTriangles=140000`.
  `medieval_banquet_high.zip` inspected and skipped (FBX-only, 147 FBX + 695 4K JPGs, no LODs).
  `.gitignore` excludes megascans_inbox / megascans / imported_scans raw files.
- Sky: periodic integer-hash noise + quintic interpolation removes cloud grid shards;
  smooth cloud-plane projection + horizon fade removes horizon seam; circular sun glow/disc.
- POM: grazing-angle taper (`smoothstep(0.10,0.40,ndotv)`), 5-step binary refinement,
  biased/faded self-shadow, defaults `pomScale 0.028`, `pomShadowStrength 0.55`.
- Defaults: `sandboxBodyCount = 0`, `maxTextureUploadSize = 4096` (2048 fallback),
  wetness masked by `smoothstep(0.05,0.35,geoN.y)`.
- VRAM: 4906.67 MiB textures at 4096 (4096 stays active), 1386.67 MiB at 2048.
- Round-trip `build/slice4_roundtrip.scene.json` (customAssets=10) resting drift 0.0 m.
- Details and still-open items: `SLICE4_POLISH_REPORT.md`.

## Slice 4.5 (partial — pipeline/4K half)

- 4K UHD 3840x2160 capture verified (swapchain + PNG), maxTextureUploadSize default 4096,
  ImGui 2x DPI scaling. 4K GPU: sandbox total 5.3-6.8 ms (resolve 4.3-5.0, taa 0.47),
  Sponza total 4.50 ms (resolve 2.74, taa 0.379); 0 validation errors.
- Lazy scan boot: default sandbox registers no scans (logs `[scan] lazy`), boot 11.0s -> 5.0s,
  texture VRAM 4906.67 -> 4010.66 MiB @4096; `--preload-scans on` or a scene manifest loads them.
- `tools/fbx_to_glb.py` (Blender 5.3 headless) + 3 converted banquet GLBs (5.0k/5.0k/7.0k tris,
  3x 4K each) registered in manifest/importedScans and placed inside the keep when loaded.
- Quick polish: slabs raised +5cm, aged_oak UV 1.8 m, per-instance kit UV origin hash.
- Full editor workspace (toolbar/outliner/inspector/gizmo/undo/play-stop/picking/asset drawer/
  zip-FBX browser/templates) is still pending; see SLICE4_5_REPORT.md.

## Placement System, Visible Build Grid, Snap-Anti-Overlap, Tab Inventory

- **Placement solver** (`MeshletRenderer::sandboxComputePlacement` / `sandboxPlaceComputed`):
  crosshair raycast -> snapped XZ (`buildGridSize`) -> support height from a downward
  Jolt raycast -> oriented AABB (OBB) SAT overlap check against every placed body -> SDF
  terrain-embed check -> ring search (`snapSearchCells`, default 3) for the nearest
  collision-free snapped cell when the aimed cell is occupied. Ghost reports
  `ok` / `occupied` / `inside terrain`, never places overlapping pieces.
- **Rotation & direction:** R +90 deg, Shift+R -90 deg, mouse wheel rotates in
  `rotateStepDeg` steps (15 deg default, works held), LMB places with the current ghost
  direction. Aiming at a vertical face mounts the piece flush against that face and
  auto-orients walls along it (`snapAlignToFace`). V toggles fly/walk (Tab is now the
  inventory).
- **Visible floor grid + translucent ghost** drawn on the ImGui background draw list over
  the live 3D view (`buildOverlay`, interactive default on; headless captures stay clean
  unless `--build-overlay on`). Grid is centered on the ghost floor plane (minor/major
  lines every 4 cells + axis highlight), ghost is green (valid) / red (blocked) with
  shaded faces, wireframe edges and crosshair reticle.
- **Tab inventory quick menu** (`buildImGuiInventory`): 4-column card grid of all placeable
  palette blocks with software-rasterised isometric previews (real mesh silhouettes, 96px
  thumbnails uploaded once through the ImGui Vulkan pool, using bindless average albedo
  colours), search box, `1-9/0` key badges, click to select. Open inventory shows the
  cursor and blocks game clicks/hotkeys (WantCaptureMouse isolation).
- **New settings/config/CLI knobs:** `rotateStepDeg=15`, `snapSearchCells=3`,
  `snapOverlapEpsilon=0.02`, `snapTerrainClearance=0.3`, `snapAlignToFace=true`,
  `buildOverlay=true`, `imguiInventoryOpen=false` in `lighting.cfg`/`optics.cfg`;
  CLI `--build-overlay on|off`, `--rotate-step N`, `--snap-search-cells N`,
  `--inventory-open on|off`; scripted test hotkey `b` triggers the primary build action.
- **ImGui descriptor pool fix:** pool now provides `SAMPLED_IMAGE` (256) + `SAMPLER` (32)
  descriptors (maxSets 288) matching the v1.93.1 backend layouts; Debug validation run
  reports 0 VUIDs / 0 warnings across sandbox (inventory + overlay + scripted placement)
  and sponza.
- **Tests:** headless overlay/placement captures `build/place_overlay.png`,
  `build/place_demo_1080p.png`, `build/inventory_demo_1080p.png`; scripted placements log
  `[sandbox] placed ... [face-aligned] [snapped nearby]`; Release build green, 1080p
  Sponza regression green.

## Placement Follow-up: Pitch/Roll/Flip + Level, Gap-Free Snapping

- **Orientation:** placement supports full 3-axis rotation (`Ry(yaw) * Rx(pitch) * Rz(roll)`):
  R / Shift+R yaw 90, X / Shift+X pitch 90, Z / Shift+Z roll 90 (standing a lying beam),
  F flips 180 deg, wheel rotates yaw in `rotateStepDeg` steps; ImGui has buttons + reset.
  Rotation is stored in the placed body/manifest transform and the ghost/OBB/overlap
  checks are fully 3D (15-axis SAT), so rolled/pitched pieces collide correctly.
- **Body-aware snapping:** raycast resolves the hit body via `raycastHitOwner`.
  * Vertical faces: candidate mounts flush on the hit body's own face axis (works for
    rotated pieces), auto-yaw aligned to the face, tangential lattice anchored to the hit
    body centre; bottoms align to the hit body bottom when heights match (leveled rows).
  * Top faces: candidate stacks on the exact hit-body top plane using the hit body's
    local axes with piece-sized lattice steps (edges line up, no overhang, no gaps).
  * Ground: piece-sized lattice steps (`grid * round(extent/grid)`) so 2 m walls snap
    to even centres and tile edge-to-edge.
  * Nearby-cell fallback slides in exact footprint extents along the piece's own axes
    (long axis first, then short axis flush back-to-back) - never leaves grid gaps.
- **Verified:** scripted rows place at y=1.50 consistently, z=-2.00/-2.40/-1.60 flush
  back-to-back (0.4 m thickness touching), top-stack at y=4.50 exactly on wall top,
  rotated beams stand upright at y=1.00; Debug validation 0 VUIDs/warnings for sandbox
  (inventory + overlay + scripted placement/roll/pitch) and sponza.

## Phase 6 L19 Packaging (2026-12-24)

- `src/asset_pack.h/.cpp` implements the cooked `.vkasset` container: magic `VKASSET1`,
  type (image/HDR/blob), dimensions, plaintext/payload sizes, nonce, HMAC-SHA256 over
  header+nonce+ciphertext and an XOR keystream payload. Tamper/size/version checks run
  before decrypt and fail with `asset pack tamper check failed`.
- Runtime loaders: `scene.cpp` decodes `.vkasset` image packs through
  `stbi_load_from_memory`; `sky_pipeline.cpp` decodes HDR packs through
  `stbi_loadf_from_memory`; `main.cpp` probes `.vkasset` textures/swatches and falls back
  to `assets/sky.vkasset`. Cooked GLBs embed all buffers and resized images.
- `tools/package_release.py` (documented in `packaging/README.md`) is the one-command
  release build: cooks seed textures/models/packs/sky, writes a signed
  `package_manifest.json` with source/licence/orderNumber per asset (fails on missing or
  unverified fields), verifies no source/editor files are shipped, supports `--smoke` on
  an isolated copy, `--self-test`, and `--make-update` deltas.
- Evidence 2026-12-24: `build/package/vk_triangle` 190 MB, 29 assets, 144 files, 62
  encrypted packs; `build/tests/l19_package_build.log`, `l19_package_verify.log` PASS,
  `l19_package_tamper.log` and `l19_package_tamper_runtime.log` reject a flipped byte,
  `l19_package_boot.log` + `l19_package_boot_old_save.log` boot exit 0 on the isolated copy
  and load v2 save hash fa51ad04f139787d, `l19_debug_cooked_smoke.log` Debug validation
  0 VUID. Release and Debug builds pass. The three banquet packs are excluded until their
  licence row stops saying verify.

## Phase 6 L17a Photo Mode (2026-12-24)

- `RenderSettings` adds `photoMode`, `photoDof`, `photoFocusDistance`, `photoFstop`,
  `photoGrade` (none/warm/cool/film/mono) and `photoSlowMotion`, parsed from the optics
  config/CLI, exposed in Graphics & Optics, toggled with P, and shown in a HUD-hiding
  Photo mode overlay.
- `meshlet.cpp` packs DOF/photo/grade flags in optics bits 11-15 and focus/f-stop in the
  two spare optics floats. `shaders/tonemap.frag.glsl` adds a 28-tap golden-angle disc
  depth of field driven by `viewZTex` with foreground weighting, plus five display-space
  final grades applied after the black point.
- While photo mode is on, `main.cpp` scales simulation `frameDt` by `photoSlowMotion`
  (clamped 0.05..1.0).
- Evidence: `tools/tests/phase6_photo_mode.json` PASS, `build/tests/phase6_photo_mode.log`
  + `.png`, overlay capture `phase6_photo_mode_ui.png`, DOF on/off sharpness comparison
  (`phase6_photo_mode_film.png` 2.21 vs `phase6_photo_mode_nodof.png` 5.93 background),
  film-warmth comparison (`phase6_photo_grade_none.png` 3.34 vs film 7.18), and Debug smoke
  `phase6_photo_mode_debug.log` exit 0 with 0 VUID. Frame generation remains open (L17b).

## Phase 6 L14a Pier and Shore (2026-12-24)

- Imported CC0 Poly Haven `modular_wooden_pier_8k` with `tools/import_polyhaven_batch.py`
  (`--prefix zzzz_ --max-size 1024`) into `assets_src/packs/zzzz_modular_wooden_pier`
  (3.7 MB, 7 nodes, 84,780 tris, 2 materials/6 textures, meta sidecar + manifest entry;
  sorted last so existing pack IDs do not shift).
- `projects/templates/pier_shore.scene.json`: flat terrain with a carved basin (carveBox),
  pinnable custom asset id 4904 for the pier, wetness and puddle amount 1.0 so the basin
  reads as water, pier at the shore edge. `meshlet.cpp` now compares customAssets source
  paths with normalized slashes so forward-slash scene paths match native paths.
- Evidence: `tools/tests/phase6_pier_shore.json` PASS (38.8 s), `build/tests/phase6_pier_shore.log`
  (manifest hash 3a4c530d0a368729, asset 4904 tris 84780, saved environment applied,
  180 frames), capture `build/tests/phase6_pier_shore.png`, Debug smoke
  `phase6_pier_shore_debug.log` exit 0 with 0 VUID.

## Phase 6 L14b Classic Great Hall (2026-12-24)

- `tools/import_great_hall.py` converts the instructed `Classic+Great+Hall+Exported+formats.zip`
  GLB in Blender 5.3 headless: joins 3,201 mesh instances (13.46M tris), removes the
  surrounding tree/leaf/grass/gravel/ground/transparent slots (leaves were ~95% of the
  vertices and decimated into blobs), decimates the building/interior to 400,000 tris,
  caps textures at 1024, grounds/centres and exports
  `assets_src/packs/zzzz_classic_great_hall/classic_great_hall.glb` (56 MB, 18 materials,
  30 textures) with a meta sidecar setting maxTriangles 400000.
- `projects/templates/great_hall.scene.json` places the asset through stable custom asset
  id 8120 at y=24.03 on flat terrain. The earlier small keep/table preview remains renamed
  `banquet_table.scene.json` (props pinned via customAssets 8100-8108/8110-8115) and is
  not counted as Great Hall.
- Evidence: `tools/tests/phase6_great_hall.json` PASS (36.0 s), `build/tests/phase6_great_hall.log`
  (hash 7e1f1896ee46def3, asset 8120 tris 400000, 30 frames), interior capture
  `phase6_great_hall.png` / `l14_great_hall_interior.png`, exterior `l14_great_hall.png`,
  conversion log `l14_great_hall_convert.log`, Debug smoke `phase6_great_hall_debug.log`
  exit 0 with 0 VUID.

## Phase 6 L14c1 Gothic Library (2026-12-24)

- Converted the instructed `SHC+Gothic+Library+1.2+cc0.zip` GLB with the same Blender
  pipeline (`--exclude Material.001` backdrop): 1,293 mesh instances / 1.49M tris joined,
  decimated to 349,999 tris, textures capped 1024, grounded and centred ->
  `assets_src/packs/zzzz_gothic_library/gothic_library.glb` (36 MB, 10 materials, 22
  textures) plus meta maxTriangles 350000.
- `projects/templates/gothic_library.scene.json` places it via stable custom assetId 8121
  at y=11.38 on flat terrain. Evidence: `tools/tests/phase6_gothic_library.json` PASS
  (44.2 s), `build/tests/phase6_gothic_library.log` (hash e49cb61937b619c7, asset 8121 tris
  349999, 24 frames), interior capture `phase6_gothic_library.png` (chair, bookcases, stained
  glass, wood floor), exterior `l14_gothic_library.png`, conversion log
  `l14_library_convert.log`. Debug smoke was killed at startup twice by the parallel agent
  (no crash dump); Release test passes. Remaining L14c2: dungeon, palace and horizon.

## Phase 6 L14c2 Dungeon (2026-12-24)

- New `tools/import_dungeon_room.py` (Blender 5.3 headless) converts
  `D:/ASSETS/DungeonAndPropsPack.blend` (135 mesh pieces: stone walls, floors, doors,
  pillars, shelves, tables, banners, props; the blurred 135 MB EXR world HDRI is ignored)
  into `assets_src/packs/zzzz_dungeon/dungeon_room.glb` (66 MB, sha256
  4f573af8664b9580..., 135,690 tris, 13 materials, 40 textures capped 1024, bounds
  12.40 x 5.01 x 12.40 m) plus `zzzz_dungeon.meta.json` (maxTriangles 140000).
- `projects/templates/dungeon.scene.json`: valley_ridge terrain with a carveBox basin,
  stable custom assetId 8122 at y=-1.5, a quarter-turned second copy of the same modular
  set at y=-1.51 so the walls close on all four sides, and `stone_wall_door` assetId 3003
  at z=9.35 as the entry. Evidence: `tools/tests/phase6_dungeon.json` PASS (39.5 s),
  `build/tests/phase6_dungeon.log` (manifest hash 20f6fc9dc534173d ops=1 instances=3,
  asset 8122 tris=135690, 24 frames, 0 VUID); captures `phase6_dungeon.png` and
  `l14_dungeon.png` (stone block walls, wall banners, table with goblets and candles,
  bookshelf, benches, chest); Debug smoke `phase6_dungeon_debug.log` exit 0 with 0 VUID.
  Remaining L14: palace and horizon landmarks.

## Phase 6 L14c3 Palace (2026-12-24)

- New `tools/import_palace.py` (Blender 5.3 headless) converts
  `D:/ASSETS/Palace+Inside+.blend`. Its textures pointed at the author's F: drive and were
  missing (all images 0x0, unpacked), so the script rebuilds each material against local
  CC0 sets: aged_oak for dark/light wood, doors, windows and floor; ashlar_stone for
  walls; clay_roof_tiles_02 for the ceiling; flat metal and warm emissive lights. The
  plain outer backdrop box (material Material.001, object Cube.015) is dropped, the
  remaining 22 meshes are joined (85,452 tris), UVs are cube-projected at 2 m world scale
  (original UVs stretched one tile over whole walls), textures capped 1024 ->
  `assets_src/packs/zzzz_palace/palace.glb` (8.3 MB, sha256 eb7bdb2a0cfb8e5d..., 11
  materials) plus `zzzz_palace.meta.json` (maxTriangles 100000).
- `projects/templates/palace.scene.json` places it via stable custom assetId 8123 at y=0
  on flat terrain. Evidence: `tools/tests/phase6_palace.json` PASS (44.1 s),
  `build/tests/phase6_palace.log` (manifest hash 26cf9091aa0513bb ops=0 instances=1,
  asset 8123 tris=85452, 24 frames, 0 VUID); captures `phase6_palace.png` and
  `l14_palace.png` (long stone hall, timber ceiling beams, arched light opening,
  chandeliers, wall sconces); `l14_palace_exterior.png` shows the windowless interior
  shell from outside; Debug smoke `phase6_palace_debug.log` exit 0 with 0 VUID. Note: the
  instructed Palace+Inside+ asset is a windowless interior shell; exterior detail is not
  present in the source. Remaining L14: horizon landmarks.

## Phase 6 L14d Horizon landmarks (2026-12-24)

- New `projects/templates/horizon_landmarks.scene.json` places the two instructed scans
  as out-of-reach skyline landmarks on the procedural horizon ring (r ~1790 m,
  valley_ridge terrain): eastnor_castle (custom assetId 8124, scale 0.15, bulk ~300 m
  wide) at (1550.2, 160.13, 895.0) and mar_saba_monastery (custom assetId 8125, scale 5.0)
  at (-895.0, 105.0, 1550.2).
- Engine change: `eastnor_castle.meta.json` and `mar_saba_monastery.meta.json` now set
  supportTag `landmark`; `src/meshlet.cpp` treats landmark assets like the horizon skirt
  (cullDist 0, single LOD, TLAS always on) in both rebuild paths, so they stay visible
  past the 450 m far draw distance. `tools/horizon_probe.py` mirrors the ring formula to
  pick the seat heights; `tools/scan_extent.py` reports robust scan extents.
- Evidence: `tools/tests/phase6_horizon.json` PASS (40.0 s),
  `build/tests/phase6_horizon.log` (hash 51bad3da3a9a9fde ops=0 instances=2, assetId=8124
  tris=139998, assetId=8125 tris=160658, 24 frames, 0 VUID); captures
  `phase6_horizon.png` and `l14_horizon_castle.png` show the castle ruin silhouette with
  turrets on the ridge line against the low sun; `l14_horizon_monastery.png` shows the
  seated monastery, which still reads as a low slab because of cropped photogrammetry
  edges. Debug smoke `phase6_horizon_debug.log` exit 0 with 0 VUID; phase6_dungeon rerun
  PASS after the meshlet change. All L14 content is now complete.

## Phase 6 L15a terrain cell streaming (2026-12-24)

- `RenderSettings::chunkStreamRadius` (optics key `chunkStreamRadius` / `streamRadius`, ImGui
  slider under LOD & Distance Culling, default 0 = everything resident so existing scenes
  are unchanged). `MeshletRenderer::streamSandboxChunks` (called from `updateSandboxWorld`
  with the camera eye) unloads terrain render cells past `radius*1.25+8` m: frees the
  mesh CPU vertices/indices, removes the BLAS, clears the Jolt chunk shape and marks the
  render geometry dirty; cells closer than `radius+4` m are queued again through
  `SdfWorld::requestChunkRemesh` and re-meshed by `processSandboxDirtyChunks` with a
  budget of 2 reloads / 4 unloads per frame. Re-meshing samples the stored SDF with all
  CSG ops, so damaged cells come back intact; each reload compares its triangle count
  with the pre-unload count (`reloadSame` / `reloadDiff` in the periodic `[stream]` log).
- New CLI `--stream-orbit cx,cy,cz,radius,height,degPerSec` moves the fixed camera on a
  circle for soak runs. New `projects/templates/stream_world.scene.json`: 12x3x12 chunks
  (192 m world, 432 cells, valley_ridge) with a carveSphere crater at (60,2,60) as a
  damaged cell. Evidence: `tools/tests/phase6_streaming.json` PASS (90.5 s),
  `build/tests/phase6_streaming.log` (manifest hash fe07fd0166bbbf06 ops=1 instances=0;
  `[stream]` lines: activeChunks 142-151 of 432, streamedOut 476, streamedIn 265,
  reloadSame=265 reloadDiff=0; 600 frames; 0 VUID), capture `phase6_streaming.png`,
  Debug smoke `phase6_streaming_debug.log` exit 0 with 0 VUID. Still open L15b: 8K hero
  surface texture streaming by distance and the full one-hour 512 m budget soak.

## Phase 6 L16a spreading fire (2026-12-25)

- `RenderSettings::fireSpread` (default true) and `fireSpreadRadius` (default 2.2 m), optics
  keys `fireSpread` / `fireSpreadRadius`, ImGui controls beside Fire burn seconds.
  `MeshletRenderer::updateSandboxFire` now checks at the first burn milestone (char 25%,
  rain damp <= 0.25) every burnable neighbour inside the radius and ignites it with the
  same state as `sandboxIgniteNearest`; the burnable test lives in one shared helper
  (`isBurnableFireMaterial`) used by both paths. Each new fire chains on its own first
  milestone one burn-quarter later, so fire walks along timber at about one body per
  1.5 s of the 6 s burn.
- Evidence: `tools/tests/phase4_fire_spread.json` PASS (69.3 s),
  `build/tests/phase4_fire_spread.log` (spread wooden_door -> window_shutters dist=2.04,
  point lights attached 2, window_shutters char=0.25 milestone=1), capture
  `build/tests/phase4_fire_spread.png` shows both burning pieces on the wall; Debug
  smoke `phase4_fire_spread_debug.log` (110 frames) exit 0 with 0 VUID and the spread
  line. `phase4_fire` and `phase4_fire_rain` still PASS. Still open L16: flooding, snow,
  lightning and volumetric storm clouds.

## Phase 6 L16b storm lightning (2026-12-25)

- `WeatherState::lightningFlash` (0..1) is computed each frame in
  `MeshletRenderer::advanceWeather` when the live weather has rain >= 0.9 and wind >= 8
  (so the plain rain preset with wind 6 never flashes). Each `lightningInterval`
  (default 5 s, optics key `lightningInterval`, toggle `lightningEnabled`) a hash-selected
  start time fires a double pulse (fast 30/s decay plus a 0.09 s secondary pulse).
  main.cpp scales `ubo.lightDir.w` (sun intensity) by 1 + 4*flash and mixes `lightColor`
  toward cool white during the pulse; a flash start logs
  `[weather] lightning flash t=.. peak=.. rain=.. wind=..`.
- Evidence: `tools/tests/phase4_storm_lightning.json` PASS (55.0 s) with
  `lightningInterval=2.0`, log `[weather] lightning flash t=0.70s peak=0.92 rain=1.00
  wind=13.0`, capture `build/tests/phase4_storm_lightning.png` (flash-lit storm wall),
  Debug smoke `phase4_storm_lightning_debug.log` 43 frames 0 VUID; `phase4_fire_rain`
  re-ran PASS with zero lightning lines. Still open L16: flooding, snow and volumetric
  storm clouds.

## Tooling: Microsoft TRELLIS.2 image-to-3D PBR (2026-12-30, replaces TRELLIS 1)

- TRELLIS 1 (source, env, weights, generator) removed; everything now runs
  TRELLIS.2-4B (O-Voxel sparse latents, 512^3-1536^3, PBR output) with a native
  Windows 11 / 16 GB port because upstream is Linux-only / 24 GB.
- `external/TRELLIS2` cloned (MIT) + `tools/patches/trellis2_pr100_windows_build.diff`
  (o-voxel MSVC flags and narrowing fixes).
- Env `D:/tools/trellis2` (outside the repo): torch 2.9.1+cu128, flash-attn 2.8.3
  cu128 wheel, triton-windows 3.5.1, transformers 4.57.1, diffusers 0.35.2,
  huggingface_hub 0.36.0; source builds (MSVC 2022 + CUDA 12.8 nvcc, sm_120)
  of nvdiffrast 0.4.0, FlexGEMM (`tools/patches/trellis2_flexgemm_msvc_template_data_ptr.patch`),
  CuMesh and o-voxel via `tools/trellis2_build_ext.bat`. Upstream gated
  DINOv3 / RMBG-2.0 are replaced by public mirrors (`camenduru/...`) through
  `pipeline_project.json`. Lock at `D:/tools/trellis2/requirements-lock.txt`;
  rebuild with `tools/trellis_setup.ps1`.
- `tools/trellis_generate.py`: image -> `Trellis2ImageTo3DPipeline` (default
  `1536_cascade`, `--steps 12`, texture 4096, decimation target 1M, PBR maps
  base colour + metallic/roughness) with a memory-lean staged sequence (drops
  the flow models before decode, keeps texture voxels on CPU during hole
  filling), 1536 -> 1024 cascade OOM fallback, automatic plain-simplify when
  the 1408/1536 remesh exceeds 16 GB, project axes (yaw 180 -> front +Z),
  base pivot y=0, `verify_glb` (attributes, **both PBR textures**, non-degenerate
  footprint, base Y, height, pivot), meta sidecar with `maxTriangles: 300000`,
  manifest registration. `tools/trellis_batch.py` and `tools/trellis_jobs*.json`
  moved to the same pipeline (per-job `pipeline_type`/`texture`/`decimation`, 4096 px default).
- Verified: `trellis_storage_chest` regenerated with TRELLIS.2 (1536_cascade,
  reduced to 1408 at the token cap, 968,018 source tris, 4096 px PBR maps,
  0.85 m, 74.3 MiB GLB, 0.26 ks sample at 15.8 GiB peak); engine test
  `tools/tests/verify_trellis_asset.json` PASS on the debug engine with
  validation (`decimated 968018 -> 300000`, `materials=1 textures=2`,
  `material 'trellis_storage_chest_pbr': baseColor=240 mr=241`, bounds
  (-0.46 -0.43 -0.37)..(0.46 0.43 0.37)); batch smoke
  `armor_gilded_cross_helm` 1536_cascade PASS (894,634 tris, 4096 px, 89 MiB).
  Details and limits: `docs/TRELLIS.md`.

## World editor: asset tabs, precise placement, projects, fly camera (2026-12-29)

- Asset browser (`Workspace` -> `Assets` tab in `src/main.cpp`): 12 ordered category tabs
  (All, Structures, Buildings, Paths & Ground, Hemlock Forest, Trees & Plants, Rocks & Cliffs,
  Props & Furniture, Food & Decor, Tools & Weapons, Characters & Creatures, Lights, Water & FX)
  drawn as a wrapping strip so every category is visible; `assetBrowserCategory()` assigns every
  palette entry to exactly one tab (Hemlock Forest = tab 4, so Nature mode keeps `classFilter=4`);
  friendly display labels strip `z*_`/`ue_sm_`/`mh_`/`scan_` pack prefixes; script tokens
  `assettabs`, `assettab <n>`, `assetsearch <text>` log/verify the partition. The interactive
  editor (not `--frames` scripted runs) preloads the 42-piece building kit so courtyard/inn/cannon
  pieces are placeable; the dock host starts below the top bar + mode bar (`74 * uiScale`), so the
  mode bar never covers the Workspace tabs or the right panel.
- Precise placement: `MeshletRenderer::sandboxBuildExactPreview` / `sandboxPlaceExact` build a
  preview at an exact base-contact transform (bottom-centre of the rotated/scaled bounds sits on
  the given X/Y/Z, yaw/pitch/roll/scale); the drawer's `Precise placement` section drives the ghost
  and `Place at exact transform` (or LMB with Exact transform on) commits it; script token
  `placeat <asset> <x> <y> <z> [yaw] [pitch] [roll] [scale]`.
- Stairs: sources moved to `D:/Assets/stairs/` (ClassicStair.rar, Stone_Stair_Case.*,
  Stone_staircase_Textures4k.zip) and converted by `tools/import_stairs_assets.py` into
  `assets_src/packs/zzzzzz_stairs_stone` and `assets_src/packs/zzzzzz_stairs_classic` (new packs
  sort last, so existing asset IDs are unchanged).
- Projects (`src/project_manager.{h,cpp}`, drawer `Projects` tab): worlds live in
  `projects/worlds/<slug>.scene.json` + `<slug>.project.json` (name, description, timestamps,
  object count, terrain summary); Save project / Save as copy / New world / Open / Duplicate /
  Rename / Delete; the active project shows a live saved/UNSAVED CHANGES state from the world
  manifest hash; F6 saves an active project through the project system; `projects/worlds/*.scene.json`
  also appear in the hub Scene Selector; script tokens `projectlist`, `projectstatus`, `projectsave`,
  `projectsavecopy`, `projectopen`, `projectnew`, `projectdelete`, `projectrename`,
  `projectduplicate`.
- Fly / editor camera: `updateCamera()` hides and parks the rigged player avatar in every fly,
  fixed-camera and hub path; `viewmodelWanted()` restricts the hand/tool viewmodel to first-person
  walking, so the editor fly view has no player body or hands (token `flycheck`).
- Evidence: `tools/tests/w17_asset_tabs.json`, `w17_hemlock_tab.json`, `w17_stairs_browser.json`,
  `w17_precise_place.json`, `w17_fly_no_avatar.json`, `w17_projects.json`, `w17_projects_ui.json`
  Release PASS on `build/windows-x64-release-work`; Debug validation `w17_world_editor_debug.json`
  PASS with validation layers ON and 0 VUID; unit test `project_manager_test` 37 checks PASS.


## Baked roads across all scenes (2026-12-30, D35)
- Shared road builder `tools/road_bake.py`: Catmull-Rom path, ramp profile (flattenPad corridor), overlapping 2.48 m `zzzz_floor_cobble` tiles fitted to terrain height/pitch/cross-slope roll with a clearance lift so terrain never pokes through the surface, mud body + grass shoulder paintLayer dabs, and `continuity_check` (centre + both sides every 0.2 m; logs gaps/pokes and PASS/FAIL).
- Baked roads: keep_courtyard (spawn -> gate), village_ruins (spawn -> cottage door), palace (spawn -> door) in `tools/gen_kit_templates.py`; castle_village winding hill road spawn -> castle gate (ramp corridor pads) in `tools/gen_castle_village.py`; hemlock street (34 tiles) and hill road (12 tiles) in `tools/gen_castle_town.py`; gothic_cathedral approach and the saved `projects/worlds/singleplayer_keep_courtyard.scene.json` via `tools/bake_scene_roads.py`. Interior floors (palace nave, keep courtyard interior, cathedral floor, banquet table) stay kit `cobble_slab` and are not road-flagged.
- Road gaps: `src/main.cpp` road rim sink now lowers the width-side rims (local X) instead of the along-path ends (local Z; road tiles are yawed with local +Z = travel), so tile joints stay flush; generator clearance lift closes terrain poke-through at joints.
- Evidence: generator `[road] ... gaps=0 pokes=0 -> PASS` logs; Release tests verify_keep_courtyard, verify_village_ruins, verify_palace, verify_castle_village, phase6_play_gothic_cathedral and hc_caps PASS; captures build/tests/verify_keep_courtyard_1_spawn.png, verify_village_ruins_1_spawn.png, verify_palace_1_spawn.png, verify_castle_village_1_spawn.png, phase6_play_gothic_cathedral.png, hc17_hill.png, hc17_street_up.png, hc17_aerial.png.
