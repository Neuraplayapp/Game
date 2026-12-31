#!/usr/bin/env python3
"""Import Poly Haven .blend.zip flora / rock / tree / fauna assets for vk_triangle.

For each archive:
  1. extract the .blend and its textures to a temp work dir
  2. convert EXR normal/roughness maps to JPG (via Blender + numpy + Pillow)
  3. convert large PNG diffuse maps to JPG; compose RGBA albedo for foliage
  4. run tools/ph_export_asset.py in Blender to pick/scatter/decimate meshes,
     rebuild clean Principled materials and export a compact GLB
  5. patch alphaMode MASK into the GLB JSON for foliage materials
  6. write the GLB + .meta.json into assets_src/packs/<prefix><asset>/

Usage:
  python tools/import_polyhaven_flora.py --downloads D:/ASSETS --out assets_src
  python tools/import_polyhaven_flora.py --only grass_bermuda_01,grass_medium_01
"""
import argparse
import json
import os
import shutil
import struct
import subprocess
import zipfile

import numpy as np
from PIL import Image

Image.MAX_IMAGE_PIXELS = None

# asset id -> (export mode, supportTag, mass)
BLEND_ASSETS = [
    ("grass_bermuda_01", "grass_patch", "flora", 0.2),
    ("grass_medium_01", "grass_clump", "flora", 0.2),
    ("celandine_01", "plant_patch", "flora", 0.2),
    ("dandelion_01", "plant_patch", "flora", 0.2),
    ("fir_tree_01", "tree", "flora", 55.0),
    ("island_tree_02", "tree", "flora", 55.0),
    ("jacaranda_tree", "tree", "flora", 55.0),
    ("tree_small_02", "tree", "flora", 55.0),
    ("namaqualand_boulder_02", "rock", "rock", 120.0),
    ("rock_moss_set_01", "rock", "rock", 80.0),
    ("rock_moss_set_02", "rock", "rock", 80.0),
    ("dry_branches_medium_01", "cluster", "flora", 2.0),
    ("street_rat", "single", "fauna", 1.5),
]

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXR_DUMP = os.path.join(REPO, "tools", "ph_exr_dump.py")
EXPORT_SCRIPT = os.path.join(REPO, "tools", "ph_export_asset.py")


def asset_id_from_archive(fn):
    base = fn
    for suffix in ("_gltf.zip", ".gltf.zip", "_blend.zip", ".blend.zip", ".zip"):
        if base.lower().endswith(suffix.lower()):
            base = base[: -len(suffix)]
            break
    for res in ("_8k", "_4k", "_2k", "_1k"):
        if base.lower().endswith(res):
            base = base[: -len(res)]
            break
    return base


def find_archive(downloads, asset_id):
    want = asset_id.lower()
    for fn in sorted(os.listdir(downloads)):
        low = fn.lower()
        if not low.endswith(".zip") or "(1)" in fn:
            continue
        if asset_id_from_archive(fn).lower() == want:
            return os.path.join(downloads, fn)
    return None


def run(cmd, timeout=1200):
    res = subprocess.run(cmd, capture_output=True, text=True, timeout=timeout)
    if res.returncode != 0:
        tail = (res.stderr or res.stdout or "")[-800:]
        raise RuntimeError("command failed (%d): %s\n%s" % (res.returncode, " ".join(cmd[:4]), tail))
    return res.stdout


