"""Export the D:/assets male bare arms (malehand_low.fbx) as first-person game
assets for "The Medieval Experience": left/right bare arm meshes in metres with
a canonical palm frame (origin at the palm centre, +X toward the shoulder,
+Z out of the palm, +Y across the palm) and cylindrical skin UVs.

Run: blender --background --factory-startup --python tools/export_male_arms.py
"""
import bpy  # pyright: ignore[reportMissingImports]
import math
import os

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = "D:/assets/malehand_low.fbx"
OUT_DIR = os.path.join(ROOT, "projects", "the_medieval_experience", "assets", "hands")
os.makedirs(OUT_DIR, exist_ok=True)

bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.fbx(filepath=SRC)
objs = [o for o in bpy.data.objects if o.type == "MESH"]
bpy.context.view_layer.objects.active = objs[0]
bpy.ops.object.select_all(action="DESELECT")
for o in objs:
    o.select_set(True)
bpy.ops.object.join()
obj = bpy.context.view_layer.objects.active
bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
me = obj.data

# Split into connected components, classify by mean X (left = +X).
import bmesh  # pyright: ignore[reportMissingImports]
bm = bmesh.new()
bm.from_mesh(me)
bm.verts.ensure_lookup_table()
seen = set()
comps = []
for v in bm.verts:
    if v.index in seen:
        continue
    stack = [v]
    seen.add(v.index)
    comp = []
    while stack:
        cur = stack.pop()
        comp.append(cur.index)
        for e in cur.link_edges:
            o = e.other_vert(cur)
            if o.index not in seen:
                seen.add(o.index)
                stack.append(o)
    comps.append(comp)
comps.sort(key=len, reverse=True)
print("COMPONENTS", [len(c) for c in comps[:6]])
bm.free()

# Assign faces to the two biggest components, separately.
import numpy as np
verts = np.array([tuple(v.co) for v in me.vertices])
comp_of = {}
for ci, comp in enumerate(comps[:2]):
    for vi in comp:
        comp_of[vi] = ci

for ci, side in ((0, "r"), (1, "l")):
    vids = [vi for vi, c in comp_of.items() if c == ci]
    pts = verts[vids]
    cx = pts[:, 0].mean()
    # Reclassify using actual side: mean X sign (+X is the left arm).
    if (cx > 0 and side == "r") or (cx < 0 and side == "l"):
        pass
    zs = pts[:, 2]
    zhi, zlo = np.percentile(zs, 96), np.percentile(zs, 4)
    shoulder = pts[zs >= zhi].mean(axis=0)
    finger = pts[zs <= zlo].mean(axis=0)
    axis = shoulder - finger
    axis /= np.linalg.norm(axis)
    s = (pts - finger) @ axis
    hand_sel = (s >= 0.04) & (s <= 0.17)
    hand = pts[hand_sel]
    palm = hand.mean(axis=0)
    # 2D covariance of the hand region perpendicular to the arm axis.
    rel = hand - palm
    perp = rel - np.outer(rel @ axis, axis)
    cov = perp.T @ perp
    w, vec = np.linalg.eigh(cov)
    normal = vec[:, 0]
    normal /= np.linalg.norm(normal)
    # Palmar side: the fingertips sit slightly on the palm side.
    if np.dot(finger - palm, normal) < 0:
        normal = -normal
    xa = axis
    za = normal
    ya = np.cross(za, xa)
    ya /= np.linalg.norm(ya)
    # Orthonormalise Z against X.
    za = np.cross(xa, ya)
    za /= np.linalg.norm(za)
    along = (pts - palm) @ xa
    print(side, "shoulder", np.round(shoulder, 3), "finger", np.round(finger, 3),
          "palm", np.round(palm, 3), "normal", np.round(normal, 3),
          "len", round(float(along.min()), 3), round(float(along.max()), 3))

    # Collect triangles whose vertices all belong to this component.
    tris = []
    for poly in me.polygons:
        if all(comp_of.get(vi, -1) == ci for vi in poly.vertices):
            tris.append(list(poly.vertices))

    out_lines = ["# The Medieval Experience - bare %s arm (malehand_low.fbx)\n" % side,
                 "# palm centre at origin, +X toward shoulder, +Z out of palm\n"]
    vt_index = {}
    vts = []
    vn_index = {}
    vns = []
    v_index = {}

    def local(vi):
        if vi not in v_index:
            p = (verts[vi] - palm) @ xa, (verts[vi] - palm) @ ya, (verts[vi] - palm) @ za
            v_index[vi] = len(v_index) + 1
            out_lines.append("v %.5f %.5f %.5f\n" % p)
            n = np.array(tuple(me.vertices[vi].normal))
            nv = np.array((n @ xa, n @ ya, n @ za))
            ln = np.linalg.norm(nv)
            if ln > 1e-8:
                nv /= ln
            vn_index[vi] = len(vn_index) + 1
            vns.append("vn %.4f %.4f %.4f\n" % tuple(nv))
        return v_index[vi], vn_index[vi]

    def cyl_uv(vi):
        p = verts[vi] - palm
        x, y, z = p @ xa, p @ ya, p @ za
        ang = math.atan2(z, y)
        u = float(ang / (2.0 * math.pi) + 0.5)
        v = float(min(0.98, max(0.02, (x + 0.24) / 0.95)))
        return u, v

    faces = []
    for tri in tris:
        corners = []
        us = []
        for vi in tri:
            idx, nidx = local(vi)
            u, v = cyl_uv(vi)
            corners.append([idx, None, nidx])
            us.append(u)
        if max(us) - min(us) > 0.5:
            us = [u + 1.0 if u < 0.5 else u for u in us]
        for k in range(3):
            key = (round(us[k], 4), round(cyl_uv(tri[k])[1], 4))
            if key not in vt_index:
                vt_index[key] = len(vts) + 1
                vts.append("vt %.4f %.4f\n" % (us[k], cyl_uv(tri[k])[1]))
            corners[k][1] = vt_index[key]
        faces.append(corners)
    out_lines += vts
    out_lines += vns
    for c in faces:
        out_lines.append("f %d/%d/%d %d/%d/%d %d/%d/%d\n" % (
            c[0][0], c[0][1], c[0][2], c[1][0], c[1][1], c[1][2], c[2][0], c[2][1], c[2][2]))
    real_side = "l" if cx > 0 else "r"
    path = os.path.join(OUT_DIR, "male_arm_%s.obj" % real_side)
    with open(path, "w") as f:
        f.writelines(out_lines)
    print("WROTE", path, "verts", len(v_index), "tris", len(faces))
