"""Package the Unreal-exported Hemlock Forest GLBs (D:/ASSETS/_extracted/hemlock_export/glb) as
engine packs under assets_src/packs/zzzz_ue_<name>/ and write build/tests/hemlock_ue_assets.json.

The Unreal GLTF exporter writes KHR_texture_transform / KHR_materials_specular / KHR_materials_ior
(optional, not required). vk_triangle's fastgltf parser runs with Extensions::None, so fold any
texture transform into TEXCOORD data and strip the extension blocks (same as build_hemlock_firs).

Run: python tools/pack_hemlock_ue.py
"""
import json
import math
import os
import shutil
import struct

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = 'D:/ASSETS/_extracted/hemlock_export/glb'
PACKS = os.path.join(ROOT, 'assets_src', 'packs')
MANIFEST = os.path.join(ROOT, 'build', 'tests', 'hemlock_ue_assets.json')

# meshes used by the scene (Mountain / GroundPiece_01 are UE landscape meshes replaced by our terrain)
USED = [
    'SM_Hemlock_Forest_1a', 'SM_Hemlock_Forest_2a', 'SM_Hemlock_Forest_3a',
    'SM_Hemlock_Field_1a', 'SM_Hemlock_Field_1b', 'SM_Hemlock_Field_2a',
    'SM_Hemlock_Sapling_1a', 'SM_Hemlock_Sapling_1b', 'SM_Hemlock_Sapling_2a',
    'SM_Hemlock_Seedling_1a', 'SM_Hemlock_Seedling_1b',
    'SM_Log_LOD0', 'SM_Log_Mossy_LOD0', 'SM_Log_LOD1', 'SM_Log_Mossy_LOD1',
    'SM_Rock_01', 'SM_Rock_02', 'SM_Rock_03', 'SM_Rock_04', 'SM_Rock_05', 'SM_Rock_06', 'SM_Rock_07',
    'SM_Rockbulk1_LOD0',
    'SM_Fern_1a', 'SM_Fern_1a_Cluster1', 'SM_Grass', 'SM_TallDryGrass', 'SM_Nettle', 'SM_Clovers',
    'SM_Dandelion', 'SM_Poppy', 'SM_EldenPlant_01', 'SM_EldenPlant_02', 'SM_PlantCover_01',
    'SM_Vibirnum', 'SM_VioletDead', 'SM_WaterLily', 'SM_PinesNeedles', 'SM_Road',
]
FOLIAGE = ('Hemlock_Atlas', 'Fern', 'Grass', 'Nettle', 'Clovers', 'Dandelion', 'Poppy', 'EldenPlant',
           'PlantCover', 'Vibirnum', 'VioletDead', 'WaterLily', 'Leaves')


def tex_transform(mat):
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


def strip_ext(obj):
    if not isinstance(obj, dict):
        return
    if 'extensions' in obj:
        obj['extensions'].pop('KHR_texture_transform', None)
        if not obj['extensions']:
            obj.pop('extensions')


