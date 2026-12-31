#!/usr/bin/env python3
"""Remove the unpainted MakeHuman cornea shells that hide the real eyes.

Every MakeHuman GLB (archer_forester, knight_templar, monk, noblewoman,
peasant_woman, townsman_blacksmith, viking_warrior, wizard) has an eye
primitive with two geometry shells:
  * inner eyeballs textured with brown_eye (sclera + brown iris + black pupil)
  * outer cornea shells mapped to the transparent white disc in the bottom-right
    corner of brown_eye (alpha 0)
The engine does not alpha-blend glTF BLEND materials, so the transparent white
cornea shells render opaque and cover the irises. This tool drops the cornea
triangles, drops the raw eye texture into assets_src/textures/eyes for reuse,
and renames the eye material to Human.eyes so the engine's material tuning
treats it as an eye (glossy, no POM).

Usage:
  python tools/fix_character_eyes.py [name ...]     (default: all humanoids)
"""
import json
import os
import shutil
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RIGGED = os.path.join(ROOT, "assets_src", "rigged")
BACKUP = os.path.join(ROOT, "build", "tests", "rigged_backup")
EYE_OUT = os.path.join(ROOT, "assets_src", "textures", "eyes")
HUMANOIDS = ["archer_forester", "knight_templar", "monk", "noblewoman",
             "peasant_woman", "townsman_blacksmith", "viking_warrior", "wizard"]
COMP_SIZE = {5120: 1, 5121: 1, 5122: 2, 5123: 2, 5125: 4, 5126: 4}
TYPE_COUNT = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}


def read_glb(path):
    data = open(path, "rb").read()
    magic, version, length = struct.unpack_from("<4sII", data, 0)
    assert magic == b"glTF" and version == 2, path
    off = 12
    chunks = []
    while off < length:
        clen, ctype = struct.unpack_from("<II", data, off)
        chunks.append((ctype, data[off + 8:off + 8 + clen]))
        off += 8 + clen
    js = json.loads(chunks[0][1].decode("utf-8"))
    bin_chunk = b""
    for ctype, payload in chunks[1:]:
        if ctype == 0x004E4942:
            bin_chunk = payload
            break
    return js, bytearray(bin_chunk)


def write_glb(path, js, bin_data):
    js_bytes = json.dumps(js, separators=(",", ":")).encode("utf-8")
    while len(js_bytes) % 4:
        js_bytes += b" "
    bin_bytes = bytes(bin_data)
    while len(bin_bytes) % 4:
        bin_bytes += b"\x00"
    total = 12 + 8 + len(js_bytes) + 8 + len(bin_bytes)
    with open(path, "wb") as f:
        f.write(struct.pack("<4sII", b"glTF", 2, total))
        f.write(struct.pack("<II", len(js_bytes), 0x4E4F534A))
        f.write(js_bytes)
        f.write(struct.pack("<II", len(bin_bytes), 0x004E4942))
        f.write(bin_bytes)


def accessor_bytes(js, bin_data, acc_index):
    acc = js["accessors"][acc_index]
    bv = js["bufferViews"][acc["bufferView"]]
    start = bv.get("byteOffset", 0) + acc.get("byteOffset", 0)
    comps = TYPE_COUNT[acc["type"]]
    size = COMP_SIZE[acc["componentType"]] * comps
    return acc, bv, start, size, comps


def image_name_for_material(js, mat):
    pbr = mat.get("pbrMetallicRoughness", {})
    bct = pbr.get("baseColorTexture")
    if not bct:
        return None, None
    tex = js["textures"][bct["index"]]
    if "source" not in tex:
        return None, None
    img = js["images"][tex["source"]]
    return img.get("name", ""), img


