"""Render candidate animation clips to PNG frame sequences in Blender.

Run:
  blender --background --factory-startup --python tools/render_anim_previews.py -- \
      <out_dir> <source.glb|.fbx> <fps=24> <res=512> clip=A_Cli[p] clip=B_Cli[p] ...
Each clip is rendered to <out_dir>/<clip_index>_<clip_name>/frame_00000.png ...
The frames are assembled to MP4 by tools/encode_anim_videos.py (PyAV).
"""
import math
import os
import sys

import bpy  # pyright: ignore[reportMissingImports]
from mathutils import Vector  # pyright: ignore[reportMissingImports]

argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
out_dir, src, fps, res = argv[0], argv[1], int(argv[2]), int(argv[3])
clips = argv[4:]
os.makedirs(out_dir, exist_ok=True)

bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.context.scene.render.fps = fps  # before import so FBX seconds map 1:1
if src.lower().endswith(".fbx"):
    bpy.ops.import_scene.fbx(filepath=src)
else:
    bpy.ops.import_scene.gltf(filepath=src)

sc = bpy.context.scene
sc.render.fps = fps
sc.render.resolution_x = res
sc.render.resolution_y = res
sc.render.resolution_percentage = 100
sc.render.engine = "BLENDER_WORKBENCH"
sc.render.image_settings.file_format = "PNG"
sc.render.film_transparent = False
sh = sc.display.shading
sh.light = "STUDIO"
sh.color_type = "MATERIAL"
sh.show_shadows = True
sh.show_cavity = True
sh.background_type = "VIEWPORT"
sh.background_color = (0.16, 0.17, 0.20)
sc.view_settings.view_transform = "Standard"

arm = next((o for o in bpy.data.objects if o.type == "ARMATURE"), None)
meshes = [o for o in bpy.data.objects if o.type == "MESH"]
print("PREVIEW", src, "arm", arm.name if arm else None, "meshes", len(meshes))

# Frame the character from the armature bones in rest pose (skinned mesh
# bound_box values include unused extents and mis-frame the camera).
mn = Vector((1e9, 1e9, 1e9))
mx = Vector((-1e9, -1e9, -1e9))
if arm is not None:
    for pb in arm.pose.bones:
        for p in (pb.head, pb.tail):
            w = arm.matrix_world @ p
            for i in range(3):
                mn[i] = min(mn[i], w[i])
                mx[i] = max(mx[i], w[i])
else:
    for o in meshes:
        for c in o.bound_box:
            w = o.matrix_world @ Vector(c)
            for i in range(3):
                mn[i] = min(mn[i], w[i])
                mx[i] = max(mx[i], w[i])
ctr = (mn + mx) * 0.5
size = max((mx - mn).x, (mx - mn).y, (mx - mn).z)
ctr.z += size * 0.02
print("BOUNDS", [round(v, 2) for v in mn], [round(v, 2) for v in mx])
# Ground plane for grounding/shadow reference.
bpy.ops.mesh.primitive_plane_add(size=size * 4.0, location=(ctr.x, ctr.y, mn.z))
plane = bpy.context.active_object
pmat = bpy.data.materials.new("ground")
pmat.diffuse_color = (0.30, 0.31, 0.33, 1.0)
plane.data.materials.append(pmat)

cam_data = bpy.data.cameras.new("preview_cam")
cam_data.lens = 50
cam = bpy.data.objects.new("preview_cam", cam_data)
sc.collection.objects.link(cam)
sc.camera = cam
d = size * 2.05
cam.location = ctr + Vector((0.62, -1.0, 0.26)).normalized() * d
cam.rotation_euler = (ctr - cam.location).to_track_quat("-Z", "Y").to_euler()

sun = bpy.data.objects.new("sun", bpy.data.lights.new("sun", "SUN"))
sun.data.energy = 4.0
sun.rotation_euler = (math.radians(50), math.radians(10), math.radians(35))
sc.collection.objects.link(sun)

# Label text parented to the camera (bottom of frame).
text_curve = bpy.data.curves.new("label", "FONT")
text_curve.size = 0.075
text_obj = bpy.data.objects.new("label", text_curve)
sc.collection.objects.link(text_obj)
text_obj.parent = cam
text_obj.location = (-0.62, -0.60, -2.0)
text_obj.rotation_euler = (0, 0, 0)
tmat = bpy.data.materials.new("label_mat")
tmat.diffuse_color = (1.0, 0.92, 0.55, 1.0)
text_curve.materials.append(tmat)

if arm is not None:
    arm.animation_data_create()

actions = {a.name: a for a in bpy.data.actions}
for ci, spec in enumerate(clips):
    if "=" in spec:
        label, action_name = spec.split("=", 1)
    else:
        label = action_name = spec
    act = actions.get(action_name)
    if act is None:
        cand = [n for n in actions if n.split("|")[-1] == action_name]
        act = actions[cand[0]] if cand else None
    if act is None:
        print("MISSING ACTION", action_name, "have", list(actions)[:8])
        continue
    if arm is not None:
        ad = arm.animation_data
        ad.action = act
        if hasattr(ad, "action_slot") and len(act.slots) > 0:
            ad.action_slot = act.slots[0]
    f0, f1 = int(math.floor(act.frame_range[0])), int(math.ceil(act.frame_range[1]))
    if f1 <= f0:
        f1 = f0 + 1
    text_curve.body = label
    clip_dir = os.path.join(out_dir, "%02d_%s" % (ci, label.replace(" ", "_")))
    os.makedirs(clip_dir, exist_ok=True)
    idx = 0
    for f in range(f0, f1 + 1):
        sc.frame_set(f)
        bpy.context.view_layer.update()
        sc.render.filepath = os.path.join(clip_dir, "frame_%05d.png" % idx)
        bpy.ops.render.render(write_still=True)
        idx += 1
    print("RENDERED", label, "frames", idx, "range", f0, f1, "dir", clip_dir)
print("DONE")
