#!/usr/bin/env python3
"""Import Phase 4 courtyard/inn building assets into assets_src/buildings/.

Runs inside Blender 5.3 headless:

  blender --background --python tools/import_building_assets.py -- \
      --src D:/ASSETS/modular_fort_01_8k.gltf.zip \
      --out-dir assets_src/buildings --texcap 1024 --kind structure \
      --licence "user-supplied (CGTrader; verify distribution rights)"

Behaviour:
  * extracts a .zip if needed, finds the main .gltf, caps referenced textures
    with PIL so each imported GLB stays inside the Phase 4 texture budget;
  * imports the glTF and exports one GLB per top-level mesh object (or one
    joined GLB with --single);
  * re-origins every piece to ground-centre (XZ centred, min Y = 0);
  * writes <name>.meta.json sidecars with break metadata and licence fields;
  * merges an entry into <out-dir>/_buildings_manifest.json.
"""
import json
import os
import re
import shutil
import sys
import tempfile
import zipfile

import bpy  # pyright: ignore[reportMissingImports]
import numpy as np
from mathutils import Vector  # pyright: ignore[reportMissingImports]

try:
    from PIL import Image
except Exception:
    Image = None

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

KIND_DEFAULTS = {
    "structure": {"supportTag": "structure", "mass": 140.0, "friction": 0.65,
                  "restitution": 0.04, "porosity": 0.10},
    "foundation": {"supportTag": "foundation", "mass": 180.0, "friction": 0.7,
                   "restitution": 0.03, "porosity": 0.12},
    "door": {"supportTag": "door", "mass": 28.0, "friction": 0.55,
             "restitution": 0.05, "porosity": 0.25},
    "iron": {"supportTag": "gate", "mass": 90.0, "friction": 0.45,
             "restitution": 0.06, "porosity": 0.02},
    "prop": {"supportTag": "prop", "mass": 35.0, "friction": 0.6,
             "restitution": 0.05, "porosity": 0.15},
    "cannon": {"supportTag": "prop", "mass": 420.0, "friction": 0.5,
               "restitution": 0.04, "porosity": 0.02},
}


def parse_args():
    argv = sys.argv
    if "--" in argv:
        argv = argv[argv.index("--") + 1:]

    class A:
        src = ""
        out_dir = "assets_src/buildings"
        texcap = 1024
        kind = "structure"
        name = ""
        single = False
        licence = "user-supplied (verify distribution rights)"
        source = ""
        only = ""
    a = A()
    i = 0
    while i < len(argv):
        k = argv[i]
        if k == "--src": a.src = argv[i + 1]; i += 2
        elif k == "--out-dir": a.out_dir = argv[i + 1]; i += 2
        elif k == "--texcap": a.texcap = int(argv[i + 1]); i += 2
        elif k == "--kind": a.kind = argv[i + 1]; i += 2
        elif k == "--name": a.name = argv[i + 1]; i += 2
        elif k == "--only": a.only = argv[i + 1]; i += 2
        elif k == "--single": a.single = True; i += 1
        elif k == "--licence": a.licence = argv[i + 1]; i += 2
        elif k == "--source": a.source = argv[i + 1]; i += 2
        else: i += 1
    return a


def sanitize(name):
    name = re.sub(r"[^A-Za-z0-9_]+", "_", name.strip())
    name = re.sub(r"_+", "_", name).strip("_")
    return name


def find_gltf(root):
    cands = []
    for dirpath, _dirs, files in os.walk(root):
        for f in files:
            low = f.lower()
            if low.endswith(".gltf") or low.endswith(".glb"):
                cands.append(os.path.join(dirpath, f))
    if not cands:
        return ""
    for c in cands:
        if "_4k" in os.path.basename(c).lower():
            return c
    return sorted(cands)[0]


def find_blend(root):
    if os.path.isfile(root) and root.lower().endswith(".blend"):
        return root
    cands = []
    for dirpath, _dirs, files in os.walk(root):
        for f in files:
            if f.lower().endswith(".blend"):
                cands.append(os.path.join(dirpath, f))
    return sorted(cands)[0] if cands else ""