def fix_one(name, dump_texture=False):
    path = os.path.join(RIGGED, name, name + ".glb")
    if not os.path.exists(path):
        print("SKIP", name, "missing")
        return False
    js, bin_data = read_glb(path)
    eye_prims = []
    eye_image = None
    for mi, mesh in enumerate(js.get("meshes", [])):
        for pi, prim in enumerate(mesh.get("primitives", [])):
            mat_i = prim.get("material")
            if mat_i is None:
                continue
            mat = js["materials"][mat_i]
            img_name, img = image_name_for_material(js, mat)
            lower_img = (img_name or "").lower()
            is_eye = (("eye" in lower_img or "iris" in lower_img)
                      and "lash" not in lower_img and "eyebrow" not in lower_img)
            if not is_eye:
                # Fallback: the MakeHuman eye material is named Human.high-poly.
                is_eye = ("high-poly" in mat.get("name", "") or
                          "high-poly" in mesh.get("name", ""))
                if is_eye and img is not None and not ("eye" in (img_name or "").lower()):
                    print("WARN", name, "high-poly material texture is", img_name, "- skipping")
                    is_eye = False
            if is_eye:
                eye_prims.append((mi, pi, mat_i))
                eye_image = img
    if not eye_prims:
        print("SKIP", name, "no eye primitive")
        return False

    if dump_texture and eye_image is not None and "bufferView" in eye_image:
        bv = js["bufferViews"][eye_image["bufferView"]]
        start = bv.get("byteOffset", 0)
        payload = bytes(bin_data[start:start + bv["byteLength"]])
        os.makedirs(EYE_OUT, exist_ok=True)
        out_png = os.path.join(EYE_OUT, "brown_eye.png")
        if not os.path.exists(out_png) or len(payload) > os.path.getsize(out_png):
            with open(out_png, "wb") as f:
                f.write(payload)
            print("wrote", os.path.relpath(out_png, ROOT), len(payload), "bytes")

    total_before = 0
    total_after = 0
    for mi, pi, mat_i in eye_prims:
        mesh = js["meshes"][mi]
        prim = mesh["primitives"][pi]
        if "indices" not in prim:
            continue
        acc, bv, istart, isize, _ = accessor_bytes(js, bin_data, prim["indices"])
        fmt = {5121: "B", 5123: "H", 5125: "I"}[acc["componentType"]]
        idx = list(struct.unpack_from("<" + fmt * acc["count"], bin_data, istart))
        uv_acc, uv_bv, uv_start, uv_size, _ = accessor_bytes(
            js, bin_data, prim["attributes"]["TEXCOORD_0"])
        uvs = [struct.unpack_from("<ff", bin_data, uv_start + k * uv_size)
               for k in range(uv_acc["count"])]

        def is_cornea_tri(a, b, c):
            # MakeHuman cornea shells map entirely into the bottom-right
            # transparent disc of brown_eye (u > 0.87, v > 0.87). The textured
            # eyeballs stay in the top-right / bottom-left iris circles
            # (u < 0.85 or v < 0.85).
            return all(uvs[v][0] > 0.87 and uvs[v][1] > 0.87 for v in (a, b, c))

        kept = []
        removed = 0
        for t in range(0, len(idx) - 2, 3):
            a, b, c = idx[t], idx[t + 1], idx[t + 2]
            if is_cornea_tri(a, b, c):
                removed += 1
            else:
                kept.extend((a, b, c))
        total_before += len(idx) // 3
        total_after += len(kept) // 3
        packed = struct.pack("<" + fmt * len(kept), *kept)
        if len(packed) > bv["byteLength"]:
            raise RuntimeError("filtered indices exceed buffer view")
        bin_data[istart:istart + len(packed)] = packed
        acc["count"] = len(kept)
        # Rename the eye material so the engine tunes it as glossy eye tissue.
        mat = js["materials"][mat_i]
        if mat.get("name") == "Human.high-poly":
            mat["name"] = "Human.eyes"
        if "name" in mesh and mesh["name"] == "high-poly":
            mesh["name"] = "eyes"

    os.makedirs(BACKUP, exist_ok=True)
    backup = os.path.join(BACKUP, name + ".glb")
    if not os.path.exists(backup):
        shutil.copy2(path, backup)
    write_glb(path, js, bin_data)
    print("[eyes] %s: eye tris %d -> %d (removed %d cornea tris)" % (
        name, total_before, total_after, total_before - total_after))
    return True


def main():
    args = sys.argv[1:]
    names = args if args else HUMANOIDS
    dump = True
    for name in names:
        try:
            fix_one(name, dump_texture=dump)
        except Exception as exc:
            print("FAIL", name, exc)


if __name__ == "__main__":
    main()
