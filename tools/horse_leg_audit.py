"""Audit horse_realistic.glb hind-leg channels and skin weights."""
import json
import math
import struct
import sys

import numpy as np

PATH = sys.argv[1] if len(sys.argv) > 1 else "assets_src/rigged/horse_realistic/horse_realistic.glb"

COMP = {5120: ("b", 1), 5121: ("B", 1), 5122: ("h", 2), 5123: ("H", 2), 5125: ("I", 4), 5126: ("f", 4)}
NCOMP = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}
NORM = {5120: 127.0, 5121: 255.0, 5122: 32767.0, 5123: 65535.0, 5125: 4294967295.0}


def read_accessor(doc, blob, idx):
    acc = doc["accessors"][idx]
    bv = doc["bufferViews"][acc["bufferView"]]
    fmt, size = COMP[acc["componentType"]]
    nc = NCOMP[acc["type"]]
    count = acc["count"]
    stride = bv.get("byteStride", size * nc)
    off = bv.get("byteOffset", 0) + acc.get("byteOffset", 0)
    arr = np.zeros((count, nc), dtype=np.float64)
    raw = memoryview(blob)[off:off + stride * (count - 1) + size * nc]
    for i in range(count):
        vals = struct.unpack_from("<" + fmt * nc, raw, i * stride)
        arr[i] = vals
    if acc.get("normalized"):
        arr /= NORM[acc["componentType"]]
    return arr


def main():
    data = open(PATH, "rb").read()
    magic, ver, length = struct.unpack_from("<III", data, 0)
    assert magic == 0x46546C67
    jlen, jtype = struct.unpack_from("<II", data, 12)
    doc = json.loads(data[20:20 + jlen].decode("utf-8"))
    boff = 20 + jlen
    blen, btype = struct.unpack_from("<II", data, boff)
    blob = data[boff + 8:boff + 8 + blen]
    nodes = doc["nodes"]
    print("nodes", len(nodes), "meshes", len(doc.get("meshes", [])), "skins", len(doc.get("skins", [])), "anims", len(doc.get("animations", [])))
    for i, n in enumerate(nodes):
        nm = n.get("name", "")
        if any(k in nm.lower() for k in ("thigh", "lower_leg", "hind_foot", "r_toe", "l_toe", "pelvis", "root")):
            print(i, nm, "mesh" in n, "children", n.get("children", [])[:6], "T", n.get("translation"), "R", n.get("rotation"))
    print("--- animations ---")
    for ai, anim in enumerate(doc.get("animations", [])):
        print(ai, anim.get("name"), "channels", len(anim.get("channels", [])))
        for ch in anim["channels"]:
            tgt = ch["target"]
            if "node" not in tgt:
                continue
            nm = nodes[tgt["node"]].get("name", "")
            if not any(k in nm for k in ("thigh", "lower_leg", "hind_foot", "r_toe", "l_toe", "pelvis")):
                continue
            samp = anim["samplers"][ch["sampler"]]
            vals = read_accessor(doc, blob, samp["output"])
            path = tgt["path"]
            if path == "rotation":
                q0 = vals[0] / (np.linalg.norm(vals[0]) + 1e-12)
                ang = []
                for v in vals:
                    q = v / (np.linalg.norm(v) + 1e-12)
                    d = min(1.0, abs(float(np.dot(q, q0))))
                    ang.append(2.0 * math.acos(d))
                print(" ", nm, path, "rangeDeg %.1f" % math.degrees(max(ang)), "min", np.round(vals.min(0), 3), "max", np.round(vals.max(0), 3))
            else:
                rng = vals.max(0) - vals.min(0)
                if np.linalg.norm(rng) > 1e-4:
                    print(" ", nm, path, "range", np.round(rng, 4), "min", np.round(vals.min(0), 3), "max", np.round(vals.max(0), 3))
    print("--- skins ---")
    skin = doc["skins"][0]
    joints = skin["joints"]
    jname = {j: nodes[j].get("name", "") for j in joints}
    ibm = read_accessor(doc, blob, skin["inverseBindMatrices"]).reshape(-1, 4, 4).transpose(0, 2, 1)
    # rest world transforms
    parent = {}
    for i, n in enumerate(nodes):
        for c in n.get("children", []):
            parent[c] = i
    world = {}
    def wm(i):
        if i in world:
            return world[i]
        n = nodes[i]
        T = np.eye(4)
        if "matrix" in n:
            M = np.array(n["matrix"], dtype=float).reshape(4, 4).T
        else:
            if "translation" in n:
                T[:3, 3] = n["translation"]
            if "rotation" in n:
                x, y, z, w = n["rotation"]
                R = np.array([
                    [1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w), 0],
                    [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w), 0],
                    [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y), 0],
                    [0, 0, 0, 1]], dtype=float)
                S = np.diag(list(n.get("scale", [1, 1, 1])) + [1])
                M = T @ R @ S
            else:
                M = T
        p = parent.get(i)
        world[i] = (wm(p) @ M) if p is not None else M
        return world[i]
    for k, j in enumerate(joints):
        nm = jname[j]
        if any(t in nm for t in ("thigh", "lower_leg", "hind_foot", "toe", "pelvis", "Root")):
            # joint world pos from inverse bind
            pos = -ibm[k, :3, :3] @ ibm[k, :3, 3]
            print("joint", k, j, nm, "ibmJointXf", np.round(pos, 3), "restWorldPos", np.round(wm(j)[:3, 3], 3))
    # vertices weights
    acc_by_joint = {}
    for mesh in doc["meshes"]:
        for prim in mesh["primitives"]:
            at = prim["attributes"]
            if "JOINTS_0" not in at or "WEIGHTS_0" not in at:
                continue
            pos = read_accessor(doc, blob, at["POSITION"])
            jn = read_accessor(doc, blob, at["JOINTS_0"]).astype(int)
            wt = read_accessor(doc, blob, at["WEIGHTS_0"])
            for vi in range(len(pos)):
                for k in range(4):
                    w = float(wt[vi, k])
                    if w <= 1e-4:
                        continue
                    j = int(jn[vi, k])
                    g = joints[j] if j < len(joints) else -1
                    nm = jname.get(g, "?")
                    if not any(t in nm for t in ("thigh", "lower_leg", "hind_foot", "toe")):
                        continue
                    e = acc_by_joint.setdefault(nm, [0.0, np.zeros(3), 0.0, np.zeros(3), 0])
                    e[0] += w
                    e[1] += w * pos[vi]
                    e[2] += w
                    e[3] += w * pos[vi] * pos[vi]
                    e[4] += 1
    print("--- weight centroids ---")
    for nm in sorted(acc_by_joint):
        W, P, _, P2, cnt = acc_by_joint[nm]
        c = P / W
        var = np.sqrt(np.maximum(P2 / W - c * c, 0))
        print(" %-28s W=%8.2f mins=%5d centroid=(% .3f % .3f % .3f) std=(%.3f %.3f %.3f)" % (nm, W, cnt, c[0], c[1], c[2], var[0], var[1], var[2]))


main()
