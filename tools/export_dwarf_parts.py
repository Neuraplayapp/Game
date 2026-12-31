"""Export the dwarf as a modular, labelled character: base body + labelled parts.

Run (Blender 5.x):
  blender --background --factory-startup --python tools/export_dwarf_parts.py

Sources: D:/ASSETS/dwarf/separated/*.fbx (the Separated+meshes.rar pieces, each
skinned to the same 71-bone UE-style rig) plus the high-poly body in
SK_Dwarf_Body.fbx (Blendshapes2 body 47,492 tris + eyes 40000, teeth rows
10000/30000, mouth 20000).

The high-poly sculpt carries the beard as material slot lambert9 (14,988 polys);
it is split out of the body and merged into the hair part, so the body is
clean-shaven and the hair part (beard sculpt + Hair.fbx shell) can be toggled.

Textures are the real game maps from the UE 4.21 Dwarf project, prepared by
tools/prep_dwarf_textures.py into assets_src/textures/dwarf (albedo/normal/ORM
per material; normal maps green-flipped to the engine's +V tangent basis):
  lambert4/7 head  -> dwarf_face_*        lambert5 body -> dwarf_body_*
  lambert6 teeth   -> dwarf_teeth_*       lambert8/9/2000 hair -> dwarf_hair_albedo
  eyes (30000)     -> dwarf_eye_sclera (real UE eyeball map: sclera+iris+pupil)
  clo_2_new/clo3   -> dwarf_clo2_*        clo1000000 belt -> dwarf_clo1_*
  bracelet2000000  -> dwarf_bracelet_*
The eye pair from D:/ASSETS/dwarf/eyes (eye_iris.obj) fills the sockets behind
the lens, skinned 100% to the head bone and mapped with the same eyeball map
(planar projection fitted to the texture's eyeball disc).

Outputs, one rigged GLB + meta sidecar per piece under assets_src/rigged/:
  dwarf/             base body (clean skin + textured eyes, no beard, no tattoos)
  dwarf_hair/        beard sculpt + hair shell slot head   item dwarf_hair   default on
  dwarf_pants/       trousers                  slot legs   item dwarf_pants  default on
  dwarf_boots/       fur-trimmed boots         slot feet   item dwarf_boots
  dwarf_belt/        wolf-skull belt + kilt    slot waist  item dwarf_belt
  dwarf_bracelet_1/  upper-arm rings           slot shoulders item dwarf_bracelet_1
  dwarf_bracelet_2/  wrist bracers             slot hands  item dwarf_bracelet_2
  dwarf_bag/         hip pouch                 slot back   item dwarf_bag
  dwarf_fabric/      hanging cloth flap        slot chest  item dwarf_fabric
  dwarf_warpaint/    red eye-band war paint    paint part (toggled in the menu)

Body tattoos (UE BodyPaint mask) are no longer a mesh shell: the body glb embeds
the clean healed-skin basecolor and the engine swaps lambert5's baseColorTexture
to dwarf_body_basecolor_tattooed.jpg for the character-creation tattoo option.

The trousers are fitted to the sculpted body (BVH nearest-surface push with a
14 mm waist margin) so the fat belly/hip skin cannot poke through the waistband.

Every piece is baked with ONE shared world transform: the body height is
1.60 m, feet on y=0 and the body bounds are centred on XZ. The engine therefore
skins each part with the same pose matrices as the player's dwarf body.
"""
import json
import math
import os

import bmesh
import bpy
import numpy as np
from mathutils import Matrix
from mathutils.bvhtree import BVHTree

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC_DIR = 'D:/ASSETS/dwarf/separated'
EYES_DIR = 'D:/ASSETS/dwarf/eyes'
TEX_DIR = os.path.join(ROOT, 'assets_src', 'textures', 'dwarf')
OUT_ROOT = os.path.join(ROOT, 'assets_src', 'rigged')
TARGET_HEIGHT = 1.60

SKIN = ((0.70, 0.50, 0.40), 0.60, 0.0)

# Exported body surface (rest pose, shared frame) used to fit garment parts.
BODY_SURFACE = None

# Real eyeball map (dwarf_eye_sclera): disc centre and radius measured in UV space.
EYE_UV_CENTER = (0.499, 0.5005)
EYE_UV_RADIUS = (0.3813, 0.3815)

# texset -> (basecolor, normal, orm) texture names under TEX_DIR
CLOTH_TEXTURES = {
    'clo1': ('dwarf_clo1_basecolor', 'dwarf_clo1_normal', 'dwarf_clo1_orm'),
    'clo2': ('dwarf_clo2_basecolor', 'dwarf_clo2_normal', 'dwarf_clo2_orm'),
    'bracelet': ('dwarf_bracelet_basecolor', 'dwarf_bracelet_normal', 'dwarf_bracelet_orm'),
    'teeth': ('dwarf_teeth_basecolor', 'dwarf_teeth_normal', None),
}

