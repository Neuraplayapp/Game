# FPS and fidelity audit (2026-12-25)

Scope: renderer hot path (C++ frame record + GLSL resolve/GI/composite/volumetric helpers),
searched for correctness bugs, internal inconsistencies and wasted GPU/CPU work that hurt
FPS or image quality. A second agent was editing the same tree during this pass (new spline,
IES, crack-aware shadow work), so changes below are kept local and shader edits were
validated both with `glslc` and through the engine.

## Fixed in the first pass

### 1. GI secondary hits ignored the instance transform (fidelity bug)
`shaders/hybrid_common.glsl` `traceHybridHit` returned `h.pos` in world space
(`rayO + rayD * t`) but computed `h.geoNormal` and `h.normal` from local-space vertex data
without the instance model matrix. Every placed body has a non-identity `GpuInstance.model`
(translation + yaw + scale; `meshlet.cpp` `body.current`), so for rotated walls, roofs,
doors and fracture chunks:
- `evalDirectSun` did `dot(localNormal, worldSunDir)` (wrong N.L, wrong hemisphere),
- cosine-hemisphere bounce rays in `gi.comp.glsl` were generated around the local normal axis,
- SHaRC cache writes in `sharc_update.comp.glsl` stored radiance under the wrong world normal,
  poisoning bounce light for neighbouring pixels,
- shadow-ray origins were offset along the wrong normal.

Fix: transform `geoN` and `vN` by `mat3(instances[instanceIndex].model)` and normalize before
the facing flip (matches the primary visibility path in `resolve.frag.glsl`). Lines
`shaders/hybrid_common.glsl:191,208,220`.

### 2. DLSS SR / Ray Reconstruction history was not reset on a fresh break (ghosting bug)
`resetLightHistory` is wired to NRD (`nrd_.requestReset()`), volumetrics and TAA
(`push.reset`), but the DLSS evaluate path only reset on `frameCounter_ == 0`. With DLSS or
RR active (the default at 1080p+), a fresh break left the old wall/denoised GI in the
history, contradicting G6 ("no ghost of the old wall after half a second") on the path that
is actually used when DLSS is on.
Fix: `fr.camera.reset = (frameCounter_ == 0 || resetLightHistory);` in
`src/meshlet.cpp:10170`.

### 3. NRD temporal step was hard-coded to 1/60 s (inconsistency / temporal quality)
`fp.timeDeltaSeconds = 1.0f / 60.0f` ignored the real frame time, so NRD over-blended at
high frame rates and ghosted at low ones (and in slow-motion / photo mode). The init log
also advertised `deterministic dt=1/60`.
Fix: pass `std::clamp(deltaTime_, 0.0001f, 0.1f)` (`src/meshlet.cpp:9972`, same clamp as
auto exposure) and update the log text (`src/nrd_vk.cpp:461`).

