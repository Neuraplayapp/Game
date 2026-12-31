# Graphics + performance research for 4K ultra photoreal on a 16 GB RTX

Date: 2026-12-25
Scope: validated, externally evidenced techniques that raise visual fidelity while
lowering frame time or memory pressure. Every claim below is tied to a primary
source (vendor technical blog, Khronos/Microsoft documentation, SIGGRAPH/HPG
paper, or the owning open-source project). Numbers marked "expected" are
hypotheses to verify with the acceptance rows, not measured results.

This pass is a research deliverable only. No renderer code, shaders, build
rules or scenes were changed, so no build/test was run. Each track names the
acceptance row, capture and log that turn it into a backlog item under the
project's normal evidence rules.

---

## 0. TL;DR - ranked win/wins

| Rank | Track | Visual gain | Performance / memory gain | Evidence strength | Priority |
| --- | --- | --- | --- | --- | --- |
| 1 | DLSS Multi Frame Generation + NVIDIA Reflex (open item L17b) | Presentation smoothness; no renderer quality loss | Presented FPS 2x-6x for the same rendered frames; Reflex keeps latency down | NVIDIA DLSS 4.5, DLSS 4, DLSS 3 integration, Reflex SDK | P0 |
| 2 | Run DLSS 4.5 at lower internal presets at 4K (already wired K/M/L presets) | NVIDIA: second-gen transformer Performance mode is comparable to or beats native; Ultra Performance "truly viable" at 4K | 2.25x fewer shaded pixels than Quality, 4x fewer than native (Performance), 9x fewer (Ultra Performance) | NVIDIA DLSS 4.5 blog; repo code already selects presets K/M/L | P0 |
| 3 | Make DLSS Ray Reconstruction the default denoise path; tune SHARC; evaluate NRC / ReSTIR PT | Cleaner GI, reflections and penumbra at lower sample counts; glossy cache support via SHARC directional encoding | RR measured as fast or faster than NRD at the same test; SHARC update covers ~4% of pixels per frame | RTXGI ShARC guide, RTX Kit 2026.2/2026.3, RTXGI README, arXiv NRC paper | P0 |
| 4 | RTX Mega Geometry 2.0 + meshoptimizer clusterlod for full-detail RT geometry | Ray-traced shadows/reflections see the same full-detail geometry as raster; no fallback-mesh holes; seamless LOD | NVIDIA: BVH builds up to 100x faster; Alan Wake 2 saw 5-20% FPS boost and 300 MB VRAM reduction; streaming cluster LOD | NVIDIA Mega Geometry blogs (2025-2026), Vulkan samples, meshoptimizer v1.0 | P1 |
| 5 | RTX Neural Texture Compression + strict VRAM budgeting | Same-or-better texture fidelity at a fraction of VRAM; room for 4K/8K hero textures | NVIDIA: up to 7x-8x memory reduction vs block compression; BC7 encode 6x faster; inference 20-40% faster; "minimal FPS impact" | NVIDIA RTX Neural Rendering blog, DLSS 4.5 blog, RTX Kit 2026.3, Vulkan Do's/Don'ts | P1 |
| 6 | Volumetric fog: blue-noise depth jitter + temporal accumulation + froxel light culling | Smoother shafts, no slice banding at fewer steps | Temporal supersampling replaces high step counts with a few jittered samples | Bart Wronski SIGGRAPH 2014, Naughty Dog TLOU2 talk, Epic VSM coarse pages | P1 |
| 7 | Resolution-aware post: bloom mip chain, half-res DoF for gameplay | Smoother, energy-conserving bloom; cleaner bokeh | Half/quarter-res scatter-gather work instead of per-output-pixel taps | Jimenez SIGGRAPH 2014 | P1 |
| 8 | Clustered light bins + shadow-caster budget | Many lanterns/fires visible without popping | Per-pixel O(N) light loop becomes per-cluster small lists | Olsson et al. Clustered Shading (HPG 2012); Epic VSM many-lights notes | P2 |
| 9 | DLSS 5 3D-guided neural rendering + RTX Hair/Skin/Neural Materials (when SDK/GPU allow) | Largest photoreal uplift for characters, hair, skin and materials; RT input "dramatically" improves it | Neural hair (LSS) uses less geometry for a better fit; neural materials up to 5x faster shading | NVIDIA DLSS 5 / RTX Kit blogs (Sep-Dec 2026), RTX Neural Rendering (Jan 2025) | P2 (conditional) |
| 10 | Vulkan memory/submission hygiene | None visible | Avoids VRAM demotion stutter; fewer pipeline flushes | NVIDIA Vulkan Do's and Don'ts | P0 (low risk) |
| - | VRS, VSM, SER, async compute overlap | Mixed | Mixed / unproven for this pipeline | See section 3L; do not adopt before the above | Park |

Target arithmetic for the host-class RTX 16 GB card (project notes name an
RTX 5080 16 GB):

- 3840x2160 = 8.29 M pixels. DLSS Quality (0.67x) renders 2560x1440 = 3.69 M
  pixels (44%). Performance (0.50x) renders 1920x1080 = 2.07 M (25%).
  Ultra Performance (0.33x) renders 1280x720 = 0.92 M (11%).
- The renderer is shading-bound at 4K without upscaling: in the G2 profile the
  largest items (resolve 6.5 ms, GI 2.6 ms, NRD reblur 5.2 ms, volumetric
  3.7 ms) all scale with internal pixel count. Moving from Quality to
  Performance removes ~44% of those pixels again (2.07 M vs 3.69 M), and
  moving to Ultra Performance removes ~75%.
- Memory headroom is real but bounded: the acceptance matrix caps GPU peak at
  13 GB (3 GB spare) and the project measured 2.9 GiB of unique texture VRAM
  at 4K. Frame generation, neural features and denser geometry all consume
  the spare 3 GB, so memory work (Track E) belongs alongside the visual work.

---

## 1. Current baseline and constraints (repo facts)

Sources in this section are the repository's own logs and trackers, not web
research.

| Fact | Value | Where |
| --- | --- | --- |
| 4K courtyard, DLSS off | 140 frames / 4 s (~35 fps), GPU 24.13 ms avg / 29.38 ms max | `BACKLOG_STATUS.md` interactive perf row (2026-12-25), `build/tests/perf_interactive_4k*.log` |
| 4K courtyard, DLSS Quality | 234 frames / 4 s (~58 fps), GPU 13.35 ms avg / 18.25 ms max | same |
| 4K courtyard, DLSS Quality + RR | 224 frames / 4 s (~56 fps), GPU 14.93 ms avg / 18.33 ms max | same |
| 4K sandbox pass profile (DLSS off, NRD path) | avg 20.347 ms: resolve 6.499, gi_query 2.640, reblur 5.161, sigma 0.793, volumetric 3.725, taa 0.402, tonemap 0.110 | `BACKLOG_STATUS.md` G2 row (2026-12-24), `build/tests/g2_*.log` |
| 4K Sponza pass profile (DLSS off, NRD path) | avg 27.047 ms: resolve 8.598, gi_query 4.844, reblur 7.367, volumetric 4.151 | same |
| RR vs NRD at 640x360, Quality | RR total 1.011 ms vs NRD + SR 1.092 ms | `BACKLOG_STATUS.md` L2d row |
| Unique texture VRAM at 4K | 2.9 GiB | `TODO.md` Step 1 lazy-upload item |
| GPU peak threshold | <= 13 GB, >= 3 GB spare | `ACCEPTANCE_MATRIX.md` |
| Target 4K rows | PERF-4K-Q (Quality + RR), PERF-4K-N (off), PERF-4K-H (high + bloom), PERF-BREAK | `ACCEPTANCE_MATRIX.md` |
| Upscaler presets exposed | off, dlaa, quality, balanced, performance, ultra | `src/dlss_runtime.h`, `src/main.cpp` |
| Transformer preset selection | K for DLAA/quality/balanced/ultra-quality, M for performance, L for ultra-performance | `src/dlss_runtime.cpp` (evaluate / evaluateRayReconstruction) |
| DLSS libraries staged / probed | `sl.dlss.dll`, `sl.dlss_d.dll`, `sl.dlss_g.dll`, `sl.reflex.dll`; DLSS 5 `sl.dlss_nr.dll` probed and reported absent in Streamline 2.14.16 | `src/dlss_hook.cpp`; `DIAGNOSIS.md` |
| Frame gen state | settings (`dlssFrameGen`, `dlss5Enabled`) and DLLs exist; no frame-generation or presentation hook yet | `BACKLOG_STATUS.md` L17b row; `src/main.cpp` settings printout |
| GI pass shape | one compute pass at render extent: jittered sun shadow + SHARC diffuse query + glossy reflection ray, outputs RR guides and NRD packing | `shaders/gi.comp.glsl` |
| SHARC shaders | update, resolve, query shaders present and included from `gi.comp.glsl` | `shaders/sharc_*.comp.glsl`, `shaders/gi.comp.glsl` |
| Fog | half-res raymarched froxel fog with TLAS sun visibility, temporal reprojection, HG phase, bilateral upsample | `TODO.md` Step 3; `shaders/volumetric.comp.glsl`, `volumetric_temporal.comp.glsl` |
| Mesh pipeline | meshoptimizer v0.22 FetchContent; 64 verts / 124 tris meshlets; GPU frustum + HZB cull; visibility buffer; `vkCmdDrawIndexedIndirectCount` | `PROJECT_CONTEXT.md` Phase 2; `src/meshlet.{h,cpp}`, `src/accel_struct_manager.{h,cpp}` |
| RT effects | ray queries against TLAS from `gi.comp.glsl` (sun/GI/specular), `resolve` path via `hybrid_common.glsl`, `point_lights.glsl` (point/spot shadows), `rain_depth.comp.glsl` | `shaders/*.glsl` |
| Runtime actors outside TLAS | several runtime bodies set `noTlas = true` (gear, player gear, tools, horizon ring, one NPC path); some skinned bodies now refit into the TLAS | `src/meshlet.cpp` |
| Photo mode DoF | 28-tap golden-angle disc DoF in `tonemap.frag.glsl` (output-res pass) | `shaders/tonemap.frag.glsl`; L17a row |
| Point lights | per-pixel loop with ray-query shadows, up to 64 active lights | `shaders/point_lights.glsl` |
| Current volumetric step count | 8 / 16 / 28 / 40 for low / medium / high / ultra presets | `src/main.cpp` |

---

## 2. Method - how each step was searched and verified

Because the request is "google each step and find external evidence", the working
rule was: one search per candidate technique, then read the primary source, then
only keep techniques with a documented fidelity and/or performance win.

Search trail (search engine, query, what it surfaced):

