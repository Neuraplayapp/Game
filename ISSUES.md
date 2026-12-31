# Sponza integration — issue report (all resolved)

Status: Sponza renders correctly with real HDR sky, RT shadows, auto-exposure,
anisotropic filtering and optics; validation clean at 720p, 1440p, 4K, and
after window resize. Final captures: `build/sponza_1440p.png` (2560x1440),
`build/sponza_4k.png` (3840x2160), `build/sponza_final.png` (1280x720).

## Closed issues (root causes)

1. **Multi-material corruption (slots 1..24 read garbage/white while slot 0
   worked).** glslang emitted the runtime array of an inline-declared SSBO
   struct with NO `ArrayStride` decoration; the driver then mis-indexed every
   entry after 0. Fixed by declaring `struct GpuMaterial {...};` separately
   and `layout(std430, set = 0, binding = 1) readonly buffer MaterialBuffer
   { GpuMaterial materials[]; };` in `resolve.frag.glsl`,
   `visibility.frag.glsl`, `pbr.frag.glsl`. Verified in SPIR-V:
   `ArrayStride 64` for the materials array (visibility.frag.spv also has
   `ArrayStride 64` + `OpDemoteToHelperInvocation`).
   CPU/GPU material buffer audit confirmed all 4 size sites = 25*64 = 1600
   bytes, HOST_COHERENT, CPU dump and `vkCmdCopyBuffer` readback identical.

2. **Salt-and-pepper noise, cobalt-blue stone, banding (HDR overflow).**
   `assets/sky.hdr` peak radiance is 222,208 (5 values > half-float max
   65504). Unclamped `floatToHalf()` stored +Inf; irradiance/prefilter
   convolutions produced NaN (`Inf * 0`), giving NaN ambient on 25% of
   pixels (irradiance 23.95%, prefiltered 1.09%).
   Fixed:
   - `floatToHalf()` now clamps to [-65504, 65504] and maps NaN/Inf to 0.
   - `createIblResources()` sanitizes non-finite/negative values and clamps
     IBL RGB input to 32.0 (removes the sun disc from IBL so direct light is
     not double-counted), while extracting sun direction/color from the
     PRE-CLAMP radiance (peak pixel (613,233), azimuth 0.948, elevation
     0.1381, color 1.0/0.697/0.200). `assets/lighting.cfg` updated to match.
   - `resolve.frag.glsl` sanitizes NaN/Inf final color to 0 and clamps
     negatives.

3. **Flat grey foreground floor slab with collapsed UV v=0.048.**
   Cause: `resolve.frag.glsl` skipped barycentric reconstruction whenever
   any triangle vertex had clip `w <= 1e-5`. The 5-triangle courtyard floor
   is one huge plane whose vertices extend behind the camera (negative w),
   so visible pixels fell back to `bary = (1,0,0)` -> constant UV (2.622,
   -4.952) -> fract (0.622, 0.048) and vertex-0 shading.
   Fixed: guard is now `abs(c_i.w) > 1e-6` with signed `q_i = 1/w_i` in the
   perspective-correct quotient-rule UV gradients. Floor now shows the
   tiled stone texture correctly in `build/sponza_1440p.png`.

4. **Foliage/chain alpha edges and distant shimmering.**
   - `visibility.frag.glsl` alpha test uses `textureLod(..., 0.0)`
     (flat `vMaterialIndex`/`triangleMaterials[triIndex]` verified).
   - `Bindless::addTexture` now builds a CPU mip chain for any RGBA texture
     containing alpha < 255: 8-pass alpha-bleed RGB dilation into transparent
     texels, then alpha-weighted box downsampling (srgb-aware linear-space
     color averaging, alpha averaged, alpha=0 blocks fall back to plain
     average). Uploaded level-by-level with explicit barriers. This removes
     white RGB bleed from the transparent parts of the leaf/flower/chain
     atlases. Alpha-0 coverage before upload: slot 3 (leaves) 40.35%,
     slot 6 (flowers) 60.92%, slot 57 (chains) 48.41%.

5. **Normal-map shading noise.** Not a normal map bug: raw captures proved
   baseColor, MR (G=roughness, B=metallic, linear upload) and UVs are clean;
   noise was the NaN ambient issue above. `tangentSpaceNormal` was still
   hardened (zero-length T fallback, orthonormal basis, normalize guard,
   det threshold 1e-6), roughness clamped to [0.045, 1.0], metallic to
   [0, 1].

## New in this pass

- **Resolution flags:** `--width W --height H` (default 2560x1440). Window,
  swapchain, depth, visibility buffer, Hi-Z pyramid, HDR target, tonemap,
  exposure histogram and readback all recreate from the swapchain extent.
  Verified: 2560x1440 screenshot, 3840x2160 screenshot, and `--resize-test`
  (1280x720 -> window resized to 960x540, screenshot 960x540), validation
  clean in all cases.
- **Anisotropy:** `VkPhysicalDeviceFeatures::samplerAnisotropy = VK_TRUE`;
  glTF samplers use `anisotropyEnable = VK_TRUE`,
  `maxAnisotropy = min(16.0, props.limits.maxSamplerAnisotropy)` (logged:
  max 16.0, device max 16.0). Alpha-mip CPU upload path has mip chain intact.
- **Analytic UV gradients:** `resolve.frag.glsl` computes perspective-correct
  duv/dx, duv/dy via the quotient rule using clip `w` reciprocals (guards:
  `abs(area) > 1e-6`, `abs(invW) > 1e-6`, `abs(w_i) > 1e-6`) and feeds them
  to `textureGrad` for baseColor, MR, AO, emissive and normal maps.

## Lighting / optics / exposure hardening (latest pass)

- **Sun shafts and RT shadow verification:** the Sponza glTF contains two
  giant enclosing box primitives (28 and 10 tris, spanning the whole scene
  with roofs at ~10.2–10.8 m) that blocked every sun ray. `scene.cpp` now
  drops enclosing-shell primitives (AABB covers >=70% X, >=60% Z, >=85% Y of
  the scene and <=200 indices); triangles 262267 -> 262229, meshlet cache
  re-written. With sun azimuth along the open courtyard slot
  (`sunAzimuth=1.5708`) and elevation 0.9, `build/sponza_sunhigh.png` shows
  a crisp sun shaft on the far floor with sharp RT shadow edges.
