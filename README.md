# vk_triangle — Phase 3A + 3B

C++20 + SDL3 + Vulkan 1.3 engine foundation for the "bodycam" photorealistic
FPS. Phases 0-2 plus 3A (HDRI sky + IBL) and 3B (ray tracing setup + BLAS/TLAS
+ 1-SPP ray-traced shadows) are complete.

## Features

- Vulkan 1.3 instance/device via **vk-bootstrap**, **VMA** allocator
- **Dynamic rendering** (no `VkRenderPass` / `VkFramebuffer`)
- `VkPhysicalDeviceVulkan13Features { dynamicRendering, synchronization2 }`
- `VkPhysicalDeviceVulkan12Features`: `bufferDeviceAddress`,
  `descriptorIndexing`, `runtimeDescriptorArray`,
  `descriptorBindingSampledImageUpdateAfterBind`,
  `descriptorBindingPartiallyBound`, `descriptorBindingVariableDescriptorCount`,
  `shaderSampledImageArrayNonUniformIndexing`, `drawIndirectCount`
- Core features: `multiDrawIndirect`, `geometryShader`
- **Ray tracing**: `VK_KHR_acceleration_structure`, `VK_KHR_ray_query`,
  `VK_KHR_deferred_host_operations`; one BLAS per mesh + TLAS for all instances
- **Bindless** set 0: `sampler2D textures[]` array, `GpuMaterial` storage
  buffer, `FrameUBO` (viewProj/invViewProj, camera, light, frustum, screen)
- **fastgltf2** + **stb_image** glTF/GLB/HDR loading with mipmapped bindless
  textures
- **meshoptimizer** meshlet builder (64 verts / 124 tris) with binary
  `.vmeshlet` cache
- **GPU culling** compute: frustum + Hi-Z occlusion test, visible-list
  compaction, indirect draw commands, one `vkCmdDrawIndexedIndirectCount`
- **Visibility buffer** (`R32G32_UINT`: triangle ID + instance ID) with
  `D32_SFLOAT` depth; **resolve** pass reconstructs vertices/materials and
  shades Cook-Torrance GGX PBR into `R16G16B16A16_SFLOAT` HDR; **tonemap**
  applies ACES to the sRGB swapchain
- **HDRI sky + IBL**: equirect HDR -> environment cubemap, diffuse irradiance
  cube, GGX prefiltered specular cube (mip = roughness), split-sum BRDF LUT;
  skybox background + IBL ambient in the resolve pass
- **1-SPP ray-traced shadows**: `rayQueryEXT` shadow ray toward the sun gates
  direct lighting in the resolve pass
- **Optics / bodycam**: 256-bin luminance histogram auto-exposure with
  temporal adaptation (separate bright/dark speeds), AgX tonemap (ACES
  fallback), barrel distortion, radial chromatic aberration, velocity
  motion blur, film grain, vignette
- **Live-tunable settings**: `assets/optics.cfg` + `assets/lighting.cfg`,
  `--optics key=value` / `--lighting key=value` overrides, F5 hot-reload
- **Hi-Z depth pyramid** rebuilt each frame for next-frame occlusion culling
- **GPU timestamp profiling** of cull / visibility / resolve / tonemap / Hi-Z
- Demo scene: 81 rotated instances of DamagedHelmet = 1,251,612 triangles,
  248 meshlets, 20,088 candidate indirect draws
- Orbit camera, swapchain + target resize handling, optional PNG screenshots
- Validation layers + default debug messenger in Debug builds (when available)

## Prerequisites

| Requirement | Notes |
|---|---|
| Visual Studio 2022 (or Build Tools) with the C++ workload | Provides the `Visual Studio 17 2022` generator and MSVC |
| CMake >= 3.25 | Configure/build via the `windows-x64-debug` presets |
| LunarG Vulkan SDK >= 1.3.204 | Provides headers, `vulkan-1.lib`, `glslc`, validation layers. Set `VULKAN_SDK` (the installer does this), or unpack into `.tools/VulkanSDK/`. |
| Vulkan-capable GPU driver with ray query support | Runtime `vulkan-1.dll` |
| Network access on first configure | `FetchContent` clones SDL3, vk-bootstrap, VMA, fastgltf, GLM, stb, meshoptimizer |

## Build & run

```powershell
cmake --preset windows-x64-debug -DVULKAN_SDK=C:/VulkanSDK/1.4.370.0
cmake --build --preset windows-x64-debug
.\build\windows-x64-debug\vk_triangle.exe
```

