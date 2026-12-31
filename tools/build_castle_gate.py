"""Build zzzz_castle_gate: a dressed-stone round-arched portal with a closed oak double gate,
installed in the keep gatehouse's pointed-arch opening (which otherwise reads as an empty
'V-shaped hole'). Run inside Blender:

  blender --background --python tools/build_castle_gate.py

Why a portal: the keep model's gateway opening is a narrow pointed ogive, so any gate filling
it reads as a triangle. This asset adds a stone portal plate in front of the facade (dressed
blocks, matching the keep's 'Castle Wall No Rocks' texture) with a ROUND-ARCHED doorway cut
through it - raised arch ring (voussoirs), jamb pilasters, plinth blocks and a keystone - and
hangs a closed timber double gate (rounded arch top, weathered oak planks, raised frame,
wrought-iron hinge straps with pointed tips and studs, lock escutcheon, ring pulls) inside it.

Asset coords (Blender, metres): X across (0 = centre seam), Y depth (negative = proud toward
the camera/south, positive = into the wall), Z height (0 = ground).
Writes assets_src/packs/zzzz_castle_gate/castle_gate.glb + meta + updates medieval_assets.json.
"""
import json
import math
import os
import random
import struct

import bmesh
import bpy

ROOT = 'C:/Users/sammy/Documents/Ny mapp (3)'
TEX = os.path.join(ROOT, 'build', 'tests', 'castle_tex')
PACK = os.path.join(ROOT, 'assets_src', 'packs', 'zzzz_castle_gate')
GLB = os.path.join(PACK, 'castle_gate.glb')
META = os.path.join(PACK, 'zzzz_castle_gate.meta.json')
MANIFEST = os.path.join(ROOT, 'build', 'tests', 'medieval_assets.json')

# portal geometry (asset-local heights above ground)
PORTAL_HALF = 1.10
PORTAL_TOP = 2.27
HOLE_R = 0.86          # round-arch opening radius / half width
HOLE_SPRING = 1.22     # springing height of the round arch
PORTAL_BACK = 0.02     # sits flush on the keep facade plane
PORTAL_FRONT = -0.070  # proud of the facade
RING_FRONT = -0.115    # raised voussoir ring / jamb pilasters
PLINTH_FRONT = -0.150

# door geometry
DOOR_R = HOLE_R + 0.03
DOOR_SPRING = HOLE_SPRING
SEAM = 0.012
NB = 4
GAP = 0.014
BOARD_BACK = 0.105
PANEL_FRONT = 0.10
PANEL_BACK = 0.13
FRAME_FRONT = -0.060
FRAME_BACK = 0.040
IRON_FRONT = -0.086
IRON_BACK = -0.056
RIB_W = 0.085
STRAP_Z = (0.44, 1.02, 1.60)


