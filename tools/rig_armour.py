"""Turn a generated model (TRELLIS or any plain GLB) into a rigged, game-ready armour piece.

    blender --background --factory-startup --python tools/rig_armour.py -- \
        --character assets_src/rigged/knight_templar/knight_templar.glb \
        --piece out/gilded_sallet.glb --name knight_gilded_sallet --slot head --item iron_helm

What it does:
  1. places the piece on the character (skip with --placed when it is modelled in place)
  2. makes a light copy and bakes the full model's shape into its normal map, so a million
     triangles of engraving cost forty thousand
  3. gives it the character's skeleton: helms ride rigid on the head bone, everything else
     takes smoothed weights from the body beneath it (at most four bones per vertex)
  4. writes assets_src/rigged/<name>/<name>.glb and <name>.meta.json

  --tris 40000     triangles of the finished piece
  --bake 4096      size of the baked maps (default: from the size of the piece, 0: no bake)
  --detail 2400    texels per metre when the size is chosen for you
  --yaw 180        degrees, when the piece does not face the way the character does
  --size 1.04 --lift 0.01    corrections to the automatic fit
  --bone hand_l    bind the whole piece rigid to one bone, whatever the slot
  --owner NAME     character id, when it is not the file name

Works with Blender 4.2 and later, or with the bpy module (python tools/rig_armour.py ...).
"""
import argparse
import json
import math
import os
import sys

import bpy
import numpy as np
from mathutils import Matrix, Vector
from mathutils.bvhtree import BVHTree

SLOTS = {  # bones a piece covers, matched against lower-case joint names
    'head': ('head',),
    'shoulders': ('clavicle', 'upperarm', 'shoulder'),
    'chest': ('spine', 'clavicle', 'chest'),
    'hands': ('hand', 'thumb', 'index', 'middle', 'ring', 'pinky', 'lowerarm', 'forearm'),
    'legs': ('thigh', 'calf', 'upleg', 'leg'),
    'feet': ('foot', 'ball', 'toe'),
    'waist': ('pelvis', 'hips'),
    'back': ('spine',),
}


def arguments():
    argv = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else sys.argv[1:]
    p = argparse.ArgumentParser(prog='rig_armour')
    p.add_argument('--character', required=True)
    p.add_argument('--piece', required=True)
    p.add_argument('--name', required=True)
    p.add_argument('--slot', required=True, choices=sorted(SLOTS))
    p.add_argument('--item', required=True)
    p.add_argument('--owner', default='')
    p.add_argument('--label', default='')
    p.add_argument('--tris', type=int, default=40000)
    p.add_argument('--bake', type=int, default=-1)
    p.add_argument('--detail', type=float, default=2400)
    p.add_argument('--yaw', type=float, default=0.0)
    p.add_argument('--size', type=float, default=1.0)
    p.add_argument('--lift', type=float, default=0.0)
    p.add_argument('--bone', default='')
    p.add_argument('--placed', action='store_true')
    p.add_argument('--out', default=os.path.join('assets_src', 'rigged'))
    return p.parse_args(argv)


def bring_in(path):
    before = set(bpy.data.objects)
    bpy.ops.import_scene.gltf(filepath=os.path.abspath(path))
    bpy.context.view_layer.update()
    return [o for o in bpy.data.objects if o not in before]


def only(*objects):
    bpy.ops.object.select_all(action='DESELECT')
    for o in objects:
        o.select_set(True)
    bpy.context.view_layer.objects.active = objects[-1]


def to_world(obj):
    """Puts the object's transform into its vertices."""
    m = obj.matrix_world.copy()
    obj.parent = None
    obj.data = obj.data.copy()
    obj.data.transform(m)
    if m.determinant() < 0:
        obj.data.flip_normals()
    obj.matrix_world = Matrix.Identity(4)


def triangles(obj):
    return sum(len(p.vertices) - 2 for p in obj.data.polygons)