def relink_and_cap_blend_images(work_dir, cap):
    """Point missing blend images at extracted files, convert EXR -> PNG and cap size."""
    by_name = {}
    by_stem = {}
    for dirpath, _dirs, files in os.walk(work_dir):
        for f in files:
            p = os.path.join(dirpath, f)
            low = f.lower()
            by_name.setdefault(low, p)
            by_stem.setdefault(os.path.splitext(low)[0], p)
    out_dir = os.path.join(work_dir, "_capped_textures")
    os.makedirs(out_dir, exist_ok=True)
    done = 0
    for img in list(bpy.data.images):
        if img.type != "IMAGE" or img.source != "FILE":
            continue
        raw = img.filepath.replace("\\", "/")
        base = raw.split("/")[-1]
        stem = os.path.splitext(base.lower())[0]
        src = by_name.get(base.lower()) or by_stem.get(stem)
        if src is None:
            continue
        low = src.lower()
        w, h = img.size
        need_cap = max(w, h) > cap
        is_exr = low.endswith(".exr")
        if not need_cap and not is_exr:
            img.filepath = src
            try:
                img.reload()
            except Exception:
                pass
            continue
        try:
            img.filepath = src
            img.reload()
            w, h = img.size
            if max(w, h) > cap:
                s = float(cap) / float(max(w, h))
                img.scale(max(1, int(w * s)), max(1, int(h * s)))
                w, h = img.size
            stem = os.path.splitext(os.path.basename(src))[0]
            ext = ".png" if is_exr else os.path.splitext(src)[1].lower()
            if ext not in (".png", ".jpg", ".jpeg"):
                ext = ".png"
            out = os.path.join(out_dir, stem + ext)
            img.filepath_raw = out
            img.file_format = "JPEG" if ext in (".jpg", ".jpeg") else "PNG"
            img.save()
            img.filepath = out
            img.reload()
            done += 1
            print("[import_building] blend image %s -> %s (%dx%d)" % (
                base, os.path.basename(out), w, h))
        except Exception as e:
            print("[import_building] blend image cap failed", base, e)
    return done


def _is_image_file(path):
    try:
        with open(path, "rb") as f:
            head = f.read(8)
        return (head.startswith(b"\xff\xd8") or head.startswith(b"\x89PNG") or
                head.startswith(b"RIFF"))
    except Exception:
        return False


def repair_invalid_textures(gltf_path, cap):
    """Replace broken/missing metallic-roughness maps with an arm map derived from
    the base colour so every material has real roughness variation (E23)."""
    if gltf_path.lower().endswith(".glb"):
        return 0
    try:
        j = json.load(open(gltf_path, "r", encoding="utf-8"))
    except Exception:
        return 0
    base_dir = os.path.dirname(gltf_path)
    images = j.get("images", [])
    textures = j.get("textures", [])

    def image_path(idx):
        if idx is None or idx < 0 or idx >= len(images):
            return ""
        uri = images[idx].get("uri", "")
        if not uri or uri.startswith("data:"):
            return ""
        return os.path.normpath(os.path.join(base_dir, uri.replace("/", os.sep)))

    def texture_image(tex_info):
        if not isinstance(tex_info, dict):
            return None
        ti = tex_info.get("index")
        if ti is None or ti < 0 or ti >= len(textures):
            return None
        return textures[ti].get("source")

    repaired = 0
    for mat in j.get("materials", []):
        pbr = mat.get("pbrMetallicRoughness", {})
        mr_idx = texture_image(pbr.get("metallicRoughnessTexture"))
        if mr_idx is None:
            continue
        mr_path = image_path(mr_idx)
        if not mr_path or not os.path.exists(mr_path) or _is_image_file(mr_path):
            continue
        bc_idx = texture_image(pbr.get("baseColorTexture"))
        bc_path = image_path(bc_idx)
        if not bc_path or not os.path.exists(bc_path) or not _is_image_file(bc_path):
            print("[import_building] invalid map and no base colour to rebuild from:", mr_path)
            continue
        try:
            base = bpy.data.images.load(bc_path, check_existing=False)
            w, h = base.size
            if max(w, h) > cap:
                s = float(cap) / float(max(w, h))
                base.scale(max(1, int(w * s)), max(1, int(h * s)))
                w, h = base.size
            px = np.empty(w * h * 4, dtype=np.float32)
            base.pixels.foreach_get(px)
            px = px.reshape(h, w, 4)
            lum = 0.2126 * px[:, :, 0] + 0.7152 * px[:, :, 1] + 0.0722 * px[:, :, 2]
            yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)
            grain = 0.05 * np.sin(xx * 0.37 + yy * 0.11) + 0.03 * np.sin(yy * 0.53 - xx * 0.07)
            rough = np.clip(0.42 + 0.5 * (1.0 - np.clip(lum, 0.0, 1.0)) + grain, 0.18, 0.95)
            arm = np.ones((h, w, 4), dtype=np.float32)
            arm[:, :, 0] = 1.0   # AO
            arm[:, :, 1] = rough  # roughness (glTF G)
            arm[:, :, 2] = 0.0   # metallic (glTF B)
            out = bpy.data.images.new("arm_repair", w, h, alpha=False)
            out.pixels.foreach_set(arm.reshape(-1))
            out.filepath_raw = mr_path
            out.file_format = "JPEG"
            out.save()
            bpy.data.images.remove(out)
            bpy.data.images.remove(base)
            repaired += 1
            print("[import_building] rebuilt missing roughness map %s from %s (%dx%d)" % (
                os.path.basename(mr_path), os.path.basename(bc_path), w, h))
        except Exception as e:
            print("[import_building] map repair failed", mr_path, e)
    return repaired


