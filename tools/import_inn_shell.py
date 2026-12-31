#!/usr/bin/env python3
"""Split Medieval_Inn (Inn01.blend) into material-family shell elements and cook
them into assets_src/buildings/ with tileable Poly Haven textures.

Run inside Blender 5.3 headless:

  blender --background --python tools/import_inn_shell.py -- \
      --src D:/ASSETS/Medieval_Inn.blend.zip --blend-name Inn01.blend \
      --out-dir assets_src/buildings --target-width 20 --texcap 1024 \
      --licence "user-supplied (CGTrader; verify distribution rights)"

The source Inn01 mesh has 22 material slots pointing at missing desktop
textures, so each material family is remapped to an existing local texture set
(ashlar_stone, aged_oak, slate_roof, cobblestone). Every group keeps the shared
normalised inn origin; the engine re-centres meshes on load, so each meta and
manifest entry records placeCenter (engine Y-up coordinates) to reassemble the
inn from its elements.
"""
import bpy  # pyright: ignore[reportMissingImports]
import bmesh  # pyright: ignore[reportMissingImports]
import json
import os
import re
import shutil
import sys
import tempfile
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

GROUPS = [
    {
        "name": "inn_shell_foundation",
        "mats": ["Foundation01"],
        "texset": "cobblestone",
        "supportTag": "foundation", "mass": 120.0, "friction": 0.7,
        "restitution": 0.03, "porosity": 0.15,
    },
    {
        "name": "inn_shell_stone",
        "mats": ["ExteriorWalls01", "InteriorWalls01", "InteriorRoomWalls01",
                 "BasementWalls01", "BasementExit01"],
        "texset": "ashlar_stone",
        "supportTag": "structure", "mass": 260.0, "friction": 0.65,
        "restitution": 0.04, "porosity": 0.10,
    },
    {
        "name": "inn_shell_timber",
        "mats": ["ExteriorPlanks01", "ExteriorDetail01", "InteriorDetail01",
                 "Supports01", "RoofBeams01", "RoofSupports01", "RoofWallls01",
                 "FloorBoards01", "Floor01", "Stairs01", "Railings01"],
        "texset": "aged_oak",
        "supportTag": "structure", "mass": 180.0, "friction": 0.6,
        "restitution": 0.05, "porosity": 0.25,
    },
    {
        "name": "inn_shell_roof",
        "mats": ["RoofExterior01", "RoofDetail01", "RoofInterior01"],
        "texset": "slate_roof",
        "supportTag": "roof", "mass": 140.0, "friction": 0.6,
        "restitution": 0.05, "porosity": 0.06,
    },
    {
        "name": "inn_shell_windows",
        "mats": ["Windows01", "Windows02"],
        "texset": "aged_oak",
        "supportTag": "structure", "mass": 60.0, "friction": 0.55,
        "restitution": 0.05, "porosity": 0.22,
    },
]


def parse_args():
    argv = sys.argv
    if "--" in argv:
        argv = argv[argv.index("--") + 1:]

    class A:
        src = ""
        blend_name = "Inn01.blend"
        out_dir = "assets_src/buildings"
        target_width = 20.0
        texcap = 1024
        licence = "user-supplied (CGTrader; verify distribution rights)"
    a = A()
    i = 0
    while i < len(argv):
        k = argv[i]
        if k == "--src": a.src = argv[i + 1]; i += 2
        elif k == "--blend-name": a.blend_name = argv[i + 1]; i += 2
        elif k == "--out-dir": a.out_dir = argv[i + 1]; i += 2
        elif k == "--target-width": a.target_width = float(argv[i + 1]); i += 2
        elif k == "--texcap": a.texcap = int(argv[i + 1]); i += 2
        elif k == "--licence": a.licence = argv[i + 1]; i += 2
        else: i += 1
    return a


def sanitize(name):
    name = re.sub(r"[^A-Za-z0-9_]+", "_", name.strip())
    return re.sub(r"_+", "_", name).strip("_")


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
        print("[inn_shell] capped %s/%s %dx%d -> %s" % (texset, role, w, h,
            os.path.basename(out)))
    return out


def make_textured_material(name, texset, cap, cache_dir):
    albedo = capped_texture(texset, "albedo", cap, cache_dir)
    normal = capped_texture(texset, "normal", cap, cache_dir)
    rough = capped_texture(texset, "roughness", cap, cache_dir)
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


