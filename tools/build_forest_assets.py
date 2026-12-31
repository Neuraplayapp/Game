"""Blender export of Polygon Haven forest floor assets from D:/ASSETS for the hemlock forest scene.

Run: blender --background --python tools/build_forest_assets.py
Exports assets_src/packs/zzzz_<name>/<name>.glb + .meta.json and writes build/tests/forest_assets.json
(name, dims, minz, size_mb) for tools/gen_castle_town.py.

Assets: root_cluster_01, single_root, tree_stump_02 (roots and stumps that sit against the fir bases).
Built-in engine previews (fern_02, sand_rocks_small_01, billow boulders/cliffs, moss rock sets, grass,
flowers, bark debris) are already registered under asset ids 4007/5000-5023 and are used directly.
"""
import json
import os
import zipfile

import bpy
from mathutils import Vector

ROOT = 'C:/Users/sammy/Documents/Ny mapp (3)'
PACKS = os.path.join(ROOT, 'assets_src', 'packs')
EXTRACT = 'D:/ASSETS/_extracted/polyhaven'
MANIFEST = os.path.join(ROOT, 'build', 'tests', 'forest_assets.json')

ASSETS = [
    ('root_cluster_01', 'root_cluster_01_4k.gltf.zip', 'D:/ASSETS/root_cluster_01_4k.gltf.zip'),
    ('single_root', 'single_root_4k.gltf.zip', 'D:/ASSETS/single_root_4k.gltf.zip'),
    ('tree_stump_02', 'tree_stump_02_4k.gltf.zip', 'D:/ASSETS/tree_stump_02_4k.gltf.zip'),
]

os.makedirs(EXTRACT, exist_ok=True)
try:
    summary = json.load(open(MANIFEST))
except Exception:
    summary = {}

for name, zip_name, zip_path in ASSETS:
    out_dir = os.path.join(EXTRACT, zip_name[:-4])
    if not os.path.isdir(out_dir):
        os.makedirs(out_dir, exist_ok=True)
        with zipfile.ZipFile(zip_path) as zf:
            zf.extractall(out_dir)
    gltfs = [f for f in os.listdir(out_dir) if f.endswith('.gltf')]
    if not gltfs:
        print('SKIP no gltf', name)
        continue
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=os.path.join(out_dir, gltfs[0]))
    objs = [o for o in bpy.context.scene.objects if o.type == 'MESH']
    if not objs:
        print('SKIP no mesh', name)
        continue
    for o in objs:
        o.select_set(True)
    bpy.context.view_layer.objects.active = objs[0]
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
    if len(objs) > 1:
        bpy.ops.object.join()
    obj = bpy.context.view_layer.objects.active
    # cap textures at 1024 to keep the GLB small
    for im in bpy.data.images:
        try:
            if im.size[0] > 1024 or im.size[1] > 1024:
                im.scale(min(im.size[0], 1024), min(im.size[1], 1024))
        except Exception as e:
            print('image scale skip', im.name, e)
    mw = obj.matrix_world
    mn = Vector((1e9, 1e9, 1e9))
    mx = Vector((-1e9, -1e9, -1e9))
    for v in obj.data.vertices:
        w = mw @ v.co
        for i in range(3):
            mn[i] = min(mn[i], w[i])
            mx[i] = max(mx[i], w[i])
    dims = [round(mx.x - mn.x, 2), round(mx.y - mn.y, 2), round(mx.z - mn.z, 2)]
    # re-centre in X/Y and put the lowest point at z = 0 so the engine's bounds-centre anchor
    # matches the bottom-centre convention used by the scene generator
    shift = Vector(((mn.x + mx.x) * 0.5, (mn.y + mx.y) * 0.5, mn.z))
    obj.location = -shift
    bpy.context.view_layer.update()
    folder = 'zzzz_' + name
    os.makedirs(os.path.join(PACKS, folder), exist_ok=True)
    glb = os.path.join(PACKS, folder, name + '.glb')
    bpy.ops.object.select_all(action='DESELECT')
    obj.select_set(True)
    bpy.context.view_layer.objects.active = obj
    bpy.ops.export_scene.gltf(filepath=glb, export_format='GLB', use_selection=True,
                              export_apply=True, export_yup=True, export_image_format='AUTO',
                              export_materials='EXPORT', export_animations=False, export_skins=False)
    meta = {
        'colliderType': 'convex', 'mass': 0.0, 'friction': 0.7, 'restitution': 0.02,
        'destructible': False, 'snapGridMeters': 1.0, 'supportTag': 'prop',
        'breakStageAssetId': '', 'maxTriangles': 60000,
        'material': {'porosity': 0.2, 'pomScaleOverride': -1.0, 'isFoliageOrFabric': False},
        'source': 'D:/ASSETS/' + name + '_4k.gltf.zip (Poly Haven, CC0)',
    }
    json.dump(meta, open(os.path.join(PACKS, folder, folder + '.meta.json'), 'w'), indent=2)
    summary[folder] = {'glb': glb, 'gltf': os.path.join(out_dir, gltfs[0]), 'dims': dims,
                       'tris': sum(len(p.vertices) - 2 for p in obj.data.polygons),
                       'size_mb': round(os.path.getsize(glb) / 1e6, 2)}
    print('FOREST', folder, 'dims', dims, 'tris', summary[folder]['tris'], summary[folder]['size_mb'], 'MB')

json.dump(summary, open(MANIFEST, 'w'), indent=1)
print('DONE forest assets', sorted(summary.keys()))
