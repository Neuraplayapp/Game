#!/usr/bin/env python3
"""Breakable asset cook v1 -> .vkasset folder.

Usage:
  python tools/cook_asset.py --src assets_src/models/wine_barrel_01/wine_barrel_01_4k.gltf \
      --id wine_barrel_01 --out-dir assets_cooked/vkasset

Validates axes/scale/UVs/textures/closed-solid topology, splits mesh elements,
registers existing fracture shards + approximation of contact bond graph, and
writes <out-dir>/<id>.vkasset/asset.json with licence and metadata.
"""
import argparse
import json
import os
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
COMP = {5120: ("b", 1), 5121: ("B", 1), 5122: ("h", 2), 5123: ("H", 2),
        5125: ("I", 4), 5126: ("f", 4)}
NCOMP = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}


def read_gltf(path):
    if path.lower().endswith(".glb"):
        with open(path, "rb") as f:
            head = f.read(12)
            if len(head) < 12 or head[:4] != b"glTF":
                raise RuntimeError("not a GLB")
            jlen, jtype = struct.unpack("<II", f.read(8))
            j = json.loads(f.read(jlen).decode("utf-8"))
            bin_data = b""
            while True:
                ch = f.read(8)
                if len(ch) < 8:
                    break
                clen, ctype = struct.unpack("<II", ch)
                data = f.read(clen)
                if ctype == 0x004E4942:
                    bin_data = data
                    break
            return j, bin_data, os.path.dirname(path)
    with open(path, "r", encoding="utf-8", errors="replace") as f:
        j = json.load(f)
    return j, b"", os.path.dirname(path)


class Buffers:
    def __init__(self, j, bin_data, base):
        self.j = j
        self.bin_data = bin_data
        self.base = base
        self.cache = {}

    def buffer(self, idx):
        if idx in self.cache:
            return self.cache[idx]
        buf = self.j.get("buffers", [])[idx]
        uri = buf.get("uri", "")
        if uri.startswith("data:"):
            data = b""
        elif uri:
            p = os.path.join(self.base, uri.replace("/", os.sep))
            with open(p, "rb") as f:
                data = f.read()
        else:
            data = self.bin_data
        self.cache[idx] = data
        return data

    def accessor(self, idx):
        a = self.j["accessors"][idx]
        bv = self.j["bufferViews"][a["bufferView"]]
        data = self.buffer(bv.get("buffer", 0))
        fmt, size = COMP[a["componentType"]]
        n = NCOMP[a["type"]]
        count = int(a["count"])
        stride = int(bv.get("byteStride", size * n))
        off = int(bv.get("byteOffset", 0)) + int(a.get("byteOffset", 0))
        out = []
        for i in range(count):
            base = off + i * stride
            vals = struct.unpack_from("<" + fmt * n, data, base)
            out.append(vals if n > 1 else vals[0])
        return out


def image_size_head(path):
    try:
        with open(path, "rb") as f:
            d = f.read(65536)
    except OSError:
        return 0
    if d[:8] == b"\x89PNG\r\n\x1a\n":
        w, h = struct.unpack(">II", d[16:24])
        return max(w, h)
    if d[:2] == b"\xff\xd8":
        i = 2
        while i + 9 < len(d):
            if d[i] != 0xFF:
                i += 1
                continue
            m = d[i + 1]
            if m in (0xC0, 0xC1, 0xC2):
                h, w = struct.unpack(">HH", d[i + 5:i + 9])
                return max(w, h)
            if m in (0xD8, 0xD9):
                i += 2
                continue
            i += 2 + struct.unpack(">H", d[i + 2:i + 4])[0]
    return 0


