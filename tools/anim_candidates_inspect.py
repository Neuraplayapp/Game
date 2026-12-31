import bpy  # pyright: ignore[reportMissingImports]
import sys

argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
for path in argv:
    bpy.ops.wm.read_factory_settings(use_empty=True)
    if path.lower().endswith(".fbx"):
        bpy.ops.import_scene.fbx(filepath=path)
    else:
        bpy.ops.import_scene.gltf(filepath=path)
    arms = [o for o in bpy.data.objects if o.type == "ARMATURE"]
    meshes = [o for o in bpy.data.objects if o.type == "MESH"]
    print("FILE", path, "arms", len(arms), "meshes", len(meshes),
          "bones", [len(a.data.bones) for a in arms])
    for a in arms:
        names = [b.name for b in a.data.bones]
        print("  ARM", a.name, "bones", len(names), names[:12])
    acts = []
    for act in bpy.data.actions:
        fr = act.frame_range
        acts.append((act.name, round(fr[0], 1), round(fr[1], 1)))
    print("  ACTIONS", len(acts))
    for n, a, b in sorted(acts):
        print("   ", n, a, b)
