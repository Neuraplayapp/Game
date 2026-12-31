#!/usr/bin/env python3
"""Assemble a playable dungeon chamber from DungeonAndPropsPack.blend.

Usage:
  blender --background "D:/ASSETS/DungeonAndPropsPack.blend" \
      --python tools/import_dungeon_room.py -- \
      --out assets_src/packs/zzzz_dungeon/dungeon_room.glb --texcap 1024
"""
import argparse
import math
import os
import sys


def parse_args(argv):
    if '--' in argv:
        argv = argv[argv.index('--') + 1:]
    ap = argparse.ArgumentParser()
    ap.add_argument('--out', required=True)
    ap.add_argument('--texcap', type=int, default=1024)
    return ap.parse_args(argv)


def main():
    args = parse_args(sys.argv)
    import bpy  # pyright: ignore[reportMissingImports]
    from mathutils import Matrix, Vector  # pyright: ignore[reportMissingImports]

    sources = {o.name.strip(): o for o in bpy.context.scene.objects if o.type == 'MESH'}
    print('[dungeon] source meshes', len(sources))
    created = []

    def place(name, x, y, z, yaw_deg=0.0, scale=1.0):
        source = sources.get(name.strip())
        if source is None:
            print('[dungeon] missing piece', name)
            return None
        linear = source.matrix_world.to_3x3()
        mesh = source.data.copy()
        for v in mesh.vertices:
            v.co = linear @ v.co
        obj = bpy.data.objects.new(name.strip() + '_inst', mesh)
        bpy.context.scene.collection.objects.link(obj)
        xs = [v.co.x for v in mesh.vertices]
        ys = [v.co.y for v in mesh.vertices]
        zs = [v.co.z for v in mesh.vertices]
        local_base = Vector((0.5 * (min(xs) + max(xs)), 0.5 * (min(ys) + max(ys)), min(zs)))
        yaw = math.radians(yaw_deg)
        rot = Matrix.Rotation(yaw, 3, 'Z')
        obj.rotation_euler = (0.0, 0.0, yaw)
        obj.scale = (scale, scale, scale)
        obj.location = Vector((x, y, z)) - rot @ (local_base * scale)
        created.append(obj)
        return obj

    floor_top = 0.2
    # 12 x 12 m flagstone floor (three 4x4 tiles per axis).
    for gx in (-4.0, 0.0, 4.0):
        for gy in (-4.0, 0.0, 4.0):
            place('Floor Flagstone 4X4', gx, gy, 0.0)
    # Perimeter walls (4M north/south, 3M east/west); front doorway centre.
    for wx in (-4.0, 4.0):
        place('Wall Blocks 4M', wx, 6.0, floor_top, 0.0)
        place('Wall Blocks 4M', wx, -6.0, floor_top, 0.0)
    for wy in (-4.5, -1.5, 1.5, 4.5):
        place('Wall Blocks 3M', 6.0, wy, floor_top, 90.0)
        place('Wall Blocks 3M', -6.0, wy, floor_top, 90.0)
    place('Doorway Blocks', 0.0, -6.0, floor_top, 0.0)
    place('Door Round Thick Hinges', 0.0, -5.8, floor_top + 0.5, 0.0)
    # Corner pillars and wall caps.
    for px in (-5.0, 5.0):
        for py in (-5.0, 5.0):
            place('Pillare Ornate', px, py, floor_top, 0.0)
    # Warm props: brazier, torches, banners, treasure, storage, table and books.
    place('Brazier', -4.2, 3.6, floor_top, 0.0)
    place('Flame Large', -4.2, 3.6, floor_top + 0.7, 0.0)
    place('Torch Plain', -5.8, 0.0, floor_top + 1.1, 90.0)
    place('Torch Plain', 5.8, 0.0, floor_top + 1.1, -90.0)
    place('Banner Long', -2.0, 5.7, floor_top + 1.0, 0.0)
    place('Banner Long', 2.0, 5.7, floor_top + 1.0, 0.0)
    place('Bookcase Simple', -4.5, 5.3, floor_top, 0.0)
    place('Chest Full Treasure', 4.3, 4.4, floor_top, -30.0)
    place('Large Treasure Pile', 3.0, 4.8, floor_top, 15.0)
    place('Barrel', 4.4, -4.4, floor_top, 20.0)
    place('Barrel', 3.5, -5.0, floor_top, -40.0)
    place('Crate Square', -4.4, -4.5, floor_top, 10.0)
    place('Table', -2.6, 1.4, floor_top, 0.0)
    place('Bench', -2.6, 2.6, floor_top, 0.0)
    place('Stool', -2.6, 0.2, floor_top, 0.0)
    place('Candle Large & Stand', -3.4, 1.6, floor_top + 0.65, 0.0)
    place('Candle Thin & Stand', -1.8, 1.6, floor_top + 0.65, 0.0)
    place('Goblet', -2.2, 1.1, floor_top + 0.65, 0.0)
    place('Books', -2.9, 1.4, floor_top + 0.65, 20.0)
    place('Straw Bed', 3.8, -2.0, floor_top, 90.0)
    print('[dungeon] placed pieces', len(created))

    # Join everything into one room mesh.
    bpy.ops.object.select_all(action='DESELECT')
    for o in created:
        o.select_set(True)
    bpy.context.view_layer.objects.active = created[0]
    bpy.ops.object.join()
    room = bpy.context.view_layer.objects.active
    room.name = 'dungeon_room'
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
    tris = sum(len(p.vertices) - 2 for p in room.data.polygons)
    print('[dungeon] joined tris', tris)

    if args.texcap > 0:
        used_images = set()
        for mat in room.data.materials:
            if mat is None or not mat.use_nodes or mat.node_tree is None:
                continue
            for node in mat.node_tree.nodes:
                if node.type == 'TEX_IMAGE' and node.image is not None:
                    used_images.add(node.image)
        scaled = 0
        for img in used_images:
            try:
                w, h = img.size
            except Exception:
                continue
            if w <= 0 or h <= 0:
                continue
            longest = max(w, h)
            if longest > args.texcap:
                scale = float(args.texcap) / float(longest)
                img.scale(max(1, int(round(w * scale))), max(1, int(round(h * scale))))
                scaled += 1
        print('[dungeon] scaled images', scaled, 'of', len(used_images))

    bbox = [room.matrix_world @ Vector(c) for c in room.bound_box]
    min_x = min(v.x for v in bbox)
    max_x = max(v.x for v in bbox)
    min_y = min(v.y for v in bbox)
    max_y = max(v.y for v in bbox)
    min_z = min(v.z for v in bbox)
    room.location.x -= 0.5 * (min_x + max_x)
    room.location.y -= 0.5 * (min_y + max_y)
    room.location.z -= min_z
    bpy.ops.object.transform_apply(location=True, rotation=False, scale=False)
    print('[dungeon] size x=%.2f y=%.2f z=%.2f' % (
        max_x - min_x, max_y - min_y, max(z for z in [room.dimensions.z])))

    os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
    bpy.ops.object.select_all(action='DESELECT')
    room.select_set(True)
    bpy.context.view_layer.objects.active = room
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
    print('[dungeon] wrote', os.path.abspath(args.out),
          os.path.getsize(os.path.abspath(args.out)), 'bytes')


if __name__ == '__main__':
    main()
