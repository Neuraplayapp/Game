"""Split the original Classic Great Hall twin door leaves out of the hall GLB.

The hall is a single 400k-tri mesh, so the doors baked into it could not hinge.
This tool extracts the two original door leaves (material "Old wood", boxes in
hall-local coordinates) into two standalone GLBs and removes those triangles
from the hall GLB (doorway open behind the hinged leaves). It then adds the two
leaf assets to projects/templates/great_hall.scene.json at the exact world
positions the original leaves occupied, keeping the hall placement untouched.

Run: python tools/split_great_hall_doors.py
"""
import json
import os
import shutil
import struct

import numpy as np

HALL = 'assets_src/packs/zzzz_classic_great_hall/classic_great_hall.glb'
BACKUP = 'build/tests/template_backup/classic_great_hall.glb.orig'
TEMPLATE = 'projects/templates/great_hall.scene.json'
HALL_INSTANCE_Y = 20.76
DOOR_ID_L = 8125
DOOR_ID_R = 8126
DOORS = [
    ('zzzz_great_hall_door_l', 'great_hall_door_l', DOOR_ID_L,
     ((-14.97, 3.32, -16.57), (-13.62, 6.86, -16.43))),
    ('zzzz_great_hall_door_r', 'great_hall_door_r', DOOR_ID_R,
     ((-13.38, 3.32, -16.57), (-12.03, 6.86, -16.43))),
]
DOOR_MATERIAL = 'Old wood'

COMP = {5120: ('i1', 1), 5121: ('u1', 1), 5122: ('i2', 2), 5123: ('u2', 2), 5125: ('u4', 4), 5126: ('f4', 4)}
NC = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4}


def read_glb(path):
    with open(path, 'rb') as f:
        data = f.read()
    magic, ver, length = struct.unpack_from('<4sII', data, 0)
    assert magic == b'glTF', 'not a GLB: ' + path
    off = 12
    js = None
    bn = b''
    while off < length:
        clen, ctype = struct.unpack_from('<I4s', data, off)
        off += 8
        chunk = data[off:off + clen]
        off += clen
        if ctype == b'JSON':
            js = json.loads(chunk)
        elif ctype == b'BIN\x00':
            bn = chunk
    return js, bn


def read_acc(js, bn, i):
    a = js['accessors'][i]
    bv = js['bufferViews'][a['bufferView']]
    dt, sz = COMP[a['componentType']]
    n = NC[a['type']]
    off = bv.get('byteOffset', 0) + a.get('byteOffset', 0)
    stride = bv.get('byteStride') or sz * n
    if stride == sz * n:
        return np.frombuffer(bn, dtype=dt, count=a['count'] * n, offset=off).reshape(a['count'], n).copy()
    out = np.zeros((a['count'], n), dtype=dt)
    for k in range(a['count']):
        out[k] = np.frombuffer(bn, dtype=dt, count=n, offset=off + k * stride)
    return out


class Builder:
    def __init__(self):
        self.buf = bytearray()
        self.bvs = []
        self.accs = []
        self.views = {}  # (id of numpy slice source) -> not used

    def add_view(self, data, target=None):
        while len(self.buf) % 4:
            self.buf.append(0)
        off = len(self.buf)
        self.buf += data
        bv = {'buffer': 0, 'byteOffset': off, 'byteLength': len(data)}
        if target:
            bv['target'] = target
        self.bvs.append(bv)
        return len(self.bvs) - 1

    def add_acc(self, arr, dtype, typ, minmax=False, target=None):
        a = np.ascontiguousarray(arr, dtype=dtype)
        bv = self.add_view(a.tobytes(), target)
        acc = {'bufferView': bv, 'componentType': {'f4': 5126, 'u2': 5123, 'u4': 5125}[dtype],
               'count': len(a), 'type': typ}
        if minmax:
            acc['min'] = [float(x) for x in a.min(0)]
            acc['max'] = [float(x) for x in a.max(0)]
        self.accs.append(acc)
        return len(self.accs) - 1


