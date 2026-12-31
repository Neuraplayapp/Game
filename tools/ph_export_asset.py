"""Blender helper: build a clean game-ready GLB from a Poly Haven .blend.

Run with:
  blender --background --python tools/ph_export_asset.py -- \
      <blend> <out.glb> <mode> <seed>

Modes:
  tree        pick the best _LOD object, decimate to budget, centre bottom
  rock        pick one rock (lowest LOD or largest member of a set)
  grass_patch scatter grass card variants into a small dense clump
  grass_clump scatter a few large grass clumps around the origin
  plant_patch scatter flower/plant variants into a small clump
  cluster     join all meshes (e.g. dry branches pile)
  single      bake and export the largest mesh

Materials are rewritten from scratch using normalized texture files next to
the source .blend (the importer converts EXR/PNG maps to JPG and composes
RGBA alpha albedo before calling this script). A sidecar .mats.json lists the
materials that need alphaMode MASK so the outer script can patch the GLB.
"""
import json
import math
import os
import random
import re
import sys

import bpy  # pyright: ignore[reportMissingImports]
import numpy as np
from mathutils import Matrix, Vector  # pyright: ignore[reportMissingImports]

argv = sys.argv[sys.argv.index("--") + 1:]
blend_path, out_glb, mode, seed_s = argv[0], argv[1], argv[2], argv[3]
seed = int(seed_s)
rng = random.Random(seed)

bpy.ops.wm.open_mainfile(filepath=blend_path)
scene = bpy.context.scene


def tri_count(o):
    try:
        o.data.calc_loop_triangles()
        return len(o.data.loop_triangles)
    except Exception:
        return len(o.data.polygons)


def collect_images(mat):
    seen = []
    seen_set = set()

    def walk(nt):
        if nt is None:
            return
        for n in nt.nodes:
            if n.type == "TEX_IMAGE" and n.image is not None:
                try:
                    p = bpy.path.abspath(n.image.filepath)
                except Exception:
                    p = ""
                if p and p not in seen_set:
                    seen_set.add(p)
                    seen.append(p)
            elif n.type == "GROUP" and getattr(n, "node_tree", None) is not None:
                walk(n.node_tree)

    if mat.use_nodes and mat.node_tree is not None:
        walk(mat.node_tree)
    return seen


def role_of(path):
    stem = os.path.splitext(os.path.basename(path))[0].lower()
    if "alpha" in stem:
        return "alpha"
    if "nor" in stem:
        return "normal"
    if "rough" in stem:
        return "rough"
    if "diff" in stem or "albedo" in stem or "basecolor" in stem:
        if "dry" in stem:
            return "diff_dry"
        return "diff"
    if "arm" in stem:
        return "arm"
    return "skip"


def swap_ext(path, ext):
    return os.path.splitext(path)[0] + ext


def normalized_path(path, role):
    """Return the normalized on-disk map created by the importer."""
    low = path.lower()
    if low.endswith(".exr"):
        cand = swap_ext(path, ".jpg")
        if os.path.exists(cand):
            return cand
    if role in ("diff", "rough") and low.endswith(".png"):
        cand = swap_ext(path, ".jpg")
        if os.path.exists(cand):
            return cand
    return path


def load_tex(nt, path, srgb):
    img = bpy.data.images.load(path, check_existing=True)
    try:
        img.colorspace_settings.name = "sRGB" if srgb else "Non-Color"
    except Exception:
        pass
    node = nt.nodes.new("ShaderNodeTexImage")
    node.image = img
    node.interpolation = "Linear"
    return node


