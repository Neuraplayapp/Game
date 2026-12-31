"""4-view clay renders of the downloaded mountain / terrain meshes (OBJ, FBX, GLB).

Usage:
  blender --background --factory-startup --python tools/preview_terrain_models.py -- <out_dir> <mesh> [<mesh> ...]

Writes <out_dir>/<stem>_{front,quarter,side,back}.png (640 px, workbench clay
shading with shadows and cavity) plus <out_dir>/<stem>.txt with the source
file name, triangle count and bounding box size.
"""
import math
import os
import sys

import bpy  # pyright: ignore[reportMissingImports]
from mathutils import Vector  # pyright: ignore[reportMissingImports]

argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
OUT_DIR, SOURCES = os.path.abspath(argv[0]), argv[1:]
RES = int(os.environ.get("PREVIEW_RES", "640"))
VIEWS = {
    "front": Vector((0.0, -1.0, 0.45)),
    "quarter": Vector((0.72, -0.78, 0.5)),
    "side": Vector((1.0, -0.2, 0.4)),
    "back": Vector((-0.3, 1.0, 0.5)),
}


def import_mesh(path: str) -> None:
    ext = os.path.splitext(path)[1].lower()
    if ext == ".obj":
        bpy.ops.wm.obj_import(filepath=path)
    elif ext == ".fbx":
        bpy.ops.import_scene.fbx(filepath=path)
    elif ext in (".glb", ".gltf"):
        bpy.ops.import_scene.gltf(filepath=path)
    elif ext == ".stl":
        bpy.ops.wm.stl_import(filepath=path)
    elif ext == ".ply":
        bpy.ops.wm.ply_import(filepath=path)
    else:
        raise SystemExit("unsupported mesh format: " + ext)


def setup_workbench(sc) -> None:
    sc.render.engine = "BLENDER_WORKBENCH"
    sc.render.resolution_x = RES
    sc.render.resolution_y = RES
    sc.render.resolution_percentage = 100
    sc.render.image_settings.file_format = "PNG"
    sh = sc.display.shading
    sh.light = "STUDIO"
    sh.color_type = "SINGLE"
    sh.single_color = (0.72, 0.72, 0.75)
    sh.show_shadows = True
    sh.shadow_intensity = 0.45
    sh.show_cavity = True
    sh.cavity_type = "BOTH"
    sh.show_object_outline = False
    sh.background_type = "VIEWPORT"
    sh.background_color = (0.07, 0.075, 0.09)
    sc.display.render_aa = "8"


def render_one(src: str) -> None:
    abs_src = os.path.abspath(src)
    pack = os.path.basename(os.path.dirname(abs_src))
    base = os.path.splitext(os.path.basename(src))[0]
    norm = lambda s: "".join(ch for ch in s.lower() if ch.isalnum())
    stem = pack if norm(pack) in norm(base) else f"{pack}_{base}"
    if len(stem) > 48:
        stem = pack
    bpy.ops.wm.read_factory_settings(use_empty=True)
    sc = bpy.context.scene
    setup_workbench(sc)
    import_mesh(abs_src)
    objs = [o for o in bpy.data.objects if o.type == "MESH"]
    if not objs:
        print("SKIP no meshes:", src, flush=True)
        return
    mn = Vector((1e18, 1e18, 1e18))
    mx = Vector((-1e18, -1e18, -1e18))
    tris = 0
    for o in objs:
        o.data.calc_loop_triangles()
        tris += len(o.data.loop_triangles)
        for c in o.bound_box:
            w = o.matrix_world @ Vector(c)
            for i in range(3):
                mn[i] = min(mn[i], w[i])
                mx[i] = max(mx[i], w[i])
    ctr = (mn + mx) * 0.5
    size_v = mx - mn
    size = max(size_v.x, size_v.y, size_v.z)

    cam_data = bpy.data.cameras.new("cam")
    cam_data.lens = 50.0
    cam = bpy.data.objects.new("cam", cam_data)
    sc.collection.objects.link(cam)
    sc.camera = cam
    fov = cam_data.angle
    dist = (size * 0.5) / math.tan(fov * 0.5) * 1.15
    cam_data.clip_start = max(dist * 0.001, 0.01)
    cam_data.clip_end = dist * 20.0

    os.makedirs(OUT_DIR, exist_ok=True)
    for name, vec in VIEWS.items():
        cam.location = ctr + vec.normalized() * dist
        cam.rotation_euler = (ctr - cam.location).to_track_quat("-Z", "Y").to_euler()
        sc.render.filepath = os.path.join(OUT_DIR, f"{stem}_{name}.png")
        bpy.ops.render.render(write_still=True)
    with open(os.path.join(OUT_DIR, f"{stem}.txt"), "w", encoding="utf-8") as f:
        f.write(f"{os.path.basename(src)} | {tris:,} tris | {size_v.x:.1f} x {size_v.y:.1f} x {size_v.z:.1f} units\n")
    print(f"[preview] {stem}: {tris:,} tris, size {size_v.x:.1f} x {size_v.y:.1f} x {size_v.z:.1f}", flush=True)


for s in SOURCES:
    render_one(s)
