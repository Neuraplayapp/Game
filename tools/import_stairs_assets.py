#!/usr/bin/env python3
"""Import the downloaded staircase sources into engine pack GLBs.

Sources (moved from Downloads to D:/Assets/stairs):
  - Stone_Stair_Case.obj + Stone_staircase_Textures4k/*.png  -> stairs_stone
  - ClassicStair_extract/ClassicStair/obj/objStair.obj + textures/*.jpg -> stairs_classic

Run inside Blender 5.3 headless:
  blender --background --python tools/import_stairs_assets.py -- --kind stone \
      --out assets_src/packs/zzzzzz_stairs_stone/stairs_stone.glb --texcap 1024
  blender --background --python tools/import_stairs_assets.py -- --kind classic \
      --out assets_src/packs/zzzzzz_stairs_classic/stairs_classic.glb --texcap 1024

The mesh is grounded (min Z = 0 in Blender, which becomes min Y = 0 in the exported
Y-up GLB) and centred on its footprint so the engine pivot sits at the floor contact
point and the placement base can be snapped to terrain.
"""
import argparse
import os
import sys


def parse_args(argv):
    if '--' in argv:
        argv = argv[argv.index('--') + 1:]
    ap = argparse.ArgumentParser()
    ap.add_argument('--kind', required=True, choices=['stone', 'classic'])
    ap.add_argument('--out', required=True)
    ap.add_argument('--texcap', type=int, default=1024)
    ap.add_argument('--stone-src', default=r'D:/Assets/stairs/Stone_Stair_Case.obj')
    ap.add_argument('--stone-tex', default=r'D:/Assets/stairs/Stone_staircase_Textures4k')
    ap.add_argument('--classic-obj',
                    default=r'D:/Assets/stairs/ClassicStair_extract/ClassicStair/obj/objStair.obj')
    ap.add_argument('--classic-tex',
                    default=r'D:/Assets/stairs/ClassicStair_extract/ClassicStair/textures')
    return ap.parse_args(argv)


def load_image(path, non_color, texcap):
    import bpy  # pyright: ignore[reportMissingImports]

    if not os.path.exists(path):
        print('[stairs] missing image', path)
        return None
    img = bpy.data.images.load(path, check_existing=True)
    img.colorspace_settings.name = 'Non-Color' if non_color else 'sRGB'
    try:
        w, h = img.size
    except Exception:
        w, h = 0, 0
    if texcap > 0 and w > 0 and h > 0 and max(w, h) > texcap:
        scale = float(texcap) / float(max(w, h))
        img.scale(max(1, int(round(w * scale))), max(1, int(round(h * scale))))
    return img


def make_pbr_material(name, base_path, rough_path, metal_path, normal_path, texcap):
    import bpy  # pyright: ignore[reportMissingImports]

    mat = bpy.data.materials.new(name)
    mat.use_nodes = True
    nt = mat.node_tree
    bsdf = nt.nodes.get('Principled BSDF')
    if bsdf is None:
        bsdf = nt.nodes.new('ShaderNodeBsdfPrincipled')
        out = nt.nodes.get('Material Output') or nt.nodes.new('ShaderNodeOutputMaterial')
        nt.links.new(bsdf.outputs['BSDF'], out.inputs['Surface'])
    base = load_image(base_path, False, texcap)
    if base is not None:
        tex = nt.nodes.new('ShaderNodeTexImage')
        tex.image = base
        nt.links.new(tex.outputs['Color'], bsdf.inputs['Base Color'])
    rough = load_image(rough_path, True, texcap) if rough_path else None
    if rough is not None:
        tex = nt.nodes.new('ShaderNodeTexImage')
        tex.image = rough
        nt.links.new(tex.outputs['Color'], bsdf.inputs['Roughness'])
    else:
        bsdf.inputs['Roughness'].default_value = 0.85
    metal = load_image(metal_path, True, texcap) if metal_path else None
    if metal is not None:
        tex = nt.nodes.new('ShaderNodeTexImage')
        tex.image = metal
        nt.links.new(tex.outputs['Color'], bsdf.inputs['Metallic'])
    else:
        bsdf.inputs['Metallic'].default_value = 0.0
    normal = load_image(normal_path, True, texcap) if normal_path else None
    if normal is not None:
        tex = nt.nodes.new('ShaderNodeTexImage')
        tex.image = normal
        nmap = nt.nodes.new('ShaderNodeNormalMap')
        nmap.inputs['Strength'].default_value = 1.0
        nt.links.new(tex.outputs['Color'], nmap.inputs['Color'])
        nt.links.new(nmap.outputs['Normal'], bsdf.inputs['Normal'])
    return mat


