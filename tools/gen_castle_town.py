"""Generate projects/templates/hemlock_castle_town.scene.json: the reference river-clearing scene
set inside the hemlock forest (see docs/references/hemlock_forest/REFERENCE.md).

The player stands at the forest edge on the west bank of a calm stream looking north (-Z):
  - the stream sweeps from the right foreground toward the centre-left, narrowing to a brook at
    the foot of the town slope; its bed and banks are strewn with stones and pebbles, mossy
    boulders break the surface, fallen logs lie across it,
  - the LEFT bank: thatched shelters, log rails, plank jetty, cart, barrels, crate, firewood,
    bench, pack trees, ferns and a giant hemlock cluster with exposed roots,
  - the RIGHT bank: rock outcrop with pack + billow boulders, hemlocks and ferns on top,
  - the slope beyond: the 100 % complete Medieval Houses prefab houses (roofs, gables, floors,
    interior furniture, openable pack door leaves from the prefab door transforms) on terraces,
  - the hilltop: the assembled Castle+Build castle (bell tower spire, keep with double gable
    roof, round corner towers, curtain wall + gate) at 0.70 scale on a flattened pad,
  - the clearing is ringed by a dense multi-age hemlock forest (giants, full-grown, saplings)
    with roots, stumps, ferns, grass, flowers, deadwood and rock ledges on the flanks.

Asset sources: D:/ASSETS Medieval Houses prefabs (tools/parse_medieval_house_prefabs.py,
tools/build_medieval_assets.py), Castle+Build.blend, fir_tree_01 (tools/build_hemlock_firs.py),
Poly Haven roots/stump (tools/build_forest_assets.py) and the engine's built-in Poly Haven
previews (fern_02 4007, sand_rocks_small_01 5023, moss rocks 5019/5020, boulder 5014,
cliffs 5015/5016, island_tree_02 5012, grass 5010/5011, flowers 5004/5007, debris 5001/5008).

Run: python tools/gen_castle_town.py
"""
import collections
import json
import math
import os
import random

import road_bake

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, 'projects', 'templates', 'hemlock_castle_town.scene.json')
MAN = os.path.join(ROOT, 'build', 'tests', 'medieval_assets.json')
MAN2 = os.path.join(ROOT, 'build', 'tests', 'forest_assets.json')
MAN3 = os.path.join(ROOT, 'build', 'tests', 'hemlock_ue_assets.json')
MAN4 = os.path.join(ROOT, 'build', 'tests', 'floor_assets.json')
MAN5 = os.path.join(ROOT, 'build', 'tests', 'foliage_variants.json')
WATER = 3103

summary = json.load(open(MAN))
for extra in (MAN2, MAN3, MAN4, MAN5):
    try:
        summary.update(json.load(open(extra)))
    except Exception:
        pass
folders = sorted(f for f in summary.keys()
                 if os.path.isdir(os.path.join(ROOT, 'assets_src', 'packs', f)))
ASSET = {}
for i, f in enumerate(folders):
    aid = 8400 + i
    dims = summary[f]['dims']
    glbs = sorted(x for x in os.listdir(os.path.join(ROOT, 'assets_src', 'packs', f)) if x.endswith('.glb'))
    if not glbs:
        continue
    ASSET[f] = {'id': aid, 'dims': dims, 'src': 'assets_src/packs/%s/%s' % (f, glbs[0]),
                'meta': 'assets_src/packs/%s/%s.meta.json' % (f, f),
                'min': summary[f].get('min'), 'max': summary[f].get('max')}


def A(folder):
    return ASSET[folder]


# built-in engine preview assets (Poly Haven packs) - assetId, half height, footprint radius
BI = {
    'fern': (4007, 0.21, 1.0), 'bark': (5001, 0.06, 0.6), 'celandine': (5004, 0.10, 0.3),
    'dandelion': (5007, 0.07, 0.3), 'branches': (5008, 0.17, 0.7), 'grassb': (5010, 0.11, 0.5),
    'grassm': (5011, 0.11, 0.55), 'island_tree': (5012, 1.70, 2.0), 'boulder': (5014, 0.44, 1.3),
    'cliff1': (5015, 2.48, 4.2), 'cliff2': (5016, 3.59, 10.2), 'moss1': (5019, 0.60, 1.5),
    'moss2': (5020, 0.37, 0.85), 'roots_b': (5021, 0.75, 2.1), 'sandstones': (5023, 0.27, 2.3),
    'coast03': (5005, 1.60, 12.0), 'coast05': (5006, 0.67, 2.0), 'fir': (5009, 9.48, 3.3),
    'tree_small': (5026, 2.29, 2.0),
}

# ---------------------------------------------------------------- terrain definition
ADD_SPHERES = [
    (0.0, 1.25 - 420.0, 36.0, 420.0),     # south bank shelf (camera side, ~1.2)
    (0.0, 1.50 - 400.0, -4.0, 400.0),     # north meadow shelf (far bank foot, ~1.5)
    (0.0, 5.5 - 40.0, -22.0, 40.0),       # lower valley rise (town foot slope, 5.5 at 0,-22)
    (0.0, 22.5 - 44.0, -80.0, 44.0),      # castle hill core (crest 22.5 at 0,-80)
    (0.5, 13.0 - 14.0, -44.5, 14.0),      # hill ramp shoulders: broad rounded hill that
    (0.8, 14.6 - 14.0, -47.2, 14.0),      # follows the road grade so the lane lies on the
    (0.4, 16.8 - 14.0, -49.8, 14.0),      # surface instead of sitting on a raised tube
    (-0.4, 18.8 - 14.0, -52.4, 14.0),
    (-0.6, 20.4 - 14.0, -54.8, 14.0),
    (0.0, 21.3 - 14.0, -57.0, 14.0),
    (0.0, 13.0 - 30.0, -50.0, 30.0),      # castle hill apron / shelf under the top houses
    (-26.0, 21.0 - 40.0, -80.0, 40.0),    # left shoulder of the wide castle plateau
    (26.0, 21.0 - 40.0, -80.0, 40.0),     # right shoulder
    (-50.0, 20.0 - 36.0, -72.0, 36.0),    # left back flank of the castle ridge
    (50.0, 19.0 - 36.0, -74.0, 36.0),     # right back flank
    (-34.0, 9.0 - 26.0, -8.0, 26.0),      # left valley flank
    (34.0, 8.0 - 26.0, -2.0, 26.0),       # right valley flank
    (-38.0, 6.0 - 30.0, 26.0, 30.0),      # west forest rise behind the left bank
    (38.0, 7.0 - 28.0, 30.0, 28.0),       # east forest rise behind the rock outcrop
    (2.0, 10.0 - 48.0, 70.0, 48.0),       # rise behind the camera (forest backdrop)
    (10.5, 11.0 - 8.5, 12.5, 8.5),        # rock outcrop A (tall, east bank)
    (15.5, 8.0 - 8.0, 21.0, 8.0),         # rock outcrop B (east bank shoulder)
    (9.0, 6.0 - 6.0, 18.5, 6.0),          # rock spur foot
]
# river carve chain: (x, z, bed_y, radius); sphere centre y = bed + radius so the bed sits at bed_y
RIVER_PTS = [
    (4.2, 56.0, -1.6, 5.6), (4.0, 50.0, -1.6, 5.6), (3.6, 44.0, -1.6, 5.5), (3.2, 38.0, -1.5, 5.3),
    (2.6, 33.0, -1.5, 5.1), (1.8, 28.0, -1.5, 5.0), (0.8, 23.5, -1.4, 4.8), (-0.3, 19.5, -1.4, 4.5),
    (-1.3, 15.5, -1.3, 4.2), (-2.3, 11.5, -1.2, 3.6), (-3.5, 8.0, -1.1, 2.8), (-4.7, 5.0, -0.9, 2.0),
    (-5.7, 2.8, -0.7, 1.3), (-6.4, 1.0, -0.5, 0.9),
]
RIVER = [(x, z, bed + r, r) for (x, z, bed, r) in RIVER_PTS]
CASTLE_PAD = (0.0, 21.5, -80.5, 25.5, 25.5, 10.0)  # cx, y, cz, halfX, halfZ, blend
CASTLE_SCALE = 0.48

CAM = (-4.0, 35.5, 1.62)   # spawn x, z, eye height


def smoothstep(e0, e1, x):
    if e1 <= e0:
        return 1.0 if x >= e1 else 0.0
    t = max(0.0, min(1.0, (x - e0) / (e1 - e0)))
    return t * t * (3.0 - 2.0 * t)


class Terrain:
    def __init__(self):
        self.ops = []
        self.pads = []

    def sphere(self, cx, cy, cz, r):
        self.ops.append({'type': 'addSphere', 'center': [cx, cy, cz], 'radius': r,
                         'bmin': [0, 0, 0], 'bmax': [0, 0, 0]})

    def carve(self, cx, cy, cz, r):
        self.ops.append({'type': 'carveSphere', 'center': [cx, cy, cz], 'radius': r,
                         'bmin': [0, 0, 0], 'bmax': [0, 0, 0]})

    def pad(self, cx, py, cz, hx, hz, blend):
        self.pads.append((cx, py, cz, hx, hz, blend))
        self.ops.append({'type': 'flattenPad', 'center': [cx, py, cz], 'radius': blend,
                         'bmin': [cx - hx, py, cz - hz], 'bmax': [cx + hx, py, cz + hz]})

    def height_raw(self, x, z):
        h = 0.0
        for (cx, cy, cz, r) in ADD_SPHERES:
            d2 = (x - cx) ** 2 + (z - cz) ** 2
            if d2 < r * r:
                h = max(h, cy + math.sqrt(r * r - d2))
        for (cx, cz, cy, r) in RIVER:
            d2 = (x - cx) ** 2 + (z - cz) ** 2
            if d2 < r * r:
                s = math.sqrt(r * r - d2)
                lo, hi = cy - s, cy + s
                if lo < h <= hi:
                    h = lo
        return h

    def height(self, x, z):
        h = self.height_raw(x, z)
        for (cx, py, cz, hx, hz, blend) in self.pads:
            dx = max((cx - hx) - x, x - (cx + hx))
            dz = max((cz - hz) - z, z - (cz + hz))
            box = math.hypot(max(dx, 0.0), max(dz, 0.0)) if (dx > 0 or dz > 0) else max(dx, dz)
            if box <= 0.0:
                h = py
            elif blend > 0.0 and box < blend:
                w = 1.0 - smoothstep(0.0, blend, box)
                h = h * (1.0 - w) + py * w
        return h

    def pad_dist(self, x, z):
        best = 1e9
        for (cx, py, cz, hx, hz, blend) in self.pads:
            dx = max((cx - hx) - x, x - (cx + hx))
            dz = max((cz - hz) - z, z - (cz + hz))
            box = math.hypot(max(dx, 0.0), max(dz, 0.0)) if (dx > 0 or dz > 0) else max(dx, dz)
            best = min(best, box)
        return best


def mat(x, y, z, ry=0.0, rx=0.0, sx=1.0, sy=1.0, sz=1.0, rz=0.0):
    cry, sry = math.cos(math.radians(ry)), math.sin(math.radians(ry))
    crx, srx = math.cos(math.radians(rx)), math.sin(math.radians(rx))
    crz, srz = math.cos(math.radians(rz)), math.sin(math.radians(rz))
    a = [[cry, 0.0, sry], [0.0, 1.0, 0.0], [-sry, 0.0, cry]]
    b = [[1.0, 0.0, 0.0], [0.0, crx, -srx], [0.0, srx, crx]]
    c = [[crz, -srz, 0.0], [srz, crz, 0.0], [0.0, 0.0, 1.0]]
    ab = [[sum(a[i][k] * b[k][j] for k in range(3)) for j in range(3)] for i in range(3)]
    r = [[sum(ab[i][k] * c[k][j] for k in range(3)) for j in range(3)] for i in range(3)]
    out = []
    for j, s in enumerate((sx, sy, sz)):
        for i in range(3):
            v = r[i][j] * s
            out.append(0.0 if abs(v) < 1e-12 else v)
        out.append(0.0)
    out += [x, y, z, 1.0]
    return out


instances = []
custom = {}


def add_raw(aid, x, y, z, ry=0.0, sx=1.0, sy=1.0, sz=1.0, rx=0.0, rz=0.0, extra=None):
    inst = {'id': str(1000 + len(instances)), 'assetId': aid, 'transform': mat(x, y, z, ry, rx, sx, sy, sz, rz),
            'anchored': True, 'materialOverrideId': -1,
            'physicsState': {'linearVelocity': [0, 0, 0], 'angularVelocity': [0, 0, 0], 'sleeping': True, 'awake': False}}
    if extra:
        inst.update(extra)
    instances.append(inst)
    return inst


def place(folder, wx, wy, wz, ry=0.0, scale=1.0, sy=None, rx=0.0):
    """Place a Blender-exported pack asset; wy is the bottom of its bounding box."""
    a = A(folder)
    custom[a['id']] = (a['src'], a['meta'])
    dz = a['dims'][2]
    return add_raw(a['id'], wx, wy + dz * 0.5 * (sy if sy is not None else scale), wz, ry, scale,
                   sy if sy is not None else scale, scale, rx)


