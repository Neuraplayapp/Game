"""Blender asset builder for the new reference castle-town scene (run inside Blender).

Sections (argv after '--'): houses, props, veg, castle, all
  houses : assemble the Medieval Houses pack example house prefabs (build/tests/medieval_houses.json)
           from D:/ASSETS/_extracted/medieval_houses/Modular Pieces.blend -> assets_src/packs/zzzz_mh_house_XX/
           and the door leaf Door_01 -> zzzz_mh_door_l
  props  : export pack props from Props.blend
  veg    : export pack vegetation from Vegetation.blend
  castle : assemble the hilltop castle from D:/ASSETS/Castle+Build.blend -> zzzz_castle_keep
Writes build/tests/medieval_assets.json with dimensions of every exported asset.
"""
import json
import math
import os
import re
import struct
import sys

import bpy
import bmesh
from mathutils import Quaternion, Vector

ROOT = 'C:/Users/sammy/Documents/Ny mapp (3)'
EXTRACT = 'D:/ASSETS/_extracted/medieval_houses'
PACKS = os.path.join(ROOT, 'assets_src', 'packs')
MANIFEST = os.path.join(ROOT, 'build', 'tests', 'medieval_assets.json')

os.makedirs(os.path.join(ROOT, 'build', 'tests'), exist_ok=True)
try:
    summary = json.load(open(MANIFEST))
except Exception:
    summary = {}


def save_summary():
    json.dump(summary, open(MANIFEST, 'w'), indent=1)


def patch_glb_alpha_mask(path, cutoff=0.35):
    """Blender 5 emits alphaMode BLEND for alpha-linked materials; the engine only alpha-tests MASK
    materials, so rewrite BLEND -> MASK with a cutoff (textures stay PNG with alpha)."""
    data = open(path, 'rb').read()
    magic, ver, total = struct.unpack_from('<III', data, 0)
    off = 12
    chunks = []
    while off < total:
        clen, ctype = struct.unpack_from('<II', data, off)
        chunks.append([ctype, bytearray(data[off + 8:off + 8 + clen])])
        off += 8 + clen
    j = json.loads(bytes(chunks[0][1]).decode('utf-8'))
    changed = 0
    for m in j.get('materials', []):
        if m.get('alphaMode') == 'BLEND':
            m['alphaMode'] = 'MASK'
            m['alphaCutoff'] = cutoff
            changed += 1
    if changed == 0:
        return 0
    jb = bytearray(json.dumps(j, separators=(',', ':')).encode('utf-8'))
    while len(jb) % 4:
        jb.append(0x20)
    chunks[0][1] = jb
    out = bytearray(struct.pack('<III', magic, ver, 12 + sum(8 + len(c[1]) for c in chunks)))
    for ctype, cdata in chunks:
        out += struct.pack('<II', len(cdata), ctype)
        out += cdata
    open(path, 'wb').write(bytes(out))
    return changed


def export_glb(path, objs, image_format='AUTO', jpeg_quality=88):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    bpy.ops.object.select_all(action='DESELECT')
    for o in objs:
        o.select_set(True)
    bpy.context.view_layer.objects.active = objs[0]
    bpy.ops.export_scene.gltf(filepath=path, export_format='GLB', use_selection=True,
                              export_apply=True, export_yup=True,
                              export_image_format=image_format, export_jpeg_quality=jpeg_quality,
                              export_materials='EXPORT',
                              export_animations=False, export_skins=False)


def write_meta(folder, collider='mesh', support='structure', mass=0.0, max_tris=400000):
    meta = {
        'colliderType': collider, 'mass': mass, 'friction': 0.7, 'restitution': 0.02,
        'destructible': False, 'snapGridMeters': 1.0, 'supportTag': support,
        'breakStageAssetId': '', 'maxTriangles': max_tris,
        'material': {'porosity': 0.15, 'pomScaleOverride': -1.0, 'isFoliageOrFabric': False},
        'source': 'D:/ASSETS/Medieval+Houses+-+Modular.zip (Medieval Houses - Modular)',
    }
    with open(os.path.join(PACKS, folder, folder + '.meta.json'), 'w') as f:
        json.dump(meta, f, indent=2)


