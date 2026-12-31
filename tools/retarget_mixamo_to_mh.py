"""Retarget Mixamo-skeleton FBX animation clips onto the MakeHuman game_engine
rig used by the rigged characters, exporting one animation library GLB.

Usage:
  blender --background --python tools/retarget_mixamo_to_mh.py -- [--clips a,b,c] [--out path] [--limit N]
"""
import bpy  # pyright: ignore[reportMissingImports]
import sys
import os
import glob
import re
import math
import time
from mathutils import Matrix, Vector, Quaternion  # pyright: ignore[reportMissingImports]

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TARGET_GLB = os.path.join(ROOT, "assets_src", "rigged", "knight_templar", "knight_templar.glb")
OUT_GLB = os.path.join(ROOT, "assets_src", "rigged", "anim_library.glb")
SRC = os.path.join(ROOT, "assets_src", "animations_src")

BONE_MAP = {
    "mixamorig:Hips": "pelvis",
    "mixamorig:Spine": "spine_01",
    "mixamorig:Spine1": "spine_02",
    "mixamorig:Spine2": "spine_03",
    "mixamorig:Neck": "neck_01",
    "mixamorig:Head": "head",
    "mixamorig:LeftShoulder": "clavicle_l",
    "mixamorig:LeftArm": "upperarm_l",
    "mixamorig:LeftForeArm": "lowerarm_l",
    "mixamorig:LeftHand": "hand_l",
    "mixamorig:RightShoulder": "clavicle_r",
    "mixamorig:RightArm": "upperarm_r",
    "mixamorig:RightForeArm": "lowerarm_r",
    "mixamorig:RightHand": "hand_r",
    "mixamorig:LeftUpLeg": "thigh_l",
    "mixamorig:LeftLeg": "calf_l",
    "mixamorig:LeftFoot": "foot_l",
    "mixamorig:LeftToeBase": "ball_l",
    "mixamorig:RightUpLeg": "thigh_r",
    "mixamorig:RightLeg": "calf_r",
    "mixamorig:RightFoot": "foot_r",
    "mixamorig:RightToeBase": "ball_r",
}

Y_AXIS = Vector((0.0, 1.0, 0.0))

# Bones retargeted with rotation-only shortest-arc swing (no twist build-up,
# no location/scale channels): prevents the neck/spine stretch between the
# Mixamo and MakeHuman bind poses.
SWING_ONLY_BONES = {"spine_01", "spine_02", "spine_03", "neck_01", "head"}


def normalize_name(filename):
    base = os.path.splitext(filename)[0].lower()
    base = base.replace("&", "and")
    base = re.sub(r"[^a-z0-9]+", "_", base).strip("_")
    return base


def collect_clips(only):
    entries = []
    seen = set()
    mixamo_dir = os.path.join(SRC, "mixamo")
    for p in sorted(glob.glob(os.path.join(mixamo_dir, "*.fbx"))):
        b = os.path.basename(p)
        low = b.lower()
        if low.startswith("character") or low.startswith("iron") or low.startswith("~$"):
            continue
        stem = os.path.splitext(b)[0]
        m = re.search(r" \(\d+\)$", stem)
        if m:
            alt = stem[: m.start()] + ".fbx"
            if os.path.exists(os.path.join(mixamo_dir, alt)):
                continue
        name = normalize_name(b)
        if name in seen:
            continue
        seen.add(name)
        entries.append((name, p))
    for folder, prefix in (("sword_shield", ""), ("longbow", "bow_")):
        for p in sorted(glob.glob(os.path.join(SRC, folder, "*.fbx"))):
            b = os.path.basename(p)
            if b.lower() == "x bot.fbx":
                continue
            name = prefix + normalize_name(b)
            if name in seen:
                continue
            seen.add(name)
            entries.append((name, p))
    if only:
        want = set(only)
        entries = [e for e in entries if e[0] in want]
    return entries


def q_conj(q):
    return Quaternion((q.w, -q.x, -q.y, -q.z))


def safe_quat(m):
    q = m.to_quaternion()
    q.normalize()
    return q


