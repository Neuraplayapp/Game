"""Recenter horse_realistic clips around the bind pose and assign semantic names.

The original retarget mapped each clip's frame 0 (a stride extreme) onto the
bind pose, biasing every limb toward that frame's phase: the left legs swung
mostly forward and the right legs mostly backward, over-extending the right
hind leg and tearing its flank. Here every joint's world rotation is re-centred
on its bind orientation so gaits oscillate around a neutral stance.
"""
import json
import math
import struct
import sys

import numpy as np

SRC = sys.argv[1] if len(sys.argv) > 1 else "assets_src/rigged/horse_realistic/horse_realistic.glb"
DST = sys.argv[2] if len(sys.argv) > 2 else SRC

NCOMP = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}
CFMT = {5126: ("f", 4), 5123: ("H", 2), 5121: ("B", 1), 5125: ("I", 4)}


def read_accessor(doc, blob, idx):
    acc = doc["accessors"][idx]
    bv = doc["bufferViews"][acc["bufferView"]]
    fmt, size = CFMT[acc["componentType"]]
    nc = NCOMP[acc["type"]]
    stride = bv.get("byteStride", size * nc)
    off = bv.get("byteOffset", 0) + acc.get("byteOffset", 0)
    out = np.zeros((acc["count"], nc), dtype=np.float64)
    for i in range(acc["count"]):
        out[i] = struct.unpack_from("<" + fmt * nc, blob, off + i * stride)
    return out


def acc_off(doc, idx):
    acc = doc["accessors"][idx]
    bv = doc["bufferViews"][acc["bufferView"]]
    fmt, size = CFMT[acc["componentType"]]
    nc = NCOMP[acc["type"]]
    stride = bv.get("byteStride", size * nc)
    off = bv.get("byteOffset", 0) + acc.get("byteOffset", 0)
    return off, stride, fmt, nc


