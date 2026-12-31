"""Build clean fallen-log pack assets (run inside Blender).

  zzzz_log_fallen : ~6.5 m gnarled fallen log with a lifted bark texture
  zzzz_log_mossy  : same mesh with a moss-tinted material

The Unreal log GLBs are hollow scanned troughs and their presence corrupts other
instances in the packed scene (they rendered as giant brown "wings" all over the
village), so the scene uses these compact self-built logs instead.

Shape: knobbly tapered trunk (root flare end, thinner broken end with jagged
splinters), bent along its length, 4 root prongs at the butt end and 2 broken
branch stubs. Bark photo (build/tests/log_tex/bark_lift.png, lifted from the UE
SM_Log_LOD4 bark so it reads in shade) mapped with the grain around the trunk.
Material name 'log_bark' keeps the engine's matte bark rule (no flat-brown log
override, which only applies to Unreal 'log' materials without 'bark').

Run: blender --background --python tools/build_log_assets.py
"""
import json
import math
import os
import random

import bpy

ROOT = 'C:/Users/sammy/Documents/Ny mapp (3)'
PACKS = os.path.join(ROOT, 'assets_src', 'packs')
BARK = os.path.join(ROOT, 'build', 'tests', 'log_tex', 'bark_lift.png')
MANIFEST = os.path.join(ROOT, 'build', 'tests', 'forest_assets.json')


