"""Decimate the Unreal log GLBs to a sane mesh size.

The raw UE log meshes carry ~325k vertices / 108k triangles each. That exceeds
the engine meshlet vertex limit, so index overflow shreds the mesh into giant
brown spikes ("petals") across the sky. Decimating to ~14k triangles keeps the
bark detail while staying well inside the limit and cutting ~750k triangles
from the scene.

Run: blender --background --python tools/decimate_ue_logs.py
"""
import os
import bpy

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LOGS = [
    ('assets_src/packs/zzzz_ue_sm_log_lod1/sm_log_lod1.glb', 0.13),
    ('assets_src/packs/zzzz_ue_sm_log_mossy_lod1/sm_log_mossy_lod1.glb', 0.13),
]


def decimate(path, ratio):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    src = os.path.join(ROOT, path)
    bpy.ops.import_scene.gltf(filepath=src)
    meshes = [o for o in bpy.context.scene.objects if o.type == 'MESH']
    total_before = 0
    total_after = 0
    for obj in meshes:
        bpy.context.view_layer.objects.active = obj
        obj.select_set(True)
        before = len(obj.data.polygons)
        total_before += before
        mod = obj.modifiers.new(name='dec', type='DECIMATE')
        mod.decimate_type = 'COLLAPSE'
        mod.ratio = ratio
        mod.use_collapse_triangulate = True
        bpy.ops.object.modifier_apply(modifier=mod.name)
        total_after += len(obj.data.polygons)
        obj.select_set(False)
    bpy.ops.export_scene.gltf(filepath=src, export_format='GLB', export_yup=True,
                              export_materials='EXPORT', export_apply=True)
    print('decimated %s: tris %d -> %d' % (path, total_before, total_after))


def main():
    for path, ratio in LOGS:
        decimate(path, ratio)


if __name__ == '__main__':
    main()