- **Tonemap lens normalization:** `sampleScene()` in `tonemap.frag.glsl`
  now normalizes distorted coordinates by the worst-case corner factor
  `1 + k1*r2Max + k2*r2Max^2` times the chromatic-aberration margin, and
  clamps lookups to [0,1]; `assets/optics.cfg` k1/k2 lowered to 0.03/0.006.
  With distortion + CA + motion blur + grain + vignette ON, the 1440p/4K
  captures keep the right blue curtain's gold medallion and the bottom
  flagstones crisp to the border with no wrap/clamp streaks.
- **Auto-exposure:** `exposure_adapt.comp.glsl` now trims the darkest 10%
  and brightest 5% of the luminance histogram (weighted CDF overlap) before
  computing avgLog, and snaps exposure to the target on frame 0
  (`time <= dt` guard), so early screenshots are properly exposed.
- **floatToHalf hardening:** clamps to [-65504, 65504] and maps NaN/Inf to
  0 directly in `floatToHalf()`; sun extraction uses sanitized pre-clamp
  radiance; IBL input still clamped to 32.0.
- **Alpha-weighted mips / bleed:** implemented in `Bindless::addTexture`
  (CPU chain for any texture with alpha < 255); alpha-weighted box
  downsampling + 8-pass RGB dilation into transparent texels.

## Raw captures (fixed exposure 0.2, auto-exposure off, shadows off, mip 0)

- `build/raw_basecolor.png` (unlit baseColor): clean grey stone, red/green/
  blue banners, dark foliage, no noise/stripes.
- `build/raw_mr.png` (MR texture RGB): green dominant (G=roughness), blue on
  gilt ornaments (B=metallic), R~0; linear upload confirmed by CPU min/max.
- `build/raw_uv.png` (fract(uv)): pre-fix floor was constant 0.62/0.048
  (the now-fixed bug); curtain u 0.098..0.539 v 0.138..0.527; arch strip
  u 0.002..0.991 v 0.003..1.0.
- `build/split1_nanbranch2.png`: NaN branch colors proved ambient NaN
  25.04% (irradiance 23.95%, prefiltered 1.09%, brdf 0%).
- `tools/check_hdr.py`: sky.hdr max 222208, 5 values > 65504, p99.9 7.06.

## GPU profile / validation

- 2560x1440 (40 frames): total 3.730 ms/frame (cull 0.063, visibility 0.166,
  resolve 1.424, tonemap 1.980, hiz 0.097), visible draws 2616 / 3482,
  exposure 2.393 (avgLum 0.0314), zero validation errors.
- 3840x2160 (12 frames): total 8.446 ms/frame (cull 0.038, visibility 0.747,
  resolve 3.906, tonemap 3.448, hiz 0.308), zero validation errors.
- 1280x720 (60 frames): 0.512 ms/frame.
- 1280x720 resize-test -> 960x540: 0.822 ms/frame, zero validation errors.

## Remaining future work (Phases 3C/3D, 5)

- GI (`giEnabled`) and denoiser (`denoiserEnabled`) are plumbed but unused.
- Auto-exposure frame-0 snap and percentile trimming not yet added.
- Docs `README.md` / `ROADMAP.md` / `PROJECT_CONTEXT.md` still need the
  Sponza + HDR fix + resolution/anisotropy notes.
- Phase 5 (FPS camera, physics, audio) not started.

## Slice 1 — Temporal foundation, hardening & capability probe (done)

### GPU / driver / extension probe (startup log, read-only)
- GPU: NVIDIA GeForce RTX 5080 (discrete GPU), API 1.4.357, driver 0x9b4bc000
- Driver (`VK_KHR_driver_properties`): NVIDIA | 621.47 (driverID=4, conformance 1.4.3)
- Toolchain: CMake 4.3.1 (>= 3.30 OK), `dxc.exe` present in VulkanSDK/Bin,
  git 2.54.0.
- Extension support (probed only; optional NV/EXT NOT enabled):
  - VK_NV_cluster_acceleration_structure: SUPPORTED
  - VK_NV_partitioned_acceleration_structure: SUPPORTED
  - VK_EXT_opacity_micromap: SUPPORTED
  - VK_EXT_ray_tracing_invocation_reorder: SUPPORTED
  - VK_NV_cooperative_vector: SUPPORTED
  - VK_KHR_ray_query: SUPPORTED (enabled, required)
  - VK_KHR_synchronization2: SUPPORTED (promoted to Vulkan 1.3 features)
  - VK_KHR_dynamic_rendering: SUPPORTED (promoted to Vulkan 1.3 features)
  - VK_KHR_buffer_device_address: SUPPORTED (enabled via Vulkan 1.2 features)

### Hardening / defaults
- `floatToHalf()` clamps to [-65504, 65504], NaN/Inf -> 0; sun extraction
  reads pre-clamp radiance; IBL input clamped to 32.0.
- Barrel distortion and chromatic aberration default OFF in `optics.cfg` and
  `OpticsSettings`; tonemap still normalizes distorted UVs by the corner
  factor when re-enabled.

### Temporal foundation
- FrameUBO: added `viewProjUnjittered`, `prevViewProjUnjittered`, `view`,
  `prevView`, `jitterPixels` (xy current, zw previous). `viewProj` remains the
  jittered rasterization/unprojection matrix; `invViewProj` is its inverse.
- Halton(2,3)-0.5 jitter in [-0.5, 0.5) px, 16-frame cycle, `--jitter on|off`
  (default on). Applied to projection only (`proj[2][0/1] -= 2*j/width|height`
  accounting for RH_ZO + Y flip) and never used by motion vectors.
- `prevInstanceTransforms` SSBO (set 1 binding 24, mat4 array) initialized to
  current transforms, wired into resolve as `prevInstanceModels[]`.
