"""Extract the pointed-arch gate opening profile (world coords) from the castle keep GLB.

Writes build/tests/castle_gate_arch.json: {"y0": ground, "rows": [[y, x_left, x_right], ...]}
where x_left/x_right are the opening extents at height y measured on the gatehouse facade.
"""
import json
import struct

import numpy as np
from PIL import Image, ImageDraw

P = 'build/tests/castle_keep_original.glb'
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
X0, X1, Y0, Y1 = -2.6, 2.6, 21.2, 24.4
W, H = 1040, 640
img = Image.new('L', (W, H), 0)
dr = ImageDraw.Draw(img)
sx = W / (X1 - X0)
sy = H / (Y1 - Y0)
for prim in j['meshes'][0]['primitives']:
    pos = acc(prim['attributes']['POSITION']).astype(np.float64) * S + T
    idx = acc(prim['indices']).astype(np.int64).reshape(-1, 3)
    wx = pos[:, 0] * SCALE
    wy = PAD_Y + pos[:, 1] * SCALE
    wz = PAD_Z + (pos[:, 2] + 30.861) * SCALE
    w = np.stack([wx, wy, wz], axis=1)
    sel = (w[:, 0] > -3) & (w[:, 0] < 3) & (w[:, 1] > 21) & (w[:, 1] < 25) & (w[:, 2] > -62.0) & (w[:, 2] < -60.0)
    if not sel.any():
        continue
    idx = idx[sel[idx[:, 0]] | sel[idx[:, 1]] | sel[idx[:, 2]]]
    for a, b, c in idx:
        if not (sel[a] and sel[b] and sel[c]):
            continue
        tri = w[[a, b, c]]
        pts = [((p[0] - X0) * sx, (H - 1) - (p[1] - Y0) * sy) for p in tri]
        dr.polygon(pts, fill=255)
a = np.array(img)
rows = []
for r in range(H):
    y = Y0 + (H - 1 - r + 0.5) / sy
    if y < 21.45 or y > 24.1:
        continue
    cols = np.nonzero(a[r] == 0)[0]
    # restrict to the central arch region x -1.9..1.9
    xs = X0 + (cols + 0.5) / sx
    xs = xs[(xs > -1.9) & (xs < 1.9)]
    if len(xs) == 0:
        continue
    # take the run touching the center x=0
    xs.sort()
    # find extent of the contiguous open interval containing 0 (or the nearest to 0)
    runs = []
    start = xs[0]
    prev = xs[0]
    for v in xs[1:]:
        if v - prev > 0.02:
            runs.append((start, prev))
            start = v
        prev = v
    runs.append((start, prev))
    best = min(runs, key=lambda ab: 0.0 if ab[0] <= 0.0 <= ab[1] else min(abs(ab[0]), abs(ab[1])))
    rows.append([round(float(y), 3), round(float(best[0]), 3), round(float(best[1]), 3)])
out = {'y0': 21.5, 'rows': rows}
json.dump(out, open('build/tests/castle_gate_arch.json', 'w'), indent=0)
print('rows', len(rows))
for r in rows[::max(1, len(rows) // 30)]:
    print('y=%.3f  x %.3f..%.3f  width %.3f' % (r[0], r[1], r[2], r[2] - r[1]))
img.save('build/tests/gate_arch_mask.png')