def bbox_world(obj):
    mn = Vector((1e9, 1e9, 1e9))
    mx = Vector((-1e9, -1e9, -1e9))
    mw = obj.matrix_world
    for v in obj.data.vertices:
        w = mw @ v.co
        for i in range(3):
            mn[i] = min(mn[i], w[i])
            mx[i] = max(mx[i], w[i])
    return mn, mx


def join_objects(objs, name):
    bpy.ops.object.select_all(action='DESELECT')
    for o in objs:
        o.select_set(True)
    bpy.context.view_layer.objects.active = objs[0]
    if len(objs) > 1:
        bpy.ops.object.join()
    res = bpy.context.view_layer.objects.active
    res.name = name
    return res


def unity_to_blender(pos, quat, scale):
    qx = Quaternion((1.0, 0.0, 0.0), math.radians(90.0))
    qu = Quaternion((quat[3], quat[0], quat[1], quat[2]))
    qb = qx @ qu @ qx.inverted()
    loc = (pos[0], -pos[2], pos[1])
    scl = (scale[0], scale[2], scale[1])
    return loc, qb, scl


def mirrored_mesh(src_mesh):
    """Unity's FBX importer mirrors X relative to the raw FBX/Blender mesh (Unity local x = -Blender x).
    The prefab transforms in medieval_houses.json are in Unity space, so each placed copy needs its
    mesh data mirrored along local X and the faces reversed to keep them outward-facing."""
    me = src_mesh.copy()
    for v in me.vertices:
        v.co.x = -v.co.x
    bm = bmesh.new()
    bm.from_mesh(me)
    bmesh.ops.reverse_faces(bm, faces=bm.faces)
    bm.to_mesh(me)
    bm.free()
    return me


