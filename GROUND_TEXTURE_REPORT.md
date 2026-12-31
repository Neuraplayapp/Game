# Ground Texture Blur Diagnosis & Fix (Release, 1920x1080, 0 validation errors)

## Root causes found (all real, all fixed)

1. **Triplanar `textureGrad` gradients were not scaled by `triScale`** (`shaders/resolve.frag.glsl`).
   UVs are `worldPos.<plane> * triScale` but the shader passed raw world-space derivatives
   (`dFdx(worldPos.xz)` etc.). With `triplanarScale = 0.22` the GPU was told the texel
   footprint was `1/0.22 = 4.5x` larger than reality, selecting mip levels
   `log2(4.5) = ~2.2` levels too blurry before anisotropic filtering even mattered.
   Fix: every projection gradient (`wpDxY/wpDyY/wpDxX/wpDyX/wpDxZ/wpDyZ`) is now
   multiplied by `triScale` (declared once outside the branch).
2. **Anisotropic filtering was never enabled on the bindless default sampler**
   (`src/main.cpp createDefaultTextures`). The device feature `samplerAnisotropy` was
   enabled and `maxAnisotropy_ = min(16.0, limits.maxSamplerAnisotropy)` computed, but
   `VkSamplerCreateInfo` left `anisotropyEnable = VK_FALSE`.
   Fix: `anisotropyEnable = VK_TRUE`, `maxAnisotropy = 16.0` (device max = 16.0).
   Startup log now prints:
   `[vk_triangle] anisotropy: enabled, max 16.0 (device max 16.0)`
   `[tex] default sampler anisotropy: enable=1 maxAnisotropy=16.0`
3. **Texel density too coarse**: `triplanarScale 0.22` = 4.55 m per tile.
   New default `0.32` = 3.125 m per tile (in `RenderSettings`, `assets/optics.cfg`,
   `assets/lighting.cfg`).
4. **No macro variation**: added 3-octave world-space macro noise
   (`weatherValueNoise` at 0.035 / 0.11 / 0.31 m^-1) modulating triplanar albedo
   (tint 0.84..1.14) and roughness (0.86..1.14) so tighter tiling does not repeat
   visibly across the hills.
5. **Normal + roughness blending verified** in the triplanar branch for BOTH layers:
   - Top ground layer (Y projection): albedo, roughness, metallic, AO, emissive, normal.
   - Cliff layer (optional second set, full triplanar X/Y/Z): albedo, roughness, metallic,
     AO, normal re-oriented to world space (`nY=(x,z,y)`, `nX=(z,y,x)`, `nZ=(x,y,z)`),
     weighted by `triWN`, normalized, and blended with the top layer by slope (`triBlend`).
   Debug view 3 (`Normal + Roughness`) proves high-frequency normal detail reaches shading
   on both the grass/earth ground and the mossy cliff rock.
6. **POM enabled by default** (courtyard cobbles + kit masonry relief with zero CLI flags):
   `lighting.cfg` and `ParallaxSettings`: `pomEnabled=true`, `pomScale=0.06`,
   `pomMinLayers=12`, `pomMaxLayers=40`, `pomFadeStartDist=14`, `pomFadeEndDist=42`,
   `pomSelfShadow=true`, `pomShadowSteps=12`, `pomShadowStrength=0.80`.
   Triplanar terrain still auto-skips POM (`isTriplanar` -> `noPomMaterial`);
   `pad2 & 1` still skips `isFoliageOrFabric` materials.
7. **Parallel decode + batched GPU upload** (`Bindless::addTexturesBatch`, `decodeTextureFile`):
   28 maps decoded/downsampled on 8 worker threads (sRGB-aware box downsample for albedo,
   linear averaging for data maps, vector re-normalisation for normals, G-flip for
   OpenGL +Y sources), then all staging copies + GPU mip blits recorded into ONE command
   buffer with a single submit + queue wait.
8. **Sandbox near plane** reduced from `sceneRadius*0.05 = 3.6 m` to `0.08 m`
   (far 600 m) so close-up cameras no longer near-clip props; Sponza camera unchanged.