def box(points):
    lo = Vector([min(p[k] for p in points) for k in range(3)])
    hi = Vector([max(p[k] for p in points) for k in range(3)])
    return lo, hi


def covered(body, slot):
    """World positions of the body vertices this slot sits on, and the bone that carries most of them."""
    names = SLOTS[slot]
    groups = {g.index: g.name for g in body.vertex_groups if any(n in g.name.lower() for n in names)}
    if slot == 'head':  # not "headband", not hair helpers
        exact = {i: n for i, n in groups.items() if n.lower().split(':')[-1] == 'head'}
        groups = exact or groups
    if not groups:
        raise SystemExit('No bone of the character fits slot "%s". Joints: %s' % (slot, ', '.join(g.name for g in body.vertex_groups)))
    points, share = [], {}
    for v in body.data.vertices:
        w = 0.0
        for g in v.groups:
            if g.group in groups:
                w += g.weight
                share[g.group] = share.get(g.group, 0.0) + g.weight
        if w > 0.5:
            points.append(body.matrix_world @ v.co)
    if len(points) < 8:
        raise SystemExit('The character has no surface at slot "%s"' % slot)
    return points, groups[max(share, key=share.get)]


def place(piece, points, slot, args):
    # Blender's glTF import turns the model's front (+Z) to -Y and its height to +Z.
    piece.data.transform(Matrix.Rotation(math.radians(args.yaw), 4, 'Z'))
    mine = [v.co for v in piece.data.vertices]
    lo, hi = box(mine)
    a, b = box(points)
    if slot == 'head':
        # The skull decides, not the collar or the visor: compare the crowns of both.
        clo, chi = box([p for p in mine if p.z > lo.z + 0.62 * (hi.z - lo.z)])
        slo, shi = box([p for p in points if p.z > a.z + 0.45 * (b.z - a.z)])
        scale = max((shi.x - slo.x) / max(chi.x - clo.x, 1e-5), (shi.y - slo.y) / max(chi.y - clo.y, 1e-5)) * 1.18
        start = Vector(((clo.x + chi.x) / 2, (clo.y + chi.y) / 2, chi.z))
        goal = Vector(((slo.x + shi.x) / 2, (slo.y + shi.y) / 2, shi.z + 0.028))
    else:
        ratio = [(b[k] - a[k]) / max(hi[k] - lo[k], 1e-5) for k in range(3)]
        scale = sorted(ratio)[1] * 1.08
        start, goal = (lo + hi) / 2, (a + b) / 2
    scale *= args.size
    goal.z += args.lift
    piece.data.transform(Matrix.Translation(goal) @ Matrix.Scale(scale, 4) @ Matrix.Translation(-start))
    print('[rig] placed at %.2f %.2f %.2f, scale %.3f' % (goal.x, goal.y, goal.z, scale))


def clear_body(piece, body, slot, gap=0.006, most=0.015):
    """Small corrections outward where the body would show through. Larger misfits are reported:
    bending plate that far leaves dents, placing it by hand does not."""
    names = SLOTS[slot]
    groups = {g.index for g in body.vertex_groups if any(n in g.name.lower() for n in names)}
    mine = [sum(g.weight for g in v.groups if g.group in groups) > 0.5 for v in body.data.vertices]
    faces = [tuple(p.vertices) for p in body.data.polygons if all(mine[i] for i in p.vertices)]
    if not faces:
        return
    m = body.matrix_world
    tree = BVHTree.FromPolygons([m @ v.co for v in body.data.vertices], faces)
    worst, far = 0.0, 0
    for v in piece.data.vertices:
        at, normal, face, away = tree.find_nearest(v.co, 0.12)
        if face is None:
            continue
        need = gap - (v.co - at).dot(normal)
        if need <= 0.0:
            continue
        worst = max(worst, need)
        far += need > most
        v.co += normal * min(need, most)
    print('[rig] moved up to %.0f mm clear of the body' % (1000 * min(worst, most)))
    if far:
        print('[rig] WARNING: the body still shows at %d vertices (up to %.0f mm). Place the piece on the character '
              'in Blender, or correct --size, and run again with --placed.' % (far, 1000 * (worst - most)))


