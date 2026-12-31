"""Blender helper: read EXR texture maps and dump raw 8-bit RGB arrays.

Run with:
  blender --background --python tools/ph_exr_dump.py -- <out_dir> <a.exr> [b.exr ...]

Writes <out_dir>/<stem>.npy containing top-down HxWx3 uint8 data. Normal and
roughness EXRs from Poly Haven store linear 0..1 values with 0.5 = flat normal,
so a direct scale to bytes is the correct glTF encoding.
"""
import os
import sys

import bpy  # pyright: ignore[reportMissingImports]
import numpy as np

args = sys.argv[sys.argv.index("--") + 1:]
out_dir = args[0]
os.makedirs(out_dir, exist_ok=True)

for path in args[1:]:
    img = bpy.data.images.load(path)
    w, h = img.size
    px = np.empty(w * h * 4, dtype=np.float32)
    img.pixels.foreach_get(px)
    px = px.reshape(h, w, 4)[::-1]  # Blender is bottom-up; flip to top-down.
    rgb = np.clip(px[:, :, :3] * 255.0 + 0.5, 0.0, 255.0).astype(np.uint8)
    stem = os.path.splitext(os.path.basename(path))[0]
    np.save(os.path.join(out_dir, stem + ".npy"), rgb)
    print("[exrdump] %s %dx%d" % (stem, w, h))
    bpy.data.images.remove(img)