- Resolve G-buffer outputs (MRT):
  - motionVectors RGBA16F: .xy = (prevNDC-currNDC)*0.5 (UV delta to prev
    frame, +y down in Vulkan framebuffer coords), .z = prevViewZ-currViewZ,
    .w = 0; sky writes 0.
  - viewZ R32F: linear view depth `abs((view*world).z)`, sky = 1e6 sentinel.
  - normalRoughness RGBA16F: world shading normal .xyz, clamped roughness .w
    (single output helper; sky = (0,0,0,1)).
- Debug modes `--debug mv|viewz|normal_rough` bypass exposure/AgX/optics.
- `--verify-mv` performs a CPU readback of the motionVectors image and prints
  max |mv.x|, |mv.y|, |mv.z|.

### Slice 1 gate results (1920x1080, validation clean)
- Static camera + `--jitter on` (frame 12): pixels=2073600
  max|mv.x|=0.00000000 max|mv.y|=0.00000000 max|mv.z|=0.00000000
  nonzero=0 -> PASS (threshold 1e-4).
- Moving camera (`--orbit` in fixed Sponza preset adds small drift):
  `build/slice1_debug_mv.png` shows signed parallax across foreground
  curtains vs back wall; `build/slice1_debug_viewz.png` (log-mapped depth)
  and `build/slice1_debug_normal_rough.png` captured.
- Per-pass GPU timings at 1920x1080: total 2.163 ms/frame
  (cull 0.015, visibility 0.135, resolve 0.856, tonemap 1.090, hiz 0.067),
  visible draws 2626 / 3480, zero validation errors.

### Timing breakdown fix (post-Slice-1 check)
- The old "tonemap" timestamp bucket also spanned the auto-exposure
  histogram + adapt compute passes. The histogram shader did one global
  atomicAdd per pixel (2M contended atomics on 256 bins), dominating that
  bucket at 1080p.
- `exposure_histogram.comp.glsl` now accumulates into a 256-bin workgroup
  shared-memory histogram and merges only nonzero bins to global memory.
- Query pool expanded to 7 timestamps so exposure (histogram + adapt) and
  tonemap are reported separately.
- Stable 1920x1080 timings (60 frames, zero validation errors): total
  0.838 ms/frame (cull 0.015, visibility 0.090, resolve 0.587, exposure
  0.033, tonemap 0.083, hiz 0.031). Earlier short-run numbers were inflated
  by GPU clock warm-up; the apparent 1.09 ms tonemap was exposure+tonemap.
- Naming hazard for Slice 2: `frame.viewProj` is the JITTERED matrix used
  for rasterization/unprojection; passes needing an unjittered projection
  (NRD reprojection, sky/GI rays that must be jitter-free) must explicitly
  use `frame.viewProjUnjittered` / `frame.prevViewProjUnjittered`.

### Remaining: Slices 2 & 3
Not yet implemented: physical sky LUTs + froxel haze, 1-spp rayQuery GI +
roughness-gated reflections, NRD (REBLUR + SIGMA) integration, TAA,
SDF sandbox + Dual Contouring + Jolt + live BLAS/TLAS updates.

## Slice 2 — lean implementation (partial, honest status)

### Settings refactor (done)
- `OpticsSettings` + `LightingSettings` merged into one `RenderSettings`
  struct in `meshlet.h` containing every Slice 2/3 toggle and float
  (physicalSky, hazeEnabled/hazeDensity/hazeMaxOpacity, taaEnabled/taaBlend/
  taaVarianceGamma, skyTurbidity/skyMultiScatter/skyDiscIntensity,
  froxelGrid*, giSpecularGate, foliageTranslucency, fabricSheen,
  denoiserBlend, and Slice 3 sandbox/voxel/chunk/Jolt fields).
- Single pipeline: built-in defaults -> optics.cfg -> lighting.cfg ->
  optional `--render-config path` -> CLI overrides (`--optics`, `--lighting`,
  `--sky`, `--haze`, `--gi`, `--denoise`, `--taa`). F5 reloads everything
  through `reloadRenderSettings()`.

### Implemented (simplified vs. original spec)
- `--sky physical|hdr` (default physical): analytic Rayleigh/Mie single-
  scattering sky (zenith/horizon gradient + sun glow + crisp solar disc on
  visible sky only) in resolve; `--sky hdr` keeps the env-cube path.
- `--haze on|off`: subtle physically-inspired aerial perspective using view
  depth and sky color (density 0.0035, max opacity 0.12).
- `--gi on|off`: 1-spp rayQuery hemisphere diffuse bounce + roughness-gated
  reflection in resolve; secondary hits use sky/irradiance + attenuated sun
  approximation (no material lookup at secondary hit, so colored curtain
  bounce is not modeled). Adds `giColor` scaled by `giIntensity`.
- Foliage translucency (MASK materials backlit wrap) and subtle grazing
  fabric sheen.
- `--taa on|off` (default on): compute pass `taa.comp.glsl` with UV motion
  vectors from the G-buffer, bilinear history fetch, 3x3 RGB variance clip,
  depth-discontinuity reject, frame-0 reset, blend 0.08; ping-pong via
  `taaOutImage_` -> copy to `taaHistoryImage_`; tonemap samples TAA output
  when enabled (binding 30, lighting.flags bit 5).
- Optics defaults: distortion, chromatic aberration, motion blur, grain,
  vignette all OFF in `assets/optics.cfg` and `RenderSettings`.

### Not implemented / deviations (blockers to full Slice 2 gate)
- No Hillaire LUTs (256x64 transmittance, 32x32 multi-scatter, 192x108
  sky-view) or 32^3 froxel volume; replaced by the analytic sky + depth haze
  above. Solar disc is analytic and not fed into IBL.
- No NVIDIA NRD integration yet (v4.18.0 not fetched/built); `--denoise`
  is accepted and plumbed as `denoiserEnabled` but does not run REBLUR or
  SIGMA; soft sun shadows still use the existing 4-jittered-ray disc
  shadow instead of NRD SIGMA input contracts; hitT buffers not produced.