def lighter(high, target):
    low = high.copy()
    low.data = high.data.copy()
    low.name = 'low'
    bpy.context.collection.objects.link(low)
    have = triangles(low)
    if have > target:
        only(low)
        # Close the seams first, or every texture island is an open edge that will not shrink.
        bpy.ops.object.mode_set(mode='EDIT')
        bpy.ops.mesh.select_all(action='SELECT')
        bpy.ops.mesh.remove_doubles(threshold=1e-6)
        bpy.ops.object.mode_set(mode='OBJECT')
        mod = low.modifiers.new('light', 'DECIMATE')
        mod.ratio = target / triangles(low)
        bpy.ops.object.modifier_apply(modifier=mod.name)
    for p in low.data.polygons:
        p.use_smooth = True
    print('[rig] %d -> %d triangles' % (have, triangles(low)))
    return low


def texture_size(low, per_metre):
    """Smallest map that still gives this many texels per metre of surface."""
    area = sum(p.area for p in low.data.polygons)
    want = per_metre * math.sqrt(max(area, 1e-6) / 0.6)  # about 60 % of a layout is used
    return next((s for s in (512, 1024, 2048) if s >= want * 0.8), 4096)


def bake_shape(high, low, size):
    """Fresh texture layout on the light mesh, then the full model's shape, color, roughness and
    metal baked onto it. The generator's own layout is thousands of scraps that smear once triangles go."""
    while low.data.uv_layers:
        low.data.uv_layers.remove(low.data.uv_layers[0])
    low.data.uv_layers.new(name='UVMap')
    only(low)
    bpy.ops.object.mode_set(mode='EDIT')
    bpy.ops.mesh.select_all(action='SELECT')
    bpy.ops.uv.smart_project(angle_limit=math.radians(66), island_margin=0.002)
    bpy.ops.object.mode_set(mode='OBJECT')

    scene = bpy.context.scene
    scene.render.engine = 'CYCLES'
    scene.cycles.samples = 1
    try:  # on the graphics card when there is one
        prefs = bpy.context.preferences.addons['cycles'].preferences
        for kind in ('OPTIX', 'CUDA'):
            prefs.compute_device_type = kind
            prefs.get_devices()
            if any(d.type == kind for d in prefs.devices):
                for d in prefs.devices:
                    d.use = d.type == kind
                scene.cycles.device = 'GPU'
                break
    except (KeyError, TypeError, AttributeError):
        pass

    mat = bpy.data.materials.new(low.name + '_baked')
    mat.use_nodes = True
    tree = mat.node_tree
    shader = next(n for n in tree.nodes if n.type == 'BSDF_PRINCIPLED')
    low.data.materials.clear()
    low.data.materials.append(mat)
    for p in low.data.polygons:
        p.material_index = 0
    if not high.data.materials:
        high.data.materials.append(bpy.data.materials.new('plain'))
    sources = []
    for i, m in enumerate(high.data.materials):
        m = high.data.materials[i] = (m or bpy.data.materials.new('plain')).copy()
        m.use_nodes = True
        t = m.node_tree
        s = next((n for n in t.nodes if n.type == 'BSDF_PRINCIPLED'), None)
        o = next((n for n in t.nodes if n.type == 'OUTPUT_MATERIAL'), None)
        if s and o:
            sources.append((t, s, o, t.nodes.new('ShaderNodeEmission')))
    lo, hi = box([v.co for v in low.data.vertices])
    reach = (hi - lo).length * 0.012
    high.hide_render = low.hide_render = False

    def bake(name, kind, color=False):
        image = bpy.data.images.new(low.name + '_' + name, size, size, alpha=False)
        image.colorspace_settings.name = 'sRGB' if color else 'Non-Color'
        node = tree.nodes.new('ShaderNodeTexImage')
        node.image = image
        tree.nodes.active = node
        only(high, low)
        bpy.ops.object.bake(type=kind, use_selected_to_active=True, cage_extrusion=reach,
                            max_ray_distance=reach * 2.5, normal_space='TANGENT', margin=16)
        return image, node

    normal, normal_node = bake('normal', 'NORMAL')
    got = {}
    for socket in ('Base Color', 'Roughness', 'Metallic'):
        for t, s, o, glow in sources:  # the value itself, unlit
            for link in list(glow.inputs['Color'].links):
                t.links.remove(link)
            if s.inputs[socket].links:
                t.links.new(s.inputs[socket].links[0].from_socket, glow.inputs['Color'])
            else:
                v = s.inputs[socket].default_value
                glow.inputs['Color'].default_value = tuple(v) if socket == 'Base Color' else (v, v, v, 1.0)
            t.links.new(glow.outputs[0], o.inputs['Surface'])
        got[socket] = bake(socket.split()[-1].lower(), 'EMIT', socket == 'Base Color')

    def pixels(image):
        a = np.empty(size * size * 4, np.float32)
        image.pixels.foreach_get(a)
        return a.reshape(-1, 4)

    rough, metal = pixels(got['Roughness'][0]), pixels(got['Metallic'][0])
    packed = np.ones_like(rough)
    packed[:, 1], packed[:, 2] = rough[:, 0], metal[:, 0]
    orm = bpy.data.images.new(low.name + '_orm', size, size, alpha=False)
    orm.colorspace_settings.name = 'Non-Color'
    orm.pixels.foreach_set(packed.ravel())
    orm.update()
    got['Roughness'][1].image = orm
    tree.nodes.remove(got['Metallic'][1])
    split = tree.nodes.new('ShaderNodeSeparateColor')
    tree.links.new(got['Roughness'][1].outputs['Color'], split.inputs[0])
    tree.links.new(split.outputs[1], shader.inputs['Roughness'])
    tree.links.new(split.outputs[2], shader.inputs['Metallic'])
    tree.links.new(got['Base Color'][1].outputs['Color'], shader.inputs['Base Color'])
    bump = tree.nodes.new('ShaderNodeNormalMap')
    tree.links.new(normal_node.outputs['Color'], bump.inputs['Color'])
    tree.links.new(bump.outputs['Normal'], shader.inputs['Normal'])
    for image in (normal, got['Base Color'][0], orm):
        image.pack()

    # What gives a generated model away: one gloss everywhere, half-metal, color out of range.
    base = pixels(got['Base Color'][0])
    used = pixels(normal)[:, 2] > 0.01
    if used.any():
        r, m, c = rough[used, 0], metal[used, 0], base[used, :3].mean(axis=1)
        if r.std() < 0.03:
            print('[look] WARNING: roughness is the same everywhere (%.2f), it will look like plastic' % r.mean())
        if ((m > 0.25) & (m < 0.75)).mean() > 0.3:
            print('[look] WARNING: much of it is half metal; real surfaces are metal or not')
        if m.mean() < 0.5 and (c < 0.03).mean() > 0.4:
            print('[look] WARNING: color is nearly black, shadow is probably painted in')
        if (c > 0.95).mean() > 0.2:
            print('[look] WARNING: color is blown out to white')
    print('[rig] baked shape, color, roughness and metal at %d' % size)