# name -> (fbx file, category, slot, label, default, material -> texset)
PARTS = [
    ('dwarf_pants', 'SK_Dwarf_Pants.fbx', 'armor', 'legs', 'Dwarf trousers', True,
     {'clo_2_new': 'clo2'}),
    ('dwarf_boots', 'SK_Dwarf_Boots.fbx', 'armor', 'feet', 'Fur-trimmed boots', False,
     {'clo_2_new': 'clo2'}),
    ('dwarf_belt', 'SK_Dwarf_Belt.fbx', 'armor', 'waist', 'Wolf-skull belt and kilt', False,
     {'clo1000000': 'clo1'}),
    ('dwarf_bracelet_1', 'SK_Dwarf_Bracelet1.fbx', 'armor', 'shoulders', 'Upper-arm rings', False,
     {'bracelet2000000': 'bracelet'}),
    ('dwarf_bracelet_2', 'SK_Dwarf_Bracelet2.fbx', 'armor', 'hands', 'Wrist bracers', False,
     {'bracelet2000000': 'bracelet'}),
    ('dwarf_bag', 'SK_Dwarf_Bag.fbx', 'armor', 'back', 'Hip pouch', False,
     {'clo_2_new': 'clo2'}),
    ('dwarf_fabric', 'SK_Dwarf_fabric.fbx', 'armor', 'chest', 'Tabard cloth', False,
     {'clo3_new': 'clo2'}),
]


def set_material(mat, rgb, rough, metal):
    mat.use_nodes = True
    bsdf = None
    for n in mat.node_tree.nodes:
        if n.type == 'BSDF_PRINCIPLED':
            bsdf = n
            break
    if bsdf is None:
        return
    bsdf.inputs['Base Color'].default_value = (rgb[0], rgb[1], rgb[2], 1.0)
    bsdf.inputs['Roughness'].default_value = rough
    bsdf.inputs['Metallic'].default_value = metal


def load_texture(name, non_color=False):
    cached = bpy.data.images.get(name)
    if cached is not None:
        return cached
    path = None
    for ext in ('.png', '.jpg'):
        cand = os.path.join(TEX_DIR, name + ext)
        if os.path.isfile(cand):
            path = cand
            break
    if path is None:
        print('TEXTURE MISSING', name)
        return None
    img = bpy.data.images.load(path)
    img.name = name
    img.colorspace_settings.name = 'Non-Color' if non_color else 'sRGB'
    return img


def set_textured_material(mat, base, normal=None, orm=None, rough=0.6, metal=0.0, alpha_mask=False):
    """PBR node tree: albedo/optional normal map/optional ORM (R=occ, G=rough, B=metal).
    alpha_mask wires image alpha through a Round math node so the glTF exporter
    emits alphaMode MASK with cutoff 0.5 (hair/brow/lash cards)."""
    mat.use_nodes = True
    nt = mat.node_tree
    nt.nodes.clear()
    out = nt.nodes.new('ShaderNodeOutputMaterial')
    bsdf = nt.nodes.new('ShaderNodeBsdfPrincipled')
    nt.links.new(bsdf.outputs['BSDF'], out.inputs['Surface'])
    bsdf.inputs['Roughness'].default_value = rough
    bsdf.inputs['Metallic'].default_value = metal
    img = load_texture(base)
    if img is not None:
        tex = nt.nodes.new('ShaderNodeTexImage')
        tex.image = img
        nt.links.new(tex.outputs['Color'], bsdf.inputs['Base Color'])
        if alpha_mask:
            rnd = nt.nodes.new('ShaderNodeMath')
            rnd.operation = 'ROUND'
            nt.links.new(tex.outputs['Alpha'], rnd.inputs[0])
            nt.links.new(rnd.outputs[0], bsdf.inputs['Alpha'])
    if normal:
        nimg = load_texture(normal, non_color=True)
        if nimg is not None:
            ntex = nt.nodes.new('ShaderNodeTexImage')
            ntex.image = nimg
            nmap = nt.nodes.new('ShaderNodeNormalMap')
            nmap.inputs['Strength'].default_value = 1.0
            nt.links.new(ntex.outputs['Color'], nmap.inputs['Color'])
            nt.links.new(nmap.outputs['Normal'], bsdf.inputs['Normal'])
    if orm:
        oimg = load_texture(orm, non_color=True)
        if oimg is not None:
            otex = nt.nodes.new('ShaderNodeTexImage')
            otex.image = oimg
            sep = nt.nodes.new('ShaderNodeSeparateColor')
            nt.links.new(otex.outputs['Color'], sep.inputs['Color'])
            nt.links.new(sep.outputs['Green'], bsdf.inputs['Roughness'])
            nt.links.new(sep.outputs['Blue'], bsdf.inputs['Metallic'])