def cap_gltf_textures(gltf_path, cap):
    """Downscale referenced external images in place using Blender's image API."""
    if gltf_path.lower().endswith(".glb"):
        return 0
    try:
        j = json.load(open(gltf_path, "r", encoding="utf-8"))
    except Exception:
        return 0
    base = os.path.dirname(gltf_path)
    resized = 0
    for img in j.get("images", []):
        uri = img.get("uri", "")
        if not uri or uri.startswith("data:"):
            continue
        p = os.path.normpath(os.path.join(base, uri.replace("/", os.sep)))
        if not os.path.exists(p):
            continue
        low = p.lower()
        if not low.endswith((".jpg", ".jpeg", ".png", ".webp", ".bmp")):
            continue
        try:
            im = bpy.data.images.load(p, check_existing=False)
            w, h = im.size
            if max(w, h) <= cap:
                bpy.data.images.remove(im)
                continue
            s = float(cap) / float(max(w, h))
            nw, nh = max(1, int(w * s)), max(1, int(h * s))
            im.scale(nw, nh)
            im.filepath_raw = p
            im.file_format = "JPEG" if low.endswith((".jpg", ".jpeg")) else "PNG"
            im.save()
            bpy.data.images.remove(im)
            resized += 1
            print("[import_building] texture cap %s %dx%d -> %dx%d" % (
                os.path.basename(p), w, h, nw, nh))
        except Exception as e:
            print("[import_building] texture cap failed", p, e)
    return resized


def tri_count(obj):
    return sum(max(0, len(p.vertices) - 2) for p in obj.data.polygons)


def export_object(obj, name, out_dir, args):
    for o in bpy.context.scene.objects:
        o.select_set(False)
    obj.select_set(True)
    bpy.context.view_layer.objects.active = obj

    # Detach from any parent while keeping world placement, then bake transforms.
    if obj.parent is not None:
        mw = obj.matrix_world.copy()
        obj.parent = None
        obj.matrix_world = mw
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)

    # Ground-centre: XZ centre at origin, lowest point at z = 0 (Blender is Z-up).
    corners = [obj.matrix_world @ Vector(c) for c in obj.bound_box]
    minx = min(c.x for c in corners)
    maxx = max(c.x for c in corners)
    miny = min(c.y for c in corners)
    maxy = max(c.y for c in corners)
    minz = min(c.z for c in corners)
    obj.location.x -= 0.5 * (minx + maxx)
    obj.location.y -= 0.5 * (miny + maxy)
    obj.location.z -= minz
    bpy.ops.object.transform_apply(location=True, rotation=False, scale=False)

    out_folder = os.path.join(out_dir, name)
    os.makedirs(out_folder, exist_ok=True)
    glb_path = os.path.join(out_folder, name + ".glb")
    bpy.ops.export_scene.gltf(
        filepath=os.path.abspath(glb_path),
        export_format="GLB",
        use_selection=True,
        export_apply=True,
        export_yup=True,
        export_materials="EXPORT",
        export_image_format="AUTO",
        export_jpeg_quality=92,
        export_texture_dir="",
        export_texcoords=True,
        export_normals=True,
        export_tangents=False,
        export_animations=False,
        export_skins=False,
        export_morph=False,
    )

    dims = obj.dimensions
    tris = tri_count(obj)
    kind = KIND_DEFAULTS.get(args.kind, KIND_DEFAULTS["structure"])
    meta = {
        "colliderType": "box",
        "mass": kind["mass"],
        "friction": kind["friction"],
        "restitution": kind["restitution"],
        "destructible": True,
        "snapGridMeters": 1.0,
        "supportTag": kind["supportTag"],
        "breakStageAssetId": "",
        "material": {
            "porosity": kind["porosity"],
            "pomScaleOverride": -1.0,
            "isFoliageOrFabric": False,
        },
        "licence": args.licence,
        "source": args.source or args.src,
        "phase": 4,
        "importKind": args.kind,
    }
    meta_path = os.path.join(out_folder, name + ".meta.json")
    with open(meta_path, "w", encoding="utf-8") as f:
        json.dump(meta, f, indent=2)
    entry = {
        "name": name,
        "folder": "assets_src/buildings/" + name,
        "glb": os.path.relpath(glb_path, ROOT).replace("\\", "/"),
        "meta": os.path.relpath(meta_path, ROOT).replace("\\", "/"),
        "tris": tris,
        "sizeMeters": [round(float(dims.x), 3), round(float(dims.z), 3), round(float(dims.y), 3)],
        "kind": args.kind,
        "licence": args.licence,
        "source": args.source or args.src,
        "sourceArchive": args.src,
        "texcap": args.texcap,
    }
    print("[import_building] wrote %s tris=%d size(X,Y,Z)=%.2f %.2f %.2f" % (
        name, tris, dims.x, dims.z, dims.y))
    return entry