def rebuild_material(mat):
    imgs = collect_images(mat)
    roles = {}
    for p in imgs:
        r = role_of(p)
        if r == "skip":
            continue
        if r == "diff":
            if "diff" not in roles or "dry" in os.path.basename(roles["diff"]).lower():
                roles["diff"] = p
        elif r == "diff_dry":
            roles.setdefault("diff", p)
        else:
            roles.setdefault(r, p)

    diff = roles.get("diff")
    alpha = roles.get("alpha")
    rough = roles.get("rough")
    normal = roles.get("normal")
    has_alpha = False
    base = None
    if diff is not None:
        dn = normalized_path(diff, "diff")
        if alpha is not None:
            cand = swap_ext(dn, "_alpha.png")
            if os.path.exists(cand):
                base = cand
                has_alpha = True
        if base is None:
            base = dn

    mat.use_nodes = True
    nt = mat.node_tree
    nt.nodes.clear()
    out = nt.nodes.new("ShaderNodeOutputMaterial")
    bsdf = nt.nodes.new("ShaderNodeBsdfPrincipled")
    nt.links.new(bsdf.outputs["BSDF"], out.inputs["Surface"])
    try:
        bsdf.inputs["Metallic"].default_value = 0.0
    except Exception:
        pass
    if base is not None and os.path.exists(base):
        t = load_tex(nt, base, True)
        nt.links.new(t.outputs["Color"], bsdf.inputs["Base Color"])
        if has_alpha:
            nt.links.new(t.outputs["Alpha"], bsdf.inputs["Alpha"])
    elif diff is None and "arm" in roles:
        # Assets without a diffuse map (rare): skip base color.
        pass
    if rough is not None and os.path.exists(normalized_path(rough, "rough")):
        t = load_tex(nt, normalized_path(rough, "rough"), False)
        nt.links.new(t.outputs["Color"], bsdf.inputs["Roughness"])
    if normal is not None and os.path.exists(normalized_path(normal, "normal")):
        t = load_tex(nt, normalized_path(normal, "normal"), False)
        nm = nt.nodes.new("ShaderNodeNormalMap")
        nm.inputs["Strength"].default_value = 1.0
        nt.links.new(t.outputs["Color"], nm.inputs["Color"])
        nt.links.new(nm.outputs["Normal"], bsdf.inputs["Normal"])
    try:
        mat.use_backface_culling = False
    except Exception:
        pass
    if has_alpha:
        try:
            mat.blend_method = "CLIP"
        except Exception:
            pass
        try:
            mat.alpha_threshold = 0.5
        except Exception:
            pass
    return has_alpha


alpha_mats = []
for mat in list(bpy.data.materials):
    try:
        if rebuild_material(mat):
            alpha_mats.append(mat.name)
    except Exception as exc:
        print("[phexport] material rebuild failed %s: %s" % (mat.name, exc))


def bake_object(o):
    deps = bpy.context.evaluated_depsgraph_get()
    ev = o.evaluated_get(deps)
    try:
        me = bpy.data.meshes.new_from_object(ev, preserve_all_data_layers=True,
                                             depsgraph=deps)
    except TypeError:
        me = bpy.data.meshes.new_from_object(ev)
    ob = bpy.data.objects.new(o.name + "_bake", me)
    scene.collection.objects.link(ob)
    ob.matrix_world = o.matrix_world.copy()
    return ob


def place_instance(src, loc, yaw, scale):
    ob = bpy.data.objects.new(src.name + "_inst", src.data.copy())
    scene.collection.objects.link(ob)
    ob.location = loc
    ob.rotation_euler = (0.0, 0.0, yaw)
    ob.scale = (scale, scale, scale)
    return ob


def join_objects(objs):
    bpy.ops.object.select_all(action="DESELECT")
    for o in objs:
        o.select_set(True)
    bpy.context.view_layer.objects.active = objs[0]
    if len(objs) > 1:
        bpy.ops.object.join()
    return bpy.context.view_layer.objects.active


def apply_and_center(o):
    bpy.ops.object.select_all(action="DESELECT")
    o.select_set(True)
    bpy.context.view_layer.objects.active = o
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
    me = o.data
    n = len(me.vertices)
    if n == 0:
        return
    co = np.empty(n * 3, dtype=np.float32)
    me.vertices.foreach_get("co", co)
    co = co.reshape(n, 3)
    mn = co.min(axis=0)
    mx = co.max(axis=0)
    off = Vector((-(mn[0] + mx[0]) * 0.5, -(mn[1] + mx[1]) * 0.5, -mn[2]))
    me.transform(Matrix.Translation(off))
    print("[phexport] bounds size=(%.2f %.2f %.2f)" % (mx[0] - mn[0], mx[1] - mn[1],
                                                       mx[2] - mn[2]))


def decimate(o, target_tris):
    tris = tri_count(o)
    if tris <= target_tris * 1.05:
        return tris
    mod = o.modifiers.new("dec", "DECIMATE")
    mod.decimate_type = "COLLAPSE"
    mod.ratio = max(0.0005, float(target_tris) / float(tris))
    try:
        mod.use_collapse_triangulate = True
    except Exception:
        pass
    bpy.ops.object.select_all(action="DESELECT")
    o.select_set(True)
    bpy.context.view_layer.objects.active = o
    bpy.ops.object.modifier_apply(modifier=mod.name)
    return tri_count(o)


def lod_level(name):
    m = re.search(r"_LOD(\d+)$", name)
    return int(m.group(1)) if m else 0


def mat_variety(o):
    return len(set(m.name for m in o.data.materials if m is not None))


meshes = [o for o in scene.objects if o.type == "MESH" and len(o.data.vertices) > 0]
result = None