def apply_body_material(mat, key):
    if key == 'lambert4':
        set_textured_material(mat, 'dwarf_face_basecolor', 'dwarf_face_normal', rough=0.68)
    elif key == 'lambert5':
        set_textured_material(mat, 'dwarf_body_basecolor', 'dwarf_body_normal', 'dwarf_body_orm')
    elif key == 'lambert6':
        set_textured_material(mat, 'dwarf_teeth_basecolor', 'dwarf_teeth_normal', rough=0.32)
    elif key == 'lambert7':
        set_textured_material(mat, 'dwarf_lash_albedo', rough=0.60, alpha_mask=True)
    elif key == 'lambert8':
        set_textured_material(mat, 'dwarf_brows_albedo', rough=0.65, alpha_mask=True)
    elif key == 'lambert9':
        set_textured_material(mat, 'dwarf_hair_albedo', rough=0.72, alpha_mask=True)
    elif key == 'eyes':
        set_textured_material(mat, 'dwarf_eye_sclera', rough=0.08)
    else:
        set_material(mat, SKIN[0], SKIN[1], SKIN[2])


def apply_cloth_material(mat, texset):
    names = CLOTH_TEXTURES.get(texset)
    if names is None:
        set_material(mat, (0.35, 0.27, 0.20), 0.85, 0.0)
        return
    set_textured_material(mat, names[0], names[1], names[2])


def join_meshes(active=None):
    meshes = [o for o in bpy.data.objects if o.type == 'MESH']
    bpy.ops.object.select_all(action='DESELECT')
    if active is None:
        active = meshes[0]
    for o in meshes:
        o.select_set(True)
    bpy.context.view_layer.objects.active = active
    if len(meshes) > 1:
        bpy.ops.object.join()
    joined = bpy.context.view_layer.objects.active
    if joined.data.shape_keys:
        joined.shape_key_clear()
    return joined


def bake_world_identity(objects=None):
    bpy.context.view_layer.update()
    for o in list(bpy.data.objects if objects is None else objects):
        if o.type not in ('MESH', 'ARMATURE'):
            continue
        M = o.matrix_world.copy()
        o.data.transform(M)
        o.matrix_basis = Matrix.Identity(4)
        o.parent = None
    bpy.context.view_layer.update()


def rotate_data_x(objects, deg):
    R = Matrix.Rotation(math.radians(deg), 4, 'X')
    for o in objects:
        if o.type in ('MESH', 'ARMATURE'):
            o.data.transform(R)


def apply_world_transform(T, objects=None):
    for o in list(bpy.data.objects if objects is None else objects):
        if o.type in ('MESH', 'ARMATURE'):
            o.data.transform(T)


def mesh_bounds(objects):
    lo = [1e9, 1e9, 1e9]
    hi = [-1e9, -1e9, -1e9]
    for o in objects:
        if o.type != 'MESH':
            continue
        for v in o.data.vertices:
            for k in range(3):
                lo[k] = min(lo[k], v.co[k])
                hi[k] = max(hi[k], v.co[k])
    return lo, hi


def import_fbx_fresh(name):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.fbx(filepath=os.path.join(SRC_DIR, name))
    bake_world_identity()
    rotate_data_x(list(bpy.data.objects), 180.0)


def import_fbx_into_scene(name, T):
    """Add an FBX to the current scene and bake it into the shared frame."""
    before = set(bpy.data.objects)
    bpy.ops.import_scene.fbx(filepath=os.path.join(SRC_DIR, name))
    new = [o for o in bpy.data.objects if o not in before]
    bake_world_identity(new)
    rotate_data_x(new, 180.0)
    apply_world_transform(T, new)
    return new


def export_glb(path, animations=False, use_selection=False):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    bpy.ops.export_scene.gltf(
        filepath=path,
        export_format='GLB',
        use_selection=use_selection,
        export_animations=animations,
        export_animation_mode='ACTIONS',
        export_skins=True,
        export_materials='EXPORT',
        export_image_format='AUTO',
        export_jpeg_quality=92,
        export_yup=False,
    )
    print('EXPORTED', path, os.path.getsize(path))


def write_meta(path, extra):
    meta = {
        'colliderType': 'capsule',
        'mass': 85.0,
        'friction': 0.6,
        'restitution': 0.02,
        'destructible': False,
        'snapGridMeters': 0.5,
        'supportTag': 'character',
        'breakStageAssetId': '',
        'maxTriangles': 600000,
        'rigged': True,
        'proceduralHumanoid': True,
        'animIdle': '',
        'animWalk': '',
        'animRun': '',
        'animEat': '',
        'animLibrary': False,
        'material': {'porosity': 0.15, 'pomScaleOverride': -1.0, 'isFoliageOrFabric': False},
    }
    meta.update(extra)
    with open(path, 'w', encoding='utf-8') as f:
        json.dump(meta, f, indent=2)
        f.write('\n')


