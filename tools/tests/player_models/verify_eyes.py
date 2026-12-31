#!/usr/bin/env python3
"""Regression check for the player-model eyes.

Every player humanoid GLB must:
  * keep a textured eyeball primitive using the embedded brown_eye atlas
  * use the tuned eye material name (Human.eyes)
  * have zero triangles mapping into the transparent cornea disc (u,v > 0.87)
  * keep at least 4000 eye triangles (two textured eyeballs)

Exit code 0 on PASS.
"""
import json
import os
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
HUMANOIDS = ["archer_forester", "knight_templar", "monk", "noblewoman",
             "peasant_woman", "townsman_blacksmith", "viking_warrior", "wizard"]


def read_glb(path):
    data = open(path, "rb").read()
    n = struct.unpack_from("<I", data, 12)[0]
    js = json.loads(data[20:20 + n])
    bo = 20 + n + 8
    return js, data, bo


def accessor(js, data, bo, idx, fmt, comps):
    acc = js["accessors"][idx]
    bv = js["bufferViews"][acc["bufferView"]]
    start = bo + bv.get("byteOffset", 0) + acc.get("byteOffset", 0)
    size = struct.calcsize("<" + fmt * comps)
    return acc, start, size, fmt


def check_model(name):
    path = os.path.join(ROOT, "assets_src", "rigged", name, name + ".glb")
    js, data, bo = read_glb(path)
    eye_ok = False
    tex_ok = False
    cornea = 0
    tris = 0
    for mesh in js.get("meshes", []):
        for prim in mesh.get("primitives", []):
            mi = prim.get("material")
            if mi is None:
                continue
            mat = js["materials"][mi]
            pbr = mat.get("pbrMetallicRoughness", {})
            bct = pbr.get("baseColorTexture")
            if not bct:
                continue
            tex = js["textures"][bct["index"]]
            img = js["images"][tex["source"]] if "source" in tex else {}
            img_name = (img.get("name") or "").lower()
            if "brown_eye" not in img_name:
                continue
            eye_ok = "Human.eyes" in mat.get("name", "")
            tex_ok = "bufferView" in img and js["bufferViews"][img["bufferView"]]["byteLength"] > 100000
            ia = js["accessors"][prim["indices"]]
            bv = js["bufferViews"][ia["bufferView"]]
            fmt = {5123: "H", 5125: "I"}[ia["componentType"]]
            off = bo + bv.get("byteOffset", 0) + ia.get("byteOffset", 0)
            idx = struct.unpack_from("<" + fmt * ia["count"], data, off)
            ua = js["accessors"][prim["attributes"]["TEXCOORD_0"]]
            ub = js["bufferViews"][ua["bufferView"]]
            uoff = bo + ub.get("byteOffset", 0) + ua.get("byteOffset", 0)
            uvs = [struct.unpack_from("<ff", data, uoff + k * 8) for k in range(ua["count"])]
            for t in range(0, len(idx) - 2, 3):
                a, b, c = idx[t], idx[t + 1], idx[t + 2]
                tris += 1
                if all(uvs[v][0] > 0.87 and uvs[v][1] > 0.87 for v in (a, b, c)):
                    cornea += 1
    ok = eye_ok and tex_ok and cornea == 0 and tris >= 4000
    print("[eyes-unit] %-20s eye_mat=%d atlas=%d eye_tris=%d cornea=%d -> %s" % (
        name, eye_ok, tex_ok, tris, cornea, "PASS" if ok else "FAIL"))
    return ok


def main():
    names = sys.argv[1:] or HUMANOIDS
    ok = True
    atlas = os.path.join(ROOT, "assets_src", "textures", "eyes", "brown_eye.png")
    atlas_ok = os.path.exists(atlas) and os.path.getsize(atlas) > 100000
    print("[eyes-unit] atlas assets_src/textures/eyes/brown_eye.png -> %s (%d bytes)" % (
        "PASS" if atlas_ok else "FAIL", os.path.getsize(atlas) if os.path.exists(atlas) else 0))
    ok = atlas_ok and ok
    for n in names:
        ok = check_model(n) and ok
    print("[eyes-unit] -> %s" % ("PASS" if ok else "FAIL"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