def process_glb(src, dst):
    data = open(src, 'rb').read()
    magic, ver, total = struct.unpack_from('<III', data, 0)
    off = 12
    chunks = []
    while off < total:
        clen, ctype = struct.unpack_from('<II', data, off)
        chunks.append([ctype, bytearray(data[off + 8:off + 8 + clen])])
        off += 8 + clen
    jchunk = next(c for c in chunks if c[0] == 0x4E4F534A)
    bchunk = next(c for c in chunks if c[0] == 0x004E4942)
    j = json.loads(bytes(jchunk[1]).decode('utf-8'))
    binc = bchunk[1]
    accessors = j.get('accessors', [])
    views = j.get('bufferViews', [])
    mats = j.get('materials', [])
    acc_xf = {}
    for mesh in j.get('meshes', []):
        for prim in mesh.get('primitives', []):
            mi = prim.get('material')
            xf = tex_transform(mats[mi]) if mi is not None and mi < len(mats) else None
            if xf is None:
                continue
            (ox, oy), (sx, sy), rot = xf
            ai = (prim.get('attributes') or {}).get('TEXCOORD_0')
            if ai is None or ai in acc_xf:
                continue
            acc = accessors[ai]
            if acc.get('componentType') != 5126 or acc.get('type') != 'VEC2' or acc.get('sparse'):
                continue
            acc_xf[ai] = xf
            bv = views[acc['bufferView']]
            stride = bv.get('byteStride') or 8
            base = bv.get('byteOffset', 0) + acc.get('byteOffset', 0)
            cr, sr = math.cos(rot), math.sin(rot)
            for i in range(acc['count']):
                p = base + i * stride
                u, v = struct.unpack_from('<ff', binc, p)
                su, sv = u * sx, v * sy
                struct.pack_into('<ff', binc, p, cr * su + sr * sv + ox, -sr * su + cr * sv + oy)
    for m in mats:
        for key in ('normalTexture', 'occlusionTexture', 'emissiveTexture'):
            strip_ext(m.get(key))
        pbr = m.get('pbrMetallicRoughness') or {}
        strip_ext(pbr.get('baseColorTexture'))
        strip_ext(pbr.get('metallicRoughnessTexture'))
        strip_ext(m)
        if 'extensions' in m:
            m['extensions'].pop('KHR_materials_specular', None)
            m['extensions'].pop('KHR_materials_ior', None)
            if not m['extensions']:
                m.pop('extensions')
    for key in ('extensionsUsed', 'extensionsRequired'):
        if key in j:
            j[key] = [e for e in j[key] if not e.startswith('KHR_texture_transform')
                      and not e.startswith('KHR_materials_specular') and not e.startswith('KHR_materials_ior')]
            if not j[key]:
                j.pop(key)
    # bounds: world-space AABB in glTF coordinates (Y up, metres), transforming POSITION min/max by node matrices
    def node_xf(idx):
        n = j['nodes'][idx]
        if 'matrix' in n:
            m = n['matrix']
            return [[m[c * 4 + r] for c in range(4)] for r in range(4)]
        t = n.get('translation', [0, 0, 0])
        q = n.get('rotation', [0, 0, 0, 1])
        s = n.get('scale', [1, 1, 1])
        x, y, z, w = q
        r = [[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
             [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
             [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]]
        m = [[r[i][k] * s[k] for k in range(3)] + [t[i]] for i in range(3)]
        m.append([0, 0, 0, 1])
        return m

    def mul(a, b):
        return [[sum(a[i][k] * b[k][j] for k in range(4)) for j in range(4)] for i in range(4)]

    mn = [1e9, 1e9, 1e9]
    mx = [-1e9, -1e9, -1e9]
    tris = 0

    def visit(ni, parent):
        nonlocal tris
        nonlocal mn, mx
        world = mul(parent, node_xf(ni))
        n = j['nodes'][ni]
        if 'mesh' in n:
            for prim in j['meshes'][n['mesh']]['primitives']:
                pa = accessors[prim['attributes']['POSITION']]
                if 'indices' in prim:
                    tris += accessors[prim['indices']]['count'] // 3
                amin, amax = pa.get('min'), pa.get('max')
                if amin and amax:
                    for cx in (amin[0], amax[0]):
                        for cy in (amin[1], amax[1]):
                            for cz in (amin[2], amax[2]):
                                p = [world[i][0] * cx + world[i][1] * cy + world[i][2] * cz + world[i][3] for i in range(3)]
                                for i in range(3):
                                    mn[i] = min(mn[i], p[i])
                                    mx[i] = max(mx[i], p[i])
        for c in n.get('children', []):
            visit(c, world)

    ident = [[1, 0, 0, 0], [0, 1, 0, 0], [0, 0, 1, 0], [0, 0, 0, 1]]
    for ni in j['scenes'][j.get('scene', 0)]['nodes']:
        visit(ni, ident)
    jchunk[1] = bytearray(json.dumps(j, separators=(',', ':')).encode('utf-8'))
    while len(jchunk[1]) % 4:
        jchunk[1].append(0x20)
    while len(binc) % 4:
        binc.append(0)
    out = bytearray(struct.pack('<III', magic, 2, 12 + sum(8 + len(c[1]) for c in chunks)))
    for ctype, cdata in chunks:
        out += struct.pack('<II', len(cdata), ctype)
        out += cdata
    open(dst, 'wb').write(bytes(out))
    dims = [mx[i] - mn[i] for i in range(3)]
    return dims, mn, mx, tris


def main():
    summary = {}
    for name in USED:
        src = os.path.join(SRC, name + '.glb')
        if not os.path.exists(src):
            print('missing', name)
            continue
        folder = 'zzzz_ue_' + name.lower()
        os.makedirs(os.path.join(PACKS, folder), exist_ok=True)
        dst = os.path.join(PACKS, folder, name.lower() + '.glb')
        dims, mn, mx, tris = process_glb(src, dst)
        js = json.load(open(os.path.join(SRC, name + '.glb'), 'rb').__class__ and open(os.path.join(SRC, name + '.glb'), 'rb')) if False else None
        # meta: foliage cards get a box collider + foliage tag; solid meshes are static structure/props
        is_fol = any(k in name for k in ('Hemlock', 'Fern', 'Grass', 'Nettle', 'Clovers', 'Dandelion', 'Poppy',
                                         'EldenPlant', 'PlantCover', 'Vibirnum', 'VioletDead', 'WaterLily', 'PinesNeedles'))
        is_tree = 'Hemlock' in name
        meta = {
            'colliderType': 'box' if is_fol else 'convex',
            'mass': 0.0,
            'friction': 0.7, 'restitution': 0.02, 'destructible': False,
            'snapGridMeters': 1.0,
            'supportTag': 'foliage' if is_fol else ('structure' if is_tree else 'prop'),
            'breakStageAssetId': '', 'maxTriangles': 400000,
            'material': {'porosity': 0.3, 'pomScaleOverride': -1.0, 'isFoliageOrFabric': bool(is_fol)},
            'source': 'D:/ASSETS/HemlockForest_5.3_zip.zip (Unreal 5.8 GLTF export, see tools/ue_export_hemlock.py)',
        }
        json.dump(meta, open(os.path.join(PACKS, folder, folder + '.meta.json'), 'w'), indent=2)
        summary[folder] = {'glb': os.path.relpath(dst, ROOT).replace('\\', '/'), 'dims': [round(v, 3) for v in dims],
                           'min': [round(v, 3) for v in mn], 'max': [round(v, 3) for v in mx],
                           'tris': tris, 'size_mb': round(os.path.getsize(dst) / 1e6, 2)}
        print('UE PACK %-28s dims %s tris=%d %.1f MB' % (folder, summary[folder]['dims'], tris, summary[folder]['size_mb']))
    json.dump(summary, open(MANIFEST, 'w'), indent=1)
    print('wrote', MANIFEST, len(summary))


if __name__ == '__main__':
    main()