def bind(low, body, rig, rigid_bone):
    low.vertex_groups.clear()
    if rigid_bone:
        low.vertex_groups.new(name=rigid_bone).add(range(len(low.data.vertices)), 1.0, 'REPLACE')
    else:
        only(low)
        mod = low.modifiers.new('weights', 'DATA_TRANSFER')
        mod.object = body
        mod.use_vert_data = True
        mod.data_types_verts = {'VGROUP_WEIGHTS'}
        mod.vert_mapping = 'POLYINTERP_NEAREST'
        mod.layers_vgroup_select_src = 'ALL'
        mod.layers_vgroup_select_dst = 'NAME'
        bpy.ops.object.datalayout_transfer(modifier=mod.name)
        bpy.ops.object.modifier_apply(modifier=mod.name)
        # Plate bends in fewer places than skin.
        bpy.ops.object.mode_set(mode='WEIGHT_PAINT')
        bpy.ops.object.vertex_group_smooth(group_select_mode='ALL', factor=0.5, repeat=6)
        bpy.ops.object.vertex_group_clean(group_select_mode='ALL', limit=0.02)
        bpy.ops.object.vertex_group_limit_total(group_select_mode='ALL', limit=4)
        bpy.ops.object.vertex_group_normalize_all(group_select_mode='ALL', lock_active=False)
        bpy.ops.object.mode_set(mode='OBJECT')
    loose = [v.index for v in low.data.vertices if sum(g.weight for g in v.groups) < 0.01]
    if loose:
        raise SystemExit('%d vertices found no bone; is the piece on the body?' % len(loose))
    low.parent = rig
    low.modifiers.new('skeleton', 'ARMATURE').object = rig


