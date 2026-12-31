import bpy, sys  # pyright: ignore[reportMissingImports]
from mathutils import Vector  # pyright: ignore[reportMissingImports]

argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
src = argv[0]
out = argv[1]
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.fbx(filepath=src)
objs = [o for o in bpy.data.objects if o.type == "MESH"]
mn = Vector((1e9, 1e9, 1e9)); mx = Vector((-1e9, -1e9, -1e9))
for o in objs:
    for c in o.bound_box:
        w = o.matrix_world @ Vector(c)
        for i in range(3):
            mn[i] = min(mn[i], w[i]); mx[i] = max(mx[i], w[i])
ctr = (mn + mx) * 0.5
size = max((mx - mn).x, (mx - mn).y, (mx - mn).z)
print("BOUNDS", [round(v, 3) for v in mn], [round(v, 3) for v in mx])
views = {
    "front": Vector((0, -1, 0)),
    "side": Vector((1, 0, 0)),
    "top": Vector((0, 0, 1)),
    "persp": Vector((0.6, -0.8, 0.5)),
}
cam_data = bpy.data.cameras.new("cam")
cam = bpy.data.objects.new("cam", cam_data)
bpy.context.scene.collection.objects.link(cam)
bpy.context.scene.camera = cam
sc = bpy.context.scene
sc.render.engine = "BLENDER_WORKBENCH"
sc.display.shading.light = "STUDIO"
sc.render.resolution_x = 560
sc.render.resolution_y = 420
for name, d in views.items():
    loc = ctr + d.normalized() * size * 1.9
    cam.location = loc
    cam.rotation_euler = (ctr - loc).to_track_quat("-Z", "Y").to_euler()
    sc.render.filepath = out + "_" + name + ".png"
    bpy.ops.render.render(write_still=True)
print("DONE")
