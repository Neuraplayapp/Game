"""Render 4-view EEVEE studio previews of GLB assets (PBR metallic/roughness aware).

Usage:
  blender --background --factory-startup --python tools/preview_glb_pbr.py -- <out_dir> <a.glb> [b.glb ...]

Writes <out_dir>/<stem>_front.png, _quarter.png, _side.png, _back.png (640x640)
with the imported GLB materials (base colour texture + metallic/roughness) lit by
a 4-light studio rig over a dark ground plane, AgX view transform.
"""
import os
import sys

import bpy  # pyright: ignore[reportMissingImports]
from mathutils import Vector  # pyright: ignore[reportMissingImports]

argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
out_arg, sources = os.path.abspath(argv[0]), argv[1:]
SAME_DIR = os.path.basename(out_arg).lower() == "same"
if not SAME_DIR:
    os.makedirs(out_arg, exist_ok=True)
RES = int(os.environ.get("PREVIEW_RES", "640"))
SAMPLES = int(os.environ.get("PREVIEW_SAMPLES", "24"))
# Optional triangle budget: PREVIEW_TRIS=60000 decimates the imported mesh with
# Blender's Collapse decimate before rendering (game-budget preview).
TRIS = int(os.environ.get("PREVIEW_TRIS", "0"))
SUFFIX = os.environ.get("PREVIEW_SUFFIX", "")


def _tris(obj):
    return sum(len(p.vertices) - 2 for p in obj.data.polygons)

VIEWS = {
    "front": Vector((0.0, -1.0, 0.14)),
    "quarter": Vector((0.72, -0.78, 0.32)),
    "side": Vector((1.0, -0.2, 0.16)),
    "back": Vector((-0.3, 1.0, 0.22)),
}


def aim(obj, target):
    obj.rotation_euler = (Vector(target) - obj.location).to_track_quat("-Z", "Y").to_euler()


for src in sources:
    stem = os.path.splitext(os.path.basename(src))[0]
    out_dir = os.path.dirname(os.path.abspath(src)) if SAME_DIR else out_arg
    os.makedirs(out_dir, exist_ok=True)
    bpy.ops.wm.read_factory_settings(use_empty=True)
    sc = bpy.context.scene
    sc.render.engine = "BLENDER_EEVEE"
    sc.eevee.taa_render_samples = SAMPLES
    try:
        sc.eevee.use_raytracing = True
    except Exception:
        pass
    sc.render.resolution_x = RES
    sc.render.resolution_y = RES
    sc.render.image_settings.file_format = "PNG"
    sc.view_settings.view_transform = "AgX"
    try:
        sc.view_settings.look = "AgX - Medium High Contrast"
    except Exception:
        pass

    bpy.ops.import_scene.gltf(filepath=os.path.abspath(src))
    objs = [o for o in bpy.data.objects if o.type == "MESH"]
    if not objs:
        print("SKIP no meshes:", src)
        continue
    if TRIS > 0:
        total = sum(_tris(o) for o in objs)
        if total > TRIS:
            ratio = TRIS / float(total)
            for o in objs:
                bpy.context.view_layer.objects.active = o
                mod = o.modifiers.new("decimate", "DECIMATE")
                mod.decimate_type = "COLLAPSE"
                mod.ratio = ratio
                mod.use_collapse_triangulate = True
                bpy.ops.object.modifier_apply(modifier=mod.name)
            print(f"DECIMATED {stem}: {total} -> {sum(_tris(o) for o in objs)} tris")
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

    world = bpy.data.worlds.new("studio")
    sc.world = world
    world.use_nodes = True
    bg = world.node_tree.nodes["Background"]
    bg.inputs[0].default_value = (0.035, 0.037, 0.042, 1.0)
    bg.inputs[1].default_value = 1.0

    def add_area(name, offset, energy, sz, color=(1.0, 1.0, 1.0)):
        ld = bpy.data.lights.new(name, "AREA")
        ld.shape = "DISK"
        ld.size = sz
        ld.energy = energy
        ld.color = color
        lo = bpy.data.objects.new(name, ld)
        sc.collection.objects.link(lo)
        lo.location = ctr + Vector(offset) * size
        aim(lo, ctr)
        return lo

    # Blender front is -Y after glTF import; key front-right-above, fill left, rim behind.
    add_area("key", (0.95, -1.35, 1.15), 230.0 * size * size, 1.3 * size, (1.0, 0.97, 0.92))
    add_area("fill", (-1.45, -0.9, 0.45), 70.0 * size * size, 1.8 * size, (0.82, 0.88, 1.0))
    add_area("rim", (-0.5, 1.4, 1.2), 280.0 * size * size, 1.0 * size, (1.0, 0.9, 0.78))
    add_area("under", (0.0, 0.6, -1.0), 25.0 * size * size, 1.5 * size, (0.7, 0.75, 0.85))

    bpy.ops.mesh.primitive_plane_add(size=size * 14, location=(ctr.x, ctr.y, mn.z - 0.002))
    plane = bpy.context.active_object
    pm = bpy.data.materials.new("ground")
    pm.use_nodes = True
    pbsdf = pm.node_tree.nodes.get("Principled BSDF")
    if pbsdf is not None:
        pbsdf.inputs["Base Color"].default_value = (0.02, 0.021, 0.024, 1.0)
        pbsdf.inputs["Roughness"].default_value = 0.65
    plane.data.materials.append(pm)

    cam_data = bpy.data.cameras.new("cam")
    cam_data.lens = 62.0
    cam = bpy.data.objects.new("cam", cam_data)
    sc.collection.objects.link(cam)
    sc.camera = cam
    for name, d in VIEWS.items():
        loc = ctr + d.normalized() * size * 2.25
        cam.location = loc
        aim(cam, ctr)
        sc.render.filepath = os.path.join(out_dir, f"{stem}{SUFFIX}_{name}.png")
        bpy.ops.render.render(write_still=True)
    print(f"RENDERED {stem}: objects={len(objs)} size={size:.3f}")
print("DONE")