def fire_light(x, y, z, lumens=240.0, radius=8.0, kelvin=2300.0, flicker=0.25):
    return add_raw(3105, x, y, z, extra={'lightType': 2, 'lightLumens': lumens, 'lightKelvin': kelvin,
                                         'lightRadius': radius, 'lightConeDeg': 45.0,
                                         'lightFlicker': flicker, 'lightCastShadow': True})


def kit(aid, x, y, z, ry=0.0, sx=1.0, sy=1.0, sz=1.0):
    return add_raw(aid, x, y, z, ry, sx, sy, sz)


# houses: folder, world x, world z, yaw (deg), pad height y, uniform scale
HOUSES = [
    ('zzzz_mh_house_03', -16.5, -3.5, 10.0, 2.3, 0.85),
    ('zzzz_mh_house_08', 17.0, -2.0, -8.0, 2.6, 0.85),
    ('zzzz_mh_house_05', -13.5, -23.0, 8.0, 6.2, 0.82),
    ('zzzz_mh_house_01', 9.5, -23.0, -10.0, 6.6, 0.82),
    # lateral wings of the town, left and right of the main view (bigger scene)
    ('zzzz_mh_house_05', -33.0, -13.0, 18.0, 7.6, 0.80),
    ('zzzz_mh_house_01', 31.5, -15.5, -16.0, 4.4, 0.76),
    ('zzzz_mh_house_01', -30.0, -30.0, 16.0, 6.4, 0.74),
    ('zzzz_mh_house_05', 31.0, -30.0, -14.0, 6.6, 0.74),
]
DOOR_LEAF = {'Door_01': 'zzzz_mh_door_l', 'Door_02': 'zzzz_mh_02_door_l', 'Door_03': 'zzzz_mh_03_door_l'}


def rot_rect(folder, x, z, ry, sc):
    w, d = A(folder)['dims'][0] * sc, A(folder)['dims'][1] * sc
    c, s = math.cos(math.radians(ry)), math.sin(math.radians(ry))
    pts = []
    for lx, lz in ((-w * 0.5, -d * 0.5), (w * 0.5, -d * 0.5), (w * 0.5, d * 0.5), (-w * 0.5, d * 0.5)):
        pts.append((x + lx * c + lz * s, z - lx * s + lz * c))
    return pts


def sepx(a, b):
    best = -1e9
    for poly in (a, b):
        for i in range(len(poly)):
            p0, p1 = poly[i], poly[(i + 1) % len(poly)]
            nx, nz = -(p1[1] - p0[1]), p1[0] - p0[0]
            ln = math.hypot(nx, nz) or 1.0
            nx, nz = nx / ln, nz / ln
            pa = [px * nx + pz * nz for px, pz in a]
            pb = [px * nx + pz * nz for px, pz in b]
            best = max(best, max(min(pa), min(pb)) - min(max(pa), max(pb)))
    return best


def project(px, py, pz, cy):
    dz = cy[1] - pz
    if dz <= 0.1:
        return None
    tx = (px - cy[0]) / dz
    ty = (py - cy[2]) / dz
    return 0.5 + tx / 1.503, 0.5 - ty / 0.8456


