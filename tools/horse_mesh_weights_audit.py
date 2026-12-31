"""Print joint influence stats for each horse mesh primitive."""
import json
import struct
import numpy as np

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


joints = doc["skins"][0]["joints"]
names = [doc["nodes"][j].get("name", "") for j in joints]
for mesh in doc["meshes"]:
    for prim in mesh["primitives"]:
        at = prim["attributes"]
        pos = acc(at["POSITION"])
        jn = acc(at["JOINTS_0"]).astype(int)
        wt = acc(at["WEIGHTS_0"])
        wsum = wt.sum(1)
        use = {}
        for v in range(len(pos)):
            for k in range(4):
                if wt[v, k] > 1e-4:
                    use[int(jn[v, k])] = use.get(int(jn[v, k]), 0.0) + wt[v, k]
        top = sorted(use.items(), key=lambda kv: -kv[1])[:5]
        print(mesh.get("name"), "verts", len(pos), "wsum min/max", round(float(wsum.min()), 3),
              round(float(wsum.max()), 3), "top:", ", ".join("%s=%.0f" % (names[j], w) for j, w in top))
