"""Evaluate horse_realistic.glb clips offline and render side silhouettes."""
import json
import math
import struct
import sys

import numpy as np

try:
    from PIL import Image, ImageDraw
except Exception:
    Image = None
    ImageDraw = None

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
        arr[i] = struct.unpack_from("<" + fmt * nc, raw, i * stride)
    if acc.get("normalized"):
        arr /= NORM[acc["componentType"]]
    return arr


def qmul(a, b):
    x1, y1, z1, w1 = a
    x2, y2, z2, w2 = b
    return np.array([
        w1 * x2 + x1 * w2 + y1 * z2 - z1 * y2,
        w1 * y2 - x1 * z2 + y1 * w2 + z1 * x2,
        w1 * z2 + x1 * y2 - y1 * x2 + z1 * w2,
        w1 * w2 - x1 * x2 - y1 * y2 - z1 * z2,
    ])


def qrot(q, v):
    x, y, z, w = q
    u = np.array([x, y, z])
    t = 2.0 * np.cross(u, v)
    return v + w * t + np.cross(u, t)


def qslerp(a, b, u):
    a = a / (np.linalg.norm(a) + 1e-12)
    b = b / (np.linalg.norm(b) + 1e-12)
    d = float(np.dot(a, b))
    if d < 0:
        b = -b
        d = -d
    if d > 0.9995:
        q = a + u * (b - a)
        return q / (np.linalg.norm(q) + 1e-12)
    th = math.acos(max(-1.0, min(1.0, d)))
    s = math.sin(th)
    return (math.sin((1 - u) * th) / s) * a + (math.sin(u * th) / s) * b


