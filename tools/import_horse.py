"""Blender 5.3 headless horse pipeline for vk_triangle.

Imports the realistic rigged horse GLB, merges the four FBX animation clips
onto the GLB armature by joint name (world-delta rotation retarget), decimates
body meshes to a real-time budget (~36k tris) preserving UVs and the alpha-card
mane/tail, exports assets_src/rigged/horse_realistic/horse_realistic.glb, and
patches mane/tail materials to alphaMode MASK.

Usage:
  blender --background --python tools/import_horse.py -- \
      --glb build/horse_tmp/glb_files/rigged_horse_glb_file.glb \
      --anim-dir build/horse_tmp/fbx_files/animations \
      --out assets_src/rigged/horse_realistic/horse_realistic.glb
"""
import bpy  # pyright: ignore[reportMissingImports]
import json
import math
import os
import struct
import sys
import time
from mathutils import Matrix, Quaternion, Vector  # pyright: ignore[reportMissingImports]

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
Y_AXIS = Vector((0.0, 1.0, 0.0))

# FBX clip file -> exported action name (mapped to animIdle/Walk/Run/Eat in meta).
CLIP_MAP = [
    ("1.fbx", "horse_idle"),
    ("1(open_mouth).fbx", "horse_eat"),
    ("2.fbx", "horse_walk"),
    ("3.fbx", "horse_run"),
]


def parse_args():
    argv = sys.argv
    argv = argv[argv.index("--") + 1:] if "--" in argv else []
    out = {"glb": os.path.join(ROOT, "build", "horse_tmp", "glb_files", "rigged_horse_glb_file.glb"),
           "anim_dir": os.path.join(ROOT, "build", "horse_tmp", "fbx_files", "animations"),
           "out": os.path.join(ROOT, "assets_src", "rigged", "horse_realistic", "horse_realistic.glb"),
           "budget": 36000}
    i = 0
    while i < len(argv):
        a = argv[i]
        if a == "--glb" and i + 1 < len(argv):
            out["glb"] = argv[i + 1]; i += 2
        elif a == "--anim-dir" and i + 1 < len(argv):
            out["anim_dir"] = argv[i + 1]; i += 2
        elif a == "--out" and i + 1 < len(argv):
            out["out"] = argv[i + 1]; i += 2
        elif a == "--budget" and i + 1 < len(argv):
            out["budget"] = int(argv[i + 1]); i += 2
        else:
            i += 1
    return out


def safe_quat(mat):
    return mat.to_quaternion().normalized()


def q_conj(q):
    return q.conjugated()


def tri_count(ob):
    me = ob.data
    return sum(max(len(p.vertices) - 2, 0) for p in me.polygons)


def decimate_meshes(budget):
    protected_tokens = ("eye", "teeth", "tooth", "cornea", "pupil", "tongue")
    meshes = [o for o in bpy.data.objects if o.type == "MESH"]
    total = 0
    body = []
    for o in meshes:
        n = tri_count(o)
        lname = o.name.lower()
        if any(tok in lname for tok in protected_tokens):
            print("[horse] keep %s: %d tris (protected)" % (o.name, n))
            continue
        body.append(o)
        total += n
    print("[horse] body tris before decimation: %d across %d meshes (budget %d)" %
          (total, len(body), budget))
    if total <= budget or total <= 0:
        return
    ratio = float(budget) / float(total)
    for o in body:
        before = tri_count(o)
        mod = o.modifiers.new(name="HorseDecimate", type='DECIMATE')
        mod.ratio = max(ratio, 0.01)
        mod.use_collapse_triangulate = True
        try:
            bpy.context.view_layer.objects.active = o
            o.select_set(True)
            bpy.ops.object.modifier_move_to_index(modifier=mod.name, index=0)
            bpy.ops.object.modifier_apply(modifier=mod.name)
        except Exception as e:
            print("[horse] decimate apply failed on %s: %s" % (o.name, e))
        finally:
            o.select_set(False)
        after = tri_count(o)
        print("[horse] decimated %s: %d -> %d tris" % (o.name, before, after))
    total_after = sum(tri_count(o) for o in body)
    print("[horse] body tris after decimation: %d" % total_after)


def patch_glb_materials(out_path):
    """Force alphaMode MASK on mane/tail/hair materials inside the exported GLB."""
    with open(out_path, "rb") as f:
        data = bytearray(f.read())
    magic, version, length = struct.unpack_from("<III", data, 0)
    if magic != 0x46546C67:
        print("[horse] not a GLB, skipping material patch")
        return
    json_len, json_type = struct.unpack_from("<II", data, 12)
    if json_type != 0x4E4F534A:
        return
    json_bytes = bytes(data[20:20 + json_len])
    doc = json.loads(json_bytes.decode("utf-8"))
    changed = 0
    for mat in doc.get("materials", []):
        name = str(mat.get("name", "")).lower()
        if any(tok in name for tok in ("mane", "tail", "hair", "fur")):
            if mat.get("alphaMode") != "MASK":
                mat["alphaMode"] = "MASK"
                mat["alphaCutoff"] = 0.4
                changed += 1
                print("[horse] material '%s' -> alphaMode MASK" % mat.get("name", ""))
    if changed == 0:
        return
    new_json = json.dumps(doc, separators=(",", ":")).encode("utf-8")
    pad = (4 - (len(new_json) % 4)) % 4
    new_json += b" " * pad
    rest = bytes(data[20 + json_len:])
    total = 12 + 8 + len(new_json) + len(rest)
    out = bytearray()
    out += struct.pack("<III", 0x46546C67, version, total)
    out += struct.pack("<II", len(new_json), 0x4E4F534A)
    out += new_json
    out += rest
    with open(out_path, "wb") as f:
        f.write(out)
    print("[horse] patched %d material(s) to MASK" % changed)


