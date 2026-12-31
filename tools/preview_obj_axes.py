"""Wireframe previews of an OBJ in two axis planes (diagnostic for hand/tool frames)."""
import sys

import numpy as np
from PIL import Image, ImageDraw

path = sys.argv[1]
out = sys.argv[2]
a_ax = int(sys.argv[3]) if len(sys.argv) > 3 else 0
b_ax = int(sys.argv[4]) if len(sys.argv) > 4 else 1
P = np.array([[float(x) for x in l.split()[1:4]] for l in open(path) if l.startswith("v ")])
tris = []
for l in open(path):
    if not l.startswith("f "):
        continue
    corners = [t.split("/")[0] for t in l.split()[1:]]
    for k in range(1, len(corners) - 1):
        tris.append([int(corners[0]) - 1, int(corners[k]) - 1, int(corners[k + 1]) - 1])
tris = np.array(tris)
im = Image.new("RGB", (800, 600), (20, 20, 20))
dr = ImageDraw.Draw(im)
aa = P[:, a_ax]
bb = P[:, b_ax]
mn = np.array([aa.min(), bb.min()])
mx = np.array([aa.max(), bb.max()])
sc = min(760.0 / max(mx[0] - mn[0], 1e-6), 560.0 / max(mx[1] - mn[1], 1e-6))
for t in tris:
    pts = [(20 + (P[i, a_ax] - mn[0]) * sc, 580 - (P[i, b_ax] - mn[1]) * sc) for i in t]
    dr.line(pts + [pts[0]], fill=(200, 180, 150), width=1)
im.save(out)
print("wrote", out, "verts", len(P), "tris", len(tris), "bounds", P.min(0), P.max(0))
