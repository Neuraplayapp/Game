#!/usr/bin/env python3
"""Imports Poly Haven .gltf.zip texture sets into assets_src/textures/<set>/.

Maps Poly Haven suffixes to the engine's canonical file names:
  *_diff_*  -> albedo.jpg (sRGB)
  *_nor_gl_* -> normal.jpg (OpenGL +Y)
  *_rough_* -> roughness.jpg
  *_arm_*   -> ao.jpg (R channel) + roughness.jpg (G channel)
  *_disp_* / *_height_* -> height.jpg
Missing roughness/AO maps get neutral fallbacks; 8K textures are downsampled
to 4096 so the on-disk copy matches the runtime cap.
"""
import io
import os
import sys
import zipfile

import numpy as np
from PIL import Image

Image.MAX_IMAGE_PIXELS = None

SETS = [
    "forrest_ground_01", "aerial_grass_rock", "brown_mud_03", "rock_wall_06",
    "cobblestone_floor_04", "stone_pathway", "mossy_cliff", "rock_wall_13",
]


def find_member(members, token):
    for n in members:
        low = n.lower()
        if token in low and low.endswith((".jpg", ".jpeg", ".png")):
            return n
    return None


def save_limited(im, path, max_size=4096):
    w, h = im.size
    if max(w, h) > max_size:
        s = max_size / float(max(w, h))
        im = im.resize((max(1, int(round(w * s))), max(1, int(round(h * s)))), Image.LANCZOS)
    im.save(path, quality=93)


def main():
    downloads = sys.argv[1] if len(sys.argv) > 1 else r"C:\Users\sammy\Downloads"
    out_root = sys.argv[2] if len(sys.argv) > 2 else "assets_src/textures"
    requested = sys.argv[3:] or SETS
    os.makedirs(out_root, exist_ok=True)
    for name in requested:
        zpath = None
        for cand in (name + "_4k.gltf.zip", name + "_8k.gltf.zip", name + "_2k.gltf.zip",
                     name + ".gltf.zip", name + "_4k.blend.zip"):
            p = os.path.join(downloads, cand)
            if os.path.exists(p):
                zpath = p
                break
        if zpath is None:
            print(f"[texset] {name}: archive missing, skipped")
            continue
        out_dir = os.path.join(out_root, name)
        os.makedirs(out_dir, exist_ok=True)
        with zipfile.ZipFile(zpath) as zf:
            members = [i.filename for i in zf.infolist() if not i.is_dir()]
            def load(member):
                if member is None:
                    return None
                with zf.open(member) as f:
                    return Image.open(io.BytesIO(f.read())).convert("RGB")
            diff = load(find_member(members, "_diff_") or find_member(members, "_diffuse_"))
            norm = load(find_member(members, "_nor_gl_"))
            rough = load(find_member(members, "_rough_"))
            arm = load(find_member(members, "_arm_"))
            disp = load(find_member(members, "_disp_") or find_member(members, "_height_"))
            spec = load(find_member(members, "_spec_"))
            if diff is not None:
                save_limited(diff, os.path.join(out_dir, "albedo.jpg"))
            if norm is not None:
                save_limited(norm, os.path.join(out_dir, "normal.jpg"))
            if arm is not None:
                arr = np.asarray(arm)
                ao = Image.fromarray(arr[:, :, 0], mode="L")
                rg = Image.fromarray(arr[:, :, 1], mode="L")
                save_limited(rg, os.path.join(out_dir, "roughness.jpg"))
                save_limited(ao, os.path.join(out_dir, "ao.jpg"))
            elif rough is not None:
                save_limited(rough.convert("L"), os.path.join(out_dir, "roughness.jpg"))
            elif spec is not None:
                # Roughness estimate from specular luminance (inverse-ish).
                arr = np.asarray(spec.convert("L"), dtype=np.float32) / 255.0
                rough_est = np.clip((1.0 - arr) * 0.55 + 0.35, 0.25, 0.95)
                rg = Image.fromarray((rough_est * 255.0).astype(np.uint8), mode="L")
                save_limited(rg, os.path.join(out_dir, "roughness.jpg"))
            else:
                Image.new("L", (512, 512), 180).save(os.path.join(out_dir, "roughness.jpg"))
            if disp is not None:
                save_limited(disp.convert("L"), os.path.join(out_dir, "height.jpg"))
            print(f"[texset] {name}: albedo={diff is not None} normal={norm is not None} "
                  f"rough={rough is not None or arm is not None} arm={arm is not None} "
                  f"height={disp is not None} <- {os.path.basename(zpath)}")


if __name__ == "__main__":
    main()
