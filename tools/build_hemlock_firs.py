"""Blender export of the Poly Haven fir_tree_01 variants (D:/ASSETS) as hemlock forest conifers.

Run: blender --background --python tools/build_hemlock_firs.py
     python tools/build_hemlock_firs.py --fix-only   (re-applies the GLB texture-transform bake only)
Exports assets_src/packs/zzzz_hemlock_fir_{a,b,c}/...glb (LOD0, textures capped to 1024, JPEG).
"""
import json
import math
import os
import struct
import sys

ROOT = 'C:/Users/sammy/Documents/Ny mapp (3)'
PACKS = os.path.join(ROOT, 'assets_src', 'packs')
MANIFEST = os.path.join(ROOT, 'build', 'tests', 'medieval_assets.json')

GLB_MAGIC = 0x46546C67
CHUNK_JSON = 0x4E4F534A
CHUNK_BIN = 0x004E4942


def _tex_transform(mat):
    """Return (offset, scale, rotation) for the first texture with KHR_texture_transform."""
    if not mat:
        return None
    slots = [mat.get('normalTexture'), mat.get('occlusionTexture'), mat.get('emissiveTexture')]
    pbr = mat.get('pbrMetallicRoughness') or {}
    slots += [pbr.get('baseColorTexture'), pbr.get('metallicRoughnessTexture')]
    for s in slots:
        if s and 'extensions' in s and 'KHR_texture_transform' in s['extensions']:
            t = s['extensions']['KHR_texture_transform']
            return (t.get('offset', [0, 0]), t.get('scale', [1, 1]), t.get('rotation', 0.0))
    return None


def _strip_ext(obj):
    if not isinstance(obj, dict):
        return
    if 'extensions' in obj:
        obj['extensions'].pop('KHR_texture_transform', None)
        if not obj['extensions']:
            obj.pop('extensions')
    tc = obj.get('texCoord', 0)
    if isinstance(tc, int) and tc < 0:
        obj.pop('texCoord', None)