def main():
    args = parse_args()
    t_start = time.time()
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    scene.render.fps = 30

    # ---- 1. Import the rigged horse GLB ----
    bpy.ops.import_scene.gltf(filepath=args["glb"])
    armatures = [o for o in bpy.data.objects if o.type == "ARMATURE"]
    if not armatures:
        print("[horse] ERROR: no armature in GLB")
        return
    tar = max(armatures, key=lambda a: len(a.data.bones))
    meshes = [o for o in bpy.data.objects if o.type == "MESH"]
    print("[horse] target armature '%s': %d bones, %d meshes" %
          (tar.name, len(tar.data.bones), len(meshes)))
    print("[horse] sample bones:", [b.name for b in list(tar.data.bones)[:12]])

    # ---- 1b. Normalize the horse height to a realistic ~1.85 m ----
    zmin = 1e9
    zmax = -1e9
    for o in meshes:
        for c in o.bound_box:
            w = o.matrix_world @ Vector(c)
            zmin = min(zmin, w.z)
            zmax = max(zmax, w.z)
    height = zmax - zmin
    print("[horse] imported height %.3f m" % height)
    if height > 0.01:
        factor = 1.85 / height
        if abs(factor - 1.0) > 0.05:
            print("[horse] normalizing scale by %.4f" % factor)
            scale_m = Matrix.Scale(factor, 4)
            for o in bpy.data.objects:
                if o.parent is None:
                    o.matrix_world = scale_m @ o.matrix_world
            bpy.context.view_layer.update()
            bpy.ops.object.select_all(action='DESELECT')
            for o in ([tar] + meshes):
                o.select_set(True)
            bpy.context.view_layer.objects.active = tar
            try:
                bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
            except Exception as e:
                print("[horse] transform_apply failed:", e)
            bpy.ops.object.select_all(action='DESELECT')
            ymin2 = 1e9
            ymax2 = -1e9
            for o in meshes:
                for c in o.bound_box:
                    w = o.matrix_world @ Vector(c)
                    ymin2 = min(ymin2, w.z)
                    ymax2 = max(ymax2, w.z)
            print("[horse] normalized height %.3f m" % (ymax2 - ymin2))

    # ---- 2. Decimate body meshes to the real-time budget ----
    decimate_meshes(args["budget"])

    # ---- 3. Retarget FBX clips onto the GLB armature ----
    tar.animation_data_create()
    for pb in tar.pose.bones:
        pb.rotation_mode = "QUATERNION"
    tw = tar.matrix_world.copy()
    tw_inv = tw.inverted()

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
    tg_order = [b.name for b in tar.data.bones]

    actions = []
    for (filename, clip_name) in CLIP_MAP:
        path = os.path.join(args["anim_dir"], filename)
        if not os.path.isfile(path):
            print("[horse] missing clip", path)
            continue
        t0 = time.time()
        before_objs = set(o.name for o in bpy.data.objects)
        before_acts = set(a.name for a in bpy.data.actions)
        try:
            bpy.ops.import_scene.fbx(filepath=path)
        except Exception as e:
            print("[horse] FBX import failed", filename, e)
            continue
        new_objs = [o for o in bpy.data.objects if o.name not in before_objs]
        new_acts = [a for a in bpy.data.actions if a.name not in before_acts]
        src = None
        for o in new_objs:
            if o.type == "ARMATURE":
                src = o
                break
        if src is None or not new_acts:
            print("[horse] skip clip (no armature/action)", filename)
            for o in new_objs:
                bpy.data.objects.remove(o, do_unlink=True)
            continue
        src_action = src.animation_data.action if src.animation_data else new_acts[0]
        src_fps = float(scene.render.fps) if scene.render.fps > 1 else 30.0
        fr0, fr1 = float(src_action.frame_range[0]), float(src_action.frame_range[1])
        duration = max((fr1 - fr0) / src_fps, 1.0 / 30.0)
        n_frames = max(2, int(round(duration * 30.0)) + 1)
        print("[horse] clip %s (%s): frames %.0f..%.0f fps %.0f dur %.2fs -> %d frames @30" %
              (clip_name, filename, fr0, fr1, src_fps, duration, n_frames))
        src_w = src.matrix_world.copy()
        src_bones = {b.name: b for b in src.data.bones}
        common = [(bn, src_bones[bn], tar.data.bones[bn]) for bn in src_bones if bn in tar.data.bones]
        print("[horse] common bones: %d / src %d / target %d" %
              (len(common), len(src_bones), len(tar.data.bones)))
        src_rest_rot = {}
        src_rest_pos = {}
        for (bn, sb, tbone) in common:
            wm = src_w @ sb.matrix_local
            src_rest_rot[bn] = safe_quat(wm)
            src_rest_pos[bn] = wm.to_translation()
        src_pose_bones = {bn: src.pose.bones[bn] for (bn, sb, tb) in common if bn in src.pose.bones}

        # Sample all frames into pose rotations first (find animated bones).
        samples = []  # list of dict target_bone -> world delta quaternion
        animated = set()
        ref_rot = {}
        for fi in range(n_frames):
            tsec = fi / 30.0
            sframe = fr0 + tsec * src_fps
            base = math.floor(sframe)
            scene.frame_set(int(base), subframe=float(sframe - base))
            bpy.context.view_layer.update()
            delta = {}
            for (bn, sb, tb) in common:
                pb = src_pose_bones.get(bn)
                if pb is None:
                    continue
                pose_q = safe_quat(src_w @ pb.matrix)
                if fi == 0:
                    # Reference pose = first frame of the clip, so frame 0 maps
                    # exactly onto the GLB rest pose (no rest-pose mismatch).
                    ref_rot[bn] = pose_q
                    delta[bn] = Quaternion()
                    continue
                D = pose_q @ q_conj(ref_rot[bn])
                if abs(D.w) < 0.9999995:
                    animated.add(bn)
                delta[bn] = D
            samples.append(delta)

        act = bpy.data.actions.new(clip_name)
        tar.animation_data.action = act
        try:
            slot = act.slots.new(id_type='OBJECT', name=clip_name)
            tar.animation_data.action_slot = slot
        except Exception:
            pass
        prev_q = {}
        anim_set = set(animated)
        print("[horse] animated joints: %d" % len(anim_set))
        for fi in range(n_frames):
            delta = samples[fi]
            arm_pose = {}
            # Compute world rotations for animated targets; non-animated bones
            # inherit rest pose transforms.
            for bn in tg_order:
                parent = tg_parent[bn]
                if bn in anim_set:
                    d = delta.get(bn)
                    if d is None:
                        # source lacks this bone: keep rest pose relative to parent
                        if parent is not None and parent in arm_pose:
                            arm_pose[bn] = arm_pose[parent] @ tg_rel_rest[bn]
                        else:
                            arm_pose[bn] = tg_rest_arm[bn].copy()
                    else:
                        wrot = d @ tg_rest_world_rot[bn]
                        desired_world = Matrix.Translation(tg_rest_world_pos[bn]) @ wrot.to_matrix().to_4x4()
                        arm_pose[bn] = tw_inv @ desired_world
                else:
                    if parent is not None and parent in arm_pose:
                        arm_pose[bn] = arm_pose[parent] @ tg_rel_rest[bn]
                    else:
                        arm_pose[bn] = tg_rest_arm[bn].copy()
                if bn in anim_set:
                    if parent is not None and parent in arm_pose:
                        basis = (arm_pose[parent] @ tg_rel_rest[bn]).inverted() @ arm_pose[bn]
                    else:
                        basis = tg_rest_arm[bn].inverted() @ arm_pose[bn]
                    q = safe_quat(basis)
                    if bn in prev_q and q.dot(prev_q[bn]) < 0.0:
                        q = -q
                    prev_q[bn] = q.copy()
                    pb_t = tar.pose.bones[bn]
                    pb_t.rotation_quaternion = q
                    pb_t.keyframe_insert("rotation_quaternion", frame=fi, group=bn)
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
        print("[horse] clip %s done in %.1fs" % (clip_name, time.time() - t0))

    # ---- 4. Stash actions on NLA tracks and export ----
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
            print("[horse] nla strip failed", act.name, e)
        tr.mute = True

    bpy.ops.object.select_all(action="DESELECT")
    tar.select_set(True)
    for o in bpy.data.objects:
        if o.type == "MESH":
            o.select_set(True)
    bpy.context.view_layer.objects.active = tar
    scene.render.fps = 30
    scene.frame_start = 0
    scene.frame_end = 2
    os.makedirs(os.path.dirname(args["out"]), exist_ok=True)
    print("[horse] exporting", args["out"], "actions:", len(actions))
    bpy.ops.export_scene.gltf(
        filepath=args["out"],
        export_format="GLB",
        use_selection=True,
        export_animations=True,
        export_animation_mode="NLA_TRACKS",
        export_force_sampling=True,
        export_frame_range=False,
        export_optimize_animation_size=False,
        export_anim_single_armature=True,
        export_skins=True,
        export_morph=False,
        export_materials="EXPORT",
        export_cameras=False,
        export_lights=False,
    )
    patch_glb_materials(args["out"])
    print("[horse] DONE in %.1fs, total tris: %d" %
          (time.time() - t_start, sum(tri_count(o) for o in bpy.data.objects if o.type == "MESH")))


main()