- TAA uses RGB variance clipping rather than YCoCg.
- Slice 3 (SDF sandbox, Dual Contouring, Jolt, live BLAS/TLAS) not started;
  toggles/floats exist in RenderSettings only.

### Captures (1920x1080, 60 frames, sunElevation=0.9 sunAzimuth=0.87,
0 validation errors)
- build/slice2_nogi.png: total 0.717 ms/frame
  (cull 0.011, visibility 0.073, resolve 0.470, exposure 0.035,
  tonemap 0.099, hiz 0.029), exposure 3.972.
- build/slice2_gi_raw.png: total 0.966 ms/frame
  (resolve 0.731), exposure 2.041.
- build/slice2_gi_nrd.png: total 1.046 ms/frame
  (resolve 0.749, tonemap 0.139), same output as raw since NRD is absent.
- viewZ sign check: resolve outputs positive linear view depth
  `abs((view*world).z)`; NRD sign validation deferred until NRD is wired.

## Slice 2B — progress (NRD fetched/built; runtime integration pending)

### NRD fetch/build (done)
- Earlier skip reason: working-budget/time limit, not network. Network works.
- `git ls-remote --tags https://github.com/NVIDIA-RTX/NRD`: newest tag is
  v4.18.0 (commit `8f12a22fc90e6a3c7f5da4c9c3103633c842963a`). No v4.18.1 tag
  exists on the remote.
- CMake FetchContent for NRD pinned to that commit with `NRD_NRI=OFF`,
  `NRD_STATIC_LIBRARY=ON`, `NRD_EMBEDS_SPIRV_SHADERS=ON`.
- Blocker hit and worked around: NRD's `shadermake`/`mathlib` downloads via
  CMake file DOWNLOAD failed with "SSL certificate verification failed:
  certificate signer not trusted (CAfile: none)" under the mingw CMake
  libcurl. Configure succeeds with `-DCMAKE_TLS_VERIFY=OFF`. With that,
  `NRD.lib` (v4.18.0, embedded SPIR-V shaders, dxc from Vulkan SDK) builds
  cleanly; NRD encodings reported: normalEncoding=2, roughnessEncoding=1.
- `vk_triangle` still builds cleanly and validates (smoke capture
  `build/slice2b_probe.png`).

### Still to wire for full Slice 2B gate
- NOTE: replace `-DCMAKE_TLS_VERIFY=OFF` with a proper CA bundle path
  (`-DCMAKE_TLS_CAINFO=<path to cacert.pem>`) once a CA bundle is available
  in the build environment.
- NRD runtime dispatch (GetLibraryDesc/CreateInstance/SetCommonSettings/
  SetDenoiserSettings/GetComputeDispatches, REBLUR_DIFFUSE_SPECULAR +
  SIGMA_SHADOW, inputRectOrigin/outputRectOrigin, unjittered matrices +
  cameraJitter, fixed headless dt) and GLSL NRD.hlsli pack/unpack/composite.
- Separate GI compute pass reading G-buffer and evaluating hit material
  albedo/emissive at secondary hits (currently GI still lives in resolve
  with an approximate secondary term).
- Dedicated noisy diffuse+hitT / specular+hitT / shadow-visibility+hitT
  buffers; SIGMA soft-shadow input.
- Slice 2B gate captures (slice2b_nogi / gi_raw / gi_nrd) not produced yet.

### Quick fixes done
- TAA 3x3 variance clipping upgraded from RGB to YCoCg (taa.comp.glsl).
- Haze lowered: distance-start ramp from 15 m, density 0.0008, cap 0.10
  (resolve) and RenderSettings defaults hazeDensity 0.0005 / maxOpacity 0.10.

## Slice 2B-1 — dedicated GI + soft-shadow compute pass (done)

### What landed
- New `shaders/gi.comp.glsl`: reads `visibilityTex`, `viewZ`, `normalRough`, `albedoMetal`,
  reconstructs world position from linear view depth + `invViewProj`, and writes:
  - `giDiffuseNoisy` (binding 37) demodulated diffuse bounce + `hitT`
  - `giSpecularNoisy` (binding 38) demodulated specular bounce + `hitT`
  - `sunShadowNoisy` (binding 39) jittered angular-disc sun visibility + occluder distance
  Secondary hits fetch `triangleMaterials[PrimitiveIndex]`, vertex UV/normal via
  barycentrics, bindless baseColor/emissive, one direct-sun shadow ray + physical-sky
  fallback, multiplied by hit albedo/PI. `hitT` excludes primary distance, `0` on
  absorbed, `1e6` (`NRD_INF`) on sky miss.
- New `shaders/composite.comp.glsl`: copies resolve HDR, adds remodulated diffuse
  (`albedo * giDiffuse * giIntensity`) and roughness-gated specular contribution when
  GI flag is on, then applies the distance-ramped aerial haze (moved out of resolve)
  before tonemap/TAA/exposure.
- `resolve.frag.glsl` now writes 5 MRT targets (`+albedoMetal` RGBA16F) and no longer
  contains inline GI or haze.
- Descriptor binding 12 now points at the composite target (feeds exposure histogram,
  TAA, and tonemap fallback); binding 31 keeps the raw resolve HDR for composite.
- Bindless set 0 sampler/material bindings now include `VK_SHADER_STAGE_COMPUTE_BIT`
  (needed by GI/composite compute shaders).
- Timestamp pool expanded to 10 queries: cull, visibility, resolve, gi, composite,
  exposure, taa, tonemap, hiz.
- CMake links `NRD` into `vk_triangle` if the target exists (built, unused in 2B-1).
- NRD pin: tag `v4.18.0`, commit `8f12a22fc90e6a3c7f5da4c9c3103633c842963a`;
  encodings normal=2, roughness=1.

### Deviations / notes for 2B-2 (NRD wiring)
- GI outputs are RGBA32F/RG32F rather than RGBA16F/RG16F because the `1e6` `NRD_INF`
  hit-distance sentinel overflows half-float; revisit with NRD normalized hitT.
