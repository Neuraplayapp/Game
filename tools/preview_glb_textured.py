"""Render albedo-textured 4-view turnarounds of GLB assets (Blender Workbench).

Usage:
  blender --background --factory-startup --python tools/preview_glb_textured.py -- <out_dir> <a.glb> [b.glb ...]

Writes <out_dir>/<stem>_front.png, _quarter.png, _side.png, _back.png (512x512)
with the exported GLB base-color texture applied (Workbench TEXTURE colour,
Standard view transform so albedo reads untonemapped).
"""
import os
import sys

import bpy  # pyright: ignore[reportMissingImports]
from mathutils import Vector  # pyright: ignore[reportMissingImports]

argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
if len(argv) < 2:
    print("usage: ... -- <out_dir> <a.glb> [b.glb ...]")
    sys.exit(1)
out_dir, sources = os.path.abspath(argv[0]), argv[1:]
os.makedirs(out_dir, exist_ok=True)

VIEWS = {
    "front": Vector((0.0, -1.0, 0.12)),
    "quarter": Vector((0.75, -0.75, 0.3)),
    "side": Vector((1.0, -0.18, 0.15)),
    "back": Vector((-0.3, 1.0, 0.22)),
}

for src in sources:
    stem = os.path.splitext(os.path.basename(src))[0]
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=os.path.abspath(src))
    objs = [o for o in bpy.data.objects if o.type == "MESH"]
    if not objs:
        print("SKIP no meshes:", src)
        continue
    mn = Vector((1e9, 1e9, 1e9))
    mx = Vector((-1e9, -1e9, -1e9))
    for o in objs:
        for c in o.bound_box:
            w = o.matrix_world @ Vector(c)
            for i in range(3):
                mn[i] = min(mn[i], w[i])
                mx[i] = max(mx[i], w[i])
    ctr = (mn + mx) * 0.5
    size = max((mx - mn).x, (mx - mn).y, (mx - mn).z)

    sc = bpy.context.scene
    sc.render.engine = "BLENDER_WORKBENCH"
    sc.display.shading.light = "STUDIO"
    sc.display.shading.color_type = "TEXTURE"
    sc.display.shading.show_cavity = True
    sc.display.shading.cavity_type = "BOTH"
    sc.render.resolution_x = 512
    sc.render.resolution_y = 512
    sc.view_settings.view_transform = "Standard"
    sc.render.image_settings.file_format = "PNG"

    cam_data = bpy.data.cameras.new("cam")
    cam_data.lens = 60.0
    cam = bpy.data.objects.new("cam", cam_data)
    sc.collection.objects.link(cam)
    sc.camera = cam
    for name, d in VIEWS.items():
        loc = ctr + d.normalized() * size * 2.35
        cam.location = loc
        cam.rotation_euler = (ctr - loc).to_track_quat("-Z", "Y").to_euler()
        sc.render.filepath = os.path.join(out_dir, f"{stem}_{name}.png")
        bpy.ops.render.render(write_still=True)
    tris = sum(len(o.data.polygons) for o in objs)
    print(f"RENDERED {stem}: objects={len(objs)} polys={tris} size={size:.3f}")
print("DONE")