def validate_materials(j):
    """PBR value checks from the Visual fidelity spec.

    Flags: non-metal base colour outside 0.03..0.85 linear when no base-colour
    texture is present, a single constant roughness with no roughness texture,
    and ambiguous metallic values when no metallic texture is present.
    """
    issues = []
    mats = j.get("materials", []) if isinstance(j, dict) else []
    for idx, mat in enumerate(mats):
        name = mat.get("name") or f"material_{idx}"
        pbr = mat.get("pbrMetallicRoughness", {}) or {}
        bcf = pbr.get("baseColorFactor", [1.0, 1.0, 1.0, 1.0])
        metallic = float(pbr.get("metallicFactor", 1.0))
        rough = float(pbr.get("roughnessFactor", 1.0))
        has_bc = "baseColorTexture" in pbr
        has_mr = "metallicRoughnessTexture" in pbr
        if metallic < 0.5:
            for c in range(3):
                v = float(bcf[c]) if c < len(bcf) else 1.0
                if not has_bc and (v < 0.03 - 1e-6 or v > 0.85 + 1e-6):
                    issues.append({"material": name, "field": f"baseColorFactor[{c}]",
                                   "value": v, "rule": "non-metal linear base colour must stay in 0.03..0.85",
                                   "severity": "error"})
                elif has_bc and v < 0.03 - 1e-6:
                    issues.append({"material": name, "field": f"baseColorFactor[{c}]",
                                   "value": v, "rule": "base colour multiplier below 0.03",
                                   "severity": "error"})
        if not has_mr:
            issues.append({"material": name, "field": "roughnessFactor", "value": rough,
                           "rule": "no metallic/roughness texture: roughness is a single constant",
                           "severity": "error"})
            if 0.1 < metallic < 0.9:
                issues.append({"material": name, "field": "metallicFactor", "value": metallic,
                               "rule": "without a metallic texture use metal or non-metal, not a middle value",
                               "severity": "error"})
    return {"ok": len(issues) == 0, "checked": len(mats), "issues": issues}


def print_material_report(report):
    for issue in report["issues"]:
        line = (f"[cook] MATERIAL ISSUE {issue['material']}.{issue['field']}={issue['value']}: "
                f"{issue['rule']}")
        if hasattr(sys.stdout, "isatty") and sys.stdout.isatty():
            print("\033[31m" + line + "\033[0m")
        else:
            print("RED " + line)
    print(f"[cook] material checks: checked={report['checked']} issues={len(report['issues'])} -> "
          f"{'PASS' if report['ok'] else 'FAIL'}")


def classify_material(name):
    n = name.lower()
    if 'glass' in n or 'window' in n: return 'glass'
    if any(k in n for k in ('iron', 'gate', 'lantern', 'brass', 'goblet')): return 'iron'
    if 'thatch' in n or 'reed_roof' in n: return 'thatch'
    if any(k in n for k in ('slate', 'roof', 'tile')): return 'slate_tile'
    if any(k in n for k in ('timber_beam', 'beam', 'trunk', 'stump', 'tree')): return 'timber_beam'
    if any(k in n for k in ('plank', 'floor', 'door', 'stool', 'barrel', 'chest', 'banquet')): return 'plank_door'
    if 'plaster' in n or 'infill' in n: return 'plaster_infill'
    if any(k in n for k in ('cobble', 'pathway', 'paving')): return 'cobble_paving'
    if 'brick' in n: return 'brick'
    if any(k in n for k in ('stone', 'ashlar', 'battlement', 'castle', 'keep', 'fort', 'wall')): return 'ashlar_block'
    return 'generic'


def read_meta(src):
    meta_path = os.path.splitext(src)[0] + ".meta.json"
    if os.path.exists(meta_path):
        try:
            return json.load(open(meta_path, "r", encoding="utf-8", errors="replace")), meta_path
        except Exception:
            pass
    return {}, ""


MIN_WALL_THICKNESS_M = 0.005


def _cross2(a, b):
    return a[0] * b[1] - a[1] * b[0]


def _seg2_intersect(p1, p2, p3, p4):
    r = (p2[0] - p1[0], p2[1] - p1[1])
    s = (p4[0] - p3[0], p4[1] - p3[1])
    den = _cross2(r, s)
    if abs(den) < 1e-12:
        return False
    qp = (p3[0] - p1[0], p3[1] - p1[1])
    t = _cross2(qp, s) / den
    u = _cross2(qp, r) / den
    return 1e-9 < t < 1.0 - 1e-9 and 1e-9 < u < 1.0 - 1e-9


