#!/usr/bin/env python3
"""Headless Blender 5.3 pre-fracture tool for hero props.

Usage:
  blender --background --python tools/fracture_prop.py -- \
      --src assets_src/models/wine_barrel_01/wine_barrel_01_4k.gltf \
      --id wine_barrel_01 --out-dir assets_src/imported_scans \
      --pieces 8 --inner-textures assets_src/textures/aged_oak --texcap 1024 \
      --max-shard-tris 12000

Slices the prop into a 2x(N/4)x2 grid of chunky manifold shards using boolean
box intersects, solidifies + caps every shard, assigns the engine PBR interior
material (4K source maps, resized to --texcap for embedded shard textures) to
the new cut/rim faces, decimates to --max-shard-tris and exports one GLB per
shard into <out-dir>/fractured_<id>/ as fractured_<id>_shard_00.glb ...
A summary JSON is written to <out-dir>/fractured_<id>/fracture_summary.json.
"""
import json
import os
import sys

import bpy  # pyright: ignore[reportMissingImports]
from mathutils import Vector  # pyright: ignore[reportMissingImports]

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))


def parse_args():
    argv = sys.argv
    if '--' in argv:
        argv = argv[argv.index('--') + 1:]
    class A:
        src = ''
        id = 'prop'
        out_dir = 'assets_src/imported_scans'
        pieces = 8
        inner_textures = 'assets_src/textures/aged_oak'
        texcap = 1024
        max_shard_tris = 12000
        thickness = 0.0
    a = A()
    i = 0
    while i < len(argv):
        k = argv[i]
        if k == '--src': a.src = argv[i + 1]; i += 2
        elif k == '--id': a.id = argv[i + 1]; i += 2
        elif k == '--out-dir': a.out_dir = argv[i + 1]; i += 2
        elif k == '--pieces': a.pieces = int(argv[i + 1]); i += 2
        elif k == '--inner-textures': a.inner_textures = argv[i + 1]; i += 2
        elif k == '--texcap': a.texcap = int(argv[i + 1]); i += 2
        elif k == '--max-shard-tris': a.max_shard_tris = int(argv[i + 1]); i += 2
        elif k == '--thickness': a.thickness = float(argv[i + 1]); i += 2
        else: i += 1
    return a


def prep_tex(path, cap, tmpdir):
    """Return a (possibly resized) texture path <= cap px longest edge.
    Uses Blender's native image scaling (no PIL inside Blender's Python)."""
    if not os.path.exists(path):
        return None
    try:
        img = bpy.data.images.load(os.path.abspath(path), check_existing=False)
        w, h = img.size
        if max(w, h) <= cap:
            bpy.data.images.remove(img)
            return os.path.abspath(path)
        scale = float(cap) / float(max(w, h))
        nw, nh = max(1, int(w * scale)), max(1, int(h * scale))
        img.scale(nw, nh)
        os.makedirs(tmpdir, exist_ok=True)
        out = os.path.join(tmpdir, os.path.splitext(os.path.basename(path))[0] + '_cap%d.jpg' % cap)
        img.filepath_raw = os.path.abspath(out)
        img.file_format = 'JPEG'
        img.save()
        bpy.data.images.remove(img)
        return os.path.abspath(out)
    except Exception as e:
        print('[fracture_prop] prep_tex failed', path, e)
        return os.path.abspath(path)


def make_inner_material(tex_dir, cap, tmpdir):
    mat = bpy.data.materials.new('fracture_inner_pbr')
    mat.use_nodes = True
    nt = mat.node_tree
    nt.nodes.clear()
    out = nt.nodes.new('ShaderNodeOutputMaterial')
    bsdf = nt.nodes.new('ShaderNodeBsdfPrincipled')
    nt.links.new(bsdf.outputs['BSDF'], out.inputs['Surface'])
    bsdf.inputs['Roughness'].default_value = 0.85
    albedo = prep_tex(os.path.join(tex_dir, 'albedo.jpg'), cap, tmpdir) or prep_tex(os.path.join(tex_dir, 'albedo.png'), cap, tmpdir)
    normal = prep_tex(os.path.join(tex_dir, 'normal.jpg'), cap, tmpdir) or prep_tex(os.path.join(tex_dir, 'normal.png'), cap, tmpdir)
    if albedo:
        t = nt.nodes.new('ShaderNodeTexImage')
        t.image = bpy.data.images.load(albedo, check_existing=True)
        nt.links.new(t.outputs['Color'], bsdf.inputs['Base Color'])
    elif albedo is None and 'albedo' in (os.listdir(tex_dir) if os.path.isdir(tex_dir) else []):
        pass
    if normal:
        n = nt.nodes.new('ShaderNodeTexImage')
        n.image = bpy.data.images.load(normal, check_existing=True)
        n.image.colorspace_settings.name = 'Non-Color'
        nm = nt.nodes.new('ShaderNodeNormalMap')
        nt.links.new(n.outputs['Color'], nm.inputs['Color'])
        nt.links.new(nm.outputs['Normal'], bsdf.inputs['Normal'])
    rough = prep_tex(os.path.join(tex_dir, 'roughness.jpg'), cap, tmpdir) or prep_tex(os.path.join(tex_dir, 'roughness.png'), cap, tmpdir)
    if rough:
        r = nt.nodes.new('ShaderNodeTexImage')
        r.image = bpy.data.images.load(rough, check_existing=True)
        r.image.colorspace_settings.name = 'Non-Color'
        nt.links.new(r.outputs['Color'], bsdf.inputs['Roughness'])
    return mat


