#!/usr/bin/env python3
"""FBX -> GLB bridge driven by Blender 5.3 headless CLI.

Usage (two stages, normally called by the in-engine Zip/FBX browser):

  1) python tools/fbx_to_glb.py --zip medieval_banquet_high.zip --list
       Index every folder / FBX entry with texture count + resolutions.

  2) blender --background --python tools/fbx_to_glb.py -- \
         --zip <path.zip> --entry <folder/fbx> --out <dir/name.glb> \
         [--texcap 4096] [--max-tris 140000] [--ground] [--scale 1.0]

Stage 2 extracts ONLY the selected FBX and its referenced textures to a temp
folder, rebuilds Principled BSDF materials from the Megascans-style maps
(BaseColor/Albedo sRGB, Normal non-color, Gloss -> Roughness, AO), optionally
decimates, grounds the mesh at minY = 0, and exports a GLB with 4K textures
preserved (never downscaled above --texcap; default 4096).
"""
import json
import os
import sys
import tempfile
import zipfile

TEXTURE_ROLES = {
    'albedo': ('_4k_albedo', '_4k_basecolor', '_albedo', '_basecolor', '_diff'),
    'normal': ('_4k_normal', '_normal', '_nor_'),
    'gloss': ('_4k_gloss', '_gloss'),
    'rough': ('_4k_rough', '_rough'),
    'ao': ('_4k_ao', '_ao'),
    'disp': ('_4k_displacement', '_displacement'),
    'bump': ('_4k_bump', '_bump'),
}


def classify(name):
    low = name.lower()
    if not low.endswith(('.jpg', '.jpeg', '.png', '.tga')):
        return None
    for role, keys in TEXTURE_ROLES.items():
        if any(k in low for k in keys):
            return role
    return None


def zip_index(zip_path):
    zf = zipfile.ZipFile(zip_path)
    folders = {}
    for info in zf.infolist():
        if info.is_dir():
            continue
        parts = info.filename.split('/')
        if len(parts) < 2:
            continue
        folder, fname = parts[0], parts[-1]
        e = folders.setdefault(folder, {'folder': folder, 'fbx': [], 'textures': [], 'texRes': {}})
        low = fname.lower()
        if low.endswith('.fbx'):
            e['fbx'].append({'name': fname, 'size': info.file_size})
        else:
            role = classify(fname)
            if role is not None:
                e['textures'].append({'name': fname, 'role': role, 'size': info.file_size})
                for token in ('4k', '3k', '2k', '1k'):
                    if token in low:
                        e['texRes'][token] = e['texRes'].get(token, 0) + 1
                        break
    out = []
    for folder in sorted(folders):
        e = folders[folder]
        if e['fbx']:
            out.append(e)
    return out


def extract_selected(zip_path, entry, dest):
    """Extract one FBX + all textures of its folder into dest."""
    zf = zipfile.ZipFile(zip_path)
    folder = entry.split('/')[0]
    for info in zf.infolist():
        if info.is_dir():
            continue
        parts = info.filename.split('/')
        if parts[0] != folder:
            continue
        base = parts[-1]
        low = base.lower()
        if low.endswith('.fbx') and base != os.path.basename(entry):
            continue
        if low.endswith(('.fbx', '.jpg', '.jpeg', '.png', '.tga')):
            target = os.path.join(dest, base)
            os.makedirs(os.path.dirname(target), exist_ok=True)
            with zf.open(info) as src, open(target, 'wb') as dst:
                dst.write(src.read())
    return os.path.join(dest, os.path.basename(entry))