| # | Engine | Query | Key results used |
| --- | --- | --- | --- |
| 1 | DuckDuckGo HTML | DLSS 4 multi frame generation NVIDIA official blog performance | DLSS 4.5 developer blog (Jan 2026), DLSS 4 research page, DLSS 4.5 CES 2026 coverage |
| 2 | DuckDuckGo HTML | NVIDIA Reflex SDK frame generation latency best practices official developer | Reflex SDK page, DLSS 3 integration guide, Reflex 2 "Frame Warp" coverage |
| 3 | Brave Search | RTX Mega Geometry NVIDIA developer blog | Mega Geometry Vulkan samples (Feb 2025), DX SM 6.10 + RTX MG roundup (Dec 2026), Mega Geometry 2.0 / RTX Kit 2026.3 (Sep 2026), GDC 2026 foliage / ReSTIR PT |
| 4 | Brave Search | NVIDIA RTX Neural Shading Neural Texture Compression performance memory savings developer blog | RTX Neural Rendering launch blog (Jan 2025), NTC SDK 0.9 in DLSS 4.5 blog, RTX Kit 2026.3 notes |
| 5 | Brave Search | Unreal Engine 5 Virtual Shadow Maps documentation performance Nanite cached pages | Epic VSM documentation (pages, caching, SMRT, invalidation) |
| 6 | Brave Search | Vulkan fragment shading rate VRS best practices performance quality NVIDIA AMD developer | NVIDIA Advanced API Performance: VRS; Khronos `VK_KHR_fragment_shading_rate` announcement |
| 7 | Brave Search | volumetric fog froxel temporal reprojection half resolution performance best practices SIGGRAPH Wronski | Bart Wronski SIGGRAPH 2014 froxel fog slides; Naughty Dog TLOU2 volumetric talk; Frostbite 2015 |
| 8 | Brave Search | meshoptimizer cluster LOD Nanite GPU driven rendering performance meshlets best practices | meshoptimizer v1.0 (`clusterlod.h`, spatial meshlets); Nanite SIGGRAPH 2021 slides; Stack Exchange cluster overview |
| 9 | Brave Search | NVIDIA Neural Radiance Cache NRC RTXGI performance vs SHARC path tracing developer | RTXGI 2.0 README (NRC + SHaRC), NRC integration guide, NRC paper (arXiv 2106.12372) |
| 10 | Direct fetch | (URL from search results) | Primary sources listed in section 6 were fetched directly, including NVIDIA blogs, Epic docs, Khronos, Microsoft DirectX blog, meshoptimizer, RTXGI guide, NVIDIA Vulkan best-practices post |

Note on "Google": Google's result page requires JavaScript for automated
clients, so it could not be read as a text page from this environment. Search
discovery was therefore done through DuckDuckGo's HTML endpoint and Brave
Search, and every retained claim was then checked against the primary page
fetched directly (section 6 says which ones were fetched and which were only
read from search-index snippets). No claim in the recommendation tables rests
on a search snippet alone.

Selection rule for a "win-win" claim:

1. The primary source documents either (a) better image quality at equal cost,
   or (b) lower cost at equal quality, and ideally both.
2. The technique is reachable from Vulkan 1.3 + RTX on Windows, with a
   documented fallback when a vendor feature is absent.
3. It can be measured with the existing harness: `tools/run_scripted_test.py`,
   the `[perf]` pass timings, the 4K rows of `ACCEPTANCE_MATRIX.md`, and a
   captured frame at 1280x720 or larger.

Caveats are stated per track. Where a source is vendor-reported (NVIDIA,
Epic) or third-party preprint, that is called out.

---

## 3. Validated win-win tracks

### Track A - Frame generation and Reflex (existing open item L17b) [P0]

What the evidence says:

- DLSS 4 introduced Multi Frame Generation on RTX 50 Series: up to three
  generated frames per conventionally rendered frame, paced with hardware flip
  metering, plus a transformer model for SR/RR/DLAA. Source: NVIDIA, "NVIDIA
  RTX Neural Rendering Introduces Next Era..." (Jan 2025),
  https://developer.nvidia.com/blog/nvidia-rtx-neural-rendering-introduces-next-era-of-ai-powered-graphics-innovation/
- DLSS 4.5 (CES 2026): a 6x Multi Frame Generation mode and Dynamic Multi
  Frame Generation that shifts the multiplier in real time; the DLSS MFG
  Streamline plugin delivers Dynamic MFG and the 6x mode. Source: NVIDIA, "NVIDIA
  DLSS 4.5 Delivers Super Resolution Upgrades and New Dynamic Multi Frame
  Generation" (Jan 14, 2026),
  https://developer.nvidia.com/blog/nvidia-dlss-4-5-delivers-super-resolution-upgrades-and-new-dynamic-multi-frame-generation/
- Integration best practices from NVIDIA's DLSS 3 integration guide: integrate
  SR before post-processing; place Reflex markers in the pipeline where the
  application should sleep; pass HUD-less color and UI color to frame
  generation; disable frame generation in menus and scene transitions; validate
  camera matrices/depth/motion vectors (the SDK's imgui plugin), use ICAT and
  FrameView, and swap dev DLLs for production DLLs. Source: NVIDIA, "How to
  Successfully Integrate NVIDIA DLSS 3" (Jun 2023),
  https://developer.nvidia.com/blog/how-to-successfully-integrate-dlss-3/
- Reflex low-latency mode synchronizes CPU and GPU for just-in-time rendering;
  Reflex 2 Frame Warp reduces latency further (NVIDIA claims up to 75% vs
  native rendering in the Jan 2025 blog; GeForce coverage of Reflex 2 in THE
  FINALS, Dec 10, 2026, states up to 74% PC latency reduction). Sources:
  https://developer.nvidia.com/performance-rendering-tools/reflex ,
  https://developer.nvidia.com/blog/optimizing-system-latency-with-nvidia-reflex-sdk-available-now/ ,
  https://www.nvidia.com/en-us/geforce/news/reflex-2-the-finals-pc-latency-optimization-guide/

Why this is a win-win here:

- Rendered frame cost is unchanged, but the displayed rate is multiplied: at
  the measured 4K Quality + RR GPU time of 14.93 ms (~67 fps rendered), 2x-3x
  MFG targets 130-200 presented fps for the same image quality; at 13.35 ms
  (~75 fps) the same applies. Presentation smoothness improves without
  reducing ray-traced content.
- Reflex is the safety rail: without it, frame generation adds presentation
  latency; with Reflex markers the CPU/GPU queue is kept short, which the
  DLSS 3 guide calls the expected pairing with frame generation.
- This is the only track that targets "4K ultra at 60+ fps displayed" while
  keeping the current transparent + RT content; everything else lowers the
  cost of the rendered frame.

Repo fit:

- `src/dlss_hook.cpp` already probes `sl.dlss_g.dll` and `sl.reflex.dll`.
- `src/main.cpp` already parses/prints `dlssFrameGen` and `dlss5Enabled`, and
  the Streamline manual-hook runtime is in `src/dlss_runtime.{h,cpp}`.
- `BACKLOG_STATUS.md` lists L17b as open with the exact gap: "DLSS-G DLLs
  staged, setting exists, no frame-generation pass or presentation hook yet."

Caveats:

- Multi Frame Generation is an RTX 50 Series feature; on RTX 40 cards only
  single-frame generation is available (DLSS 3 generation). Keep the feature
  optional and capability-gated; DLSS 4.5 SR/RR transformer upgrades still
  apply to all RTX cards.
- Frame generation must be disabled in menus, loading screens, camera cuts
  and photo mode; validate HUD/UI composition; re-create resources on resize
  and scale change (the runtime already has `releaseResources()`).
- Frame generation does not reduce VRAM; reserve budget under the 13 GB cap.
- Measure input latency, not just FPS: add a FrameView/Reflex-marker log line
  plus the existing camera/input path timing.

Validation: run the PERF-4K-Q and PERF-4K-H rows with `dlssFrameGen=2x/3x`
(or Dynamic), log the Streamline frame-gen state, render 180 frames, report
average/p95/max *rendered* GPU ms and *presented* frames per second; capture
one 4K gameplay frame with HUD and one HUD-less frame for input validation;
run the Debug validation smoke (0 VUID). Compare against the 13.35 / 14.93 ms
baseline in the same session.

Implemented and verified (L17b, 2026-12-26):

- Engine wiring: `src/dlss_runtime.{h,cpp}` + `src/main.cpp` integrate DLSS-G
  (`sl.dlss_g`), Reflex (`sl.reflex`) and PCL (`sl.pcl`) through Streamline
  2.14.16 manual hooking on Vulkan. The present swapchain is UNORM
  (`B8G8R8A8_UNORM`) with scene+UI rendered into the SRGB offscreen
  `presentImage_` and byte-copied to the back buffer because `sl.dlss_g`
  rejects SRGB swapchain formats. Per frame the app applies
  `slDLSSGOptions` (`mode=eOn`, `numFramesToGenerate`, HUD-less/UI formats,
  `enableUserInterfaceRecomposition`, `queueParallelismMode`,
  `onErrorCallback`), tags depth, motion vectors, HUD-less color and
  premultiplied UI color+alpha with `slSetTagForFrame` (requires
  `eUseFrameBasedResourceTagging`), runs Reflex sleep + PCL markers, and polls
  `slDLSSGGetState` for presented-frame counts. Settings: off/2x/3x/4x/6x/
  dynamic (dynamic reports unsupported on this Vulkan driver, fixed
  multipliers work); FG is suspended in launcher/editor/menu/photo mode and
  after runtime status errors until the setting changes.
- Bring-up findings that any Vulkan DLSS-G integration must handle (all seen
  in logs, fixed here):
  - DLSS-G only interpolates a swapchain created through the interposer's
    `vkCreateSwapchainKHR` hook; announce intent before create
    (`setFrameGenSwapchainWanted`) because the plugin also changes the buffer
    count (log: "Requesting swap-chain (1280,720) with 2 buffers, using 6
    buffers", cf. NVIDIA-RTX/Streamline issue #130).
  - The interposer's `vkCreateWin32SurfaceKHR` wrapper dereferences its
    instance dispatcher; calling it before `slSetVulkanInfo` crashed at
    `sl.interposer.dll+0x36f8e`. Resolve the proxy after instance creation and
    recreate the surface through it after `attachDevice()` so the
    surface-to-HWND map is populated (plugin log: "HWND ... resolved via
    interposer surface map"; otherwise "Could not find a window corresponding
    to this application").
  - DLSS-G pauses with "DLSS-G disabled: window not focused" while the window
    is not foreground; interactive test runs need focus (the harness now
    re-requests foreground every 250 ms and the runner supports visible
    `runSeconds` scenarios).
  - DLSS-G runs a present pacer thread; without a hooked swapchain
    `slDLSSGGetState` warned every frame. Do not poll state before frame
    generation has been active.
  - Streamline clones tagged depth/motion-vector inputs for present; the depth
    image needs `VK_IMAGE_USAGE_TRANSFER_SRC_BIT` or validation reports
    VUID-vkCmdCopyImage-aspect-06662. After that fix our resources emit zero
    VUIDs; remaining validation VUIDs with FG on are all on Streamline-owned
    images (`nv.sl.dlss_g.tex2d.fake-swapchain-buffer`,
    `nv.sl.common.clone.tagVolatile.*`) and match the upstream bug family in
    NVIDIA-RTX/Streamline issue #112.
  - `slDLSSGOptions::flags=eRetainResourcesWhenOff` plus swapchain recreation
    on on/off transitions follows ProgrammingGuideDLSS_G.md sections 6.4/18
    (off-screen rendering otherwise adds a copy and queue sync when off).
- Sources found during implementation (external evidence for the rules above):
  - Interposer Vulkan wrapper (present/swapchain/surface hook contract):
    https://raw.githubusercontent.com/NVIDIA-RTX/Streamline/main/source/core/sl.interposer/vulkan/wrapper.cpp
  - Bundled Streamline 2.14.16 docs: `external/streamline/docs/ProgrammingGuideDLSS_G.md`
    (HAGS requirement line 46, tags/extents section 5, options section 6,
    presented-frame counters section 13, integration checklist section 17,
    swapchain on/off section 18, VSync/hybrid section 22),
    `ProgrammingGuideManualHooking.md` (Vulkan hooks section 4.2, device info
    section 5.2, resource tagging section 6.2, `presentCommon` warning).
  - GitHub issues: NVIDIA-RTX/Streamline#82 (Vulkan reported as always 0
    presented frames), #112 (DLSS-G Vulkan pacer plugin-owned semaphore/image
    validation VUIDs), #130 (swapchain hook logs buffer count 2 requested ->
    4/6 used, pacer behavior on `VK_SUBOPTIMAL_KHR`).