def write_glb(json_obj, buf, path):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    js = json.dumps(json_obj, separators=(',', ':')).encode('utf-8')
    while len(js) % 4:
        js += b' '
    bn = bytes(buf)
    while len(bn) % 4:
        bn += b'\x00'
    total = 12 + 8 + len(js) + 8 + len(bn)
    with open(path, 'wb') as f:
        f.write(struct.pack('<4sII', b'glTF', 2, total))
        f.write(struct.pack('<I4s', len(js), b'JSON'))
        f.write(js)
        f.write(struct.pack('<I4s', len(bn), b'BIN\x00'))
        f.write(bn)


def export_glb(src_js, src_bn, prim_list, node_name, out_path):
    """prim_list: list of dicts {attrs: {name: np array}, indices: (m,3) np, material: src index}."""
    b = Builder()
    new_images, new_textures, new_samplers, new_materials = [], [], [], []
    image_cache, tex_cache, sampler_cache, mat_cache = {}, {}, {}, {}

    def map_tex(ti):
        if ti in tex_cache:
            return tex_cache[ti]
        t = dict(src_js['textures'][ti])
        src_img = t.get('source')
        if src_img is not None:
            if src_img not in image_cache:
                im = src_js['images'][src_img]
                bv = src_js['bufferViews'][im['bufferView']]
                raw = src_bn[bv.get('byteOffset', 0):bv.get('byteOffset', 0) + bv['byteLength']]
                nv = b.add_view(raw)
                new_images.append({'bufferView': nv, 'mimeType': im.get('mimeType', 'image/png'),
                                   'name': im.get('name', 'img')})
                image_cache[src_img] = len(new_images) - 1
            t['source'] = image_cache[src_img]
        if 'sampler' in t:
            si = t['sampler']
            if si not in sampler_cache:
                sampler_cache[si] = len(new_samplers)
                new_samplers.append(src_js['samplers'][si])
            t['sampler'] = sampler_cache[si]
        new_textures.append(t)
        tex_cache[ti] = len(new_textures) - 1
        return tex_cache[ti]

    def remap(o):
        if isinstance(o, dict):
            r = {}
            for k, v in o.items():
                if k == 'index' and isinstance(v, int):
                    r[k] = map_tex(v)
                else:
                    r[k] = remap(v)
            return r
        if isinstance(o, list):
            return [remap(x) for x in o]
        return o

    def map_mat(mi):
        if mi in mat_cache:
            return mat_cache[mi]
        new_materials.append(remap(json.loads(json.dumps(src_js['materials'][mi]))))
        mat_cache[mi] = len(new_materials) - 1
        return mat_cache[mi]

    prims_out = []
    for pr in prim_list:
        attrs = {}
        for name, arr in pr['attrs'].items():
            if name == 'POSITION':
                attrs[name] = b.add_acc(arr, 'f4', 'VEC3', minmax=True)
            elif name == 'NORMAL':
                attrs[name] = b.add_acc(arr, 'f4', 'VEC3')
            elif name.startswith('TEXCOORD'):
                attrs[name] = b.add_acc(arr, 'f4', 'VEC2')
            else:
                raise RuntimeError('unsupported attribute ' + name)
        idx = pr['indices'].reshape(-1, 3)
        nverts = len(next(iter(pr['attrs'].values())))
        dtype = 'u2' if nverts < 65536 else 'u4'
        ia = b.add_acc(idx.astype(dtype).ravel(), dtype, 'SCALAR', target=34963)
        po = {'attributes': attrs, 'indices': ia, 'mode': 4}
        if pr['material'] is not None:
            po['material'] = map_mat(pr['material'])
        prims_out.append(po)

    js = {
        'asset': {'generator': 'split_great_hall_doors.py', 'version': '2.0'},
        'scene': 0,
        'scenes': [{'name': 'Scene', 'nodes': [0]}],
        'nodes': [{'name': node_name, 'mesh': 0}],
        'meshes': [{'name': node_name, 'primitives': prims_out}],
        'materials': new_materials,
        'textures': new_textures,
        'images': new_images,
        'samplers': new_samplers,
        'accessors': b.accs,
        'bufferViews': b.bvs,
        'buffers': [{'byteLength': len(b.buf)}],
    }
    ext = src_js.get('extensionsUsed')
    if ext:
        js['extensionsUsed'] = ext
    write_glb(js, b.buf, out_path)
    return js