def prep_textures(tex_dir, blender, work_dir):
    """Convert EXR → JPG, PNG diffuse/rough → JPG, compose RGBA alpha albedo."""
    exrs = []
    for fn in sorted(os.listdir(tex_dir)):
        if fn.lower().endswith(".exr"):
            exrs.append(os.path.join(tex_dir, fn))
    if exrs:
        npy_dir = os.path.join(work_dir, "npy")
        cmd = [blender, "--background", "--python", EXR_DUMP, "--", npy_dir] + exrs
        run(cmd, timeout=1200)
        for p in exrs:
            stem = os.path.splitext(os.path.basename(p))[0]
            npy_path = os.path.join(npy_dir, stem + ".npy")
            if not os.path.exists(npy_path):
                print("[prep] missing npy for", stem)
                continue
            arr = np.load(npy_path)
            out = os.path.join(tex_dir, stem + ".jpg")
            quality = 95 if "nor" in stem.lower() else 92
            Image.fromarray(arr, "RGB").save(out, "JPEG", quality=quality, subsampling=0)
            os.remove(npy_path)
            print("[prep] exr->jpg %s" % os.path.basename(out))
        shutil.rmtree(npy_dir, ignore_errors=True)

    # Convert PNG diffuse/rough maps to JPEG to keep GLBs compact.
    for fn in sorted(os.listdir(tex_dir)):
        low = fn.lower()
        if not low.endswith(".png") or "alpha" in low:
            continue
        stem = os.path.splitext(fn)[0]
        if "diff" in low or "rough" in low or "albedo" in low:
            if "dry_diff" in low:
                continue  # alternate unused variant
            src = os.path.join(tex_dir, fn)
            dst = os.path.join(tex_dir, stem + ".jpg")
            try:
                with Image.open(src) as im:
                    im.convert("RGB").save(dst, "JPEG", quality=92, subsampling=0)
                print("[prep] png->jpg %s" % os.path.basename(dst))
            except Exception as exc:
                print("[prep] warn png->jpg %s: %s" % (fn, exc))

    # Compose RGBA albedo for each *_alpha_*.png next to its diffuse map.
    for fn in sorted(os.listdir(tex_dir)):
        low = fn.lower()
        if not low.endswith(".png") or "alpha" not in low:
            continue
        stem = os.path.splitext(fn)[0]
        idx = low.rfind("_alpha")
        prefix = stem[:idx]
        diff_src = None
        for cand in sorted(os.listdir(tex_dir)):
            cl = cand.lower()
            if not cl.endswith((".jpg", ".png")):
                continue
            if "alpha" in cl or "dry_diff" in cl:
                continue
            if cl.startswith(prefix.lower() + "_diff") or cl.startswith(prefix.lower() + "_albedo"):
                if cl.endswith(".jpg"):
                    diff_src = os.path.join(tex_dir, cand)
                    break
                if diff_src is None:
                    diff_src = os.path.join(tex_dir, cand)
        if diff_src is None:
            print("[prep] no diffuse match for alpha %s" % fn)
            continue
        dst = os.path.splitext(diff_src)[0] + "_alpha.png"
        try:
            with Image.open(diff_src) as dim, Image.open(os.path.join(tex_dir, fn)) as aim:
                rgb = dim.convert("RGB")
                alpha = aim.convert("L")
                if alpha.size != rgb.size:
                    alpha = alpha.resize(rgb.size, Image.LANCZOS)
                rgba = Image.merge("RGBA", (*rgb.split(), alpha))
                rgba.save(dst, "PNG", optimize=False, compress_level=4)
            print("[prep] composed alpha %s" % os.path.basename(dst))
        except Exception as exc:
            print("[prep] warn compose %s: %s" % (fn, exc))


def patch_glb_alpha(glb_path, mat_names):
    with open(glb_path, "rb") as f:
        data = f.read()
    magic, version, length = struct.unpack("<III", data[:12])
    jlen, jtype = struct.unpack("<II", data[12:20])
    jbytes = data[20:20 + jlen]
    j = json.loads(jbytes.decode("utf-8"))
    rest = data[20 + jlen:]
    changed = 0
    texcoord_fixed = 0
    for m in j.get("materials", []):
        for key in ("normalTexture", "occlusionTexture", "emissiveTexture"):
            t = m.get(key)
            if isinstance(t, dict) and t.get("texCoord", 0) < 0:
                t["texCoord"] = 0
                texcoord_fixed += 1
        pbr = m.get("pbrMetallicRoughness")
        if isinstance(pbr, dict):
            for key in ("baseColorTexture", "metallicRoughnessTexture"):
                t = pbr.get(key)
                if isinstance(t, dict) and t.get("texCoord", 0) < 0:
                    t["texCoord"] = 0
                    texcoord_fixed += 1
        if m.get("name") in mat_names:
            m["alphaMode"] = "MASK"
            m["alphaCutoff"] = 0.5
            changed += 1
    if changed == 0 and texcoord_fixed == 0:
        return
    if mat_names and changed == 0:
        print("[glb] warning: no alpha materials patched in", glb_path)
    new_json = json.dumps(j, separators=(",", ":")).encode("utf-8")
    pad = (4 - (len(new_json) % 4)) % 4
    new_json += b" " * pad
    new_len = 12 + 8 + len(new_json) + len(rest)
    out = struct.pack("<III", magic, version, new_len)
    out += struct.pack("<II", len(new_json), jtype) + new_json + rest
    with open(glb_path, "wb") as f:
        f.write(out)
    print("[glb] patched alpha=%d texCoord=%d in %s" % (changed, texcoord_fixed,
                                                       os.path.basename(glb_path)))


def write_meta(target_dir, folder, support_tag, mass):
    meta = {
        "colliderType": "box",
        "mass": mass,
        "friction": 0.7,
        "restitution": 0.02,
        "destructible": True,
        "snapGridMeters": 0.25,
        "supportTag": support_tag,
        "breakStageAssetId": "",
        "material": {
            "porosity": 0.1,
            "pomScaleOverride": -1.0,
            "isFoliageOrFabric": support_tag == "flora",
        },
        "breakImpulseThreshold": 4.0,
    }
    with open(os.path.join(target_dir, folder + ".meta.json"), "w", encoding="utf-8") as f:
        json.dump(meta, f, indent=2)