def mat_from_trs(t, r, s):
    x, y, z, w = r / (np.linalg.norm(r) + 1e-12)
    R = np.array([
        [1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
        [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
        [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)],
    ])
    M = np.eye(4)
    M[:3, :3] = R * np.asarray(s)[None, :]
    M[:3, 3] = np.asarray(t)
    return M


def rot_from_mat(M):
    R = M[:3, :3].copy()
    for k in range(3):
        R[:, k] /= max(np.linalg.norm(R[:, k]), 1e-12)
    return R


def quat_from_mat(R):
    tr = R[0, 0] + R[1, 1] + R[2, 2]
    if tr > 0:
        s = math.sqrt(tr + 1.0) * 2.0
        q = [(R[2, 1] - R[1, 2]) / s, (R[0, 2] - R[2, 0]) / s,
             (R[1, 0] - R[0, 1]) / s, 0.25 * s]
    elif R[0, 0] > R[1, 1] and R[0, 0] > R[2, 2]:
        s = math.sqrt(1.0 + R[0, 0] - R[1, 1] - R[2, 2]) * 2.0
        q = [0.25 * s, (R[0, 1] + R[1, 0]) / s, (R[0, 2] + R[2, 0]) / s,
             (R[2, 1] - R[1, 2]) / s]
    elif R[1, 1] > R[2, 2]:
        s = math.sqrt(1.0 + R[1, 1] - R[0, 0] - R[2, 2]) * 2.0
        q = [(R[0, 1] + R[1, 0]) / s, 0.25 * s, (R[1, 2] + R[2, 1]) / s,
             (R[0, 2] - R[2, 0]) / s]
    else:
        s = math.sqrt(1.0 + R[2, 2] - R[0, 0] - R[1, 1]) * 2.0
        q = [(R[0, 2] + R[2, 0]) / s, (R[1, 2] + R[2, 1]) / s, 0.25 * s,
             (R[1, 0] - R[0, 1]) / s]
    q = np.asarray(q)
    return q / (np.linalg.norm(q) + 1e-12)


def mat_from_quat(q):
    x, y, z, w = q / (np.linalg.norm(q) + 1e-12)
    return np.array([
        [1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
        [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
        [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)],
    ])


def avg_quat(qs):
    A = np.zeros((4, 4))
    for q in qs:
        A += np.outer(q, q)
    vals, vecs = np.linalg.eigh(A)
    q = vecs[:, int(np.argmax(vals))]
    return q / (np.linalg.norm(q) + 1e-12)


def main():
    data = open(SRC, "rb").read()
    jl = struct.unpack_from("<I", data, 12)[0]
    doc = json.loads(data[20:20 + jl].decode("utf-8"))
    boff = 20 + jl
    bl, _ = struct.unpack_from("<II", data, boff)
    blob = bytearray(data[boff + 8:boff + 8 + bl])
    nodes = doc["nodes"]
    skin = doc["skins"][0]
    joints = skin["joints"]
    nj = len(joints)
    jidx = {n: j for j, n in enumerate(joints)}
    npar = [-1] * len(nodes)
    for ni, n in enumerate(nodes):
        for c in n.get("children", []):
            npar[c] = ni
    parent = [-1] * nj
    kids = [[] for _ in range(nj)]
    for j, ni in enumerate(joints):
        p = npar[ni]
        while p >= 0 and p not in jidx:
            p = npar[p]
        parent[j] = jidx[p] if p in jidx else -1
        if parent[j] >= 0:
            kids[parent[j]].append(j)
    order = []
    stack = [j for j in range(nj) if parent[j] < 0]
    while stack:
        j = stack.pop()
        order.append(j)
        stack.extend(kids[j])
    assert len(order) == nj, (len(order), nj)
    restT = np.zeros((nj, 3))
    restR = np.zeros((nj, 4))
    restS = np.ones((nj, 3))
    for j, ni in enumerate(joints):
        n = nodes[ni]
        restT[j] = n.get("translation", [0, 0, 0])
        restR[j] = n.get("rotation", [0, 0, 0, 1])
        restS[j] = n.get("scale", [1, 1, 1])
    restWorld = [np.eye(4) for _ in range(nj)]
    for j in order:
        L = mat_from_trs(restT[j], restR[j], restS[j])
        restWorld[j] = restWorld[parent[j]] @ L if parent[j] >= 0 else L
    restRot = [rot_from_mat(restWorld[j]) for j in range(nj)]
    names = [nodes[joints[j]].get("name", "") for j in range(nj)]

    # Identify clips by leg motion before renaming.
    def toe_range(anim, joint_name):
        if joint_name not in names:
            return 0.0
        j = names.index(joint_name)
        ch = None
        for c in anim["channels"]:
            tgt = c["target"]
            if tgt.get("node") == joints[j] and tgt["path"] == "rotation":
                ch = c
                break
        if ch is None:
            return 0.0
        # Approximate amplitude from local rotation range; good enough to classify.
        vals = read_accessor(doc, blob, anim["samplers"][ch["sampler"]]["output"])
        q0 = vals[0] / (np.linalg.norm(vals[0]) + 1e-12)
        return max(2.0 * math.acos(min(1.0, abs(float(np.dot(v / (np.linalg.norm(v) + 1e-12), q0)))))
                   for v in vals)

    # Sample times are shared by every channel of a clip.
    anims = doc["animations"]
    cur_names = [a.get("name", "") for a in anims]
    if "horse_run" in cur_names:
        # Old mapping: clip 3 is the idle (smallest leg motion), clip 0 walk,
        # clip 2 run/gallop, clip 1 open-mouth variant.
        by_motion = sorted(range(len(anims)),
                           key=lambda i: toe_range(anims[i], "DEF-r_toe.L"))
        idle_i = by_motion[0]
        # Non-idle clips: the two largest are walk and gallop; eat shares walk motion.
        if len(anims) == 4:
            rename = {idle_i: "horse_idle"}
            # old indexes known from the original retarget
            rename[0] = "horse_walk"
            rename[1] = "horse_eat"
            rename[2] = "horse_run"
            for i, nm in rename.items():
                anims[i]["name"] = nm
        print("[fix_horse] renamed", cur_names, "->", [a.get("name") for a in anims])

    for ai, anim in enumerate(anims):
        # Gather channels by joint/path.
        channels = {}
        times = None
        for c in anim["channels"]:
            tgt = c["target"]
            if "node" not in tgt or tgt["node"] not in jidx:
                continue
            j = jidx[tgt["node"]]
            path = {"translation": 0, "rotation": 1, "scale": 2}.get(tgt["path"], -1)
            if path < 0:
                continue
            samp = anim["samplers"][c["sampler"]]
            t = read_accessor(doc, blob, samp["input"]).reshape(-1)
            if times is None:
                times = t
            channels[(j, path)] = (c["sampler"], read_accessor(doc, blob, samp["output"]))
        if times is None:
            continue
        nf = len(times)
        T = np.tile(restT[None, :, :], (nf, 1, 1))
        R = np.tile(restR[None, :, :], (nf, 1, 1))
        S = np.tile(restS[None, :, :], (nf, 1, 1))
        for (j, path), (samp, vals) in channels.items():
            if len(vals) != nf:
                # resample would only be needed for mismatched clips; assert instead
                raise SystemExit("channel sample count mismatch in %s" % anim.get("name"))
            if path == 0:
                T[:, j, :] = vals[:, :3]
            elif path == 1:
                R[:, j, :] = vals[:, :4]
            else:
                S[:, j, :] = vals[:, :3]
        # FK per frame.
        worldRot = np.zeros((nf, nj, 3, 3))
        for fi in range(nf):
            world = [np.eye(4) for _ in range(nj)]
            for j in order:
                L = mat_from_trs(T[fi, j], R[fi, j], S[fi, j])
                world[j] = world[parent[j]] @ L if parent[j] >= 0 else L
                worldRot[fi, j] = rot_from_mat(world[j])
        # Per-joint correction that maps the time-average world rotation to rest.
        newLocal = np.zeros((nf, nj, 4))
        worldRotNew = np.zeros((nf, nj, 3, 3))
        for j in range(nj):
            qs = [quat_from_mat(worldRot[fi, j]) for fi in range(nf)]
            avg = mat_from_quat(avg_quat(qs))
            corr = restRot[j] @ avg.T
            for fi in range(nf):
                worldRotNew[fi, j] = corr @ worldRot[fi, j]
        for fi in range(nf):
            for j in order:
                p = parent[j]
                Lr = worldRotNew[fi, p].T @ worldRotNew[fi, j] if p >= 0 else worldRotNew[fi, j]
                q = quat_from_mat(Lr)
                if fi > 0 and float(np.dot(q, newLocal[fi - 1, j])) < 0.0:
                    q = -q
                newLocal[fi, j] = q
        # Write into rotation accessors.
        for j in range(nj):
            if (j, 1) not in channels:
                continue
            samp = channels[(j, 1)][0]
            outIdx = anim["samplers"][samp]["output"]
            off, stride, fmt, nc = acc_off(doc, outIdx)
            assert fmt == "f" and nc == 4
            for fi in range(nf):
                struct.pack_into("<4f", blob, off + fi * stride, *newLocal[fi, j].tolist())
        print("[fix_horse] %s frames=%d recentered" % (anim.get("name"), nf))

    # Rebuild GLB with updated JSON and binary blob.
    new_json = json.dumps(doc, separators=(",", ":")).encode("utf-8")
    pad = (4 - (len(new_json) % 4)) % 4
    new_json += b" " * pad
    total = 12 + 8 + len(new_json) + 8 + len(blob)
    out = bytearray()
    out += struct.pack("<III", 0x46546C67, 2, total)
    out += struct.pack("<II", len(new_json), 0x4E4F534A)
    out += new_json
    out += struct.pack("<II", len(blob), 0x004E4942)
    out += blob
    with open(DST, "wb") as f:
        f.write(out)
    print("[fix_horse] wrote", DST, "bytes", len(out))


main()