def main():
    args = arguments()
    bpy.ops.wm.read_factory_settings(use_empty=True)
    owner = args.owner or os.path.splitext(os.path.basename(args.character))[0]

    character = bring_in(args.character)
    rig = next((o for o in character if o.type == 'ARMATURE'), None)
    skins = [o for o in character if o.type == 'MESH' and o.vertex_groups and len(o.data.vertices) > 100]
    if rig is None or not skins:
        raise SystemExit('The character file has no skeleton with a skinned body')
    rig.data.pose_position = 'REST'
    bpy.context.view_layer.update()
    # The mesh with the most surface at this slot is the one to follow.
    best, points, bone = None, [], ''
    for s in skins:
        try:
            p, b = covered(s, args.slot)
        except SystemExit:
            continue
        if len(p) > len(points):
            best, points, bone = s, p, b
    if best is None:
        covered(skins[0], args.slot)  # says what is missing

    parts = [o for o in bring_in(args.piece) if o.type == 'MESH']
    if not parts:
        raise SystemExit('The piece file has no mesh')
    for o in parts:
        to_world(o)
    only(*parts)
    if len(parts) > 1:
        bpy.ops.object.join()
    high = bpy.context.view_layer.objects.active
    if not args.placed:
        place(high, points, args.slot, args)

    if args.slot != 'head' and not args.bone:
        clear_body(high, best, args.slot)
    low = lighter(high, args.tris)
    size = args.bake if args.bake >= 0 else texture_size(low, args.detail)
    if size > 0:
        bake_shape(high, low, size)
    rigid = args.bone or (bone if args.slot == 'head' else '')
    bind(low, best, rig, rigid)

    low.name = low.data.name = args.name
    folder = os.path.join(args.out, args.name)
    os.makedirs(folder, exist_ok=True)
    only(low, rig)
    bpy.ops.export_scene.gltf(filepath=os.path.abspath(os.path.join(folder, args.name + '.glb')), export_format='GLB', use_selection=True,
                              export_animations=False, export_skins=True, export_yup=True, export_tangents=False,
                              export_all_influences=False, export_def_bones=False, export_image_format='AUTO')
    meta = {
        'colliderType': 'box', 'mass': 3.0, 'friction': 0.6, 'restitution': 0.05,
        'rigged': True, 'supportTag': 'character_part', 'character': owner, 'partCategory': 'armor',
        'equipSlot': args.slot, 'itemId': args.item, 'displayName': args.label or args.item.replace('_', ' ').capitalize(),
        'maxTriangles': 0, 'maxTextureSize': size or 4096, 'triangles': triangles(low),
    }
    with open(os.path.join(folder, args.name + '.meta.json'), 'w', encoding='utf-8', newline='\n') as f:
        json.dump(meta, f, indent=2)
        f.write('\n')
    print('[rig] wrote %s: %d triangles, %s' % (folder, triangles(low), 'rigid on ' + rigid if rigid else 'weights from the body'))


if __name__ == '__main__':
    main()
