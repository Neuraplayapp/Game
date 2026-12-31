"""Automated placement/grounding assertions for imported structure templates.

Checks the temple/keep pack instances in projects/templates:
- world base (after the engine's bbox-centre recentring) sits at or below the
  flat terrain height (no floating above terrain on pillars),
- no open undercroft exists under the interior floor (solid plinth coverage),
- the dominant walkable floor of the great hall is within tolerance of terrain.

Usage: python tools/grounding_assert.py
"""
import json
import struct
import sys

import numpy as np

ROOT = "."


def glb_tris(path):
    data = open(path, "rb").read()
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

    tris = []
    for mesh in doc["meshes"]:
        for prim in mesh["primitives"]:
            pos = acc(prim["attributes"]["POSITION"])
            idx = acc(prim["indices"]).astype(int).reshape(-1, 3)
            tris.append(pos[idx])
    return np.concatenate(tris)


def check(name, template, glb, mode):
    scene = json.load(open(template))
    inst = scene["instances"][0]
    ty = inst["transform"][13]
    tri = glb_tris(glb)
    raw_min, raw_max = tri[:, :, 1].min(), tri[:, :, 1].max()
    center = (raw_min + raw_max) * 0.5
    # Engine loadMesh recentres by bbox centre; instance Y then places it.
    world_y = tri[:, :, 1] - center + ty
    base_y = float(world_y.min())
    terrain = 0.0
    base_gap = base_y - terrain
    ok = base_gap <= 0.05
    if mode == "floor":
        n = np.cross(tri[:, 1] - tri[:, 0], tri[:, 2] - tri[:, 0])
        area = np.linalg.norm(n, axis=1) * 0.5
        ny = n[:, 1] / np.maximum(np.linalg.norm(n, axis=1), 1e-9)
        wy = world_y.mean(1)
        up = (ny > 0.9) & (area > 0.01)
        floors = []
        for y, a in zip(wy[up], area[up]):
            floors.append((float(y), float(a)))
        buckets = {}
        for y, a in floors:
            k = round(y, 1)
            buckets[k] = buckets.get(k, 0.0) + a
        best_y, best_a = max(buckets.items(), key=lambda kv: kv[1])
        floor_gap = best_y - terrain
        ok = ok and abs(floor_gap) < 0.15 and best_a > 250.0
        print("[grounding] %s base_y=%.3f terrain=%.3f gap=%.3f dominant_floor_y=%.3f "
              "area=%.1f m2 -> %s" % (name, base_y, terrain, base_gap, best_y, best_a,
                                      "PASS" if ok else "FAIL"))
    elif mode == "plinth":
        # Solid foundation coverage in the vertical band above terrain up to
        # the floor top (no walkable undercroft).
        band = (world_y.max(1) > terrain + 0.1) & (world_y.min(1) < terrain + 2.6)
        t = tri[band]
        xz = t[:, :, [0, 2]]
        lo = xz.min(1)
        hi = xz.max(1)
        xmin, xmax = float(xz[:, :, 0].min()), float(xz[:, :, 0].max())
        zmin, zmax = float(xz[:, :, 1].min()), float(xz[:, :, 1].max())
        N = 64
        cover = np.zeros((N, N), dtype=bool)
        def cell(v, lo0, hi0):
            return np.clip(((v - lo0) / max(hi0 - lo0, 1e-6) * (N - 1)).astype(int), 0, N - 1)
        ix0 = cell(lo[:, 0], xmin, xmax)
        ix1 = cell(hi[:, 0], xmin, xmax)
        iz0 = cell(lo[:, 1], zmin, zmax)
        iz1 = cell(hi[:, 1], zmin, zmax)
        for a0, a1, b0, b1 in zip(ix0, ix1, iz0, iz1):
            cover[b0:b1 + 1, a0:a1 + 1] = True
        # Interior footprint only (leave the outer wall ring out).
        m = 4
        cov = float(cover[m:N - m, m:N - m].mean())
        ok = ok and cov >= 0.90
        print("[grounding] %s base_y=%.3f terrain=%.3f gap=%.3f under_floor_coverage=%.1f%% "
              "-> %s" % (name, base_y, terrain, base_gap, cov * 100.0,
                         "PASS" if ok else "FAIL"))
    else:
        print("[grounding] %s base_y=%.3f terrain=%.3f gap=%.3f -> %s" % (
            name, base_y, terrain, base_gap, "PASS" if ok else "FAIL"))
    return ok


def main():
    ok = True
    ok &= check("gothic_library", "projects/templates/gothic_library.scene.json",
                "assets_src/packs/zzzz_gothic_library/gothic_library.glb", "plinth")
    ok &= check("great_hall", "projects/templates/great_hall.scene.json",
                "assets_src/packs/zzzz_classic_great_hall/classic_great_hall.glb", "floor")
    print("[grounding] templates=2 -> %s" % ("PASS" if ok else "FAIL"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
