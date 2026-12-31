#!/usr/bin/env python3
"""Batch importer for Poly Haven .gltf.zip / .blend.zip downloads.

Scans the Downloads folder, ignores *.crdownload and duplicate "(1).zip"
archives, extracts selected assets, downsamples textures above --max-size to
4096, converts .blend.zip via Blender 5.3 headless, writes .meta.json sidecars
and updates assets_src/ASSETS_MANIFEST.json with license/class metadata.

Usage:
  python tools/import_polyhaven_batch.py --downloads C:/Users/sammy/Downloads \
      --out assets_src --only brass_candleholders,bananas --prefix zz_ --max-size 4096
  python tools/import_polyhaven_batch.py --all --prefix zz_ ...
"""
import argparse
import json
import os
import shutil
import subprocess
import tempfile
import zipfile

from PIL import Image

Image.MAX_IMAGE_PIXELS = None

CLASS_RULES = [
    ("Skies (.exr/.hdr)", lambda n: n.endswith((".exr", ".hdr"))),
    ("Roof", lambda n: any(k in n for k in ("roof", "shingle", "thatch"))),
    ("Floors & Pathways", lambda n: any(k in n for k in ("cobble", "floor", "plank", "path", "walkway", "paving"))),
    ("Walls & Masonry", lambda n: any(k in n for k in ("brick", "wall", "masonry", "castle", "plaster", "stone_wall"))),
    ("Ground & Sand", lambda n: any(k in n for k in ("mud", "sand", "ground", "earth", "soil", "grass"))),
    ("Forest & Flora", lambda n: any(k in n for k in ("tree", "fern", "grass", "flower", "plant", "forest", "ivy", "leaf", "dandelion", "celandine", "bark", "branch"))),
    ("Coastal & Cliffs", lambda n: any(k in n for k in ("rock", "cliff", "coast", "boulder", "cliffside", "grotto"))),
    ("Fort & Architecture", lambda n: any(k in n for k in ("fort", "pier", "gate", "tower", "chapel", "ruin"))),
    ("Interior & Furniture", lambda n: any(k in n for k in ("clock", "cabinet", "chair", "microscope", "compass", "pocket_watch", "nightstand", "console", "frame", "stool", "chest", "bench", "table"))),
    ("Food & Tableware", lambda n: any(k in n for k in ("banana", "potato", "bun", "onion", "lychee", "avocado", "pear", "lemon", "cake", "lime", "pomegranate", "croissant", "bowl", "brass", "goblet", "plate", "platter", "food", "meat"))),
    ("Tools & Weapons", lambda n: any(k in n for k in ("picke", "pick", "spade", "shovel", "hammer", "axe", "mace", "dagger", "saw", "plane", "tool", "weapon"))),
    ("Props & Fauna", lambda n: any(k in n for k in ("rat", "lantern", "bucket", "cannon", "barrel", "urn", "boulder"))),
]


def classify(name):
    low = name.lower()
    for cls, rule in CLASS_RULES:
        try:
            if rule(low):
                return cls
        except Exception:
            pass
    return "Props & Fauna"


def asset_id_from_archive(filename):
    base = filename
    for suffix in ("_gltf.zip", ".gltf.zip", "_blend.zip", ".blend.zip", ".zip"):
        if base.lower().endswith(suffix.lower()):
            base = base[: -len(suffix)]
            break
    for res in ("_8k", "_4k", "_2k", "_1k"):
        if base.lower().endswith(res):
            base = base[: -len(res)]
            break
    return base


def downsample_images(root, max_size):
    changed = []
    for dirpath, _, filenames in os.walk(root):
        for fn in filenames:
            ext = os.path.splitext(fn)[1].lower()
            if ext not in (".png", ".jpg", ".jpeg", ".tga", ".tif", ".tiff"):
                continue
            path = os.path.join(dirpath, fn)
            try:
                with Image.open(path) as im:
                    w, h = im.size
                    if max(w, h) <= max_size:
                        continue
                    scale = max_size / float(max(w, h))
                    nw, nh = max(1, int(round(w * scale))), max(1, int(round(h * scale)))
                    resized = im.resize((nw, nh), Image.LANCZOS)
                    resized.save(path)
                    changed.append((fn, f"{w}x{h}->{nw}x{nh}"))
            except Exception as exc:
                print(f"[import] warn: image {fn}: {exc}")
    return changed