# ------------------------------------------------------------------------- houses
def build_houses():
    data = json.load(open(os.path.join(ROOT, 'build', 'tests', 'medieval_houses.json')))['houses']
    bpy.ops.wm.open_mainfile(filepath=os.path.join(EXTRACT, 'Modular Pieces.blend'))
    scene = bpy.context.scene
    # remove collision objects / keep originals as templates (hide them)
    templates = {}
    for o in list(bpy.data.objects):
        if o.type != 'MESH':
            continue
        if o.name.endswith('_Collision') or o.users_collection and o.users_collection[0].name == 'Collision':
            o.hide_render = True
            o.hide_viewport = True
            continue
        templates[o.name] = o
    for o in templates.values():
        o.hide_viewport = True
        o.hide_render = True
    print('templates', len(templates))

    chosen = ['House_01', 'House_03', 'House_05', 'House_08']

    def relink_images(objs):
        tex_dir = os.path.join(EXTRACT, 'Textures')
        for o in objs:
            if o.type != 'MESH':
                continue
            for mat in o.data.materials:
                if mat is None or not mat.use_nodes:
                    continue
                for n in mat.node_tree.nodes:
                    if n.type == 'TEX_IMAGE' and n.image is not None:
                        base = os.path.basename(n.image.filepath.replace('\\', '/'))
                        cand = os.path.join(tex_dir, base)
                        if os.path.exists(cand):
                            n.image.filepath = cand
                            try:
                                n.image.reload()
                            except Exception:
                                pass

    def import_fbx_template(fbx_rel):
        """Furniture modules (Bed/Bucket/Table/Trunk/Cabinet/...) live only as FBX in the pack;
        import, relink textures from the extracted Textures dir and join into one template."""
        path = os.path.join(EXTRACT, 'FBX', fbx_rel + '.fbx')
        if not os.path.exists(path):
            print('FBX missing', path)
            return None
        before = set(bpy.data.objects)
        bpy.ops.import_scene.fbx(filepath=path)
        new = [o for o in bpy.data.objects if o not in before and o.type == 'MESH']
        if not new:
            return None
        relink_images(new)
        bpy.ops.object.select_all(action='DESELECT')
        for o in new:
            o.select_set(True)
        bpy.context.view_layer.objects.active = new[0]
        bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
        if len(new) > 1:
            bpy.ops.object.join()
        res = bpy.context.view_layer.objects.active
        res.hide_viewport = True
        res.hide_render = True
        templates[fbx_rel.split('/')[-1]] = res
        return res

    for hname in chosen:
        for it in data[hname]:
            if it['module'] not in templates:
                import_fbx_template(it['fbx'])

    door_leaf_modules = ('Door_01', 'Door_02', 'Door_03')
    for hname in chosen:
        items = data[hname]
        copies = []
        missing = set()
        door_copies = []
        for it in items:
            src = templates.get(it['module'])
            if src is None:
                missing.add(it['module'])
                continue
            c = src.copy()
            c.data = mirrored_mesh(src.data)
            c.hide_viewport = False
            c.hide_render = False
            scene.collection.objects.link(c)
            loc, qb, scl = unity_to_blender(it['pos'], it['quat'], it['scale'])
            c.rotation_mode = 'QUATERNION'
            c.location = loc
            c.rotation_quaternion = qb
            c.scale = scl
            if it['module'] in door_leaf_modules:
                # swinging door leaves are exported as openable door assets; record where they sit
                door_copies.append((it['module'], c))
            else:
                copies.append(c)
        if missing:
            print(hname, 'MISSING modules', sorted(missing))
        bpy.context.view_layer.update()
        mn = Vector((1e9, 1e9, 1e9))
        mx = Vector((-1e9, -1e9, -1e9))
        tris = 0
        for cobj in copies:
            bmn, bmx = bbox_world(cobj)
            for i in range(3):
                mn[i] = min(mn[i], bmn[i])
                mx[i] = max(mx[i], bmx[i])
            tris += sum(len(pl.vertices) - 2 for pl in cobj.data.polygons)
        dims = [round(mx.x - mn.x, 2), round(mx.y - mn.y, 2), round(mx.z - mn.z, 2)]
        minz = round(mn.z, 2)
        hc = Vector(((mn.x + mx.x) * 0.5, (mn.y + mx.y) * 0.5, (mn.z + mx.z) * 0.5))
        doors = []
        for mod, cobj in door_copies:
            bmn, bmx = bbox_world(cobj)
            dc = Vector(((bmn.x + bmx.x) * 0.5, (bmn.y + bmx.y) * 0.5, (bmn.z + bmx.z) * 0.5))
            # leaf forward: Unity +Z maps to Blender -Y; Blender (x, y, z) -> engine (x, z, -y)
            fwd = (cobj.matrix_world.to_3x3() @ Vector((0.0, -1.0, 0.0))).normalized()
            fe = (fwd.x, fwd.z, -fwd.y)
            yaw = round(math.degrees(math.atan2(fe[0], fe[2])), 1)
            doors.append({'module': mod,
                          'c': [round(dc.x - hc.x, 3), round(dc.z - hc.z, 3), round(-(dc.y - hc.y), 3)],
                          'yaw': yaw,
                          'w': round(max(bmx.x - bmn.x, bmx.y - bmn.y), 2),
                          'h': round(bmx.z - bmn.z, 2)})
            dme = cobj.data
            bpy.data.objects.remove(cobj, do_unlink=True)
            bpy.data.meshes.remove(dme)
        folder = 'zzzz_mh_' + hname.lower()
        glb = os.path.join(PACKS, folder, 'mh_' + hname.lower() + '.glb')
        bpy.ops.object.select_all(action='DESELECT')
        for cobj in copies:
            cobj.select_set(True)
        bpy.context.view_layer.objects.active = copies[0]
        bpy.ops.export_scene.gltf(filepath=glb, export_format='GLB', use_selection=True,
                                  export_apply=True, export_yup=True, export_image_format='JPEG',
                                  export_jpeg_quality=84, export_materials='EXPORT',
                                  export_animations=False, export_skins=False)
        write_meta(folder, 'mesh', 'structure', 0.0, 200000)
        summary[folder] = {'glb': glb, 'dims': dims, 'minz': minz, 'tris': tris, 'doors': doors,
                           'size_mb': round(os.path.getsize(glb) / 1e6, 1)}
        print('HOUSE', hname, 'dims', dims, 'minz', minz, 'parts', len(copies), 'doors', doors,
              'size', summary[folder]['size_mb'], 'MB')
        for cobj in copies:
            me = cobj.data
            bpy.data.objects.remove(cobj, do_unlink=True)
            bpy.data.meshes.remove(me)

    # door leaves (Door_01/02/03) centred at their bbox centre, bottom at z=0
    for mod, folder, fname in (('Door_01', 'zzzz_mh_door_l', 'mh_door_l'),
                               ('Door_02', 'zzzz_mh_02_door_l', 'mh_02_door_l'),
                               ('Door_03', 'zzzz_mh_03_door_l', 'mh_03_door_l')):
        src = templates.get(mod)
        if src is None:
            print('DOOR missing template', mod)
            continue
        c = src.copy()
        c.data = src.data
        c.hide_viewport = False
        c.hide_render = False
        scene.collection.objects.link(c)
        c.location = (0.0, 0.0, 0.0)
        c.rotation_mode = 'XYZ'
        c.rotation_euler = (0.0, 0.0, 0.0)
        c.scale = (1.0, 1.0, 1.0)
        bpy.context.view_layer.update()
        mn, mx = bbox_world(c)
        c.location = c.location - Vector(((mn.x + mx.x) * 0.5, (mn.y + mx.y) * 0.5, mn.z))
        bpy.context.view_layer.update()
        mn, mx = bbox_world(c)
        glb = os.path.join(PACKS, folder, fname + '.glb')
        export_glb(glb, [c])
        write_meta(folder, 'box', 'door', 25.0, 5000)
        summary[folder] = {'glb': glb, 'dims': [round(mx.x - mn.x, 2), round(mx.y - mn.y, 2), round(mx.z - mn.z, 2)],
                           'minz': 0.0}
        print('DOOR', mod, folder, 'dims', summary[folder]['dims'], 'size', round(os.path.getsize(glb) / 1e6, 2), 'MB')
        bpy.data.objects.remove(c, do_unlink=True)
    save_summary()


