import bpy
from mathutils import Vector
bpy.ops.wm.open_mainfile(filepath='D:/ASSETS/Castle+Build.blend')
objs = [o for o in bpy.data.objects if o.type == 'MESH']
print('NMESH', len(objs), 'collections', [c.name for c in bpy.data.collections][:20])
for c in bpy.data.collections:
    print('COLL', c.name, len(c.objects))
KEY = ('tower', 'roof', 'gate', 'wall building', 'drawbridge', 'stair', 'bridge', 'battlement', 'crenel', 'chimney', 'plank', 'small', 'large', 'keep', 'hall', 'turret', 'spire', 'cone', 'merlon', 'parapet', 'window', 'door')
for o in sorted(objs, key=lambda o: o.name):
    if not any(k in o.name.lower() for k in KEY):
        continue
    mw = o.matrix_world
    vs = [mw @ v.co for v in o.data.vertices]
    if not vs:
        continue
    mn = [round(min(v[i] for v in vs), 1) for i in range(3)]
    mx = [round(max(v[i] for v in vs), 1) for i in range(3)]
    print('OBJ %-46s loc=(%.0f %.0f %.0f) min=%s max=%s' % (o.name[:46], mw.translation.x, mw.translation.y, mw.translation.z, mn, mx))
