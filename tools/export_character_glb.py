"""Export high-quality character models for the character selector.

Usage:
  blender --background --factory-startup --python tools/export_character_glb.py -- dwarf
  blender --background --factory-startup --python tools/export_character_glb.py -- stalker

Sources (D:/ASSETS/dwarf/):
  SK_Dwarf_Low.fbx  - 71-bone UE-style humanoid rig, body/cloaks/hair/eyes/teeth, no textures
  (modular part export lives in tools/export_dwarf_parts.py)
  Iron-Stalker.fbx  - 297-bone creature rig, 9 clips (Idle/Walk/Run/Attack/Slash/Hit/Death/Turn),
                      4K PBR texture sets

Outputs:
  assets_src/rigged/dwarf/dwarf.glb
  assets_src/rigged/iron_stalker/iron_stalker.glb
"""
import os
import sys

import bpy
from mathutils import Matrix

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
argv = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else []
kind = argv[0] if argv else 'dwarf'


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


def join_meshes(active_name=None):
    meshes = [o for o in bpy.data.objects if o.type == 'MESH']
    bpy.ops.object.select_all(action='DESELECT')
    active = None
    for o in meshes:
        if active_name is not None and o.name == active_name:
            active = o
    if active is None:
        active = meshes[0]
    for o in meshes:
        o.select_set(True)
    bpy.context.view_layer.objects.active = active
    if len(meshes) > 1:
        bpy.ops.object.join()
    joined = bpy.context.view_layer.objects.active
    return joined


def bake_world_identity():
    """Bake every object's world transform into its mesh/armature data so all
    nodes sit at identity (the engine rig importer ignores root rotations)."""
    bpy.context.view_layer.update()
    for o in list(bpy.data.objects):
        if o.type not in ('MESH', 'ARMATURE'):
            continue
        M = o.matrix_world.copy()
        o.data.transform(M)
        o.matrix_basis = Matrix.Identity(4)
        o.parent = None
    bpy.context.view_layer.update()


def rotate_data_x(deg):
    import math
    R = Matrix.Rotation(math.radians(deg), 4, 'X')
    for o in list(bpy.data.objects):
        if o.type in ('MESH', 'ARMATURE'):
            o.data.transform(R)


def rotate_data_y_up():
    """Rotate Z-up data to Y-up (x, y, z) -> (x, z, -y); exported with yup off."""
    import math
    R = Matrix.Rotation(math.radians(-90.0), 4, 'X')
    for o in list(bpy.data.objects):
        if o.type in ('MESH', 'ARMATURE'):
            o.data.transform(R)


def normalize_height(target_height):
    """Uniformly scale mesh + armature data so total Y height = target and feet at y=0."""
    meshes = [o for o in bpy.data.objects if o.type == 'MESH']
    arms = [o for o in bpy.data.objects if o.type == 'ARMATURE']
    lo = 1e9
    hi = -1e9
    for o in meshes:
        for v in o.data.vertices:
            y = v.co.y
            lo = min(lo, y)
            hi = max(hi, y)
    if hi - lo < 1e-6:
        return
    s = target_height / (hi - lo)
    T = Matrix.Translation((0.0, -lo * s, 0.0)) @ Matrix.Scale(s, 4)
    for o in meshes:
        o.data.transform(T)
    for o in arms:
        o.data.transform(T)
    print('NORMALIZED height', round(hi - lo, 3), '->', target_height, 'scale', round(s, 4))


def export_glb(path, animations):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    bpy.ops.export_scene.gltf(
        filepath=path,
        export_format='GLB',
        use_selection=False,
        export_animations=animations,
        export_animation_mode='ACTIONS',
        export_skins=True,
        export_materials='EXPORT',
        export_image_format='AUTO',
        export_yup=False,
    )
    print('EXPORTED', path, os.path.getsize(path))