Expected: a 1280x720 resizable window showing a 9x9 grid of PBR-lit
DamagedHelmet instances under an HDR sky, with sky reflections and
ray-traced sun shadows in the materials. Controls: arrow keys orbit,
`W` / `=` zoom in, `S` / `-` zoom out; `Esc` or closing exits; resizing
recreates the swapchain, targets and pipelines.

CLI options:

```
--frames N            render N frames then exit (smoke test)
--model path.glb      load a different glTF/GLB model
--screenshot out.png  write a PNG of a rendered frame
--orbit               auto-orbit the camera
--resize-test         resize the window to 960x540 after 3 frames
--distance-scale F    camera distance multiplier (default 2.6)
--optics key=value    override any optics.cfg setting (repeatable)
--optics-config path  use a different optics config file
--lighting key=value  override any lighting.cfg setting (repeatable)
--lighting-config path  use a different lighting config file
```

Press `F5` in the window to hot-reload both config files without restarting.
Sun controls: `sunAzimuth`, `sunElevation`, `sunIntensity`, `sunColor`,
`sunAngularRadius`; sky/IBL: `iblIntensity`, `skyRotation`; ray tracing:
`rtShadowsEnabled`, `rtMaxDistance`; reserved for Phase 3C/3D:
`giEnabled`, `giIntensity`, `giSamplesPerPixel`, `denoiserEnabled`,
`temporalHistoryWeight`.

Phase 3A/3B check:

```powershell
.\build\windows-x64-debug\vk_triangle.exe --frames 5 --screenshot build\phase3ab_check.png
.\build\windows-x64-debug\vk_triangle.exe --frames 5 --distance-scale 0.9 --screenshot build\phase3ab_closeup.png
```

The process prints `[ibl] generated IBL ...`, `[rt] BLAS ... TLAS ...` and
`[meshlet] GPU profile ... ms/frame (...)`.

## Layout

```
CMakeLists.txt                  build definition, Vulkan SDK / glslc / shader rules
CMakePresets.json               windows-x64-debug configure + build presets
shaders/visibility.*.glsl       meshlet indirect visibility pass
shaders/resolve.*.glsl          fullscreen resolve (PBR + IBL + sky + shadow ray)
shaders/tonemap.*.glsl          fullscreen ACES HDR -> swapchain
shaders/cull.comp.glsl          GPU frustum + Hi-Z culling / indirect draw writer
shaders/hiz_build.comp.glsl     previous-depth Hi-Z max pyramid builder
shaders/equirect_to_cube.frag   equirect HDR -> environment cubemap
shaders/irradiance.frag         diffuse irradiance cubemap
shaders/prefilter.frag          GGX prefiltered specular cubemap (mip = roughness)
shaders/brdf_lut.frag           BRDF integration LUT
shaders/exposure_histogram.comp luminance histogram (auto-exposure input)
shaders/exposure_adapt.comp     temporal exposure adaptation
shaders/tonemap.frag            post: motion blur, lens distortion, CA, AgX, grain, vignette
shaders/pbr.*.glsl              legacy Phase 1 shaders (compiled, unused)
shaders/triangle.*.glsl         legacy Phase 0 shaders (not compiled)
src/main.cpp                    App: window, Vulkan setup, scene upload, render loop
src/bindless.{h,cpp}            bindless descriptor heap, texture upload, mips
src/meshlet.{h,cpp}             MeshletRenderer: meshlets, culling, visibility,
                                resolve, IBL generation, BLAS/TLAS
src/scene.{h,cpp}               fastgltf2 loader -> merged vertices/indices/materials
src/stb_image_impl.cpp          stb_image + stb_image_write implementation TU
src/vma_impl.cpp                single translation unit defining VMA_IMPLEMENTATION
assets/DamagedHelmet.glb        sample glTF 2.0 model (copied next to the exe)
assets/sky.hdr                  procedural equirect HDR sky
assets/optics.cfg               Phase 4 optics defaults (F5 hot-reload)
assets/lighting.cfg             Phase 3 lighting defaults (F5 hot-reload)
tools/gen_sky.py                generator for assets/sky.hdr
PROJECT_CONTEXT.md              architecture + status handoff for future sessions
ROADMAP.md                      phased build plan with checkpoints and status
```

## Output locations

- Executable: `build/windows-x64-debug/vk_triangle.exe`
- SPIR-V: `build/windows-x64-debug/shaders/*.spv`
  (staged in `build/windows-x64-debug/generated/shaders/`)
- Assets + meshlet cache: `build/windows-x64-debug/assets/`
  (`meshlet_cache.vmeshlet` is written on first run and reloaded afterwards)
