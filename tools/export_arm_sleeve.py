#!/usr/bin/env python3
"""Extract the fabricated forearm sleeves from the knight character's tunic.

The first-person gauntlets come from the instructed medieval hands model; its
authored forearm/arm sleeve comes from the granted knight character
(assets_src/rigged/knight_templar/knight_templar.glb, tunicviking mesh) so the
viewmodel arms are real modelled, textured cloth instead of a generated tube.

Writes assets/arm_sleeve_l.obj, assets/arm_sleeve_r.obj (wrist at origin, the
forearm running along +X toward the elbow, metres, real UVs/normals) and the
tunic albedo to assets_src/textures/knight_sleeve/albedo.png.
"""
import json
import os
import struct

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
GLB = os.path.join(ROOT, "assets_src", "rigged", "knight_templar", "knight_templar.glb")
TEX_DIR = os.path.join(ROOT, "assets_src", "textures", "knight_sleeve")
OUT_DIR = os.path.join(ROOT, "assets")

COMP = {5120: ("b", 1), 5121: ("B", 1), 5122: ("h", 2), 5123: ("H", 2),
        5125: ("I", 4), 5126: ("f", 4)}
NCOMP = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}


class Glb:
    def __init__(self, path):
        data = open(path, "rb").read()
        clen, _ = struct.unpack_from("<I4s", data, 12)
        self.j = json.loads(data[20:20 + clen])
        self.bin = data[20 + clen + 8:]

    def accessor(self, idx):
        a = self.j["accessors"][idx]
        bv = self.j["bufferViews"][a["bufferView"]]
        fmt, size = COMP[a["componentType"]]
        n = NCOMP[a["type"]]
        stride = bv.get("byteStride") or size * n
        base = bv.get("byteOffset", 0) + a.get("byteOffset", 0)
        out = []
        for i in range(a["count"]):
            off = base + i * stride
            vals = struct.unpack_from("<" + fmt * n, self.bin, off)
            out.append(vals if n > 1 else vals[0])
        return out


def mat_identity():
    return [[1.0 if i == j else 0.0 for j in range(4)] for i in range(4)]


def mat_mul(a, b):
    return [[sum(a[i][k] * b[k][j] for k in range(4)) for j in range(4)] for i in range(4)]