def make_log(folder, glb_base, tint, moss):
    rng = random.Random(1234 if moss else 4321)
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    length = 6.5
    radius = 0.40
    sides = 20
    rings = 26
    phase = 0.0 if moss else 1.7
    verts = []
    faces = []
    uvs = []            # per-vertex (u, v), referenced through face loops below
    vert_uv = []
    for r in range(rings + 1):
        t = r / rings
        x = (t - 0.5) * length
        # root flare at the butt (t=0) tapering to the broken top (t=1)
        prof = 1.0 + 0.34 * (1.0 - min(t / 0.16, 1.0)) ** 2 + 0.10 * (1.0 - t) ** 3
        rad = radius * prof * (0.80 + 0.20 * math.sin(t * math.pi * 0.9 + 0.25))
        bend_y = 0.26 * math.sin(t * math.pi) + 0.09 * math.sin(t * 8.3 + phase)
        bend_z = 0.04 * math.sin(t * math.pi * 2.1 + phase) + 0.03 * math.sin(t * 13.0)
        for s in range(sides):
            a = 2.0 * math.pi * s / sides
            lump = (1.0 + 0.11 * math.sin(a * 3.0 + t * 12.0 + phase)
                    + 0.06 * math.sin(a * 5.0 - t * 21.0) + rng.uniform(-0.035, 0.035))
            rr = rad * lump
            y = math.cos(a) * rr * 1.06 + bend_y
            z = math.sin(a) * rr * 0.94 + bend_z
            # broken top: jagged splinters pushed out along the axis (per-vertex, no drift)
            xv = x
            if r == rings:
                xv = x + 0.05 + 0.30 * abs(math.sin(a * 2.3 + 0.4)) * rng.uniform(0.35, 1.0)
            verts.append((xv, y, z))
            vert_uv.append(((xv / length + 0.5) * 2.35, (s / sides) * 2.0 + (0.37 if moss else 0.0)))
    for r in range(rings):
        for s in range(sides):
            a = r * sides + s
            b = r * sides + (s + 1) % sides
            c = (r + 1) * sides + s
            d = (r + 1) * sides + (s + 1) % sides
            faces.append((a, b, d, c))
    # butt cap (fan) and broken-top cap
    base_i = len(verts)
    verts.append((verts[0][0] - 0.04, 0.0, 0.0))
    vert_uv.append((0.0, 0.5))
    for s in range(sides):
        faces.append((base_i, (s + 1) % sides, s))
    top_c = rings * sides
    cx = sum(verts[top_c + s][0] for s in range(sides)) / sides - 0.03
    cy = sum(verts[top_c + s][1] for s in range(sides)) / sides
    cz = sum(verts[top_c + s][2] for s in range(sides)) / sides
    cap_i = len(verts)
    verts.append((cx, cy, cz))
    vert_uv.append((2.35, 0.5))
    for s in range(sides):
        faces.append((cap_i, top_c + s, top_c + (s + 1) % sides))

    def add_tube(origin, direction, up_hint, length_t, r0, r1, segs=5, tseg=6, seed=0):
        """Short tapered tube (root prong / branch stub) from origin along direction."""
        rl = random.Random(seed)
        d = [direction[i] / math.sqrt(sum(v * v for v in direction)) for i in range(3)]
        up = up_hint
        dotp = sum(d[i] * up[i] for i in range(3))
        right = [up[i] - d[i] * dotp for i in range(3)]
        rn = math.sqrt(sum(v * v for v in right))
        right = [v / rn for v in right]
        upv = [d[1] * right[2] - d[2] * right[1], d[2] * right[0] - d[0] * right[2],
               d[0] * right[1] - d[1] * right[0]]
        base = len(verts)
        bend = [rl.uniform(-0.08, 0.08) * length_t for _ in range(3)]
        for k in range(tseg + 1):
            tt = k / tseg
            rr = r0 + (r1 - r0) * tt
            cur = [origin[i] + d[i] * length_t * tt + bend[i] * tt * tt for i in range(3)]
            for s in range(segs):
                a = 2.0 * math.pi * s / segs
                j = 1.0 + rl.uniform(-0.12, 0.12)
                off = [math.cos(a) * rr * j * right[i] + math.sin(a) * rr * j * upv[i] for i in range(3)]
                verts.append((cur[0] + off[0], cur[1] + off[1], cur[2] + off[2]))
                vert_uv.append((tt * 1.1 + 0.2, s / segs * 1.2 + 0.4))
        for k in range(tseg):
            for s in range(segs):
                a = base + k * segs + s
                b = base + k * segs + (s + 1) % segs
                c = base + (k + 1) * segs + s
                dd = base + (k + 1) * segs + (s + 1) % segs
                faces.append((a, b, dd, c))
        tip = len(verts)
        tcur = [origin[i] + d[i] * length_t * 1.06 + bend[i] for i in range(3)]
        verts.append((tcur[0], tcur[1], tcur[2]))
        vert_uv.append((1.35, 0.9))
        for s in range(segs):
            faces.append((tip, base + tseg * segs + s, base + tseg * segs + (s + 1) % segs))

    # root prongs at the butt end (-X), splayed outwards and slightly forward
    for i, (ang, ln, r0, r1) in enumerate(((30.0, 0.85, 0.15, 0.055), (115.0, 0.72, 0.13, 0.05),
                                           (200.0, 0.80, 0.14, 0.05), (285.0, 0.70, 0.12, 0.045))):
        a = math.radians(ang)
        origin = (-length * 0.5 + 0.12, math.cos(a) * radius * 0.75, math.sin(a) * radius * 0.7)
        direction = (-0.55, math.cos(a) * 0.85, math.sin(a) * 0.85)
        add_tube(origin, direction, (0.0, 0.0, 1.0), ln, r0, r1, seed=10 + i)
    # broken branch stubs
    add_tube((0.5, 0.12, radius * 0.55), (0.25, 0.85, 0.65), (0.0, 0.0, 1.0), 0.52, 0.105, 0.07, seed=21)
    add_tube((-1.35, -0.10, radius * 0.45), (-0.2, -0.95, 0.5), (0.0, 0.0, 1.0), 0.40, 0.09, 0.06, seed=22)

    # rest the trunk on the ground: bottom at z = 0 (roots/stubs may dip lower naturally)
    zmin = min(v[2] for v in verts[:rings * sides + sides])
    zmin = min(zmin, min(v[2] for v in verts[:(rings + 1) * sides]))
    for i in range(len(verts)):
        v = verts[i]
        verts[i] = (v[0], v[1], v[2] - zmin)

    me = bpy.data.meshes.new(glb_base)
    me.from_pydata(verts, [], faces)
    me.update()
    for p in me.polygons:
        p.use_smooth = True
    uvl = me.uv_layers.new(name='UVMap')
    for poly in me.polygons:
        for li in poly.loop_indices:
            vi = me.loops[li].vertex_index
            uvl.data[li].uv = vert_uv[vi]

    mat = bpy.data.materials.new('log_bark')
    mat.use_nodes = True
    mat.use_backface_culling = False
    nt = mat.node_tree
    bsdf = nt.nodes.get('Principled BSDF')
    img = nt.nodes.new('ShaderNodeTexImage')
    img.image = bpy.data.images.load(BARK)
    nt.links.new(img.outputs['Color'], bsdf.inputs['Base Color'])
    bsdf.inputs['Roughness'].default_value = 0.92
    bsdf.inputs['Metallic'].default_value = 0.0
    me.materials.append(mat)

    obj = bpy.data.objects.new(glb_base, me)
    scene.collection.objects.link(obj)
    bpy.context.view_layer.objects.active = obj
    obj.select_set(True)
    out_folder = os.path.join(PACKS, folder)
    os.makedirs(out_folder, exist_ok=True)
    glb = os.path.join(out_folder, glb_base + '.glb')
    bpy.ops.export_scene.gltf(filepath=glb, export_format='GLB', use_selection=True,
                              export_apply=True, export_yup=True, export_image_format='JPEG',
                              export_jpeg_quality=90, export_materials='EXPORT',
                              export_animations=False, export_skins=False)

    # tint / moss via baseColorFactor (texture stays the bark photo)
    import struct
    raw = open(glb, 'rb').read()
    magic, ver, _ = struct.unpack('<III', raw[:12])
    jlen, jtype = struct.unpack('<II', raw[12:20])
    doc = json.loads(raw[20:20 + jlen])
    rest = raw[20 + jlen:]
    for m in doc.get('materials', []):
        if m.get('name') == 'log_bark':
            m.setdefault('pbrMetallicRoughness', {})['baseColorFactor'] = list(tint)
    js = json.dumps(doc, separators=(',', ':')).encode('utf-8')
    while len(js) % 4:
        js += b' '
    raw = struct.pack('<III', magic, ver, 12 + 8 + len(js) + len(rest)) + \
        struct.pack('<II', len(js), jtype) + js + rest
    open(glb, 'wb').write(raw)

    meta = {
        'colliderType': 'convex', 'mass': 0.0, 'friction': 0.75, 'restitution': 0.02,
        'destructible': False, 'snapGridMeters': 1.0, 'supportTag': 'prop',
        'breakStageAssetId': '', 'maxTriangles': 400000,
        'material': {'porosity': 0.3, 'pomScaleOverride': -1.0, 'isFoliageOrFabric': False},
        'source': 'tools/build_log_assets.py (bark texture from SM_Log_LOD4, lifted)',
    }
    json.dump(meta, open(os.path.join(out_folder, folder + '.meta.json'), 'w'), indent=2)

    # manifest convention used by place_ue for the log packs: (x, height, depth)
    # = blender (x, z, y), min[1] is the height of the lowest vertex (bottom at 0)
    mn = [min(v[i] for v in verts) for i in range(3)]
    mx = [max(v[i] for v in verts) for i in range(3)]
    tris = sum(len(f) - 2 for f in faces)
    return {'glb': glb,
            'dims': [round(mx[0] - mn[0], 3), round(mx[2] - mn[2], 3), round(mx[1] - mn[1], 3)],
            'min': [round(mn[0], 3), round(mn[2], 3), round(mn[1], 3)],
            'max': [round(mx[0], 3), round(mx[2], 3), round(mx[1], 3)],
            'tris': tris, 'size_mb': round(os.path.getsize(glb) / 1e6, 1)}


summary = json.load(open(MANIFEST))
for folder, glb_base, tint, moss in (
        ('zzzz_log_fallen', 'log_fallen', (1.0, 0.95, 0.88, 1.0), False),
        ('zzzz_log_mossy', 'log_mossy', (0.80, 0.95, 0.72, 1.0), True)):
    entry = make_log(folder, glb_base, tint, moss)
    summary[folder] = entry
    print('LOG', folder, entry)
json.dump(summary, open(MANIFEST, 'w'), indent=1)
print('wrote', MANIFEST)
