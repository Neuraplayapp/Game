#!/usr/bin/env python3
"""Import Medieval_Inn tavern furniture elements (separate .blend files inside
Medieval_Inn.blend.zip) into assets_src/buildings/inn_prop_* with the local
aged_oak texture set.

  blender --background --python tools/import_inn_props.py -- \
      --src D:/ASSETS/Medieval_Inn.blend.zip --out-dir assets_src/buildings \
      --texcap 1024 --licence "user-supplied (CGTrader; verify rights)"

Each prop keeps its real size (metres), is centred in XZ with ground at Y=0,
gets a stable assetId from the buildings manifest and a breakable prop meta.
"""
import bpy  # pyright: ignore[reportMissingImports]
import json
import os
import shutil
import sys
import tempfile
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

PROPS = [
    ("Table01.blend", "inn_prop_wood_table01", 60.0),
    ("TableSet01.blend", "inn_prop_wood_tableset01", 80.0),
    ("Bench01.blend", "inn_prop_wood_bench01", 30.0),
    ("Bench03.blend", "inn_prop_wood_bench03", 35.0),
    ("Stool02.blend", "inn_prop_wood_stool02", 10.0),
    ("Shelf01.blend", "inn_prop_wood_shelf01", 25.0),
]
TEXSET = "aged_oak"


def parse_args():
    argv = sys.argv
    if "--" in argv:
        argv = argv[argv.index("--") + 1:]

    class A:
        src = ""
        out_dir = "assets_src/buildings"
        texcap = 1024
        licence = "user-supplied (CGTrader; verify distribution rights)"
    a = A()
    i = 0
    while i < len(argv):
        k = argv[i]
        if k == "--src": a.src = argv[i + 1]; i += 2
        elif k == "--out-dir": a.out_dir = argv[i + 1]; i += 2
        elif k == "--texcap": a.texcap = int(argv[i + 1]); i += 2
        elif k == "--licence": a.licence = argv[i + 1]; i += 2
        else: i += 1
    return a


def capped_texture(texset, role, cap, cache_dir):
    src = os.path.join(ROOT, "assets_src", "textures", texset, role + ".jpg")
    if not os.path.exists(src):
        return None
    os.makedirs(cache_dir, exist_ok=True)
    out = os.path.join(cache_dir, "%s_%d_%s.jpg" % (texset, cap, role))
    if not os.path.exists(out):
        img = bpy.data.images.load(src, check_existing=False)
        w, h = img.size
        if max(w, h) > cap:
            s = float(cap) / float(max(w, h))
            img.scale(max(1, int(w * s)), max(1, int(h * s)))
        img.filepath_raw = out
        img.file_format = "JPEG"
        img.save()
        bpy.data.images.remove(img)
    return out


def make_material(name, cap, cache_dir):
    albedo = capped_texture(TEXSET, "albedo", cap, cache_dir)
    normal = capped_texture(TEXSET, "normal", cap, cache_dir)
    rough = capped_texture(TEXSET, "roughness", cap, cache_dir)
    mat = bpy.data.materials.new(name)
    mat.use_nodes = True
    nt = mat.node_tree
    nt.nodes.clear()
    out = nt.nodes.new("ShaderNodeOutputMaterial")
    bsdf = nt.nodes.new("ShaderNodeBsdfPrincipled")
    nt.links.new(bsdf.outputs["BSDF"], out.inputs["Surface"])
    bsdf.inputs["Metallic"].default_value = 0.0
    if albedo:
        t = nt.nodes.new("ShaderNodeTexImage")
        t.image = bpy.data.images.load(albedo, check_existing=False)
        nt.links.new(t.outputs["Color"], bsdf.inputs["Base Color"])
    if rough:
        t = nt.nodes.new("ShaderNodeTexImage")
        t.image = bpy.data.images.load(rough, check_existing=False)
        nt.links.new(t.outputs["Color"], bsdf.inputs["Roughness"])
    if normal:
        t = nt.nodes.new("ShaderNodeTexImage")
        t.image = bpy.data.images.load(normal, check_existing=False)
        t.image.colorspace_settings.name = "Non-Color"
        nm = nt.nodes.new("ShaderNodeNormalMap")
        nt.links.new(t.outputs["Color"], nm.inputs["Color"])
        nt.links.new(nm.outputs["Normal"], bsdf.inputs["Normal"])
    return mat