def setup_dwarf_eyes(joined):
    """Real UE eyeball map (sclera + iris + pupil) with planar UVs on the eye lens."""
    me = joined.data
    eye_slots = [i for i, m in enumerate(me.materials)
                 if m is not None and m.name.split('.')[0] == 'eyes']
    if not eye_slots:
        print('EYES: no eyes material slot, skipped')
        return
    eye_polys = [p for p in me.polygons if p.material_index in eye_slots]
    if not eye_polys:
        print('EYES: eyes material has no polygons, skipped')
        return
    eye_verts = set()
    for p in eye_polys:
        for vi in p.vertices:
            eye_verts.add(vi)
    lverts = [me.vertices[i].co for i in eye_verts if me.vertices[i].co.x < 0.0]
    rverts = [me.vertices[i].co for i in eye_verts if me.vertices[i].co.x >= 0.0]
    if not lverts or not rverts:
        print('EYES: could not split eyes by side')
        return

    def eye_frame(vs):
        cx = 0.5 * (min(v.x for v in vs) + max(v.x for v in vs))
        cy = 0.5 * (min(v.y for v in vs) + max(v.y for v in vs))
        rad = 0.5 * max(max(v.x for v in vs) - min(v.x for v in vs),
                        max(v.y for v in vs) - min(v.y for v in vs))
        return cx, cy, max(rad, 1e-4)

    lc = eye_frame(lverts)
    rc = eye_frame(rverts)
    if not me.uv_layers:
        me.uv_layers.new(name='DiffuseUV')
    for p in eye_polys:
        cx, cy, rad = lc if p.center.x < 0.0 else rc
        for li in p.loop_indices:
            co = me.vertices[me.loops[li].vertex_index].co
            u = EYE_UV_CENTER[0] + (co.x - cx) / rad * EYE_UV_RADIUS[0]
            v = EYE_UV_CENTER[1] + (co.y - cy) / rad * EYE_UV_RADIUS[1]
            for layer in me.uv_layers:
                layer.data[li].uv = (u, v)
    mat = me.materials[eye_polys[0].material_index]
    apply_body_material(mat, 'eyes')
    print('EYES: real UE eyeball map (sclera+iris) polys=%d R_L=%.4f R_R=%.4f' % (
        len(eye_polys), lc[2], rc[2]))


def eye_socket_frames(body_obj):
    """BBox centre + radius of the dwarf's own left/right eyeballs (material 'eyeballs_remove')."""
    me = body_obj.data
    eye_slots = [i for i, m in enumerate(me.materials)
                 if m is not None and m.name.split('.')[0] == 'eyeballs_remove']
    verts = set()
    for p in me.polygons:
        if p.material_index in eye_slots:
            for vi in p.vertices:
                verts.add(vi)
    left = [me.vertices[i].co for i in verts if me.vertices[i].co.x < 0.0]
    right = [me.vertices[i].co for i in verts if me.vertices[i].co.x >= 0.0]

    def frame(vs):
        cx = 0.5 * (min(v.x for v in vs) + max(v.x for v in vs))
        cy = 0.5 * (min(v.y for v in vs) + max(v.y for v in vs))
        cz = 0.5 * (min(v.z for v in vs) + max(v.z for v in vs))
        rad = 0.5 * max(max(v.x for v in vs) - min(v.x for v in vs),
                        max(v.y for v in vs) - min(v.y for v in vs))
        return (cx, cy, cz, max(rad, 1e-4))

    return frame(left), frame(right)


