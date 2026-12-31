"""Cut the inner keep building's front doorway and add its dressed-stone surround.

The great hall inside the curtain walls is 8x2 hollow tower_square blocks with a blank
south wall facing the gate (blender y=5.0 plane, x -24..24, z 0..8.64). This script:
  - slices + removes the wall faces of a 3.62 x 4.92 m doorway (blender units; 1.74 x 2.36 m
    in the scene at 0.48 scale) centred on x=0, together with the lower part of the block
    seam wall at x=0 and the front-row / back-row partition inside the opening so the
    hall interior is reachable;
  - adds a dressed-stone jamb/lintel/threshold surround with matching UV density (0.0485
    UV/m, 'Castle Wall No Rocks' material) proud of the facade and wrapping the reveal.

The scene places an openable zzzz_mh_door_l leaf inside the opening (tools/gen_castle_town.py).

Run: blender --background --python tools/castle_hall_door.py
"""
import json
import os

import bmesh
import bpy

ROOT = 'C:/Users/sammy/Documents/Ny mapp (3)'
GLB = os.path.join(ROOT, 'assets_src', 'packs', 'zzzz_castle_keep', 'castle_keep.glb')
MANIFEST = os.path.join(ROOT, 'build', 'tests', 'medieval_assets.json')

HALF_W = 1.81      # doorway cut half width (blender metres)
CUT_H = 4.92       # doorway cut height
CUT_Y0 = 4.30      # cut spans the front wall y=5.0, the x=0 block seam and the y=11.0 partition
CUT_Y1 = 11.80
UV_SCALE = 0.0485  # matches the castle wall UV density (0.048 UV/m)

# stone surround dimensions (blender metres)
OPEN_HALF = 1.79   # dressed jamb inner faces slightly overlap the cut edge
JAMB_W = 0.63
LINTEL_H = 0.82
FRONT_Y = 4.50     # proud toward the courtyard (smaller y = +world z)
BACK_Y = 5.70      # wraps into the room
TRIM_Y0 = 4.39
TRIM_Y1 = 4.52
THRESH_H = 0.135   # matches the interior marble floor top (cyy + 0.065 at 0.48 scale)


