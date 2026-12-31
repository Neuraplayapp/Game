import bpy
import glob
import os
from mathutils import Vector
base = 'D:/ASSETS/_extracted/medieval_houses/FBX'
for rel in ['Roof/Roof_Slate_Mid.fbx', 'Roof/Roof_Slate_End.fbx', 'Roof/Beam_Roof.fbx', 'Beam/Beam_Roof.fbx',
            'Wall/Wall_Bricks_Simple.fbx', 'Roof/Ridge_Slate_Mid.fbx', 'Roof/Gable_Wood_03.fbx']:
    path = os.path.join(base, rel)
    if not os.path.exists(path):
        cands = glob.glob(base + '/*/' + os.path.basename(rel))
        print('NOFILE', rel, cands)
        if not cands:
            continue
        path = cands[0]
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.fbx(filepath=path)
    for o in bpy.data.objects:
        if o.type != 'MESH':
            print('F', rel, 'nonmesh', o.name, 'loc', tuple(round(v, 2) for v in o.location), 'rot', tuple(round(v, 2) for v in o.rotation_euler), 'scl', tuple(round(v, 2) for v in o.scale))
            continue
        mw = o.matrix_world
        ws = [mw @ v.co for v in o.data.vertices]
        mn = tuple(round(min(w[i] for w in ws), 2) for i in range(3))
        mx = tuple(round(max(w[i] for w in ws), 2) for i in range(3))
        print('F', rel, o.name, 'worldloc', tuple(round(v, 2) for v in mw.translation),
              'min', mn, 'max', mx, 'scl', tuple(round(v, 3) for v in mw.to_scale()))