## Texture audit (terrain_ground / mossy_cliff)

Both layers are real **4K CC0 (Poly Haven)** sets loaded from `assets_src/textures/`:
`terrain_ground` = `brown_mud_leaves_01` (grass/mud/earth), `mossy_cliff` = `mossy_rock`.

| Map | Source | Disk | Upload @2048 | Upload @4096 | Vulkan format | Mips | Notes |
|---|---|---|---|---|---|---|---|
| terrain_ground/albedo | 4K CC0 | 4096x4096 | 2048x2048 | 4096x4096 | VK_FORMAT_R8G8B8A8_SRGB | 12 / 13 | sRGB-aware downsample |
| terrain_ground/normal | 4K CC0 | 4096x4096 | 2048x2048 | 4096x4096 | VK_FORMAT_R8G8B8A8_UNORM | 12 / 13 | OpenGL +Y, G flipped, re-normalized |
| terrain_ground/roughness | 4K CC0 | 4096x4096 | 2048x2048 | 4096x4096 | VK_FORMAT_R8G8B8A8_UNORM | 12 / 13 | linear |
| terrain_ground/ao | 4K CC0 | 4096x4096 | 2048x2048 | 4096x4096 | VK_FORMAT_R8G8B8A8_UNORM | 12 / 13 | linear |
| mossy_cliff/albedo | 4K CC0 | 4096x4096 | 2048x2048 | 4096x4096 | VK_FORMAT_R8G8B8A8_SRGB | 12 / 13 | sRGB-aware downsample |
| mossy_cliff/normal | 4K CC0 | 4096x4096 | 2048x2048 | 4096x4096 | VK_FORMAT_R8G8B8A8_UNORM | 12 / 13 | OpenGL +Y, G flipped, re-normalized |
| mossy_cliff/roughness | 4K CC0 | 4096x4096 | 2048x2048 | 4096x4096 | VK_FORMAT_R8G8B8A8_UNORM | 12 / 13 | linear |
| mossy_cliff/ao | 4K CC0 | 4096x4096 | 2048x2048 | 4096x4096 | VK_FORMAT_R8G8B8A8_UNORM | 12 / 13 | linear |

All 28 texture maps log one `[tex] audit <set>/<role>: source=4K CC0 path=... disk=4096x4096
upload=... format=... mips=... vram=... decode=... down=...` line at startup.
`terrain_ground` is bound to material 0 (`baseColorTexture`, `metallicRoughnessTexture`,
`normalTexture`, `occlusionTexture`) and `mossy_cliff` to `alt*` slots; the old procedural
generator was removed from `main.cpp` (no procedural fallback exists for these sets).

## Release load times & texture VRAM (28 maps)

| Mode | Before (single-thread, per-texture vkQueueWaitIdle) | After (parallel 8 threads + single batch) | VRAM |
|---|---|---|---|
| `--max-tex-size 2048` (default) | 9577.8 ms | **2186.3 ms** (parallel decode 2019.3 ms; sum decode 4239.8 ms, sum downsample 9005.5 ms; batch upload 155.8 ms) | 597.33 MiB |
| `--max-tex-size 4096` | not previously measured | **1979.9 ms** (parallel decode 708.9 ms; sum decode 4149.9 ms, sum downsample 759.9 ms; batch upload 1259.4 ms) | 2389.33 MiB |

No OOM, no stalls, 0 Vulkan validation errors on both runs.

## Captures (Release, 1920x1080, `--max-tex-size 4096`, POM default on)

- `build/slice4_ground_4k_closeup.png` - grazing view across ground + cobbles next to the
  2 m keep stone wall and hillside/overhang.
- `build/slice4_ground_normal_debug.png` - `--debug normal_rough` showing crisp terrain
  normal relief across grass/earth (bright green flat field) and cliff rock (teal), with
  the overhang underside in magenta.

## Validation

- `--scene sandbox` (2048 and 4096): 0 validation errors.
- `--scene sandbox` final captures: 0 validation errors.
- `--scene sponza` regression smoke (1280x720): 0 validation errors; GPU total 0.438 ms/frame,
  taa 0.041 ms.