def paint_dwarf_eyes(joined):
    """Give the dwarf real eyes: ivory sclera, coloured iris disc, dark pupil.

    The source FBX has no textures and its single 'eyes' material was painted
    near-black, so the face read as empty sockets. The eyeballs are split by
    polygon position around each eye's forward (+Z) pole.
    """
    me = joined.data
    eye_slot = -1
    for i, m in enumerate(me.materials):
        if m is not None and m.name.split('.')[0] == 'eyes':
            eye_slot = i
    if eye_slot < 0:
        print('EYES: no eyes material slot, skipped')
        return
    # Eye material: warm ivory sclera, glossy but not chrome.
    sclera = me.materials[eye_slot]
    set_material(sclera, (0.90, 0.87, 0.82), 0.22, 0.0)
    iris = bpy.data.materials.new('iris')
    set_material(iris, (0.16, 0.34, 0.55), 0.12, 0.0)
    pupil = bpy.data.materials.new('pupil')
    set_material(pupil, (0.015, 0.015, 0.02), 0.08, 0.0)
    me.materials.append(iris)
    iris_slot = len(me.materials) - 1
    me.materials.append(pupil)
    pupil_slot = len(me.materials) - 1
    eye_polys = [p for p in me.polygons if p.material_index == eye_slot]
    left = [v for v in me.vertices if v.co.x < 0.0]
    right = [v for v in me.vertices if v.co.x >= 0.0]
    # Only vertices that actually belong to eye polygons matter.
    eye_vert_idx = set()
    for p in eye_polys:
        for vi in p.vertices:
            eye_vert_idx.add(vi)
    lverts = [me.vertices[i].co for i in eye_vert_idx if me.vertices[i].co.x < 0.0]
    rverts = [me.vertices[i].co for i in eye_vert_idx if me.vertices[i].co.x >= 0.0]
    if not lverts or not rverts:
        print('EYES: could not split eyes by side')
        return

    def centre(vs):
        c = vs[0].copy()
        for v in vs[1:]:
            c += v
        return c / float(len(vs))

    lc, rc = centre(lverts), centre(rverts)
    # Eyeball half width from the actual geometry (max distance from the side centre).
    lw = max(((v.x - lc.x) ** 2 + (v.y - lc.y) ** 2) ** 0.5 for v in lverts)
    rw = max(((v.x - rc.x) ** 2 + (v.y - rc.y) ** 2) ** 0.5 for v in rverts)
    n_iris = n_pupil = 0
    for p in eye_polys:
        c = p.center
        left_side = c.x < 0.0
        cc = lc if left_side else rc
        hw = lw if left_side else rw
        r = ((c.x - cc.x) ** 2 + (c.y - cc.y) ** 2) ** 0.5
        # Front-facing polygons only: before the 180-degree X flip the FBX
        # flatten has the face looking along -Z (eyes sit at negative z).
        if p.normal.z < -0.15:
            if r < hw * 0.30:
                p.material_index = pupil_slot
                n_pupil += 1
            elif r < hw * 0.62:
                p.material_index = iris_slot
                n_iris += 1
    print('EYES: sclera=%d iris=%d pupil=%d halfwidth L=%.4f R=%.4f z=%.3f..%.3f' % (
        len(eye_polys) - n_iris - n_pupil, n_iris, n_pupil, lw, rw,
        min(v.z for v in lverts + rverts), max(v.z for v in lverts + rverts)))


def do_dwarf():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.fbx(filepath='D:/ASSETS/dwarf/SK_Dwarf_Low.fbx')
    bake_world_identity()
    # Untextured source: give every material a plausible PBR value so the rig reads
    # as a painted figurine instead of chrome (FBX default metallic=1 was the bug).
    palette = {
        'body': ((0.56, 0.38, 0.27), 0.72, 0.0),        # skin
        'lambert16': ((0.56, 0.38, 0.27), 0.72, 0.0),   # face skin
        'clo_2_new': ((0.20, 0.23, 0.14), 0.92, 0.0),   # dark olive tunic/robe
        'clo1000000': ((0.26, 0.16, 0.09), 0.80, 0.0),  # brown leather
        'clo3_new': ((0.33, 0.09, 0.07), 0.86, 0.0),    # red cloth/belt
        'hair': ((0.24, 0.13, 0.07), 0.88, 0.0),        # auburn hair/beard
        'eyes': ((0.06, 0.05, 0.04), 0.25, 0.0),
        'eye_lash': ((0.05, 0.04, 0.03), 0.85, 0.0),
        'teeth': ((0.78, 0.74, 0.62), 0.45, 0.0),
    }
    for m in bpy.data.materials:
        key = m.name.split('.')[0]
        rgb, rough, metal = palette.get(key, ((0.45, 0.38, 0.30), 0.85, 0.0))
        set_material(m, rgb, rough, metal)
    joined = join_meshes()
    joined.name = 'dwarf'
    paint_dwarf_eyes(joined)
    for o in bpy.data.objects:
        if o.type == 'ARMATURE':
            o.name = 'dwarf_rig'
    # The FBX flatten leaves this rig Y-up but upside-down (head toward -Y);
    # flip it upright, then scale to metres.
    rotate_data_x(180.0)
    normalize_height(1.60)
    out = os.path.join(ROOT, 'assets_src', 'rigged', 'dwarf', 'dwarf.glb')
    export_glb(out, animations=False)


def do_stalker():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.fbx(filepath='D:/ASSETS/Iron-Stalker.fbx')
    bake_world_identity()
    # Downscale 4K sets to 1K for the game asset.
    for img in bpy.data.images:
        if img.size[0] > 1024:
            img.scale(1024, 1024)
    for act in bpy.data.actions:
        parts = act.name.split('|')
        act.name = parts[-1].strip()
    joined = join_meshes()
    joined.name = 'iron_stalker'
    for o in bpy.data.objects:
        if o.type == 'ARMATURE':
            o.name = 'iron_stalker_rig'
    rotate_data_y_up()
    normalize_height(2.60)
    out = os.path.join(ROOT, 'assets_src', 'rigged', 'iron_stalker', 'iron_stalker.glb')
    export_glb(out, animations=True)


if kind == 'dwarf':
    do_dwarf()
elif kind == 'stalker':
    do_stalker()
else:
    print('unknown kind', kind)
