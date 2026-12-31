"""Blender 5.3 headless EXR -> Radiance HDR batch converter.

Usage:
  blender --background --python tools/exr_to_hdr_batch.py -- \
      C:/Users/sammy/Downloads assets_src/skies 4096 2048

All .exr files in the source folder are loaded through Blender's OpenEXR
reader, box-scaled to at most WIDTH x HEIGHT, and saved as linear .hdr files
with the same stem (e.g. epping_forest_02_8k.exr -> epping_forest_02_8k.hdr).
The resulting .hdr files are then loaded by the existing stb_image HDR sky
path with automatic sun-direction extraction.
"""
import os
import sys

import bpy  # pyright: ignore[reportMissingImports]

argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
src_dir = argv[0] if len(argv) > 0 else r"C:\Users\sammy\Downloads"
out_dir = argv[1] if len(argv) > 1 else "assets_src/skies"
max_w = int(argv[2]) if len(argv) > 2 else 4096
max_h = int(argv[3]) if len(argv) > 3 else 2048

out_dir = os.path.abspath(out_dir)
os.makedirs(out_dir, exist_ok=True)
scene = bpy.context.scene
try:
    scene.render.image_settings.file_format = "HDR"
    scene.render.image_settings.color_mode = "RGB"
    scene.view_settings.view_transform = "Standard"
    scene.view_settings.look = "None"
    scene.view_settings.exposure = 0.0
    scene.view_settings.gamma = 1.0
except Exception as exc:
    print("[exr] settings warn:", exc)

converted = 0
failed = 0
for fn in sorted(os.listdir(src_dir)):
    if not fn.lower().endswith(".exr") or "(1)" in fn:
        continue
    stem = os.path.splitext(fn)[0]
    # Normalise 8k/4k suffix to a clean _4k output stem.
    base = stem
    for suffix in ("_8k", "_4k", "_2k", "_1k"):
        if base.lower().endswith(suffix):
            base = base[: -len(suffix)]
            break
    out_path = os.path.join(out_dir, base + "_4k.hdr")
    if os.path.exists(out_path):
        print(f"[exr] skip existing {out_path}")
        converted += 1
        continue
    src_path = os.path.join(src_dir, fn)
    try:
        img = bpy.data.images.load(src_path, check_existing=False)
        w, h = int(img.size[0]), int(img.size[1])
        if w <= 0 or h <= 0:
            raise RuntimeError("empty image")
        # Preserve 2:1 equirect aspect while capping width/height.
        scale = min(max_w / float(w), max_h / float(h), 1.0)
        nw, nh = max(1, int(round(w * scale))), max(1, int(round(h * scale)))
        if nw != w or nh != h:
            img.scale(nw, nh)
        img.filepath_raw = out_path
        try:
            img.file_format = "HDR"
            img.save()
        except Exception:
            img.save_render(out_path, scene=scene)
        bpy.data.images.remove(img)
        if not os.path.exists(out_path):
            raise RuntimeError("output missing after save")
        converted += 1
        print(f"[exr] {fn} ({w}x{h}) -> {out_path} ({nw}x{nh})")
    except Exception as exc:
        failed += 1
        print(f"[exr] FAILED {fn}: {exc}")

print(f"[exr] done converted={converted} failed={failed} out={out_dir}")