- Measured evidence in this tree:
  - Named Release test `tools/tests/l17b_frame_gen.json` PASS 37.6 s,
    `build/tests/l17b_frame_gen.log`: `[dlssg] exit: active app frames=1871
    presents=1871 presented=3742 avg multiplier=2.00x last=2 state=ok` at
    1280x720 DLSS Quality (render 853x480) with `hudless=1 ui=1
    recomposition=1`.
  - 4x MFG at 1920x1080 DLSS Quality (`build/tests/l17b_mfg4x_1080.log`):
    `numFramesToGenerate=3 (4x presented)`, `exit: active app frames=990
    presents=990 presented=3960 avg multiplier=4.00x last=4 state=ok`, VRAM
    estimate 345.4 MiB, GPU 3.902 ms/frame (about 123 app fps / 495 presented
    fps on the uncapped test window).
  - 4K DLSS Quality headless capture (`build/tests/l17b_4k_capture.log`):
    render 2560x1440 -> 3840x2160, DLSS-G state `maxFramesToGenerate=5 (6x
    max) dynamicMFG=unsupported vramEstimate=1109.8 MiB
    minWidthOrHeight=100 status=ok`, options `hudless=1 ui=1 recomposition=1`,
    GPU 10.277 ms/frame, captures `build/tests/l17b_4k_hud.png` (HUD) and
    `build/tests/l17b_4k_hud_hudless.png` (scene only, no UI); hidden window
    means 1.00x presented (DLSS-G requires a focused window).
  - Debug validation smoke without FG (`build/tests/l17b_debug_validation.log`):
    exit 0, validation layers ON, 0 VUID, DLSS evaluate ok=12 errors=0.
  - Focused verbose run `build/tests/l17b_fix_vis5.log`: swapchain hook
    "using 6 buffers", HWND via interposer surface map, "DLSS-G
    interpolation state changed from disabled to enabled", exit presented
    4385 over 2193 app frames avg 2.00x.
- Remaining to close the 4K goal with this track: run the PERF-4K-Q/H rows on a
  real 4K display (this test machine is 2560x1440, so true 4K presentation
  could not be measured); add a FrameView/Reflex latency number and PCL stats
  ping message; revisit Dynamic MFG if a driver exposes
  `bIsDynamicMFGSupported=eTrue`; verify HAGS is enabled on target machines
  (documented DLSS-G requirement, `eHardwareSchedulingRequired`).

### Track B - Use the DLSS 4.5 transformer presets aggressively at 4K [P0]

What the evidence says:

- DLSS 4.5's second-generation transformer for Super Resolution uses 5x more
  compute and an expanded training set; NVIDIA states "Performance Mode is now
  comparable to - and can even beat - native image quality, while Ultra
  Performance has evolved into a truly viable mode for 4K gaming". Source:
  NVIDIA DLSS 4.5 blog (Jan 14, 2026), URL above.
- DLSS 4's transformer architecture uses self-attention over a much larger
  pixel window than the earlier CNN; the transformer models are backward
  compatible with existing SR and RR integrations. Source: NVIDIA RTX Neural
  Rendering blog (Jan 2025), URL above.
- The repo already runs Streamline 2.14.16 / NGX 310.9.16, which the project's
  own diagnosis identifies as the DLSS 4.5 SDK with transformer presets K/M/L,
  and `src/dlss_runtime.cpp` already maps DLAA/Quality/Balanced/UltraQuality to
  K, Performance to M and UltraPerformance to L. Source: `DIAGNOSIS.md`
  section 2.2; `src/dlss_runtime.cpp`.

Why this is a win-win here:

- Visual: the second-generation transformer is the highest-quality temporal
  upscaler in the stack, and the evidence says its lower presets now compete
  with native, so the quality floor rises while resolution falls.
- Performance: pixel-linear passes (resolve, GI query, NRD/RR, volumetric,
  bloom, DoF, tonemap) all shrink with the internal resolution. Moving from
  Quality to Performance at 4K is 1.78x fewer shaded pixels; moving to Ultra
  Performance is 4x fewer. Expected (to be measured, not promised): resolve
  ~6.5 ms at 4K native -> ~1.6 ms at 1080p internal, before other gains.

Repo fit:

- No new renderer feature is required to test this; it is a preset/quality
  policy change plus measurements. `src/main.cpp` already exposes the presets
  and `src/dlss_runtime.cpp` queries `slDLSSGetOptimalSettings` /
  `slDLSSDGetOptimalSettings` for the exact internal extent.
- Run the existing `tools/quality_benchmark.py` and the 4K rows.
- Consider per-mode defaults: Performance or Balanced for 4K gameplay with RT,
  Quality for 4K without RT, DLAA/Quality for photo mode and reference
  captures. Keep the user override.

Caveats:

- Verify motion stability on thin geometry (foliage alpha cutout, hanging
  chains, fence railings), specular highlights and particles with a panning
  capture sequence; compare against a DLAA still of the same frame with
  PSNR/SSIM plus a visual review.
- NRD/RR/AO costs do not always scale perfectly linearly with pixels; measure
  pass by pass.
- The DLAA reference path must remain available for image-quality comparison
  and for the reference mode (E24).

Validation: add or run PERF-4K-Q at presets Quality, Balanced, Performance and
Ultra Performance in one session; record `[dlss]` render extents, `[perf]`
pass timings, capture one gameplay frame per preset at 4K, compute PSNR/SSIM
against the DLAA frame, and pick the lowest preset that stays visually clean
in motion. Update `tools/quality_benchmark.py` defaults only after the capture
review.

Measured (2026-12-26, `tools/dlss_preset_sweep.py`, sponza 3840x2160, 90 frames,
tex cap 2048, RT/GI/volumetric on, DLSS SR only, FG off, engine default preset
unchanged):

| Preset (transformer) | Internal render | GPU ms/frame | p95 | max | Rendered fps | PSNR vs DLAA | SSIM (luma, 8x8) vs DLAA |
| --- | --- | --- | --- | --- | --- | --- | --- |
| DLAA (K) | 3840x2160 | 30.84 | 31.77 | 33.20 | ~32 | reference | reference |
| Quality (K) | 2560x1440 | 14.67 | 15.28 | 16.08 | ~68 | 27.47 dB | 0.758 |
| Balanced (K) | 2227x1253 | 11.70 | 12.05 | 12.32 | ~85 | 26.69 dB | 0.734 |
| Performance (M) | 1920x1080 | 9.74 | 10.20 | 10.30 | ~103 | 23.90 dB | 0.714 |
| Ultra Performance (L) | 1280x720 | 5.35 | 5.88 | 6.10 | ~187 | 18.05 dB | 0.622 |

- Evidence: `build/tests/dlss_preset_sweep_4k.json`, `build/tests/trackb_dlss_4k_<preset>.log`
  (all exit 0, 0 VUID, `[dlss] exit: evaluate ok=90 errors=0`), captures
  `build/tests/trackb_dlss_4k_<preset>.png`.
- Notes: DLAA logs its extent as `first evaluate ok: 3840x2160 -> 3840x2160`
  (no `render scale` line), so the sweep tool parses either line. The still-frame
  PSNR/SSIM numbers are dominated by stochastic RT/GI noise and DLSS sharpening
  and only coarsely rank presets; the visual review of the 4K captures decided
  the recommendation. Performance keeps architecture and geometry clean with
  slight pattern shimmer on embroidered banners; Balanced is the lowest preset
  with clean banner and foliage detail; Ultra Performance visibly smears banner
  embroidery and foliage and is not photoreal-clean for this content.
- Recommendation recorded (defaults not changed yet so existing golden/perf
  rows stay comparable): 4K gameplay with RT -> Performance (9.7 ms, ~103 fps
  rendered, headroom for 60+ native or 2x MFG) or Balanced (11.7 ms) when the
  budget allows; Quality (14.7 ms) / DLAA (30.8 ms) for photo mode and
  reference captures; avoid Ultra for banner/foliage-rich scenes. Still open:
  panning motion comparison on thin geometry, alpha-cut foliage and speculars
  before changing any default in `tools/quality_benchmark.py` or engine config.
- Also fixed during Track B: with FG off the swapchain is native, so presents
  previously bypassed `sl.common`'s present hook and Streamline logged
  `presentCommon() was not observed` once per SR run. Presents now always go
  through the interposer proxy once Streamline is attached (manual hooking
  requires `presentCommon` every frame); the sweep logs show 0 such errors and
  the Release validation probe (`build/tests/l17b_release_validation_presentcommon.log`)
  and Debug validation smoke (`build/tests/l17b_debug_validation.log`) are
  0 VUID, validation layers ON, evaluate ok=12 errors=0.

### Track C - Ray Reconstruction by default, SHARC tuning, NRC / ReSTIR PT next [P0]

What the evidence says:

- RTXGI 2.0 ships both a Neural Radiance Cache (NRC) and a Spatial Hash
  Radiance Cache (SHaRC). The RTXGI README describes the cache principle:
  replacing the whole path trace with a single ray hit evaluation and cache
  lookup reduces cost with little or no compromise in signal quality.
  Sources: https://github.com/NVIDIA-RTX/RTXGI ; NRC paper "Real-time Neural
  Radiance Caching for Path Tracing", https://arxiv.org/html/2106.12372v1
- SHaRC integration guide (primary source fetched):
  - the update pass should process only a fraction of pixels per frame, e.g.
    one random pixel per 5x5 block (~4% of paths), with full coverage
    distributed over time;
  - a solid baseline is 2^22 cache elements (40 bytes/voxel = 160 MiB with the
    default layout; 64 bytes/voxel = 256 MiB with directional SH encoding);
  - with a static camera roughly 10-20% of elements should be occupied;
    higher occupancy (fast movement) costs performance and can be controlled
    with stale-frame eviction;
  - directional radiance encoding (SHARC_ENABLE_SH_ENCODING) preserves
    directionality for sharp glossy/specular paths at extra memory/accumulation
    cost; responsive lighting mode speeds up transients (flashlights, fires);
  - debug heatmaps for occupancy and bounce count are part of the guide's
    validation method.
  Source: https://raw.githubusercontent.com/NVIDIA-RTX/RTXGI/main/Docs/SharcGuide.md
- RTX Kit 2026.2/2026.3: RTX Global Illumination gets SHaRC improvements and
  DLSS Ray Reconstruction integration; RTX Dynamic Illumination adds ReSTIR PT
  for high-fidelity glossy and mirror reflections, and 3.1 adds DLSS RR
  integration plus ReSTIR PT improvements. Sources: NVIDIA GDC 2026 blog
  (Mar 10, 2026),
  https://developer.nvidia.com/blog/nvidia-rtx-innovations-are-powering-the-next-era-of-game-development/ ;
  RTX Kit 2026.3 notes in the Sep 22, 2026 blog, URL above.
- Repo measurement: RR total 1.011 ms/frame vs NRD + SR 1.092 ms/frame in the
  640x360 wet-courtyard test (L2d row), and the 4K DLSS-off profile spends
  5.161 ms in NRD ReBLUR plus 0.793 ms in SIGMA. Replacing NRD with RR when
  the plugin is present is the single largest measured denoise saving in the
  tree.

Why this is a win-win here:

- RR replaces the ReBLUR + SIGMA pair and denoises using the engine's own
  guides (diffuse albedo, specular albedo, specular hit distance, normal and
  roughness, depth, motion vectors), so the visual result is cleaner at the
  same sample count, and the measured cost is at or below NRD.
- SHARC tuning is a quality/perf dial, not a rewrite: lower update coverage
  and occupancy control cut GI query/update cost; directional encoding improves
  glossy cache lookups where reflections currently pay for an extra ray.
- ReSTIR PT and NRC are the documented next steps for path-traced glossy
  reflections and multi-bounce indirect light; both are in the NVIDIA SDK
  family the project already uses.

Repo fit:

- `shaders/gi.comp.glsl` already emits the three RR guide targets and NRD
  packing; `composite.comp.glsl` adds raw noisy GI when RR is active;
  `src/dlss_runtime.{h,cpp}` handles `sl.dlss_d.dll`; the L2d row documents the
  fallback chain (RR -> NRD + DLSS SR).
- SHARC code is already included in `gi.comp.glsl` through `SharcGlsl.h`,
  `SharcCommon.h` and `shaders/sharc_common.glsl`, with separate update/resolve
  shaders.
- `BACKLOG_STATUS.md` P4-2 still lists reflection/RR quantitative quality and
  non-NVIDIA fallback as open. Add a noise metric (frame-to-frame variance on
  static camera, plus PSNR against the reference path tracer) and keep the NRD
  fallback smoke test.

Caveats / risks:

- NRC is documented as experimental in RTXGI 2.0; it trains online and costs
  GPU time. Treat it as a pilot behind a flag, measured against SHARC.
- RR needs the guide buffers to be exact; verify sign conventions and depth
  encoding before making it default (the repo already has the L2d evidence).
- RTXDI (ReSTIR DI) remains behind the existing Q1 licence question (L3 row);
  ReSTIR PT through RTX Dynamic Illumination has the same licensing decision to
  check before shipping.

Validation: (1) run the RR path as the default for PERF-4K-Q and PERF-4K-H;
(2) capture a glossy wet-cobble reflection frame with RR vs NRD and compare
temporal noise (static camera 60-frame variance) plus a reference-path-tracer
PSNR; (3) log SHARC occupancy/update coverage in the `[perf]` line and test
one aggressive SHARC setting for ms vs noise; (4) keep `phase4_rr.json` and
the Debug validation smoke green.

### Track D - Full-detail ray-traced geometry: RTX Mega Geometry 2.0 + cluster LOD [P1]

What the evidence says:

- RTX Mega Geometry compresses geometry into clusters and reuses them per frame
  while a world is traversed; NVIDIA states it builds ray-tracing structures
  100x faster than previous methods, enabling full-fidelity path tracing of
  massive geometry and dynamic tessellation. Source: NVIDIA GDC 2026 blog
  (Mar 10, 2026), URL above.
- Measured partner result on the same page: Remedy applied RTX Mega Geometry to
  existing assets in Alan Wake 2 and saw a 5-20% FPS boost and 300 MB VRAM
  reduction.
- RTX Mega Geometry 2.0 (RTX Kit 2026.3, Sep 22, 2026) adds streaming of
  continuous level-of-detail clusters for high-density meshes, demonstrated
  with a textured glTF Zorah scene and shipping in Gears of War: E-Day.
  Source: NVIDIA Sep 22, 2026 blog, URL above.
- Gears of War: E-Day uses RTX Mega Geometry to trace rays against the
  full-resolution Nanite meshes the player sees, instead of the Nanite fallback
  mesh, so ray-traced shadows and reflections match what is on screen. Source:
  NVIDIA, "What's New for Game Developers: DirectX Shader Model 6.10 and RTX
  Mega Geometry" (Dec 15, 2026),
  https://developer.nvidia.com/blog/whats-new-for-game-developers-directx-shader-model-6-10-and-rtx-mega-geometry/
- Vulkan support is first-class: open-source samples and libraries exist for
  `VK_NV_cluster_acceleration_structure`, `VK_NV_partitioned_acceleration_structure`,
  `VK_NV_mesh_shader` / `VK_EXT_mesh_shader`, plus `nv_cluster_builder` and
  `nv_lod_cluster_builder`. Source: NVIDIA, "NVIDIA RTX Mega Geometry Now
  Available with New Vulkan Samples" (Feb 6, 2025),
  https://developer.nvidia.com/blog/nvidia-rtx-mega-geometry-now-available-with-new-vulkan-samples/
  ; SDK repository https://github.com/NVIDIA-RTX/RTXMG
- On the CPU-side data preparation, meshoptimizer v1.0 ships `clusterlod.h`:
  "continuous level of detail by generating a hierarchy of clusters that are
  progressively grouped and simplified, similarly to Nanite." The same release
  notes that `meshopt_buildMeshletsSpatial` is especially useful for ray-tracing
  clusters, and that NVIDIA's open-source `vk_lod_clusters` sample uses
  `clusterlod.h` for data generation and implements streaming, compute
  rasterization, etc. Source: https://meshoptimizer.org/v1.html
- Nanite's reference architecture (cluster hierarchy, seamless LOD, GPU-driven
  culling) is documented in Epic's SIGGRAPH 2021 talk:
  https://advances.realtimerendering.com/s2021/Karis_Nanite_SIGGRAPH_Advances_2021_final.pdf

Why this is a win-win here:

- Ray-traced shadows, reflections and GI currently trace a single TLAS mesh per
  installed asset. As imported scans, fractured chunks and terrain-scale
  geometry grow, the raster path gets dense detail while RT gets a lower-detail
  or fallback representation. Cluster-accelerated RT removes that mismatch, so
  ray-traced output gains real geometric detail; the same clusters make BVH
  builds cheaper and streaming possible, so cost falls as fidelity rises.
- The engine already has the right substrate: meshlets (64 verts / 124 tris),
  a meshlet cache, indirect-count draws, GPU culling and a TLAS manager. The
  missing pieces are (a) generational/continuous LOD clusters instead of one
  LOD per mesh, and (b) a BLAS layout that uses the cluster extensions.
- Partitioned TLAS directly matches the engine's fracture/debris feature set:
  only regions that change (new chunks, moving rubble) need rebuilding instead
  of the whole structure.

Repo fit:

- Asset cook: add a cluster hierarchy pass using meshoptimizer 1.x `clusterlod.h`
  (upgrade from v0.22 in `CMakeLists.txt`) and/or `nv_lod_cluster_builder`;
  store LOD node bounds, parents, error thresholds and per-cluster mesh data in
  the existing `.vmeshlet`/meshlet cache path (`src/meshlet.{h,cpp}`).
- GPU visibility: extend the existing HZB/frustum cull (`shaders/cull.comp.glsl`)
  to walk the cluster DAG and select per-cluster LOD; keep the current flat
  meshlet draw as fallback for assets without clusters.
- Ray tracing: build cluster BLAS via `VK_NV_cluster_acceleration_structure`
  and update dynamic parts through `VK_NV_partitioned_acceleration_structure`
  in `src/accel_struct_manager.{h,cpp}`. Keep the classic triangle BLAS path
  when the extensions are absent.
- Large scenes: stream cluster pages from `assets_cooked` so VRAM stays inside
  the 13 GB budget (Mega Geometry 2.0 streaming + the existing terrain cell
  streaming).
- Fallback details: audit `noTlas` runtime actors (player gear, tools, horizon
  ring, some NPC path) so visible casters such as a sword in hand actually
  cast ray-traced shadows; any skinned actor that remains `noTlas` is invisible
  to the ray tracer.

Caveats:

- Vulkan extensions are NVIDIA-specific; the target is an RTX card, but keep
  the feature-detected fallback so AMD/Intel still render.
- Cook time and asset size increase; cluster generation should run in the cook
  tool and be cacheable, not at load time.
- Start with one scene (e.g. keep_courtyard + Sponza) and measure BLAS build
  time, TLAS refit time, VRAM and RT pass ms; the existing `[perf]` line and
  `--profile`-style output already separates GI query from resolve.

Validation: before/after in one session on Sponza and keep_courtyard at 4K:
BVH build ms, TLAS update ms, GI query ms, VRAM peak (budget UI), plus a
ray-traced shadow capture of a dense prop (crockery/foliage) and a reflection
capture where the old path used a fallback mesh; confirm 0 VUID in Debug.

### Track E - Texture fidelity inside 16 GB: NTC, budget guardrails, GPU decompression [P1]

What the evidence says:

