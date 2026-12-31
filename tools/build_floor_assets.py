"""Build floor tile pack assets from Poly Haven texture sets (run inside Blender).

  zzzz_floor_flagstone : 4 x 4 m slab, stone_pathway_4k (castellated tan flagstones) - castle exterior apron
  zzzz_floor_marble    : 4 x 4 m slab, marble_01_4k - castle interior courtyard
Writes build/tests/floor_assets.json (dims/size) and pack meta files (POM enabled via pomScaleOverride).
"""
import json
import math
import os
import shutil
import struct
import sys

import bpy

ROOT = 'C:/Users/sammy/Documents/Ny mapp (3)'
PACKS = os.path.join(ROOT, 'assets_src', 'packs')
TEX = os.path.join(ROOT, 'build', 'tests', 'floor_tex')
MANIFEST = os.path.join(ROOT, 'build', 'tests', 'floor_assets.json')

SPECS = [
    # folder, glb, texture set, pom height scale, porosity, baseColorFactor tint (None = white)
    ('zzzz_floor_flagstone', 'floor_flagstone', 'stone_pathway', 0.028, 0.22, None),
    ('zzzz_floor_marble', 'floor_marble', 'marble_01', 0.018, 0.12, None),
    ('zzzz_floor_cobble', 'floor_cobble', 'cobblestone', 0.020, 0.25, [0.66, 0.63, 0.58, 1.0]),
    ('zzzz_floor_pebble', 'floor_pebble', 'multicolored_pebble_floor', 0.006, 0.20, None),
]


def patch_glb_tint(path, tint):
    """Set baseColorFactor on every material in the GLB (keeps the tint across rebuilds)."""
    data = open(path, 'rb').read()
    magic, ver, total = struct.unpack('<III', data[:12])
    jlen, jtype = struct.unpack('<II', data[12:20])
    doc = json.loads(data[20:20 + jlen])
    rest = data[20 + jlen:]
    for mat in doc.get('materials', []):
        mat.setdefault('pbrMetallicRoughness', {})['baseColorFactor'] = tint
    js = json.dumps(doc, separators=(',', ':')).encode('utf-8')
    while len(js) % 4:
        js += b' '
    out = struct.pack('<III', magic, ver, 12 + 8 + len(js) + len(rest)) + \
        struct.pack('<II', len(js), jtype) + js + rest
    open(path, 'wb').write(out)