# ------------------------------------------------------------------------- props / veg
PROPS = ['Shelter_01', 'Shelter_02', 'Cart_01', 'Cart_02', 'Well_01', 'Well_02', 'Signpost_02',
         'Lamppost_01', 'WoodenFence_A_Segment_01', 'WoodenFence_B_01', 'Fence_Entrance',
         'StoneFence_01', 'Barrel_01', 'Crate_01', 'Firewood', 'Rock_01', 'Rock_02', 'Bench_01',
         'Table_01', 'Trunk', 'Bucket_01', 'Pebbles']
PROP_NAMES = {
    'Shelter_01': 'mh_shelter_01', 'Shelter_02': 'mh_shelter_02', 'Cart_01': 'mh_cart_01',
    'Cart_02': 'mh_cart_02', 'Well_01': 'mh_well_01', 'Well_02': 'mh_well_02',
    'Signpost_02': 'mh_signpost_02', 'Lamppost_01': 'mh_lamppost_01',
    'WoodenFence_A_Segment_01': 'mh_fence_a', 'WoodenFence_B_01': 'mh_fence_b',
    'Fence_Entrance': 'mh_fence_entrance', 'StoneFence_01': 'mh_stonefence_01',
    'Barrel_01': 'mh_barrel_01', 'Crate_01': 'mh_crate_01', 'Firewood': 'mh_firewood',
    'Rock_01': 'mh_rock_01', 'Rock_02': 'mh_rock_02', 'Bench_01': 'mh_bench_01',
    'Table_01': 'mh_table_01', 'Trunk': 'mh_trunk', 'Bucket_01': 'mh_bucket_01',
    'Pebbles': 'mh_pebbles',
}


