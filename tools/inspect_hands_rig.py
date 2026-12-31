"""List objects, armatures and bones in a .blend or FBX hand asset.

Usage:
  blender --background <file> --python tools/inspect_hands_rig.py [-- --fbx path]
"""
import bpy  # pyright: ignore[reportMissingImports]
import sys
argv = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else []
if argv and argv[0] == '--fbx':
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.fbx(filepath=argv[1])
for obj in bpy.data.objects:
    if obj.type == 'ARMATURE':
        print('ARMATURE', obj.name, 'bones', len(obj.data.bones))
        for b in obj.data.bones:
            h = obj.matrix_world @ b.head_local
            t = obj.matrix_world @ b.tail_local
            print('  BONE %-28s parent=%-20s head=(%.3f %.3f %.3f) tail=(%.3f %.3f %.3f)' % (
                b.name, b.parent.name if b.parent else '-', h.x, h.y, h.z, t.x, t.y, t.z))
    elif obj.type == 'MESH':
        print('MESH', obj.name, 'verts', len(obj.data.vertices), 'mods',
              [m.type for m in obj.modifiers])
        vg = [g.name for g in obj.vertex_groups]
        print('  VGROUPS', len(vg), vg[:40])