### 4. Wasted texture taps in the main resolve shader (FPS)
`shaders/resolve.frag.glsl`:
- `triYStochastic` always sampled both the primary and the rotated second octave even when
  `mixB == 0`. On terrain beyond 100 m the code sets `stochMix = 0` explicitly ("no
  stochastic second-octave texture taps" comment) but still paid the tap for base, MR,
  normal, AO and height on every far pixel. It now returns after the first sample when
  `mixB <= 0.001` (`:315`).
- Cliff/biome layer fetched `l1Mr` twice per axis (once for `.r` roughness, once for `.b`
  metallic): 6 taps reduced to 3 shared fetches (`:779`).
- Stonework second octave fetched 4 textures unconditionally; now guarded by
  `octMix > 0.001` (same branch the mix already applied, zero visual change).
All three produce bit-identical output to before (`mix(a, b, 0) == a`).

## Fixed in the second pass

### 5. Point-light RT shadow rays skipped on GI/SHaRC bounce hits (FPS)
`hybrid_common.glsl` `evalDirectSun` called `evalLocalLights`, which issued one ray-query
shadow ray per shadow-casting light inside range (`point_lights.glsl`) for every bounce hit
in `gi.comp.glsl` (two per pixel: diffuse + sharp specular) and for every hit in
`sharc_update.comp.glsl` (4 bounces per cache fill). With 5+ shadowed lights that is a
large, hidden multiplier on `gi_query` time (2.6-2.9 ms at 4K in the old profiles).
Fix: `evalLocalLights` gained a `bool traceShadowRays` parameter. The primary resolve pass
passes `true` (unchanged, full shadows), the bounce path passes `false`; bounce hits keep
the full GGX response, cone/IES masking, radius falloff and intensity, only the per-light
occlusion ray is dropped. `shaders/point_lights.glsl:41,46`, `shaders/hybrid_common.glsl:290`,
`shaders/resolve.frag.glsl:1242`.

### 6. Sun penumbra rays now rotate per frame (fidelity, TAA convergence)
The 4-ray angular-disc sun shadow in `resolve.frag.glsl` seeded its sample directions from
`gl_FragCoord` only, so the penumbra noise was fixed in screen space and TAA treated it as
signal (never converged; visible as static grain on shadow edges).
Fix: the seed now includes `uint(frame.weatherTime.x * 100.0) * 104729u`, so the 4 disc
directions change every frame and the TAA history (up to 0.90 weight) averages ~10 frames
into a smooth penumbra at the same ray count. `shaders/resolve.frag.glsl:1151-1153`.

### 7. `iesLookup` no longer copies the 528-byte profile struct (FPS)
`shaders/ies_lookup.glsl:38` did `const GpuIesProfile p = iesProfiles.profiles[profileIndex - 1];`
(132 floats) on every call, inside `evalLocalLights` per light per pixel and inside the
`volumetric.comp.glsl` per-step, per-light loop (28-40 steps at high/ultra).
Fix: index `iesProfiles.profiles[pi].meta` / `.table[...]` directly; same values, no struct
copy. `shaders/ies_lookup.glsl:38-72`.

### 8. Scalar 3x4 CPU skinning (FPS, CPU: measured 1.51x faster)
`src/rigged_model.cpp` `rigSkinVertices` copied the whole 32-byte `Vertex` per vertex, then
did `glm::mat4 * vec4` and `glm::mat3(M) * bn` per influence. Rewritten as direct scalar
accumulation from the column-major matrix with the same weight/facing/fallback rules and
no full-vertex copy. New standalone target `rig_skin_test` (`tests/rig_skin_test.cpp`,
`CMakeLists.txt`) compares it against the original glm formula and measures throughput:
```
[skin-test] verts=37837 joints=454 maxPosErr=4.77e-07 maxNrmErr=5.96e-08 maxUvErr=0.00e+00
[skin-test] fast 1.593 ms / 3-instance frame-cost 4.780 ms, reference 2.409 ms, speedup 1.51x
[skin-test] equivalent=1 speedup=1 -> PASS
```
(The machine was heavily loaded by the parallel agent's builds during the measurement; both loops were measured under the same conditions.) In-app animation and deformation checks: `fps_fidelity_audit_l8_iso`
PASS (`hands=1 doors=1 ladders=1 horse=1 anim=1 skeleton=1 mask=1`),
`fps_fidelity_audit_horse_iso` PASS (`[horse] verify joints=454 maxInfluenceJoint=449
motion=0.0042 tracked=1 -> PASS`).

## Open findings (not changed; ranked by expected gain)

1. **Dead shadow denoise chain: ~1 ms GPU + 1 RT shadow ray per pixel.**
   `gi.comp.glsl:97-141` traces a jittered angular-disc sun shadow ray per render pixel,
   packs `nrdPenumbraOut` (SIGMA input) and writes `sunShadowOut` (image never sampled).
   `meshlet.cpp:9982` dispatches `SIGMA_SHADOW`; its output `nrdShadowOutView_`
   (`meshlet.cpp:9950`) is written by NRD and never bound as a sampled texture anywhere.
   The visible sun shadow is a separate 4-ray trace in `resolve.frag.glsl`, so the whole
   SIGMA path currently costs GPU time with no on-screen effect. The obvious win is to
   display the denoised penumbra instead of resolve's 4 rays, or delete the pass.
   NOTE: the parallel agent extends this block with crack-aware shadow tracing
   (`lighting.flags & 512`); confirm its intent before removing.

2. **Volumetric marches one sun visibility ray per step.** `volumetric.comp.glsl:156-164`
   traces a TLAS ray for every step (28 high, 40 ultra, 128 max) at half resolution.
   Standard win: trace every other step and blend, or reuse the previous step's visibility
   when density is low.

3. **Profile bucket names misattribute cost.** Timestamps 15->16 cover viewmodel + 3 bloom
   dispatches + tonemap and are printed as `tonemap` (`meshlet.cpp:10647`); 14->15 (copy of
   the HDR frame + rain/dust) is printed as `rain_render`. Add timestamps around bloom and
   viewmodel so the budget bars and spike cause name the right pass.

4. **ReBLUR is the single biggest GPU pass (5.2-5.5 ms at 4K).** Default ReBLUR settings
   with `enableAntiFirefly = true`. Worth an NRD performance/quality knob per quality mode
   (medium/low could use lower accumulation or half-res specular) before adding new passes.

5. **Detail:** the GPU profile line lists `sigma` (which produces nothing visible today) but
   not `bloom` or `viewmodel` (see finding 3).

## Minor inconsistencies

- Roughness channel contract: `resolve.frag.glsl` reads biome layers with `.r` and
  `roughFromMR` prefers `.g` elsewhere (`:316`); GI hit shading uses `roughFromMR` with no
  stonework clamp, so bounced specular on old stone differs slightly from the primary.
  Single-source the MR packing per material in the importer/meta.

## Verification

First pass:
- Shader compile check (`glslc --target-env=vulkan1.3`): `gi.comp.glsl`,
  `resolve.frag.glsl`, `sharc_update.comp.glsl`, `composite.comp.glsl`,
  `tonemap.frag.glsl`, `volumetric.comp.glsl` all exit 0.
- Release compile of the current tree: MSBuild `vk_triangle.vcxproj -t:ClCompile`
  exit 0 (`build/tests/fps_audit_compile.log`).
- Release scripted runs (audit copy of the Release exe, built with these changes):
  - `tools/tests/fps_fidelity_audit.json` PASS (48 frames, high quality, wet courtyard, NRD
    path; 640x360 GPU 1.062 ms/frame), capture `build/tests/fps_fidelity_audit.png`,
    log `build/tests/fps_fidelity_audit.log`.
  - `tools/tests/fps_fidelity_audit_rr.json` PASS (36 frames, RR active
    `427x240 -> 640x360`, `reblur 0.000, sigma 0.000`), capture
    `build/tests/fps_fidelity_audit_rr.png`, log `build/tests/fps_fidelity_audit_rr.log`.
- Debug build (`windows-x64-debug` preset) linked clean (`build/tests/fps_audit_build_dbg.log`);
  Debug validation smoke `tools/tests/fps_fidelity_audit_debug.json` PASS, validation
  layers ON, 0 VUID / 0 Validation Error, log `build/tests/fps_fidelity_audit_debug.log`.

Second pass:
- Shader compile check with the batch-2 edits: `gi.comp.glsl`, `resolve.frag.glsl`,
  `sharc_update.comp.glsl`, `composite.comp.glsl`, `volumetric.comp.glsl` exit 0.
- Release `rigged_model.cpp` compiled clean (`build/tests/fps_audit2_compile.log`).
- Isolated Release build tree (`build/fps_audit_release`, FetchContent pointed at the
  existing `_deps/*-src` sources; configure `build/tests/fps_audit2_configure.log`,
  build `build/tests/fps_audit2_build_iso.log` exit 0) used to verify the current tree
  without competing for the locked shared exe:
  - `tools/tests/fps_fidelity_audit_iso.json` PASS 70.0 s, capture
    `build/tests/fps_fidelity_audit_iso.png`, log `build/tests/fps_fidelity_audit_iso.log`.
  - `tools/tests/fps_fidelity_audit_l8_iso.json` PASS 46.7 s (hands/doors/ladders/horse/
    anim/skeleton/mask), log `build/tests/fps_fidelity_audit_l8_iso.log`.
  - `tools/tests/fps_fidelity_audit_horse_iso.json` PASS 71.3 s (horse skin joints/motion/
    tracked), log `build/tests/fps_fidelity_audit_horse_iso.log`.
  - `rig_skin_test` build `build/tests/fps_audit2_skin_build.log` exit 0; run
    `build/tests/fps_audit2_skin_run.log` -> PASS (numbers above).
- Shared Release exe rebuilt 09:43 and verified to contain the batch-1 edits
  (`[nrd] initialised ... dt=per-frame`): audit-copy runs `fps_fidelity_audit.json` PASS
  73.5 s / 77.7 s and `fps_fidelity_audit_rr.json` PASS 53.2 s (logs refreshed).
- Debug exe rebuilt from the current tree (`build/tests/fps_audit2_build_dbg.log` exit 0)
  and `tools/tests/fps_fidelity_audit_debug.json` PASS 121.4 s, validation layers ON,
  0 VUID / 0 Validation Error (`build/tests/fps_fidelity_audit_debug.log`).