def main():
    args = parse_args()
    if not args.src:
        print("[import_building] --src is required")
        sys.exit(2)
    out_dir = args.out_dir if os.path.isabs(args.out_dir) else os.path.join(ROOT, args.out_dir)
    os.makedirs(out_dir, exist_ok=True)

    tmp = None
    work_dir = ""
    src_path = os.path.abspath(args.src)
    if src_path.lower().endswith(".zip"):
        tmp = tempfile.mkdtemp(prefix="import_building_")
        with zipfile.ZipFile(src_path) as z:
            z.extractall(tmp)
        work_dir = tmp
        gltf_path = find_gltf(tmp)
        blend_path = "" if gltf_path else find_blend(tmp)
    elif src_path.lower().endswith(".blend"):
        gltf_path = ""
        work_dir = os.path.dirname(src_path)
        blend_path = src_path
    else:
        work_dir = src_path if os.path.isdir(src_path) else os.path.dirname(src_path)
        gltf_path = find_gltf(src_path) if os.path.isdir(src_path) else src_path
        blend_path = ""
    if not gltf_path and not blend_path:
        print("[import_building] no glTF/GLB/blend found in", args.src)
        sys.exit(2)
    if blend_path:
        if not os.path.exists(blend_path):
            print("[import_building] blend missing", blend_path)
            sys.exit(2)
        bpy.ops.wm.open_mainfile(filepath=os.path.abspath(blend_path))
        resized = relink_and_cap_blend_images(work_dir, args.texcap)
        repaired = 0
        objs = [o for o in bpy.context.scene.objects
                if o.type == "MESH" and not o.name.lower().startswith("wdg_")]
    else:
        bpy.ops.wm.read_factory_settings(use_empty=True)
        repaired = repair_invalid_textures(gltf_path, args.texcap)
        resized = cap_gltf_textures(gltf_path, args.texcap)
        bpy.ops.import_scene.gltf(filepath=os.path.abspath(gltf_path))
        objs = [o for o in bpy.context.scene.objects if o.type == "MESH"]
    if not objs:
        print("[import_building] no mesh objects in", args.src)
        sys.exit(2)

    entries = []
    if args.single:
        name = sanitize(args.name or os.path.splitext(os.path.basename(src_path))[0])
        bpy.ops.object.select_all(action="DESELECT")
        for o in objs:
            o.select_set(True)
        bpy.context.view_layer.objects.active = objs[0]
        if len(objs) > 1:
            bpy.ops.object.join()
        obj = bpy.context.view_layer.objects.active
        obj.name = name
        entries.append(export_object(obj, name, out_dir, args))
    else:
        for o in objs:
            name = sanitize(args.name + "_" + o.name if args.name else o.name)
            if not name:
                continue
            if args.only and args.only not in name:
                continue
            entries.append(export_object(o, name, out_dir, args))

    manifest_path = os.path.join(out_dir, "_buildings_manifest.json")
    manifest = {"assets": []}
    if os.path.exists(manifest_path):
        try:
            manifest = json.load(open(manifest_path, "r", encoding="utf-8"))
        except Exception:
            manifest = {"assets": []}
    by_name = {e["name"]: e for e in manifest.get("assets", []) if isinstance(e, dict)}
    used_ids = set()
    for e in by_name.values():
        try:
            used_ids.add(int(e.get("assetId", 0)))
        except Exception:
            pass
    next_id = 4200
    for e in entries:
        prev = by_name.get(e["name"])
        if isinstance(prev, dict) and prev.get("assetId"):
            e["assetId"] = int(prev["assetId"])
        else:
            while next_id in used_ids:
                next_id += 1
            e["assetId"] = next_id
            used_ids.add(next_id)
            next_id += 1
        mp = os.path.join(out_dir, e["name"], e["name"] + ".meta.json")
        try:
            m = json.load(open(mp, "r", encoding="utf-8"))
            m["assetId"] = e["assetId"]
            with open(mp, "w", encoding="utf-8") as f:
                json.dump(m, f, indent=2)
        except Exception:
            pass
        by_name[e["name"]] = e
    manifest["assets"] = [by_name[k] for k in sorted(by_name)]
    with open(manifest_path, "w", encoding="utf-8") as f:
        json.dump(manifest, f, indent=2)
    print("[import_building] manifest %s assets=%d resizedTextures=%d repairedTextures=%d" % (
        manifest_path, len(manifest["assets"]), resized, repaired))
    if tmp:
        shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    main()
