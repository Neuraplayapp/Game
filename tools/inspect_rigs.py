import bpy, sys, os  # pyright: ignore[reportMissingImports]

def dump_arm(prefix, arm):
    print(prefix, "armature", arm.name, "world", [round(x,3) for x in arm.matrix_world.to_translation()], "scale", [round(x,3) for x in arm.matrix_world.to_scale()])
    for b in arm.data.bones:
        if b.name in ("mixamorig:Hips","mixamorig:Spine","mixamorig:Spine2","mixamorig:Neck","mixamorig:Head",
                      "mixamorig:LeftArm","mixamorig:LeftForeArm","mixamorig:LeftHand","mixamorig:RightArm","mixamorig:RightForeArm","mixamorig:RightHand",
                      "mixamorig:LeftUpLeg","mixamorig:LeftLeg","mixamorig:LeftFoot","mixamorig:RightUpLeg","mixamorig:RightLeg","mixamorig:RightFoot"):
            m = arm.matrix_world @ b.matrix_local
            t = m.to_translation(); q = m.to_quaternion()
            print(prefix, " REST", b.name, "pos", [round(x,3) for x in t], "quat", [round(x,3) for x in q])

def inspect_fbx(path):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.fbx(filepath=path)
    print("== FBX", os.path.basename(path))
    for ob in bpy.data.objects:
        if ob.type == 'ARMATURE':
            dump_arm("  ", ob)
            ad = ob.animation_data
            if ad and ad.action:
                sc = bpy.context.scene
                sc.frame_set(1)
                bpy.context.view_layer.update()
                for bn in ("mixamorig:Hips","mixamorig:LeftUpLeg","mixamorig:LeftArm","mixamorig:RightArm"):
                    pb = ob.pose.bones.get(bn)
                    if pb:
                        m = ob.matrix_world @ pb.matrix
                        print("  POSE f1", bn, "pos", [round(x,3) for x in m.to_translation()], "quat", [round(x,3) for x in m.to_quaternion()])

def inspect_glb(path):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=path)
    print("== GLB", os.path.basename(path))
    for ob in bpy.data.objects:
        if ob.type == 'ARMATURE':
            print("  armature", ob.name, "bones", len(ob.data.bones), "world", [round(x,3) for x in ob.matrix_world.to_translation()], "scale", [round(x,3) for x in ob.matrix_world.to_scale()])
            for b in ob.data.bones:
                if b.name in ("Root","pelvis","spine_01","spine_02","spine_03","neck_01","head","clavicle_l","upperarm_l","lowerarm_l","hand_l","clavicle_r","upperarm_r","lowerarm_r","hand_r","thigh_l","calf_l","foot_l","ball_l","thigh_r","calf_r","foot_r","ball_r"):
                    m = ob.matrix_world @ b.matrix_local
                    t = m.to_translation(); q = m.to_quaternion()
                    print("   REST", b.name, "pos", [round(x,3) for x in t], "quat", [round(x,3) for x in q], "parent", b.parent.name if b.parent else None)
        elif ob.type == 'MESH':
            print("  mesh", ob.name, "verts", len(ob.data.vertices), "dims", [round(x,2) for x in ob.dimensions])

args = sys.argv[sys.argv.index("--") + 1:]
mode = args[0]
for p in args[1:]:
    if mode == "fbx": inspect_fbx(p)
    else: inspect_glb(p)