def import_one(aid, mode, support, mass, downloads, out_root, prefix, blender):
    archive = find_archive(downloads, aid)
    if archive is None:
        print("[flora] SKIP %s: archive not found" % aid)
        return False
    folder = prefix + aid
    target = os.path.join(out_root, "packs", folder)
    work = os.path.join(REPO, "build", "ph_work", aid)
    shutil.rmtree(work, ignore_errors=True)
    os.makedirs(work, exist_ok=True)
    print("[flora] === %s (%s) from %s" % (aid, mode, os.path.basename(archive)))
    with zipfile.ZipFile(archive, "r") as zf:
        zf.extractall(work)
    blend = None
    tex_dir = None
    for dirpath, _, files in os.walk(work):
        for fn in files:
            if fn.lower().endswith(".blend"):
                blend = os.path.join(dirpath, fn)
            if os.path.basename(dirpath).lower() == "textures":
                tex_dir = dirpath
    if blend is None:
        raise RuntimeError("no .blend in %s" % archive)
    if tex_dir is not None:
        prep_textures(tex_dir, blender, work)
    out_glb = os.path.join(work, folder + ".glb")
    seed = abs(hash(aid)) % 100000
    cmd = [blender, "--background", "--python", EXPORT_SCRIPT, "--", blend, out_glb, mode, str(seed)]
    res = subprocess.run(cmd, capture_output=True, text=True, timeout=1800)
    for line in (res.stdout or "").splitlines():
        if line.startswith("[phexport]") or line.startswith("[prep]"):
            print("  " + line)
    if res.returncode != 0 or not os.path.exists(out_glb):
        tail = (res.stderr or res.stdout or "")[-1200:]
        raise RuntimeError("blender export failed for %s:\n%s" % (aid, tail))
    mats_path = out_glb + ".mats.json"
    alpha_mats = []
    if os.path.exists(mats_path):
        with open(mats_path, "r", encoding="utf-8") as f:
            alpha_mats = json.load(f).get("alphaMaterials", [])
        os.remove(mats_path)
    patch_glb_alpha(out_glb, alpha_mats)
    os.makedirs(target, exist_ok=True)
    for fn in os.listdir(target):
        p = os.path.join(target, fn)
        if os.path.isfile(p) and (fn.lower().endswith((".glb", ".gltf", ".bin", ".meta.json"))):
            os.remove(p)
    final_glb = os.path.join(target, folder + ".glb")
    shutil.copyfile(out_glb, final_glb)
    write_meta(target, folder, support, mass)
    size_mb = os.path.getsize(final_glb) / (1024.0 * 1024.0)
    print("[flora] wrote %s (%.1f MB)" % (final_glb, size_mb))
    shutil.rmtree(work, ignore_errors=True)
    return True


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--downloads", default="D:/ASSETS")
    ap.add_argument("--out", default="assets_src")
    ap.add_argument("--only", default="")
    ap.add_argument("--prefix", default="zz_")
    ap.add_argument("--blender", default=r"C:\Program Files\Blender Foundation\Blender 5.3\blender.exe")
    args = ap.parse_args()
    only = set(x.strip().lower() for x in args.only.split(",") if x.strip())

    manifest_path = os.path.join(args.out, "ASSETS_MANIFEST.json")
    manifest = {}
    if os.path.exists(manifest_path):
        with open(manifest_path, "r", encoding="utf-8") as f:
            manifest = json.load(f)
    manifest.setdefault("version", 2)
    manifest.setdefault("licenseDefault", "CC0")
    models = manifest.setdefault("models", [])

    ok = 0
    failed = []
    for aid, mode, support, mass in BLEND_ASSETS:
        if only and aid.lower() not in only:
            continue
        try:
            if import_one(aid, mode, support, mass, args.downloads, args.out, args.prefix, args.blender):
                ok += 1
                folder = args.prefix + aid
                entry = {
                    "assetId": folder,
                    "name": folder,
                    "sourceAssetId": aid,
                    "folder": "assets_src/packs/" + folder,
                    "gltfFile": "assets_src/packs/%s/%s.glb" % (folder, folder),
                    "metaFile": "assets_src/packs/%s/%s.meta.json" % (folder, folder),
                    "license": "CC0",
                    "source": "Poly Haven blend -> GLB (flora import)",
                    "url": "https://polyhaven.com/a/" + aid,
                    "assetClass": support,
                    "normalConvention": "opengl_+y",
                    "lazy": True,
                }
                models[:] = [m for m in models if m.get("name") != folder and m.get("assetId") != folder]
                models.append(entry)
        except Exception as exc:
            print("[flora] FAILED %s: %s" % (aid, exc))
            failed.append(aid)
    with open(manifest_path, "w", encoding="utf-8") as f:
        json.dump(manifest, f, indent=2)
    print("[flora] done: imported=%d failed=%s" % (ok, ",".join(failed) if failed else "none"))


if __name__ == "__main__":
    main()