- RTX Neural Texture Compression (NTC) uses small neural decoders with latent
  textures and positional encoding; NVIDIA claims up to 7x more VRAM or system
  memory saving than traditional block-compressed textures at the same visual
  quality (Jan 2025), up to 8x disk memory improvement on the RTX Kit page,
  and the 0.9 SDK update made BC7 encoding 6x faster and inference 20-40%
  faster with "minimal FPS impact" (Jan 2026). Sources:
  https://developer.nvidia.com/blog/nvidia-rtx-neural-rendering-introduces-next-era-of-ai-powered-graphics-innovation/ ;
  https://developer.nvidia.com/blog/nvidia-dlss-4-5-delivers-super-resolution-upgrades-and-new-dynamic-multi-frame-generation/ ;
  https://developer.nvidia.com/rtx-kit
- RTX Kit 2026.3: NTC 0.10 beta adds a Microsoft DirectX 12 Agility SDK preview
  path with Linear Algebra for Tensor Core-accelerated decompression; RTX
  Neural Shading 1.4 follows the same toolchain. Source: NVIDIA Sep 22, 2026
  blog, URL above.
- DirectX Shader Model 6.10 (Agility SDK 1.621) makes DirectX Linear Algebra
  generally available, combining Cooperative Vectors and WaveMMA; NTC adds a
  platform-independent LinAlg path. Source: NVIDIA Dec 15, 2026 blog, URL
  above. Verify the Vulkan equivalent for this engine (Slang/spirv with
  cooperative-vector support, or the SDK's cross-platform path) before
  committing.
- Memory hygiene is documented by NVIDIA's Vulkan best-practices post: use
  `VK_EXT_memory_budget` to keep allocations below the OS/process budget to
  avoid stutters from demotion, and `VK_EXT_pageable_device_local_memory` to
  give critical resources priority and avoid promotions/demotions. Source:
  https://developer.nvidia.com/blog/vulkan-dos-donts/ (updated Jan 14, 2025).
- Asset decode: Microsoft's DirectStorage 1.1 GPU decompression uses GDeflate
  with 64 KiB tiles; each tile is decompressed by a thread group on the compute
  queue while copy queues stage compressed data to the GPU and results to the
  final resource; staging buffers of about 128 MiB are recommended to saturate
  the IO stack; the GDeflate codec/HLSL reference implementation is released
  under Apache 2.0 for non-DirectX platforms. Source:
  https://devblogs.microsoft.com/directx/directstorage-1-1-now-available/

Why this is a win-win here:

- 4K photoreal wants high-resolution albedo/normal/roughness on hero assets
  (masonry, wood, cloth, skin). At 4K current unique texture VRAM is 2.9 GiB;
  more detail or 8K hero textures fit inside 16 GB only if textures get
  smaller per texel. NTC's 7x-8x claim is the difference between "cannot ship
  the set" and "fits with headroom"; the same source reports the decode cost
  is small.
- Texture streaming cost during 4K play is often CPU/IO-bound; tiled GPU
  decompression plus a proper staging size moves that work to copies/compute
  and lowers load/stream hitches.
- Keeping the budget extension and pageable-memory priorities in place is a
  pure stutter reduction; the engine already respects a 13 GB self-imposed cap
  and measures texture VRAM.

Repo fit:

- Textures are BC-compressed at cook and uploaded lazily (`src/bc_compress.*`,
  `assets_cooked`, `TODO.md` Step 1 items). Add NTC as an optional compressed
  representation next to BC7 in the cook output and decode in the material
  path (`shaders/resolve.frag.glsl`) behind a material flag; keep BC7 fallback.
- Extract the budget query and priority hints into the renderer's allocator
  wrapper (the project links VMA; VMA exposes budget/priority helpers).
- `src/asset_pack.cpp` / asset streaming: add a GDeflate decode path on the
  compute queue (or `VK_NV_memory_decompression` if validated) for streaming
  4K texture pages and cooked cluster pages, with the ~128 MiB staging rule
  from Microsoft's data as a starting point.

Caveats:

- NTC's SDK/tooling maturity and Vulkan story need a verification prototype;
  the public 0.9/0.10 updates are DirectX/LinAlg-centric. Do not make it the
  only texture representation.
- Neural decode trades Tensor Core ALU for memory bandwidth; on a heavily
  shaded 4K frame the extra shader work must be measured, not assumed free.
- DirectStorage is a DirectX API; only the GDeflate/decompression architecture
  and open-source codec transfer to Vulkan.

Validation: measure VRAM peak (budget UI / log) and 4K frame time with BC7
versus NTC on one hero texture set; capture a close-up at 4K; run the
streaming smoke and one-hour soak (P6-1) checking RSS/VRAM stability; keep
`VK_EXT_memory_budget` output under the 13 GB threshold in PERF-4K-Q/H.

### Track F - Volumetric fog quality per millisecond [P1]

What the evidence says:

- Bart Wronski's SIGGRAPH 2014 "Volumetric Fog" talk (Ubisoft Montreal,
  Assassin's Creed IV) introduces a frustum-aligned froxel volume and
  explicitly recommends temporal super-sampling: jitter the sample pattern
  every frame and combine with temporal smoothing and reprojection; the talk
  also notes the technique benefited from high wave occupancy and low VGPR
  counts and splitting passes. Source:
  https://advances.realtimerendering.com/s2014/wronski/bwronski_volumetric_fog_siggraph2014.pdf
- Naughty Dog's "Volumetric Effects of The Last of Us Part Two" (SIGGRAPH
  2020) uses a view-space frustum voxel (froxel) grid with temporal compositing
  of jittered samples and aggressive culling. Source:
  https://history.siggraph.org/wp-content/uploads/2022/08/2020-Talks-Kovalovs_Volumetric-Effects-of-The-Last-of-Us-Part-Two.pdf
- Epic's VSM documentation notes coarse pages exist for systems that sample
  shadows at arbitrary locations, specifically volumetric fog and forward
  translucency, and that coarse pages can be a performance issue for non-Nanite
  dynamic geometry. Source: Epic VSM docs, URL below.

Why this is a win-win here:

- The engine already runs half-res froxel fog with temporal reprojection and
  a bilateral upsample (`TODO.md` Step 3). The missing quality-per-cost lever
  is sample decorrelation: jittering the depth sample per frame and letting
  the temporal pass accumulate replaces many steps per frame with a few
  jittered ones, reducing banding and slice artifacts while lowering the step
  count.
- The 4K profile still shows 3.725 ms (sandbox) to 4.151 ms (Sponza) in
  volumetric; under DLSS Performance the internal froxel grid is 1080p-based
  again, but those milliseconds remain worth cutting at 4K.
- On the lighting side, froxel light lists/culling (only lights that touch a
  froxel) remove the per-froxel all-lights loop for the lantern/fire-heavy
  scenes described in the backlog (L3/L5).

Repo fit:

- `shaders/volumetric.comp.glsl`, `shaders/volumetric_temporal.comp.glsl`,
  `RenderSettings::volumetricSteps`, `volumetricTemporalBlend` in
  `src/meshlet.h` / `src/main.cpp`.
- Add a blue-noise/hash depth jitter seed per frame in the raymarch start
  offset; feed it to the existing temporal pass; reject history on
  disocclusion (camera delta + depth comparison already used for temporal
  blend) and on light history resets (`requestLightHistoryReset` exists for
  breaks).
- Add froxel light culling in the same compute pass that builds the scatter
  volume; expose a debug view that visualizes active froxels.

Caveats:

- Temporal accumulation of a few jittered samples shows ghosting during fast
  camera motion if history rejection is loose; use the existing reset hooks
  (breaks, weather flips, camera cuts) and test at sprint speed.
- The engine's sun visibility uses TLAS; froxel light culling budget must be
  measured against the current 40-step ultra setting.
- Keep the half-res + bilateral upsample; do not regress the established look.

Validation: A/B at 4K PERF-4K-H: steps 40 fixed versus 16 jittered with
temporal; log volumetric ms; capture a sunlit shaft scene (keep_courtyard or
cave) and a fast pan; check slice/banding and ghosting; run the Debug smoke.

### Track G - Shadows: full-detail ray tracing first, VSM/SMRT only as an experiment [P2]

What the evidence says:

- Epic's Virtual Shadow Maps use a virtual 16k x 16k shadow map split into
  128x128 pages; pages are allocated and rendered only as needed from depth
  buffer analysis and cached between frames unless invalidated by moving
  objects or light. Separate static/dynamic page caching avoids re-rendering
  static geometry when dynamics move. Shadow Map Ray Tracing (SMRT) samples
  the page along penumbra rays for soft, contact-hardening shadows. Source:
  https://dev.epicgames.com/documentation/en-us/unreal-engine/virtual-shadow-maps-in-unreal-engine
- Epic's own limits are equally important: geometry using skeletal animation
  or World Position Offset invalidates cached pages every frame; non-Nanite
  geometry is much more expensive to render into pages than Nanite; many
  shadowed local lights are still a performance work in progress; a page pool
  overflow or large invalidating bounds can clamp shadow resolution. Same
  source.
- The full-detail RT route is documented by NVIDIA for Gears of War: E-Day
  (RTX Mega Geometry into RT shadows/reflections) and by the DLSS 5 material
  (richer ray-traced source data yields dramatically more accurate neural
  results). Sources: Dec 15, 2026 and Sep 22, 2026 NVIDIA blogs, URLs above.

Why this matters here:

- The engine's shadow quality path is ray-traced (1-SPP sun + soft penumbra
  from the GI pass, plus per-pixel point-light shadow rays). RT with full-detail
  cluster geometry (Track D) is the most direct way to add crisp, accurate
  shadows for dense meshes, animated characters and thin props without the VSM
  cache-invalidation pitfalls Epic documents for skinned/WPO content.
- A VSM-style cached shadow atlas is still a credible fallback or supplement
  for sun shadows over very large outdoor terrain if RT shadow cost grows; the
  Epic page is the implementation reference for pages, clipmaps, SMRT and the
  static/dynamic cache split.

Repo fit and first action:

- Primary: Track D (cluster TLAS) plus a "shadow caster coverage" audit: make
  sure every visible right-hand tool, gear piece, mount and NPC is in the
  TLAS; `noTlas` runtime bodies are currently invisible to RT effects.
- Secondary experiment only after D: sun shadow clipmap pages cached across
  frames for static architecture + SMRT sampling for penumbra; keep RT
  shadows for characters and local lights. Use the existing `gi.comp.glsl`
  sun shadow and SIGMA penumbra as the quality reference.

Caveats: VSM is a large renderer feature (page table, marking, cache
invalidation, page pool, SMRT) and would replace RT shadows; do not start it
before Track D proves insufficient. Epic recommends VSM with Nanite-like
geometry and full mesh-LOD hierarchies for non-Nanite meshes.

