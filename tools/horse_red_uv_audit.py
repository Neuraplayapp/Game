"""Audit whether horse body vertices sample red islands in the base-color atlas."""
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
im = Image.open(io.BytesIO(blob[bv.get("byteOffset", 0):bv.get("byteOffset", 0) + bv["byteLength"]])).convert("RGB")
W, H = im.size
px = np.asarray(im).astype(np.float32)
print("atlas", W, H)
for mi, mesh in enumerate(doc["meshes"]):
    for pi, prim in enumerate(mesh["primitives"]):
        at = prim["attributes"]
        uv = acc(at["TEXCOORD_0"])
        pos = acc(at["POSITION"])
        u = np.clip((uv[:, 0] % 1.0) * W, 0, W - 1).astype(int)
        v = np.clip((uv[:, 1] % 1.0) * H, 0, H - 1).astype(int)
        # try both v orientations
        best: tuple[int, float, np.ndarray, np.ndarray | None] = (
            0, 0.0, np.zeros(3, dtype=np.float32), None)
        for label, vv in (("v", v), ("1-v", H - 1 - v)):
            c = px[vv, u]
            red = (c[:, 0] > 80) & (c[:, 0] > c[:, 1] * 1.8) & (c[:, 0] > c[:, 2] * 1.8)
            if label == "v":
                best = (int(red.sum()), float(red.mean()), c.mean(0), pos[red].mean(0) if red.any() else None)
            else:
                if red.sum() > best[0]:
                    best = (int(red.sum()), float(red.mean()), c.mean(0), pos[red].mean(0) if red.any() else None)
        print(mesh.get("name"), "prim", pi, "verts", len(pos), "redVerts", best[0],
              "%.1f%%" % (best[1] * 100), "meanRGB", np.round(best[2], 1),
              "redCentroid", np.round(best[3], 3) if best[3] is not None else None)
        if mesh.get("name") == "Plane.015":
            c = px[H - 1 - v, u]
            red = (c[:, 0] > 40) & (c[:, 0] > c[:, 1] * 1.6) & (c[:, 0] > c[:, 2] * 1.6)
            for lo, hi in ((0, 0.4), (0.4, 0.8), (0.8, 1.1), (1.1, 1.3), (1.3, 1.6)):
                m = red & (pos[:, 1] >= lo) & (pos[:, 1] < hi)
                if m.any():
                    print("  y %.1f-%.1f red=%d centroid=(%.2f %.2f %.2f) zrange=(%.2f %.2f)" % (
                        lo, hi, m.sum(), *pos[m].mean(0), pos[m, 2].min(), pos[m, 2].max()))
            strong = (c[:, 0] > 90) & (c[:, 1] < 80) & (c[:, 2] < 80)
            print("  STRONG red verts", int(strong.sum()), "centroid", np.round(pos[strong].mean(0), 3) if strong.any() else None)
            for lo, hi in ((0, 0.4), (0.4, 0.8), (0.8, 1.1), (1.1, 1.3), (1.3, 1.6)):
                m = strong & (pos[:, 1] >= lo) & (pos[:, 1] < hi)
                if m.any():
                    print("    y %.1f-%.1f strong=%d x=(%.2f %.2f) z=(%.2f %.2f)" % (
                        lo, hi, m.sum(), pos[m, 0].min(), pos[m, 0].max(), pos[m, 2].min(), pos[m, 2].max()))
