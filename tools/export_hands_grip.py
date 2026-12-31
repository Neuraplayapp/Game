"""Pose the Medieval_Hands fingers into a closed grip and export a static OBJ.

The gauntlet source (cgtrader_optimized_Medieval_Hands.fbx) ships in an open
rest pose. For a first-person weapon grip the fingers must wrap the handle
channel instead of lying flat beside it. This script curls the finger chains
about the handle's axis in the grip channel, applies the armature and writes an
OBJ in the same frame/units as the original knight_glove.obj.

Run:
  blender --background --factory-startup --python tools/export_hands_grip.py
"""
import math
import os
import sys

import bpy  # pyright: ignore[reportMissingImports]
from mathutils import Quaternion, Vector  # pyright: ignore[reportMissingImports]

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, "assets_src", "rigged", "knight_hands",
                   "cgtrader_optimized_Medieval_Hands.fbx")
OUT = os.path.join(ROOT, "projects", "the_medieval_experience", "assets", "hands",
                   "knight_glove.obj")
argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
if argv:
    OUT = argv[0]

bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.fbx(filepath=SRC)
meshes = [o for o in bpy.data.objects if o.type == "MESH"]
arms = [o for o in bpy.data.objects if o.type == "ARMATURE"]
if not meshes or not arms:
    raise SystemExit("missing mesh or armature in " + SRC)
arm = arms[0]
mesh = meshes[0]

# Handle axis in armature space corresponds to world Z (finger-spread axis) and
# curls fingers toward +Y (the palm/thumb side) with positive rotation.
axis_world = arm.matrix_world.to_3x3().inverted() @ Vector((0.0, 0.0, 1.0))
axis_world.normalize()


def curl(bone_name, degrees):
    pb = arm.pose.bones.get(bone_name)
    if pb is None:
        print("missing bone", bone_name)
        return
    rest_rot = pb.bone.matrix_local.to_3x3()
    axis_local = rest_rot.inverted() @ axis_world
    axis_local.normalize()
    pb.rotation_mode = "QUATERNION"
    pb.rotation_quaternion = Quaternion(axis_local, math.radians(degrees))


for finger in ("Index", "Middle", "Ring", "Pinky"):
    curl(finger + "_Finger_1", 58.0)
    curl(finger + "_Finger_2", 82.0)
    curl(finger + "_Finger_3", 55.0)
    curl(finger + "_Finger_End", 20.0)
# Thumb opposes the fingers from the +Y side of the channel.
curl("Thumb_1", -18.0)
curl("Thumb_2", -62.0)
curl("Thumb_End", -34.0)

bpy.context.view_layer.update()
bpy.context.view_layer.objects.active = mesh
bpy.ops.object.select_all(action="DESELECT")
mesh.select_set(True)
for m in list(mesh.modifiers):
    bpy.ops.object.modifier_apply(modifier=m.name)

# Keep only the hand; export selected in the same axis convention as the old OBJ.
bpy.ops.wm.obj_export(filepath=OUT, export_selected_objects=True, export_materials=False,
                      export_uv=True, export_normals=True, forward_axis="NEGATIVE_Z",
                      up_axis="Y")
print("WROTE", OUT, "verts", len(mesh.data.vertices))