def main():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    verts = []
    faces = []
    fuv = []
    fmat = []
    rng = random.Random(771)
    WOOD, IRON, STONE = 0, 1, 2

    def emit(vlist, flist, uvfn, mat):
        b = len(verts)
        verts.extend(vlist)
        for f in flist:
            faces.append(tuple(b + i for i in f))
            fuv.append([uvfn(vlist[i]) for i in f])
            fmat.append(mat)

    def uv_plank(co):
        return (co[2] * 1.15 + 0.37, co[0] * 1.9 + 0.21)

    def uv_hbeam(co):
        return (co[0] * 1.15 + 0.13, co[2] * 1.9 + 0.57)

    def uv_iron(co):
        return (co[0] * 2.4 + co[2] * 0.9, co[2] * 2.4 - co[0] * 0.6)

    def uv_stone(co):
        return (co[0] * 0.95 + 0.11, co[2] * 0.95 + 0.23)

    def uv_stone_arch(co, ang):
        return (ang * HOLE_R * 0.95 + 0.4, (math.hypot(co[0], co[2] - HOLE_SPRING)) * 0.95)

    def add_box(x0, x1, y0, y1, z0, z1, mat, uvfn):
        if x0 > x1:
            x0, x1 = x1, x0
        v = [(x0, y0, z0), (x1, y0, z0), (x1, y1, z0), (x0, y1, z0),
             (x0, y0, z1), (x1, y0, z1), (x1, y1, z1), (x0, y1, z1)]
        f = [(0, 1, 5, 4), (2, 3, 7, 6), (3, 0, 4, 7), (1, 2, 6, 5), (3, 2, 1, 0), (4, 5, 6, 7)]
        emit(v, f, uvfn, mat)

    def add_prism(xa, xb, ya, yb, ha, hb, zb, mat, uvfn):
        if xa > xb:
            xa, xb = xb, xa
        v = [(xa, ya, zb), (xb, ya, zb), (xb, yb, zb), (xa, yb, zb),
             (xa, ya, ha), (xb, ya, hb), (xb, yb, hb), (xa, yb, ha)]
        f = [(0, 1, 5, 4), (2, 3, 7, 6), (3, 0, 4, 7), (1, 2, 6, 5), (3, 2, 1, 0), (4, 5, 6, 7)]
        emit(v, f, uvfn, mat)

    def add_plate(poly, yf, yb, mat, uvfn):
        n = len(poly)
        vf = [(p[0], yf, p[1]) for p in poly]
        vb = [(p[0], yb, p[1]) for p in poly]
        fl = [(0, 1, 2) if n == 3 else (0, 1, 2, 3)]
        emit(vf, fl, uvfn, mat)
        emit(list(reversed(vb)), [tuple(reversed(fl[0]))], uvfn, mat)
        side = []
        for i in range(n):
            j = (i + 1) % n
            side.append((i, j, n + j, n + i))
        emit(vf + vb, side, uvfn, mat)

    def add_ring(cx, cy, cz, major, minor, mat, seg=18, sides=6):
        b = len(verts)
        ringv = []
        for i in range(seg):
            a = 2.0 * math.pi * i / seg
            dx, dz = math.cos(a), math.sin(a)
            for j in range(sides):
                t = 2.0 * math.pi * j / sides
                rad = major + minor * math.cos(t)
                ringv.append((cx + dx * rad, cy + minor * math.sin(t), cz + dz * rad))
        verts.extend(ringv)
        rf = []
        for i in range(seg):
            i2 = (i + 1) % seg
            for j in range(sides):
                j2 = (j + 1) % sides
                rf.append((b + i * sides + j, b + i2 * sides + j,
                           b + i2 * sides + j2, b + i * sides + j2))
        faces.extend(rf)
        for f in rf:
            fuv.append([uv_iron(ringv[k - b]) for k in f])
            fmat.append(mat)

    # ---------------------------------------------------------------- stone portal plate
    # Vertical strip mesh: strips across X, solid below PORTAL_TOP except the round-arch hole.
    def arch_z(x):
        return HOLE_SPRING + math.sqrt(max(HOLE_R * HOLE_R - x * x, 0.0))

    NS = 56
    xs = [-PORTAL_HALF + 2.0 * PORTAL_HALF * i / NS for i in range(NS + 1)]
    for i in range(NS):
        x0, x1 = xs[i], xs[i + 1]
        in0 = abs(x0) < HOLE_R - 1e-6
        in1 = abs(x1) < HOLE_R - 1e-6
        if not in0 and not in1:
            add_box(x0, x1, PORTAL_FRONT, PORTAL_BACK, 0.0, PORTAL_TOP, STONE, uv_stone)
        else:
            z0 = arch_z(x0) if in0 else 0.0
            z1 = arch_z(x1) if in1 else 0.0
            if abs(x0) < HOLE_R - 1e-6 and abs(x1) < HOLE_R - 1e-6:
                add_box(x0, x1, PORTAL_FRONT, PORTAL_BACK, max(z0, z1) - 0.004, PORTAL_TOP, STONE, uv_stone)
            else:
                # transition strip beside the springing: stone from 0 up, hole only above arch
                xa, xb = (x0, x1) if abs(x0) < abs(x1) else (x1, x0)
                za = arch_z(max(-HOLE_R, min(HOLE_R, xa)))
                # lower solid part
                add_box(x0, x1, PORTAL_FRONT, PORTAL_BACK, 0.0, HOLE_SPRING, STONE, uv_stone)
                add_box(x0, x1, PORTAL_FRONT, PORTAL_BACK, max(za, HOLE_SPRING) - 0.004, PORTAL_TOP,
                        STONE, uv_stone)
    # arch soffit reveal (inside face of the round hole) and jamb reveals
    NA = 40
    for i in range(NA):
        a0 = math.pi * i / NA
        a1 = math.pi * (i + 1) / NA
        p0 = (HOLE_R * math.cos(a0), HOLE_SPRING + HOLE_R * math.sin(a0))
        p1 = (HOLE_R * math.cos(a1), HOLE_SPRING + HOLE_R * math.sin(a1))
        v = [(p0[0], PORTAL_FRONT, p0[1]), (p1[0], PORTAL_FRONT, p1[1]),
             (p1[0], PORTAL_BACK, p1[1]), (p0[0], PORTAL_BACK, p0[1])]
        emit(v, [(0, 1, 2, 3)], uv_stone, STONE)
    for sx in (-1.0, 1.0):
        add_box(sx * HOLE_R, sx * (HOLE_R + 0.001), PORTAL_BACK, PORTAL_FRONT, 0.0, HOLE_SPRING,
                STONE, uv_stone)

    # raised voussoir arch ring (from r = HOLE_R to HOLE_R + 0.15) + jamb pilasters + plinths
    RING_OUT = HOLE_R + 0.145
    for i in range(NA):
        a0 = math.pi * i / NA
        a1 = math.pi * (i + 1) / NA
        # alternate voussoir lengths slightly for a dressed-block rhythm
        ro = RING_OUT + (0.022 if i % 2 == 0 else 0.0)
        q = []
        for a in (a0, a1):
            for r in (HOLE_R - 0.005, ro):
                q.append((math.cos(a) * r, HOLE_SPRING + math.sin(a) * r))
        # q order: (a0 in), (a0 out), (a1 in), (a1 out)
        v = [(q[0][0], RING_FRONT, q[0][1]), (q[1][0], RING_FRONT, q[1][1]),
             (q[3][0], RING_FRONT, q[3][1]), (q[2][0], RING_FRONT, q[2][1]),
             (q[0][0], PORTAL_FRONT + 0.006, q[0][1]), (q[1][0], PORTAL_FRONT + 0.006, q[1][1]),
             (q[3][0], PORTAL_FRONT + 0.006, q[3][1]), (q[2][0], PORTAL_FRONT + 0.006, q[2][1])]
        f = [(0, 1, 2, 3), (7, 6, 5, 4), (0, 4, 5, 1), (1, 5, 6, 2), (2, 6, 7, 3), (3, 7, 4, 0)]
        b = len(verts)
        verts.extend(v)
        for face in f:
            faces.append(tuple(b + k for k in face))
            fuv.append([uv_stone_arch(v[k], 0.5 * (a0 + a1)) for k in face])
            fmat.append(STONE)
    for sx in (-1.0, 1.0):
        # jamb pilaster
        add_box(sx * (HOLE_R - 0.005), sx * RING_OUT, RING_FRONT, PORTAL_FRONT + 0.006, 0.16,
                HOLE_SPRING + 0.02, STONE, uv_stone)
        # plinth block
        add_box(sx * (HOLE_R - 0.035), sx * (RING_OUT + 0.02), PLINTH_FRONT, PORTAL_FRONT + 0.006,
                0.0, 0.17, STONE, uv_stone)
    # keystone
    add_box(-0.085, 0.085, RING_FRONT - 0.02, PORTAL_FRONT + 0.006, HOLE_SPRING + HOLE_R - 0.06,
            PORTAL_TOP + 0.06, STONE, uv_stone)

    # ---------------------------------------------------------------- round-arched oak gate
    def h_door(x):
        ax = min(abs(x), DOOR_R - 1e-4)
        return DOOR_SPRING + math.sqrt(max(DOOR_R * DOOR_R - ax * ax, 0.0))

    def add_arch_band(radius_in, radius_out, yf, yb, mat, uvfn_arch, seg=28):
        for i in range(seg):
            a0 = 0.5 * math.pi * i / seg
            a1 = 0.5 * math.pi * (i + 1) / seg
            q = []
            for a in (a0, a1):
                for r in (radius_in, radius_out):
                    q.append((math.cos(a) * r, DOOR_SPRING + math.sin(a) * r))
            v = [(q[0][0], yf, q[0][1]), (q[1][0], yf, q[1][1]),
                 (q[3][0], yf, q[3][1]), (q[2][0], yf, q[2][1]),
                 (q[0][0], yb, q[0][1]), (q[1][0], yb, q[1][1]),
                 (q[3][0], yb, q[3][1]), (q[2][0], yb, q[2][1])]
            f = [(0, 1, 2, 3), (7, 6, 5, 4), (0, 4, 5, 1), (1, 5, 6, 2), (2, 6, 7, 3), (3, 7, 4, 0)]
            b = len(verts)
            verts.extend(v)
            for face in f:
                faces.append(tuple(b + k for k in face))
                fuv.append([uvfn_arch(v[k], 0.5 * (a0 + a1)) for k in face])
                fmat.append(mat)

    def uv_rib_wood(co, ang):
        return (ang * DOOR_R * 1.15 + 0.17, math.hypot(co[0], co[2] - DOOR_SPRING) * 1.9 + 0.31)

    w_col = (DOOR_R - SEAM) / NB
    for sgn in (1.0, -1.0):
        # backing panel
        for k in range(NB):
            add_prism(sgn * (SEAM + k * w_col), sgn * (SEAM + (k + 1) * w_col),
                      PANEL_FRONT, PANEL_BACK, DOOR_SPRING, DOOR_SPRING, 0.0, WOOD, uv_plank)
        # vertical weathered-oak planks (rectangular part) + arch fan boards above springing
        for k in range(NB):
            x0 = SEAM + k * w_col + GAP * 0.5
            x1 = SEAM + (k + 1) * w_col - GAP * 0.5
            yf = rng.uniform(0.0, 0.022)
            add_prism(sgn * x0, sgn * x1, yf, BOARD_BACK, DOOR_SPRING, DOOR_SPRING, 0.0,
                      WOOD, uv_plank)
            # fan board above the springing, top follows the round arch
            xa = x0
            xb = x1
            if xb > DOOR_R - 0.004:
                xb = DOOR_R - 0.004
            add_prism(sgn * xa, sgn * xb, yf, BOARD_BACK, h_door(xa) - 0.003, h_door(xb) - 0.003,
                      DOOR_SPRING - 0.004, WOOD, uv_plank)
        # raised frame: sill rail, lock rail, seam stile, outer stile
        add_box(sgn * (SEAM + 0.004), sgn * (DOOR_R - 0.018), FRAME_FRONT, FRAME_BACK, 0.035, 0.265,
                WOOD, uv_hbeam)
        add_box(sgn * (SEAM + 0.004), sgn * (DOOR_R - 0.018), FRAME_FRONT, FRAME_BACK, 0.92, 1.13,
                WOOD, uv_hbeam)
        add_box(sgn * 0.014, sgn * 0.13, FRAME_FRONT, FRAME_BACK, 0.265, DOOR_SPRING + 0.02,
                WOOD, uv_plank)
        add_box(sgn * (DOOR_R - 0.125), sgn * (DOOR_R - 0.015), FRAME_FRONT, FRAME_BACK, 0.265,
                DOOR_SPRING + 0.02, WOOD, uv_plank)
        # arched head rib (wood) + iron arch band with studs along the round arch
        add_arch_band(DOOR_R - RIB_W, DOOR_R - 0.002, FRAME_FRONT + 0.004, FRAME_BACK, WOOD,
                      uv_rib_wood)
        add_arch_band(DOOR_R - RIB_W - 0.012, DOOR_R, IRON_FRONT, IRON_BACK, IRON,
                      lambda co, a: uv_iron(co))
        for i in range(1, 8):
            a = 0.5 * math.pi * i / 8
            xs_ = math.cos(a) * (DOOR_R - RIB_W * 0.5)
            zs_ = DOOR_SPRING + math.sin(a) * (DOOR_R - RIB_W * 0.5)
            add_box(sgn * (xs_ - 0.02), sgn * (xs_ + 0.02), IRON_FRONT - 0.018, IRON_FRONT + 0.003,
                    zs_ - 0.02, zs_ + 0.02, IRON, uv_iron)
        # wrought-iron hinge straps with pointed tips + studs
        for zs in STRAP_Z:
            xo = DOOR_R - 0.012
            xt = 0.20
            add_box(sgn * (xt + 0.12), sgn * xo, IRON_FRONT, IRON_BACK, zs - 0.044, zs + 0.044,
                    IRON, uv_iron)
            tip = [(sgn * xt, zs), (sgn * (xt + 0.13), zs - 0.044), (sgn * (xt + 0.13), zs + 0.044)]
            add_plate(tip, IRON_FRONT, IRON_BACK, IRON, uv_iron)
            xs_ = xt + 0.24
            while xs_ < xo - 0.05:
                add_box(sgn * (xs_ - 0.022), sgn * (xs_ + 0.022), IRON_FRONT - 0.020, IRON_FRONT + 0.004,
                        zs - 0.022, zs + 0.022, IRON, uv_iron)
                xs_ += 0.155
        # stud rows on the seam stile and sill rail
        for zz in (0.42, 0.66, 0.86):
            add_box(sgn * 0.058, sgn * 0.10, IRON_FRONT - 0.012, IRON_FRONT + 0.004,
                    zz - 0.021, zz + 0.021, IRON, uv_iron)
        for xx in (0.30, 0.52, 0.72):
            add_box(sgn * (xx - 0.021), sgn * (xx + 0.021), IRON_FRONT - 0.012, IRON_FRONT + 0.004,
                    0.128, 0.172, IRON, uv_iron)
        # boss plate + hanging ring pull
        bx = sgn * 0.255
        add_box(bx - 0.058, bx + 0.058, IRON_FRONT - 0.016, FRAME_BACK, 1.03, 1.16, IRON, uv_iron)
        add_ring(bx, IRON_FRONT - 0.022, 0.975, 0.098, 0.024, IRON)
        # iron corner plate on the outer stile foot
        add_box(sgn * (DOOR_R - 0.085), sgn * (DOOR_R - 0.015), IRON_FRONT, IRON_BACK, 0.035, 0.265,
                IRON, uv_iron)
    # lock escutcheon across the seam
    add_box(-0.165, 0.165, IRON_FRONT - 0.014, IRON_BACK, 0.975, 1.225, IRON, uv_iron)
    add_box(-0.048, 0.048, IRON_FRONT - 0.028, IRON_FRONT - 0.012, 1.06, 1.14, IRON, uv_iron)

    mesh = bpy.data.meshes.new('castle_gate')
    mesh.from_pydata(verts, [], faces)
    mesh.validate()
    mesh.update()

    def make_mat(name, base_path, nor_path, metallic, rough):
        mat = bpy.data.materials.new(name)
        mat.use_nodes = True
        mat.use_backface_culling = False
        nt = mat.node_tree
        bsdf = nt.nodes.get('Principled BSDF')
        img = nt.nodes.new('ShaderNodeTexImage')
        img.image = bpy.data.images.load(base_path)
        nt.links.new(img.outputs['Color'], bsdf.inputs['Base Color'])
        if nor_path:
            nimg = nt.nodes.new('ShaderNodeTexImage')
            nimg.image = bpy.data.images.load(nor_path)
            nimg.image.colorspace_settings.name = 'Non-Color'
            nmap = nt.nodes.new('ShaderNodeNormalMap')
            nt.links.new(nimg.outputs['Color'], nmap.inputs['Color'])
            nt.links.new(nmap.outputs['Normal'], bsdf.inputs['Normal'])
        bsdf.inputs['Metallic'].default_value = metallic
        bsdf.inputs['Roughness'].default_value = rough
        return mat

    wood = make_mat('gate_wood', os.path.join(TEX, '10_Wood_Weathered_Base_Color.jpg'),
                    os.path.join(TEX, '09_Wood_Weathered_Normal_OpenGL.jpg'), 0.0, 0.82)
    iron = make_mat('gate_iron', os.path.join(TEX, '24_Iron_Base_Color.jpg'),
                    os.path.join(TEX, '23_Iron_Normal_OpenGL.jpg'), 0.78, 0.52)
    stone = make_mat('gate_stone', os.path.join(TEX, '01_Stone_Wall_Small_Base_Color.jpg'),
                     os.path.join(TEX, '00_Stone_Wall_Small_Normal_OpenGL.jpg'), 0.0, 0.88)
    mesh.materials.append(wood)
    mesh.materials.append(iron)
    mesh.materials.append(stone)

    uvl = mesh.uv_layers.new(name='UVMap')
    for poly in mesh.polygons:
        poly.material_index = fmat[poly.index]
        poly.use_smooth = False
        uvs = fuv[poly.index]
        for k, li in enumerate(poly.loop_indices):
            uvl.data[li].uv = uvs[k] if k < len(uvs) else (0.0, 0.0)

    bm = bmesh.new()
    bm.from_mesh(mesh)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    bm.to_mesh(mesh)
    bm.free()
    mesh.update()

    obj = bpy.data.objects.new('castle_gate', mesh)
    bpy.context.scene.collection.objects.link(obj)
    bpy.context.view_layer.objects.active = obj
    obj.select_set(True)

    os.makedirs(PACK, exist_ok=True)
    bpy.ops.export_scene.gltf(filepath=GLB, export_format='GLB', use_selection=True,
                              export_apply=True, export_yup=True, export_image_format='JPEG',
                              export_jpeg_quality=90, export_materials='EXPORT',
                              export_animations=False, export_skins=False)
    raw = open(GLB, 'rb').read()
    magic, ver, _ = struct.unpack('<III', raw[:12])
    jlen, jtype = struct.unpack('<II', raw[12:20])
    doc = json.loads(raw[20:20 + jlen])
    rest = raw[20 + jlen:]
    tints = {'gate_wood': [0.45, 0.37, 0.29, 1.0], 'gate_iron': [0.34, 0.34, 0.37, 1.0],
             'gate_stone': [0.86, 0.82, 0.76, 1.0]}
    for mat in doc.get('materials', []):
        tint = tints.get(mat.get('name'))
        if tint is not None:
            mat.setdefault('pbrMetallicRoughness', {})['baseColorFactor'] = tint
    js = json.dumps(doc, separators=(',', ':')).encode('utf-8')
    while len(js) % 4:
        js += b' '
    raw = struct.pack('<III', magic, ver, 12 + 8 + len(js) + len(rest)) + \
        struct.pack('<II', len(js), jtype) + js + rest
    open(GLB, 'wb').write(raw)

    mn = [min(v[i] for v in verts) for i in range(3)]
    mx = [max(v[i] for v in verts) for i in range(3)]
    tris = sum(len(f) - 2 for f in faces)
    meta = {
        'colliderType': 'box', 'mass': 0.0, 'friction': 0.6, 'restitution': 0.02,
        'destructible': False, 'snapGridMeters': 1.0, 'supportTag': 'door',
        'breakStageAssetId': '', 'maxTriangles': 20000,
        'material': {'porosity': 0.2, 'pomScaleOverride': -1.0, 'isFoliageOrFabric': False},
        'source': 'tools/build_castle_gate.py (round-arched stone portal + oak double gate; keep Weathered Wood / Iron / Castle Wall No Rocks textures)',
    }
    json.dump(meta, open(META, 'w'), indent=2)
    summary = json.load(open(MANIFEST))
    summary['zzzz_castle_gate'] = {
        'glb': GLB.replace('/', '\\'), 'dims': [round(mx[i] - mn[i], 3) for i in range(3)],
        'min': [round(v, 3) for v in mn], 'max': [round(v, 3) for v in mx],
        'tris': tris, 'size_mb': round(os.path.getsize(GLB) / 1e6, 2),
    }
    json.dump(summary, open(MANIFEST, 'w'), indent=1)
    print('castle gate built: verts %d faces %d tris %d bounds %s %s size %.2f MB' % (
        len(verts), len(faces), tris, [round(v, 3) for v in mn], [round(v, 3) for v in mx],
        os.path.getsize(GLB) / 1e6))


if __name__ == '__main__':
    main()