def resize_loaded_images(cap):
    """Downscale every image already loaded from the source prop to cap px."""
    for img in list(bpy.data.images):
        try:
            w, h = img.size
            if w == 0 or h == 0 or max(w, h) <= cap:
                continue
            src = bpy.path.abspath(img.filepath)
            if not src or not os.path.exists(src):
                continue
            out = os.path.splitext(src)[0] + '_cap%d.jpg' % cap
            scale = float(cap) / float(max(w, h))
            nw, nh = max(1, int(w * scale)), max(1, int(h * scale))
            img.scale(nw, nh)
            img.filepath_raw = out
            img.file_format = 'JPEG'
            img.save()
            img.filepath = out
            img.reload()
        except Exception as e:
            print('[fracture_prop] image cap skipped:', img.name, e)


def main():
    args = parse_args()
    bpy.ops.wm.read_factory_settings(use_empty=True)
    ext = os.path.splitext(args.src)[1].lower()
    if ext == '.glb':
        bpy.ops.import_scene.gltf(filepath=os.path.abspath(args.src))
    else:
        bpy.ops.import_scene.gltf(filepath=os.path.abspath(args.src))
    meshes = [o for o in bpy.context.scene.objects if o.type == 'MESH']
    if not meshes:
        print('[fracture_prop] no meshes in', args.src)
        sys.exit(2)
    bpy.ops.object.select_all(action='DESELECT')
    for o in meshes:
        o.select_set(True)
    bpy.context.view_layer.objects.active = meshes[0]
    bpy.ops.object.transform_apply(location=False, rotation=True, scale=True)
    if len(meshes) > 1:
        bpy.ops.object.join()
    obj = bpy.context.view_layer.objects.active
    resize_loaded_images(args.texcap)

    # Bounds in world space
    bb = [obj.matrix_world @ Vector(c) for c in obj.bound_box]
    mn = Vector((min(p.x for p in bb), min(p.y for p in bb), min(p.z for p in bb)))
    mx = Vector((max(p.x for p in bb), max(p.y for p in bb), max(p.z for p in bb)))
    size = mx - mn
    print('[fracture_prop] bounds', tuple(round(v, 3) for v in mn), tuple(round(v, 3) for v in mx))

    pieces = max(4, min(12, args.pieces))
    nx = 2
    nz = 2
    ny = max(1, pieces // (nx * nz))  # 8 -> 2, 4 -> 1, 12 -> 3
    if pieces == 6:
        nx, ny, nz = 2, 3, 1
    if pieces == 5:
        nx, ny, nz = 2, 1, 2

    out_root = os.path.join(args.out_dir, 'fractured_' + args.id)
    os.makedirs(out_root, exist_ok=True)
    tmp_tex = os.path.join(out_root, '_tex_tmp')
    inner_mat = make_inner_material(args.inner_textures, args.texcap, tmp_tex)
    thickness = args.thickness if args.thickness > 0 else max(0.02, 0.035 * max(size.x, size.z))
    summary = {'id': args.id, 'src': args.src, 'grid': [nx, ny, nz], 'thickness': thickness,
               'shards': []}
    shard_index = 0
    for ix in range(nx):
        for iy in range(ny):
            for iz in range(nz):
                cmin = Vector((mn.x + size.x * ix / nx, mn.y + size.y * iy / ny, mn.z + size.z * iz / nz))
                cmax = Vector((mn.x + size.x * (ix + 1) / nx, mn.y + size.y * (iy + 1) / ny, mn.z + size.z * (iz + 1) / nz))
                center = (cmin + cmax) * 0.5
                half = (cmax - cmin) * 0.5
                # Duplicate joined prop and intersect with a padded cell cube
                dup = obj.copy()
                dup.data = obj.data.copy()
                bpy.context.collection.objects.link(dup)
                bpy.ops.object.select_all(action='DESELECT')
                dup.select_set(True)
                bpy.context.view_layer.objects.active = dup
                bpy.ops.mesh.primitive_cube_add(size=1.0, location=center)
                cutter = bpy.context.view_layer.objects.active
                cutter.name = 'cell_cutter'
                cutter.scale = (half.x * 1.04 * 2.0, half.y * 1.04 * 2.0, half.z * 1.04 * 2.0)
                bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
                bpy.context.view_layer.objects.active = dup
                bool_mod = dup.modifiers.new('cell', 'BOOLEAN')
                bool_mod.operation = 'INTERSECT'
                try:
                    bool_mod.solver = 'EXACT'
                except Exception:
                    pass
                bool_mod.object = cutter
                try:
                    bpy.ops.object.modifier_apply(modifier=bool_mod.name)
                except Exception as e:
                    print('[fracture_prop] boolean failed on shard', shard_index, e)
                    bpy.data.objects.remove(cutter, do_unlink=True)
                    bpy.data.objects.remove(dup, do_unlink=True)
                    continue
                bpy.data.objects.remove(cutter, do_unlink=True)
                if len(dup.data.polygons) == 0:
                    bpy.data.objects.remove(dup, do_unlink=True)
                    continue
                # Solidify (thickness, rim) with inner material on new faces
                if inner_mat.name not in [m.name for m in dup.data.materials if m]:
                    dup.data.materials.append(inner_mat)
                inner_slot = [m.name if m else '' for m in dup.data.materials].index(inner_mat.name)
                sol = dup.modifiers.new('solidify', 'SOLIDIFY')
                sol.thickness = thickness
                sol.offset = -1.0
                sol.use_rim = True
                sol.use_rim_only = False
                sol.material_offset = max(0, inner_slot)
                sol.material_offset_rim = max(0, inner_slot)
                bpy.context.view_layer.objects.active = dup
                try:
                    bpy.ops.object.modifier_apply(modifier=sol.name)
                except Exception as e:
                    print('[fracture_prop] solidify failed', shard_index, e)
                # Decimate if too heavy
                tris = len(dup.data.polygons)
                if tris > args.max_shard_tris:
                    dec = dup.modifiers.new('dec', 'DECIMATE')
                    dec.ratio = max(0.05, float(args.max_shard_tris) / float(tris))
                    bpy.ops.object.modifier_apply(modifier=dec.name)
                # Recenter shard geometry to its own bounds center (collider friendly)
                bb2 = [dup.matrix_world @ Vector(c) for c in dup.bound_box]
                mn2 = Vector((min(p.x for p in bb2), min(p.y for p in bb2), min(p.z for p in bb2)))
                mx2 = Vector((max(p.x for p in bb2), max(p.y for p in bb2), max(p.z for p in bb2)))
                c2 = (mn2 + mx2) * 0.5
                dup.location -= c2
                bpy.ops.object.transform_apply(location=True, rotation=False, scale=False)
                # remove orphaned materials not used by faces to keep GLB small
                shard_name = 'fractured_%s_shard_%02d' % (args.id, shard_index)
                out_glb = os.path.join(out_root, shard_name + '.glb')
                bpy.ops.object.select_all(action='DESELECT')
                dup.select_set(True)
                bpy.context.view_layer.objects.active = dup
                bpy.ops.export_scene.gltf(
                    filepath=os.path.abspath(out_glb),
                    export_format='GLB',
                    use_selection=True,
                    export_apply=True,
                    export_yup=True,
                    export_materials='EXPORT',
                    export_image_format='AUTO',
                    export_jpeg_quality=90,
                    export_texcoords=True,
                    export_normals=True,
                    export_tangents=False,
                )
                tris_out = len(dup.data.polygons)
                size2 = mx2 - mn2
                summary['shards'].append({
                    'index': shard_index,
                    'file': shard_name + '.glb',
                    'tris': tris_out,
                    'boundsSize': [round(size2.x, 3), round(size2.y, 3), round(size2.z, 3)],
                    'offsetInParent': [round(c2.x, 3), round(c2.y, 3), round(c2.z, 3)],
                })
                print('[fracture_prop] shard', shard_name, 'tris', tris_out, 'size', tuple(round(v, 2) for v in size2))
                bpy.data.objects.remove(dup, do_unlink=True)
                shard_index += 1
    summary['shardCount'] = len(summary['shards'])
    with open(os.path.join(out_root, 'fracture_summary.json'), 'w', encoding='utf-8') as f:
        json.dump(summary, f, indent=2)
    bpy.data.objects.remove(obj, do_unlink=True)
    print('[fracture_prop] DONE', args.id, 'shards', summary['shardCount'])


if __name__ == '__main__':
    main()