def local_mat(t, r, s):
    x, y, z, w = r / (np.linalg.norm(r) + 1e-12)
    R = np.array([
        [1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
        [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
        [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)],
    ])
    M = np.eye(4)
    M[:3, :3] = R * np.array(s)[None, :]
    M[:3, 3] = t
    return M


def main():
    data = open(PATH, "rb").read()
    jl = struct.unpack_from("<I", data, 12)[0]
    doc = json.loads(data[20:20 + jl].decode("utf-8"))
    boff = 20 + jl
    bl, bt = struct.unpack_from("<II", data, boff)
    blob = data[boff + 8:boff + 8 + bl]
    nodes = doc["nodes"]
    skin = doc["skins"][0]
    joints = skin["joints"]
    nj = len(joints)
    jidx = {n: j for j, n in enumerate(joints)}
    parent = [-1] * nj
    for ni, n in enumerate(nodes):
        for c in n.get("children", []):
            if c in jidx:
                p = ni
                while p >= 0 and p not in jidx:
                    p = next((k for k, nn in enumerate(nodes) if p in nn.get("children", [])), -1)
                parent[jidx[c]] = jidx[p] if p in jidx else -1
    restT = np.zeros((nj, 3))
    restR = np.zeros((nj, 4))
    restS = np.ones((nj, 3))
    for j, ni in enumerate(joints):
        n = nodes[ni]
        restT[j] = n.get("translation", [0, 0, 0])
        q = n.get("rotation", [0, 0, 0, 1])
        restR[j] = q
        restS[j] = n.get("scale", [1, 1, 1])
    ibm = read_accessor(doc, blob, skin["inverseBindMatrices"]).reshape(-1, 4, 4).transpose(0, 2, 1)
    names = [nodes[joints[j]].get("name", "") for j in range(nj)]
    # Build clips.
    clips = []
    for anim in doc["animations"]:
        ch = {}
        dur = 0.0
        for c in anim["channels"]:
            tgt = c["target"]
            if "node" not in tgt or tgt["node"] not in jidx:
                continue
            j = jidx[tgt["node"]]
            path = {"translation": 0, "rotation": 1, "scale": 2}.get(tgt["path"], -1)
            if path < 0:
                continue
            samp = anim["samplers"][c["sampler"]]
            times = read_accessor(doc, blob, samp["input"]).reshape(-1)
            vals = read_accessor(doc, blob, samp["output"])
            dur = max(dur, float(times[-1]))
            ch[(j, path)] = (times, vals)
        clips.append((anim["name"], dur, ch))

    def sample(ch, j, path, t, rest):
        e = ch.get((j, path))
        if e is None:
            return rest
        times, vals = e
        if t <= times[0]:
            v = vals[0]
        elif t >= times[-1]:
            v = vals[-1]
        else:
            hi = int(np.searchsorted(times, t))
            lo = hi - 1
            u = (t - times[lo]) / max(times[hi] - times[lo], 1e-9)
            if path == 1:
                v = qslerp(vals[lo], vals[hi], u)
            else:
                v = vals[lo] + (vals[hi] - vals[lo]) * u
        if path == 0:
            return v[:3]
        if path == 1:
            return v / (np.linalg.norm(v) + 1e-12)
        return v[:3]

    def pose(clip_i, t):
        world = [np.eye(4)] * nj
        order = []
        # topological
        kids = [[] for _ in range(nj)]
        roots = []
        for j in range(nj):
            (kids[parent[j]].append(j) if parent[j] >= 0 else roots.append(j))
        stack = roots[:]
        while stack:
            j = stack.pop()
            order.append(j)
            stack.extend(kids[j])
        ch = None if clip_i < 0 else clips[clip_i][2]
        for j in order:
            T = restT[j].copy()
            R = restR[j].copy()
            S = restS[j].copy()
            if ch is not None:
                T = sample(ch, j, 0, t, T).copy()
                R = sample(ch, j, 1, t, R).copy()
                S = sample(ch, j, 2, t, S).copy()
            if parent[j] < 0 or names[j] in ("root", "Root"):
                T[0] = restT[j][0]
                T[2] = restT[j][2]
            world[j] = world[parent[j]] @ local_mat(T, R, S) if parent[j] >= 0 else local_mat(T, R, S)
        return world

    # Mesh data
    pos = []
    tris = []
    jnt = []
    wgt = []
    base = 0
    for mesh in doc["meshes"]:
        for prim in mesh["primitives"]:
            at = prim["attributes"]
            if "JOINTS_0" not in at:
                continue
            p = read_accessor(doc, blob, at["POSITION"])
            ii = read_accessor(doc, blob, prim["indices"]).astype(int).reshape(-1, 3)
            pos.append(p)
            tris.append(ii + base)
            jnt.append(read_accessor(doc, blob, at["JOINTS_0"]).astype(int))
            wgt.append(read_accessor(doc, blob, at["WEIGHTS_0"]))
            base += len(p)
    pos = np.concatenate(pos)
    tris = np.concatenate(tris)
    jnt = np.concatenate(jnt)
    wgt = np.concatenate(wgt)

    def skin_points(world):
        mats = np.stack([world[j] @ ibm[j] for j in range(nj)])
        out = np.zeros_like(pos)
        for k in range(4):
            w = wgt[:, k:k + 1]
            j = jnt[:, k]
            m = mats[j]
            p = np.concatenate([pos, np.ones((len(pos), 1))], axis=1)
            out += w * np.einsum("nij,nj->ni", m, p)[:, :3]
        return out

    key = ["DEF-thigh.L", "DEF-lower_leg.L", "DEF-hind_foot.L", "DEF-r_toe.L",
           "DEF-thigh.R", "DEF-lower_leg.R", "DEF-hind_foot.R", "DEF-r_toe.R"]
    for ci, (nm, dur, ch) in enumerate(clips):
        print("CLIP", ci, nm, "dur", round(dur, 3))
        for t in (0.0, dur * 0.25, dur * 0.5, dur * 0.75):
            w = pose(ci, t)
            print(" t=%.2f" % t, " ".join("%s=(%.2f,%.2f,%.2f)" % (
                k.replace("DEF-", ""), *w[names.index(k)][:3, 3]) for k in key))
        # motion of toe over clip
        for k in key:
            j = names.index(k)
            ps = []
            for i in range(20):
                ps.append(pose(ci, dur * i / 20.0)[j][:3, 3])
            ps = np.array(ps)
            print("  range %-22s dx=%.3f dy=%.3f dz=%.3f" % (k, *(ps.max(0) - ps.min(0))))
    # Per-clip motion summary: top moving joints and toe z over time.
    for ci, (nm, dur, ch) in enumerate(clips):
        ranges = []
        samples = []
        for i in range(24):
            samples.append(pose(ci, dur * i / 24.0))
        for j in range(nj):
            ps = np.array([s[j][:3, 3] for s in samples])
            r = ps.max(0) - ps.min(0)
            ranges.append((float(np.linalg.norm(r)), names[j], r))
        ranges.sort(reverse=True)
        print("MOTION", nm, "top:", ", ".join("%s=%.2f" % (n, v) for v, n, r in ranges[:10]))
        for keyn in ("DEF-r_toe.L", "DEF-r_toe.R", "DEF-f_toe.L", "DEF-f_toe.R", "DEF-head", "DEF-neck.001"):
            if keyn not in names:
                continue
            j = names.index(keyn)
            ps = np.array([s[j][:3, 3] for s in samples])
            print("  %s z:" % keyn, " ".join("%.2f" % p[2] for p in ps))
        for keyn in ("root", "DEF-spine.001", "DEF-spine.003", "DEF-spine.006", "DEF-neck.004", "DEF-head"):
            if keyn not in names:
                continue
            j = names.index(keyn)
            print("  %s y: " % keyn, " ".join("%.2f" % s[j][1, 3] for s in samples))
            print("  %s z: " % keyn, " ".join("%.2f" % s[j][2, 3] for s in samples))
            # world Y axis of the joint
            print("  %s up:" % keyn, " ".join("%.2f,%.2f" % (s[j][0, 1], s[j][1, 1]) for s in samples))
    # Render side views for selected clips/frames.
    if Image is not None and ImageDraw is not None:
        for ci, (nm, dur, ch) in enumerate(clips):
            for tname, t in (("f00", 0.0), ("f25", dur * 0.25), ("f50", dur * 0.5),
                             ("f75", dur * 0.75)):
                w = pose(ci, t)
                v = skin_points(w)
                for side, sx in (("left", 1), ("right", -1)):
                    if nm not in ("horse_idle", "horse_walk", "horse_run"):
                        continue
                    # view from side; project z (forward) horizontal, y vertical
                    img = Image.new("RGB", (900, 600), (230, 230, 230))
                    dr = ImageDraw.Draw(img)
                    sc = 230.0
                    cx, cy = 450, 520
                    tv = v[tris]
                    order = np.argsort(tv[:, :, 0].mean(1) * (-sx))
                    for ti in order:
                        tri = tv[ti]
                        # depth cull: only outer side (x*sx > 0) plus silhouette shades
                        x = tri[:, 0] * sx
                        if x.mean() < -0.05:
                            continue
                        pts = [(cx + p[2] * sc, cy - p[1] * sc) for p in tri]
                        shade = int(70 + 120 * max(0.0, min(1.0, x.mean() + 0.2)))
                        dr.polygon(pts, fill=(shade, shade, shade + 10))
                        if ti % 7 == 0:
                            dr.line(pts + [pts[0]], fill=(20, 20, 20), width=1)
                    # skeleton overlay
                    for k in key:
                        j = names.index(k)
                        p = w[j][:3, 3]
                        col = (255, 0, 0) if k.endswith(".R") else (0, 0, 255)
                        px, py = cx + p[2] * sc, cy - p[1] * sc
                        dr.ellipse([px - 4, py - 4, px + 4, py + 4], fill=col)
                    img.save("build/tests/horse_pose_%s_%s_%s.png" % (nm, tname, side))


main()