if mode == "tree":
    part_words = ("leaf", "leaves", "twig", "branch", "trunk", "stump")
    cands = [o for o in meshes if re.search(r"_LOD\d+$", o.name)
             and "geometry" not in o.name.lower()
             and not any(w in o.name.lower() for w in part_words)]
    multi = [o for o in cands if mat_variety(o) >= 2]
    pool = multi if multi else cands
    info = []
    for o in pool:
        info.append((o, tri_count(o), lod_level(o.name)))
    feasible = [x for x in info if x[1] <= 120000]
    if feasible:
        chosen = max(feasible, key=lambda x: x[1])[0]
    else:
        chosen = min(info, key=lambda x: x[1])[0]
    print("[phexport] tree base %s tris=%d" % (chosen.name, tri_count(chosen)))
    result = bake_object(chosen)
    target = 45000 if "jacaranda" not in chosen.name.lower() else 55000
    final = decimate(result, target)
    print("[phexport] tree decimated to %d tris" % final)
elif mode == "rock":
    cands = [o for o in meshes if re.search(r"_LOD\d+$", o.name)
             and "geometry" not in o.name.lower()]
    if cands:
        cands.sort(key=lambda o: (-lod_level(o.name), -len(o.data.vertices)))
        chosen = cands[0]
    else:
        chosen = max(meshes, key=lambda o: len(o.data.vertices))
    print("[phexport] rock base %s tris=%d" % (chosen.name, tri_count(chosen)))
    result = bake_object(chosen)
    t = decimate(result, 12000)
    print("[phexport] rock final %d tris" % t)
elif mode == "cluster":
    print("[phexport] cluster of %d meshes" % len(meshes))
    parts = [bake_object(o) for o in meshes]
    result = join_objects(parts)
    if tri_count(result) > 30000:
        decimate(result, 30000)
elif mode == "single":
    chosen = max(meshes, key=lambda o: len(o.data.vertices))
    print("[phexport] single %s tris=%d" % (chosen.name, tri_count(chosen)))
    result = bpy.data.objects.new(chosen.name + "_copy", chosen.data.copy())
    scene.collection.objects.link(result)
    result.matrix_world = chosen.matrix_world.copy()
elif mode in ("grass_patch", "grass_clump", "plant_patch"):
    variants = [o for o in meshes
                if "geometry_nodes" not in o.name.lower()
                and "geometry_" not in o.name.lower()
                and "geonodes" not in o.name.lower()]
    if mode == "grass_clump":
        lod1 = [o for o in variants if o.name.endswith("_LOD1")]
        big = [o for o in lod1 if "large" in o.name.lower()] or \
              [o for o in variants if "large" in o.name.lower()]
        if big:
            variants = big
        elif lod1:
            variants = lod1
    elif mode == "plant_patch":
        lod1 = [o for o in variants if o.name.endswith("_LOD1")]
        if lod1:
            variants = lod1
    elif mode == "grass_patch":
        variants = [o for o in variants if "_LOD" not in o.name or o.name.endswith("_LOD0")]
    if not variants:
        variants = meshes[:1]
    print("[phexport] %s variants=%d: %s" % (mode, len(variants),
          ", ".join(v.name for v in variants[:8])))
    if mode == "grass_patch":
        count, radius = 110, 0.42
    elif mode == "grass_clump":
        count, radius = 7, 0.42
    else:
        count, radius = 5, 0.30
    parts = []
    for i in range(count):
        src = rng.choice(variants)
        ang = rng.random() * math.tau
        rad = radius * math.sqrt(rng.random())
        loc = Vector((math.cos(ang) * rad, math.sin(ang) * rad, 0.0))
        yaw = rng.random() * math.tau
        sc = 0.78 + rng.random() * 0.50
        if mode == "grass_clump":
            sc = 0.95 + rng.random() * 0.45
        elif mode == "grass_patch":
            sc = 0.90 + rng.random() * 0.55
        parts.append(place_instance(src, loc, yaw, sc))
    result = join_objects(parts)
else:
    raise SystemExit("unknown mode " + mode)

if result is None:
    raise SystemExit("no mesh selected for " + mode)

# Drop any material slots that have no faces (keeps GLB materials tidy).
apply_and_center(result)

# Apply remaining object transforms and export.
bpy.ops.object.select_all(action="DESELECT")
result.select_set(True)
bpy.context.view_layer.objects.active = result
os.makedirs(os.path.dirname(out_glb), exist_ok=True)
bpy.ops.export_scene.gltf(
    filepath=out_glb,
    export_format="GLB",
    use_selection=True,
    export_apply=True,
    export_materials="EXPORT",
    export_image_format="AUTO",
    export_yup=True,
)
used_alpha = []
for slot in result.material_slots:
    if slot.material is not None and slot.material.name in alpha_mats:
        used_alpha.append(slot.material.name)
with open(out_glb + ".mats.json", "w", encoding="utf-8") as f:
    json.dump({"alphaMaterials": used_alpha}, f)
print("[phexport] wrote %s tris=%d alpha=%s" % (out_glb, tri_count(result),
                                                ",".join(used_alpha)))
