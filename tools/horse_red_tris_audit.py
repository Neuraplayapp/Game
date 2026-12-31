"""Inspect red-textured triangles in the horse body mesh: winding, centroid, area."""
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
prim = doc["meshes"][2]["primitives"][0]
pos = acc(prim["attributes"]["POSITION"])
uv = acc(prim["attributes"]["TEXCOORD_0"])
nrm = acc(prim["attributes"]["NORMAL"])
idx = acc(prim["indices"]).astype(int).reshape(-1, 3)
# sample UV at triangle centroid
uvc = uv[idx].mean(1)
u = np.clip((uvc[:, 0] % 1) * W, 0, W - 1).astype(int)
v = H - 1 - np.clip((uvc[:, 1] % 1) * H, 0, H - 1).astype(int)
c = im[v, u]
red = (c[:, 0] > 90) & (c[:, 1] < 80) & (c[:, 2] < 80)
print("body tris", len(idx), "red tris", int(red.sum()))
tri = pos[idx]
cen = tri.mean(1)
# geometric normal and vertex normal
gn = np.cross(tri[:, 1] - tri[:, 0], tri[:, 2] - tri[:, 0])
area = np.linalg.norm(gn, axis=1) * 0.5
gn = gn / np.maximum(np.linalg.norm(gn, axis=1, keepdims=True), 1e-12)
vn = nrm[idx].mean(1)
vn = vn / np.maximum(np.linalg.norm(vn, axis=1, keepdims=True), 1e-12)
outward = np.sum(gn * vn, axis=1)
# compare direction from model center line
center = np.stack([np.zeros(len(cen)), np.full(len(cen), 0.8), np.zeros(len(cen))], axis=1)
rad = cen - center
rad[:, 1] *= 0.5
rad = rad / np.maximum(np.linalg.norm(rad, axis=1, keepdims=True), 1e-12)
inward_geo = np.sum(gn * rad, axis=1)
r = red
print("red area", float(area[r].sum()), "of", float(area.sum()))
print("red winding match(gn.vn) mean", float(outward[r].mean()), "negative", int((outward[r] < 0).sum()))
print("red geometric inward", int((inward_geo[r] < 0).sum()), "of", int(r.sum()))
for lo, hi in ((0, 0.4), (0.4, 0.8), (0.8, 1.1), (1.1, 1.3), (1.3, 1.6)):
    m = r & (cen[:, 1] >= lo) & (cen[:, 1] < hi)
    if m.any():
        print(" y %.1f-%.1f redTris=%d area=%.4f inward=%d negWind=%d xz=(%.2f..%.2f, %.2f..%.2f)" % (
            lo, hi, m.sum(), area[m].sum(), int((inward_geo[m] < 0).sum()), int((outward[m] < 0).sum()),
            cen[m, 0].min(), cen[m, 0].max(), cen[m, 2].min(), cen[m, 2].max()))
# Check red triangles at large body regions, print sample centroids
m = r & (cen[:, 1] > 1.1) & (cen[:, 1] < 1.3) & (cen[:, 2] < 0.6)
print("torso red sample centroids", np.round(cen[m][::max(1, int(m.sum() / 10))], 2)[:12])