def export_blend_objects(blend, names, prefix):
    bpy.ops.wm.open_mainfile(filepath=blend)
    scene = bpy.context.scene
    for nm in names:
        src = bpy.data.objects.get(nm)
        if src is None or src.type != 'MESH':
            print('SKIP missing', nm)
            continue
        c = src.copy()
        c.data = src.data
        scene.collection.objects.link(c)
        c.location = (0.0, 0.0, 0.0)
        c.rotation_mode = 'XYZ'
        c.rotation_euler = (0.0, 0.0, 0.0)
        c.scale = (1.0, 1.0, 1.0)
        bpy.context.view_layer.update()
        # foliage cards (grass / bush / leaves) carry alpha in the texture: keep PNG alpha and export
        # alphaMode MASK so the engine's alpha test cuts the cards out instead of drawing opaque slabs
        for mat in c.data.materials:
            if mat is None or not mat.use_nodes:
                continue
            bs = next((n for n in mat.node_tree.nodes if n.type == 'BSDF_PRINCIPLED'), None)
            if bs is None:
                continue
            has_alpha = any(l.to_node == bs and l.to_socket.name == 'Alpha' for l in mat.node_tree.links)
            if has_alpha:
                try:
                    mat.blend_method = 'CLIP'
                    mat.alpha_threshold = 0.35
                except Exception as e:
                    print('alpha setup skip', mat.name, e)
        mn, mx = bbox_world(c)
        dims = [round(mx.x - mn.x, 2), round(mx.y - mn.y, 2), round(mx.z - mn.z, 2)]
        short = PROP_NAMES.get(nm, 'mh_' + nm.lower())
        folder = 'zzzz_' + short
        glb = os.path.join(PACKS, folder, short + '.glb')
        export_glb(glb, [c])
        patch_glb_alpha_mask(glb)
        write_meta(folder, 'box', 'prop', 20.0, 40000)
        summary[folder] = {'glb': glb, 'dims': dims, 'minz': round(mn.z, 2),
                           'size_mb': round(os.path.getsize(glb) / 1e6, 2)}
        print('EXPORT', folder, 'dims', dims, 'minz', round(mn.z, 2), summary[folder]['size_mb'], 'MB')
        bpy.data.objects.remove(c, do_unlink=True)
    save_summary()


# ------------------------------------------------------------------------- castle
CASTLE_PIECES = {
    'wall_straight': 'Castle Wall Building Block Straight',
    'tower_square': 'Tower Square (B)',
    'tower_round': 'Tower Round (B)',
    'tower_round_s': 'Tower Round (S)',
    'top_square_blocks': 'Tower Top Square Blocks',
    'top_round_ext': 'Tower Top Round Extension',
    'cone': 'Roof Castle Tower Round Cone',
    'square_pyramid': 'Roof Castle Tower Square Pyramid',
    'roof_L_stone': 'Tower Roof (L) Stone',
    'chimney': 'Chimney Brick',
    'drawbridge': 'Castle Entrance Drawbridge Gate',
    'small_tower': 'Small Tower',
}


