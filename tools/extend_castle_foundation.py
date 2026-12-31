"""Extend the castle keep walls downward into a real foundation skirt.

The Castle+Build keep only has a 2.5 m local stone base below ground (1.2 m at
the 0.48 scene scale), so on the sloping hill pad the curtain walls read as
floating. This script duplicates the lower near-vertical wall band (local
z -2.6..1.6) downward in 3.2 m steps to z -15.3 and re-exports the GLB, so the
masonry continues into the ground all around the perimeter.

Run: blender --background --python tools/extend_castle_foundation.py
"""
import json
import os

import bmesh
import bpy
from mathutils import Vector

ROOT = 'C:/Users/sammy/Documents/Ny mapp (3)'
GLB = os.path.join(ROOT, 'assets_src', 'packs', 'zzzz_castle_keep', 'castle_keep.glb')
SRC = os.path.join(ROOT, 'build', 'tests', 'castle_keep_original.glb')
MANIFEST = os.path.join(ROOT, 'build', 'tests', 'medieval_assets.json')
BAND_MIN_Z = -2.35
BAND_MAX_Z = 2.35
SHIFTS = (4.2, 8.4, 12.6, 16.8)  # wall-base course is 4.2 m tall: copies abut -> skirt to z -18.9
# masonry only: the wood drawbridge, black iron work and the rock stair/pier blocks sit in the
# same z band at the gate front and must NOT be duplicated down (that stacked bridges into a hole)
SKIP_MATS = ('Weathered Wood', 'Metal Black Rough', 'Rock', 'Stone Floor')


def main():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=SRC)
    meshes = [o for o in bpy.context.scene.objects if o.type == 'MESH']
    print('castle meshes:', [o.name for o in meshes])
    added = 0
    for obj in meshes:
        mats = [m.name if m else 'none' for m in obj.data.materials]
        bm = bmesh.new()
        bm.from_mesh(obj.data)
        bm.faces.ensure_lookup_table()
        band = []
        for f in bm.faces:
            zs = [v.co.z for v in f.verts]
            zlo = min(zs)
            zhi = max(zs)
            # the wall-base course: sits on the bottom of the keep (z ~ -2.1) and is ~4.2 m tall
            if zlo < BAND_MIN_Z or zlo > -1.8 or zhi > BAND_MAX_Z:
                continue
            # near-vertical masonry faces only (skip floors / roofs)
            if abs(f.normal.z) > 0.55:
                continue
            if mats and mats[f.material_index] in SKIP_MATS:
                continue
            band.append(f)
        print(obj.name, 'band faces:', len(band))
        if not band:
            continue
        for dz in SHIFTS:
            res = bmesh.ops.duplicate(bm, geom=band)
            verts = [g for g in res['geom'] if isinstance(g, bmesh.types.BMVert)]
            bmesh.ops.translate(bm, verts=verts, vec=Vector((0.0, 0.0, -dz)))
            added += 1
        bm.to_mesh(obj.data)
        bm.free()
        obj.data.update()
    # bounds in Blender coordinates (Z up, metres)
    mn = [1e9, 1e9, 1e9]
    mx = [-1e9, -1e9, -1e9]
    tris = 0
    for obj in meshes:
        mw = obj.matrix_world
        for v in obj.data.vertices:
            p = mw @ v.co
            for i in range(3):
                mn[i] = min(mn[i], p[i])
                mx[i] = max(mx[i], p[i])
        tris += sum(len(p.vertices) - 2 for p in obj.data.polygons)
    bpy.ops.export_scene.gltf(filepath=GLB, export_format='GLB', export_yup=True,
                              export_materials='EXPORT', export_apply=True,
                              export_image_format='JPEG', export_jpeg_quality=90,
                              export_animations=False, export_skins=False)
    dims = [mx[i] - mn[i] for i in range(3)]
    summary = json.load(open(MANIFEST))
    entry = summary['zzzz_castle_keep']
    entry['dims'] = [round(v, 3) for v in dims]
    entry['min'] = [round(v, 3) for v in mn]
    entry['max'] = [round(v, 3) for v in mx]
    entry['tris'] = tris
    entry['size_mb'] = round(os.path.getsize(GLB) / 1e6, 2)
    json.dump(summary, open(MANIFEST, 'w'), indent=1)
    print('castle extended: shifts', added, 'bounds', entry['min'], entry['max'], 'tris', tris)


if __name__ == '__main__':
    main()