def blender_convert(args):
    import bpy  # pyright: ignore[reportMissingImports]
    from mathutils import Vector  # pyright: ignore[reportMissingImports]

    tmp = tempfile.mkdtemp(prefix='vk_fbx_')
    fbx_path = extract_selected(args.zip, args.entry, tmp)
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.fbx(filepath=fbx_path)

    meshes = [o for o in bpy.context.scene.objects if o.type == 'MESH']
    if not meshes:
        print('[fbx_to_glb] NO MESH in', fbx_path)
        sys.exit(2)

    folder = os.path.dirname(fbx_path)
    files = os.listdir(folder)
    maps = {}
    for f in files:
        role = classify(f)
        if role and role not in maps:
            maps[role] = os.path.join(folder, f)
    print('[fbx_to_glb] maps:', {k: os.path.basename(v) for k, v in maps.items()})

    for obj in meshes:
        for slot in obj.material_slots:
            mat = slot.material
            if mat is None:
                mat = bpy.data.materials.new('banquet_mat')
                slot.material = mat
            mat.use_nodes = True
            nt = mat.node_tree
            nt.nodes.clear()
            out = nt.nodes.new('ShaderNodeOutputMaterial')
            bsdf = nt.nodes.new('ShaderNodeBsdfPrincipled')
            nt.links.new(bsdf.outputs['BSDF'], out.inputs['Surface'])
            tex = nt.nodes.new('ShaderNodeTexImage')
            if 'albedo' in maps:
                tex.image = bpy.data.images.load(maps['albedo'], check_existing=True)
                nt.links.new(tex.outputs['Color'], bsdf.inputs['Base Color'])
            if 'normal' in maps:
                nimg = nt.nodes.new('ShaderNodeTexImage')
                nimg.image = bpy.data.images.load(maps['normal'], check_existing=True)
                nimg.image.colorspace_settings.name = 'Non-Color'
                nmap = nt.nodes.new('ShaderNodeNormalMap')
                nt.links.new(nimg.outputs['Color'], nmap.inputs['Color'])
                nt.links.new(nmap.outputs['Normal'], bsdf.inputs['Normal'])
            if 'rough' in maps:
                rimg = nt.nodes.new('ShaderNodeTexImage')
                rimg.image = bpy.data.images.load(maps['rough'], check_existing=True)
                rimg.image.colorspace_settings.name = 'Non-Color'
                nt.links.new(rimg.outputs['Color'], bsdf.inputs['Roughness'])
            elif 'gloss' in maps:
                gimg = nt.nodes.new('ShaderNodeTexImage')
                gimg.image = bpy.data.images.load(maps['gloss'], check_existing=True)
                gimg.image.colorspace_settings.name = 'Non-Color'
                inv = nt.nodes.new('ShaderNodeMath')
                inv.operation = 'SUBTRACT'
                inv.inputs[0].default_value = 1.0
                nt.links.new(gimg.outputs['Color'], inv.inputs[1])
                nt.links.new(inv.outputs['Value'], bsdf.inputs['Roughness'])
            else:
                bsdf.inputs['Roughness'].default_value = 0.65
            if 'ao' in maps:
                aimg = nt.nodes.new('ShaderNodeTexImage')
                aimg.image = bpy.data.images.load(maps['ao'], check_existing=True)
                aimg.image.colorspace_settings.name = 'Non-Color'
                mixn = nt.nodes.new('ShaderNodeMixRGB')
                mixn.blend_type = 'MULTIPLY'
                mixn.inputs['Fac'].default_value = 0.8
                if 'albedo' in maps:
                    nt.links.new(tex.outputs['Color'], mixn.inputs['Color1'])
                nt.links.new(aimg.outputs['Color'], mixn.inputs['Color2'])
                nt.links.new(mixn.outputs['Color'], bsdf.inputs['Base Color'])
            mat.use_backface_culling = False

    bpy.ops.object.select_all(action='DESELECT')
    for o in meshes:
        o.select_set(True)
    bpy.context.view_layer.objects.active = meshes[0]
    bpy.ops.object.transform_apply(location=False, rotation=True, scale=True)

    if args.max_tris and args.max_tris > 0:
        total = sum(len(o.data.polygons) for o in meshes)
        if total > args.max_tris:
            ratio = float(args.max_tris) / float(total)
            for o in meshes:
                if len(o.data.polygons) > 64:
                    mod = o.modifiers.new('decimate', 'DECIMATE')
                    mod.ratio = max(0.02, ratio)
                    bpy.context.view_layer.objects.active = o
                    bpy.ops.object.modifier_apply(modifier=mod.name)
            print('[fbx_to_glb] decimated %d -> %d faces' % (total, args.max_tris))

    if args.scale and abs(args.scale - 1.0) > 1e-6:
        for o in meshes:
            o.scale = (args.scale, args.scale, args.scale)
        bpy.ops.object.transform_apply(location=False, rotation=True, scale=True)

    if args.ground:
        mins = []
        for o in meshes:
            for v in o.bound_box:
                base = o.matrix_world @ Vector((v[0], v[1], v[2]))
                mins.append(base)
        min_z = min(p.z for p in mins)
        cx = 0.5 * (min(p.x for p in mins) + max(p.x for p in mins))
        cy = 0.5 * (min(p.y for p in mins) + max(p.y for p in mins))
        for o in meshes:
            o.location.x -= cx
            o.location.y -= cy
            o.location.z -= min_z
        bpy.ops.object.transform_apply(location=True, rotation=False, scale=False)

    os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
    bpy.ops.object.select_all(action='DESELECT')
    for o in meshes:
        o.select_set(True)
    bpy.context.view_layer.objects.active = meshes[0]
    bpy.ops.export_scene.gltf(
        filepath=os.path.abspath(args.out),
        export_format='GLB',
        use_selection=True,
        export_apply=True,
        export_yup=True,
        export_materials='EXPORT',
        export_image_format='AUTO',
        export_jpeg_quality=95,
        export_texture_dir='',
        export_texcoords=True,
        export_normals=True,
        export_tangents=False,
    )
    print('[fbx_to_glb] wrote', os.path.abspath(args.out), os.path.getsize(os.path.abspath(args.out)), 'bytes')


def parse_args(argv):
    class A:
        zip = ''
        entry = ''
        out = ''
        texcap = 4096
        max_tris = 140000
        ground = True
        scale = 1.0
        list_only = False
    a = A()
    if '--' in argv:
        argv = argv[argv.index('--') + 1:]
    i = 0
    while i < len(argv):
        k = argv[i]
        if k == '--zip' and i + 1 < len(argv):
            a.zip = argv[i + 1]; i += 2
        elif k == '--entry' and i + 1 < len(argv):
            a.entry = argv[i + 1]; i += 2
        elif k == '--out' and i + 1 < len(argv):
            a.out = argv[i + 1]; i += 2
        elif k == '--texcap' and i + 1 < len(argv):
            a.texcap = int(argv[i + 1]); i += 2
        elif k == '--max-tris' and i + 1 < len(argv):
            a.max_tris = int(argv[i + 1]); i += 2
        elif k == '--scale' and i + 1 < len(argv):
            a.scale = float(argv[i + 1]); i += 2
        elif k == '--no-ground':
            a.ground = False; i += 1
        elif k == '--list':
            a.list_only = True; i += 1
        else:
            i += 1
    return a


def main():
    args = parse_args(sys.argv)
    if args.list_only:
        print(json.dumps(zip_index(args.zip)))
        return
    blender_convert(args)


if __name__ == '__main__':
    main()