def main():
    args = parse_args()
    if not args.src:
        print("[inn_props] --src required")
        sys.exit(2)
    out_dir = args.out_dir if os.path.isabs(args.out_dir) else os.path.join(ROOT, args.out_dir)
    os.makedirs(out_dir, exist_ok=True)
    cache_dir = os.path.join(out_dir, "_texcache")

    tmp = tempfile.mkdtemp(prefix="inn_props_")
    z = zipfile.ZipFile(args.src)
    entries = []
    for blend, name, mass in PROPS:
        names = [n for n in z.namelist() if os.path.basename(n) == blend]
        if not names:
            print("[inn_props] missing in archive:", blend)
            continue
        z.extract(names[0], tmp)
        blend_path = os.path.join(tmp, names[0])
        bpy.ops.wm.open_mainfile(filepath=os.path.abspath(blend_path))
        objs = [o for o in bpy.context.scene.objects if o.type == "MESH"]
        if not objs:
            print("[inn_props] no mesh in", blend)
            continue
        obj = max(objs, key=lambda o: len(o.data.polygons))
        for o in bpy.context.scene.objects:
            o.select_set(False)
        obj.select_set(True)
        bpy.context.view_layer.objects.active = obj
        bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
        me = obj.data
        xs = [v.co.x for v in me.vertices]
        ys = [v.co.y for v in me.vertices]
        zs = [v.co.z for v in me.vertices]
        cx, cy, minz = 0.5 * (min(xs) + max(xs)), 0.5 * (min(ys) + max(ys)), min(zs)
        for v in me.vertices:
            v.co.x -= cx
            v.co.y -= cy
            v.co.z -= minz
        me.update()
        mat = make_material(name + "_mat", args.texcap, cache_dir)
        me.materials.clear()
        me.materials.append(mat)
        for p in me.polygons:
            p.material_index = 0
        folder = os.path.join(out_dir, name)
        os.makedirs(folder, exist_ok=True)
        glb = os.path.join(folder, name + ".glb")
        bpy.ops.export_scene.gltf(
            filepath=os.path.abspath(glb),
            export_format="GLB",
            use_selection=True,
            export_apply=True,
            export_yup=True,
            export_materials="EXPORT",
            export_image_format="AUTO",
            export_jpeg_quality=90,
            export_texture_dir="",
            export_texcoords=True,
            export_normals=True,
            export_tangents=False,
            export_animations=False,
            export_skins=False,
            export_morph=False,
        )
        xs = [v.co.x for v in me.vertices]
        ys = [v.co.y for v in me.vertices]
        zs = [v.co.z for v in me.vertices]
        size = [max(xs) - min(xs), max(zs) - min(zs), max(ys) - min(ys)]
        tris = sum(max(0, len(p.vertices) - 2) for p in me.polygons)
        print("[inn_props] wrote %s tris=%d size(X,Y,Z)=%.2f %.2f %.2f" % (
            name, tris, size[0], size[1], size[2]))
        entries.append({
            "name": name,
            "folder": "assets_src/buildings/" + name,
            "glb": os.path.relpath(glb, ROOT).replace("\\", "/"),
            "tris": tris,
            "sizeMeters": [round(size[0], 3), round(size[1], 3), round(size[2], 3)],
            "kind": "prop",
            "mass": mass,
            "licence": args.licence,
            "source": args.src + ":" + blend,
            "texcap": args.texcap,
        })

    manifest_path = os.path.join(out_dir, "_buildings_manifest.json")
    manifest = {"assets": []}
    if os.path.exists(manifest_path):
        manifest = json.load(open(manifest_path, "r", encoding="utf-8"))
    by_name = {e["name"]: e for e in manifest.get("assets", []) if isinstance(e, dict)}
    used = set()
    for e in by_name.values():
        try:
            used.add(int(e.get("assetId", 0)))
        except Exception:
            pass
    next_id = 4200
    for e in entries:
        prev = by_name.get(e["name"])
        if isinstance(prev, dict) and prev.get("assetId"):
            e["assetId"] = int(prev["assetId"])
        else:
            while next_id in used:
                next_id += 1
            e["assetId"] = next_id
            used.add(next_id)
            next_id += 1
        meta = {
            "colliderType": "box",
            "mass": e["mass"],
            "friction": 0.55,
            "restitution": 0.05,
            "destructible": True,
            "snapGridMeters": 0.5,
            "supportTag": "prop",
            "breakStageAssetId": "",
            "material": {
                "porosity": 0.25,
                "pomScaleOverride": -1.0,
                "isFoliageOrFabric": False,
            },
            "assetId": e["assetId"],
            "phase": 4,
            "importKind": "prop",
            "licence": args.licence,
            "source": e["source"],
        }
        mp = os.path.join(out_dir, e["name"], e["name"] + ".meta.json")
        with open(mp, "w", encoding="utf-8") as f:
            json.dump(meta, f, indent=2)
        e["meta"] = os.path.relpath(mp, ROOT).replace("\\", "/")
        by_name[e["name"]] = e
    manifest["assets"] = [by_name[k] for k in sorted(by_name)]
    with open(manifest_path, "w", encoding="utf-8") as f:
        json.dump(manifest, f, indent=2)
    print("[inn_props] manifest assets=%d new=%d" % (len(manifest["assets"]), len(entries)))
    shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    main()