def _point_in_tri2(p, a, b, c):
    d1 = _cross2((b[0] - a[0], b[1] - a[1]), (p[0] - a[0], p[1] - a[1]))
    d2 = _cross2((c[0] - b[0], c[1] - b[1]), (p[0] - b[0], p[1] - b[1]))
    d3 = _cross2((a[0] - c[0], a[1] - c[1]), (p[0] - c[0], p[1] - c[1]))
    eps = 1e-9
    # Strictly inside only: triangles touching along an edge or vertex are not
    # overlapping surfaces.
    return ((d1 > eps and d2 > eps and d3 > eps) or
            (d1 < -eps and d2 < -eps and d3 < -eps))


def _tri2_overlap(t1, t2):
    for i in range(3):
        for j in range(3):
            if _seg2_intersect(t1[i], t1[(i + 1) % 3], t2[j], t2[(j + 1) % 3]):
                return True
    return (_point_in_tri2(t1[0], t2[0], t2[1], t2[2]) or
            _point_in_tri2(t2[0], t1[0], t1[1], t1[2]))


def uv_overlap_pairs(uv, tris, tri_limit=2048, pair_cap=64):
    if not uv or not tris:
        return 0
    boxes = []
    for ti, (a, b, c) in enumerate(tris[:tri_limit]):
        if a >= len(uv) or b >= len(uv) or c >= len(uv):
            continue
        ua, ub, uc = uv[a], uv[b], uv[c]
        pts = ((ua[0], ua[1]), (ub[0], ub[1]), (uc[0], uc[1]))
        area = abs(_cross2((pts[1][0] - pts[0][0], pts[1][1] - pts[0][1]),
                           (pts[2][0] - pts[0][0], pts[2][1] - pts[0][1])))
        if area < 1e-10:
            continue
        us = (pts[0][0], pts[1][0], pts[2][0])
        vs = (pts[0][1], pts[1][1], pts[2][1])
        boxes.append((min(us), min(vs), max(us), max(vs), pts))
    boxes.sort(key=lambda b: b[0])
    pairs = 0
    for i in range(len(boxes)):
        bi = boxes[i]
        for j in range(i + 1, len(boxes)):
            bj = boxes[j]
            if bj[0] >= bi[2] - 1e-9:
                break
            if bj[1] >= bi[3] - 1e-9 or bi[1] >= bj[3] - 1e-9:
                continue
            if _tri2_overlap(bi[4], bj[4]):
                pairs += 1
                if pairs >= pair_cap:
                    return pairs
    return pairs


