import bpy, sys, os  # pyright: ignore[reportMissingImports]

def inspect(path):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.fbx(filepath=path)
    print("== FILE:", os.path.basename(path))
    sc = bpy.context.scene
    print("  scene frames", sc.frame_start, sc.frame_end, "fps", sc.render.fps)
    for ob in bpy.data.objects:
        if ob.type == 'ARMATURE':
            bones = [b.name for b in ob.data.bones]
            print("  ARMATURE", ob.name, "bones", len(bones))
            print("   bone names:", bones[:12], "...", bones[-8:])
            ad = ob.animation_data
            print("   has_ad", ad is not None, "action", (ad.action.name if ad and ad.action else None),
                  "slot", (getattr(ad, "action_slot", None).name_display if ad and getattr(ad, "action_slot", None) else None))
            if ad:
                print("   nla tracks:", [(t.name, [s.action.name if s.action else None for s in t.strips]) for t in ad.nla_tracks][:4])
        elif ob.type == 'MESH':
            print("  MESH", ob.name, "verts", len(ob.data.vertices), "dims", tuple(round(v, 2) for v in ob.dimensions))
    for act in bpy.data.actions:
        fr = act.frame_range
        nfc = 0
        curves_info = []
        try:
            for layer in act.layers:
                for strip in layer.strips:
                    for slot in act.slots:
                        try:
                            cb = strip.channelbag(slot)
                            if cb:
                                nfc += len(cb.fcurves)
                                if cb.fcurves:
                                    curves_info.append(cb.fcurves[0].data_path)
                        except Exception:
                            pass
        except Exception:
            pass
        print("  ACTION", act.name, "range", round(fr[0], 1), round(fr[1], 1), "fcurves", nfc or len(act.fcurves),
              "sample", curves_info[:2])

for a in sys.argv[sys.argv.index("--") + 1:]:
    try:
        inspect(a)
    except Exception as e:
        print("ERR", a, e)