Validation: a hero shot with a sword/hand and a small prop under a low sun;
RT shadow on versus off; check shadow match against raster silhouette; log
sun shadow ray cost in `gi.comp.glsl` timing; verify no VUID.

### Track H - Resolution-aware post-processing: bloom mip chain and half-res DoF [P1]

What the evidence says:

- Jorge Jimenez's "Next Generation Post Processing in Call of Duty: Advanced
  Warfare" (SIGGRAPH 2014 Advances in Real-Time Rendering) is the reference
  for the modern HDR post stack: physically based bloom built from a
  downsampled/upsampled mip chain (13-tap filters) instead of a single
  threshold-blur, plus resolution-aware depth of field (scatter-as-gather
  bokeh) and motion blur. Source:
  https://advances.realtimerendering.com/s2014/jimenez/s2014_jimenez__siggraph_next_generation_post_processing_in_cod_aw.pptx
- Wronski's fog talk makes the same point for volumetric effects: lower
  resolution + temporal reconstruction beats brute-force per-pixel sampling.

Why this is a win-win here:

- Bloom quality improves with a proper mip chain (smooth highlights, no
  firefly clipping, stable under sub-pixel motion) while every blur level
  works at 1/2, 1/4, 1/8... of the internal resolution.
- Gameplay depth of field can run at half resolution (or be disabled outside
  photo mode) and be upsampled with the color buffer; the current photo-mode
  DoF is a 28-tap golden-angle disc evaluated per output pixel in
  `tonemap.frag.glsl`, which is the most expensive post tap count in the
  pipeline. Photo mode can retain the high-quality path for stills.
- Motion blur / velocity reprojection benefits from the same half-res policy
  and from correct previous-frame world positions on skinned meshes (project
  rule on velocity).

Repo fit:

- `shaders/bloom.comp.glsl`, `shaders/tonemap.frag.glsl`,
  `shaders/composite.comp.glsl`, `src/meshlet.{h,cpp}` for pass dispatch at
  `renderSettings_.photoMode` / DoF flags.
- Measure bloom in isolation by toggling it in the graphics panel; the HDR
  path is already in place (post-particle HDR copy).

Caveats: keep the photo-mode look approved by the L17a evidence (the DoF-on
versus DoF-off energy test in `BACKLOG_STATUS.md`), and do not change the
final tone-map ordering relative to TAA/DLSS.

Validation: capture a bright-sky courtyard frame with specular highlights
before/after; measure halo smoothness and highlight clipping; log bloom and
tonemap ms; photo-mode DoF capture must keep the existing background
high-frequency-energy drop.

### Track I - Many lights at ultra: clustered light bins [P2]

What the evidence says:

- Clustered Shading (Olsson, Billeter, Assarsson, HPG 2012, "Clustered
  Deferred and Forward Shading") replaces per-object/per-pixel light loops with
  a view-space froxel grid that stores a small light list per cluster; this is
  the established algorithm for scenes with hundreds of local lights. Source:
  https://www.cse.chalmers.se/~uffe/clustered_shading_preprint.pdf
- Epic's VSM notes ("Multiple Lights Performance") confirm that many shadowed
  local lights remain hard; the guidance is one pass projection, careful
  invalidation, and aggressive culling/disable of distant shadow casters.
  Source: Epic VSM docs, URL above.
- NVIDIA RTX Dynamic Illumination's ReSTIR PT (RTX Kit 2026.2) is the
  path-traced alternative for glossy/mirror transport with complex reuse.
  Sources: NVIDIA GDC 2026 blog; RTX Kit 2026.3 notes.

Why this is a win-win here:

- `shaders/point_lights.glsl` currently loops over active lights per pixel and
  issues ray-query shadow rays for shadow-casting lights. At 4K that is
  O(pixels x lights x shadow rays); adding lanterns, fires and candles for a
  photoreal night scene scales badly.
- A clustered light list (16x16 screen tiles x depth slices in view space)
  bounds the per-pixel light count to the lights that actually affect the
  fragment; you can therefore light more of the world and still pay less per
  pixel in a dense scene.
- The same clusters feed the volumetric froxel pass (Track F) and future
  ReSTIR PT/RTXDI work (existing L3 licence question).

Repo fit:

- `shaders/point_lights.glsl`, `shaders/resolve.frag.glsl`, the point-light
  UBO builder in `src/meshlet.cpp` (GpuPointLight 64 B, up to 64 active).
- Add a compute pass that bins lights into clusters each frame, storage buffer
  of per-cluster light indices, and a debug view; cap shadow-casting lights per
  cluster with a distance/importance priority.
- Validation: a stress scene with 64+ lanterns/fires; capture night courtyard;
  log lights per pixel distribution and ms.

Caveats: RTXDI remains behind the Q1 licence question (L3); clustered culling
is a self-contained engine-side change that does not need the SDK.

### Track J - Neural characters, hair and materials (DLSS 5, LSS, RTX Skin, Neural Materials) [P2, conditional]

What the evidence says:

- DLSS 5 (Sep 22, 2026) adds a 3D-guided neural rendering stage to the end of
  the pipeline: the engine's rendered frame (geometry, textures, lighting
  buffers) is the foundation, and the model adds lifelike lighting and material
  detail while preserving structure and identity. It runs on a strict
  one-frame-in, one-frame-out model with game-engine motion vectors, locally on
  a single GeForce RTX 50 Series GPU at up to 4K. Developer controls include
  model selection, Structure Intensity, Tone Intensity, semantic AI masking
  and engine-level masks. NVIDIA states that richer source data, such as
  ray-traced or path-traced lighting, yields "dramatically more-accurate
  results". Source:
  https://developer.nvidia.com/blog/whats-new-for-game-developers-dlss-5-with-3d-guided-neural-rendering-nvidia-ace-updates-and-new-rtx-kit-capabilities/
- RTX Neural Rendering launch (Jan 2025): RTX Neural Faces, RTX Skin, and
  Linear-Swept Spheres (LSS) for strand hair on RTX 50: LSS "reduces the amount
  of geometry necessary to render strands of hair and uses spheres instead of
  triangles", giving better fit, better performance and a smaller memory
  footprint for ray-traced hair; film-style hair can otherwise need up to 30
  triangles per strand and 4 million triangles per groom. Neural Materials
  compresses complex shader code for film-quality layered materials and is up
  to 5x faster. Source: NVIDIA Jan 2025 blog, URL above.
- RTX Kit 2026.1 adds Vulkan support for RTX Hair (per the DLSS 4.5 dev blog
  roundup: "RTX Character Rendering SDK ... added Vulkan support for RTX
  Hair"); RTX Kit 2026.3 adds RTX Character Rendering 1.4 (far-field hair
  BCSDF sampling, energy conservation). Sources: DLSS 4.5 blog; Sep 22, 2026
  blog, URLs above.