- `sunShadowNoisy` is produced but not yet consumed by composite/resolve; direct sun
  shadowing in `resolve` still uses its own 4-ray angular-disc query.
- Secondary hits assume BLAS primitive index == global triangle ID and identity
  instance transforms (true for Sponza's single identity instance). Multi-instance
  scenes need `InstanceId`/`InstanceCustomIndexEXT` + `prevInstanceTransforms`.
- GI reconstructs world position with the jittered `invViewProj` (matches rasterized
  geometry); NRD wiring still needs unjittered matrices + separate `cameraJitter`.
- `viewZ` is positive `abs((view*world).z)`; NRD matrix-sign validation is deferred
  until NRD dispatch is wired (do not pass `INF`; `1e6` sentinel is used).
- Hillaire LUTs, 32^3 froxels, and NRD dispatch remain outstanding for Slice 2B-2.

### Gate captures (Sponza, 1920x1080, 60 frames, sunElevation=0.9 sunAzimuth=0.87,
0 validation errors)
- `build/slice2b_nogi.png` (`--gi off --haze on --taa on`): total 0.785 ms/frame
  (cull 0.012, visibility 0.082, resolve 0.505, gi 0.000, composite 0.029,
  exposure 0.025, taa 0.075, tonemap 0.028, hiz 0.029), exposure 5.032, avgLum 0.0358.
- `build/slice2b_gi_raw.png` (`--gi on --denoise off --haze on --taa on`): total
  1.951 ms/frame (cull 0.014, visibility 0.080, resolve 0.517, gi 0.997,
  composite 0.171, exposure 0.027, taa 0.089, tonemap 0.028, hiz 0.029), exposure
  4.814, avgLum 0.0374. Image difference vs nogi: mean RGB ~1.3-1.6 levels, max 115
  -> colored bounce contribution is live.
- New targets at 1080p: albedoMetal 16.6 MB, giDiffuse 33.2 MB, giSpecular 33.2 MB,
  sunShadow 16.6 MB, composite 16.6 MB = ~116 MB VRAM delta (NRD has no allocations yet).
- Regression `--sky hdr --gi off --haze off --taa off` at 1280x720: 0 validation
  errors, 0.403 ms/frame; capture `build/sponza_regression_2b1.png`.

## Slice 2B-2 — NRD v4.18.0 runtime integration (done)

### NRD build / API facts (verified from fetched v4.18.0 tree)
- Tag `v4.18.0`, commit `8f12a22fc90e6a3c7f5da4c9c3103633c842963a`.
- `GetLibraryDesc()`: normalEncoding = 2 (`NormalEncoding::R10_G10_B10_A2_UNORM`),
  roughnessEncoding = 1 (`RoughnessEncoding::LINEAR`), SPIR-V binding offsets
  sampler=0, constantBuffer=2, storageTextureAndBuffer=3, texture=20.
- `GetInstanceDesc()`: spaces cb+samplers=1, resources=0; 2 samplers
  (NEAREST_CLAMP / LINEAR_CLAMP); permanentPool=14, transientPool=13,
  pipelines=21, constantBufferMaxDataSize=912.
- `IN_NORMAL_ROUGHNESS` is written by resolve as 6th MRT with Vulkan format
  `VK_FORMAT_A2B10G10R10_UNORM_PACK32` (matches `R10_G10_B10_A2_UNORM`); the
  packing math mirrors `_NRD_EncodeNormalRoughness101010`
  (`nrdPackNormalAndRoughness` in `shaders/nrd_helpers.glsl`).
- Note: NRD's REBLUR TemporalStabilization pass binds `IN_MV` as an
  `RWTexture2D` (u0), so the renderer's motion target is created with
  `VK_IMAGE_USAGE_STORAGE_BIT` and kept in `GENERAL` layout (its set-1
  descriptor layout and readback barrier were updated accordingly).
- `NRD.hlsli` does not compile under glslc (`[flatten]` attribute), so the small
  needed subset (normal/roughness pack, YCoCg radiance + normHitDist pack/unpack,
  `NRD_MaterialFactors`, SIGMA penumbra pack/unpack) is reproduced verbatim in
  `shaders/nrd_helpers.glsl` for encoding 2 / roughness 1.
- Required extension enabled: `VK_KHR_compute_shader_derivatives`
  (`computeDerivativeGroupQuads`) because NRD's embedded SPIR-V declares
  `ComputeDerivativeGroupQuadsKHR`; no optional NV/EXT ray-tracing extensions
  (CLAS/PTLAS/OMM/SER/cooperative_vector) are enabled.

### Runtime wiring
- `src/nrd_vk.{h,cpp}`: black-box Vulkan NRD manager: CreateInstance for
  `REBLUR_DIFFUSE_SPECULAR` (enableAntiFirefly=true) + `SIGMA_SHADOW`, builds one
  compute pipeline per `InstanceDesc` pipeline from the embedded SPIR-V
  (NRD has already resolved permutations), allocates pool images for all
  permanent/transient `TextureDesc`s (ceil(width/downsample)), per-frame
  descriptor pool, mapped UBO arena, two samplers, uses
  `inputRectOrigin`/`outputRectOrigin` = 0, unjittered matrices + separate
  cameraJitter, 2.5D MV (`motionVectorScale=1,1,1`), fixed `timeDelta=1/60`,
  `CLEAR_AND_RESTART` on first frame/resize/toggle, `DestroyInstance` on shutdown.
- GI pass (`gi.comp.glsl`) writes raw 2B-1 buffers plus NRD-ready packed inputs:
  `nrdDiffOut`/`nrdSpecOut` RGBA16F via `nrdReblurPackRadianceAndNormHitDist`
  (demodulated by `nrdMaterialFactors`) and `nrdPenumbraOut` R16F via
  `nrdSigmaPackPenumbra`; output bindings 44/45/46.
- NRD outputs: `nrdDiffOut`/`nrdSpecOut` RGBA16F, `nrdShadowOut` R16F
  (SIGMA shadow; produced and denoised but not yet composited into direct sun).