def extract_gltf_zip(zpath, target_dir):
    with tempfile.TemporaryDirectory(prefix="ph_import_") as tmp:
        with zipfile.ZipFile(zpath, "r") as zf:
            zf.extractall(tmp)
        gltf = None
        for dirpath, _, files in os.walk(tmp):
            for fn in files:
                if fn.lower().endswith((".gltf", ".glb")):
                    gltf = os.path.join(dirpath, fn)
                    break
            if gltf:
                break
        if not gltf:
            raise RuntimeError("no .gltf/.glb in archive")
        src_root = os.path.dirname(gltf)
        if os.path.isdir(target_dir):
            shutil.rmtree(target_dir)
        shutil.copytree(src_root, target_dir)
        return os.path.basename(gltf)


def convert_blend_zip(zpath, target_dir, blender, max_size):
    with tempfile.TemporaryDirectory(prefix="ph_blend_") as tmp:
        with zipfile.ZipFile(zpath, "r") as zf:
            zf.extractall(tmp)
        blend = None
        for dirpath, _, files in os.walk(tmp):
            for fn in files:
                if fn.lower().endswith(".blend"):
                    blend = os.path.join(dirpath, fn)
                    break
            if blend:
                break
        if not blend:
            raise RuntimeError("no .blend in archive")
        if os.path.isdir(target_dir):
            shutil.rmtree(target_dir)
        os.makedirs(target_dir, exist_ok=True)
        glb_out = os.path.join(target_dir, os.path.basename(target_dir) + ".glb")
        py = os.path.join(tmp, "export_glb.py")
        with open(py, "w", encoding="utf-8") as f:
            f.write("import bpy, sys\n")
            f.write("argv = sys.argv[sys.argv.index('--') + 1:]\n")
            f.write("src, dst = argv[0], argv[1]\n")
            f.write("bpy.ops.wm.open_mainfile(filepath=src)\n")
            f.write("meshes = [o for o in bpy.context.scene.objects if o.type == 'MESH']\n")
            f.write("bpy.ops.object.select_all(action='DESELECT')\n")
            f.write("for o in meshes:\n    o.select_set(True)\n")
            f.write("if meshes:\n    bpy.context.view_layer.objects.active = meshes[0]\n")
            f.write("    bpy.ops.object.join()\n")
            f.write("    obj = bpy.context.view_layer.objects.active\n")
            f.write("    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)\n")
            f.write("    bb = [obj.matrix_world @ __import__('mathutils').Vector(c) for c in obj.bound_box]\n")
            f.write("    miny = min(v.y for v in bb)\n")
            f.write("    obj.location.y -= miny\n")
            f.write("    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)\n")
            f.write("    bpy.ops.export_scene.gltf(filepath=dst, export_format='GLB', use_selection=True,\n")
            f.write("        export_apply=True, export_materials='EXPORT', export_image_format='AUTO')\n")
        cmd = [blender, "--background", "--python", py, "--", blend, glb_out]
        res = subprocess.run(cmd, capture_output=True, text=True, timeout=600)
        if res.returncode != 0 or not os.path.exists(glb_out):
            raise RuntimeError("Blender conversion failed: " + (res.stderr or res.stdout)[-300:])
        return os.path.basename(glb_out)