def add_downloaded_eyes(body_obj, sockets):
    """Fit the downloaded Chapaev eye pair (eye_iris.obj) into the dwarf's own
    eye sockets and join it into the body, skinned 100% to the head bone."""
    path = os.path.join(EYES_DIR, 'eye_iris.obj')
    if not os.path.isfile(path):
        print('EYES: WARNING downloaded eye mesh missing:', path)
        return 0
    before = set(bpy.data.objects)
    bpy.ops.wm.obj_import(filepath=path)
    new = [o for o in bpy.data.objects if o not in before and o.type == 'MESH']
    if not new:
        print('EYES: WARNING eye_iris.obj imported no mesh')
        return 0
    eye = new[0]
    # Keep the raw OBJ coordinates (x width, y up, z front = the dwarf's exported
    # frame); drop the importer's axis-conversion object rotation.
    eye.matrix_basis = Matrix.Identity(4)
    bpy.context.view_layer.update()
    me = eye.data
    lverts = [v.co for v in me.vertices if v.co.x < 0.0]
    rverts = [v.co for v in me.vertices if v.co.x >= 0.0]
    if not lverts or not rverts:
        print('EYES: WARNING downloaded pair has one component only')
        return 0

    def frame(vs):
        cx = 0.5 * (min(v.x for v in vs) + max(v.x for v in vs))
        cy = 0.5 * (min(v.y for v in vs) + max(v.y for v in vs))
        cz = 0.5 * (min(v.z for v in vs) + max(v.z for v in vs))
        rad = 0.5 * max(max(v.x for v in vs) - min(v.x for v in vs),
                        max(v.y for v in vs) - min(v.y for v in vs))
        return (cx, cy, cz, max(rad, 1e-4))

    src_l, src_r = frame(lverts), frame(rverts)
    dst_l, dst_r = sockets
    for v in me.vertices:
        src = src_l if v.co.x < 0.0 else src_r
        dst = dst_l if v.co.x < 0.0 else dst_r
        k = dst[3] / src[3]
        v.co.x = dst[0] + (v.co.x - src[0]) * k
        v.co.y = dst[1] + (v.co.y - src[1]) * k
        v.co.z = dst[2] + (v.co.z - src[2]) * k
    # Fit the UVs with the same planar disc mapping as the eye-surface texture.
    for l in me.uv_layers:
        l.name = 'DiffuseUV'
    if not me.uv_layers:
        me.uv_layers.new(name='DiffuseUV')

    fl = [v.co.copy() for v in me.vertices if v.co.x < 0.0]
    fr = [v.co.copy() for v in me.vertices if v.co.x >= 0.0]
    frame_l, frame_r = frame(fl), frame(fr)
    for poly in me.polygons:
        cx, cy, cz, rad = frame_l if poly.center.x < 0.0 else frame_r
        for li in poly.loop_indices:
            co = me.vertices[me.loops[li].vertex_index].co
            uv = (EYE_UV_CENTER[0] + (co.x - cx) / rad * EYE_UV_RADIUS[0],
                  EYE_UV_CENTER[1] + (co.y - cy) / rad * EYE_UV_RADIUS[1])
            for layer in me.uv_layers:
                layer.data[li].uv = uv
    # The fitted pair shares the body's 'eyes' material (real UE eyeball map).
    eye_mat = bpy.data.materials.get('eyes')
    if eye_mat is None:
        eye_mat = me.materials[0]
        eye_mat.name = 'eyes'
    for i in range(len(me.materials)):
        me.materials[i] = eye_mat
    vg = eye.vertex_groups.new(name='head')
    vg.add(list(range(len(me.vertices))), 1.0, 'REPLACE')
    tris = sum(len(p.vertices) - 2 for p in me.polygons)
    bpy.ops.object.select_all(action='DESELECT')
    eye.select_set(True)
    body_obj.select_set(True)
    bpy.context.view_layer.objects.active = body_obj
    bpy.ops.object.join()
    print('EYES: downloaded pair fitted sockets L=(%.3f %.3f %.3f r=%.4f) '
          'R=(%.3f %.3f %.3f r=%.4f) tris=%d head_weight=1.0' % (
              dst_l[0], dst_l[1], dst_l[2], dst_l[3],
              dst_r[0], dst_r[1], dst_r[2], dst_r[3], tris))
    return tris


def keep_faces_by_material(obj, mat_name, keep):
    """Delete every face whose material is / is not `mat_name`."""
    me = obj.data
    idx = -1
    for i, m in enumerate(me.materials):
        if m is not None and m.name.split('.')[0] == mat_name:
            idx = i
            break
    if idx < 0:
        return 0
    bm = bmesh.new()
    bm.from_mesh(me)
    faces = [f for f in bm.faces if (f.material_index == idx) != keep]
    count = len(faces)
    bmesh.ops.delete(bm, geom=faces, context='FACES')
    loose = [v for v in bm.verts if not v.link_faces]
    bmesh.ops.delete(bm, geom=loose, context='VERTS')
    bm.to_mesh(me)
    bm.free()
    me.update()
    return count


