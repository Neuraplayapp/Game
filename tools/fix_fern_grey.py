"""Regrade the desaturated second fern atlas (MI_Fern_1a_02) in the base fern packs.

The first fern atlas is green; the second (fern_1a_02) is a grey-olive dry variant.
Under the foliage fill lighting it reads as pale grey-white ferns. This patches
only baseColor images whose average tint is nearly neutral, preserving alpha and
image dimensions, so the base packs match the lush variants' green.

Run: python tools/fix_fern_grey.py
"""
import glob
import io
import json
import os
import struct

import numpy as np
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PACKS = os.path.join(ROOT, "assets_src", "packs")
GAIN = np.array([0.66, 0.94, 0.56], dtype=np.float32)
SAT = 1.45
GAMMA = 1.05
BRIGHT = 0.95
MIN_SAT = 0.45


def grade_image(img):
    rgba = img.convert("RGBA")
    arr = np.asarray(rgba, dtype=np.float32) / 255.0
    m = arr[..., 3] > 0.5
    if not m.any():
        return img, False
    rgb = arr[..., :3] * GAIN
    lum = rgb @ np.array([0.30, 0.59, 0.11], dtype=np.float32)
    sat_before = float(np.mean((arr[..., :3][m].max(1) - arr[..., :3][m].min(1)) /
        np.maximum(arr[..., :3][m].max(1), 1e-4)))
    if sat_before >= MIN_SAT:
        return img, False
    rgb = lum[..., None] + (rgb - lum[..., None]) * SAT
    rgb = np.clip(rgb, 0.0, 1.0) ** GAMMA * BRIGHT
    arr[..., :3] = np.clip(rgb, 0.0, 1.0)
    out = Image.fromarray((arr * 255.0 + 0.5).astype(np.uint8), "RGBA")
    return out, True


def patch_glb(path):
    data = open(path, "rb").read()
    magic, ver, total = struct.unpack_from("<III", data, 0)
    off = 12
    chunks = []
    while off < total:
        clen, ctype = struct.unpack_from("<II", data, off)
        chunks.append([ctype, bytearray(data[off + 8:off + 8 + clen])])
        off += 8 + clen
    jchunk = next(c for c in chunks if c[0] == 0x4E4F534A)
    bchunk = next(c for c in chunks if c[0] == 0x004E4942)
    j = json.loads(bytes(jchunk[1]).decode("utf-8"))
    binc = bchunk[1]
    views = j.get("bufferViews", [])
    images = j.get("images", [])
    textures = j.get("textures", [])
    targets = set()
    for mat in j.get("materials", []):
        name = (mat.get("name") or "").lower()
        if "_02" not in name:
            continue
        pbr = mat.get("pbrMetallicRoughness") or {}
        bct = pbr.get("baseColorTexture")
        if bct is not None:
            ti = bct.get("index")
            if ti is not None and ti < len(textures):
                si = textures[ti].get("source")
                if si is not None:
                    targets.add(si)
    changed = 0
    for si in sorted(targets):
        im = images[si]
        bv = im.get("bufferView")
        if bv is None or bv >= len(views) or im.get("mimeType") != "image/png":
            continue
        v = views[bv]
        o = v.get("byteOffset", 0)
        raw = binc[o:o + v["byteLength"]]
        pim = Image.open(io.BytesIO(bytes(raw)))
        pim.load()
        new_im, did = grade_image(pim)
        if not did:
            print("  unchanged", os.path.basename(path), im.get("name"))
            continue
        buf = io.BytesIO()
        new_im.save(buf, format="PNG", optimize=True)
        new_raw = buf.getvalue()
        while len(binc) % 4:
            binc.append(0)
        v["byteOffset"] = len(binc)
        v["byteLength"] = len(new_raw)
        binc += new_raw
        changed += 1
        print("  regraded", os.path.basename(path), im.get("name"))
    if changed == 0:
        return False
    while len(binc) % 4:
        binc.append(0)
    j["buffers"] = [{"byteLength": len(binc)}]
    # Drop the old image bytes no longer referenced by repacking every view.
    # Simpler: keep original views untouched and only append new ones; unused
    # bytes are harmless for GLB readers.
    jchunk[1] = bytearray(json.dumps(j, separators=(",", ":")).encode("utf-8"))
    while len(jchunk[1]) % 4:
        jchunk[1].append(0x20)
    bchunk[1] = binc
    out = bytearray(struct.pack("<III", magic, 2, 12 + sum(8 + len(c[1]) for c in chunks)))
    for ctype, cdata in chunks:
        out += struct.pack("<II", len(cdata), ctype)
        out += cdata
    open(path, "wb").write(out)
    return True


def main():
    paths = sorted(glob.glob(os.path.join(PACKS, "zzzz_ue_sm_fern_1a*", "*.glb")))
    patched = 0
    for p in paths:
        print(os.path.relpath(p, ROOT))
        if patch_glb(p):
            patched += 1
    print("patched", patched, "of", len(paths))


if __name__ == "__main__":
    main()