def main():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=GLB)
    mesh_objs = [o for o in bpy.context.scene.objects if o.type == 'MESH']
    for o in mesh_objs:
        bpy.context.view_layer.objects.active = o
        o.select_set(True)
        bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
        o.select_set(False)
    obj = mesh_objs[0]
    for o in mesh_objs[1:]:
        if len(o.data.vertices) > len(obj.data.vertices):
            obj = o
    print('castle object', obj.name, 'verts', len(obj.data.vertices), 'tris', len(obj.data.polygons))

    bm = bmesh.new()
    bm.from_mesh(obj.data)
    for co, no in (((HALF_W, 0.0, 0.0), (1.0, 0.0, 0.0)),
                   ((-HALF_W, 0.0, 0.0), (1.0, 0.0, 0.0)),
                   ((0.0, 0.0, CUT_H), (0.0, 0.0, 1.0))):
        geom = list(bm.verts) + list(bm.edges) + list(bm.faces)
        bmesh.ops.bisect_plane(bm, geom=geom, dist=1e-5, plane_co=co, plane_no=no,
                               clear_inner=False, clear_outer=False)
    cut = []
    for f in bm.faces:
        c = f.calc_center_median()
        if abs(c.x) < HALF_W - 0.002 and CUT_Y0 < c.y < CUT_Y1 and -1.0 < c.z < CUT_H - 0.002:
            cut.append(f)
    bmesh.ops.delete(bm, geom=cut, context='FACES')
    bm.to_mesh(obj.data)
    bm.free()
    obj.data.update()
    print('cut faces', len(cut), 'remaining tris', len(obj.data.polygons))

    # ---- dressed stone surround (new object, joined into the keep)
    stone_mat = bpy.data.materials.get('Castle Wall No Rocks') or bpy.data.materials.get('Castle Wall')
    verts = []
    faces = []
    fuv = []

    def uv_for(co, axis):
        if axis == 'x':
            return (co[1] * UV_SCALE + 0.31, co[2] * UV_SCALE + 0.23)
        if axis == 'y':
            return (co[0] * UV_SCALE + 0.11, co[2] * UV_SCALE + 0.23)
        return (co[0] * UV_SCALE + 0.11, co[1] * UV_SCALE + 0.23)

    def add_box(x0, x1, y0, y1, z0, z1):
        if x0 > x1:
            x0, x1 = x1, x0
        if z0 > z1:
            z0, z1 = z1, z0
        v = [(x0, y0, z0), (x1, y0, z0), (x1, y1, z0), (x0, y1, z0),
             (x0, y0, z1), (x1, y0, z1), (x1, y1, z1), (x0, y1, z1)]
        # (indices, dominant axis) with outward winding
        fdef = [((0, 1, 5, 4), 'y'), ((2, 3, 7, 6), 'y'),
                ((3, 0, 4, 7), 'x'), ((1, 2, 6, 5), 'x'),
                ((3, 2, 1, 0), 'z'), ((4, 5, 6, 7), 'z')]
        b = len(verts)
        verts.extend(v)
        for idx, axis in fdef:
            faces.append(tuple(b + k for k in idx))
            fuv.append([uv_for(v[k], axis) for k in idx])

    outer = OPEN_HALF + JAMB_W
    # jambs
    add_box(-outer, -OPEN_HALF + 0.01, FRONT_Y, BACK_Y, 0.0, CUT_H + 0.06)
    add_box(OPEN_HALF - 0.01, outer, FRONT_Y, BACK_Y, 0.0, CUT_H + 0.06)
    # lintel
    add_box(-(outer + 0.12), outer + 0.12, FRONT_Y - 0.04, BACK_Y, CUT_H - 0.04, CUT_H + LINTEL_H)
    # threshold slab across the opening
    add_box(-OPEN_HALF + 0.01, OPEN_HALF - 0.01, FRONT_Y + 0.05, BACK_Y, 0.0, THRESH_H)
    # plinth blocks at the jamb feet
    for sx in (-1.0, 1.0):
        a = sx * (OPEN_HALF - 0.04)
        b = sx * (outer + 0.16)
        add_box(a, b, TRIM_Y0, BACK_Y, 0.0, 0.56)
    # raised architrave trim on the exterior face
    add_box(-(outer + 0.20), -(outer - 0.02), TRIM_Y0, TRIM_Y1, 0.56, CUT_H + LINTEL_H + 0.08)
    add_box(outer - 0.02, outer + 0.20, TRIM_Y0, TRIM_Y1, 0.56, CUT_H + LINTEL_H + 0.08)
    add_box(-(outer + 0.20), outer + 0.20, TRIM_Y0, TRIM_Y1, CUT_H + LINTEL_H - 0.04,
            CUT_H + LINTEL_H + 0.16)
    # keystone wedge over the lintel centre
    add_box(-0.46, 0.46, TRIM_Y0 - 0.07, FRONT_Y - 0.02, CUT_H + LINTEL_H - 0.16,
            CUT_H + LINTEL_H + 0.48)

    fmesh = bpy.data.meshes.new('hall_door_surround')
    fmesh.from_pydata(verts, [], faces)
    fmesh.validate()
    fmesh.update()
    uvl = fmesh.uv_layers.new(name='UVMap')
    for poly in fmesh.polygons:
        poly.use_smooth = False
        for k, li in enumerate(poly.loop_indices):
            uvl.data[li].uv = fuv[poly.index][k]
    if stone_mat is not None:
        fmesh.materials.append(stone_mat)
    fbm = bmesh.new()
    fbm.from_mesh(fmesh)
    bmesh.ops.recalc_face_normals(fbm, faces=fbm.faces)
    fbm.to_mesh(fmesh)
    fbm.free()
    fobj = bpy.data.objects.new('hall_door_surround', fmesh)
    bpy.context.scene.collection.objects.link(fobj)

    bpy.ops.object.select_all(action='DESELECT')
    obj.select_set(True)
    fobj.select_set(True)
    bpy.context.view_layer.objects.active = obj
    bpy.ops.object.join()

    bpy.ops.export_scene.gltf(filepath=GLB, export_format='GLB', export_yup=True,
                              export_materials='EXPORT', export_apply=True,
                              export_image_format='JPEG', export_jpeg_quality=90,
                              export_animations=False, export_skins=False)

    mn = [1e9, 1e9, 1e9]
    mx = [-1e9, -1e9, -1e9]
    tris = 0
    for o in bpy.context.scene.objects:
        if o.type != 'MESH':
            continue
        mw = o.matrix_world
        for v in o.data.vertices:
            p = mw @ v.co
            for i in range(3):
                mn[i] = min(mn[i], p[i])
                mx[i] = max(mx[i], p[i])
        tris += sum(len(p.vertices) - 2 for p in o.data.polygons)
    summary = json.load(open(MANIFEST))
    entry = summary['zzzz_castle_keep']
    entry['dims'] = [round(mx[i] - mn[i], 3) for i in range(3)]
    entry['min'] = [round(v, 3) for v in mn]
    entry['max'] = [round(v, 3) for v in mx]
    entry['tris'] = tris
    entry['size_mb'] = round(os.path.getsize(GLB) / 1e6, 2)
    json.dump(summary, open(MANIFEST, 'w'), indent=1)
    print('hall door built: surround tris', len(faces) * 2 - 0, 'total tris', tris,
          'bounds', entry['min'], entry['max'], 'size', entry['size_mb'], 'MB')


if __name__ == '__main__':
    main()
