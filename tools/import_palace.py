#!/usr/bin/env python3
"""Convert Palace+Inside+.blend into a self-contained palace GLB.

The source blend references PBR textures on the original author's F: drive, so every
material is rebuilt against our local CC0 texture sets (assets_src/textures) by
material name, keeping UVs and geometry intact.

Usage:
  blender --background "D:/ASSETS/Palace+Inside+.blend" \
      --python tools/import_palace.py -- \
      --out assets_src/packs/zzzz_palace/palace.glb --texcap 1024
"""
import argparse
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
TEXROOT = os.path.join(ROOT, 'assets_src', 'textures')


def parse_args(argv):
    if '--' in argv:
        argv = argv[argv.index('--') + 1:]
    ap = argparse.ArgumentParser()
    ap.add_argument('--out', required=True)
    ap.add_argument('--texcap', type=int, default=1024)
    return ap.parse_args(argv)


# material name -> (texture set, tint RGB, metallic, roughness scale)
TEXTURE_MAP = {
    'Dark wood': ('aged_oak', (0.45, 0.32, 0.24), 0.0, 1.0),
    'Light wood': ('aged_oak', (0.78, 0.66, 0.52), 0.0, 1.0),
    'Door': ('aged_oak', (0.50, 0.36, 0.26), 0.0, 1.0),
    'Window': ('aged_oak', (0.62, 0.50, 0.40), 0.0, 1.0),
    'Roof': ('clay_roof_tiles_02', (0.62, 0.45, 0.38), 0.0, 1.0),
    'Wall': ('ashlar_stone', (0.85, 0.82, 0.76), 0.0, 1.0),
    'Material.002': ('aged_oak', (0.60, 0.46, 0.34), 0.0, 1.0),
}

FLAT_MAP = {
    'Metal': ((0.26, 0.26, 0.28), 0.9, 0.45),
    'Light': ((1.0, 0.82, 0.48), 0.0, 0.3),
    'Material.001': ((0.35, 0.33, 0.30), 0.0, 0.85),
    'Material.003': ((0.42, 0.40, 0.38), 0.0, 0.8),
    'Dots Stroke': ((0.5, 0.5, 0.5), 0.0, 0.7),
}


def load_image(path, colorspace):
    if not os.path.exists(path):
        return None
    img = bpy.data.images.load(path, check_existing=True)
    img.colorspace_settings.name = colorspace
    return img


def rebuild_material(mat, texcap):
    mat.use_nodes = True
    nt = mat.node_tree
    nt.nodes.clear()
    out = nt.nodes.new('ShaderNodeOutputMaterial')
    bsdf = nt.nodes.new('ShaderNodeBsdfPrincipled')
    nt.links.new(bsdf.outputs['BSDF'], out.inputs['Surface'])
    name = mat.name
    if name in TEXTURE_MAP:
        setname, tint, metallic, _ = TEXTURE_MAP[name]
        base = os.path.join(TEXROOT, setname)
        bsdf.inputs['Base Color'].default_value = (tint[0], tint[1], tint[2], 1.0)
        bsdf.inputs['Metallic'].default_value = metallic
        uv = nt.nodes.new('ShaderNodeTexCoord')
        albedo = load_image(os.path.join(base, 'albedo.jpg'), 'sRGB')
        if albedo is not None:
            node = nt.nodes.new('ShaderNodeTexImage')
            node.image = albedo
            nt.links.new(uv.outputs['UV'], node.inputs['Vector'])
            mix = nt.nodes.new('ShaderNodeMix')
            mix.data_type = 'RGBA'
            mix.blend_type = 'MULTIPLY'
            mix.inputs[0].default_value = 1.0
            nt.links.new(node.outputs['Color'], mix.inputs[6])
            mix.inputs[7].default_value = (tint[0], tint[1], tint[2], 1.0)
            nt.links.new(mix.outputs[2], bsdf.inputs['Base Color'])
            bsdf.inputs['Base Color'].default_value = (1.0, 1.0, 1.0, 1.0)
        normal = load_image(os.path.join(base, 'normal.jpg'), 'Non-Color')
        if normal is not None:
            ntex = nt.nodes.new('ShaderNodeTexImage')
            ntex.image = normal
            nt.links.new(uv.outputs['UV'], ntex.inputs['Vector'])
            nmap = nt.nodes.new('ShaderNodeNormalMap')
            nt.links.new(ntex.outputs['Color'], nmap.inputs['Color'])
            nt.links.new(nmap.outputs['Normal'], bsdf.inputs['Normal'])
        rough = load_image(os.path.join(base, 'roughness.jpg'), 'Non-Color')
        if rough is not None:
            rtex = nt.nodes.new('ShaderNodeTexImage')
            rtex.image = rough
            nt.links.new(uv.outputs['UV'], rtex.inputs['Vector'])
            nt.links.new(rtex.outputs['Color'], bsdf.inputs['Roughness'])
        return setname
    col, metallic, rough = FLAT_MAP.get(name, ((0.55, 0.55, 0.55), 0.0, 0.75))
    bsdf.inputs['Base Color'].default_value = (col[0], col[1], col[2], 1.0)
    bsdf.inputs['Metallic'].default_value = metallic
    bsdf.inputs['Roughness'].default_value = rough
    if name == 'Light':
        bsdf.inputs['Emission Color'].default_value = (col[0], col[1], col[2], 1.0)
        bsdf.inputs['Emission Strength'].default_value = 6.0
    return 'flat'


