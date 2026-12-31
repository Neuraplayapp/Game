"""Print bounds/material info for the downloaded stair sources (Blender headless)."""
import sys

import bpy
from mathutils import Vector


def report(label, path, importer):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    importer(path)
    for obj in list(bpy.context.scene.objects):
        if obj.type != 'MESH':
            continue
        bbox = [obj.matrix_world @ Vector(c) for c in obj.bound_box]
        mn = Vector((min(v.x for v in bbox), min(v.y for v in bbox), min(v.z for v in bbox)))
        mx = Vector((max(v.x for v in bbox), max(v.y for v in bbox), max(v.z for v in bbox)))
        tris = sum(len(p.vertices) - 2 for p in obj.data.polygons)
        mats = [m.name if m else '?' for m in obj.data.materials]
        print('[probe] %s obj=%s verts=%d tris=%d min=(%.3f %.3f %.3f) max=(%.3f %.3f %.3f) size=(%.3f %.3f %.3f) mats=%s' % (
            label, obj.name, len(obj.data.vertices), tris, mn.x, mn.y, mn.z, mx.x, mx.y, mx.z,
            mx.x - mn.x, mx.y - mn.y, mx.z - mn.z, mats))


report('stone_obj', r'D:/Assets/stairs/Stone_Stair_Case.obj',
       lambda p: bpy.ops.wm.obj_import(filepath=p))
report('stone_fbx', r'D:/Assets/stairs/Stone_Stair_Case.fbx',
       lambda p: bpy.ops.import_scene.fbx(filepath=p))
report('classic_obj', r'D:/Assets/stairs/ClassicStair_extract/ClassicStair/obj/objStair.obj',
       lambda p: bpy.ops.wm.obj_import(filepath=p))
sys.stdout.flush()