- DLSS 5 requires a newer Streamline/NGX than the repo currently ships:
  `src/dlss_hook.cpp` probes `sl.dlss_nr.dll` and reports it absent in
  Streamline 2.14.16 (the repo's `DIAGNOSIS.md` section 2.3).

Why this is a win-win here (for the visual side of the goal):

- Hair and skin are the largest remaining photorealism gap for a first-person
  medieval game with NPCs/mounts: LSS reduces hair geometry while improving
  the fit, and neural materials cut layering cost by up to 5x while allowing
  film-quality surfaces.
- DLSS 5 adds lighting/material detail for free of authoring work when the SDK
  ships; its requirement for a clean RT/PT source means Track C/D work pays
  twice.
- This is not a frame-time win by itself (the neural pass costs GPU time); it
  is the photoreal uplift to pair with Track A's presented-rate headroom.

Caveats:

- RTX 50 Series only for DLSS 5 and LSS; the current 2.14.16 Streamline bundle
  does not include `sl.dlss_nr.dll`; do not ship inert UI toggles (the
  `dlss5Status` probe is already honest).
- Neural rendering must preserve artistic intent and temporal stability: use
  the model/mask/intensity controls, validate with stills and motion, and
  guard by capability + license.
- Watch VRAM: model weights and the extra guide/temporal textures must fit
  inside the 3 GB spare budget.

Validation: a face/hair/hand close-up capture at 4K with the existing twelve
cameras (E24); before/after with a DLSS 5-capable driver/SDK in a separate
build; frame-time and VRAM logs; fallback path smoke without the plugin.

### Track K - Vulkan memory, barriers and pipeline hygiene [P0, low risk]

What the evidence says (all from "Tips and Tricks: Vulkan Dos and Don'ts",
NVIDIA, updated Jan 14, 2025, https://developer.nvidia.com/blog/vulkan-dos-donts/):

- Use memory sub-allocation (the engine uses VMA) and `VK_EXT_memory_budget` to
  keep usage below the process budget; over-commit on Windows causes demotion
  to system memory, run-list suspension and stutter. `VK_EXT_pageable_device_local_memory`
  assigns priority and prevents unwanted promotion/demotion.
- Minimize barriers; prefer buffer/image barriers over global memory barriers;
  use `VK_KHR_synchronization2`, group barriers in one `vkCmdPipelineBarrier2`,
  use the tightest stage masks, and use `VK_IMAGE_LAYOUT_UNDEFINED` when
  contents are not needed.
- Create pipelines asynchronously, keep a pipeline cache, use specialization
  constants for quality-flag variants instead of offline permutations, and
  minimize `vkCmdBindPipeline` changes.
- Build command buffers in parallel, minimize queue submissions, do not submit
  tiny command buffers, and do not overlap compute on the graphics queue with
  a dedicated async compute queue on pre-Ampere GPUs.
- Validate with validation layers during development but never benchmark with
  them on; lock GPU clocks for stable measurements.

Why this is a win-win here: these are cost removals with no image change.
The engine already does many of them (VMA, bindless, indirect count, pipeline
warmup, one recorded frame); the audit is to check the remaining ones in the
render loop and in the new passes this research proposes (SHARC/volumetric/cluster
passes) against the guide. Concrete candidates: `VK_EXT_memory_budget` and
`VK_EXT_pageable_device_local_memory` already match the 16 GB target; group
barriers and sync2 in `recordFrame`; specialization constants for the
quality/feature flags packed into `RenderSettings` (fewer branches in
`resolve`/`gi`/`volumetric`).

Validation: Nsight Systems/Graphics capture before/after; check GPU gaps and
barrier counts; CPU `[perf] record` is currently ~0.19 ms, so the likely wins
are GPU pipeline bubbles and memory stutter, not CPU.

### Track L - Considered, not recommended (yet)

| Technique | Evidence | Why parked here |
| --- | --- | --- |
| Variable Rate Shading (VRS) | NVIDIA "Advanced API Performance: Variable Rate Shading" (May 2022), https://developer.nvidia.com/blog/advanced-api-performance-variable-rate-shading/ ; Khronos `VK_KHR_fragment_shading_rate` announcement, Oct 2020, https://www.khronos.org/blog/khronos-vulkan-working-group-releases-shading-rate-extension-to-increase-rendering-performance-and-quality | NVIDIA: limited utility in deferred renderers, cannot help compute passes, blending still runs at full sample rate, 4x4 halves warp occupancy, modifying depth disables VRS. In a visibility-buffer/deferred engine the big passes are compute (GI, fog, denoise) and the resolve writes shading; VRS is at best a small peripheral/post experiment after Tracks A-H. |
| Virtual Shadow Maps now | Epic VSM docs (URL above) | Strong fit with Nanite-like geometry, but it is a large new subsystem and Epic's own caveats (skinned/WPO invalidation every frame, non-Nanite draw-call bottleneck, many local lights hard, page-pool overflow) land directly on this engine's animated characters and per-pixel point lights. Keep RT shadows + Track D; revisit VSM only for outdoor sun shadows if RT cost becomes the limit. |
| Shader Execution Reordering (SER) | No primary source fetched in this pass; the Vulkan ray-query path in `gi.comp.glsl` / `hybrid_common.glsl` is GLSL ray query, not a ray-tracing pipeline | Cannot claim a win without a primary benchmark; park until RT is moved to compute/ray-tracing pipelines or the SDK path is tested. |
| Async compute overlap | Vulkan Do's and Don'ts (pre-Ampere warning; compute from one command buffer cannot overlap compute in the next without care) | Engine already has dedicated compute passes; only worth it after the pass list shrinks (Track C/F/H). Measure with GPU Trace first. |
| Native 4K DLSS-off as the ultra default | G2 profile (2026-12-24) | At 24.13 ms average / 29.38 ms max on the courtyard and 27.05 ms on Sponza, native 4K misses the 16.6 ms target and leaves no budget for more RT, fog or lights. Use DLSS 4.5 Quality/Performance + RR, keep DLAA for photo/reference. |

---

## 4. Prioritized sequence

Each step is one deliverable under the project rule (code, Release build, named
test or capture, Debug smoke where relevant, tracker evidence). Order is chosen
so each step makes the next one cheaper or more visible.

| Order | Track | Concrete change | Acceptance evidence |
| --- | --- | --- | --- |
| 1 | A (L17b) | DLSS-G frame generation + Reflex markers; Dynamic MFG/6x when the Streamline plugin exposes it; disable in menu/transitions/photo mode | PERF-4K-Q rendered ms unchanged; presented frames logged; Reflex marker log; 4K capture with HUD; Debug smoke 0 VUID |
| 2 | B | 4K preset matrix run (Quality / Balanced / Performance / Ultra Performance) with DLSS 4.5 K/M/L; choose gameplay default; keep DLAA reference | PERF-4K-Q/H rows; `[dlss]` extents + `[perf]` pass ms; 4K captures per preset; PSNR/SSIM vs DLAA |
| 3 | C | Make RR default when `sl.dlss_d.dll` is usable; keep NRD fallback; tune SHARC coverage/occupancy and test directional encoding | `phase4_rr.json` pass; RR vs NRD ms/noise; SHARC occupancy log; P4-2 quantitative reflection evidence |
| 4 | K | Add `VK_EXT_memory_budget` + pageable-memory priorities; barrier/submit audit with sync2 | GPU peak stays <= 13 GB across 4K rows; Nsight capture; no VUID |
| 5 | F | Fog depth jitter + temporal reconstruction; froxel light culling; lower step counts at equal or better quality | PERF-4K-H volumetric ms; shaft capture before/after; pan ghosting check |
| 6 | H | Half-res/quarter-res bloom mip chain and gameplay DoF path; keep photo DoF quality | bloom/tonemap ms; highlight capture; photo-mode DoF energy check unchanged |
| 7 | E (memory part) | NTC pilot on one hero texture set + streaming GDeflate decode prototype | VRAM peak/quality capture; streaming smoke; one-hour soak; Debug smoke |
| 8 | D | meshoptimizer 1.x clusterlod cook + GPU cluster LOD selection; Mega Geometry cluster BLAS + partitioned TLAS for dynamic chunks | Sponza + courtyard BVH/TLAS/query ms; VRAM; RT shadow/reflection captures with dense geometry; Debug smoke |
| 9 | I | Cluster light binning for point/spot/fire lights; shadow-caster budget | 64-light night scene ms + capture; lights-per-pixel debug |
| 10 | G (optional) | Shadow-caster TLAS audit; VSM/SMRT experiment only if RT shadows hit budget | Hero shadow capture; sun shadow ms |
| 11 | J (conditional) | Streamline/NGX upgrade for DLSS 5 `sl.dlss_nr.dll`; LSS hair + RTX Skin/Neural Materials pilot | Close-up face/hair/hand capture; VRAM and ms; fallback smoke |

If only one thing can land next, it is order 1 + 2: together they target the
remaining 4K gap without touching visual content, and they are the only
changes that directly satisfy "4K ultra photorealistic gameplay" on the
displayed-rate side.

---

## 5. Measurement and guardrails

Use the existing acceptance machinery; do not invent new thresholds:

- Rows: PERF-1080, PERF-4K-Q, PERF-4K-N, PERF-4K-H, PERF-BREAK, PERF-EDIT
  from `ACCEPTANCE_MATRIX.md` (idle GPU first; record GPU name; 180 frames).
- Metric output per change: rendered GPU ms avg / p95 / max from the existing
  `[perf]` pass line, presented frames per second for Track A, VRAM peak
  against the 13 GB cap, and the pass breakdown when the change touches a
  named pass.
- Validation: any claimed 0-validation run must use `VK_TRIANGLE_VALIDATION=1`
  and show `validation layers: ON`; every renderer item gets a Debug smoke
  with exit 0, no `VUID-`, no `Validation Error`; scripted tests run through
  `tools/run_scripted_test.py`.
- Visual evidence: captures at 1280x720 or larger, UI overlay off unless the
  test is about UI; each capture names the check (silhouette, material match,
  reflection readability, fog stability, texture detail, shadow contact).
- Image-quality metrics for upscaling/denoise changes: PSNR/SSIM of the DLSS
  frame against the DLAA frame at the same camera (existing E24 reference
  compare code already computes mean abs/max/PSNR/>8%), plus a static-camera
  temporal variance for noise.
- One-change rule: do not ship a new preset default or content change until
  the before/after pair is measured in the same session with the same scene,
  camera, resolution and texture cap.
- No regeneration of the 4K acceptance rows on a GPU that is busy; the
  project already has a known "idle GPU" requirement for G2.

On "ultra photoreal" definition for reviews: the picture should have geometric
detail in RT shadows/reflections (Track D), clean indirect light and reflections
(Track C), physically plausible atmosphere (Track F, existing physical sky and
exposure), high-fidelity textures and materials (Track E/J), stable temporal
image (DLSS 4.5 SR/RR, Track B/C), and believable characters/hair (Track J).
The win-win ordering above delivers those in the order that also buys frame
time and VRAM headroom instead of spending it.

---

## 6. Source register

Legend: "fetched" = the page or text was retrieved and read for this document;
"index only" = the source appeared in search results with quoted claims but the
page itself was not fetched (treated as secondary; not the sole basis for a
recommendation).

| # | Source | Checked | Facts used here |
| --- | --- | --- | --- |
| 1 | NVIDIA, "NVIDIA DLSS 4.5 Delivers Super Resolution Upgrades and New Dynamic Multi Frame Generation" (Jan 14, 2026), https://developer.nvidia.com/blog/nvidia-dlss-4-5-delivers-super-resolution-upgrades-and-new-dynamic-multi-frame-generation/ | fetched | 2nd-gen transformer SR (5x compute, expanded data, temporal stability; Performance comparable to/beating native; Ultra Performance viable at 4K); 6x MFG and Dynamic MFG via Streamline plugin in spring 2026; NTC 0.9 BC7 encode 6x faster, inference 20-40% faster, up to 7x memory saving, minimal FPS impact; RTX Hair Vulkan support |
| 2 | NVIDIA, "What's New for Game Developers: DLSS 5 with 3D-Guided Neural Rendering, NVIDIA ACE Updates, and New RTX Kit Capabilities" (Sep 22, 2026), https://developer.nvidia.com/blog/whats-new-for-game-developers-dlss-5-with-3d-guided-neural-rendering-nvidia-ace-updates-and-new-rtx-kit-capabilities/ | fetched | DLSS 5 one-frame-in/one-frame-out, motion vectors, RTX 50, up to 4K, model/Structure/Tone/semantic+engine masks, RT/PT input dramatically better; RTX Mega Geometry 2.0 streaming continuous LOD clusters; RTX Kit 2026.3: RTX Character Rendering 1.4, RTX Dynamic Illumination 3.1 (DLSS RR, ReSTIR PT), NTC 0.10 beta LinAlg, Neural Shading 1.4, Texture Filtering 1.3 |
| 3 | NVIDIA, "NVIDIA RTX Neural Rendering Introduces Next Era of AI-Powered Graphics Innovation" (Jan 2025), https://developer.nvidia.com/blog/nvidia-rtx-neural-rendering-introduces-next-era-of-ai-powered-graphics-innovation/ | fetched | Neural Shaders; NTC up to 7x VRAM; Neural Materials up to 5x faster; NRC; Mega Geometry up to 100x triangles; DLSS 4 MFG up to three extra frames + flip metering; Reflex 2 Frame Warp up to 75% latency reduction; LSS hair (30 tris/strand -> 4M triangle groom problem) |
| 4 | NVIDIA, "NVIDIA RTX Mega Geometry Now Available with New Vulkan Samples" (Feb 6, 2025), https://developer.nvidia.com/blog/nvidia-rtx-mega-geometry-now-available-with-new-vulkan-samples/ | fetched | Vulkan samples: VK_NV_cluster_acceleration_structure, VK_NV_partitioned_acceleration_structure, VK_NV_mesh_shader; nv_cluster_builder, nv_lod_cluster_builder; streaming LOD for clusters; 100k-object partitioned TLAS demo |
| 5 | NVIDIA, "NVIDIA RTX Innovations Are Powering the Next Era of Game Development" (Mar 10, 2026), https://developer.nvidia.com/blog/nvidia-rtx-innovations-are-powering-the-next-era-of-game-development/ | fetched | Mega Geometry builds RT structures 100x faster; Alan Wake 2 5-20% FPS boost and 300 MB VRAM reduction; partitioned-TLAS foliage system; RTX Kit 2026.2 ReSTIR PT; RTXGI SHaRC improvements + DLSS-RR; LSS beta |
| 6 | NVIDIA, "What's New for Game Developers: DirectX Shader Model 6.10 and RTX Mega Geometry" (Dec 15, 2026), https://developer.nvidia.com/blog/whats-new-for-game-developers-directx-shader-model-6-10-and-rtx-mega-geometry/ | fetched | DirectX LinAlg GA (Cooperative Vectors + WaveMMA, SM 6.10, Agility 1.621); NTC platform-independent LinAlg path; Gears of War: E-Day traces full-detail Nanite meshes in RT shadows/reflections with Mega Geometry |
| 7 | NVIDIA, "How to Successfully Integrate NVIDIA DLSS 3" (Jun 21, 2023), https://developer.nvidia.com/blog/how-to-successfully-integrate-dlss-3/ | fetched | Streamline 2.x custom-engine integration; SR before post; Reflex markers; FG inputs HUD-less + UI color; disable FG in menus/transitions; sl.imgui/ICAT/FrameView validation; production DLL swap |
| 8 | NVIDIA Reflex SDK page and developer blogs, https://developer.nvidia.com/performance-rendering-tools/reflex , https://developer.nvidia.com/blog/optimizing-system-latency-with-nvidia-reflex-sdk-available-now/ | index only | Reflex low-latency mode synchronizes CPU/GPU pipelines; Reflex 2 adds Frame Warp |
| 9 | NVIDIA GeForce news, "Reflex 2 in THE FINALS" (Dec 10, 2026), https://www.nvidia.com/en-us/geforce/news/reflex-2-the-finals-pc-latency-optimization-guide/ | index only | Reflex 2 Frame Warp debuts Dec 10, 2026; up to 74% PC latency reduction claim |
| 10 | NVIDIA, "Tips and Tricks: Vulkan Dos and Don'ts" (updated Jan 14, 2025), https://developer.nvidia.com/blog/vulkan-dos-donts/ | fetched | VK_EXT_memory_budget; VK_EXT_pageable_device_local_memory; sync2 and barrier grouping; pipeline cache; specialization constants; parallel recording; queue submit batching; validation/clock guidance |
| 11 | NVIDIA, "Advanced API Performance: Variable Rate Shading" (May 16, 2022), https://developer.nvidia.com/blog/advanced-api-performance-variable-rate-shading/ | fetched | VRS per-draw/per-primitive/screen-space; limited utility in deferred; no help to compute; blending full rate; 4x4 warp occupancy; don't modify depth |
| 12 | Khronos, "Khronos Vulkan Working Group Releases Shading Rate Extension..." (Oct 28, 2020), https://www.khronos.org/blog/khronos-vulkan-working-group-releases-shading-rate-extension-to-increase-rendering-performance-and-quality | fetched | VK_KHR_fragment_shading_rate; per-draw/per-primitive/region; 1x1 to 4x4 |
| 13 | NVIDIA RTXGI, SHaRC Integration Guide, https://raw.githubusercontent.com/NVIDIA-RTX/RTXGI/main/Docs/SharcGuide.md | fetched | ~4% update coverage (1 pixel per 5x5 block); 2^22 baseline; 160 MiB / 256 MiB (SH encoding); 10-20% occupancy; stale eviction; responsive lighting; directional encoding; debug heatmaps |
| 14 | NVIDIA RTXGI repository README, https://github.com/NVIDIA-RTX/RTXGI | index only | RTXGI 2.0 includes NRC and SHaRC; cache lookup replaces path trace at reduced cost with little/no signal compromise |
| 15 | "Real-time Neural Radiance Caching for Path Tracing", arXiv:2106.12372, https://arxiv.org/html/2106.12372v1 | index only | NRC trains online; training cheaper than DDGI volume training in their measurements |
| 16 | Epic Games, "Virtual Shadow Maps" (UE 5 documentation), https://dev.epicgames.com/documentation/en-us/unreal-engine/virtual-shadow-maps-in-unreal-engine | fetched | 16k x 16k virtual, 128x128 pages, on-demand pages, caching, static/dynamic cache split, SMRT soft shadows, skinned/WPO invalidation, non-Nanite cost, many-lights limits, coarse pages for volumetric fog/translucency |
| 17 | meshoptimizer v1.0 release notes, https://meshoptimizer.org/v1.html | fetched | clusterlod.h continuous LOD like Nanite; meshopt_buildMeshletsSpatial for RT clusters; partitionClusters; vertex codec v1; vk_lod_clusters uses clusterlod.h |
| 18 | Epic Games, "Nanite: A Deep Dive", SIGGRAPH 2021 Advances in Real-Time Rendering, https://advances.realtimerendering.com/s2021/Karis_Nanite_SIGGRAPH_Advances_2021_final.pdf | index only | Nanite cluster hierarchy, GPU-driven visibility, virtualized geometry reference architecture |
| 19 | Bart Wronski, "Volumetric Fog: Unified compute-based solution to atmospheric scattering", SIGGRAPH 2014, https://advances.realtimerendering.com/s2014/wronski/bwronski_volumetric_fog_siggraph2014.pdf | index only | Froxel fog; temporal super-sampling by jittering sample patterns and temporal smoothing/reprojection; high wave occupancy/low VGPR; split passes |
| 20 | Naughty Dog, "Volumetric Effects of The Last of Us Part Two", SIGGRAPH 2020 Talks, https://history.siggraph.org/wp-content/uploads/2022/08/2020-Talks-Kovalovs_Volumetric-Effects-of-The-Last-of-Us-Part-Two.pdf | index only | Frustum voxel (froxel) grid, temporal compositing with jittered sampling, aggressive culling |
| 21 | Jorge Jimenez, "Next Generation Post Processing in Call of Duty: Advanced Warfare", SIGGRAPH 2014 Advances in Real-Time Rendering, https://advances.realtimerendering.com/s2014/jimenez/s2014_jimenez__siggraph_next_generation_post_processing_in_cod_aw.pptx | canonical reference; not fetched in this pass (search engines were rate-limited at that point) | Physically based bloom mip chain, resolution-aware depth of field, modern HDR post pipeline. Verify the link and slide text before citing it in a backlog item. |
| 22 | Olsson, Billeter, Assarsson, "Clustered Deferred and Forward Shading", HPG 2012, https://www.cse.chalmers.se/~uffe/clustered_shading_preprint.pdf | fetched (binary; link verified, text not extracted) | Clustered light assignment via view-space froxel grid; per-cluster light lists |
| 23 | Microsoft DirectX Developer Blog, "DirectStorage 1.1 Now Available" (Nov 7, 2022), https://devblogs.microsoft.com/directx/directstorage-1-1-now-available/ | fetched | GDeflate 64 KiB tiles; compute-queue decompression; copy queues; ~128 MiB staging buffer; GPU decompression for D3D12 resources; Apache-2.0 GDeflate reference implementation for non-Windows/custom platforms |
| 24 | NVIDIA RTX Kit page, https://developer.nvidia.com/rtx-kit | index only | NTC up to 8x disk memory improvement at similar visual fidelity to block compression |
| 25 | Repository files cited in sections 1-3: `BACKLOG_STATUS.md`, `TODO.md`, `ACCEPTANCE_MATRIX.md`, `DIAGNOSIS.md`, `PROJECT_CONTEXT.md`, `src/dlss_runtime.{h,cpp}`, `src/dlss_hook.cpp`, `src/main.cpp`, `src/meshlet.{h,cpp}`, `src/accel_struct_manager.{h,cpp}`, `shaders/gi.comp.glsl`, `shaders/volumetric*.comp.glsl`, `shaders/point_lights.glsl`, `shaders/tonemap.frag.glsl`, `shaders/bloom.comp.glsl` | local | Baseline numbers, existing DLSS/RR/SHARC/fog/meshlet state, open items L17b/L3/P4-2, 4K rows and memory thresholds |

---

## 7. Open questions and external dependencies

1. GPU generation: Multi Frame Generation and DLSS 5 / LSS are RTX 50 Series
   features in NVIDIA's documentation; DLSS 4.5 transformer SR/RR upgrades
   apply to all RTX cards. Confirm the target card in each PERF log header and
   keep capability-gated defaults (the current hook already reports per-DLL
   status).
2. DLSS 5 SDK: the repo's Streamline 2.14.16 bundle has no `sl.dlss_nr.dll`.
   Track J starts only after a Streamline/NGX version that ships the neural
   rendering plugin is vendored and `sl.dlss_nr.dll` is detected.
3. NTC on Vulkan: NVIDIA documents the 0.9/0.10 SDK primarily via CUDA/
   DirectX LinAlg in the latest notes; verify whether the Vulkan/Cooperative
   Vector path is production-ready before changing the cook format. Keep BC7
   as the only required path.
4. RTXDI / ReSTIR PT licensing: the existing L3 row records a Q1 licence
   question for RTXDI. Cluster light culling (Track I) and SHARC/RR tuning
   (Track C) do not depend on it; ReSTIR PT adoption waits on that decision.
5. Vulkan extension availability on the target driver: `VK_NV_cluster_acceleration_structure`,
   `VK_NV_partitioned_acceleration_structure`, `VK_NV_cooperative_vector`
   (for neural decode) and `VK_NV_ray_tracing_invocation_reorder` (not used
   here) must be queried and logged at startup, with the current triangle-BLAS
   and BC7 paths kept intact.
6. 4K measurement hardware: the project's host display is 2560x1440; the 4K
   PERF rows must record the output extent they actually rendered (existing
   `--width/--height` and captures) and the GPU name, so "4K" claims are
   auditable.
7. "Validated" here means validated against external primary sources and
   mapped to this engine's code; it does not yet mean measured on this machine.
   Each track's validation cell in section 4 is the point where the claim
   becomes a local measurement.

---

## 8. Bottom line

The evidence converges on one strategy: keep ray-traced content and pixel
quality going up while moving the expensive work to neural/temporal/cluster
representations that scale better than brute force.

- Presentation rate: DLSS 4.5 MFG + Reflex (Track A) is the only lever that
  multiplies displayed frames at unchanged render quality; it is already
  half-scaffolded in this repo (L17b).
- Shading cost: render 4K output from a 1080p-1440p internal extent with the
  DLSS 4.5 transformer (Track B) and let Ray Reconstruction own denoising
  (Track C). The G2 profile says resolve + GI + NRD + fog are the cost, and all
  four scale with the internal extent.
- Geometry and memory: full-detail geometry in RT via Mega Geometry 2.0 and
  cluster LOD (Track D), NTC plus strict VRAM budgeting for textures (Track E).
- Atmosphere and post: jittered temporal froxel fog (Track F), mip-chain
  bloom and half-res gameplay DoF (Track H), clustered light bins (Track I).
- Photoreal character ceiling: DLSS 5 neural rendering and LSS hair/RTX Skin
  when the SDK and RTX 50 hardware permit (Track J).
- Skip for now: VRS, VSM, SER, async-compute overlap and native DLSS-off as
  the ultra default (Track L) until the measured base above is in place.
