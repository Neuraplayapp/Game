#!/usr/bin/env python3
"""Convert medieval-vr-hands.zip COLLADA hand mesh to OBJ + copy textures.

The zip contains source/model.zip -> model/model.dae and PBR textures. Blender
5.3 has no COLLADA importer, so parse the simple polylist XML directly.

Usage:
  python tools/export_vr_hands_obj.py
"""
import os
import re
import shutil
import sys
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ZIP_PATH = os.path.join(ROOT, "assets_src", "rigged", "knight_hands", "medieval-vr-hands.zip")
OUT_OBJ = os.path.join(ROOT, "assets", "hands_medieval.obj")
TEX_DIR = os.path.join(ROOT, "assets_src", "textures", "hands_medieval")


def read_model_dae():
    with zipfile.ZipFile(ZIP_PATH, "r") as outer:
        inner_bytes = outer.read("source/model.zip")
    import io
    with zipfile.ZipFile(io.BytesIO(inner_bytes), "r") as inner:
        return inner.read("model/model.dae").decode("utf-8", errors="replace")


def array_values(text, array_id):
    m = re.search(
        r'<float_array\s+id="' + re.escape(array_id) + r'"[^>]*>\s*(.*?)\s*</float_array>',
        text, re.S)
    if not m:
        raise RuntimeError("missing float_array " + array_id)
    return [float(v) for v in m.group(1).split()]


def main():
    dae = read_model_dae()
    pos = array_values(dae, "meshId0-positions-array")
    nrm = array_values(dae, "meshId0-normals-array")
    uv = array_values(dae, "meshId0-tex0-array")
    vcount = re.search(r"<vcount>\s*([^<]+)\s*</vcount>", dae, re.S).group(1).split()
    p_match = re.search(r"<polylist[^>]*>.*?<vcount>[^<]*</vcount>\s*<p>\s*([^<]+)\s*</p>",
                        dae, re.S)
    if not p_match:
        raise RuntimeError("missing polylist p array")
    p = [int(v) for v in p_match.group(1).split()]
    if any(int(v) != 3 for v in vcount):
        raise RuntimeError("expected triangle-only polylist")
    vcount_n = [int(v) for v in vcount]
    if len(p) != sum(vcount_n):
        raise RuntimeError("polylist index count mismatch: %d vs %d" % (len(p), sum(vcount_n)))

    n_verts = len(pos) // 3
    n_norms = len(nrm) // 3
    n_uvs = len(uv) // 2
    lines = ["# exported from medieval-vr-hands model.dae", "o Medieval_Hand"]
    for i in range(n_verts):
        x, y, z = pos[i * 3:i * 3 + 3]
        # Remap to the viewmodel tool space convention (length along Y).
        lines.append("v %.6f %.6f %.6f" % (y, x, z))
    for i in range(n_uvs):
        u, v = uv[i * 2:i * 2 + 2]
        lines.append("vt %.6f %.6f" % (u, 1.0 - v))
    for i in range(n_norms):
        x, y, z = nrm[i * 3:i * 3 + 3]
        lines.append("vn %.6f %.6f %.6f" % (y, x, z))
    # p uses one shared index stream (all input offsets are 0).
    tri_count = len(vcount_n)
    for t in range(tri_count):
        ia, ib, ic = p[t * 3:t * 3 + 3]
        if max(ia, ib, ic) >= n_verts or max(ia, ib, ic) >= n_norms or max(ia, ib, ic) >= n_uvs:
            raise RuntimeError("index out of range in triangle %d" % t)
        def f(i):
            return "%d/%d/%d" % (i + 1, i + 1, i + 1)
        lines.append("f %s %s %s" % (f(ia), f(ib), f(ic)))
    os.makedirs(os.path.dirname(OUT_OBJ), exist_ok=True)
    with open(OUT_OBJ, "w", encoding="ascii") as f:
        f.write("\n".join(lines) + "\n")
    print("WROTE", OUT_OBJ, "verts", n_verts, "tris", tri_count)

    os.makedirs(TEX_DIR, exist_ok=True)
    with zipfile.ZipFile(ZIP_PATH, "r") as z:
        z.extract("textures/lambert2_albedo.jpeg", os.path.join(ROOT, "build", "vr_hands_tex_tmp"))
        z.extract("textures/lambert2_normal.png", os.path.join(ROOT, "build", "vr_hands_tex_tmp"))
        z.extract("textures/lambert2_roughness.jpeg", os.path.join(ROOT, "build", "vr_hands_tex_tmp"))
        z.extract("textures/lambert2_AO.jpeg", os.path.join(ROOT, "build", "vr_hands_tex_tmp"))
    src_root = os.path.join(ROOT, "build", "vr_hands_tex_tmp", "textures")
    copies = {
        "lambert2_albedo.jpeg": "albedo.jpg",
        "lambert2_normal.png": "normal.png",
        "lambert2_roughness.jpeg": "roughness.jpg",
        "lambert2_AO.jpeg": "ao.jpg",
    }
    for src, dst in copies.items():
        shutil.copyfile(os.path.join(src_root, src), os.path.join(TEX_DIR, dst))
    print("COPIED textures ->", TEX_DIR)
    return 0


if __name__ == "__main__":
    sys.exit(main())
