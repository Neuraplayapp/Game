"""Build the 4K bare-arm skin texture for "The Medieval Experience".

Source: MakeHuman CC0 male skin atlas (skins02_cc0.zip, mindfront_aksel_skin)
clean torso patch (no features), mirror-tiled to a seamless 4096 map with low
frequency tone variation so the cylindrical arm UVs sample real pore detail.
"""
import io
import os
import zipfile

import numpy as np
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ZIP = "D:/assets/medieval/makehuman/asset_packs/skins02_cc0.zip"
MEMBER = "skins/mindfront_aksel_skin/Aksel_Skin_diffuse.png"
OUT_DIR = os.path.join(ROOT, "projects", "the_medieval_experience", "assets", "textures", "hands_skin")
os.makedirs(OUT_DIR, exist_ok=True)

z = zipfile.ZipFile(ZIP)
atlas = Image.open(io.BytesIO(z.read(MEMBER))).convert("RGB")
patch = atlas.crop((416, 346, 672, 602))  # 256x256 clean pore-detail skin

# Mirror tile 4x4 -> 1024 seamless tile.
tile = Image.new("RGB", (1024, 1024))
for ty in range(4):
    for tx in range(4):
        p = patch
        if tx % 2 == 1:
            p = p.transpose(Image.Transpose.FLIP_LEFT_RIGHT)
        if ty % 2 == 1:
            p = p.transpose(Image.Transpose.FLIP_TOP_BOTTOM)
        tile.paste(p, (tx * 256, ty * 256))
big = tile.resize((2048, 2048), Image.Resampling.BICUBIC).resize(
    (4096, 4096), Image.Resampling.BICUBIC)

# Low-frequency sun/tone variation to break repetition.
arr = np.asarray(big).astype(np.float32) / 255.0
rng = np.random.default_rng(7)
low = rng.standard_normal((24, 24, 3)).astype(np.float32)
low_img = np.asarray(Image.fromarray(((low * 0.5 + 0.5) * 255).clip(0, 255).astype(np.uint8)).resize(
    (4096, 4096), Image.Resampling.BICUBIC)).astype(np.float32) / 255.0
tone = 1.0 + (low_img - 0.5) * 0.10
arr = np.clip(arr * tone, 0.0, 1.0)
# Slightly warmer/richer outdoor tan.
arr[..., 0] *= 1.015
arr[..., 2] *= 0.985
out = Image.fromarray((arr.clip(0, 1) * 255).astype(np.uint8))
out.save(os.path.join(OUT_DIR, "albedo.png"), optimize=False)
print("wrote", os.path.join(OUT_DIR, "albedo.png"), out.size)

# Roughness map: skin sits around 0.58, with pore/scale variation from the
# albedo's local luminance detail (engine reads the G channel of the MR map).
lum = arr[..., 0] * 0.30 + arr[..., 1] * 0.59 + arr[..., 2] * 0.11
blur = np.asarray(Image.fromarray((lum * 255.0).clip(0, 255).astype(np.uint8)).resize(
    (256, 256), Image.Resampling.BILINEAR).resize((4096, 4096), Image.Resampling.BICUBIC)
).astype(np.float32) / 255.0
detail = lum - blur
rough = np.clip(0.58 - detail * 1.6, 0.42, 0.78)
rough_rgb = np.stack([rough, rough, rough], axis=-1)
Image.fromarray((rough_rgb * 255.0).clip(0, 255).astype(np.uint8)).save(
    os.path.join(OUT_DIR, "roughness.png"), optimize=False)

# Normal map from the same pore-scale height detail. Authored in DirectX
# green-down convention like the other game texture sets; the engine's
# flipNormalY import step converts it to its shading convention.
strength = 2.4
height = lum.astype(np.float32)
dx = np.roll(height, -1, axis=1) - np.roll(height, 1, axis=1)
dy = np.roll(height, -1, axis=0) - np.roll(height, 1, axis=0)
nx = -dx * strength
y_axis = dy * strength
nz = np.ones_like(nx)
inv = 1.0 / np.sqrt(nx * nx + y_axis * y_axis + nz * nz)
nrm = np.stack([nx * inv, y_axis * inv, nz * inv], axis=-1)
Image.fromarray(((nrm * 0.5 + 0.5) * 255.0).clip(0, 255).astype(np.uint8)).save(
    os.path.join(OUT_DIR, "normal.png"), optimize=False)
print("wrote roughness.png and normal.png", out.size)
