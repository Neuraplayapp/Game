"""ASCII hole-mask of the gatehouse opening (numpy parse of the keep GLB, world coords)."""
import json
import struct

import numpy as np
from PIL import Image, ImageDraw

P = 'assets_src/packs/zzzz_castle_keep/castle_keep.glb'
d = open(P, 'rb').read()
l, t = struct.unpack_from('<II', d, 12)
j = json.loads(d[20:20 + l])
bin_ = d[20 + l + 8:]


def acc(i):
    a = j['accessors'][i]
    bv = j['bufferViews'][a['bufferView']]
    off = bv.get('byteOffset', 0) + a.get('byteOffset', 0)
    ct = a['componentType']
    n = a['count']
    comps = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4}[a['type']]
    dt = {5126: np.float32, 5123: np.uint16, 5125: np.uint32, 5121: np.uint8}[ct]
    arr = np.frombuffer(bin_, dtype=dt, count=n * comps, offset=off)
    return arr.reshape(n, comps) if comps > 1 else arr


node = j['nodes'][0]
S = np.array(node['scale'], dtype=np.float64)
T = np.array(node['translation'], dtype=np.float64)
SCALE = 0.48
PAD_Y = 21.5
PAD_Z = -80.5
mats = j['materials']
tris = []
for prim in j['meshes'][0]['primitives']:
    mi = prim.get('material', -1)
    pos = acc(prim['attributes']['POSITION']).astype(np.float64) * S + T
    idx = acc(prim['indices']).astype(np.int64).reshape(-1, 3)
    gx = pos[:, 0] * SCALE
    gy = PAD_Y + (pos[:, 1] - 3.1305) * SCALE
    gz = PAD_Z + (pos[:, 2] + 30.861) * SCALE
    w = np.stack([gx, gy, gz], axis=1)
    sel = (w[:, 0] > -6) & (w[:, 0] < 6) & (w[:, 1] > 20) & (w[:, 1] < 29) & (w[:, 2] > -63) & (w[:, 2] < -56)
    if not sel.any():
        continue
    idx = idx[sel[idx[:, 0]] | sel[idx[:, 1]] | sel[idx[:, 2]]]
    for a, b, c in idx:
        if not (sel[a] and sel[b] and sel[c]):
            continue
        tris.append((w[[a, b, c]][:, 2].mean(), mi, w[[a, b, c]]))

# depth-only view from the south: for each screen pixel keep max z (nearest surface)
X0, X1, Y0, Y1 = -3.2, 3.2, 21.4, 27.2
W, H = 64, 58
img = Image.new('I', (W, H), 0)
dr = ImageDraw.Draw(img)
tris.sort(key=lambda tt: tt[0])
for zc, mi, tri in tris:
    pts = [((p[0] - X0) / (X1 - X0) * (W - 1), (H - 1) - (p[1] - Y0) / (Y1 - Y0) * (H - 1)) for p in tri]
    dr.polygon(pts, fill=1000 + int((tri[:, 2].mean() + 70) * 100))
a = np.array(img)
for r in range(H):
    wy = Y1 - (r + 0.5) / H * (Y1 - Y0)
    line = ''
    for c in range(W):
        v = a[r, c]
        if v == 0:
            line += '.'
        else:
            z = (v - 1000) / 100.0 - 70
            line += '#' if z >= -60.8 else ('+' if z >= -61.5 else '-')
    print('%5.2f %s' % (wy, line))
print('cols x from %.2f to %.2f' % (X0, X1))
print('legend: . = no surface  # = facade (z>=-60.8)  + = wall outer..inner  - = deeper (passage/yard)')
