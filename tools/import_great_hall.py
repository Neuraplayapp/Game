#!/usr/bin/env python3
"""Blender 5.3 headless converter for the Classic+Great+Hall pack GLB.

Usage:
  blender --background --python tools/import_great_hall.py -- \
      --zip D:/ASSETS/Classic+Great+Hall+Exported+formats.zip \
      --entry "Classic great hall with tower export.glb" \
      --out assets_src/packs/zzzz_classic_great_hall/classic_great_hall.glb \
      [--max-tris 500000] [--texcap 1024]

Imports the GLB, joins every mesh into one building object, applies transforms,
decimates to --max-tris, caps embedded textures at --texcap, grounds and centres
the building at the origin, and exports a single runtime GLB.
"""
import argparse
import os
import sys
import tempfile
import zipfile


def parse_args(argv):
    if '--' in argv:
        argv = argv[argv.index('--') + 1:]
    ap = argparse.ArgumentParser()
    ap.add_argument('--zip', required=True)
    ap.add_argument('--entry', required=True)
    ap.add_argument('--out', required=True)
    ap.add_argument('--max-tris', type=int, default=500000)
    ap.add_argument('--texcap', type=int, default=1024)
    ap.add_argument('--exclude', default='', help='extra comma-separated material names to drop')
    return ap.parse_args(argv)


def main():
    args = parse_args(sys.argv)
    import bpy  # pyright: ignore[reportMissingImports]
    from mathutils import Vector  # pyright: ignore[reportMissingImports]

    tmp = tempfile.mkdtemp(prefix='vk_great_hall_')
    src = os.path.join(tmp, os.path.basename(args.entry))
    print('[great_hall] extracting', args.entry)
    with zipfile.ZipFile(args.zip) as zf, zf.open(args.entry) as srcf, open(src, 'wb') as dst:
        while True:
            chunk = srcf.read(4 * 1024 * 1024)
            if not chunk:
                break
            dst.write(chunk)
    print('[great_hall] extracted', os.path.getsize(src), 'bytes')

    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=src)
    meshes = [o for o in bpy.context.scene.objects if o.type == 'MESH']
    print('[great_hall] imported meshes', len(meshes))
    if not meshes:
        print('[great_hall] FAIL no mesh objects')
        sys.exit(2)

    bpy.context.view_layer.update()
    bpy.ops.object.select_all(action='DESELECT')
    for o in meshes:
        o.select_set(True)
    bpy.context.view_layer.objects.active = meshes[0]
    bpy.ops.object.join()
    obj = bpy.context.view_layer.objects.active
    obj.name = 'classic_great_hall'
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)

    # Drop the surrounding tree/leaf/ground meshes so the decimation budget keeps
    # the building and interior detail (leaves alone were ~95% of the vertices).
    excluded = {'SHC leaves', 'Tree  Bark', 'Grass.002', 'Gravel', 'Bricks ground',
                'Transparent'}
    for extra_name in args.exclude.split(','):
        if extra_name.strip():
            excluded.add(extra_name.strip())
    slot_names = [slot.material.name if slot.material else '' for slot in obj.material_slots]
    excl_idx = {i for i, n in enumerate(slot_names) if n in excluded}
    if excl_idx:
        bpy.context.view_layer.objects.active = obj
        obj.select_set(True)
        bpy.ops.object.mode_set(mode='EDIT')
        bpy.ops.mesh.select_all(action='DESELECT')
        bpy.ops.object.mode_set(mode='OBJECT')
        for poly in obj.data.polygons:
            poly.select = poly.material_index in excl_idx
        bpy.ops.object.mode_set(mode='EDIT')
        bpy.ops.mesh.delete(type='FACE')
        bpy.ops.object.mode_set(mode='OBJECT')
        print('[great_hall] removed foliage/ground slots', sorted(excl_idx))
    tri_count = sum(len(p.vertices) - 2 for p in obj.data.polygons)
    print('[great_hall] joined faces', len(obj.data.polygons), 'tris~', tri_count)

    if args.max_tris > 0 and tri_count > args.max_tris:
        mod = obj.modifiers.new('decimate', 'DECIMATE')
        mod.ratio = max(0.001, float(args.max_tris) / float(tri_count))
        mod.use_collapse_triangulate = True
        bpy.context.view_layer.objects.active = obj
        bpy.ops.object.modifier_apply(modifier=mod.name)
        tri_count = sum(len(p.vertices) - 2 for p in obj.data.polygons)
        print('[great_hall] decimated to faces', len(obj.data.polygons), 'tris~', tri_count)

    if args.texcap > 0:
        for img in bpy.data.images:
            try:
                w, h = img.size
            except Exception:
                continue
            if w <= 0 or h <= 0:
                continue
            longest = max(w, h)
            if longest > args.texcap:
                scale = float(args.texcap) / float(longest)
                nw, nh = max(1, int(round(w * scale))), max(1, int(round(h * scale)))
                img.scale(nw, nh)
        print('[great_hall] capped textures at', args.texcap)

    bbox = [obj.matrix_world @ Vector(corner) for corner in obj.bound_box]
    min_x = min(v.x for v in bbox)
    max_x = max(v.x for v in bbox)
    min_y = min(v.y for v in bbox)
    max_y = max(v.y for v in bbox)
    min_z = min(v.z for v in bbox)
    max_z = max(v.z for v in bbox)
    obj.location.x -= 0.5 * (min_x + max_x)
    obj.location.y -= 0.5 * (min_y + max_y)
    obj.location.z -= min_z
    bpy.ops.object.transform_apply(location=True, rotation=False, scale=False)
    print('[great_hall] grounded size x=%.2f y=%.2f z=%.2f' % (
        max_x - min_x, max_y - min_y, max_z - min_z))

    os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
    bpy.ops.object.select_all(action='DESELECT')
    obj.select_set(True)
    bpy.context.view_layer.objects.active = obj
    bpy.ops.export_scene.gltf(
        filepath=os.path.abspath(args.out),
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
    print('[great_hall] wrote', os.path.abspath(args.out),
          os.path.getsize(os.path.abspath(args.out)), 'bytes')


if __name__ == '__main__':
    main()