def main():
    args = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    only = None
    out_path = OUT_GLB
    limit = 0
    i = 0
    while i < len(args):
        if args[i] == "--clips" and i + 1 < len(args):
            only = [x.strip() for x in args[i + 1].split(",") if x.strip()]
            i += 2
        elif args[i] == "--out" and i + 1 < len(args):
            out_path = args[i + 1]
            i += 2
        elif args[i] == "--limit" and i + 1 < len(args):
            limit = int(args[i + 1])
            i += 2
        else:
            i += 1
    entries = collect_clips(only)
    if limit > 0:
        entries = entries[:limit]
    print("[retarget] clips to build:", len(entries))
    if not entries:
        return

    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    scene.render.fps = 30
    bpy.ops.import_scene.gltf(filepath=TARGET_GLB)
    tar = None
    for ob in list(bpy.data.objects):
        if ob.type == "ARMATURE":
            tar = ob
    if tar is None:
        print("[retarget] ERROR: no target armature")
        return
    for ob in list(bpy.data.objects):
        if ob.type == "MESH":
            bpy.data.objects.remove(ob, do_unlink=True)
    tar.name = "MH_Anim_Rig"
    if tar.animation_data is None:
        tar.animation_data_create()
    tw = tar.matrix_world.copy()
    tw_inv = tw.inverted()
    for pb in tar.pose.bones:
        pb.rotation_mode = "QUATERNION"

    # Target rest data in world space.
    tg_rest_arm = {}
    tg_parent = {}
    tg_rel_rest = {}
    tg_rest_world_rot = {}
    tg_rest_world_pos = {}
    for b in tar.data.bones:
        tg_rest_arm[b.name] = b.matrix_local.copy()
        tg_parent[b.name] = b.parent.name if b.parent else None
        if b.parent:
            tg_rel_rest[b.name] = tg_rest_arm[b.parent.name].inverted() @ b.matrix_local
        else:
            tg_rel_rest[b.name] = b.matrix_local.copy()
        wm = tw @ b.matrix_local
        tg_rest_world_rot[b.name] = safe_quat(wm)
        tg_rest_world_pos[b.name] = wm.to_translation()
    tg_order = [b.name for b in tar.data.bones]  # parents before children

    tgt_pelvis_h = tg_rest_world_pos["pelvis"].z

    actions = []
    for ci, (clip_name, path) in enumerate(entries):
        t0 = time.time()
        before_objs = set(o.name for o in bpy.data.objects)
        before_acts = set(a.name for a in bpy.data.actions)
        try:
            bpy.ops.import_scene.fbx(filepath=path)
        except Exception as e:
            print("[retarget] import failed", clip_name, e)
            continue
        src = None
        for ob in bpy.data.objects:
            if ob.name not in before_objs and ob.type == "ARMATURE":
                src = ob
        new_objs = [o for o in bpy.data.objects if o.name not in before_objs]
        new_acts = [a for a in bpy.data.actions if a.name not in before_acts]
        if src is None or not new_acts:
            print("[retarget] skip (no armature/action)", clip_name)
            for o in new_objs:
                bpy.data.objects.remove(o, do_unlink=True)
            for a in new_acts:
                bpy.data.actions.remove(a)
            continue
        src_action = src.animation_data.action if src.animation_data else new_acts[0]
        src_fps = float(scene.render.fps) if scene.render.fps > 1 else 60.0
        fr = src_action.frame_range
        fr0, fr1 = float(fr[0]), float(fr[1])
        duration = max((fr1 - fr0) / src_fps, 1.0 / 60.0)
        n_frames = max(2, int(round(duration * 30.0)) + 1)
        print("[retarget] %s: src frames %.0f..%.0f fps %.0f dur %.2fs -> %d frames @30" %
              (clip_name, fr0, fr1, src_fps, duration, n_frames))
        src_w = src.matrix_world.copy()
        # Source rest data in world space.
        src_bones = {b.name: b for b in src.data.bones}
        src_rest_rot = {}
        src_rest_pos = {}
        for mb, tb in BONE_MAP.items():
            if mb not in src_bones or tb not in tg_rest_arm:
                continue
            wm = src_w @ src_bones[mb].matrix_local
            src_rest_rot[mb] = safe_quat(wm)
            src_rest_pos[mb] = wm.to_translation()
        src_pose_bones = {mb: src.pose.bones[mb] for mb in BONE_MAP if mb in src.pose.bones}
        hips = "mixamorig:Hips"
        hips_rest_h = src_rest_pos[hips].z if hips in src_rest_pos else 1.043
        scale_ratio = tgt_pelvis_h / max(hips_rest_h, 0.1)

        # New action on target.
        act = bpy.data.actions.new(clip_name)
        tar.animation_data.action = act
        try:
            slot = act.slots.new(id_type='OBJECT', name=clip_name)
            tar.animation_data.action_slot = slot
        except Exception:
            pass
        prev_q = {}
        for fi in range(n_frames):
            tsec = fi / 30.0
            sframe = fr0 + tsec * src_fps
            base = math.floor(sframe)
            scene.frame_set(int(base), subframe=float(sframe - base))
            bpy.context.view_layer.update()
            # Source pose world rotations -> deltas.
            delta = {}
            for mb, pb in src_pose_bones.items():
                tb = BONE_MAP[mb]
                if tb not in tg_rest_world_rot or mb not in src_rest_rot:
                    continue
                pose_wm = src_w @ pb.matrix
                pose_q = safe_quat(pose_wm)
                rest_q = src_rest_rot[mb]
                if tb in SWING_ONLY_BONES:
                    # Rotation-only swing for spine/neck/head: map the target
                    # rest bone direction directly onto the animated source
                    # bone direction with the shortest arc (no accumulated
                    # twist or translation), which stops the neck stretching.
                    src_pose_dir = pose_q @ Y_AXIS
                    if tb in ("spine_01", "spine_02", "spine_03"):
                        lean_scale = 1.0
                        if clip_name.startswith("bow_"):
                            # The longbow pack is authored in a hunched archer stoop;
                            # damp the horizontal lean to 30 percent so the torso is
                            # upright while the walk sway and twist still read.
                            lean_scale = 0.30
                        elif "run" in clip_name:
                            # Sprint clips (sword/shield run) over-lean; keep a
                            # forward incline but pull the torso back up.
                            lean_scale = 0.65
                        if lean_scale < 0.999:
                            src_pose_dir = Vector((src_pose_dir.x * lean_scale,
                                src_pose_dir.y * lean_scale, src_pose_dir.z)).normalized()
                    tgt_rest_dir = tg_rest_world_rot[tb] @ Y_AXIS
                    delta[tb] = tgt_rest_dir.rotation_difference(src_pose_dir)
                    continue
                D = pose_q @ q_conj(rest_q)
                dir_src = rest_q @ Y_AXIS
                dir_tgt = tg_rest_world_rot[tb] @ Y_AXIS
                A = dir_tgt.rotation_difference(dir_src)
                delta[tb] = D @ A
            # Desired armature-space matrices in hierarchy order.
            arm_pose = {}
            for bn in tg_order:
                parent = tg_parent[bn]
                if bn in delta:
                    wrot = delta[bn] @ tg_rest_world_rot[bn]
                    wpos = tg_rest_world_pos[bn]
                    if bn == "pelvis" and hips in src_pose_bones:
                        pose_pos = (src_w @ src_pose_bones[hips].matrix).to_translation()
                        dv = (pose_pos - src_rest_pos[hips]) * scale_ratio
                        h = Vector((dv.x, dv.y, 0.0))
                        if h.length > 0.15:
                            h = h * (0.15 / h.length)
                        dv = Vector((h.x, h.y, dv.z))
                        wpos = wpos + dv
                    desired_world = Matrix.Translation(wpos) @ wrot.to_matrix().to_4x4()
                    arm_pose[bn] = tw_inv @ desired_world
                else:
                    if parent is not None and parent in arm_pose:
                        arm_pose[bn] = arm_pose[parent] @ tg_rel_rest[bn]
                    else:
                        arm_pose[bn] = tg_rest_arm[bn].copy()
                if parent is not None and parent in arm_pose:
                    basis = (arm_pose[parent] @ tg_rel_rest[bn]).inverted() @ arm_pose[bn]
                else:
                    basis = tg_rest_arm[bn].inverted() @ arm_pose[bn]
                pb_t = tar.pose.bones[bn]
                if bn in delta:
                    q = safe_quat(basis)
                    if bn in prev_q and q.dot(prev_q[bn]) < 0.0:
                        q = -q
                    prev_q[bn] = q.copy()
                    pb_t.rotation_quaternion = q
                    pb_t.keyframe_insert("rotation_quaternion", frame=fi, group=bn)
                    if bn in SWING_ONLY_BONES:
                        # Rotation-only: never emit location/scale on the spine,
                        # neck or head bones.
                        pb_t.location = (0.0, 0.0, 0.0)
                        pb_t.scale = (1.0, 1.0, 1.0)
                    if bn == "pelvis":
                        loc = basis.to_translation()
                        pb_t.location = loc
                        pb_t.keyframe_insert("location", frame=fi, group=bn)
        # Cleanup source.
        tar.animation_data.action = None
        for o in new_objs:
            try:
                bpy.data.objects.remove(o, do_unlink=True)
            except Exception:
                pass
        for a in new_acts:
            try:
                bpy.data.actions.remove(a)
            except Exception:
                pass
        actions.append(act)
        print("[retarget] done %s in %.1fs" % (clip_name, time.time() - t0))

    # Stash every action on its own NLA track for glTF export.
    ad = tar.animation_data
    ad.action = None
    for act in actions:
        tr = ad.nla_tracks.new()
        tr.name = act.name
        try:
            strip = tr.strips.new(act.name, 0, act)
            strip.name = act.name
            try:
                if act.slots and strip.action_slot is None:
                    strip.action_slot = act.slots[0]
            except Exception:
                pass
        except Exception as e:
            print("[retarget] nla strip failed", act.name, e)
        tr.mute = True

    bpy.ops.object.select_all(action="DESELECT")
    tar.select_set(True)
    bpy.context.view_layer.objects.active = tar
    scene.render.fps = 30
    scene.frame_start = 0
    scene.frame_end = 2
    print("[retarget] exporting", out_path, "actions:", len(actions))
    bpy.ops.export_scene.gltf(
        filepath=out_path,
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
    print("[retarget] DONE actions", len(actions))


main()
