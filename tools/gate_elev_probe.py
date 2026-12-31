"""Front-elevation probe of the castle gatehouse opening from the keep GLB (numpy + PIL)."""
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
# manifest bounds (blender world of the source): x -45.094..45.094, y -16.585..78.307, z ...
BC_Y = (-16.585 + 78.307) * 0.5
mats = j['materials']
cols = {}
palette = [(200, 180, 150), (120, 120, 120), (90, 140, 90), (140, 90, 50), (80, 80, 140),
           (160, 120, 80), (60, 60, 60), (200, 60, 60), (80, 160, 200), (150, 150, 90),
           (100, 60, 120), (220, 180, 60), (60, 120, 120), (180, 100, 140)]
for i, m in enumerate(mats):
    cols[i] = palette[i % len(palette)]

# view window: world x -6..6, world y 21.4..27.6, looking north
X0, X1, Y0, Y1 = -4.5, 4.5, 21.2, 26.6
W = 720
H = int(W * (Y1 - Y0) / (X1 - X0))
ppx = W / (X1 - X0)
img = Image.new('RGB', (W, H), (0, 0, 0))
dr = ImageDraw.Draw(img)

tris = []
for prim in j['meshes'][0]['primitives']:
    mi = prim.get('material', -1)
    pos = acc(prim['attributes']['POSITION']).astype(np.float64) * S + T
    idx = acc(prim['indices']).astype(np.int64).reshape(-1, 3)
    # glTF (Y-up) -> blender source (x, y, z) = (g.x, -g.z, g.y); then engine centring
    gx = pos[:, 0] * SCALE
    gy = PAD_Y + pos[:, 1] * SCALE
    gz = PAD_Z + (pos[:, 2] + 30.861) * SCALE
    w = np.stack([gx, gy, gz], axis=1)
    sel = (w[:, 0] > -8) & (w[:, 0] < 8) & (w[:, 1] > 19) & (w[:, 1] < 30) & (w[:, 2] > -63) & (w[:, 2] < -56)
    if not sel.any():
        continue
    idx = idx[sel[idx[:, 0]] | sel[idx[:, 1]] | sel[idx[:, 2]]]
    for a, b, c in idx:
        if not (sel[a] and sel[b] and sel[c]):
            continue
        tri = w[[a, b, c]]
        tris.append((tri[:, 2].mean(), mi, tri))

tris.sort(key=lambda tt: tt[0])  # far (north, most negative z) first
for zc, mi, tri in tris:
    pts = [((p[0] - X0) * ppx, H - (p[1] - Y0) * ppx) for p in tri]
    dr.polygon(pts, fill=cols.get(mi, (255, 0, 255)))
img.save('build/tests/gate_elev.png')
names = [m['name'] for m in mats]
print('legend:', [(i, names[i], cols[i]) for i in range(len(mats))])

# measure the opening: for rows in y 21.5..26.5 find runs of background pixels between x -3.5..3.5
px = img.load()
for wy in np.arange(21.6, 27.0, 0.2):
    row = int(round(H - (wy - Y0) * ppx))
    if row < 0 or row >= H:
        continue
    xs = []
    for wx in np.arange(-3.6, 3.61, 0.05):
        col = int(round((wx - X0) * ppx))
        if 0 <= col < W and px[col, row] == (0, 0, 0):
            xs.append(wx)
    if xs:
        print('HOLE y=%.1f x %.2f..%.2f width %.2f' % (wy, min(xs), max(xs), max(xs) - min(xs)))