def do_body():
    """High-poly body (beard sculpt split out): returns the shared transform T."""
    import_fbx_fresh('SK_Dwarf_Body.fbx')
    # The sculpt's skin carries its UVs in a layer named 'map1' while the eye
    # meshes use 'DiffuseUV'. Unify the names BEFORE joining so Blender merges
    # them into one UV set; otherwise the join keeps two layers and the
    # degenerate 'DiffuseUV' (0,1) placeholder lands in TEXCOORD_0, which is the
    # only UV channel the engine reads -> flat single-texel skin and ORM.
    for o in bpy.data.objects:
        if o.type == 'MESH':
            for layer in o.data.uv_layers:
                if layer.name != 'DiffuseUV':
                    layer.name = 'DiffuseUV'
    # High-poly eye layers: 40000 = eyeball spheres (replaced by the downloaded
    # eye pair), 30000 = the visible almond eye-surface lens (gets the eye map),
    # 10000/20000 = inner rim layers. lambert6 = teeth, lambert8 = eyebrows.
    for m in bpy.data.materials:
        key = m.name.split('.')[0]
        if key == '40000':
            m.name = 'eyeballs_remove'
        elif key == '30000':
            m.name = 'eyes'
    joined = join_meshes()
    joined.name = 'dwarf'
    lo, hi = mesh_bounds([joined])
    s = TARGET_HEIGHT / (hi[1] - lo[1])
    cx = 0.5 * (lo[0] + hi[0])
    cz = 0.5 * (lo[2] + hi[2])
    T = (Matrix.Translation((-cx * s, -lo[1] * s, -cz * s)) @ Matrix.Scale(s, 4))
    apply_world_transform(T)
    lo2, hi2 = mesh_bounds([joined])
    print('BODY normalise scale=%.5f bounds y=%.3f..%.3f x=%.3f..%.3f z=%.3f..%.3f' % (
        s, lo2[1], hi2[1], lo2[0], hi2[0], lo2[2], hi2[2]))
    for m in bpy.data.materials:
        key = m.name.split('.')[0]
        apply_body_material(m, key)
    # Eyes: texture the visible eye-surface lens (material 'eyes' = former 30000),
    # remove the dwarf's own buried 40000 eyeball spheres and fit the downloaded
    # eye pair (D:/ASSETS/dwarf/eyes/eye_iris.obj) into the same sockets.
    setup_dwarf_eyes(joined)
    sockets = eye_socket_frames(joined)
    removed_eyes = keep_faces_by_material(joined, 'eyeballs_remove', False)
    eye_tris = add_downloaded_eyes(joined, sockets)
    print('EYES: dwarf eyeball spheres removed polys=%d, downloaded pair tris=%d' % (
        removed_eyes, eye_tris))
    for o in bpy.data.objects:
        if o.type == 'ARMATURE':
            o.name = 'dwarf_rig'
    # Split the sculpted beard (material lambert9) out of the body into its own
    # object; it is merged with the Hair.fbx shell for the dwarf_hair part.
    beard = joined.copy()
    beard.data = joined.data.copy()
    bpy.context.collection.objects.link(beard)
    kept = keep_faces_by_material(beard, 'lambert9', True)
    removed = keep_faces_by_material(joined, 'lambert9', False)
    print('BEARD sculpt split: kept=%d polys on hair part, removed=%d polys from body' % (
        len(beard.data.polygons), removed))
    # Record the exported body surface so garment parts can be fitted against
    # the fat sculpt (the trousers came from the thinner low-poly body).
    global BODY_SURFACE
    me = joined.data
    BODY_SURFACE = ([v.co.copy() for v in me.vertices],
                    [tuple(p.vertices) for p in me.polygons])
    # Export only the body mesh + its armature (the beard copy stays in the scene
    # for do_hair, which merges it with the Hair.fbx shell).
    bpy.ops.object.select_all(action='DESELECT')
    joined.select_set(True)
    for o in bpy.data.objects:
        if o.type == 'ARMATURE':
            o.select_set(True)
    bpy.context.view_layer.objects.active = joined
    out_dir = os.path.join(OUT_ROOT, 'dwarf')
    export_glb(os.path.join(out_dir, 'dwarf.glb'), animations=False, use_selection=True)
    write_meta(os.path.join(out_dir, 'dwarf.meta.json'), {'character': 'dwarf'})
    return joined, beard, T


