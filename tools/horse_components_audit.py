"""Connected components of the horse body mesh with red-UV stats."""
import io
import json
import struct
import numpy as np
from PIL import Image

PATH = "assets_src/rigged/horse_realistic/horse_realistic.glb"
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


img = doc["images"][2]
bv = doc["bufferViews"][img["bufferView"]]
im = np.asarray(Image.open(io.BytesIO(blob[bv.get("byteOffset", 0):bv.get("byteOffset", 0) + bv["byteLength"]])).convert("RGB")).astype(float)
H, W = im.shape[:2]
for mesh_i, mesh in enumerate(doc["meshes"]):
    prim = mesh["primitives"][0]
    pos = acc(prim["attributes"]["POSITION"])
    uv = acc(prim["attributes"]["TEXCOORD_0"])
    idx = acc(prim["indices"]).astype(int).reshape(-1, 3)
    uvc = uv[idx].mean(1)
    u = np.clip((uvc[:, 0] % 1) * W, 0, W - 1).astype(int)
    v = H - 1 - np.clip((uvc[:, 1] % 1) * H, 0, H - 1).astype(int)
    c = im[v, u]
    red = (c[:, 0] > 90) & (c[:, 1] < 80) & (c[:, 2] < 80)
    par = list(range(len(pos)))

    def find(x):
        while par[x] != x:
            par[x] = par[par[x]]
            x = par[x]
        return x

    def union(a, b):
        ra, rb = find(a), find(b)
        if ra != rb:
            par[rb] = ra

    for t in idx:
        union(int(t[0]), int(t[1]))
        union(int(t[1]), int(t[2]))
    roots = np.array([find(int(t[0])) for t in idx])
    uniq, counts = np.unique(roots, return_counts=True)
    order = np.argsort(-counts)
    print("MESH", mesh_i, mesh.get("name"), "verts", len(pos), "tris", len(idx), "components", len(uniq))
    for k in order[:12]:
        rr = uniq[k]
        m = roots == rr
        vs = np.unique(idx[m].reshape(-1))
        print("  comp tris=%5d red=%4d (%.0f%%) y=%.2f..%.2f z=%.2f..%.2f x=%.2f..%.2f" % (
            m.sum(), int(red[m].sum()), 100.0 * red[m].mean() if m.any() else 0,
            pos[vs, 1].min(), pos[vs, 1].max(), pos[vs, 2].min(), pos[vs, 2].max(),
            pos[vs, 0].min(), pos[vs, 0].max()))