def main():
    t = Terrain()
    for (cx, cy, cz, r) in ADD_SPHERES:
        t.sphere(cx, cy, cz, r)
    for (cx, cz, cy, r) in RIVER:
        t.carve(cx, cy, cz, r)
    t.pad(CASTLE_PAD[0], CASTLE_PAD[1], CASTLE_PAD[2], CASTLE_PAD[3], CASTLE_PAD[4], CASTLE_PAD[5])
    # house pads from rotated footprints
    rects = []
    for (folder, hx, hz, ry, py, sc) in HOUSES:
        poly = rot_rect(folder, hx, hz, ry, sc)
        hxh = max(abs(p[0] - hx) for p in poly) + 0.3
        hzh = max(abs(p[1] - hz) for p in poly) + 0.3
        t.pad(hx, py, hz, hxh, hzh, 5.0)
        rects.append((folder, poly))
    for i in range(len(rects)):
        for j in range(i + 1, len(rects)):
            g = sepx(rects[i][1], rects[j][1])
            if g < 0.6:
                print('WARN house overlap/near', i, j, rects[i][0], rects[j][0], 'gap', round(g, 2))

    # ------------------------------------------------------------ houses + doors
    rng = random.Random(90210)
    for (folder, hx, hz, ry, py, sc) in HOUSES:
        minz = summary[folder].get('minz', 0.0)
        a = A(folder)
        dims = a['dims']
        custom[a['id']] = (a['src'], a['meta'])
        cy = py + dims[2] * 0.5 * sc
        add_raw(a['id'], hx, cy, hz, ry, sc, sc, sc)
        c, s = math.cos(math.radians(ry)), math.sin(math.radians(ry))
        for door in summary[folder].get('doors', []):
            ex, ey, ez = door['c']
            wx = hx + (ex * c + ez * s) * sc
            wz = hz + (-ex * s + ez * c) * sc
            wy = cy + ey * sc
            leaf = DOOR_LEAF.get(door['module'], 'zzzz_mh_door_l')
            la = A(leaf)
            custom[la['id']] = (la['src'], la['meta'])
            # Door leaves must lie in their doorway with the leaf normal pointing
            # out of the house, because the leaf swings toward its local +Z. The
            # prefab door module yaw (Door_02 = +-90) is the module's own rotation
            # in the house, not the doorway facing, so derive the facing from the
            # door's position relative to the house footprint instead.
            if abs(ez) >= abs(ex):
                ldx, ldz = 0.0, (1.0 if ez >= 0.0 else -1.0)
            else:
                ldx, ldz = (1.0 if ex >= 0.0 else -1.0), 0.0
            wdx = ldx * c + ldz * s
            wdz = -ldx * s + ldz * c
            leaf_yaw = math.degrees(math.atan2(wdx, wdz))
            add_raw(la['id'], wx, wy, wz, leaf_yaw, sc, sc, sc)
            fire_light(wx, wy + 0.9 * sc, wz, lumens=70.0, radius=4.5, kelvin=2300.0, flicker=0.3)

    # ------------------------------------------------------------ castle on the hilltop
    castle = A('zzzz_castle_keep')
    custom[castle['id']] = (castle['src'], castle['meta'])
    cyy = CASTLE_PAD[1]
    # the engine centres a model on its bbox; ground level is blender z=0, not the bbox bottom
    # (the drawbridge gate has a stone base 2.5 m below ground), so place the bbox centre by min/max
    castle_mid = (castle['min'][2] + castle['max'][2]) * 0.5 if 'min' in castle else castle['dims'][2] * 0.5
    castle_top = castle['max'][2] if 'max' in castle else castle['dims'][2]
    add_raw(castle['id'], 0.0, cyy + castle_mid * CASTLE_SCALE, CASTLE_PAD[2], 0.0,
            CASTLE_SCALE, CASTLE_SCALE, CASTLE_SCALE)
    # dressed-stone round-arched portal + closed oak double gate installed in the keep
    # gatehouse pointed-arch opening (the empty 'V-shaped hole'). Built by
    # tools/build_castle_gate.py. Asset coords: door board fronts at blender y=0, portal back
    # plate at y=+0.02, stone portal / voussoir ring proud toward the camera (y<0); bottom at
    # z=0. The portal back sits on the facade plane (world z -60.41), so the board fronts are
    # 2 cm proud of it at world z -60.39 and the raised stone ring reaches z -60.275.
    fl_gate = A('zzzz_castle_gate')
    custom[fl_gate['id']] = (fl_gate['src'], fl_gate['meta'])
    gmin, gmax = fl_gate['min'], fl_gate['max']
    gate_front_z = -60.39
    add_raw(fl_gate['id'], -(gmin[0] + gmax[0]) * 0.5,
            cyy + (gmin[2] + gmax[2]) * 0.5,
            gate_front_z - (gmin[1] + gmax[1]) * 0.5, ry=0.0, sx=1.0, sy=1.0, sz=1.0)
    # inner keep building (great hall) door: openable pack oak door leaf hung in the
    # dressed-stone doorway cut into castle_keep.glb by tools/castle_hall_door.py. The front
    # wall plane sits at world z -68.09; the leaf bbox centre is recessed 18 cm behind it
    # (portal back at -68.42), bottom on the floor top (cyy + 0.065), scale 1.0 -> 1.6 x
    # 2.26 m leaf inside a 1.74 x 2.36 m opening.
    hall_door = A('zzzz_mh_door_l')
    custom[hall_door['id']] = (hall_door['src'], hall_door['meta'])
    hall_door_h = hall_door['dims'][2] if 'dims' in hall_door else 2.26
    add_raw(hall_door['id'], 0.0, cyy + 0.065 + hall_door_h * 0.5, -68.27, ry=0.0,
            sx=1.0, sy=1.0, sz=1.0)
    fire_light(0.0, cyy + 2.2, -67.4, lumens=90.0, radius=5.0, kelvin=2350.0, flicker=0.3)

    # ------------------------------------------------------------ castle floors
    # Castle model ground truth (blender metres -> world at CASTLE_SCALE, ground blender
    # z=0 = pad 21.5): curtain wall inner faces x -39.8/+39.1 -> world -19.10/+18.77,
    # z -8.3/73.0 -> world -61.70/-100.73; walls 1.3 m thick (outer faces world x
    # -20.40/+20.06, z -60.41/-102.02). The keep building outer walls x -24..24,
    # y 5..17 -> world x -11.52..11.52, z -68.09..-73.85, inner floor x +-11.33,
    # z -68.28..-73.66. There is no built-in courtyard floor: tiles ARE the floor.
    # Slab centre = top - 0.05 (0.1 m thick GLB, Y-up dimensions).
    # 1) tan flagstone (irregular mixed stone slabs, POM) tiled all over the bailey:
    #    16 x 16 tiles of 2.48 m (scale 0.62) = 39.68 m a side, tucked ~0.9 m under the
    #    curtain wall bases on the side walls and 0.3 m under the front/back walls, so no
    #    ground gap shows at the wall feet and nothing pokes outside the walls.
    fl_yard = A('zzzz_floor_flagstone')
    custom[fl_yard['id']] = (fl_yard['src'], fl_yard['meta'])
    yard_top = cyy + 0.06
    yardc = yard_top - 0.05
    yard_s = 0.62
    yard_step = 4.0 * yard_s
    yard_x0 = -19.99
    yard_z0 = -61.36
    yard_rot = (0.0, 90.0, 180.0, 270.0)
    yard_rng = random.Random(4242)   # own stream: keeps the global rng sequence unchanged
    for ix in range(16):
        for iz in range(16):
            add_raw(fl_yard['id'], yard_x0 + (ix + 0.5) * yard_step, yardc,
                    yard_z0 - (iz + 0.5) * yard_step, ry=yard_rng.choice(yard_rot), sx=yard_s, sy=1.0, sz=yard_s)
    # 2) marble ONLY on the keep building's interior ground floor (inside the keep
    #    walls): 6 x 2 slabs scaled 3.8 x 2.8 m covering x -11.4..11.4 and
    #    z -68.32..-73.92 (tucked into the keep walls on all four sides).
    fl_marble = A('zzzz_floor_marble')
    custom[fl_marble['id']] = (fl_marble['src'], fl_marble['meta'])
    marbc = cyy + 0.065 - 0.05
    for ix in range(6):
        for iz in range(2):
            add_raw(fl_marble['id'], -9.5 + ix * 3.8, marbc, -69.72 - iz * 2.8, ry=0.0,
                    sx=0.95, sy=1.0, sz=0.70)
    # 3) flagstone apron on the gate landing outside the drawbridge, flanking the
    #    road head (the wooden drawbridge deck and rock landing form the threshold)
    for (px, pz) in ((-3.35, -57.6), (3.35, -57.6), (-5.9, -57.6), (5.9, -57.6),
                     (-8.45, -57.6), (8.45, -57.6)):
        add_raw(fl_yard['id'], px, yardc, pz, ry=0.0, sx=yard_s, sy=1.0, sz=yard_s)
    # exterior paving is the flagstone hill road itself (it climbs straight to the
    # drawbridge); no separate apron tiles on the sloping pad banks

    # ------------------------------------------------------------ roads: town street + hill road -> drawbridge
    def road_smooth(ctrl, step=0.4):
        pts = []
        for i in range(len(ctrl) - 1):
            p0 = ctrl[max(i - 1, 0)]
            p1 = ctrl[i]
            p2 = ctrl[i + 1]
            p3 = ctrl[min(i + 2, len(ctrl) - 1)]
            seg = math.hypot(p2[0] - p1[0], p2[1] - p1[1])
            n = max(2, int(seg / step))
            for k in range(n):
                t = k / n
                t2, t3 = t * t, t * t * t
                x = 0.5 * ((2 * p1[0]) + (-p0[0] + p2[0]) * t
                           + (2 * p0[0] - 5 * p1[0] + 4 * p2[0] - p3[0]) * t2
                           + (-p0[0] + 3 * p1[0] - 3 * p2[0] + p3[0]) * t3)
                z = 0.5 * ((2 * p1[1]) + (-p0[1] + p2[1]) * t
                           + (2 * p0[1] - 5 * p1[1] + 4 * p2[1] - p3[1]) * t2
                           + (-p0[1] + 3 * p1[1] - 3 * p2[1] + p3[1]) * t3)
                pts.append((x, z))
        pts.append(ctrl[-1])
        return pts

    class RoadPath:
        def __init__(self, ctrl):
            self.pts = road_smooth(ctrl)
            self.len = [0.0]
            for i in range(1, len(self.pts)):
                self.len.append(self.len[-1] + math.hypot(self.pts[i][0] - self.pts[i - 1][0],
                                                          self.pts[i][1] - self.pts[i - 1][1]))
            self.total = self.len[-1]

        def at(self, s):
            for i in range(1, len(self.pts)):
                if self.len[i] >= s:
                    f = (s - self.len[i - 1]) / max(self.len[i] - self.len[i - 1], 1e-6)
                    px = self.pts[i - 1][0] + (self.pts[i][0] - self.pts[i - 1][0]) * f
                    pz = self.pts[i - 1][1] + (self.pts[i][1] - self.pts[i - 1][1]) * f
                    dx = self.pts[i][0] - self.pts[i - 1][0]
                    dz = self.pts[i][1] - self.pts[i - 1][1]
                    ln = math.hypot(dx, dz) or 1.0
                    return (px, pz), (dx / ln, dz / ln)
            return self.pts[-1], (0.0, -1.0)

    # Parallax cobblestone paving (cobblestone 4x4 m slabs with POM height) laid as
    # overlapping 2.48 m tiles fitted to terrain height, pitch and cross-slope roll
    # so the road hugs the sculpted hill with no floating shelves or side gaps.
    road_a = A('zzzz_floor_cobble')
    custom[road_a['id']] = (road_a['src'], road_a['meta'])
    tile_len = 2.48
    road_step = 1.42

    hill_ctrl = [  # gentle S-curve from the top of the town street up to the drawbridge tip
        (0.0, -41.2), (0.5, -44.2), (0.8, -47.2), (0.4, -50.0), (-0.4, -52.8),
        (-0.6, -55.2), (0.0, -57.0), (0.0, -57.7),
    ]
    # winding dirt road from the river clearing through the village street to the hill foot
    street_ctrl = [(1.4, 7.0), (0.4, 1.5), (-0.7, -4.5), (-0.4, -10.5), (0.5, -16.0), (0.7, -21.5),
                   (-0.1, -27.0), (-0.7, -32.5), (-0.2, -37.5), (0.0, -41.1)]

    # ---- road ramp: flatten a narrow corridor along both paths to a smoothed
    # walkable profile. Without this the tiles cut through the steep bumpy pad
    # slope as floating shelves. Added before any later scatter so rocks and
    # plants sample the final terrain.
    def ramp_profile(path, start_h, end_h, spacing=1.05, max_slope=0.60):
        n = max(2, int(path.total / spacing) + 1)
        samples = []
        hs = []
        for k in range(n):
            s = min(path.total - 0.01, k * (path.total / (n - 1)))
            (px, pz), _ = path.at(s)
            samples.append((s, px, pz))
            hs.append(t.height(px, pz))
        hs[0] = start_h
        hs[-1] = end_h
        ds = path.total / max(n - 1, 1)
        for _ in range(18):
            nh = hs[:]
            for i in range(1, n - 1):
                nh[i] = (hs[i - 1] + 2.0 * hs[i] + hs[i + 1]) * 0.25
            nh[0] = start_h
            nh[-1] = end_h
            hs = nh
        for _ in range(4):
            for i in range(1, n):
                hs[i] = max(hs[i - 1] - max_slope * ds, min(hs[i - 1] + max_slope * ds, hs[i]))
            hs[-1] = end_h
            for i in range(n - 2, -1, -1):
                hs[i] = max(hs[i + 1] - max_slope * ds, min(hs[i + 1] + max_slope * ds, hs[i]))
            hs[0] = start_h
        return samples, hs

    street_raw = RoadPath(street_ctrl)
    hill_raw = RoadPath(hill_ctrl)
    street_h0 = t.height(street_ctrl[0][0], street_ctrl[0][1])
    street_h1 = t.height(street_ctrl[-1][0], street_ctrl[-1][1])
    st_samples, st_hs = ramp_profile(street_raw, street_h0, street_h1)
    hl_samples, hl_hs = ramp_profile(hill_raw, street_h1, CASTLE_PAD[1])
    # narrow soft grading corridor for the village street; the hill lane gets a
    # wider sculpted bench with a long shoulder blend so it meets the hillside
    for (_, px, pz), py in zip(st_samples, st_hs):
        t.pad(px, py, pz, 1.8, 1.8, 2.8)
    for (_, px, pz), py in zip(hl_samples, hl_hs):
        t.pad(px, py, pz, 2.0, 2.0, 2.6)

    def lay_road(path, start_pad=0.7, end_pad=0.7, sc=0.62):
        # Shared baked-road builder (tools/road_bake.py): overlapping 2.48 m tiles
        # fitted to terrain height, pitch and cross-slope roll, with a clearance
        # lift so no soil pokes through the road surface at tile joints.
        tiles = road_bake.lay_road(
            path, t.height,
            lambda px, cy, pz, yaw, pitch, roll, sx, sy, sz:
                add_raw(road_a['id'], px, cy, pz, ry=yaw, rx=pitch, rz=roll,
                        sx=sx, sy=sy, sz=sz),
            start_pad=start_pad, end_pad=end_pad, sc=sc)
        return path, tiles

    hill_path, hill_tiles = lay_road(hill_raw, start_pad=0.5, end_pad=0.6)
    street_path, street_tiles = lay_road(street_raw, start_pad=0.8, end_pad=0.4)
    road_bake.continuity_check('hemlock hill', hill_raw, hill_tiles, t.height)
    road_bake.continuity_check('hemlock street', street_raw, street_tiles, t.height)
    # foot trails: clearing spawn -> jetty, spawn -> shelters, street -> each house door
    trail_specs = [
        [(-4.0, 35.2), (-3.6, 31.0), (-3.2, 27.0), (-2.6, 24.6)],
        [(-4.2, 32.4), (-6.4, 29.0), (-8.6, 25.8), (-9.8, 22.8)],
        [(-2.9, 25.0), (-0.8, 22.0), (0.6, 18.0), (1.0, 13.5)],
    ]
    house_paths = []
    for (folder, hx, hz, ry, py, sc) in HOUSES:
        sgn = -1.0 if hx < 0.0 else 1.0
        start = (sgn * 0.9, hz + 0.6)
        end = (hx - sgn * (3.1 if abs(hx) < 24.0 else 3.8), hz)
        mid = ((start[0] + end[0]) * 0.5 + rng.uniform(-1.2, 1.2), (start[1] + end[1]) * 0.5 + rng.uniform(-1.4, 1.4))
        house_paths.append([start, mid, end])
    # (dirt paint dabs are emitted after the terrain height helper below)

    # ------------------------------------------------------------ water tiles (24 m planes)
    for wx in (-36.0, -12.0, 12.0, 36.0):
        # the river bed runs to z = 61.6: the third row keeps water in it behind the spawn
        for wz in (8.0, 32.0, 56.0):
            add_raw(WATER, wx, 0.0, wz)

    def gy(x, z):
        return t.height(x, z)

    def bio(key, x, z, ry=0.0, sc=1.0, sink=0.03, y=None):
        aid, hh, _ = BI[key]
        if y is None:
            y = gy(x, z)
        return add_raw(aid, x, y + (hh - sink) * sc, z, ry, sc, sc, sc)

    # ------------------------------------------------------------ left bank: shelter / jetty / props
    def lp(folder, x, z, ry=0.0, scale=1.0, dy=0.0, sy=None):
        return place(folder, x, gy(x, z) + dy - summary[folder].get('minz', 0.0), z, ry=ry, scale=scale, sy=sy)

    lp('zzzz_mh_shelter_02', -10.6, 20.6, ry=-16.0)
    lp('zzzz_mh_shelter_01', -15.4, 17.6, ry=22.0)
    lp('zzzz_mh_fence_b', -6.4, 31.6, ry=84.0)
    lp('zzzz_mh_fence_b', -6.0, 27.6, ry=78.0)
    lp('zzzz_mh_fence_b', -5.8, 23.6, ry=70.0)
    lp('zzzz_mh_trunk', -5.4, 19.2, ry=24.0)
    lp('zzzz_mh_trunk', -4.4, 17.4, ry=-62.0)
    lp('zzzz_mh_cart_01', -8.0, 23.8, ry=58.0)
    lp('zzzz_mh_barrel_01', -5.6, 22.0, ry=15.0)
    lp('zzzz_mh_barrel_01', -7.6, 27.4, ry=40.0)
    lp('zzzz_mh_crate_01', -5.0, 21.2, ry=25.0)
    lp('zzzz_mh_firewood', -9.4, 22.2, ry=18.0)
    lp('zzzz_mh_bench_01', -8.6, 25.4, ry=-24.0)
    lp('zzzz_mh_bucket_01', -6.2, 24.2, ry=10.0)
    lp('zzzz_mh_lamppost_01', -8.2, 24.6, ry=0.0)
    lp('zzzz_mh_signpost_02', -9.6, 30.2, ry=30.0)
    lp('zzzz_mh_tree_01', -13.2, 27.2, ry=30.0, scale=1.0)
    lp('zzzz_mh_tree_02', -15.2, 23.2, ry=110.0, scale=1.05)
    fire_light(-9.4, gy(-9.4, 21.6) + 1.5, 21.6, lumens=170.0, radius=7.0, kelvin=2300.0, flicker=0.3)

    # no jetty: the mossy fallen log at z ~ 20 lies in the open stream among the
    # bank stones (user: the log must not sit inside a crate-like frame)

    # ------------------------------------------------------------ right bank: rock outcrop dressing
    rock_specs = []
    for i in range(46):
        ang = rng.uniform(math.radians(160.0), math.radians(340.0))
        rad = rng.uniform(1.5, 7.6)
        bx, bz = 10.5, 12.5
        if i % 3 == 1:
            bx, bz = 15.5, 20.0
        elif i % 3 == 2:
            bx, bz = 9.2, 17.5
        x = bx + math.cos(ang) * rad
        z = bz + math.sin(ang) * rad * 0.95
        h = gy(x, z)
        if h < 1.4 or t.pad_dist(x, z) < 1.2:
            continue
        sc = rng.uniform(1.0, 1.9) * (0.75 + 0.25 * min(1.0, (h - 1.0) / 6.0))
        folder = 'zzzz_mh_rock_01' if i % 2 == 0 else 'zzzz_mh_rock_02'
        rock_specs.append((folder, x, h - 0.45 * sc, z, rng.uniform(0, 360.0), sc, sc * rng.uniform(0.85, 1.25)))
    for (x, z, sc) in ((3.4, 14.6, 2.0), (4.2, 11.8, 1.8), (4.0, 17.0, 2.1), (5.4, 9.4, 1.7), (6.4, 12.4, 2.3),
                       (5.6, 15.6, 1.9), (3.4, 19.0, 1.6), (7.0, 18.6, 2.1), (7.6, 8.8, 1.6), (8.6, 15.4, 2.4),
                       (7.4, 20.8, 2.0), (6.0, 22.2, 1.7), (9.4, 19.8, 2.2), (10.8, 17.4, 2.5), (9.6, 21.6, 1.8)):
        h = gy(x, z)
        if h < 1.2:
            continue
        rock_specs.append(('zzzz_mh_rock_02' if int(x * 3) % 2 else 'zzzz_mh_rock_01', x, h - 0.45 * sc, z,
                           rng.uniform(0, 360.0), sc, sc * rng.uniform(0.9, 1.2)))
    for (folder, x, y, z, ry, sc, sy) in rock_specs:
        place(folder, x, y, z, ry=ry, scale=sc, sy=sy)
    # billow boulders and mossy slabs tucked on the outcrop crown / flanks
    for (key, x, z, ry, sc) in (('boulder', 12.0, 12.0, 30, 1.5), ('boulder', 8.8, 10.6, 110, 1.3),
                                ('boulder', 13.4, 14.6, 60, 1.5), ('boulder', 7.6, 13.4, 15, 1.25),
                                ('boulder', 14.8, 19.4, 200, 1.6), ('boulder', 16.4, 18.2, 250, 1.3),
                                ('boulder', 17.6, 9.4, 75, 1.4), ('boulder', 11.4, 7.6, 140, 1.2)):
        bio(key, x, z, ry, sc, sink=0.05)
    # organic rock clusters on the outcrop flanks (hand-modelled pack rocks, no slab cliffs)
    for (x, z, ry, sc, sy) in ((14.2, 8.6, 25, 2.4, 2.0), (16.4, 12.4, 80, 2.0, 1.8),
                               (15.4, 5.2, 55, 1.8, 1.6), (13.0, 4.2, 140, 2.2, 1.9),
                               (19.0, 15.2, 110, 1.9, 1.5), (11.8, 17.6, 200, 2.1, 1.7),
                               (8.2, 6.0, 160, 1.7, 1.5), (5.4, 19.8, 30, 1.6, 1.3),
                               (7.8, 22.6, 140, 1.8, 1.4)):
        h = gy(x, z)
        if h < 0.6:
            continue
        place('zzzz_mh_rock_02' if (int(x * 7) % 2) else 'zzzz_mh_rock_01', x, h - 0.35 * sc, z,
              ry=ry, scale=sc, sy=sy)
    # small stones and pebbles on the outcrop top
    for (gx, gz) in ((10.2, 12.6), (11.4, 11.4), (9.0, 13.6), (12.2, 13.4), (9.8, 15.0), (8.4, 15.6),
                     (11.6, 9.6), (10.4, 14.6), (13.6, 19.0), (15.2, 19.6), (14.4, 21.4), (16.6, 21.0)):
        h = gy(gx, gz)
        if h < 3.5:
            continue
        sc = rng.uniform(0.7, 1.15)
        rot_r = rng.uniform(0, 360)
        rot_p = rng.uniform(0, 360)
        sc_p = rng.uniform(0.8, 1.3)
        # seat on the lowest ground under the footprint and use a second compact rock in
        # place of the flat pebble sheet (the sheet overhung the crest as a pale slab);
        # the draw order of sc/rot_r/rot_p/sc_p keeps the global rng stream unchanged
        gmin = min(gy(gx + ox, gz + oz) for ox in (-0.4, 0.0, 0.4) for oz in (-0.4, 0.0, 0.4))
        if h - gmin > 0.45:
            continue                      # steep face: a rock here would read as a slab glued to the wall
        place('zzzz_mh_rock_01' if (gx + gz) % 2.0 < 1.0 else 'zzzz_mh_rock_02', gx, gmin - 0.10 * sc, gz,
              ry=rot_r, scale=sc)
        gmin2 = min(gy(gx + 0.6 + ox, gz - 0.45 + oz) for ox in (-0.25, 0.0, 0.25)
                    for oz in (-0.25, 0.0, 0.25))
        if gy(gx + 0.6, gz - 0.45) - gmin2 > 0.30:
            continue
        place('zzzz_mh_rock_02' if (gx + gz) % 2.0 < 1.0 else 'zzzz_mh_rock_01', gx + 0.6,
              gmin2 - 0.16 * sc_p * 0.55, gz - 0.45, ry=rot_p, scale=sc_p * 0.55)

    # ------------------------------------------------------------ stream stones, pebbles, logs
    # stones standing in the water: sample the bed, anything shallow gets river stones poking out
    def river_point(s, side):
        """Point along the river chain (index float) offset sideways by side metres (+ = east)."""
        i = max(0.0, min(len(RIVER_PTS) - 1.001, s))
        i0 = int(i)
        f = i - i0
        x = RIVER_PTS[i0][0] * (1 - f) + RIVER_PTS[i0 + 1][0] * f
        z = RIVER_PTS[i0][1] * (1 - f) + RIVER_PTS[i0 + 1][1] * f
        dx = RIVER_PTS[i0 + 1][0] - RIVER_PTS[i0][0]
        dz = RIVER_PTS[i0 + 1][1] - RIVER_PTS[i0][1]
        ln = math.hypot(dx, dz) or 1.0
        # perpendicular (east side when travelling from south to north / decreasing z)
        nx, nz = dz / ln, -dx / ln
        return x + nx * side, z + nz * side

    # River stones are seated in the sampled bed height: bottom = bed - 0.18 * height,
    # scale picked from the local depth so the top emerges just above the waterline
    # (partly awash stones in the shallows, larger boulders in the faster pools).
    def bed_rock(folder, x, z, top_lo=0.04, top_hi=0.32, sc_min=0.4, sc_max=1.5, sy_jit=1.0):
        bed = gy(x, z)
        if bed > -0.03:
            return False
        hgt = max(summary[folder]['dims'][2], 0.05)
        target = rng.uniform(top_lo, top_hi)
        sc = max(sc_min, min(sc_max, (target - bed) / (0.82 * hgt)))
        bottom = bed - 0.18 * hgt * sc
        if bottom + hgt * sc < -0.10:
            return False                      # stays submerged in a deep pool
        place(folder, x, bottom, z, ry=rng.uniform(0, 360), scale=sc,
              sy=sc * sy_jit * rng.uniform(0.85, 1.15))
        return True

    def bed_builtin(key, x, z, top_lo=0.03, top_hi=0.28, sc_min=0.35, sc_max=1.5):
        bed = gy(x, z)
        if bed > -0.03:
            return False
        aid, hh, _ = BI[key]
        hgt = max(2.0 * hh, 0.05)
        target = rng.uniform(top_lo, top_hi)
        sc = max(sc_min, min(sc_max, (target - bed) / (0.82 * hgt)))
        bottom = bed - 0.18 * hgt * sc
        if bottom + hgt * sc < -0.10:
            return False
        add_raw(aid, x, bottom + 0.5 * hgt * sc, z, rng.uniform(0, 360), sc, sc, sc)
        return True

    stone_start = len(instances)
    stone_n = 0
    for i in range(4000):
        if stone_n >= 150:
            break
        s = rng.uniform(0.2, len(RIVER_PTS) - 1.4)
        side = rng.uniform(-4.6, 4.6)
        x, z = river_point(s, side)
        h = gy(x, z)
        if h > -0.06 or h < -1.45:
            continue      # wet shallows, banks and pool beds only
        if (x - CAM[0]) ** 2 + (z - CAM[1]) ** 2 < 30.0:
            continue
        r = rng.random()
        ok = False
        if r < 0.38:
            ok = bed_builtin('sandstones', x, z, 0.01, 0.20, 0.4, 1.4)
        elif r < 0.74:
            ok = bed_rock('zzzz_mh_rock_01' if rng.random() < 0.5 else 'zzzz_mh_rock_02',
                          x, z, 0.04, 0.34, 0.4, 1.5)
        elif r < 0.9:
            ok = bed_rock('zzzz_mh_pebbles', x, z, -0.05, 0.10, 0.5, 1.6)
        else:
            ok = bed_builtin('boulder', x, z, 0.05, 0.36, 0.5, 1.25)
        if ok:
            stone_n += 1
    # Lowest terrain height under an elliptical footprint (rx along x, rz along z):
    # rock and pebble sheets are seated on this so no rim ever overhangs a sloping bank
    # (which read as pale 'biscuit' patches floating above the soil).
    def ground_min(x, z, rx, rz):
        m = gy(x, z)
        for (ux, uz) in ((1, 0), (-1, 0), (0, 1), (0, -1), (0.7, 0.7), (-0.7, -0.7),
                         (-0.7, 0.7), (0.7, -0.7)):
            m = min(m, gy(x + ux * rx, z + uz * rz))
        return m

    # pebble drifts along the waterline on both banks, seated into the bank slope
    for i in range(1600):
        if stone_n >= 310:
            break
        s = rng.uniform(0.4, len(RIVER_PTS) - 1.2)
        side = rng.choice((-1.0, 1.0)) * rng.uniform(3.2, 5.8)
        x, z = river_point(s, side)
        h = gy(x, z)
        if h < -0.05 or h > 0.9:
            continue
        if abs(x - CAM[0]) < 1.6 and z > 24.0:
            continue
        r = rng.random()
        if r < 0.5:
            # sand-rock sheet (0.54 m tall): seat it on the lowest ground under its
            # footprint and bury half so a low rock crowns out of the bank
            sc = rng.uniform(0.30, 0.55)
            ry_ = rng.uniform(0, 360)
            snk = rng.uniform(0.42, 0.55)
            bio('sandstones', x, z, ry_, sc, sink=snk, y=ground_min(x, z, 2.0 * sc, 1.7 * sc))
        elif r < 0.82:
            # thin pebble sheet (0.18 m tall): seat on the lowest ground under its
            # footprint so the rim is buried in the bank instead of floating over the slope
            sc = rng.uniform(0.45, 1.0)
            place('zzzz_mh_pebbles', x, ground_min(x, z, 0.72 * sc, 0.32 * sc) - 0.035 * sc, z,
                  ry=rng.uniform(0, 360), scale=sc)
        else:
            sc = rng.uniform(0.45, 0.95)
            folder = 'zzzz_mh_rock_01' if rng.random() < 0.5 else 'zzzz_mh_rock_02'
            place(folder, x, ground_min(x, z, 0.36 * sc, 0.36 * sc) -
                  0.18 * summary[folder]['dims'][2] * sc, z, ry=rng.uniform(0, 360), scale=sc)
        stone_n += 1
    # mossy boulders on the banks (seated into the bank)
    for (key, x, z, ry, sc) in (('boulder', -6.4, 9.2, 20, 1.1), ('boulder', -8.4, 4.6, 70, 1.0),
                                ('boulder', -10.4, 2.6, 40, 1.1), ('boulder', 2.2, 6.2, 130, 1.1),
                                ('boulder', 4.6, 3.8, 200, 1.3), ('boulder', -1.4, 12.6, 10, 0.9)):
        h = gy(x, z)
        if h < 0.1 or t.pad_dist(x, z) < 0.5:
            continue
        bio(key, x, z, ry, sc, sink=0.16, y=ground_min(x, z, 0.36 * sc, 0.36 * sc))
    # hero boulders standing in the stream near the clearing (rapids break around them)
    for (x, z) in ((2.1, 31.6), (1.1, 28.8), (2.7, 26.2), (0.2, 24.4), (1.8, 22.0),
                   (-0.6, 19.6), (3.6, 18.6), (0.2, 16.4), (-1.8, 14.6), (4.2, 13.8)):
        folder = 'zzzz_mh_rock_02' if rng.random() < 0.5 else 'zzzz_mh_rock_01'
        if bed_rock(folder, x, z, 0.10, 0.36, 0.85, 1.45, 1.15):
            bed_rock('zzzz_mh_pebbles', x + rng.uniform(-0.5, 0.8), z + rng.uniform(-0.6, 0.4),
                     -0.03, 0.10, 0.8, 1.5)
    # mossy boulders and wet-rock shelves along both stream banks
    for (key, x, z, ry, sc) in (('boulder', 5.6, 24.4, 20, 0.85), ('boulder', 7.4, 28.6, 110, 0.9),
                                ('boulder', -4.4, 21.8, 60, 0.9), ('boulder', 7.8, 33.2, 200, 0.85),
                                ('boulder', 4.6, 15.6, 300, 0.9), ('boulder', -5.6, 11.6, 40, 0.85),
                                ('boulder', 6.6, 25.4, 75, 1.1), ('boulder', -7.6, 15.8, 15, 0.85)):
        h = gy(x, z)
        if h < 0.05:
            continue
        bio(key, x, z, ry, sc, sink=0.18, y=ground_min(x, z, 0.36 * sc, 0.36 * sc))
    # The legacy sparse stone scatter above kept the global rng stream intact; its placements
    # (pebble / sand-rock sheets, floating drifts) are discarded and replaced by the dense
    # compact-rock population below.
    del instances[stone_start:]
    # ------------------------------------------------------------ riverbed + bank rock population
    # Compact rocks only (zzzz_mh_rock_01/02 and builtin boulder 5014): the flat pebble and
    # sand-rock sheets read as caked layers and are not used on the river. The whole bed and
    # both banks are covered by a stratified scatter with Poisson spacing (rocks may touch but
    # never stack) and proportional embedding: bed rocks sit 34-60 % of their height proud of
    # the bed, bank rocks are seated on the lowest ground under their footprint and sunk a
    # further 12 % so no rim ever overhangs the slope or floats.
    rock_rng = random.Random(20261229)
    stone_spots = []

    def stone_free(x, z, rad, gap=1.04):
        for (sx, sz, sr) in stone_spots:
            if (x - sx) ** 2 + (z - sz) ** 2 < (gap * (rad + sr)) ** 2:
                return False
        return True

    def rock_h(folder):
        return max(summary[folder]['dims'][2], 0.05)

    def rock_rad(folder, sc):
        return 0.5 * max(summary[folder]['dims'][0], summary[folder]['dims'][1]) * sc

    def river_frame(s):
        i = max(0.0, min(len(RIVER_PTS) - 1.001, s))
        i0 = int(i)
        f = i - i0
        p0, p1 = RIVER_PTS[i0], RIVER_PTS[i0 + 1]
        x = p0[0] * (1 - f) + p1[0] * f
        z = p0[1] * (1 - f) + p1[1] * f
        rr = p0[3] * (1 - f) + p1[3] * f
        dx = p1[0] - p0[0]
        dz = p1[1] - p0[1]
        ln = math.hypot(dx, dz) or 1.0
        return x, z, dz / ln, -dx / ln, rr

    def put_rock(x, y_bottom, z, folder, kind, sc, rot):
        if kind == 'boulder':
            hgt = 2.0 * BI['boulder'][1]
            add_raw(BI['boulder'][0], x, y_bottom + 0.5 * hgt * sc, z, rot, sc, sc, sc)
        else:
            place(folder, x, y_bottom, z, ry=rot, scale=sc, sy=sc * rock_rng.uniform(0.86, 1.08))

    def bed_rock_at(x, z, folder=None, kind=None, sc=None, frac=None):
        bed = gy(x, z)
        if bed > -0.02 or bed < -1.35:
            return False
        if (x - CAM[0]) ** 2 + (z - CAM[1]) ** 2 < 30.0:
            return False
        if kind is None:
            kind = 'boulder' if rock_rng.random() < 0.24 else 'mh'
        if kind == 'boulder':
            if sc is None:
                sc = rock_rng.uniform(0.16, 0.46)
            hgt = 2.0 * BI['boulder'][1]
            rad = 0.56 * sc
            folder = ''
        else:
            if folder is None:
                folder = 'zzzz_mh_rock_01' if rock_rng.random() < 0.55 else 'zzzz_mh_rock_02'
            if sc is None:
                sc = rock_rng.uniform(0.62, 1.0) if rock_rng.random() < 0.18 else rock_rng.uniform(0.18, 0.58)
            hgt = rock_h(folder)
            rad = rock_rad(folder, sc)
        if not stone_free(x, z, rad):
            return False
        if frac is None:
            frac = rock_rng.uniform(0.34, 0.60)
        bottom = bed - (1.0 - frac) * hgt * sc
        put_rock(x, bottom, z, folder, kind, sc, rock_rng.uniform(0, 360))
        stone_spots.append((x, z, rad))
        return True

    def bank_rock_at(x, z, h):
        kind = 'boulder' if rock_rng.random() < 0.30 else 'mh'
        if kind == 'boulder':
            sc = rock_rng.uniform(0.18, 0.50)
            hgt = 2.0 * BI['boulder'][1]
            rad = 0.56 * sc
            folder = ''
        else:
            folder = 'zzzz_mh_rock_01' if rock_rng.random() < 0.55 else 'zzzz_mh_rock_02'
            sc = rock_rng.uniform(0.62, 0.90) if rock_rng.random() < 0.20 else rock_rng.uniform(0.20, 0.55)
            hgt = rock_h(folder)
            rad = rock_rad(folder, sc)
        if not stone_free(x, z, rad):
            return False
        gm = ground_min(x, z, rad * 0.92, rad * 0.92)
        bottom = gm - 0.30 * hgt * sc
        put_rock(x, bottom, z, folder, kind, sc, rock_rng.uniform(0, 360))
        stone_spots.append((x, z, rad))
        return True

    # named anchors first so the scatter keeps clear of them: the stream hero boulders and
    # the mossy bank boulders (same positions as before, now embedded the same way)
    for (x, z) in ((2.1, 31.6), (1.1, 28.8), (2.7, 26.2), (0.2, 24.4), (1.8, 22.0),
                   (-0.6, 19.6), (3.6, 18.6), (0.2, 16.4), (-1.8, 14.6), (4.2, 13.8)):
        folder = 'zzzz_mh_rock_02' if rock_rng.random() < 0.5 else 'zzzz_mh_rock_01'
        bed_rock_at(x, z, folder=folder, kind='mh', sc=rock_rng.uniform(0.95, 1.3),
                    frac=rock_rng.uniform(0.50, 0.70))
    for (key, x, z, ry, sc) in (('boulder', -6.4, 9.2, 20, 1.1), ('boulder', -8.4, 4.6, 70, 1.0),
                                ('boulder', -10.4, 2.6, 40, 1.1), ('boulder', 2.2, 6.2, 130, 1.1),
                                ('boulder', 4.6, 3.8, 200, 1.3), ('boulder', -1.4, 12.6, 10, 0.9),
                                ('boulder', 5.6, 24.4, 20, 0.85), ('boulder', 7.4, 28.6, 110, 0.9),
                                ('boulder', -4.4, 21.8, 60, 0.9), ('boulder', 7.8, 33.2, 200, 0.85),
                                ('boulder', 4.6, 15.6, 300, 0.9), ('boulder', -5.6, 11.6, 40, 0.85),
                                ('boulder', 6.6, 25.4, 75, 1.1), ('boulder', -7.6, 15.8, 15, 0.85)):
        h = gy(x, z)
        if h < 0.05 or t.pad_dist(x, z) < 0.5:
            continue
        bio(key, x, z, ry, sc, sink=0.17, y=ground_min(x, z, 0.36 * sc, 0.36 * sc))
        stone_spots.append((x, z, 0.44 * sc))

    bed_n = 0
    for row in range(int((len(RIVER_PTS) - 1.7) / 0.070)):
        s = 0.25 + row * 0.070 + rock_rng.uniform(-0.022, 0.022)
        cx, cz, nx, nz, rr = river_frame(s)
        lat = -0.94 * rr
        while lat <= 0.94 * rr:
            x = cx + nx * lat + rock_rng.uniform(-0.20, 0.20)
            z = cz + nz * lat + rock_rng.uniform(-0.20, 0.20)
            if rock_rng.random() < 0.90 and bed_rock_at(x, z):
                bed_n += 1
            lat += 0.44 + rock_rng.uniform(0.0, 0.30)
    bank_n = 0
    for row in range(int((len(RIVER_PTS) - 1.7) / 0.085)):
        s = 0.30 + row * 0.085 + rock_rng.uniform(-0.026, 0.026)
        cx, cz, nx, nz, rr = river_frame(s)
        for side in (-1.0, 1.0):
            lat = 0.66 * rr
            while lat <= 1.08 * rr:
                x = cx + nx * side * lat + rock_rng.uniform(-0.22, 0.22)
                z = cz + nz * side * lat + rock_rng.uniform(-0.22, 0.22)
                h = gy(x, z)
                if (-0.05 <= h <= 1.20 and t.pad_dist(x, z) > 0.5 and
                        (x - CAM[0]) ** 2 + (z - CAM[1]) ** 2 > 26.0):
                    if rock_rng.random() < 0.84 and bank_rock_at(x, z, h):
                        bank_n += 1
                lat += 0.42 + rock_rng.uniform(0.0, 0.26)
    # bowl-wall dressing: the carved valley sides above the waterline get compact mossy
    # rocks (sunk 34 %) so the bare soil slope never reads as a smooth pale bowl. A
    # separate rng stream keeps every earlier and later placement unchanged.
    shore_rng = random.Random(20261230)
    wall_n = 0
    for row in range(int((len(RIVER_PTS) - 1.7) / 0.14)):
        s = 0.25 + row * 0.14 + shore_rng.uniform(-0.045, 0.045)
        cx, cz, nx, nz, rr = river_frame(s)
        for side in (-1.0, 1.0):
            for band in range(2):
                lat = (1.00 + 0.30 * band) * rr + shore_rng.uniform(-0.22, 0.22)
                x = cx + nx * side * lat + shore_rng.uniform(-0.40, 0.40)
                z = cz + nz * side * lat + shore_rng.uniform(-0.40, 0.40)
                h = gy(x, z)
                if not (0.25 < h <= 2.60) or t.pad_dist(x, z) <= 0.5:
                    continue
                if (x - CAM[0]) ** 2 + (z - CAM[1]) ** 2 < 26.0:
                    continue
                folder = 'zzzz_mh_rock_01' if shore_rng.random() < 0.55 else 'zzzz_mh_rock_02'
                sc = shore_rng.uniform(0.62, 0.92) if shore_rng.random() < 0.16 else shore_rng.uniform(0.20, 0.58)
                rad = rock_rad(folder, sc)
                if not stone_free(x, z, rad, gap=0.92):
                    continue
                gm = ground_min(x, z, rad * 0.9, rad * 0.9)
                bottom = gm - 0.34 * rock_h(folder) * sc
                place(folder, x, bottom, z, ry=shore_rng.uniform(0, 360), scale=sc,
                      sy=sc * shore_rng.uniform(0.86, 1.06))
                stone_spots.append((x, z, rad))
                wall_n += 1
    print('river rocks: bed', bed_n, 'bank', bank_n, 'wall', wall_n, 'total', len(stone_spots))
    # fallen logs are the actual mossy UE log meshes (placed in the forest/log block
    # below); the pack 'trunk' prop is a hollow timber crate and must not be used here

    # ------------------------------------------------------------ Unreal Hemlock Forest import
    # Placements exported from the Unreal levels (tools/ue_export_hemlock.py -> build/tests/hemlock_layout.json)
    # and meshes exported by Unreal to GLB (tools/pack_hemlock_ue.py -> zzzz_ue_sm_* packs).
    ue_layout = json.load(open(os.path.join(ROOT, 'build', 'tests', 'hemlock_layout.json')))['levels']['HemlockForest_Scene']
    UE_C = (2500.0, 0.0)     # UE stream centre (cm)
    UE_S = 0.42              # UE level -> scene scale (UE forest spans ~350 m, our valley ~130 m)

    def ue_to_world(tx, ty):
        return ((tx - UE_C[0]) * UE_S * 0.01, (ty - UE_C[1]) * UE_S * 0.01)

    def ue_yaw(q):
        # UE quat (x, y, z, w) -> engine quat (-x, -z, -y, w); yaw about engine +Y
        return math.degrees(2.0 * math.atan2(-q[2], q[3]))

    ue_names = {}
    for folder in folders:
        if folder.startswith('zzzz_ue_'):
            ue_names[folder[len('zzzz_ue_'):].upper()] = folder

    def place_ue(folder, x, z, gyv, yaw=0.0, sc=1.0, sink=0.0, y=None):
        """Place a UE-exported mesh (engine model bounds are recentred) so its UE pivot lands at (x, gyv, z)."""
        m = summary[folder]
        cx = m['min'][0] + m['dims'][0] * 0.5
        cy = m['min'][1] + m['dims'][1] * 0.5
        cz = m['min'][2] + m['dims'][2] * 0.5
        c, s = math.cos(math.radians(yaw)), math.sin(math.radians(yaw))
        wx = x + (cx * c + cz * s) * sc
        wz = z + (-cx * s + cz * c) * sc
        wy = (gyv if y is None else y) + cy * sc + sink
        a = A(folder)
        custom[a['id']] = (a['src'], a['meta'])
        add_raw(a['id'], wx, wy, wz, yaw, sc, sc, sc)

    placed = []

    def far(x, z, d):
        return all((px - x) ** 2 + (pz - z) ** 2 >= d * d for px, pz in placed)

    def inside_rect(x, z, margin):
        for (folder, poly) in rects:
            xs = [p[0] for p in poly]
            zs = [p[1] for p in poly]
            if min(xs) - margin <= x <= max(xs) + margin and min(zs) - margin <= z <= max(zs) + margin:
                return True
        return False

    def seg_dist(x, z, pts):
        best = 1e9
        for i in range(1, len(pts)):
            ax, az = pts[i - 1]
            bx, bz = pts[i]
            dx, dz = bx - ax, bz - az
            l2 = dx * dx + dz * dz
            t = 0.0 if l2 < 1e-9 else max(0.0, min(1.0, ((x - ax) * dx + (z - az) * dz) / l2))
            d2 = (x - (ax + dx * t)) ** 2 + (z - (az + dz * t)) ** 2
            best = min(best, d2)
        return math.sqrt(best)

    TRAIL_PTS = [road_smooth(c) for c in trail_specs + house_paths]

    def on_path(x, z):
        if abs(x - CAM[0]) < 1.5 and z > 21.0:
            return True
        if abs(x - 0.0) < 1.6 and -45.0 < z < -8.0:
            return True
        if abs(x) < 2.2 and 14.0 < z < 24.0:
            return True   # jetty fan
        if seg_dist(x, z, street_path.pts) < 2.1:
            return True
        if z < -40.0 and z > -71.0 and seg_dist(x, z, hill_path.pts) < 2.7:
            return True
        for pts in TRAIL_PTS:
            if seg_dist(x, z, pts) < 1.8:
                return True
        return False

    TREE_KINDS = ('SM_Hemlock_Forest', 'SM_Hemlock_Field', 'SM_Hemlock_Sapling')
    tree_ue = 0
    under_ue = 0
    for idx, it in enumerate(ue_layout):
        mname = it['m']
        folder = ue_names.get(mname.upper())
        if folder is None:
            continue
        if mname in ('SM_Road', 'SM_PinesNeedles'):
            continue
        X, Z = ue_to_world(it['t'][0], it['t'][1])
        if abs(X) > 62.0 or Z < -78.0 or Z > 58.0:
            continue
        if (X - CAM[0]) ** 2 + (Z - CAM[1]) ** 2 < 12.0:
            continue
        h = t.height(X, Z)
        if h < 0.35:
            continue                      # river / stream bed
        if t.pad_dist(X, Z) < 1.4 or inside_rect(X, Z, 1.8):
            continue
        sc = (it['s'][0] + it['s'][1] + it['s'][2]) / 3.0
        yaw = ue_yaw(it['q'])
        if mname.startswith(TREE_KINDS):
            if abs(X) < 19.0 and 8.5 < Z < 43.0:
                continue                  # clearing interior
            if abs(X) < 40.0 and -48.0 < Z <= 8.5:
                continue                  # town terraces + lateral houses + river corridor
            if abs(X) < 48.0 and Z < -42.0:
                continue                  # open sunlit castle hill: tall trees would shade the castle
            if -18.0 < X < 8.0 and Z >= 35.0:
                continue                  # sun gate behind the spawn: daylight reaches the clearing
            # thin the UE grid slightly so the engine stays within budget (deterministic by index)
            tree_ue += 1
            if tree_ue % 10 < 4:
                continue
            place_ue(folder, X, Z, h, yaw, sc, sink=-0.12 * sc)
            placed.append((X, Z))
            if tree_ue % 70 == 0:
                place('zzzz_root_cluster_01', X + rng.uniform(-0.3, 0.3), h - 0.12, Z + rng.uniform(-0.3, 0.3),
                      ry=rng.uniform(0, 360), scale=rng.uniform(0.55, 0.9))
        elif ('Seedling' in mname or 'Fern' in mname or 'Grass' in mname or 'Nettle' in mname
              or 'Clover' in mname or 'Poppy' in mname or 'Dandelion' in mname or 'EldenPlant' in mname
              or 'PlantCover' in mname or 'Vibirnum' in mname or 'VioletDead' in mname):
            if on_path(X, Z):
                continue
            if abs(X) < 2.4 and -45.0 < Z < -8.0:
                continue
            place_ue(folder, X, Z, h, yaw, sc, sink=-0.02 * sc)
            placed.append((X, Z))
            under_ue += 1
        elif 'WaterLily' in mname:
            continue                       # placed on the stream by hand below (layout ones map onto land)
        elif 'Log' in mname:
            continue                       # logs are placed by hand along the stream / banks below
        else:
            # rocks / boulders from the UE layout: skip the mountain-scale Rockbulk meshes
            # (9 m wide, 88k tris; at UE scale 9.8 they became 93 m yellow sheets hiding the
            # sky and wrecking the frame rate) and cap every remaining rock extent.
            if 'Rockbulk' in mname:
                continue
            if abs(X) < 48.0 and Z < 44.0:
                continue
            if (X - CAM[0]) ** 2 + (Z - CAM[1]) ** 2 < 2500.0:
                continue
            m_dims = summary[folder]['dims']
            rock_sc = sc * rng.uniform(0.5, 0.75)
            if max(m_dims) * rock_sc > 16.0:
                continue
            place_ue(folder, X, Z, h, yaw, rock_sc, sink=0.4)

    # --- curated framing hemlocks around the clearing edge and behind the camera (UE hemlock meshes)
    F1, F2, F3 = 'zzzz_ue_sm_hemlock_forest_1a', 'zzzz_ue_sm_hemlock_forest_2a', 'zzzz_ue_sm_hemlock_forest_3a'
    D1, D2, D3 = 'zzzz_ue_sm_hemlock_field_1a', 'zzzz_ue_sm_hemlock_field_1b', 'zzzz_ue_sm_hemlock_field_2a'
    S1, S2, S3 = 'zzzz_ue_sm_hemlock_sapling_1a', 'zzzz_ue_sm_hemlock_sapling_1b', 'zzzz_ue_sm_hemlock_sapling_2a'
    framing = [
        # giant hemlocks on the west flank behind the shelter (frame left)
        (-18.4, 14.8, F1, 0.95), (-21.6, 10.2, F2, 1.0), (-23.2, 17.8, F3, 0.95), (-24.8, 6.8, D3, 1.05),
        (-19.8, 5.6, D1, 1.0), (-25.8, 21.8, F1, 1.0), (-22.8, 26.8, F2, 0.95), (-24.8, 33.0, F3, 1.0),
        (-21.4, 39.4, F1, 0.95), (-27.6, 12.4, D2, 1.1), (-22.6, 45.2, D3, 1.1), (-26.8, 49.8, F2, 1.05),
        (-28.4, 43.6, F3, 1.0), (12.6, 44.8, F1, 1.0), (15.4, 48.8, D3, 1.1),
        (21.6, 42.8, F2, 1.0), (13.2, 39.6, D1, 1.05), (25.8, 36.4, F3, 0.95), (22.4, 30.6, D3, 1.0),
        (20.4, 25.4, D2, 1.05), (24.8, 16.8, F1, 1.0), (28.4, 22.4, D3, 1.05), (27.6, 9.8, D1, 1.0),
        (30.4, 30.6, F2, 1.0), (10.6, 41.8, D2, 1.0), (11.4, 38.6, D1, 0.95), (-30.6, 38.8, F1, 1.0),
        (33.4, 40.6, D3, 1.05), (-27.8, 28.4, F1, 0.9), (-31.6, 18.4, F2, 1.0), (31.8, 17.8, D3, 1.05),
    ]
    for (x, z, folder, sc) in framing:
        h = gy(x, z)
        if h < 0.3:
            continue
        place_ue(folder, x, z, h, rng.uniform(0, 360), sc, sink=-0.1 * sc)
        placed.append((x, z))
        if rng.random() < 0.12:
            rr = rng.uniform(0.6, 0.95)
            place('zzzz_root_cluster_01', x + rng.uniform(-0.35, 0.35), h - 0.12, z + rng.uniform(-0.35, 0.35),
                  ry=rng.uniform(0, 360), scale=rr)
    # hemlocks standing on the rock outcrop top (top-right frame)
    for (x, z, folder, sc) in ((15.2, 11.8, D1, 0.55), (8.9, 14.2, D2, 0.7), (15.6, 18.4, S3, 0.85)):
        h = gy(x, z)
        place_ue(folder, x, z, h, rng.uniform(0, 360), sc, sink=-0.15, y=h)
        placed.append((x, z))

    # young hemlocks, saplings and seedlings clustered around the clearing edge / forest fringe
    for (x, z, folder, sc) in ((-15.6, 11.2, S1, 1.0), (-14.4, 12.6, S2, 0.95), (-19.8, 16.6, S3, 0.85),
                               (-23.4, 13.6, S1, 1.0), (-17.4, 33.8, S3, 0.8), (-14.8, 36.6, S1, 0.95),
                               (10.8, 37.6, S3, 0.8), (14.6, 36.6, S2, 1.0), (18.6, 27.8, S3, 0.85),
                               (-20.8, 29.6, S1, 1.05), (-11.6, 40.6, S2, 0.9), (22.8, 34.6, S3, 0.8),
                               (6.4, 41.4, S3, 0.75), (-6.6, 42.6, S1, 1.0), (26.6, 12.4, S3, 0.85),
                               (-29.6, 24.6, S3, 0.9), (16.8, 22.6, S1, 0.9), (-16.6, 16.0, S1, 0.9)):
        h = gy(x, z)
        if h < 0.3 or not far(x, z, 1.6):
            continue
        place_ue(folder, x, z, h, rng.uniform(0, 360), sc, sink=-0.08 * sc)
        placed.append((x, z))
    # seedlings (tiny 1 m hemlocks) sprinkled along the forest fringe and tree bases
    for i in range(260):
        x = rng.uniform(-30.0, 30.0)
        z = rng.uniform(-20.0, 46.0)
        h = gy(x, z)
        if h < 0.4 or t.pad_dist(x, z) < 1.0 or inside_rect(x, z, 1.0) or on_path(x, z):
            continue
        if abs(x) < 2.4 and -45.0 < z < -8.0:
            continue
        if abs(x) < 12.0 and 8.5 < z < 19.0 and h < 2.0:
            continue                      # keep the open view of the river centre
        if not far(x, z, 1.3):
            continue
        place_ue('zzzz_ue_sm_hemlock_seedling_1a' if rng.random() < 0.5 else 'zzzz_ue_sm_hemlock_seedling_1b',
                 x, z, h, rng.uniform(0, 360), rng.uniform(0.9, 1.7), sink=-0.04)
        placed.append((x, z))

    # fallen logs, stumps, root clusters and deadwood along the stream and forest floor
    # (compact self-built logs on flat bank/floor spots; the Unreal hollow log scans
    # corrupted the packed scene into giant brown sheets and are not used)
    # (stream logs are seated deep in the water: bottom ~0.40 m below the surface so the
    # waterline cuts through the trunk and stones poke up beside it instead of floating)
    for (x, z, yaw, sc, y, folder) in ((-2.2, 13.4, 22.0, 0.92, -0.24, 'zzzz_log_mossy'),
                                       (-10.5, 25.0, -32.0, 0.8, None, 'zzzz_log_fallen'),
                                       (-7.8, 16.6, 64.0, 0.8, None, 'zzzz_log_mossy'),
                                       (0.8, 20.4, 8.0, 0.86, -0.26, 'zzzz_log_mossy'),
                                       (-9.6, 31.6, -18.0, 0.8, None, 'zzzz_log_fallen'),
                                       (7.8, 33.4, 40.0, 0.86, None, 'zzzz_log_mossy'),
                                       (-13.4, 18.6, 12.0, 0.75, None, 'zzzz_log_fallen'),
                                       (14.6, 36.6, -50.0, 0.78, None, 'zzzz_log_mossy')):
        h = gy(x, z)
        place_ue(folder, x, z, h, yaw, sc, sink=-0.10 * sc, y=y)
    for (x, z, ry, sc) in ((-15.8, 12.6, 20, 1.0), (-21.2, 19.6, 130, 1.15), (-13.6, 33.4, 250, 0.9),
                           (16.4, 35.2, 60, 1.05), (-23.8, 28.4, 310, 1.1), (12.4, 41.4, 170, 0.95)):
        h = gy(x, z)
        if h < 0.3:
            continue
        place('zzzz_tree_stump_02', x, h - 0.04, z, ry=ry, scale=sc)
    for i in range(6):
        x = rng.uniform(-30.0, 30.0)
        z = rng.uniform(-10.0, 46.0)
        h = gy(x, z)
        if h < 0.4 or t.pad_dist(x, z) < 1.0 or inside_rect(x, z, 1.0) or on_path(x, z):
            continue
        place('zzzz_root_cluster_01', x, h - 0.12, z, ry=rng.uniform(0, 360), scale=rng.uniform(0.5, 0.8))
        placed.append((x, z))

    # shoreline overhang: small grass, plant cover and ferns rooted in the damp margin
    # (h 0.03-1.10 m) along both banks so the soil edge blends into the clearing instead
    # of ending as a bare line. Separate rng stream: no other placement moves.
    SHORE = ['zzzz_ue_sm_grass', 'zzzz_ue_sm_grass_lush', 'zzzz_ue_sm_grass_lush',
             'zzzz_ue_sm_plantcover_01_lush', 'zzzz_ue_sm_clovers', 'zzzz_ue_sm_clovers_spring',
             'zzzz_ue_sm_fern_1a_lush', 'zzzz_ue_sm_fern_1a']
    shore_n = 0
    for row in range(int((len(RIVER_PTS) - 1.6) / 0.075)):
        s = 0.30 + row * 0.075 + shore_rng.uniform(-0.03, 0.03)
        cx, cz, nx, nz, rr = river_frame(s)
        for side in (-1.0, 1.0):
            lat = (0.66 + shore_rng.uniform(0.0, 0.06)) * rr - 0.0
            while lat <= 1.26 * rr:
                x = cx + nx * side * lat + shore_rng.uniform(-0.30, 0.30)
                z = cz + nz * side * lat + shore_rng.uniform(-0.30, 0.30)
                h = gy(x, z)
                lat += 0.26 + shore_rng.uniform(0.0, 0.22)
                if not (0.03 <= h <= 1.10) or t.pad_dist(x, z) <= 0.5 or on_path(x, z):
                    continue
                if (x - CAM[0]) ** 2 + (z - CAM[1]) ** 2 < 24.0:
                    continue
                if not far(x, z, 0.40):
                    continue
                folder = shore_rng.choice(SHORE)
                sc = shore_rng.uniform(0.50, 1.05) if 'fern' in folder else shore_rng.uniform(0.55, 1.25)
                place_ue(folder, x, z, h, shore_rng.uniform(0, 360), sc, sink=-0.05)
                placed.append((x, z))
                shore_n += 1
    print('shoreline overhang', shore_n)

    # water lilies on the calm stretches of the stream
    for i in range(26):
        s = rng.uniform(0.4, 8.6)
        side = rng.uniform(-3.0, 3.0)
        x, z = river_point(s, side)
        if gy(x, z) > -0.35:
            continue
        sc = rng.uniform(0.75, 1.3)
        place_ue('zzzz_ue_sm_waterlily', x, z, 0.0, rng.uniform(0, 360), sc, y=0.015)

    # ------------------------------------------------------------ understory (UE fern / grass / flowers)
    def scatter_ue(n, xr, zr, kinds, smin, smax, dist=1.25, min_h=0.35):
        got = 0
        for i in range(n * 10):
            if got >= n:
                break
            x = rng.uniform(xr[0], xr[1])
            z = rng.uniform(zr[0], zr[1])
            if not far(x, z, dist):
                continue
            h = gy(x, z)
            if h < min_h or inside_rect(x, z, 0.4) or on_path(x, z):
                continue
            if abs(x) < 2.4 and -45.0 < z < -8.0:
                continue
            if (x - CAM[0]) ** 2 + (z - CAM[1]) ** 2 < 4.0:
                continue
            folder = rng.choice(kinds)
            place_ue(folder, x, z, h, rng.uniform(0, 360), rng.uniform(smin, smax), sink=-0.03)
            placed.append((x, z))
            got += 1

    FERN = ['zzzz_ue_sm_fern_1a', 'zzzz_ue_sm_fern_1a_lush', 'zzzz_ue_sm_fern_1a_lush',
            'zzzz_ue_sm_fern_1a_gold', 'zzzz_ue_sm_fern_1a_lush', 'zzzz_ue_sm_fern_1a']
    GRASS = ['zzzz_ue_sm_grass', 'zzzz_ue_sm_grass_lush', 'zzzz_ue_sm_grass_lush', 'zzzz_ue_sm_grass_gold',
             'zzzz_ue_sm_talldrygrass', 'zzzz_ue_sm_talldrygrass_spring', 'zzzz_ue_sm_nettle',
             'zzzz_ue_sm_nettle_lush']
    LOW = ['zzzz_ue_sm_clovers', 'zzzz_ue_sm_clovers_spring', 'zzzz_ue_sm_dandelion', 'zzzz_ue_sm_dandelion',
           'zzzz_ue_sm_violetdead', 'zzzz_ue_sm_violetdead', 'zzzz_ue_sm_vibirnum', 'zzzz_ue_sm_vibirnum_gold',
           'zzzz_ue_sm_eldenplant_02', 'zzzz_ue_sm_eldenplant_02_lush', 'zzzz_ue_sm_eldenplant_02_gold',
           'zzzz_ue_sm_plantcover_01_lush', 'zzzz_ue_sm_poppy']
    # clearing + banks (dense ferns like the reference stream clearing)
    scatter_ue(170, (-19.0, 19.0), (4.0, 42.0), FERN, 0.75, 1.35, dist=1.15)
    scatter_ue(150, (-19.0, 19.0), (4.0, 42.0), GRASS, 0.75, 1.35, dist=1.0)
    scatter_ue(120, (-19.0, 19.0), (4.0, 42.0), LOW, 0.8, 1.4, dist=0.9)
    # west bank around the shelter and props (outside the walking line)
    scatter_ue(60, (-16.5, -4.5), (19.0, 34.0), FERN, 0.7, 1.25, dist=1.1)
    scatter_ue(50, (-16.5, -4.5), (19.0, 34.0), GRASS + LOW, 0.75, 1.3, dist=1.0)
    # town slope edges and below the castle (between the pads, lateral wings included)
    scatter_ue(110, (-36.0, 36.0), (-46.0, 2.0), FERN, 0.65, 1.15, dist=1.2)
    scatter_ue(100, (-36.0, 36.0), (-46.0, 2.0), GRASS + LOW, 0.7, 1.2, dist=1.1)
    # forest floor behind the camera / flanks
    scatter_ue(140, (-34.0, 34.0), (36.0, 56.0), FERN, 0.85, 1.5, dist=1.3)
    scatter_ue(110, (-38.0, -18.0), (0.0, 40.0), FERN, 0.85, 1.5, dist=1.3)
    scatter_ue(110, (18.0, 38.0), (0.0, 42.0), FERN, 0.85, 1.5, dist=1.3)
    scatter_ue(160, (-34.0, 34.0), (36.0, 56.0), LOW + ['zzzz_ue_sm_eldenplant_01', 'zzzz_ue_sm_grass'],
               0.8, 1.4, dist=1.0)
    scatter_ue(80, (-36.0, -18.0), (0.0, 40.0), GRASS + LOW, 0.8, 1.4, dist=1.1)
    scatter_ue(80, (18.0, 36.0), (0.0, 42.0), GRASS + LOW, 0.8, 1.4, dist=1.1)

    # clumped understory: natural patches of one species around a centre, mixed at the
    # edge, varied scales and colour grades so the ground cover reads layered and blended
    def scatter_clumps(n_clumps, xr, zr, kinds, per=(3, 7), spread=(0.7, 2.0), smin=0.65, smax=1.4,
                       min_h=0.32):
        made = 0
        for ci in range(n_clumps * 12):
            if made >= n_clumps:
                break
            cx = rng.uniform(xr[0], xr[1])
            cz = rng.uniform(zr[0], zr[1])
            hc = gy(cx, cz)
            if hc < min_h or t.pad_dist(cx, cz) < 0.5 or inside_rect(cx, cz, 0.4) or on_path(cx, cz):
                continue
            if (cx - CAM[0]) ** 2 + (cz - CAM[1]) ** 2 < 3.6:
                continue
            folder = rng.choice(kinds)
            for k in range(rng.randint(per[0], per[1])):
                ang = rng.uniform(0.0, 2.0 * math.pi)
                rr = rng.uniform(spread[0], spread[1])
                x = cx + math.cos(ang) * rr
                z = cz + math.sin(ang) * rr
                h = gy(x, z)
                if h < min_h or t.pad_dist(x, z) < 0.45 or inside_rect(x, z, 0.35) or on_path(x, z):
                    continue
                if (x - CAM[0]) ** 2 + (z - CAM[1]) ** 2 < 3.0:
                    continue
                f = folder if rng.random() < 0.72 else rng.choice(kinds)
                if 'cluster1' in f:
                    sc = rng.uniform(0.55, 0.95)
                else:
                    sc = rng.uniform(smin, smax)
                place_ue(f, x, z, h, rng.uniform(0, 360), sc, sink=-0.03)
                placed.append((x, z))
            made += 1

    scatter_clumps(26, (-18.0, 18.5), (5.0, 42.0), FERN, per=(3, 6), spread=(0.6, 1.8), smin=0.55, smax=1.35)
    scatter_clumps(22, (-18.0, 18.5), (5.0, 42.0), GRASS, per=(4, 9), spread=(0.6, 2.2), smin=0.6, smax=1.4)
    scatter_clumps(18, (-18.0, 18.5), (5.0, 42.0), LOW, per=(6, 12), spread=(0.8, 2.6), smin=0.7, smax=1.45)
    scatter_clumps(10, (-16.5, -4.5), (19.0, 34.0), FERN, per=(3, 5), spread=(0.5, 1.5), smin=0.55, smax=1.2)
    scatter_clumps(10, (-16.5, -4.5), (19.0, 34.0), GRASS + LOW, per=(4, 8), spread=(0.6, 1.9))
    scatter_clumps(18, (-36.0, 36.0), (-46.0, 3.0), FERN, per=(3, 6), spread=(0.6, 1.9), smin=0.5, smax=1.2)
    scatter_clumps(20, (-36.0, 36.0), (-46.0, 3.0), GRASS + LOW, per=(4, 8), spread=(0.6, 2.0), smin=0.55, smax=1.25)
    scatter_clumps(18, (-34.0, 34.0), (36.0, 56.0), FERN, per=(3, 6), spread=(0.7, 2.0), smin=0.75, smax=1.5)
    scatter_clumps(14, (-34.0, 34.0), (36.0, 56.0), LOW, per=(5, 10), spread=(0.8, 2.4))
    scatter_clumps(8, (-36.0, -18.0), (0.0, 40.0), FERN, per=(3, 6), spread=(0.6, 1.8), smin=0.75, smax=1.5)
    scatter_clumps(8, (18.0, 36.0), (0.0, 42.0), FERN, per=(3, 6), spread=(0.6, 1.8), smin=0.75, smax=1.5)
    scatter_clumps(12, (-30.0, 30.0), (-61.0, -42.0), GRASS + LOW, per=(4, 8), spread=(0.7, 2.2), smin=0.5, smax=1.1, min_h=3.0)
    scatter_clumps(10, (-24.0, 24.0), (-70.0, -52.0), LOW, per=(4, 8), spread=(0.8, 2.4), smin=0.5, smax=1.1, min_h=6.0)
    # extra dense understory in the visible clearing and along both stream banks
    scatter_clumps(16, (-15.0, 16.0), (6.0, 34.0), FERN, per=(4, 8), spread=(0.8, 2.4), smin=0.5, smax=1.3)
    scatter_clumps(18, (-15.0, 16.0), (6.0, 34.0), GRASS, per=(6, 12), spread=(0.9, 2.8), smin=0.55, smax=1.35)
    scatter_clumps(18, (-15.0, 16.0), (6.0, 34.0), LOW, per=(8, 14), spread=(1.0, 3.0), smin=0.65, smax=1.45)
    scatter_clumps(10, (-10.0, 12.0), (5.0, 20.0), FERN + GRASS, per=(4, 8), spread=(0.8, 2.2), smin=0.5, smax=1.25, min_h=0.28)

    # hill flanks: ferns and grass on the sculpted castle hill beside the road
    scatter_clumps(14, (-16.0, 16.0), (-57.5, -42.0), FERN, per=(3, 6), spread=(0.6, 1.9), smin=0.5, smax=1.1, min_h=3.0)
    scatter_clumps(16, (-15.0, 15.0), (-57.0, -42.0), GRASS, per=(4, 8), spread=(0.7, 2.1), smin=0.55, smax=1.2, min_h=3.0)
    scatter_clumps(12, (-14.0, 14.0), (-57.0, -42.5), LOW, per=(5, 10), spread=(0.8, 2.2), smin=0.6, smax=1.25, min_h=3.0)

    # road-edge overgrowth: grass, clover and small stones tucked into the cobble
    # margins so the paving blends into the soil instead of ending as a clean ribbon
    def road_margin_dressing(path, step=1.55, skip_rect=False):
        n = max(2, int(path.total / step) + 1)
        for k in range(n):
            s = min(path.total - 0.2, 0.3 + k * (path.total - 0.6) / max(n - 1, 1))
            (px, pz), (tx, tz) = path.at(s)
            sxn, szn = tz, -tx
            for side in (-1.0, 1.0):
                if rng.random() < 0.30:
                    continue
                lat = side * rng.uniform(0.86, 1.42)
                x = px + sxn * lat
                z = pz + szn * lat
                if skip_rect and inside_rect(x, z, 0.5):
                    continue
                if z < -57.3 and abs(x) < 24.0:
                    continue
                if seg_dist(x, z, path.pts) < 0.78 or not far(x, z, 0.55):
                    continue
                h = gy(x, z)
                if h < 1.0:
                    continue
                r = rng.random()
                if r < 0.42:
                    f = rng.choice(GRASS)
                    sc = rng.uniform(0.55, 0.95)
                elif r < 0.62:
                    f = rng.choice(LOW)
                    sc = rng.uniform(0.65, 1.05)
                elif r < 0.80:
                    f = rng.choice(FERN)
                    sc = rng.uniform(0.5, 0.85)
                elif r < 0.93:
                    f = 'zzzz_mh_rock_01' if rng.random() < 0.5 else 'zzzz_mh_rock_02'
                    sc = rng.uniform(0.55, 1.0)
                    place(f, x, h - 0.38 * sc, z, ry=rng.uniform(0, 360), scale=sc, sy=sc * 0.8)
                    placed.append((x, z))
                    continue
                else:
                    f = rng.choice(['zzzz_ue_sm_plantcover_01_lush', 'zzzz_ue_sm_clovers_spring'])
                    sc = rng.uniform(0.6, 1.0)
                place_ue(f, x, z, h, rng.uniform(0, 360), sc, sink=-0.04)
                placed.append((x, z))
    road_margin_dressing(hill_path, step=1.35)
    road_margin_dressing(street_path, step=1.55, skip_rect=True)

    # village door firelight already placed per door above; warm glow inside the two lower houses
    for (folder, hx, hz, ry, py, sc) in HOUSES[:2]:
        fire_light(hx, py + 1.6 * sc, hz, lumens=120.0, radius=6.0, kelvin=2350.0, flicker=0.3)

    # ------------------------------------------------------------ terrain paint: roads, banks, forest floor
    def paint_dab(x, z, radius, layer, strength):
        t.ops.append({'type': 'paintLayer', 'center': [x, gy(x, z), z], 'radius': float(radius),
                      'bmin': [0.0, 0.0, 0.0], 'bmax': [0.0, 0.0, 0.0],
                      'layer': int(layer), 'strength': float(strength)})

    def paint_along_paths(paths, radius, layer, strength, spacing=2.2, jitter=0.5, start=0.0, end=0.0):
        for path in paths:
            span = path.total - start - end
            n = max(2, int(span / spacing) + 1)
            for k in range(n):
                s = start + span * k / max(n - 1, 1)
                (px, pz), (tx, tz) = path.at(s)
                ox, oz = -tz, tx
                j = jitter * (rng.random() * 2.0 - 1.0)
                paint_dab(px + ox * j, pz + oz * j, radius * rng.uniform(0.85, 1.15), layer, strength)

    # dirt road body under the laid tiles and wide soft shoulders beside them
    paint_along_paths([street_path], 2.4, 3, 2.2, spacing=2.1, jitter=0.7, start=0.2, end=0.2)
    paint_along_paths([street_path], 1.9, 0, 1.4, spacing=3.0, jitter=1.9, start=0.5, end=0.5)
    paint_along_paths([hill_path], 2.5, 3, 2.4, spacing=1.9, jitter=0.75, start=0.2, end=0.2)
    paint_along_paths([hill_path], 2.0, 0, 1.5, spacing=2.6, jitter=1.8, start=0.4, end=0.4)
    # soft dirt foot trails from the spawn to the jetty and shelters (no road tiles)
    def paint_polyline(pts, radius, layer, strength, spacing=2.4):
        acc = spacing
        for i in range(len(pts)):
            if i > 0:
                acc += math.hypot(pts[i][0] - pts[i - 1][0], pts[i][1] - pts[i - 1][1])
            if i == 0 or acc >= spacing:
                paint_dab(pts[i][0], pts[i][1], radius, layer, strength)
                acc = 0.0

    for ctrl in trail_specs:
        paint_polyline(road_smooth(ctrl), 1.5, 3, 1.7, spacing=2.2)
    # faint trails from the street up to each house
    for ctrl in house_paths:
        near = abs(ctrl[-1][0]) < 24.0
        paint_polyline(road_smooth(ctrl), 1.5 if near else 2.2, 3, 1.3, spacing=2.8 if near else 4.6)
    # eroded mud / gravel banks along the stream
    for i in range(len(RIVER_PTS)):
        rx, rz, bed, rr = RIVER_PTS[i]
        if i + 1 < len(RIVER_PTS):
            nx, nz = RIVER_PTS[i + 1][0] - rx, RIVER_PTS[i + 1][1] - rz
        else:
            nx, nz = RIVER_PTS[i][0] - RIVER_PTS[i - 1][0], RIVER_PTS[i][1] - RIVER_PTS[i - 1][1]
        ln = math.hypot(nx, nz) or 1.0
        ox, oz = nz / ln, -nx / ln
        # cover the whole damp bank ring (waterline up the carved sides) with wide
        # overlapping dabs so the bank reads as one continuous damp earth band around
        # the stream, never a smooth pale bowl with gaps between patches
        offs = (0.86,) + ((1.30,) if i % 2 == 0 else ())
        for side in (-1.0, 1.0):
            for kf in offs:
                px = rx + ox * rr * side * kf
                pz = rz + oz * rr * side * kf
                if gy(px, pz) < 2.6:
                    paint_dab(px, pz, 3.5 if kf < 1.0 else 3.2, 3, 2.1)
    # eroded stone-and-mud riverbed: paint the submerged channel with the mud/soil
    # layer so the bed seen through the water reads as dark damp silt and gravel
    # instead of the green mossy cliff strata layer
    for i in range(len(RIVER_PTS)):
        rx, rz, bed, rr = RIVER_PTS[i]
        if i + 1 < len(RIVER_PTS):
            nx, nz = RIVER_PTS[i + 1][0] - rx, RIVER_PTS[i + 1][1] - rz
        else:
            nx, nz = RIVER_PTS[i][0] - RIVER_PTS[i - 1][0], RIVER_PTS[i][1] - RIVER_PTS[i - 1][1]
        ln = math.hypot(nx, nz) or 1.0
        ox, oz = nz / ln, -nx / ln
        for k in (-0.45, 0.0, 0.45):
            paint_dab(rx + ox * rr * k, rz + oz * rr * k, rr * 0.72, 3, 2.1)
    # forest floor dabs: suppress the bright dry-grass patches in the clearing and woods
    for i in range(40):
        x = rng.uniform(-40.0, 40.0)
        z = rng.uniform(-12.0, 56.0)
        if t.pad_dist(x, z) < 0.5 or inside_rect(x, z, 0.8):
            continue
        if z < -44.0 or (abs(x) < 2.2 and -42.0 < z < -8.0):
            continue
        paint_dab(x, z, rng.uniform(3.2, 6.4), 0, rng.uniform(1.0, 1.5))
    # sunlit meadow patches on the town slope and beside the stream
    for i in range(16):
        if i < 8:
            x = rng.uniform(-34.0, 34.0)
            z = rng.uniform(-44.0, 0.0)
        else:
            x = rng.uniform(-6.0, 22.0)
            z = rng.uniform(30.0, 46.0)
        if t.pad_dist(x, z) < 0.5 or inside_rect(x, z, 0.8):
            continue
        paint_dab(x, z, rng.uniform(3.0, 5.4), 2, rng.uniform(0.45, 0.8))
    # mossy rock / exposed earth patches on the outcrop, cliff flanks and castle hill
    for (x, z, r, s) in ((12.0, 12.0, 4.5, 0.85), (15.5, 19.0, 4.0, 0.8), (8.0, 9.0, 3.6, 0.75),
                         (9.5, 17.0, 3.8, 0.7), (14.0, 7.0, 3.2, 0.75), (-3.0, -12.0, 3.5, 0.6),
                         (5.0, -18.0, 3.6, 0.55), (-2.0, -30.0, 3.8, 0.6), (3.0, -38.0, 3.4, 0.55),
                         (-22.0, -69.0, 4.6, 0.7), (24.0, -72.0, 4.6, 0.7), (0.0, -89.0, 5.2, 0.75),
                         (-36.0, -22.0, 4.0, 0.7), (38.0, -26.0, 4.0, 0.7)):
        paint_dab(x, z, r, 1, s)
    # dark earthy soil dabs across the clearing, town hill and castle hill so the bright
    # dry-grass layer gives way to rich ground under the foliage (soft, overlapping)
    soil_pts = [(-4.0, 34.0), (-1.0, 29.0), (-6.5, 26.5), (2.6, 24.0), (-3.0, 20.5), (4.5, 18.5),
                (-1.0, 15.0), (-8.0, 16.0), (-12.0, 25.0), (7.5, 13.0), (11.0, 20.0), (2.0, 34.5),
                (-9.0, 36.0), (6.5, 38.0), (14.0, 31.0), (-14.0, 32.0), (1.0, 9.5), (-5.0, 5.0),
                (5.0, 2.0), (-1.0, -6.0), (-9.0, -10.0), (9.0, -11.0), (1.5, -17.0), (-6.5, -20.0),
                (7.0, -25.5), (-2.0, -28.0), (-12.5, -29.0), (13.0, -32.0), (2.0, -35.0),
                (-5.5, -38.5), (5.5, -42.0), (0.0, -45.5), (-16.0, -20.5), (17.5, -18.0),
                (-24.0, -22.0), (24.5, -24.0), (-9.0, 43.0), (9.5, 45.0), (20.0, 37.0), (-20.0, 39.0),
                (-4.0, -55.0), (3.0, -62.0), (-7.0, -68.0), (7.0, -71.0), (-18.0, -66.0), (18.0, -64.0),
                (28.0, -48.0), (-28.0, -50.0)]
    for (sx, sz) in soil_pts[:26]:
        paint_dab(sx, sz, rng.uniform(3.2, 4.8), 3, rng.uniform(1.4, 1.9))
    # the wide west clearing bank in the foreground of the spawn view: fixed dabs (no
    # rng draws) so the pale base ground does not show between patches around the camera
    for (sx, sz, dr_, st_) in ((-6.0, 31.0, 4.4, 1.7), (-7.5, 28.5, 4.0, 1.6), (-4.5, 26.5, 3.8, 1.6),
                               (-2.5, 31.5, 3.6, 1.5), (-8.5, 33.0, 4.4, 1.7), (-5.5, 24.5, 3.6, 1.5),
                               (-9.5, 29.5, 4.0, 1.6), (-3.5, 23.0, 3.6, 1.5), (-11.0, 27.0, 4.0, 1.6),
                               (-1.5, 32.5, 3.4, 1.4), (-10.5, 34.5, 4.2, 1.6), (-0.5, 35.5, 3.6, 1.5)):
        if t.pad_dist(sx, sz) < 0.5 or inside_rect(sx, sz, 0.8):
            continue
        paint_dab(sx, sz, dr_, 3, st_)
    print('paint dabs', sum(1 for op in t.ops if op['type'] == 'paintLayer'))

    # small natural boulders scattered on the hill flanks (no oversized rim stacks,
    # no slab cliffs: the hill stays a soft grass-and-soil slope with small stones)
    for (x, z, sc) in ((-4.6, -43.4, 1.15), (4.4, -44.8, 1.25), (-5.0, -46.6, 0.95), (4.9, -48.2, 1.05),
                       (-5.4, -50.6, 1.2), (5.3, -52.0, 1.0), (-6.2, -53.4, 1.3), (6.0, -54.8, 1.1),
                       (-12.0, -47.5, 1.3), (13.0, -46.0, 1.2), (-18.0, -51.0, 1.4), (19.0, -50.0, 1.25),
                       (-26.0, -56.5, 1.45), (27.0, -55.5, 1.35), (-15.0, -58.0, 1.1), (16.5, -59.0, 1.15),
                       (-33.0, -64.0, 1.5), (33.0, -63.0, 1.4), (-30.0, -78.0, 1.4), (30.5, -79.0, 1.35),
                       (-22.5, -99.0, 1.3), (23.0, -98.0, 1.25), (-7.0, -100.5, 1.1), (8.0, -100.0, 1.05)):
        h = gy(x, z)
        if h < 2.0:
            continue
        place('zzzz_mh_rock_01' if rng.random() < 0.5 else 'zzzz_mh_rock_02', x, h - 0.4 * sc, z,
              ry=rng.uniform(0, 360), scale=sc, sy=sc * rng.uniform(0.75, 1.0))
    # rich ground cover dabs across the castle hill face (z -40..-56) so the slope
    # reads as mossy soil and grass instead of bare pale dry grass
    for i in range(64):
        hx = rng.uniform(-18.0, 18.0)
        hz = rng.uniform(-56.0, -40.0)
        paint_dab(hx, hz, rng.uniform(3.2, 5.6), 0 if rng.random() < 0.62 else 3, rng.uniform(1.3, 2.0))
    # leafy bushes at the clearing edges, house corners and forest fringe
    for (x, z, ry, sc) in ((-14.8, 22.8, 20, 0.85), (-12.6, 29.4, 130, 0.75), (-17.4, 35.2, 250, 0.9),
                           (10.2, 24.6, 60, 0.8), (12.6, 27.8, 190, 0.95), (6.2, 38.2, 310, 0.85),
                           (-6.8, 40.6, 85, 0.78), (15.2, 34.6, 140, 0.9), (-22.6, 16.2, 40, 0.85),
                           (-19.4, -9.2, 160, 0.8), (15.8, -8.4, 230, 0.9), (-17.6, -27.6, 75, 0.82),
                           (13.6, -28.4, 10, 0.86), (-4.8, -43.6, 120, 0.8), (5.6, -44.2, 200, 0.84),
                           (-36.8, -9.4, 30, 0.9), (35.6, -10.8, 280, 0.88), (24.4, 30.8, 15, 0.8)):
        h = gy(x, z)
        if h < 0.4 or t.pad_dist(x, z) < 0.4 or inside_rect(x, z, 0.6) or on_path(x, z):
            continue
        place('zzzz_mh_bush_01', x, h - 0.08, z, ry=ry, scale=sc)
    # extra stumps with root flare around the clearing and forest fringe
    for (x, z, ry, sc) in ((13.8, 30.4, 40, 0.85), (-11.8, 35.8, 160, 0.95), (18.6, 41.2, 260, 1.0),
                           (4.8, 43.2, 20, 0.8)):
        h = gy(x, z)
        if h < 0.4 or t.pad_dist(x, z) < 0.6 or inside_rect(x, z, 0.6) or on_path(x, z):
            continue
        place('zzzz_tree_stump_02', x, h - 0.05, z, ry=ry, scale=sc)

    spawn = (CAM[0], CAM[1])
    sy = gy(spawn[0], spawn[1]) + 0.02
    # engine terrain volume: chunkWorld = chunkSize * voxelSize = 16 m, volume centred on
    # (0, *, 0): 10 x 4 x 16 chunks -> x -80..80, y -16..48, z -128..128. (The old 8x4x10
    # grid only reached z -80 / x +-64, leaving the whole castle interior north of -80,
    # the back wall and its forest on no terrain - tiles and wall bases floated over the
    # void - and the volume edge showed as a white rift from aerial views.)
    data = {
        'version': 2, 'terrainSeed': 771, 'chunkGridSize': [10, 4, 16], 'chunkSize': 32, 'voxelSize': 0.5,
        'terrainPreset': 'flat', 'csgOps': t.ops, 'instances': instances,
        'customAssets': [{'assetId': a, 'sourcePath': custom[a][0], 'metaPath': custom[a][1], 'unitScale': 1.0}
                         for a in sorted(custom)],
        'customTextures': [], 'materialOverrides': [],
        'environment': {'present': True, 'skyPath': 'assets/sky.hdr', 'physicalSky': True,
                        'sunElevation': 1.0, 'sunAzimuth': -0.85,
                        'wetness': 0.0, 'rainIntensity': 0.0, 'puddleAmount': 0.0,
                        'cloudCoverage': 0.30, 'cloudDensity': 0.38,
                        'fogDensity': 0.00002, 'fogStartDist': 36.0, 'sunIntensity': 3.0,
                        'volumetricDensity': 0.0010,
                        'primaryGroundTexture': 'terrain_ground', 'exposureKey': 0.16},
        'playerPose': {'present': True, 'position': [spawn[0], sy + CAM[2], spawn[1]], 'yaw': 0.0, 'pitch': 0.0,
                       'mode': 'walk'},
    }
    with open(OUT, 'w') as f:
        json.dump(data, f, indent=2)
    c = collections.Counter(i['assetId'] for i in instances)
    print('wrote', OUT, 'instances', len(instances), 'csgOps', len(t.ops), 'customAssets', len(custom))
    print('spawn foot', spawn[0], round(sy, 2), spawn[1], 'firs placed', len(placed),
          'terrain at castle pad', round(gy(0, CASTLE_PAD[2]), 2))
    print(dict(c))

    cyy = (CAM[0], CAM[1], sy + CAM[2])

    def show(name, x, z, y0, y1, half_w=0.0):
        pl = project(x - half_w, y0, z, cyy)
        pr = project(x + half_w, y0, z, cyy)
        pt = project(x, y1, z, cyy)
        if pl and pr and pt:
            print('  %-24s x %.2f..%.2f  top_y %.2f  base_y %.2f' % (name, pl[0], pr[0], pt[1], pl[1]))
    show('castle keep', 0.0, CASTLE_PAD[2], CASTLE_PAD[1], CASTLE_PAD[1] + castle_top * CASTLE_SCALE, 25.7)
    show('castle gate front', 0.0, CASTLE_PAD[2] + 12.5 * CASTLE_SCALE, CASTLE_PAD[1], CASTLE_PAD[1] + 12.0, 8.0)
    for (folder, hx, hz, ry, py, sc) in HOUSES:
        show('%s (%.0f,%.0f)' % (folder.replace('zzzz_mh_', ''), hx, hz), hx, hz, py, py + A(folder)['dims'][2] * sc,
             A(folder)['dims'][0] * 0.5 * sc)
    show('shelter_02', -10.6, 20.6, gy(-10.6, 20.6), gy(-10.6, 20.6) + 5.4, 4.0)
    show('outcrop A top', 10.5, 12.5, 11.0, 11.0, 4.5)


if __name__ == '__main__':
    main()
