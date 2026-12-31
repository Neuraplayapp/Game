import bpy, sys  # pyright: ignore[reportMissingImports]
argv = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else []
src, out = argv[0], argv[1]
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.fbx(filepath=src)
meshes = [o for o in bpy.data.objects if o.type == 'MESH']
if not meshes:
    raise SystemExit('no mesh in ' + src)
bpy.ops.object.select_all(action='DESELECT')
for o in meshes:
    o.select_set(True)
bpy.context.view_layer.objects.active = meshes[0]
# Apply the current armature pose to a static mesh before exporting.
for o in meshes:
    if o.modifiers:
        bpy.context.view_layer.objects.active = o
        for m in list(o.modifiers):
            try:
                bpy.ops.object.modifier_apply(modifier=m.name)
            except Exception as e:
                print('mod apply failed', o.name, m.name, e)
bpy.ops.object.select_all(action='DESELECT')
for o in meshes:
    o.select_set(True)
bpy.context.view_layer.objects.active = meshes[0]
mn = [1e9, 1e9, 1e9]
mx = [-1e9, -1e9, -1e9]
for o in meshes:
    for c in o.bound_box:
        w = o.matrix_world @ __import__('mathutils').Vector(c)
        for i in range(3):
            mn[i] = min(mn[i], w[i]); mx[i] = max(mx[i], w[i])
print('HANDS_BOUNDS', mn, mx)
bpy.ops.wm.obj_export(filepath=out, export_selected_objects=True, export_materials=False,
                      export_uv=True, export_normals=True, forward_axis='NEGATIVE_Z', up_axis='Y')
print('WROTE', out)