def export_group(src_mesh, group, out_dir, mat, args):
    name = group["name"]
    bm = bmesh.new()
    bm.from_mesh(src_mesh)
    mat_names = [m.name if m is not None else "" for m in src_mesh.materials]
    wanted = set(group["mats"])
    drop = []
    for f in bm.faces:
        mname = mat_names[f.material_index] if f.material_index < len(mat_names) else ""
        if mname not in wanted:
            drop.append(f)
    bmesh.ops.delete(bm, geom=drop, context="FACES")
    if len(bm.faces) == 0:
        bm.free()
        return None
    me = bpy.data.meshes.new(name)
    bm.to_mesh(me)
    bm.free()
    me.materials.clear()
    me.materials.append(mat)
    for p in me.polygons:
        p.material_index = 0
    obj = bpy.data.objects.new(name, me)
    bpy.context.scene.collection.objects.link(obj)
    for o in bpy.context.scene.objects:
        o.select_set(False)
    obj.select_set(True)
    bpy.context.view_layer.objects.active = obj

    xs = [v.co.x for v in me.vertices]
    ys = [v.co.y for v in me.vertices]
    zs = [v.co.z for v in me.vertices]
    minx, maxx = min(xs), max(xs)
    miny, maxy = min(ys), max(ys)
    minz, maxz = min(zs), max(zs)
    # Engine Y-up coordinates before the loader's bounds-centre subtraction.
    place_center = [0.5 * (minx + maxx), 0.5 * (minz + maxz), -0.5 * (miny + maxy)]
    size = [maxx - minx, maxz - minz, maxy - miny]
    tris = sum(max(0, len(p.vertices) - 2) for p in me.polygons)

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
    print("[inn_shell] wrote %s tris=%d size(X,Y,Z)=%.2f %.2f %.2f center=(%.2f %.2f %.2f)" % (
        name, tris, size[0], size[1], size[2], place_center[0], place_center[1], place_center[2]))
    return {
        "name": name,
        "folder": "assets_src/buildings/" + name,
        "glb": os.path.relpath(glb, ROOT).replace("\\", "/"),
        "tris": tris,
        "sizeMeters": [round(size[0], 3), round(size[1], 3), round(size[2], 3)],
        "placeCenter": [round(place_center[0], 4), round(place_center[1], 4), round(place_center[2], 4)],
        "texset": group["texset"],
        "group": group["name"],
        "kind": group["supportTag"],
        "licence": args.licence,
        "source": args.src + ":" + args.blend_name,
        "texcap": args.texcap,
        "supportTag": group["supportTag"],
        "mass": group["mass"],
        "friction": group["friction"],
        "restitution": group["restitution"],
        "porosity": group["porosity"],
    }


def main():
    args = parse_args()
    if not args.src:
        print("[inn_shell] --src is required")
        sys.exit(2)
    out_dir = args.out_dir if os.path.isabs(args.out_dir) else os.path.join(ROOT, args.out_dir)
    os.makedirs(out_dir, exist_ok=True)

    tmp = None
    src_path = os.path.abspath(args.src)
    if src_path.lower().endswith(".zip"):
        tmp = tempfile.mkdtemp(prefix="inn_shell_")
        with zipfile.ZipFile(src_path) as z:
            names = [n for n in z.namelist() if os.path.basename(n) == args.blend_name]
            if not names:
                print("[inn_shell] blend not in archive:", args.blend_name)
                sys.exit(2)
            z.extract(names[0], tmp)
            blend_path = os.path.join(tmp, names[0])
    else:
        blend_path = src_path
    if not os.path.exists(blend_path):
        print("[inn_shell] blend missing", blend_path)
        sys.exit(2)

    bpy.ops.wm.open_mainfile(filepath=os.path.abspath(blend_path))
    objs = [o for o in bpy.context.scene.objects if o.type == "MESH"]
    if not objs:
        print("[inn_shell] no mesh in", blend_path)
        sys.exit(2)
    obj = None
    for o in objs:
        if o.name == "Inn01":
            obj = o
            break
    if obj is None:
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
    minx, maxx = min(xs), max(xs)
    miny, maxy = min(ys), max(ys)
    minz = min(zs)
    extent = max(maxx - minx, maxy - miny, 1e-6)
    s = args.target_width / extent
    cx, cy = 0.5 * (minx + maxx), 0.5 * (miny + maxy)
    for v in me.vertices:
        v.co.x = (v.co.x - cx) * s
        v.co.y = (v.co.y - cy) * s
        v.co.z = (v.co.z - minz) * s
    me.update()
    print("[inn_shell] normalised %s: %d polys, scale %.4f, target width %.1f m" % (
        obj.name, len(me.polygons), s, args.target_width))

    cache_dir = os.path.join(out_dir, "_texcache")
    entries = []
    for group in GROUPS:
        mat = make_textured_material(group["name"] + "_mat", group["texset"], args.texcap, cache_dir)
        e = export_group(me, group, out_dir, mat, args)
        if e is not None:
            entries.append(e)

    manifest_path = os.path.join(out_dir, "_buildings_manifest.json")
    manifest = {"assets": []}
    if os.path.exists(manifest_path):
        try:
            manifest = json.load(open(manifest_path, "r", encoding="utf-8"))
        except Exception:
            manifest = {"assets": []}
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
            "friction": e["friction"],
            "restitution": e["restitution"],
            "destructible": True,
            "snapGridMeters": 1.0,
            "supportTag": e["supportTag"],
            "breakStageAssetId": "",
            "material": {
                "porosity": e["porosity"],
                "pomScaleOverride": -1.0,
                "isFoliageOrFabric": False,
            },
            "assetId": e["assetId"],
            "phase": 4,
            "importKind": e["kind"],
            "licence": args.licence,
            "source": e["source"],
            "placeCenter": e["placeCenter"],
        }
        mp = os.path.join(out_dir, e["name"], e["name"] + ".meta.json")
        with open(mp, "w", encoding="utf-8") as f:
            json.dump(meta, f, indent=2)
        e["meta"] = os.path.relpath(mp, ROOT).replace("\\", "/")
        by_name[e["name"]] = e
    manifest["assets"] = [by_name[k] for k in sorted(by_name)]
    with open(manifest_path, "w", encoding="utf-8") as f:
        json.dump(manifest, f, indent=2)
    print("[inn_shell] manifest %s assets=%d new=%d" % (manifest_path, len(manifest["assets"]), len(entries)))
    if tmp:
        shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    main()
