"""Blender helper: make 96x96 tone-mapped sky previews from HDR/EXR equirects.

Run with:
  blender --background --python tools/hdr_swatch_dump.py -- <out_dir> <sky.hdr> ...

Writes <out_dir>/<stem>.npy (top-down 96x96x3 uint8). The outer driver
converts each npy to a JPG next to the source sky file.
"""
import os
import sys

import bpy  # pyright: ignore[reportMissingImports]
import numpy as np

SIZE = 96

args = sys.argv[sys.argv.index("--") + 1:]
out_dir = args[0]
os.makedirs(out_dir, exist_ok=True)
paths = []
for a in args[1:]:
    if os.path.isdir(a):
        for fn in sorted(os.listdir(a)):
            if fn.lower().endswith((".hdr", ".exr")):
                paths.append(os.path.join(a, fn))
    else:
        paths.append(a)

for path in paths:
    img = bpy.data.images.load(path)
    w, h = img.size
    px = np.empty(w * h * 4, dtype=np.float32)
    img.pixels.foreach_get(px)
    px = px.reshape(h, w, 4)[::-1, :, :3]
    rgb = np.clip(px, 0.0, None)
    # Auto exposure from log-average luminance, then Reinhard + gamma.
    lum = 0.2126 * rgb[:, :, 0] + 0.7152 * rgb[:, :, 1] + 0.0722 * rgb[:, :, 2]
    log_avg = float(np.exp(np.mean(np.log(np.clip(lum, 1e-4, None)))))
    key = 0.18 / max(log_avg, 1e-4)
    # Limit the sun-disc blowout so the preview reads as a sky gradient.
    c = np.clip(rgb * key, 0.0, 8.0)
    tone = c / (1.0 + c)
    tone = np.power(tone, 1.0 / 2.2)
    # Bilinear resample to SIZE x SIZE.
    ys = (np.arange(SIZE) + 0.5) * (h / SIZE) - 0.5
    xs = (np.arange(SIZE) + 0.5) * (w / SIZE) - 0.5
    y0 = np.clip(np.floor(ys).astype(np.int32), 0, h - 1)
    x0 = np.clip(np.floor(xs).astype(np.int32), 0, w - 1)
    y1 = np.clip(y0 + 1, 0, h - 1)
    x1 = np.clip(x0 + 1, 0, w - 1)
    fy = np.clip(ys - np.floor(ys), 0.0, 1.0)[:, None, None]
    fx = np.clip(xs - np.floor(xs), 0.0, 1.0)[None, :, None]
    top = tone[y0][:, x0] * (1.0 - fx) + tone[y0][:, x1] * fx
    bot = tone[y1][:, x0] * (1.0 - fx) + tone[y1][:, x1] * fx
    small = top * (1.0 - fy) + bot * fy
    out = np.clip(small * 255.0 + 0.5, 0.0, 255.0).astype(np.uint8)
    stem = os.path.splitext(os.path.basename(path))[0]
    np.save(os.path.join(out_dir, stem + ".npy"), out)
    print("[skyswatch] %s %dx%d key=%.3f" % (stem, w, h, key))
    bpy.data.images.remove(img)