def compact(pos, nrm, uv, tris):
    """tris: (m,3) global vertex indices -> compacted arrays + local indices."""
    used = np.unique(tris.ravel())
    remap = -np.ones(len(pos), dtype=np.int64)
    remap[used] = np.arange(len(used))
    return pos[used], nrm[used], uv[used], remap[tris]


def main():
    os.makedirs(os.path.dirname(BACKUP), exist_ok=True)
    if not os.path.exists(BACKUP):
        shutil.copyfile(HALL, BACKUP)
        print('[split] backed up original hall ->', BACKUP)
    js, bn = read_glb(BACKUP)
    prims = js['meshes'][0]['primitives']
    data = []
    for pi, pr in enumerate(prims):
        pos = read_acc(js, bn, pr['attributes']['POSITION']).astype(np.float32)
        nrm = read_acc(js, bn, pr['attributes']['NORMAL']).astype(np.float32)
        uv = read_acc(js, bn, pr['attributes']['TEXCOORD_0']).astype(np.float32)
        idx = read_acc(js, bn, pr['indices']).ravel().astype(np.int64).reshape(-1, 3)
        mat = pr.get('material')
        mname = js['materials'][mat]['name'] if mat is not None else '(none)'
        data.append({'pos': pos, 'nrm': nrm, 'uv': uv, 'idx': idx, 'mat': mat, 'mname': mname})

    allpos = np.concatenate([d['pos'] for d in data])
    bmin = allpos.min(0)
    bmax = allpos.max(0)
    centre = (bmin + bmax) * 0.5
    world_off = np.array([0.0, HALL_INSTANCE_Y, 0.0]) - centre
    print('[split] hall bounds', np.round(bmin, 3), np.round(bmax, 3), 'recentre', np.round(centre, 3),
          'world offset', np.round(world_off, 3))

    wood = [d for d in data if d['mname'] == DOOR_MATERIAL]
    assert len(wood) == 1, 'expected one Old wood primitive'
    w = wood[0]

    def leaf_mask(d):
        """Triangles of primitive d that belong to the two door leaves."""
        t = d['pos'][d['idx']]
        if d is w:
            m = np.zeros(len(t), dtype=bool)
            for folder, glbname, aid, (lo, hi) in DOORS:
                m |= np.all((t >= np.array(lo)) & (t <= np.array(hi)), axis=(1, 2))
            return m
        # other materials (handles, edge trim) only when inside a leaf box on the door plane
        m = np.zeros(len(t), dtype=bool)
        for folder, glbname, aid, (lo, hi) in DOORS:
            m |= np.all((t >= np.array(lo)) & (t <= np.array(hi)), axis=(1, 2))
        return m & (np.abs(t.mean(1)[:, 2] + 16.5) < 0.1) & (t[:, :, 1].min(1) > 3.3) & (t[:, :, 1].max(1) < 6.86)

    removed_masks = {}
    summary = []
    for folder, glbname, aid, (lo, hi) in DOORS:
        lo = np.array(lo)
        hi = np.array(hi)
        inside = np.all((w['pos'][w['idx']] >= lo) & (w['pos'][w['idx']] <= hi), axis=(1, 2))
        ct = w['pos'][w['idx'][inside]]
        plist = []
        extra = []
        for d in data:
            lm = leaf_mask(d)
            for folder2, glbname2, aid2, (lo2, hi2) in DOORS:
                if folder2 == folder:
                    box_m = np.all((d['pos'][d['idx']] >= np.array(lo2)) & (d['pos'][d['idx']] <= np.array(hi2)), axis=(1, 2))
                    sel = lm & box_m
                    removed_masks.setdefault(id(d), np.zeros(len(d['idx']), dtype=bool))
                    removed_masks[id(d)] |= sel
                    if sel.sum() > 0:
                        p2, n2, u2, i2 = compact(d['pos'], d['nrm'], d['uv'], d['idx'][sel])
                        plist.append({'attrs': {'POSITION': p2, 'NORMAL': n2, 'TEXCOORD_0': u2}, 'indices': i2,
                                      'material': d['mat']})
                        if d is not w:
                            extra.append((d['mname'], int(sel.sum())))
        outdir = 'assets_src/packs/' + folder
        export_glb(js, bn, plist, folder, outdir + '/' + glbname + '.glb')
        meta = {
            'colliderType': 'box', 'mass': 0.0, 'friction': 0.55, 'restitution': 0.02,
            'destructible': False, 'snapGridMeters': 1.0, 'supportTag': 'door',
            'breakStageAssetId': '', 'maxTriangles': 20000,
            'material': {'porosity': 0.25, 'pomScaleOverride': -1.0, 'isFoliageOrFabric': False},
            'source': 'split from assets_src/packs/zzzz_classic_great_hall/classic_great_hall.glb (Old wood leaves)',
        }
        with open(outdir + '/' + folder + '.meta.json', 'w') as f:
            json.dump(meta, f, indent=2)
        mn = ct.reshape(-1, 3).min(0)
        mx = ct.reshape(-1, 3).max(0)
        wc = (mn + mx) * 0.5 + world_off
        summary.append({'folder': folder, 'aid': aid, 'tris': int(inside.sum()), 'min': mn.tolist(), 'max': mx.tolist(),
                        'world': wc.tolist(), 'glb': outdir + '/' + glbname + '.glb', 'meta': outdir + '/' + folder + '.meta.json',
                        'extra': extra})
        print('[split] %s: %d old-wood tris + %s, local bbox %s..%s -> world centre %s' % (
            glbname, int(inside.sum()), extra, np.round(mn, 3), np.round(mx, 3), np.round(wc, 3)))

    # hall without the leaves
    hall_prims = []
    removed = 0
    for d in data:
        keep = ~removed_masks.get(id(d), np.zeros(len(d['idx']), dtype=bool))
        removed += int((~keep).sum())
        p, n, u, i = compact(d['pos'], d['nrm'], d['uv'], d['idx'][keep])
        hall_prims.append({'attrs': {'POSITION': p, 'NORMAL': n, 'TEXCOORD_0': u}, 'indices': i, 'material': d['mat']})
    export_glb(js, bn, hall_prims, 'classic_great_hall', HALL)
    print('[split] hall rewritten without %d door-leaf tris -> %s (%.1f MB)' % (removed, HALL, os.path.getsize(HALL) / 1e6))

    # template update
    t = json.load(open(TEMPLATE))
    t['customAssets'] = [c for c in t['customAssets'] if c['assetId'] not in (DOOR_ID_L, DOOR_ID_R)]
    t['instances'] = [i for i in t['instances'] if i['assetId'] not in (DOOR_ID_L, DOOR_ID_R)]
    for s in summary:
        t['customAssets'].append({'assetId': s['aid'], 'sourcePath': s['glb'], 'metaPath': s['meta'], 'unitScale': 1.0})
        x, y, z = s['world']
        t['instances'].append({
            'id': str(s['aid']), 'assetId': s['aid'],
            'transform': [1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0,
                          round(x, 4), round(y, 4), round(z, 4), 1.0],
            'anchored': True, 'materialOverrideId': -1,
            'physicsState': {'linearVelocity': [0, 0, 0], 'angularVelocity': [0, 0, 0], 'sleeping': True, 'awake': False},
        })
    with open(TEMPLATE, 'w') as f:
        json.dump(t, f, indent=2)
    print('[split] template updated:', TEMPLATE, 'instances', [i['id'] for i in t['instances']])


if __name__ == '__main__':
    main()