def mat_from_trs(n):
    if "matrix" in n:
        m = n["matrix"]
        return [[m[c * 4 + r] for c in range(4)] for r in range(4)]
    t = n.get("translation", [0, 0, 0])
    q = n.get("rotation", [0, 0, 0, 1])
    s = n.get("scale", [1, 1, 1])
    x, y, z, w = q
    r = [[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
         [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
         [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]]
    return [[r[i][0] * s[0], r[i][1] * s[1], r[i][2] * s[2], t[i]] for i in range(3)] + \
           [[0.0, 0.0, 0.0, 1.0]]


def node_world(j, idx):
    parent = {}
    for pi, n in enumerate(j["nodes"]):
        for c in n.get("children", []):
            parent[c] = pi
    m = mat_from_trs(j["nodes"][idx])
    while idx in parent:
        idx = parent[idx]
        m = mat_mul(mat_from_trs(j["nodes"][idx]), m)
    return m


def sub(a, b):
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def dot(a, b):
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def norm(a):
    l = dot(a, a) ** 0.5
    return (a[0] / l, a[1] / l, a[2] / l)


def main():
    g = Glb(GLB)
    j = g.j
    skin = j["skins"][0]
    joints = skin["joints"]
    names = [j["nodes"][i].get("name", "") for i in joints]
    bone = {names[k]: joints[k] for k in range(len(joints))}

    # Locate the tunic mesh node (skinned).
    tunic = None
    for ni, n in enumerate(j["nodes"]):
        if "mesh" in n and j["meshes"][n["mesh"]].get("name") == "tunicviking":
            tunic = n
            break
    if tunic is None:
        raise SystemExit("tunicviking mesh node not found")
    mesh = j["meshes"][tunic["mesh"]]

    # Extract the tunic albedo (image 8 / TUNIC_Viking).
    mat = j["materials"][mesh["primitives"][0]["material"]]
    tex_idx = mat["pbrMetallicRoughness"]["baseColorTexture"]["index"]
    img_idx = j["textures"][tex_idx]["source"]
    bv = j["bufferViews"][j["images"][img_idx]["bufferView"]]
    blob = g.bin[bv.get("byteOffset", 0):bv.get("byteOffset", 0) + bv["byteLength"]]
    os.makedirs(TEX_DIR, exist_ok=True)
    open(os.path.join(TEX_DIR, "albedo.png"), "wb").write(blob)

    for side, lname, hname, uname in (("l", "lowerarm_l", "hand_l", "upperarm_l"),
                                      ("r", "lowerarm_r", "hand_r", "upperarm_r")):
        li = joints.index(bone[lname])
        hi = joints.index(bone[hname])
        ui = joints.index(bone[uname])
        # Joint origins in bind pose: translation of the node global matrix is
        # only valid if no parent rotation; use the matrix translation instead.
        # For skeleton bind pose the inverse bind matrix maps mesh space -> bone
        # space, so bone origin in mesh space = -R^T * t of the inverse bind.
        ibm_acc = g.accessor(skin["inverseBindMatrices"])
        ibm = [[ibm_acc[li][c * 4 + r] for c in range(4)] for r in range(4)]
        hbm = [[ibm_acc[hi][c * 4 + r] for c in range(4)] for r in range(4)]
        ubm = [[ibm_acc[ui][c * 4 + r] for c in range(4)] for r in range(4)]
        # Actual bind-pose joint position: p = -R^T t of invBind (rotation orthonormal).
        def ibm_pos(m):
            return (-(m[0][0] * m[0][3] + m[1][0] * m[1][3] + m[2][0] * m[2][3]),
                    -(m[0][1] * m[0][3] + m[1][1] * m[1][3] + m[2][1] * m[2][3]),
                    -(m[0][2] * m[0][3] + m[1][2] * m[1][3] + m[2][2] * m[2][3]))
        E = ibm_pos(ibm)
        W = ibm_pos(hbm)

        S = (-(ubm[0][0] * ubm[0][3] + ubm[1][0] * ubm[1][3] + ubm[2][0] * ubm[2][3]),
             -(ubm[0][1] * ubm[0][3] + ubm[1][1] * ubm[1][3] + ubm[2][1] * ubm[2][3]),
             -(ubm[0][2] * ubm[0][3] + ubm[1][2] * ubm[1][3] + ubm[2][2] * ubm[2][3]))
        axis = norm(sub(E, W))
        up0 = (0.0, 1.0, 0.0)
        y0 = sub(up0, tuple(axis[k] * dot(axis, up0) for k in range(3)))
        if dot(y0, y0) < 1e-6:
            y0 = sub((0.0, 0.0, 1.0), tuple(axis[k] * axis[2] for k in range(3)))
        yax = norm(y0)
        zax = norm(cross(axis, yax))

        # The tunic bind pose has the elbow bent ~45 deg. Straighten the upper
        # arm about the elbow so the sleeve reads as one continuous limb from
        # the wrist out toward the shoulder (and off the edge of the view).
        def to_canon(p):
            q = sub(p, W)
            return (dot(q, axis), dot(q, yax), dot(q, zax))
        Ec = to_canon(E)
        Sc = to_canon(S)
        ua = norm(sub(Sc, Ec))
        ub = (1.0, 0.0, 0.0)
        rot_axis = cross(ua, ub)
        sin_a = dot(rot_axis, rot_axis) ** 0.5
        cos_a = max(-1.0, min(1.0, dot(ua, ub)))
        angle = __import__("math").atan2(sin_a, cos_a)
        rot_axis = norm(rot_axis) if sin_a > 1e-6 else (0.0, 1.0, 0.0)

        def rotate_about(p, pivot, k, ax):
            a = angle * k
            c, s = __import__("math").cos(a), __import__("math").sin(a)
            v = sub(p, pivot)
            d = dot(v, ax)
            cr = cross(ax, v)
            return (pivot[0] + v[0] * c + cr[0] * s + ax[0] * d * (1 - c),
                    pivot[1] + v[1] * c + cr[1] * s + ax[1] * d * (1 - c),
                    pivot[2] + v[2] * c + cr[2] * s + ax[2] * d * (1 - c))

        out_v, out_vt, out_vn, out_f = [], [], [], []
        vmap = {}
        for prim in mesh["primitives"]:
            at = prim["attributes"]
            pos = g.accessor(at["POSITION"])
            nrm = g.accessor(at["NORMAL"])
            uv = g.accessor(at["TEXCOORD_0"])
            jn = g.accessor(at["JOINTS_0"])
            wt = g.accessor(at["WEIGHTS_0"])
            idx = g.accessor(prim["indices"])
            weight = []
            upper_frac = []
            for k in range(len(pos)):
                wsum = 0.0
                wu = 0.0
                for ci in range(4):
                    jid = int(jn[k][ci])
                    if jid in (li, ui):
                        wsum += wt[k][ci]
                        if jid == ui:
                            wu += wt[k][ci]
                weight.append(wsum)
                upper_frac.append((wu / wsum) if wsum > 1e-6 else 0.0)
            def sel(k):
                if weight[k] < 0.30:
                    return False
                s = dot(sub(pos[k], W), axis)
                return -0.03 <= s <= 0.80
            for t in range(0, len(idx), 3):
                tri = [int(idx[t]), int(idx[t + 1]), int(idx[t + 2])]
                if not all(sel(k) for k in tri):
                    continue
                face = []
                for k in tri:
                    if k not in vmap:
                        pc = to_canon(pos[k])
                        q = rotate_about(pc, Ec, upper_frac[k], rot_axis)
                        n = nrm[k]
                        nc = (dot(n, axis), dot(n, yax), dot(n, zax))
                        nq = rotate_about(nc, (0.0, 0.0, 0.0), upper_frac[k], rot_axis)
                        l = dot(nq, nq) ** 0.5
                        if l > 1e-6:
                            nq = (nq[0] / l, nq[1] / l, nq[2] / l)
                        out_v.append(q)
                        out_vt.append(uv[k])
                        out_vn.append(nq)
                        vmap[k] = len(out_v)
                    face.append(vmap[k])
                out_f.append(face)
        out_path = os.path.join(OUT_DIR, "arm_sleeve_%s.obj" % side)
        with open(out_path, "w") as f:
            f.write("# knight tunic forearm sleeve (%s), wrist origin, +X toward elbow\n" % side)
            for p in out_v:
                f.write("v %.5f %.5f %.5f\n" % p)
            for t in out_vt:
                f.write("vt %.5f %.5f\n" % t)
            for n in out_vn:
                f.write("vn %.5f %.5f %.5f\n" % n)
            for tri in out_f:
                f.write("f %d/%d/%d %d/%d/%d %d/%d/%d\n" % (
                    tri[0], tri[0], tri[0], tri[1], tri[1], tri[1], tri[2], tri[2], tri[2]))
        print("wrote", out_path, "verts", len(out_v), "tris", len(out_f),
              "wrist", [round(x, 3) for x in W], "elbow", [round(x, 3) for x in E])


if __name__ == "__main__":
    main()