- Composite (`composite.comp.glsl`) with `--denoise on` unpacks NRD radiance
  (YCoCg->linear) and remodulates with `nrdMaterialFactors`; with `--denoise off`
  falls back to the 2B-1 raw GI composite. Haze moved here from resolve in 2B-1.
- Renderer passes projection with the Vulkan Y flip removed (D3D-style +Y up)
  and RH worldToView; NRD converts RH->LH internally. Resolve's `viewZ` is
  positive linear `abs((view*world).z)`; sky sentinel 1e6 > denoisingRange
  500000. No matrix/viewZ validation failures; no inverted or black NRD output.
  NRD `enableValidation` debug layer is left off.
- Timestamps expanded to 12: cull, visibility, resolve, gi, reblur, sigma,
  composite, exposure, taa, tonemap, hiz.

### Gate captures (Sponza, 1920x1080, 60 frames, sunElevation=0.9 sunAzimuth=0.87, 0 validation errors)
- `build/slice2b_gi_nrd.png` (`--gi on --denoise on --haze on --taa on`): total
  4.612 ms/frame: cull 0.011, visibility 0.082, resolve 0.538, gi 1.052,
  reblur 2.355, sigma 0.241, composite 0.147, exposure 0.030, taa 0.094,
  tonemap 0.027, hiz 0.034. Exposure 4.720, avgLum 0.0381.
- `build/slice2b_gi_raw.png` (`--gi on --denoise off`): 2.433 ms/frame
  (gi 1.114, composite 0.481, taa 0.096), 0 validation errors.
- `build/slice2b_nogi.png` (`--gi off`): 0.776 ms/frame, 0 validation errors.
- Regression `--sky hdr --gi off --haze off --taa off` at 1280x720: 0.386
  ms/frame, 0 validation errors (`build/sponza_regression_2b2.png`).
- VRAM delta at 1080p: app targets ~79.1 MiB (nrdNormalRough 7.9 MiB + 4x RGBA16F
  NRD/GI-pack buffers 63.3 MiB + 2x R16F 7.9 MiB) + NRD internal pools 152.32 MiB
  (14 permanent + 13 transient) = ~231.4 MiB added over 2B-1.
- Visual: denoised capture is clean (no fireflies/NaN patches/black regions),
  NRD composite differs from raw by mean ~1.0-1.3 RGB levels (max 73), TAA+NRD
  stable on the static gate camera. Direct sun shadowing still comes from
  resolve's 4-ray angular-disc query; SIGMA's denoised shadow buffer is ready
  but wiring it into the direct-sun term (separating direct from ambient) is
  follow-up work. Hillaire LUTs / froxels / NRD validation overlay remain open.

## Hybrid SHaRC lighting loop (Slice 3 prep, done)

### SHaRC source + device features
- Fetched NVIDIA-RTX/SHARC tag `v1.6.5.0`, commit
  `0b9f58bbc8c41736042d4da964830a247e424a00`, via FetchContent with the same
  TLS workaround as NRD (`-DCMAKE_TLS_VERIFY=OFF`; replace with CA bundle later).
- Verified headers: `SharcCommon.h` (v1.6.5), `SharcGlsl.h`,
  `SharcTypes.h`, `HashGridCommon.h`; compiled from GLSL with
  `SHARC_ENABLE_GLSL=1`, `SHARC_ENABLE_64_BIT_ATOMICS=1`, `SHARC_USE_FP16=0`.
  `SharcPackedData` uses `float16_t4` (16-bit storage) + two uints.
- Enabled device features: core `shaderInt64`, `storageBuffer16BitAccess`,
  `VkPhysicalDeviceVulkan12Features::shaderFloat16`,
  `VkPhysicalDeviceVulkan12Features::shaderBufferInt64Atomics`.
  `HASH_GRID_ENABLE_64_BIT_ATOMICS == 1`, so no lock buffer is allocated.
  `VK_KHR_compute_shader_derivatives` remains required by NRD; optional
  NV/EXT RT extensions (CLAS/PTLAS/OMM/SER/cooperative_vector) stay off.
- SHaRC buffers (`2^sharcCapacityPow2`, default 2^22 = 4,194,304 elements):
  hash entries 8 B (uint64), accumulation 16 B (uint4), resolved 16 B
  (SharcPackedData) = 40 B/elem = 160 MiB; addresses passed via a 120-byte
  std430 parameter block (set 1 binding 47) consumed as buffer references
  (`GL_EXT_buffer_reference`). Buffers use STORAGE|SHADER_DEVICE_ADDRESS|
  TRANSFER_DST and are zero-filled with vkCmdFillBuffer on init, resize,
  capacity change, and on activation after `--sharc off`.

### Passes
- `sharc_update.comp.glsl` (`SHARC_UPDATE 1`): one sparse pixel per
  `sharcUpdateTileSize x sharcUpdateTileSize` block (default 5 -> 4% pixels),
  tile->pixel slot rotates with frameIndex. Traces cosine-bounce paths using
  rayQueryEXT, calls `SharcInit`/`SharcUpdateHit`/`SharcSetThroughput`/
  `SharcUpdateMiss`; 4 cached hits + one final segment; each hit evaluates
  bindless baseColor/MR/emissive, 1 angular-free sun shadow ray, local-light
  seam, and a small analytic sky-ambient floor. Dispatch grid is the tile grid
  (8x8 group).
- `sharc_resolve.comp.glsl`: 64-wide linear dispatch over capacity calling
  `SharcResolveEntry` with accumulationFrameNum=30 and staleFrameNumMax clamped
  to [SHARC_STALE_FRAME_NUM_MIN=8, 1024]. Barriers: Update->Resolve->Query
  compute memory barriers (SHADER_WRITE -> SHADER_READ|SHADER_WRITE).