def build_one(folder, glb_base, tex_sub, pom, porosity, tint=None):
    # prefer the full 4k set; fall back to a _1k folder when only that exists
    src_dir = os.path.join(TEX, tex_sub)
    if not os.path.isdir(src_dir):
        src_dir = os.path.join(TEX, tex_sub + '_1k')
    if not os.path.isdir(src_dir):
        raise RuntimeError('no texture folder for ' + tex_sub)
    files = {}
    for name in os.listdir(src_dir):
        low = name.lower()
        if low.endswith(('.jpg', '.png')):
            files[low] = os.path.join(src_dir, name)
    diff = next(v for k, v in files.items() if '_diff_' in k or k == 'albedo.jpg')
    nor = next(v for k, v in files.items() if '_nor_' in k or k == 'normal.jpg')
    rough = next((v for k, v in files.items() if '_rough_' in k or k == 'roughness.jpg'), None)
    arm = next((v for k, v in files.items() if '_arm_' in k), None)

    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    me = bpy.data.meshes.new(glb_base)
    half = 2.0
    zt = 0.05
    verts = [(-half, -half, zt), (half, -half, zt), (half, half, zt), (-half, half, zt),
             (-half, -half, -zt), (half, -half, -zt), (half, half, -zt), (-half, half, -zt)]
    faces = [(0, 1, 2, 3), (7, 6, 5, 4), (0, 4, 5, 1), (1, 5, 6, 2), (2, 6, 7, 3), (3, 7, 4, 0)]
    me.from_pydata(verts, [], faces)
    me.update()
    uv = me.uv_layers.new(name='UVMap')
    for poly in me.polygons:
        for li in poly.loop_indices:
            co = me.vertices[me.loops[li].vertex_index].co
            uv.data[li].uv = ((co.x + half) / (2 * half), (co.y + half) / (2 * half))
    for p in me.polygons:
        p.use_smooth = False

    mat = bpy.data.materials.new('floor_' + tex_sub)
    mat.use_nodes = True
    nt = mat.node_tree
    bsdf = nt.nodes.get('Principled BSDF')
    img_diff = nt.nodes.new('ShaderNodeTexImage')
    img_diff.image = bpy.data.images.load(diff)
    nt.links.new(img_diff.outputs['Color'], bsdf.inputs['Base Color'])
    img_nor = nt.nodes.new('ShaderNodeTexImage')
    img_nor.image = bpy.data.images.load(nor)
    img_nor.image.colorspace_settings.name = 'Non-Color'
    nmap = nt.nodes.new('ShaderNodeNormalMap')
    nt.links.new(img_nor.outputs['Color'], nmap.inputs['Color'])
    nt.links.new(nmap.outputs['Normal'], bsdf.inputs['Normal'])
    if rough is not None:
        img_r = nt.nodes.new('ShaderNodeTexImage')
        img_r.image = bpy.data.images.load(rough)
        img_r.image.colorspace_settings.name = 'Non-Color'
        nt.links.new(img_r.outputs['Color'], bsdf.inputs['Roughness'])
    elif arm is not None:
        img_r = nt.nodes.new('ShaderNodeTexImage')
        img_r.image = bpy.data.images.load(arm)
        img_r.image.colorspace_settings.name = 'Non-Color'
        sep = nt.nodes.new('ShaderNodeSeparateColor')
        nt.links.new(img_r.outputs['Color'], sep.inputs['Color'])
        nt.links.new(sep.outputs['Green'], bsdf.inputs['Roughness'])
    me.materials.append(mat)

    obj = bpy.data.objects.new(glb_base, me)
    scene.collection.objects.link(obj)
    bpy.context.view_layer.objects.active = obj
    obj.select_set(True)

    out_folder = os.path.join(PACKS, folder)
    os.makedirs(out_folder, exist_ok=True)
    glb = os.path.join(out_folder, glb_base + '.glb')
    bpy.ops.export_scene.gltf(filepath=glb, export_format='GLB', use_selection=True,
                              export_apply=True, export_yup=True, export_image_format='JPEG',
                              export_jpeg_quality=88, export_materials='EXPORT',
                              export_animations=False, export_skins=False)
    if tint is not None:
        patch_glb_tint(glb, tint)
    meta = {
        'colliderType': 'box', 'mass': 0.0, 'friction': 0.75, 'restitution': 0.02,
        'destructible': False, 'snapGridMeters': 1.0, 'supportTag': 'floor',
        'breakStageAssetId': '', 'maxTriangles': 400000,
        'material': {'porosity': porosity, 'pomScaleOverride': pom, 'isFoliageOrFabric': False},
        'source': 'D:/ASSETS/' + tex_sub + '_4k.gltf.zip (Poly Haven)',
    }
    json.dump(meta, open(os.path.join(out_folder, folder + '.meta.json'), 'w'), indent=2)
    return {'glb': glb, 'dims': [4.0, 0.1, 4.0], 'tris': 12,
            'size_mb': round(os.path.getsize(glb) / 1e6, 1), 'pom': pom}


only = set(a for a in sys.argv[sys.argv.index('--') + 1:]) if '--' in sys.argv else None
summary = {}
if os.path.isfile(MANIFEST):
    summary = json.load(open(MANIFEST))
for spec in SPECS:
    folder = spec[0]
    if only is not None and folder not in only:
        continue
    summary[folder] = build_one(*spec)
    print('FLOOR', folder, summary[folder])
json.dump(summary, open(MANIFEST, 'w'), indent=1)
print('wrote', MANIFEST)