def bake_texture_transforms(glb_path):
    """glTF textures of the fir pack use KHR_texture_transform (atlas sub-rects). The engine loader
    requires no such extension, so fold the per-material offset/scale/rotation into the material's
    TEXCOORD_0 data and strip the extension from the file."""
    data = open(glb_path, 'rb').read()
    magic, ver, total = struct.unpack_from('<III', data, 0)
    if magic != GLB_MAGIC:
        raise RuntimeError('not a glb: %s' % glb_path)
    off = 12
    chunks = []
    while off < total:
        clen, ctype = struct.unpack_from('<II', data, off)
        chunks.append([ctype, bytearray(data[off + 8:off + 8 + clen])])
        off += 8 + clen
    jchunk = next(c for c in chunks if c[0] == CHUNK_JSON)
    bchunk = next(c for c in chunks if c[0] == CHUNK_BIN)
    j = json.loads(bytes(jchunk[1]).decode('utf-8'))
    binc = bchunk[1]
    accessors = j.get('accessors', [])
    views = j.get('bufferViews', [])
    mats = j.get('materials', [])

    # material index -> transform, accessor -> transform
    acc_xf = {}
    n_mod = 0
    for mesh in j.get('meshes', []):
        for prim in mesh.get('primitives', []):
            mi = prim.get('material')
            xf = _tex_transform(mats[mi]) if mi is not None and mi < len(mats) else None
            if xf is None:
                continue
            (ox, oy), (sx, sy), rot = xf
            if abs(sx - 1) < 1e-6 and abs(sy - 1) < 1e-6 and abs(ox) < 1e-6 and abs(oy) < 1e-6 and abs(rot) < 1e-6:
                continue
            ai = (prim.get('attributes') or {}).get('TEXCOORD_0')
            if ai is None:
                continue
            if ai in acc_xf:
                if acc_xf[ai] != xf:
                    raise RuntimeError('TEXCOORD_0 accessor %d shared by materials with different transforms' % ai)
                continue
            acc_xf[ai] = xf
            acc = accessors[ai]
            if acc.get('componentType') != 5126 or acc.get('type') != 'VEC2':
                raise RuntimeError('unexpected TEXCOORD_0 accessor layout %s' % acc)
            if acc.get('sparse'):
                raise RuntimeError('sparse accessor unsupported')
            bv = views[acc['bufferView']]
            stride = bv.get('byteStride') or 8
            base = bv.get('byteOffset', 0) + acc.get('byteOffset', 0)
            cr, sr = math.cos(rot), math.sin(rot)
            for i in range(acc['count']):
                p = base + i * stride
                u, v = struct.unpack_from('<ff', binc, p)
                su, sv = u * sx, v * sy
                nu = cr * su + sr * sv + ox
                nv = -sr * su + cr * sv + oy
                struct.pack_into('<ff', binc, p, nu, nv)
            n_mod += 1
    # strip extension references everywhere
    for m in mats:
        for key in ('normalTexture', 'occlusionTexture', 'emissiveTexture'):
            _strip_ext(m.get(key))
        pbr = m.get('pbrMetallicRoughness')
        if pbr:
            _strip_ext(pbr.get('baseColorTexture'))
            _strip_ext(pbr.get('metallicRoughnessTexture'))
        _strip_ext(m)
        # The needle cards (twig material) must alpha-test: uncut they draw as huge opaque planes
        # (a golden ceiling over the clearing). Cut at a low threshold so the needle sprigs stay dense.
        if m.get('name', '').endswith('_twig') or m.get('alphaMode') in ('MASK', 'BLEND'):
            m['alphaMode'] = 'MASK'
            m['alphaCutoff'] = 0.18
            m['doubleSided'] = True
        elif 'alphaMode' in m:
            m.pop('alphaMode', None)
            m.pop('alphaCutoff', None)
        # material-level extensions not required by the loader either; keep specular/ior out
        if 'extensions' in m:
            m['extensions'].pop('KHR_materials_specular', None)
            m['extensions'].pop('KHR_materials_ior', None)
            if not m['extensions']:
                m.pop('extensions')
    for key in ('extensionsUsed', 'extensionsRequired'):
        if key in j:
            j[key] = [e for e in j[key] if e not in ('KHR_texture_transform', 'KHR_materials_specular', 'KHR_materials_ior')]
            if not j[key]:
                j.pop(key)
    jchunk[1] = bytearray(json.dumps(j, separators=(',', ':')).encode('utf-8'))
    while len(jchunk[1]) % 4:
        jchunk[1].append(0x20)
    while len(binc) % 4:
        binc.append(0)
    bchunk[1] = binc
    out = bytearray()
    out += struct.pack('<III', GLB_MAGIC, 2, 12 + sum(8 + len(c[1]) for c in chunks))
    for ctype, cdata in chunks:
        out += struct.pack('<II', len(cdata), ctype)
        out += cdata
    open(glb_path, 'wb').write(bytes(out))
    return n_mod


