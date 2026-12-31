"""Probe the great-hall (inner keep building) geometry in castle_keep.glb.

Run: blender --background --python tools/castle_hall_probe.py
"""
import math

import bpy
from mathutils import Vector

GLB = 'C:/Users/sammy/Documents/Ny mapp (3)/assets_src/packs/zzzz_castle_keep/castle_keep.glb'

bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.gltf(filepath=GLB)
for o in bpy.context.scene.objects:
    if o.type == 'MESH':
        bpy.context.view_layer.objects.active = o
        o.select_set(True)
        bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
        o.select_set(False)

for o in bpy.context.scene.objects:
    if o.type != 'MESH':
        continue
    mw = o.matrix_world
    verts = [mw @ v.co for v in o.data.vertices]
    mn = [min(p[i] for p in verts) for i in range(3)]
    mx = [max(p[i] for p in verts) for i in range(3)]
    print('OBJ', o.name, 'verts', len(verts), 'polys', len(o.data.polygons))
    print('  bbox', [round(v, 2) for v in mn], [round(v, 2) for v in mx])
    print('  mats', [m.name if m else None for m in o.data.materials])
    # hall region: x -24..24, y 5..17, z 0..12 (blender/local metres)
    mats = [m.name if m else '' for m in o.data.materials]
    zmin = {}
    hall_polys = 0
    wall_face_y = {}
    for p in o.data.polygons:
        c = mw @ p.center
        if -24.5 <= c.x <= 24.5 and 4.5 <= c.y <= 17.5 and -0.5 <= c.z <= 13.0:
            hall_polys += 1
            m = mats[p.material_index] if p.material_index < len(mats) else '?'
            zmin[m] = min(zmin.get(m, 1e9), c.z)
            if c.y < 5.6 and abs(p.normal.y) > 0.7:
                k = round(c.y, 2)
                wall_face_y[k] = wall_face_y.get(k, 0) + 1
    print('  hall polys', hall_polys, 'mats', sorted(zmin.items()))
    print('  front wall y histogram', sorted(wall_face_y.items())[:12])
    # sample z levels of hall-region faces on the front (y < 5.5) per material
    front = {}
    for p in o.data.polygons:
        c = mw @ p.center
        if -24.5 <= c.x <= 24.5 and 4.0 <= c.y <= 5.8 and -0.5 <= c.z <= 13.0:
            m = mats[p.material_index] if p.material_index < len(mats) else '?'
            front.setdefault(m, []).append((round(c.x, 1), round(c.y, 2), round(c.z, 2)))
    for m, pts in front.items():
        xs = [q[0] for q in pts]
        ys = [q[1] for q in pts]
        zs = [q[2] for q in pts]
        print('  front mat', m, 'n', len(pts), 'x', min(xs), max(xs), 'y', min(ys), max(ys),
              'z', min(zs), max(zs))
        print('    sample', pts[:6])
    # faces on the front plane near x=0
    centre_front = []
    interior = 0
    for p in o.data.polygons:
        c = mw @ p.center
        if abs(c.x) <= 2.5 and 4.7 <= c.y <= 5.3:
            centre_front.append((round(c.x, 2), round(c.y, 2), round(c.z, 2),
                tuple(round(v, 2) for v in p.normal)))
        if -20.0 <= c.x <= 20.0 and 6.0 <= c.y <= 16.0 and 0.2 <= c.z <= 5.5:
            interior += 1
    print('  centre front faces', len(centre_front), 'interior volume faces', interior)
    print('  centre front sample', centre_front[:20])
    zs = sorted(set(q[2] for q in centre_front))
    print('  centre front z levels', zs[:40])
    uvlay = o.data.uv_layers.active
    shown = 0
    for p in o.data.polygons:
        c = mw @ p.center
        if 4.8 <= c.y <= 5.2 and -24.5 <= c.x <= 24.5 and 0.0 <= c.z <= 5.0:
            m = mats[p.material_index] if p.material_index < len(mats) else '?'
            if m not in ('Castle Wall', 'Castle Wall No Rocks'):
                continue
            vs = [o.data.vertices[o.data.loops[li].vertex_index].co for li in p.loop_indices]
            uvs = [uvlay.data[li].uv[:] for li in p.loop_indices] if uvlay else []
            l3 = (vs[1] - vs[0]).length
            duv = (uvs[1][0] - uvs[0][0], uvs[1][1] - uvs[0][1]) if len(uvs) > 1 else (0, 0)
            luv = math.hypot(*duv)
            print('  UVFACE', m, 'c', tuple(round(v, 2) for v in c), 'n',
                  tuple(round(v, 2) for v in p.normal), 'v0', tuple(round(v, 2) for v in vs[0]),
                  'uv0', tuple(round(v, 3) for v in uvs[0]) if uvs else None,
                  'v1', tuple(round(v, 2) for v in vs[1]),
                  'uv1', tuple(round(v, 3) for v in uvs[1]) if uvs else None,
                  'len3', round(l3, 2), 'lenuv', round(luv, 3),
                  'uv/m', round(luv / max(l3, 1e-6), 3))
            shown += 1
            if shown >= 6:
                break
    deps = bpy.context.evaluated_depsgraph_get()
    for (px, py, pz) in ((0.0, 10.0, 1.5), (0.0, 10.0, 3.5), (0.5, 10.0, 3.5),
                         (0.0, 6.0, 3.5), (0.0, 13.0, 3.5), (0.0, 13.0, 1.5),
                         (0.0, 3.0, 3.5), (0.0, -5.0, 3.5)):
        dists = []
        for d in ((0, 1, 0), (0, -1, 0), (1, 0, 0), (-1, 0, 0), (0, 0, 1), (0, 0, -1)):
            hit, loc, nor, idx, ob, mw2 = bpy.context.scene.ray_cast(
                deps, Vector((px, py, pz)), Vector(d), distance=60.0)
            dists.append(round((loc - Vector((px, py, pz))).length, 2) if hit else -1.0)
        print('  probe', (px, py, pz), 'hit dists +y -y +x -x +z -z', dists)
