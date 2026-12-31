"""Merge extra retargeted clips (e.g. walk_only.glb) into anim_library.glb.

Run:
  blender --background --factory-startup --python tools/merge_anim_library.py -- \
      <anim_library.glb> <extra1.glb> [extra2.glb ...]
Existing actions are kept, actions from the extra files are appended (existing
same-name actions are replaced), then everything is exported as NLA tracks the
same way tools/retarget_mixamo_to_mh.py exports the library.
"""
import sys

import bpy  # pyright: ignore[reportMissingImports]

argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
lib_path = argv[0]
extras = argv[1:]

bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
scene.render.fps = 30
bpy.ops.import_scene.gltf(filepath=lib_path)

tar = next((o for o in bpy.data.objects if o.type == "ARMATURE"), None)
if tar is None:
    raise SystemExit("no armature in " + lib_path)
print("TARGET", tar.name, "actions", len(bpy.data.actions))

def base_name(n):
    return n.split("|")[-1]

actions = {}
for act in list(bpy.data.actions):
    actions[base_name(act.name)] = act
print("EXISTING", len(actions))

for extra in extras:
    before = set(a.name for a in bpy.data.actions)
    bpy.ops.import_scene.gltf(filepath=extra)
    new_acts = [a for a in bpy.data.actions if a.name not in before]
    for a in new_acts:
        name = base_name(a.name)
        # The importer may suffix duplicates; keep the newest for same name.
        actions[name] = a
        print("ADDED", name, "range", [round(v, 1) for v in a.frame_range])
    # Remove helper armatures/meshes the extra import created.
    for o in list(bpy.data.objects):
        if o is not tar and o.type in ("ARMATURE", "MESH"):
            if o.name != tar.name and o.type == "ARMATURE":
                bpy.data.objects.remove(o, do_unlink=True)

# Clear old NLA and re-stash every action on its own muted track.
tar.animation_data_create()
ad = tar.animation_data
ad.action = None
for tr in list(ad.nla_tracks):
    ad.nla_tracks.remove(tr)
for name in sorted(actions):
    act = actions[name]
    tr = ad.nla_tracks.new()
    tr.name = name
    strip = tr.strips.new(name, 0, act)
    strip.name = name
    try:
        if act.slots and strip.action_slot is None:
            strip.action_slot = act.slots[0]
    except Exception as e:
        print("slot failed", name, e)
    tr.mute = True

bpy.ops.object.select_all(action="DESELECT")
tar.select_set(True)
bpy.context.view_layer.objects.active = tar
scene.frame_start = 0
scene.frame_end = 2
print("EXPORT", lib_path, "actions", len(actions))
bpy.ops.export_scene.gltf(
    filepath=lib_path,
    export_format="GLB",
    use_selection=True,
    export_animations=True,
    export_animation_mode="NLA_TRACKS",
    export_force_sampling=True,
    export_frame_range=False,
    export_optimize_animation_size=False,
    export_anim_single_armature=True,
    export_morph=False,
    export_skins=False,
    export_materials="NONE",
    export_cameras=False,
    export_lights=False,
)
print("MERGED DONE")