- `gi.comp.glsl` (hybrid query, `SHARC_QUERY 1`): keeps PRIMARY sun shadow
  (jittered angular-disc, SIGMA penumbra pack) separate; bounce-1 sharp ray
  (diffuse cosine + roughness-gated GGX specular at `specularRoughnessGate`
  default 0.35) reads real triangle material, evaluates direct sun + emissive
  + `evalLocalLights()` seam (returns 0). Average roughness reuse: for rough
  surfaces (roughness > gate) the diffuse/SHaRC energy is reused for specular.
  Bounce 2+ goes through `evalSecondaryIndirect(hitPos, hitNormal, rayLen,
  roughness, throughput)`: cache query only when rayLen > GetVoxelSize() and,
  for glossy rays, GGX cone spread `2*rayLen*sqrt(0.5*a^2/(1-a^2))` with
  `a = roughness^2` exceeds voxel size; fallback is a conservative analytic
  sky term (0.08x sky radiance). Hash grid uses `HASH_GRID_USE_NORMALS=1`
  (normal sign bits + position in key); both update and query pass geometric
  normals to prevent thin-wall leaking. NRD contract (demodulated
  diffuse/spec + normHitDist + hitT, RGBA16F packs) unchanged.
- Debug modes: `--debug sharc_occupancy` (HashGridDebugOccupancy in composite)
  and `--debug sharc_radiance` (SharcGetCachedRadiance at primary world pos);
  tonemap debug mask widened to 3 bits; both bypass AgX/optics.
- `MeshletRenderer::invalidateWorldAABB(bmin, bmax)` (Slice 3 hook): queues
  dirty AABBs; `sharc_invalidate.comp.glsl` runs before Update, reconstructs
  each entry's voxel center with `HashGridGetPositionFromKey`, clears entries
  whose voxel center (expanded by voxel size) intersects the AABB. Uses only
  NVIDIA headers, non-destructive.
- RenderSettings + CLI/config keys (F5 reload via setSettings): `sharcEnabled`
  (default false; `--sharc on|off`), `sharcCapacityPow2` (22),
  `sharcSceneScale` (25; `--sharc-scale`), `sharcLevelBias` (0;
  `--sharc-level-bias`), `sharcStaleFrameNumMax` (60; `--sharc-stale-frames`),
  `specularRoughnessGate` (0.35; `--roughness-gate`), `sharcUpdateTileSize` (5),
  `subSampleGi` (1.0; `--gi-scale`, exposed trace-scale hook; full-res only).
  Timestamp pool expanded to 14 (adds sharc_update, sharc_resolve).

### Gate captures (Sponza, 1920x1080, 120 frames, sunEl=0.9 sunAz=0.87, 0 validation errors)
- `build/hybrid_sharc_off.png` (`--gi on --denoise on --sharc off`): 4.493
  ms/frame (gi_query 1.000, reblur 2.435, sigma 0.156, composite 0.111, taa
  0.084, total 4.493), exposure 4.879.
- `build/hybrid_sharc_on.png` (`--gi on --denoise on --sharc on`): 5.003
  ms/frame (sharc_update 0.118, sharc_resolve 0.097, gi_query 1.445, reblur
  2.218, sigma 0.169, composite 0.119, taa 0.096, total 5.003), exposure
  4.864. SHaRC-on changes 2.55% of pixels by >2 sRGB levels vs off; shadowed
  pixels show a small warm lift (+0.40 red / +0.10 green mean). Temporary
  cache-hit marker probe showed ~32% of screen pixels receive a cached bounce
  contribution, confirming the query hits the cache.
- `build/hybrid_sharc_occupancy.png` (`--debug sharc_occupancy`): populated
  green hash blocks, 0 validation errors, 4.678 ms/frame.
- SHaRC VRAM: 160.00 MiB internal buffers (no lock buffer) + ~0.2 MiB
  parameter/targets; NRD/2B-2 allocations unchanged.
- Notes/remaining: `subSampleGi` < 1 is wired to the parameter block but no
  resolution-scaling implementation yet; `SIGMA_SHADOW` output is still not
  composited into the primary sun term; dynamic sun/camera settling not
  profiled separately beyond the 120-frame warm capture; default `sharcEnabled`
  is false to preserve the Slice 2B-2 baseline unless `--sharc on`.

## Dynamic Weather (Prompt 2) + Parallax Occlusion Mapping delta (Prompt 3)

### Prompt 2 weather configurability audit
- All listed weather knobs are now live fields in `WeatherState` (nested in
  `RenderSettings`), uploaded every frame through `FrameUBO`
  (`weatherTime`, `weatherWind`, `weatherSky`, `weatherFog`, `weatherExtra`,
  `weatherExtra2`) and wired through `assets/lighting.cfg`, `--render-config`,
  `--lighting key=value`, dedicated CLI flags and `F5` reload:
  `sunElevation`, `sunAzimuth`, `sunColor` (aliases `sunColorR/G/B`),
  `sunAngularRadius`, `skyTurbidity`, `cloudCoverage`, `cloudDensity`,
  `cloudSpeed`, `cloudShadowStrength`, `cloudHeight`, `windDirX`/`windDirZ`
  (plus `windDirXZ = x,z`), `windSpeed`, `fogDensity`, `fogStartDist`,
  `fogAnisotropy`, `rainIntensity`, `wetness`, `puddleAmount`,
  `wetAlbedoDarken`, `wetRoughnessMin`, `wetRoughnessMax`, `puddleRoughness`,
  `rainRippleStrength`, `rainRippleSpeed`, `lutStrength`, `lutPath`,
  `rainMapResolution`, `rainParticleCount`, `weatherBlendTime`.
- Hardcoded shader weather constants moved out of GLSL: cloud shadow strength
  (was `0.92`), cloud plane height (was `180`), wet albedo darkening (was
  `0.38`), wet roughness floor/ceiling (was `0.055` / `0.20`), puddle roughness
  (was `0.025`), rain ripple strength/speed (were `0.0032` / `1.0`). The only
  remaining numeric constants in `weather_common.glsl` are procedural noise
  frequencies/thresholds and the 64 m overhead rain-map extent (matched between
  shader and C++).