def write_meta(target_dir, folder, asset_class):
    is_food = asset_class == "Food & Tableware"
    mass = 1.5 if is_food else 4.0
    meta = {
        "colliderType": "box",
        "mass": mass,
        "friction": 0.6,
        "restitution": 0.05,
        "destructible": True,
        "snapGridMeters": 0.25,
        "supportTag": "prop",
        "breakStageAssetId": "",
        "material": {
            "porosity": 0.1,
            "pomScaleOverride": -1.0,
            "isFoliageOrFabric": False,
        },
        "breakImpulseThreshold": 4.0,
    }
    with open(os.path.join(target_dir, folder + ".meta.json"), "w", encoding="utf-8") as f:
        json.dump(meta, f, indent=2)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--downloads", default=r"C:\Users\sammy\Downloads")
    ap.add_argument("--out", default="assets_src")
    ap.add_argument("--only", default="", help="comma-separated asset ids (without _4k/_8k)")
    ap.add_argument("--all", action="store_true")
    ap.add_argument("--prefix", default="zz_")
    ap.add_argument("--max-size", type=int, default=4096)
    ap.add_argument("--blender", default=r"C:\Program Files\Blender Foundation\Blender 5.3\blender.exe")
    args = ap.parse_args()

    only = set(x.strip().lower() for x in args.only.split(",") if x.strip())
    packs_root = os.path.join(args.out, "packs")
    os.makedirs(packs_root, exist_ok=True)
    manifest_path = os.path.join(args.out, "ASSETS_MANIFEST.json")
    manifest = {}
    if os.path.exists(manifest_path):
        with open(manifest_path, "r", encoding="utf-8") as f:
            manifest = json.load(f)
    manifest.setdefault("version", 2)
    manifest.setdefault("licenseDefault", "CC0")
    models = manifest.setdefault("models", [])

    imported = []
    skipped = []
    for fn in sorted(os.listdir(args.downloads)):
        low = fn.lower()
        if low.endswith(".crdownload"):
            skipped.append((fn, "crdownload"))
            continue
        if not low.endswith(".zip") or "(1)" in fn:
            if low.endswith(".zip"):
                skipped.append((fn, "duplicate"))
            continue
        is_gltf = "_gltf.zip" in low or low.endswith(".gltf.zip")
        is_blend = "_blend.zip" in low or low.endswith(".blend.zip")
        if not (is_gltf or is_blend):
            continue
        aid = asset_id_from_archive(fn)
        if not args.all and aid.lower() not in only:
            continue
        folder = args.prefix + aid
        target = os.path.join(packs_root, folder)
        try:
            if is_gltf:
                gltf_name = extract_gltf_zip(os.path.join(args.downloads, fn), target)
            else:
                if not os.path.exists(args.blender):
                    skipped.append((fn, "blender missing"))
                    continue
                gltf_name = convert_blend_zip(os.path.join(args.downloads, fn), target, args.blender, args.max_size)
            resized = downsample_images(target, args.max_size)
            asset_class = classify(aid)
            write_meta(target, folder, asset_class)
            entry = {
                "assetId": folder,
                "name": folder,
                "sourceAssetId": aid,
                "folder": target.replace("\\", "/"),
                "gltfFile": (target + "/" + gltf_name).replace("\\", "/"),
                "metaFile": (target + "/" + folder + ".meta.json").replace("\\", "/"),
                "license": "CC0",
                "source": "4K CC0 Poly Haven",
                "url": "https://polyhaven.com/a/" + aid,
                "sourceArchive": fn,
                "assetClass": asset_class,
                "normalConvention": "opengl_+y",
                "onDiskTextureSize": args.max_size,
                "onDiskResized": [{"file": a, "resize": b} for a, b in resized],
                "lazy": False,
            }
            models[:] = [m for m in models if m.get("name") != folder and m.get("assetId") != folder]
            models.append(entry)
            imported.append({"name": folder, "class": asset_class, "gltf": gltf_name, "resized": len(resized), "archive": fn})
            print(f"[import] {folder}: class='{asset_class}' gltf={gltf_name} resized={len(resized)}")
        except Exception as exc:
            skipped.append((fn, str(exc)))
            print(f"[import] FAILED {fn}: {exc}")

    # Register EXR/HDR skies in the manifest (converted by tools/exr_to_hdr_batch.py).
    skies = manifest.setdefault("skies", [])
    hdr_dir = os.path.join(args.out, "skies")
    if os.path.isdir(hdr_dir):
        for fn in sorted(os.listdir(hdr_dir)):
            if not fn.lower().endswith(".hdr"):
                continue
            stem = os.path.splitext(fn)[0]
            if any(s.get("file", "").endswith(fn) for s in skies):
                continue
            skies.append({
                "name": stem,
                "file": "assets_src/skies/" + fn,
                "source": "user-supplied Poly Haven-style EXR converted via Blender OpenEXR -> Radiance HDR",
                "license": "CC0 (verify source archive)",
                "assetClass": "Skies (.exr/.hdr)",
                "onDiskResolution": "4096x2048",
            })
    manifest["skies"] = skies
    with open(manifest_path, "w", encoding="utf-8") as f:
        json.dump(manifest, f, indent=2)
    print(f"[import] done: imported={len(imported)} skipped={len(skipped)} skies={len(skies)}")
    for fn, reason in skipped[:30]:
        print(f"[import] skipped {fn}: {reason}")


if __name__ == "__main__":
    main()