def ground_and_centre(obj):
    import bpy  # pyright: ignore[reportMissingImports]
    from mathutils import Vector  # pyright: ignore[reportMissingImports]

    bpy.context.view_layer.objects.active = obj
    bpy.ops.object.select_all(action='DESELECT')
    obj.select_set(True)
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
    bbox = [obj.matrix_world @ Vector(c) for c in obj.bound_box]
    mn = Vector((min(v.x for v in bbox), min(v.y for v in bbox), min(v.z for v in bbox)))
    mx = Vector((max(v.x for v in bbox), max(v.y for v in bbox), max(v.z for v in bbox)))
    cx = 0.5 * (mn.x + mx.x)
    cy = 0.5 * (mn.y + mx.y)
    for v in obj.data.vertices:
        v.co.x -= cx
        v.co.y -= cy
        v.co.z -= mn.z
    obj.data.update()
    size = (mx.x - mn.x, mx.y - mn.y, mx.z - mn.z)
    return size


def main():
    args = parse_args(sys.argv)
    import bpy  # pyright: ignore[reportMissingImports]

    bpy.ops.wm.read_factory_settings(use_empty=True)
    if args.kind == 'stone':
        bpy.ops.wm.obj_import(filepath=args.stone_src)
        meshes = [o for o in bpy.context.scene.objects if o.type == 'MESH']
        if not meshes:
            raise RuntimeError('no mesh imported from ' + args.stone_src)
        obj = meshes[0]
        mat = make_pbr_material(
            'stairs_stone',
            os.path.join(args.stone_tex, 'Stone_Stair_Case_BaseColor.png'),
            os.path.join(args.stone_tex, 'Stone_Stair_Case_Roughness.png'),
            os.path.join(args.stone_tex, 'Stone_Stair_Case_Metallic.png'),
            os.path.join(args.stone_tex, 'Stone_Stair_Case_Normal.png'),
            args.texcap)
        obj.data.materials.clear()
        obj.data.materials.append(mat)
    else:
        bpy.ops.wm.obj_import(filepath=args.classic_obj)
        meshes = [o for o in bpy.context.scene.objects if o.type == 'MESH']
        if not meshes:
            raise RuntimeError('no mesh imported from ' + args.classic_obj)
        # Join any split imported objects into one.
        bpy.ops.object.select_all(action='DESELECT')
        for m in meshes:
            m.select_set(True)
        bpy.context.view_layer.objects.active = meshes[0]
        if len(meshes) > 1:
            bpy.ops.object.join()
        obj = bpy.context.view_layer.objects.active
        remap = {
            'lambert2SG': ('germany010.jpg', 'germany010b.jpg'),
            'lambert3SG': ('england020.jpg', 'england020b.jpg'),
        }
        original = [m.name if m else '' for m in obj.data.materials]
        new_mats = []
        for name in original:
            base_file, _bump = remap.get(name, ('germany010.jpg', 'germany010b.jpg'))
            new_mats.append(make_pbr_material(
                'stairs_classic_' + name.lower(),
                os.path.join(args.classic_tex, base_file),
                None, None, None, args.texcap))
        # Replace material slots in place so each polygon keeps its original index.
        for i, new_mat in enumerate(new_mats):
            obj.data.materials[i] = new_mat

    size = ground_and_centre(obj)
    tris = sum(len(p.vertices) - 2 for p in obj.data.polygons)
    mats = [m.name if m else '?' for m in obj.data.materials]
    print('[stairs] kind=%s obj=%s tris=%d verts=%d size=(%.2f %.2f %.2f) mats=%s' % (
        args.kind, obj.name, tris, len(obj.data.vertices), size[0], size[1], size[2], mats))

    out = os.path.abspath(args.out)
    os.makedirs(os.path.dirname(out), exist_ok=True)
    bpy.ops.object.select_all(action='DESELECT')
    obj.select_set(True)
    bpy.context.view_layer.objects.active = obj
    bpy.ops.export_scene.gltf(
        filepath=out,
        export_format='GLB',
        use_selection=True,
        export_apply=True,
        export_yup=True,
        export_materials='EXPORT',
        export_image_format='AUTO',
        export_jpeg_quality=88,
        export_texcoords=True,
        export_normals=True,
        export_tangents=False,
    )
    print('[stairs] wrote', out, os.path.getsize(out), 'bytes')


if __name__ == '__main__':
    main()