def do_warpaint(body_obj, T):
    """War paint shell part: head faces (lambert4) inside the FacePaint_Mask1
    eye-band, pushed 2.2 mm outward along vertex normals and textured with the
    UE war-paint face map. Toggled as the 'paint' character creation option."""
    shell = body_obj.copy()
    shell.data = body_obj.data.copy()
    bpy.context.collection.objects.link(shell)
    shell.name = 'dwarf_warpaint'
    shell.data.name = 'dwarf_warpaint'
    me = shell.data
    face_idx = -1
    for i, m in enumerate(me.materials):
        if m is not None and m.name.split('.')[0] == 'lambert4':
            face_idx = i
            break
    if face_idx < 0:
        bpy.data.objects.remove(shell, do_unlink=True)
        print('WARPAINT: no lambert4 material, skipped')
        return 0
    mask_img = load_texture('dwarf_face_paint_mask', non_color=True)
    if mask_img is None:
        bpy.data.objects.remove(shell, do_unlink=True)
        print('WARPAINT: mask texture missing, skipped')
        return 0
    mw, mh = mask_img.size
    ch = mask_img.channels
    pix = np.empty(mw * mh * ch, dtype=np.float32)
    mask_img.pixels.foreach_get(pix)
    pix = pix.reshape(mh, mw, ch)

    def mask_at(u, v):
        if u < 0.0 or u > 1.0 or v < 0.0 or v > 1.0:
            return 0.0
        x = min(mw - 1, max(0, int(u * (mw - 1))))
        y = min(mh - 1, max(0, int(v * (mh - 1))))
        return float(pix[y, x, 0])

    bm = bmesh.new()
    bm.from_mesh(me)
    bm.verts.index_update()
    uv_lays = list(bm.loops.layers.uv.values())
    best_lay = None
    best_hits = -1
    for lay in uv_lays:
        hits = 0
        for f in bm.faces:
            if f.material_index != face_idx:
                continue
            u = sum(l[lay].uv.x for l in f.loops) / float(len(f.loops))
            v = sum(l[lay].uv.y for l in f.loops) / float(len(f.loops))
            if mask_at(u, v) >= 0.35:
                hits += 1
        print('WARPAINT: uv layer %s hits=%d' % (lay.name, hits))
        if hits > best_hits:
            best_hits = hits
            best_lay = lay
    uv_lay = best_lay
    if uv_lay is None:
        bm.free()
        bpy.data.objects.remove(shell, do_unlink=True)
        return 0
    uv_name = uv_lay.name
    kill = []
    for f in bm.faces:
        if f.material_index != face_idx:
            kill.append(f)
            continue
        u = sum(l[uv_lay].uv.x for l in f.loops) / float(len(f.loops))
        v = sum(l[uv_lay].uv.y for l in f.loops) / float(len(f.loops))
        if mask_at(u, v) < 0.35:
            kill.append(f)
    bmesh.ops.delete(bm, geom=kill, context='FACES')
    loose = [v for v in bm.verts if not v.link_faces]
    bmesh.ops.delete(bm, geom=loose, context='VERTS')
    bm.normal_update()
    pushed = 0
    for v in bm.verts:
        if not v.link_faces:
            continue
        n = v.normal
        ln = (n.x * n.x + n.y * n.y + n.z * n.z) ** 0.5
        if ln > 1e-9:
            k = 0.0022 / ln
            v.co.x += n.x * k
            v.co.y += n.y * k
            v.co.z += n.z * k
            pushed += 1
    print('WARPAINT: pushed %d verts 2.2 mm along vertex normals' % pushed)
    bm.to_mesh(me)
    bm.free()
    me.update()
    # Export the mask layer as TEXCOORD_0 so the engine samples the war-paint UVs.
    if uv_name in me.uv_layers:
        me.uv_layers.active = me.uv_layers[uv_name]
        for layer in me.uv_layers:
            layer.active_render = (layer.name == uv_name)
    paint = bpy.data.materials.new('warpaint_face')
    set_textured_material(paint, 'dwarf_face_paint_basecolor', 'dwarf_face_normal', rough=0.68)
    me.materials.clear()
    me.materials.append(paint)
    for p in me.polygons:
        p.material_index = 0
    tris = sum(len(p.vertices) - 2 for p in me.polygons)
    lo, hi = mesh_bounds([shell])
    print('PART dwarf_warpaint tris=%d bounds y=%.3f..%.3f x=%.3f..%.3f z=%.3f..%.3f' % (
        tris, lo[1], hi[1], lo[0], hi[0], lo[2], hi[2]))
    out_dir = os.path.join(OUT_ROOT, 'dwarf_warpaint')
    bpy.ops.object.select_all(action='DESELECT')
    shell.select_set(True)
    for o in bpy.data.objects:
        if o.type == 'ARMATURE':
            o.select_set(True)
    bpy.context.view_layer.objects.active = shell
    export_glb(os.path.join(out_dir, 'dwarf_warpaint.glb'), animations=False, use_selection=True)
    part_meta('dwarf_warpaint', 'paint', '', 'Red war paint (eyes band)', False, tris)
    bpy.data.objects.remove(shell, do_unlink=True)
    return tris


def do_hair(body_obj, beard_obj, T):
    """dwarf_hair = beard sculpt (from the body) + Hair.fbx shell (beard + long hair)."""
    new = import_fbx_into_scene('SK_Dwarf_Hair.fbx', T)
    # Drop the extra armature(s); the hair mesh binds to the body's dwarf_rig.
    for o in list(new):
        if o.type == 'ARMATURE':
            bpy.data.objects.remove(o, do_unlink=True)
            new.remove(o)
    # Remove the body from the scene so the export only contains the hair part.
    for o in bpy.data.objects:
        if o.type == 'MESH' and o != beard_obj:
            o.select_set(False)
    body_objs = [o for o in bpy.data.objects if o.type == 'ARMATURE']
    # (body meshes were already exported; delete them before exporting hair)
    if body_obj is not None and body_obj.name in bpy.data.objects:
        bpy.data.objects.remove(body_obj, do_unlink=True)
    hair_meshes = [o for o in new if o.type == 'MESH']
    joined = join_meshes(active=beard_obj)
    joined.name = 'dwarf_hair'
    joined.data.name = 'dwarf_hair'
    # Make sure the hair mesh follows the body's armature (same 71-bone rig).
    for m in joined.modifiers:
        if m.type == 'ARMATURE' and body_objs:
            m.object = body_objs[0]
    for m in bpy.data.materials:
        key = m.name.split('.')[0]
        if key in ('2000', 'lambert9'):
            set_textured_material(m, 'dwarf_hair_albedo', rough=0.72, alpha_mask=True)
        else:
            set_material(m, SKIN[0], SKIN[1], SKIN[2])
    lo, hi = mesh_bounds([joined])
    tris = sum(len(p.vertices) - 2 for p in joined.data.polygons)
    print('PART dwarf_hair tris=%d (meshes joined=%d) bounds y=%.3f..%.3f x=%.3f..%.3f z=%.3f..%.3f' % (
        tris, len(hair_meshes) + 1, lo[1], hi[1], lo[0], hi[0], lo[2], hi[2]))
    out_dir = os.path.join(OUT_ROOT, 'dwarf_hair')
    bpy.ops.object.select_all(action='DESELECT')
    joined.select_set(True)
    for o in bpy.data.objects:
        if o.type == 'ARMATURE':
            o.select_set(True)
    bpy.context.view_layer.objects.active = joined
    export_glb(os.path.join(out_dir, 'dwarf_hair.glb'), animations=False, use_selection=True)
    return tris


