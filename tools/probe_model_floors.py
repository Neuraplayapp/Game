#!/usr/bin/env python3
"""Probe a GLB/GLTF model for walkable floor heights (engine world space).

The engine centres imported meshes on their bounds centre, so:
  world = local - bounds_centre + instance_position

Usage:
  python tools/probe_model_floors.py <model.glb|model.gltf> [instY] [instX] [instZ]
Prints world bounds and a top-down map of the first surface hit from above.
"""
import json
import os
import struct
import sys

import numpy as np


def load_model(path):
    if path.lower().endswith(".gltf"):
        j = json.load(open(path, "r", encoding="utf-8"))
        base = os.path.dirname(path)
        buf = open(os.path.join(base, j["buffers"][0]["uri"]), "rb").read()
    else:
        data = open(path, "rb").read()
        jl = struct.unpack_from("<I", data, 12)[0]
        j = json.loads(data[20:20 + jl])
        boff = 20 + jl + 8
        buf = data[boff:]

    def acc(i):
        a = j["accessors"][i]
        bv = j["bufferViews"][a["bufferView"]]
        start = bv.get("byteOffset", 0) + a.get("byteOffset", 0)
        comp = {5126: ("f4", 4), 5123: ("u2", 2), 5125: ("u4", 4), 5121: ("u1", 1)}[a["componentType"]]
        ncomp = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4}[a["type"]]
        stride = bv.get("byteStride", comp[1] * ncomp)
        if stride != comp[1] * ncomp:
            raise RuntimeError("interleaved accessor not supported")
        return np.frombuffer(buf, dtype=comp[0], count=a["count"] * ncomp,
                             offset=start).reshape(a["count"], ncomp)

    verts = []
    faces = []
    base_index = 0
    for m in j.get("meshes", []):
        for pr in m.get("primitives", []):
            if "indices" not in pr:
                continue
            pos = acc(pr["attributes"]["POSITION"]).astype(np.float64)
            idx = acc(pr["indices"]).reshape(-1, 3).astype(np.int64)
            verts.append(pos)
            faces.append(idx + base_index)
            base_index += len(pos)
    return np.concatenate(verts), np.concatenate(faces)


def main():
    path = sys.argv[1]
    iy = float(sys.argv[2]) if len(sys.argv) > 2 else 0.0
    ix = float(sys.argv[3]) if len(sys.argv) > 3 else 0.0
    iz = float(sys.argv[4]) if len(sys.argv) > 4 else 0.0
    v, f = load_model(path)
    lo = v.min(0)
    hi = v.max(0)
    c = (lo + hi) * 0.5
    v = v - c + np.array([ix, iy, iz], float)
    lo = v.min(0)
    hi = v.max(0)
    print("world bounds", np.round(lo, 2), np.round(hi, 2))
    v0 = v[f[:, 0]]
    e1 = v[f[:, 1]] - v0
    e2 = v[f[:, 2]] - v0

    def ray_top(x, z):
        o = np.array([x, hi[1] + 1.0, z])
        d = np.array([0.0, -1.0, 0.0])
        pv = np.cross(d, e2)
        det = (e1 * pv).sum(1)
        ok = np.abs(det) > 1e-12
        inv = np.where(ok, 1.0 / np.where(ok, det, 1.0), 0.0)
        tv = o - v0
        u = (tv * pv).sum(1) * inv
        qv = np.cross(tv, e1)
        vv = (qv * d).sum(1) * inv
        t = (qv * e2).sum(1) * inv
        hit = ok & (u >= 0) & (u <= 1) & (vv >= 0) & (u + vv <= 1) & (t > 1e-4) & (t < hi[1] - lo[1] + 2.0)
        if not hit.any():
            return None
        return o[1] - t[hit].min()

    span_x = hi[0] - lo[0]
    span_z = hi[2] - lo[2]
    step = max(1.0, max(span_x, span_z) / 14.0)
    nx = int(span_x / step) + 1
    nz = int(span_z / step) + 1
    print(f"height map step={step:.2f} cols x {lo[0]:.1f}..{hi[0]:.1f} rows z {lo[2]:.1f}..{hi[2]:.1f}")
    for r in range(nz):
        z = lo[2] + 0.5 + r * step
        row = ""
        for cc in range(nx):
            x = lo[0] + 0.5 + cc * step
            y = ray_top(x, z)
            row += "  .  " if y is None else f"{y:5.1f}"
        print(f"z={z:6.1f} {row}")


if __name__ == "__main__":
    main()