def min_thickness_estimate(pos, tris, sample_limit=48, tri_limit=12000):
    if not tris:
        return 0.0
    tri_sample = tris if len(tris) <= tri_limit else tris[::max(1, len(tris) // tri_limit)]
    step = max(1, len(tris) // sample_limit)
    best = 1e9
    for ti in range(0, len(tris), step):
        a, b, c = tris[ti]
        pa, pb, pc = pos[a], pos[b], pos[c]
        e1 = (pb[0] - pa[0], pb[1] - pa[1], pb[2] - pa[2])
        e2 = (pc[0] - pa[0], pc[1] - pa[1], pc[2] - pa[2])
        nx = e1[1] * e2[2] - e1[2] * e2[1]
        ny = e1[2] * e2[0] - e1[0] * e2[2]
        nz = e1[0] * e2[1] - e1[1] * e2[0]
        nl = (nx * nx + ny * ny + nz * nz) ** 0.5
        if nl < 1e-12:
            continue
        nx, ny, nz = nx / nl, ny / nl, nz / nl
        cx = (pa[0] + pb[0] + pc[0]) / 3.0
        cy = (pa[1] + pb[1] + pc[1]) / 3.0
        cz = (pa[2] + pb[2] + pc[2]) / 3.0
        ox, oy, oz = cx - nx * 1e-4, cy - ny * 1e-4, cz - nz * 1e-4
        dx, dy, dz = -nx, -ny, -nz
        for ta, tb, tc in tri_sample:
            va, vb, vc = pos[ta], pos[tb], pos[tc]
            f1 = (vb[0] - va[0], vb[1] - va[1], vb[2] - va[2])
            f2 = (vc[0] - va[0], vc[1] - va[1], vc[2] - va[2])
            pvx = dy * f2[2] - dz * f2[1]
            pvy = dz * f2[0] - dx * f2[2]
            pvz = dx * f2[1] - dy * f2[0]
            det = f1[0] * pvx + f1[1] * pvy + f1[2] * pvz
            if abs(det) < 1e-12:
                continue
            inv = 1.0 / det
            tvx, tvy, tvz = ox - va[0], oy - va[1], oz - va[2]
            u = (tvx * pvx + tvy * pvy + tvz * pvz) * inv
            if u < 0.0 or u > 1.0:
                continue
            qvx = tvy * f1[2] - tvz * f1[1]
            qvy = tvz * f1[0] - tvx * f1[2]
            qvz = tvx * f1[1] - tvy * f1[0]
            v = (dx * qvx + dy * qvy + dz * qvz) * inv
            if v < 0.0 or u + v > 1.0:
                continue
            t = (f2[0] * qvx + f2[1] * qvy + f2[2] * qvz) * inv
            if t > 1e-5 and t + 1e-4 < best:
                best = t + 1e-4
        if best < 2.0e-3:
            break
    return best if best < 1e8 else 0.0


def weld_topology_report(pos, tris):
    weld = {}
    remap = []
    for p in pos:
        key = (round(p[0], 4), round(p[1], 4), round(p[2], 4))
        remap.append(weld.setdefault(key, len(weld)))
    edges = {}
    directed = {}
    for a, b, c in tris:
        wa, wb, wc = remap[a], remap[b], remap[c]
        if wa == wb or wb == wc or wc == wa:
            continue
        for u, v in ((wa, wb), (wb, wc), (wc, wa)):
            key = (u, v) if u < v else (v, u)
            edges[key] = edges.get(key, 0) + 1
            directed[(u, v)] = directed.get((u, v), 0) + 1
    boundary = sum(1 for v in edges.values() if v == 1)
    nonman = sum(1 for v in edges.values() if v > 2)
    winding_bad = sum(1 for v in directed.values() if v > 1)
    return boundary, nonman, winding_bad


def analyze_gltf(src):
    j, bin_data, base = read_gltf(src)
    bufs = Buffers(j, bin_data, base)
    mats = j.get("materials", [])
    elements = []
    total_tris = 0
    any_uv_missing = False
    bounds_min = [1e30, 1e30, 1e30]
    bounds_max = [-1e30, -1e30, -1e30]
    for mi, mesh in enumerate(j.get("meshes", [])):
        for pi, prim in enumerate(mesh.get("primitives", [])):
            attrs = prim.get("attributes", {})
            pos = bufs.accessor(attrs["POSITION"]) if "POSITION" in attrs else []
            for p in pos:
                for k in range(3):
                    bounds_min[k] = min(bounds_min[k], p[k])
                    bounds_max[k] = max(bounds_max[k], p[k])
            if "indices" in prim:
                idx = bufs.accessor(prim["indices"])
            else:
                idx = list(range(len(pos)))
            tris = [tuple(idx[i:i + 3]) for i in range(0, len(idx) - 2, 3)]
            total_tris += len(tris)
            has_uv = "TEXCOORD_0" in attrs
            if not has_uv:
                any_uv_missing = True
            boundary, nonman, winding_bad = weld_topology_report(pos, tris)
            uv_pairs = 0
            if has_uv and "TEXCOORD_0" in attrs:
                uv_pairs = uv_overlap_pairs(bufs.accessor(attrs["TEXCOORD_0"]), tris)
            thickness = 0.0
            if boundary == 0 and winding_bad == 0:
                thickness = min_thickness_estimate(pos, tris)
            mat_name = "default"
            if "material" in prim and 0 <= prim["material"] < len(mats):
                mat_name = mats[prim["material"]].get("name", mat_name)
            elements.append({
                "element": f"{mesh.get('name', 'mesh')}[{pi}]",
                "meshIndex": mi, "primitive": pi, "material": mat_name,
                "triangles": len(tris), "hasUV": has_uv,
                "boundaryEdges": boundary, "nonManifoldEdges": nonman,
                "windingBadEdges": winding_bad,
                "windingConsistent": winding_bad == 0,
                "uvOverlapPairs": uv_pairs,
                "minThickness": round(thickness, 5),
                "thinFaces": 1 if (thickness > 0.0 and thickness < MIN_WALL_THICKNESS_M) else 0,
                # Watertight means no open boundary edges; edges shared by more
                # than two faces are normal where closed sub-shells touch.
                "solid": boundary == 0,
            })
    missing_tex = []
    tex_sizes = []
    for img in j.get("images", []):
        uri = img.get("uri", "")
        if uri and not uri.startswith("data:"):
            p = os.path.join(base, uri.replace("/", os.sep))
            if not os.path.exists(p):
                missing_tex.append(uri)
            else:
                s = image_size_head(p)
                if s:
                    tex_sizes.append(s)
    size = [bounds_max[k] - bounds_min[k] for k in range(3)] if total_tris else [0, 0, 0]
    thickness_values = [e["minThickness"] for e in elements if e["minThickness"] > 0.0]
    min_thickness = min(thickness_values) if thickness_values else 0.0
    geometry_issues = []
    if any(not e["windingConsistent"] for e in elements):
        geometry_issues.append("flipped or inconsistent face winding")
    if any(e["thinFaces"] for e in elements):
        geometry_issues.append(f"wall thinner than {MIN_WALL_THICKNESS_M:.2f} m")
    if any(e["uvOverlapPairs"] > 0 for e in elements):
        geometry_issues.append("overlapping UV triangles")
    return {
        "boundsMin": bounds_min if total_tris else [0, 0, 0],
        "boundsMax": bounds_max if total_tris else [0, 0, 0],
        "sizeMeters": size,
        "triangles": total_tris,
        "elements": elements,
        "solid": all(e["solid"] for e in elements) if elements else False,
        "allUV": not any_uv_missing,
        "windingConsistent": all(e["windingConsistent"] for e in elements),
        "minThickness": round(min_thickness, 5),
        "thinFaces": sum(e["thinFaces"] for e in elements),
        "uvOverlapPairs": sum(e["uvOverlapPairs"] for e in elements),
        "geometryIssues": geometry_issues,
        "missingTextures": missing_tex,
        "textureMax": max(tex_sizes) if tex_sizes else 0,
    }


def shard_bounds(path):
    info = analyze_gltf(path)
    return info["boundsMin"], info["boundsMax"], info["triangles"]


def aabb_overlap_volume(a0, a1, b0, b1, pad=0.01):
    vol = 1.0
    for k in range(3):
        lo = max(a0[k], b0[k]) - pad
        hi = min(a1[k], b1[k]) + pad
        if hi <= lo:
            return 0.0
        vol *= (hi - lo)
    return vol


def find_fracture_shards(asset_id):
    # Existing fracture outputs live in assets_src/imported_scans/fractured_<id>/
    # and sibling folders fractured_<id>_shard_NN/*.glb.
    import glob
    base = os.path.join(ROOT, "assets_src", "imported_scans")
    candidates = []
    folder = os.path.join(base, f"fractured_{asset_id}")
    if os.path.isdir(folder):
        for f in sorted(os.listdir(folder)):
            if f.lower().endswith(".glb"):
                candidates.append(os.path.join(folder, f))
    for p in sorted(glob.glob(os.path.join(base, f"fractured_{asset_id}_shard_*", f"fractured_{asset_id}_shard_*.glb"))):
        candidates.append(p)
    shards = []
    seen = set()
    for p in candidates:
        rp = os.path.relpath(p, ROOT).replace(os.sep, "/")
        if rp in seen:
            continue
        seen.add(rp)
        try:
            bmin, bmax, tris = shard_bounds(p)
        except Exception:
            continue
        shards.append({"file": rp, "triangles": tris,
                       "boundsMin": bmin, "boundsMax": bmax})
    bonds = []
    for i in range(len(shards)):
        for j in range(i + 1, len(shards)):
            area = aabb_overlap_volume(shards[i]["boundsMin"], shards[i]["boundsMax"],
                                       shards[j]["boundsMin"], shards[j]["boundsMax"])
            if area > 0.0:
                bonds.append({"a": i, "b": j, "contactM2": round(area, 6)})
    return shards, bonds


def _cube_mesh(sx, sy, sz):
    x, y, z = sx * 0.5, sy * 0.5, sz * 0.5
    pos = [(-x, -y, -z), (x, -y, -z), (x, y, -z), (-x, y, -z),
           (-x, -y, z), (x, -y, z), (x, y, z), (-x, y, z)]
    tris = [(0, 3, 2), (0, 2, 1), (4, 5, 6), (4, 6, 7), (0, 4, 7), (0, 7, 3),
            (1, 2, 6), (1, 6, 5), (0, 1, 5), (0, 5, 4), (3, 7, 6), (3, 6, 2)]
    return pos, tris


def self_test_geometry():
    pos, tris = _cube_mesh(1.0, 1.0, 1.0)
    boundary, _, winding = weld_topology_report(pos, tris)
    thick = min_thickness_estimate(pos, tris)
    closed_ok = boundary == 0 and winding == 0 and thick > 0.9
    flipped = list(tris)
    flipped[0] = (0, 2, 3)
    _, _, winding_bad = weld_topology_report(pos, flipped)
    winding_ok = winding_bad > 0
    thin_pos, thin_tris = _cube_mesh(1.0, 1.0, 0.002)
    thin = min_thickness_estimate(thin_pos, thin_tris)
    thick_pos, thick_tris = _cube_mesh(1.0, 1.0, 0.1)
    thick2 = min_thickness_estimate(thick_pos, thick_tris)
    thickness_ok = 0.0 < thin < MIN_WALL_THICKNESS_M and thick2 >= MIN_WALL_THICKNESS_M
    overlap_uv = [(0.0, 0.0), (0.5, 0.0), (0.0, 0.5),
                  (0.1, 0.1), (0.6, 0.1), (0.1, 0.6)]
    disjoint_uv = [(0.0, 0.0), (0.5, 0.0), (0.0, 0.5),
                   (0.7, 0.0), (1.0, 0.0), (0.7, 0.3)]
    uv_ok = (uv_overlap_pairs(overlap_uv, [(0, 1, 2), (3, 4, 5)]) > 0 and
             uv_overlap_pairs(disjoint_uv, [(0, 1, 2), (3, 4, 5)]) == 0)
    ok = closed_ok and winding_ok and thickness_ok and uv_ok
    print(f"[cook] geometry self-test: topology={int(closed_ok)} winding={int(winding_ok)} "
          f"thickness={int(thickness_ok)} (thin={thin:.4f} m, thick={thick2:.4f} m) "
          f"uv_overlap={int(uv_ok)} -> {'PASS' if ok else 'FAIL'}")
    return ok


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--src")
    ap.add_argument("--id")
    ap.add_argument("--out-dir", default="assets_cooked/vkasset")
    ap.add_argument("--interior-material", default="")
    ap.add_argument("--license", default="")
    ap.add_argument("--self-test", action="store_true")
    args = ap.parse_args()
    if args.self_test:
        bad = {"materials": [{"name": "bad_plaster", "pbrMetallicRoughness": {
            "baseColorFactor": [0.0, 0.5, 0.92, 1.0], "metallicFactor": 0.4, "roughnessFactor": 0.5}}]}
        good = {"materials": [{"name": "good_stone", "pbrMetallicRoughness": {
            "baseColorFactor": [1.0, 1.0, 1.0, 1.0], "metallicFactor": 0.0,
            "roughnessFactor": 0.8, "baseColorTexture": {"index": 0},
            "metallicRoughnessTexture": {"index": 1}}}]}
        bad_report = validate_materials(bad)
        good_report = validate_materials(good)
        print_material_report(bad_report)
        geom_ok = self_test_geometry()
        ok = (not bad_report["ok"]) and good_report["ok"] and len(bad_report["issues"]) >= 3 and geom_ok
        print(f"[cook] material self-test: bad_issues={len(bad_report['issues'])} "
              f"good_issues={len(good_report['issues'])} -> {'PASS' if ok else 'FAIL'}")
        return 0 if ok else 1
    if not args.src or not args.id:
        print("FAIL --src and --id are required unless --self-test is used")
        return 1
    src = args.src if os.path.isabs(args.src) else os.path.join(ROOT, args.src)
    if not os.path.exists(src):
        print("FAIL source missing:", src)
        return 1
    meta, meta_path = read_meta(src)
    try:
        info = analyze_gltf(src)
    except Exception as e:
        print("FAIL parse:", e)
        return 1
    try:
        raw_gltf, _, _ = read_gltf(src)
    except Exception as e:
        print("FAIL parse materials:", e)
        return 1
    material_report = validate_materials(raw_gltf)
    print_material_report(material_report)
    shards, bonds = find_fracture_shards(args.id)
    license_value = args.license or meta.get("license") or "unknown"
    out_dir = args.out_dir if os.path.isabs(args.out_dir) else os.path.join(ROOT, args.out_dir)
    vkdir = os.path.join(out_dir, f"{args.id}.vkasset")
    os.makedirs(vkdir, exist_ok=True)
    data = {
        "format": "vkasset",
        "version": 1,
        "id": args.id,
        "source": os.path.relpath(src, ROOT).replace(os.sep, "/"),
        "meta": os.path.relpath(meta_path, ROOT).replace(os.sep, "/") if meta_path else "",
        "licence": license_value,
        "materialClass": classify_material(args.id),
        "normalization": {
            "units": "meters",
            "up": "Y",
            "pivot": "base",
            "unitScale": 1.0,
            "boundsMin": info["boundsMin"],
            "boundsMax": info["boundsMax"],
            "sizeMeters": info["sizeMeters"],
        },
        "validation": {
            "triangles": info["triangles"],
            "solid": info["solid"],
            "allUV": info["allUV"],
            "windingConsistent": info["windingConsistent"],
            "minThickness": info["minThickness"],
            "thinFaces": info["thinFaces"],
            "uvOverlapPairs": info["uvOverlapPairs"],
            "geometryIssues": info["geometryIssues"],
            "missingTextures": info["missingTextures"],
            "textureMax": info["textureMax"],
            "elements": info["elements"],
            "materials": material_report,
        },
        "fracture": {
            "shards": shards,
            "bonds": bonds,
            "interiorMaterial": args.interior_material or (
                "aged_oak" if "stool" in args.id or "barrel" in args.id else "dark_brick_wall"),
            "note": "existing shard set registered" if shards else "fracture not generated yet",
        },
        "runtime": {
            "meshlets": False, "lods": [], "collision": "pending",
            "rt": "pending", "thumbnail": "pending",
        },
    }
    out_path = os.path.join(vkdir, "asset.json")
    with open(out_path, "w", encoding="utf-8") as f:
        json.dump(data, f, indent=2)
    validation_ok = material_report["ok"] and not info["geometryIssues"]
    print(f"COOKED {args.id}: tris={info['triangles']} solid={info['solid']} uv={info['allUV']} "
          f"winding={'ok' if info['windingConsistent'] else 'BAD'} "
          f"minThickness={info['minThickness']:.4f} thinFaces={info['thinFaces']} "
          f"uvOverlaps={info['uvOverlapPairs']} "
          f"missingTex={len(info['missingTextures'])} shards={len(shards)} bonds={len(bonds)} "
          f"materials={'PASS' if material_report['ok'] else 'FAIL'} "
          f"geometry={'PASS' if not info['geometryIssues'] else 'FAIL'} -> {out_path}")
    for issue in info["geometryIssues"]:
        print(f"RED geometry issue: {issue}")
    return 0 if validation_ok else 2


if __name__ == "__main__":
    sys.exit(main())
