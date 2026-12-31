import json
import math
import struct

b = open('assets_src/packs/zzzz_castle_keep/castle_keep.glb', 'rb').read()
l = struct.unpack_from('<I', b, 12)[0]
j = json.loads(b[20:20 + l])
bin_off = 20 + l + 8
CT = {5120: ('b', 1), 5121: ('B', 1), 5122: ('h', 2), 5123: ('H', 2), 5125: ('I', 4), 5126: ('f', 4)}
NC = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4}


def read_acc(i):
    a = j['accessors'][i]
    bv = j['bufferViews'][a['bufferView']]
    fmt, sz = CT[a['componentType']]
    nc = NC[a['type']]
    stride = bv.get('byteStride', sz * nc)
    base = bin_off + bv.get('byteOffset', 0) + a.get('byteOffset', 0)
    return [struct.unpack_from('<' + fmt * nc, b, base + k * stride) for k in range(a['count'])]


allpos = []
for mesh in j['meshes']:
    for prim in mesh['primitives']:
        allpos.extend(read_acc(prim['attributes']['POSITION']))
mn = [min(p[i] for p in allpos) for i in range(3)]
mx = [max(p[i] for p in allpos) for i in range(3)]
cen = [(mn[i] + mx[i]) * 0.5 for i in range(3)]
print('GLB bounds', [round(v, 2) for v in mn], [round(v, 2) for v in mx], 'center', [round(v, 2) for v in cen])
for mi, m in enumerate(j['materials']):
    if m['name'] not in ('Castle Wall', 'Rock'):
        continue
    tot = zero = tt = tz = 0
    sample = []
    for mesh in j['meshes']:
        for prim in mesh['primitives']:
            if prim.get('material') != mi:
                continue
            pos = read_acc(prim['attributes']['POSITION'])
            nrm = read_acc(prim['attributes']['NORMAL'])
            for p, n in zip(pos, nrm):
                e = (p[0] - cen[0], p[1] - cen[1], p[2] - cen[2])
                nl = math.sqrt(n[0] ** 2 + n[1] ** 2 + n[2] ** 2)
                tot += 1
                if nl < 0.5:
                    zero += 1
                r = math.hypot(e[0] + 18.0, e[2] - 10.865)
                if 3.0 < r < 3.8 and 0.5 < e[1] < 9.0:
                    tt += 1
                    if nl < 0.5:
                        tz += 1
                    if len(sample) < 8:
                        sample.append((e, n, nl))
    print('MAT', m['name'], 'verts', tot, 'zeroN', zero, '| L-front tower shaft verts', tt, 'zeroN', tz)
    for s in sample:
        print('   e', tuple(round(v, 2) for v in s[0]), 'n', tuple(round(v, 2) for v in s[1]), 'len', round(s[2], 3))
