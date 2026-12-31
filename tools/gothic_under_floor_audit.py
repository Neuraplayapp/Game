"""Check whether the gothic library has open space under its floor slab."""
import json
import struct
import numpy as np

PATH = "assets_src/packs/zzzz_gothic_library/gothic_library.glb"
data = open(PATH, "rb").read()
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


for mi, mesh in enumerate(doc["meshes"]):
    for pi, prim in enumerate(mesh["primitives"]):
        if prim.get("material") not in (1,):  # Stone shell
            continue
        pos = acc(prim["attributes"]["POSITION"])
        idx = acc(prim["indices"]).astype(int).reshape(-1, 3)
        tri = pos[idx]
        lo = tri[:, :, 1].min(1)
        hi = tri[:, :, 1].max(1)
        # triangles intersecting the band y 0.2..2.4
        sel = (hi > 0.2) & (lo < 2.4)
        t = tri[sel]
        print("stone tris total", len(idx), "in y0.2-2.4", len(t))
        # footprint coverage at 1m grid: rasterize centroids/projected bbox
        N = 64
        cover = np.zeros((N, N), dtype=bool)
        for tr in t:
            x0, x1 = tr[:, 0].min(), tr[:, 0].max()
            z0, z1 = tr[:, 2].min(), tr[:, 2].max()
            ix0 = max(0, int((x0 + 16.1) / 32.2 * N))
            ix1 = min(N - 1, int((x1 + 16.1) / 32.2 * N))
            iz0 = max(0, int((z0 + 16.1) / 32.2 * N))
            iz1 = min(N - 1, int((z1 + 16.1) / 32.2 * N))
            cover[iz0:iz1 + 1, ix0:ix1 + 1] = True
        print("coverage y0.2-2.4 %.1f%%" % (100 * cover.mean()))
        # interior region -10..10
        a0 = int((-10 + 16.1) / 32.2 * N)
        a1 = int((10 + 16.1) / 32.2 * N)
        print("center 20x20m coverage %.1f%%" % (100 * cover[a0:a1, a0:a1].mean()))
        break