def fit_cloth_to_body(obj, y_lo, margin=0.014, ramp=0.07, max_push=0.06, passes=4):
    """Push garment vertices that sit inside (or too close to) the sculpted body
    out along the nearest body normal, so hip/belly skin cannot poke through the
    garment. Weight ramps from 0 at y_lo to full margin at y_lo + ramp."""
    if BODY_SURFACE is None:
        return 0
    verts, polys = BODY_SURFACE
    bvh = BVHTree.FromPolygons(verts, polys, all_triangles=False)
    me = obj.data
    moved = set()
    for _ in range(passes):
        step = 0
        for v in me.vertices:
            if v.co.y < y_lo:
                continue
            w = min(1.0, (v.co.y - y_lo) / ramp)
            loc, nrm, idx, dist = bvh.find_nearest(v.co, 0.20)
            if loc is None:
                continue
            signed = (v.co - loc).dot(nrm)
            need = margin * w
            if signed < need:
                v.co += nrm * min(need - signed, max_push)
                moved.add(v.index)
                step += 1
        me.update()
        if step == 0:
            break
    if moved:
        bm = bmesh.new()
        bm.from_mesh(me)
        bm.verts.ensure_lookup_table()
        vs = [bm.verts[i] for i in sorted(moved) if i < len(bm.verts)]
        bmesh.ops.smooth_vert(bm, verts=vs, factor=0.35, use_axis_x=True, use_axis_y=True,
                              use_axis_z=True)
        bm.to_mesh(me)
        bm.free()
        me.update()
        for v in me.vertices:
            if v.index not in moved:
                continue
            w = min(1.0, max(0.0, (v.co.y - y_lo) / ramp))
            loc, nrm, idx, dist = bvh.find_nearest(v.co, 0.20)
            if loc is None:
                continue
            signed = (v.co - loc).dot(nrm)
            if signed < margin * w:
                v.co += nrm * min(margin * w - signed, max_push)
        me.update()
    return len(moved)


def do_part(name, fbx, palette, T):
    import_fbx_fresh(fbx)
    apply_world_transform(T)
    joined = join_meshes()
    joined.name = name
    joined.data.name = name
    if name == 'dwarf_pants':
        moved = fit_cloth_to_body(joined, 0.58, margin=0.014, ramp=0.07)
        print('FIT %s: waist margin 14 mm, pushed %d verts out of the body' % (name, moved))
    for m in bpy.data.materials:
        key = m.name.split('.')[0]
        apply_cloth_material(m, palette.get(key))
    for o in bpy.data.objects:
        if o.type == 'ARMATURE':
            o.name = 'dwarf_rig'
    lo, hi = mesh_bounds([joined])
    tris = sum(len(p.vertices) - 2 for p in joined.data.polygons)
    print('PART %s tris=%d bounds y=%.3f..%.3f x=%.3f..%.3f z=%.3f..%.3f' % (
        name, tris, lo[1], hi[1], lo[0], hi[0], lo[2], hi[2]))
    out_dir = os.path.join(OUT_ROOT, name)
    export_glb(os.path.join(out_dir, name + '.glb'), animations=False)
    return tris


def part_meta(name, category, slot, label, default_on, tris):
    write_meta(os.path.join(OUT_ROOT, name, name + '.meta.json'), {
        'supportTag': 'character_part',
        'mass': 0.5,
        'character': 'dwarf',
        'partCategory': category,
        'equipSlot': slot,
        'itemId': name,
        'displayName': label,
        'defaultEquipped': default_on,
        'triangles': tris,
    })


def main():
    body, beard, T = do_body()
    do_warpaint(body, T)
    hair_tris = do_hair(body, beard, T)
    part_meta('dwarf_hair', 'hair', 'head', 'Beard + long hair', True, hair_tris)
    for name, fbx, category, slot, label, default_on, palette in PARTS:
        tris = do_part(name, fbx, palette, T)
        part_meta(name, category, slot, label, default_on, tris)
    print('DONE dwarf parts exported under', OUT_ROOT)


main()