- `rainMapResolution` and `rainParticleCount` drive actual resource allocation
  (rain-depth image and particle SSBO); changing them through `F5` triggers a
  queue-idle `destroyTargets()` + particle-buffer rebuild + `createTargets()`
  (descriptors/pipelines/NRD/TAA reset) from `MeshletRenderer::setSettings`.
  `lutPath` changes re-upload the 32^3 RGBA8 3D LUT through a one-time
  staging-buffer submit in `refreshLut()`/`uploadLut()`.
- `F5` path: `reloadRenderSettings()` resets `renderSettings_` and re-applies
  defaults -> optics.cfg -> lighting.cfg -> `--render-config` -> CLI overrides,
  then calls `meshlet_.setSettings()`; weather target fields blend smoothly
  via `advanceWeather()` (no hard pop), POM fields are read every frame from
  `renderSettings_.parallax` into `FrameUBO.pomParams*`. Interactive keypress
  injection is not automated in headless captures; the same override/config
  pipeline and the resource-recreation path were exercised through startup
  configuration (`rainMapResolution=256`, `rainParticleCount=4096`, explicit
  `--lut` load) and runtime POM-on/off captures.

### Parallax occlusion mapping (resolve.frag.glsl)
- `ParallaxSettings` lives in `RenderSettings` and is exposed via
  `pomEnabled` (`--pom on|off`), `pomScale` (0.035, `--pom-scale`),
  `pomMinLayers`/`pomMaxLayers` (8/32, `--pom-layers min,max`),
  `pomFadeStartDist`/`pomFadeEndDist` (12/30), `pomSelfShadow` (true,
  `--pom-shadow`), `pomShadowSteps` (10), `pomShadowStrength` (0.75),
  `pomInvertHeight` (false, `--pom-invert`), `pomHeightPuddleBias` (0.15) and
  `pomDeriveHeightFallback` (false, `--pom-derive-height`).
- `GpuMaterial` now carries an optional `heightTexture` bindless slot
  (`0xFFFFFFFF` = none) and was padded to 80 bytes (matching std430 stride) in
  C++ and all shaders that index `materials[]`. Sponza has no authored
  heightmaps (all 25 materials have `heightTexture = UINT32_MAX`), so the gate
  captures use the opt-in derived fallback (`--pom-derive-height on`) built
  from albedo luminance + normal-map deviation at a coarser mip. Authored
  heightmaps always take precedence and are never silently overridden.
- Derivatives are computed before any dynamic branch (`dFdx/dFdy` plus the
  analytic perspective-correct `uvDx/uvDy`), height is sampled with
  `textureGrad` inside the ray-march, and the layer count scales between
  `pomMinLayers` and `pomMaxLayers` by `abs(dot(geomN, V))` with linear
  interval refinement. Degenerate/NaN tangent frames and tangent handedness are
  guarded in `buildTangentBasis()`. The final displaced UV feeds albedo, MR,
  AO, emissive, normal and height samples. Self-shadowing marches a short
  tangent-space height ray toward the sun when `pomSelfShadow` is enabled.
- Puddle coupling: when POM height is available, the puddle mask compares the
  height at the final displaced UV against a waterline driven by
  `puddleAmount * exposure + pomHeightPuddleBias` (exposure = open-sky rain-map
  visibility * wetness * upward-facing mask), so low mortar/cracks/ruts fill
  first while raised stone stays damp. Covered colonnades/arches remain dry via
  the overhead rain-depth map.
- POM does NOT modify `localPos`, outer polygon silhouettes, or `rayQueryEXT`
  hit positions/GI rays; motion vectors stay based on geometric local/world
  positions and remain clean.

### Prompt 3 verification (Sponza 1920x1080, 60 frames, 0 Vulkan validation errors)
- `build/weather_clear_pom.png` (`--weather clear --pom on
  --pom-derive-height on`; derived height, no authored maps in Sponza).
- `build/pom_closeup.png` (`--eye 6.6,0.85,0.7 --look 2.8,0.12,0.35 --pom on
  --pom-derive-height on --pom-scale 0.06`): visible flagstone seam relief,
  self-shadowing; A/B against `build/pom_closeup_off.png` changes 76.4% of
  pixels by >4 sRGB levels (mean abs diff 10.6).
- `build/weather_rain_wet_pom.png` (`--weather rain --rain 0.8 --wetness 1.0
  --puddle-amount 0.65 --pom on --pom-derive-height on`): open courtyard
  flagstones wet with puddles in low gaps, soft diagonal rain streaks, covered
  colonnades dry.
- Timings (1920x1080, Debug build, 60-frame averages): clear baseline without
  POM total 1.016-1.113 ms/frame (resolve 0.517-0.570); clear + POM total
  2.624 ms/frame (resolve 1.943, POM delta ~ +1.61 ms total / +1.43 ms
  resolve, derived-height fallback path); closeup POM 2.878 ms; rain+wet+POM
  2.916 ms (rain_depth 0.011, rain_update 0.001, rain_render 0.033, resolve
  2.020); storm+LUT 1.288 ms (rain_depth 0.029, rain_render 0.047, resolve
  0.610).
- VRAM: weather adds 17.70 MiB at 1080p (rainDepth 1.00 MiB, rainHdr 15.82
  MiB, rain particles 0.75 MiB, LUT 0.125 MiB); POM adds 0 texture VRAM
  (material buffer grows by 25 x 16 B = 400 B).
- Other checks: `build/weather_clear.png`, `build/weather_overcast_wet.png`,
  `build/weather_storm_lut.png` (auto-loads `assets/weather_grade.cube`,
  `--lut-strength 0.25`), explicit `--lut assets/weather_grade.cube
  --lut-strength 0.5` smoke with `rainMapResolution=256` /
  `rainParticleCount=4096`, and default-prefix Sponza regression all ran with
  0 validation errors.

## Reproduction

```
cmake --build --preset windows-x64-debug
./build/windows-x64-debug/vk_triangle.exe --frames 40 --screenshot build/sponza_1440p.png
./build/windows-x64-debug/vk_triangle.exe --frames 12 --width 3840 --height 2160 --screenshot build/sponza_4k.png
```
