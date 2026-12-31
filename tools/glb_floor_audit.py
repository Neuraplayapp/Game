"""Report upward-facing horizontal area by height band for a GLB (placement audit)."""
import json
import struct
import sys

import numpy as np

path = sys.argv[1]
data = open(path, "rb").read()
jl = struct.unpack_from("<I", data, 12)[0]
doc = json.loads(data[20:20 + jl].decode("utf-8"))
boff = 20 + jl
bl, _ = struct.unpack_from("<II", data, boff)
blob = data[boff + 8:boff + 8 + bl]


def acc(idx):
    a = doc["accessors"][idx]
    bv = doc["bufferViews"][a["bufferView"]]
    fmt = {5126: "f", 5123: "H", 5121: "B", 5125: "I"}[a["componentType"]]
    nc = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4}[a["type"]]
    size = struct.calcsize(fmt)
    stride = bv.get("byteStride", size * nc)
    off = bv.get("byteOffset", 0) + a.get("byteOffset", 0)
    out = np.zeros((a["count"], nc))
    for i in range(a["count"]):
        out[i] = struct.unpack_from("<" + fmt * nc, blob, off + i * stride)
    return out


area = {}
ymin, ymax = 1e9, -1e9
for mesh in doc["meshes"]:
    for prim in mesh["primitives"]:
        pos = acc(prim["attributes"]["POSITION"])
        idx = acc(prim["indices"]).astype(int).reshape(-1, 3)
        tri = pos[idx]
        ymin = min(ymin, tri[:, :, 1].min())
        ymax = max(ymax, tri[:, :, 1].max())
        n = np.cross(tri[:, 1] - tri[:, 0], tri[:, 2] - tri[:, 0])
        a = np.linalg.norm(n, axis=1) * 0.5
        ny = n[:, 1] / np.maximum(np.linalg.norm(n, axis=1), 1e-9)
        m = (ny > 0.9) & (a > 0.01)
        for y, ai in zip(tri[m, :, 1].mean(1), a[m]):
            key = round(float(y), 1)
            area[key] = area.get(key, 0.0) + float(ai)
print("bounds y %.2f..%.2f" % (ymin, ymax))
for key in sorted(area, key=lambda k: -area[k])[:12]:
    print("  y=%6.2f  up_area=%.1f m2" % (key, area[key]))