def fix_all():
    for suffix in ('a', 'b', 'c'):
        glb = os.path.join(PACKS, 'zzzz_hemlock_fir_' + suffix, 'hemlock_fir_' + suffix + '.glb')
        if os.path.exists(glb):
            n = bake_texture_transforms(glb)
            print('baked texture transforms', suffix, 'accessors', n, os.path.getsize(glb) // 1024, 'KB')


if __name__ == '__main__' and '--fix-only' in sys.argv:
    fix_all()
    sys.exit(0)

import bpy  # noqa: E402
from mathutils import Vector  # noqa: E402

bpy.ops.wm.open_mainfile(filepath='D:/ASSETS/_extracted/fir_tree/fir_tree_01_4k.blend')
scene = bpy.context.scene
summary = json.load(open(MANIFEST))

# cap textures to 1024
for im in bpy.data.images:
    try:
        if im.size[0] > 1024 or im.size[1] > 1024:
            im.scale(min(im.size[0], 1024), min(im.size[1], 1024))
    except Exception as e:
        print('image scale skip', im.name, e)

# needle cards (twig material) carry alpha: export them as alphaMode MASK (PNG with alpha)
twig_mat = bpy.data.materials.get('fir_tree_01_twig')
if twig_mat is not None:
    try:
        twig_mat.blend_method = 'CLIP'
        twig_mat.alpha_threshold = 0.4
    except Exception as e:
        print('twig alpha setup skip', e)

for suffix in ('a', 'b', 'c'):
    # Poly Haven ships LOD0 (4.1M tris of twig cards), LOD1 and LOD2. Decimating LOD0 destroys the
    # twig cards (tree turns into bare sticks), so export the authored LOD1 mesh directly.
    src = bpy.data.objects.get('fir_tree_01_%s_LOD1' % suffix)
    if src is None:
        print('missing tree', suffix)
        continue
    c = src.copy()
    c.data = src.data.copy()
    # Blender 5 stores UVs as a generic corner attribute; re-register it as the active UV map so
    # the glTF exporter writes TEXCOORD_0 for every primitive that has UVs.
    try:
        if not c.data.uv_layers and 'UVMap' in c.data.attributes:
            c.data.uv_layers.new(name='UVMap')
    except Exception as e:
        print('uv layer setup skip', suffix, e)
    scene.collection.objects.link(c)
    c.location = (0.0, 0.0, 0.0)
    c.rotation_mode = 'XYZ'
    c.rotation_euler = (0.0, 0.0, 0.0)
    c.scale = (1.0, 1.0, 1.0)
    # strip modifiers (LOD / geometry nodes); LOD1 meshes are already budgeted (~70-180k tris)
    c.modifiers.clear()
    src_tris = sum(len(p.vertices) - 2 for p in c.data.polygons)
    if src_tris > 200000:
        mod = c.modifiers.new('decimate_export', 'DECIMATE')
        mod.ratio = 180000.0 / float(src_tris)
    print('fir', suffix, 'source tris', src_tris)
    bpy.context.view_layer.update()
    mn = Vector((1e9, 1e9, 1e9))
    mx = Vector((-1e9, -1e9, -1e9))
    for v in c.data.vertices:
        w = c.matrix_world @ v.co
        for i in range(3):
            mn[i] = min(mn[i], w[i])
            mx[i] = max(mx[i], w[i])
    dims = [round(mx.x - mn.x, 2), round(mx.y - mn.y, 2), round(mx.z - mn.z, 2)]
    folder = 'zzzz_hemlock_fir_' + suffix
    os.makedirs(os.path.join(PACKS, folder), exist_ok=True)
    glb = os.path.join(PACKS, folder, 'hemlock_fir_' + suffix + '.glb')
    bpy.ops.object.select_all(action='DESELECT')
    c.select_set(True)
    bpy.context.view_layer.objects.active = c
    bpy.ops.export_scene.gltf(filepath=glb, export_format='GLB', use_selection=True,
                              export_apply=True, export_yup=True, export_image_format='AUTO',
                              export_materials='EXPORT',
                              export_animations=False, export_skins=False)
    n = bake_texture_transforms(glb)
    print('baked texture transforms', suffix, 'accessors', n)
    meta = {
        'colliderType': 'box', 'mass': 0.0, 'friction': 0.7, 'restitution': 0.02,
        'destructible': False, 'snapGridMeters': 1.0, 'supportTag': 'foliage',
        'breakStageAssetId': '', 'maxTriangles': 200000,
        'material': {'porosity': 0.3, 'pomScaleOverride': -1.0, 'isFoliageOrFabric': True},
        'source': 'D:/ASSETS/fir_tree_01_4k.blend.zip (Poly Haven fir_tree_01, CC0)',
    }
    json.dump(meta, open(os.path.join(PACKS, folder, folder + '.meta.json'), 'w'), indent=2)
    summary[folder] = {'glb': glb, 'dims': dims, 'minz': round(mn.z, 2),
                       'size_mb': round(os.path.getsize(glb) / 1e6, 2)}
    print('FIR', suffix, 'dims', dims, 'minz', round(mn.z, 2), summary[folder]['size_mb'], 'MB')
    bpy.data.objects.remove(c, do_unlink=True)

json.dump(summary, open(MANIFEST, 'w'), indent=1)
print('DONE firs')
