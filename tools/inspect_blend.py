"""Print mesh/material/image stats and bounds for a .blend or imported asset.

Usage: blender --background <file.blend> --python tools/inspect_blend.py
"""
import bpy  # pyright: ignore[reportMissingImports]
from mathutils import Vector  # pyright: ignore[reportMissingImports]

deps = bpy.context.evaluated_depsgraph_get()
total_tris = 0
lo = Vector((1e9, 1e9, 1e9))
hi = Vector((-1e9, -1e9, -1e9))
meshes = 0
for obj in bpy.context.scene.objects:
    if obj.type != "MESH":
        continue
    ev = obj.evaluated_get(deps)
    me = ev.to_mesh()
    me.calc_loop_triangles()
    tris = len(me.loop_triangles)
    total_tris += tris
    meshes += 1
    for corner in ev.bound_box:
        w = ev.matrix_world @ Vector(corner)
        for i in range(3):
            lo[i] = min(lo[i], w[i])
            hi[i] = max(hi[i], w[i])
    ev.to_mesh_clear()

print("INSPECT meshes=%d tris=%d" % (meshes, total_tris))
print("INSPECT bounds lo=(%.2f %.2f %.2f) hi=(%.2f %.2f %.2f) size=(%.2f %.2f %.2f)" % (
    lo.x, lo.y, lo.z, hi.x, hi.y, hi.z, hi.x - lo.x, hi.y - lo.y, hi.z - lo.z))
for mat in bpy.data.materials:
    tex = []
    if mat.use_nodes:
        for node in mat.node_tree.nodes:
            if node.type == "TEX_IMAGE" and node.image:
                tex.append(node.image.name)
    print("INSPECT material '%s' textures=%s" % (mat.name, tex))
    tex = None
for img in bpy.data.images:
    if img.type == "IMAGE":
        print("INSPECT image '%s' filepath='%s' size=%dx%d packed=%s" % (
            img.name, img.filepath, img.size[0], img.size[1], bool(img.packed_file)))