def build_castle():
    bpy.ops.wm.open_mainfile(filepath='D:/ASSETS/Castle+Build.blend')
    scene = bpy.context.scene
    templates = {}
    for key, exact in CASTLE_PIECES.items():
        for o in bpy.data.objects:
            if o.type == 'MESH' and re.sub(r'\.\d+$', '', o.name) == exact:
                templates[key] = o
                break
        if key not in templates:
            print('CASTLE MISSING piece', key, exact)
    print('castle templates', sorted(templates.keys()))
    pieces = []

    def local_size(key):
        vs = templates[key].data.vertices
        mn = [min(v.co[i] for v in vs) for i in range(3)]
        mx = [max(v.co[i] for v in vs) for i in range(3)]
        return [mx[i] - mn[i] for i in range(3)]

    HS = {k: local_size(k)[2] for k in templates}

    def place(key, cx, cy, zmin, yaw=0.0, scale=(1.0, 1.0, 1.0)):
        """Place a kit piece with its bbox centre at (cx, cy) and its bbox bottom at zmin."""
        src = templates.get(key)
        if src is None:
            return None
        c = src.copy()
        c.data = src.data.copy()
        scene.collection.objects.link(c)
        c.rotation_mode = 'XYZ'
        c.rotation_euler = (0.0, 0.0, math.radians(yaw))
        c.scale = scale
        bpy.context.view_layer.update()
        mn, mx = bbox_world(c)
        c.location.x += cx - (mn.x + mx.x) * 0.5
        c.location.y += cy - (mn.y + mx.y) * 0.5
        c.location.z += zmin - mn.z
        bpy.context.view_layer.update()
        pieces.append(c)
        return c

    # ---- curtain wall: 2x width (corner tower axes x = +-40.8), deep (front y=-10, back y=+32),
    #      two full block tiers + a shorter third tier (z-scaled 0.62) so the walls hide the courtyard
    TX = 40.8
    BACK_Y = 74.0
    TIER = HS['wall_straight'] - 0.07          # 4.25: small lap between full tiers
    T3 = 0.62                                  # third-tier height factor
    for tier in range(3):
        z = tier * TIER
        tz = T3 if tier == 2 else 1.0
        # front wall: gatehouse side (4.8) to the tower axis (40.6), three equal blocks per side
        seg = (40.6 - 4.8) / 3.0
        for k in range(3):
            cx = 4.8 + seg * (k + 0.5)
            for sx in (cx, -cx):
                place('wall_straight', sx, -10.0, z, 0.0, (seg / 13.0, 1.0, tz))
        if tier == 2:                          # top tier also spans over the gatehouse body
            place('wall_straight', 0.0, -10.0, z, 0.0, (9.6 / 13.0, 1.0, tz))
        # back wall: -40.6..40.6 in six equal blocks
        segb = 81.2 / 6.0
        for k in range(6):
            place('wall_straight', -40.6 + segb * (k + 0.5), BACK_Y, z, 0.0, (segb / 13.0, 1.0, tz))
        # sides: eight equal blocks spanning y -10..74 between the front and back corner towers
        segs = (BACK_Y + 10.0) / 8.0
        for sx in (-TX, TX):
            for k in range(8):
                place('wall_straight', sx, -10.0 + segs * (k + 0.5), z, 90.0, (segs / 13.0, 1.0, tz))
    WALL_TOP = 2.0 * TIER + HS['wall_straight'] * T3

    # ---- round corner towers: taller drum (z-scaled 1.22) + gallery + cone, caps above the third tier
    def round_tower(cx, cy):
        ZS = 1.22
        place('tower_round', cx, cy, 0.0, 0.0, (1.0, 1.0, ZS))
        zt = HS['tower_round'] * ZS
        ze = zt - 1.6                                # gallery drum laps 1.6 m over the tower top
        place('top_round_ext', cx, cy, ze)
        zc = ze + HS['top_round_ext'] - 0.3          # cone base sits 0.3 m into the gallery rim
        place('cone', cx, cy, zc)
        return zc + HS['cone']

    round_tower(-TX, -10.0)
    round_tower(TX, -10.0)
    round_tower(-TX, BACK_Y)
    round_tower(TX, BACK_Y)

    # ---- gatehouse: arch + drawbridge block, body flush with the wall face, deck ramp in front
    place('drawbridge', 0.0, -11.6, -2.5)            # stone base 2.5 m below ground; body top 8.6

    # ---- slender stair turrets flanking the gatehouse (z-scaled 1.4 so their caps clear the wall top)
    for sx in (-6.5, 6.5):
        place('small_tower', sx, -11.0, 0.0, 0.0, (1.0, 1.0, 1.4))

    # ---- great hall: 8 x 2 square blocks (48 x 12 x 8.86) + eight long stone gable roofs (two ridges)
    ky = 11.0
    for sx in (-21.0, -15.0, -9.0, -3.0, 3.0, 9.0, 15.0, 21.0):
        for sy in (ky - 3.0, ky + 3.0):
            place('tower_square', sx, sy, 0.0)
    HALL_TOP = HS['tower_square']
    for sx in (-18.0, -6.0, 6.0, 18.0):
        for sy in (ky - 3.37, ky + 3.37):
            place('roof_L_stone', sx, sy, HALL_TOP - 0.35, 90.0)
    place('chimney', 20.6, ky + 3.37, HALL_TOP + 4.6, 0.0)

    # ---- bell tower rising from the centre of the hall roof: one inset square block + battlement + spire
    by = ky
    tz = HALL_TOP - 0.66
    place('tower_square', 0.0, by, tz, 0.0, (0.95, 0.95, 1.0))
    ttop = tz + HS['tower_square'] - 0.2
    place('top_square_blocks', 0.0, by, ttop - 0.64)
    zb = ttop - 0.64 + HS['top_square_blocks'] - 0.3
    place('square_pyramid', 0.0, by, zb, 0.0, (1.0, 1.0, 1.15))
    spire_top = zb + HS['square_pyramid'] * 1.15

    bpy.context.view_layer.update()
    joined = join_objects(pieces, 'castle_keep')
    mn, mx = bbox_world(joined)
    dims = [round(mx.x - mn.x, 2), round(mx.y - mn.y, 2), round(mx.z - mn.z, 2)]
    folder = 'zzzz_castle_keep'
    glb = os.path.join(PACKS, folder, 'castle_keep.glb')
    export_glb(glb, [joined], 'JPEG', 86)
    write_meta(folder, 'mesh', 'structure', 0.0, 260000)
    summary[folder] = {'glb': glb, 'dims': dims, 'min': [round(mn.x, 2), round(mn.y, 2), round(mn.z, 2)],
                       'max': [round(mx.x, 2), round(mx.y, 2), round(mx.z, 2)],
                       'tris': sum(len(p.vertices) - 2 for p in joined.data.polygons),
                       'size_mb': round(os.path.getsize(glb) / 1e6, 1)}
    print('CASTLE dims', dims, 'min', summary[folder]['min'], 'max', summary[folder]['max'],
          'wall_top', round(WALL_TOP, 2), 'spire_top', round(spire_top, 2),
          'size', summary[folder]['size_mb'], 'MB')
    save_summary()


if __name__ == '__main__':
    args = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else ['all']
    what = set(args)
    if 'all' in what or 'houses' in what:
        build_houses()
    if 'all' in what or 'props' in what:
        export_blend_objects(os.path.join(EXTRACT, 'Props.blend'), PROPS, 'mh')
    if 'all' in what or 'veg' in what:
        export_blend_objects(os.path.join(EXTRACT, 'Vegetation.blend'),
                             ['Tree_01', 'Tree_02', 'Tree_03', 'Tree_04', 'Bush_01', 'Grass_01', 'Grass_02', 'Grass_03'], 'mh')
    if 'all' in what or 'castle' in what:
        build_castle()
    save_summary()
    print('DONE', sorted(summary.keys()))
