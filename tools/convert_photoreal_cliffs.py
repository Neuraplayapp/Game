"""Convert Poly Haven CC0 rock/cliff scan zips (gltf + 4k jpg textures) into
game-ready GLB cliff assets: one mesh, embedded baseColor + normal + ORM maps,
real-world metres, glTF +Y up, front +Z, pivot at base contact centre (y=0).

Usage:
  blender --background --factory-startup --python tools/convert_photoreal_cliffs.py -- <jobs.json> <out_root>

jobs.json entries: name, zip, maxTris (0 = keep scan density), source, url, license, note.
Optional: scale (uniform scale factor applied before grounding).
"""
import json
import os
import shutil
import sys
import tempfile
import time
import zipfile

import bpy  # pyright: ignore[reportMissingImports]
from mathutils import Matrix, Vector  # pyright: ignore[reportMissingImports]

argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
jobs = json.loads(open(argv[0], encoding="utf-8").read())
out_root = os.path.abspath(argv[1])


def tri_count(obj):
    return sum(len(p.vertices) - 2 for p in obj.data.polygons)


for job in jobs:
    name = job["name"]
    out_dir = os.path.join(out_root, name)
    os.makedirs(out_dir, exist_ok=True)
    tmp = tempfile.mkdtemp(prefix="ph_scan_")
    t0 = time.time()
    try:
        with zipfile.ZipFile(job["zip"]) as zf:
            zf.extractall(tmp)
        gltfs = [os.path.join(dp, f) for dp, _, fs in os.walk(tmp) for f in fs if f.endswith(".gltf")]
        bpy.ops.wm.read_factory_settings(use_empty=True)
        bpy.ops.import_scene.gltf(filepath=gltfs[0])
        objs = [o for o in bpy.context.scene.objects if o.type == "MESH"]
        if not objs:
            print(f"SCAN-FAIL {name}: no mesh")
            continue
        bpy.ops.object.select_all(action="DESELECT")
        for o in objs:
            o.select_set(True)
        bpy.context.view_layer.objects.active = objs[0]
        if len(objs) > 1:
            bpy.ops.object.join()
        obj = bpy.context.view_layer.objects.active
        bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)

        # Solid scans: enable backface culling on the imported material (exports as doubleSided=false).
        for slot in obj.material_slots:
            if slot.material is not None:
                slot.material.use_backface_culling = True

        tris0 = tri_count(obj)
        max_tris = int(job.get("maxTris", 0) or 0)
        if max_tris and tris0 > max_tris:
            mod = obj.modifiers.new("dec", "DECIMATE")
            mod.decimate_type = "COLLAPSE"
            mod.ratio = max_tris / float(tris0)
            mod.use_collapse_triangulate = True
            bpy.ops.object.modifier_apply(modifier=mod.name)

        scale = float(job.get("scale", 1.0) or 1.0)
        bb = [obj.matrix_world @ Vector(c) for c in obj.bound_box]
        mn = Vector((min(v.x for v in bb), min(v.y for v in bb), min(v.z for v in bb)))
        mx = Vector((max(v.x for v in bb), max(v.y for v in bb), max(v.z for v in bb)))
        off = Vector((-(mn.x + mx.x) * 0.5, -(mn.y + mx.y) * 0.5, -mn.z)) * scale
        mat = Matrix.Diagonal((scale, scale, scale, 1.0)) @ Matrix.Translation(off)
        obj.data.transform(mat)
        obj.data.update()

        bb = [obj.matrix_world @ Vector(c) for c in obj.bound_box]
        mn = Vector((min(v.x for v in bb), min(v.y for v in bb), min(v.z for v in bb)))
        mx = Vector((max(v.x for v in bb), max(v.y for v in bb), max(v.z for v in bb)))

        bpy.ops.object.select_all(action="DESELECT")
        obj.select_set(True)
        bpy.context.view_layer.objects.active = obj
        glb = os.path.join(out_dir, name + ".glb")
        bpy.ops.export_scene.gltf(
            filepath=glb, export_format="GLB", use_selection=True, export_apply=True,
            export_yup=True, export_image_format="AUTO", export_jpeg_quality=95,
            export_materials="EXPORT", export_texcoords=True, export_normals=True)
        tris = tri_count(obj)
        # Blender bbox is Z-up: x=width, y=depth, z=height -> glTF x=width, y=height, z=depth
        print(f"SCAN {name}: tris {tris0}->{tris} size_m=(x={mx.x - mn.x:.2f}, y_depth={mx.y - mn.y:.2f}, "
              f"z_height={mx.z - mn.z:.2f}) glb={os.path.getsize(glb) / 2**20:.1f}MiB "
              f"t={time.time() - t0:.1f}s")
    except Exception as exc:
        print(f"SCAN-FAIL {name}: {exc}")
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
print("DONE")
