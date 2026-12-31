"""Print bounds, meshes, materials and vertex attribute stats for a glTF/GLB."""
import json
import struct
import sys

import numpy as np

PATH = sys.argv[1]
COMP = {5120: ("b", 1), 5121: ("B", 1), 5122: ("h", 2), 5123: ("H", 2), 5125: ("I", 4), 5126: ("f", 4)}
NC = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}


def load(path):
    data = open(path, "rb").read()
    if data[:1] == b"{":
        # external buffers
        jl = struct.unpack_from("<I", data, 12)[0]
        doc = json.loads(data[20:20 + jl].decode("utf-8"))
        import os
        blobs = []
        base = os.path.dirname(path)
        for b in doc.get("buffers", []):
            uri = b.get("uri", "")
            blobs.append(open(os.path.join(base, uri), "rb").read() if uri else b"")
        return doc, blobs
    jl = struct.unpack_from("<I", data, 12)[0]
    doc = json.loads(data[20:20 + jl].decode("utf-8"))
    boff = 20 + jl
    bl, _ = struct.unpack_from("<II", data, boff)
    return doc, [data[boff + 8:boff + 8 + bl]]


def read(doc, blobs, idx):
    acc = doc["accessors"][idx]
    bv = doc["bufferViews"][acc["bufferView"]]
    blob = blobs[bv.get("buffer", 0)]
    fmt, size = COMP[acc["componentType"]]
    nc = NC[acc["type"]]
    stride = bv.get("byteStride", size * nc)
    off = bv.get("byteOffset", 0) + acc.get("byteOffset", 0)
    out = np.zeros((acc["count"], nc), dtype=np.float64)
    for i in range(acc["count"]):
        out[i] = struct.unpack_from("<" + fmt * nc, blob, off + i * stride)
    return out


def main():
    doc, blobs = load(PATH)
    print("asset", PATH, "nodes", len(doc.get("nodes", [])), "meshes", len(doc.get("meshes", [])),
          "materials", len(doc.get("materials", [])), "animations", len(doc.get("animations", [])))
    for i, m in enumerate(doc.get("materials", [])):
        pbr = m.get("pbrMetallicRoughness", {})
        print(" mat", i, m.get("name"), "base", pbr.get("baseColorFactor"),
              "tex", pbr.get("baseColorTexture"), "mr", pbr.get("metallicRoughnessTexture"),
              "metal", pbr.get("metallicFactor"), "rough", pbr.get("roughnessFactor"),
              "normal", m.get("normalTexture"), "alpha", m.get("alphaMode"), "double", m.get("doubleSided"))
    gmin = np.array([1e9, 1e9, 1e9])
    gmax = -gmin
    for mi, mesh in enumerate(doc.get("meshes", [])):
        for pi, prim in enumerate(mesh.get("primitives", [])):
            at = prim["attributes"]
            p = read(doc, blobs, at["POSITION"])
            mn, mx = p.min(0), p.max(0)
            gmin = np.minimum(gmin, mn)
            gmax = np.maximum(gmax, mx)
            nrm = read(doc, blobs, at["NORMAL"]) if "NORMAL" in at else None
            nlen = np.linalg.norm(nrm, axis=1) if nrm is not None else None
            uv = read(doc, blobs, at["TEXCOORD_0"]) if "TEXCOORD_0" in at else None
            idx = read(doc, blobs, prim["indices"]).reshape(-1) if "indices" in prim else None
            print(" mesh", mi, mesh.get("name"), "prim", pi, "verts", len(p), "tris",
                  (len(idx) // 3 if idx is not None else 0), "mat", prim.get("material"),
                  "bounds", np.round(mn, 3), np.round(mx, 3),
                  "normalLen", round(float(nlen.mean()), 3) if nlen is not None else None,
                  "uv", (round(float(uv[:, 0].min()), 2), round(float(uv[:, 0].max()), 2),
                         round(float(uv[:, 1].min()), 2), round(float(uv[:, 1].max()), 2)) if uv is not None else None)
    print("GLOBAL bounds", np.round(gmin, 3), np.round(gmax, 3), "size", np.round(gmax - gmin, 3))


main()