def main():
    global bpy
    args = parse_args(sys.argv)
    import bpy  # pyright: ignore[reportMissingImports]
    from mathutils import Vector  # pyright: ignore[reportMissingImports]

    meshes = [o for o in bpy.context.scene.objects if o.type == 'MESH']
    # Cube.015 is a plain outer box (material Material.001) that hides the real walls, roof
    # and window/door openings from outside; drop it so the palace keeps its exterior.
    shell = [o for o in meshes
             if any(m is not None and m.name == 'Material.001' for m in o.data.materials)]
    for o in shell:
        print('[palace] dropping outer shell', o.name)
        meshes.remove(o)
        bpy.data.objects.remove(o, do_unlink=True)
    print('[palace] source meshes', len(meshes))
    uv_layers = sum(1 for o in meshes if o.data.uv_layers)
    print('[palace] meshes with UVs', uv_layers)
    mats = sorted({m.name for o in meshes for m in o.data.materials if m is not None})
    print('[palace] materials', mats)
    tris = sum(sum(len(p.vertices) - 2 for p in o.data.polygons) for o in meshes)
    print('[palace] source tris', tris)

    for mat in bpy.data.materials:
        if mat.name in mats:
            kind = rebuild_material(mat, args.texcap)
            print('[palace] material', mat.name, '->', kind)

    bpy.ops.object.select_all(action='DESELECT')
    for o in meshes:
        o.select_set(True)
    bpy.context.view_layer.objects.active = meshes[0]
    bpy.ops.object.join()
    palace = bpy.context.view_layer.objects.active
    palace.name = 'palace'
    # Drop non-mesh leftovers from the scene.
    for o in [o for o in bpy.context.scene.objects if o != palace]:
        bpy.data.objects.remove(o, do_unlink=True)
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)

    # Source UVs stretch one texture tile across whole walls; project at 2 m world scale.
    bpy.ops.object.mode_set(mode='EDIT')
    bpy.ops.mesh.select_all(action='SELECT')
    bpy.ops.uv.cube_project(cube_size=2.0, correct_aspect=True, clip_to_bounds=False,
                            scale_to_bounds=False)
    bpy.ops.object.mode_set(mode='OBJECT')
    print('[palace] cube-projected UVs at 2 m')

    if args.texcap > 0:
        scaled = 0
        for img in bpy.data.images:
            if img.type != 'IMAGE' or img.size[0] <= 0:
                continue
            w, h = img.size
            longest = max(w, h)
            if longest > args.texcap:
                s = float(args.texcap) / float(longest)
                img.scale(max(1, int(round(w * s))), max(1, int(round(h * s))))
                img.pack()
                scaled += 1
        print('[palace] scaled images', scaled)

    bbox = [palace.matrix_world @ Vector(c) for c in palace.bound_box]
    min_x = min(v.x for v in bbox)
    max_x = max(v.x for v in bbox)
    min_y = min(v.y for v in bbox)
    max_y = max(v.y for v in bbox)
    min_z = min(v.z for v in bbox)
    max_z = max(v.z for v in bbox)
    palace.location.x -= 0.5 * (min_x + max_x)
    palace.location.y -= 0.5 * (min_y + max_y)
    palace.location.z -= min_z
    bpy.ops.object.transform_apply(location=True, rotation=False, scale=False)
    print('[palace] size x=%.2f y=%.2f z=%.2f' % (
        max_x - min_x, max_y - min_y, max_z - min_z))

    out = os.path.abspath(args.out)
    os.makedirs(os.path.dirname(out), exist_ok=True)
    bpy.ops.object.select_all(action='DESELECT')
    palace.select_set(True)
    bpy.context.view_layer.objects.active = palace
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
    print('[palace] wrote', out, os.path.getsize(out), 'bytes')


if __name__ == '__main__':
    main()
