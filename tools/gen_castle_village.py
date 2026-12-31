"""Generate projects/templates/castle_village.scene.json: a castle on a hill with a village below.

Terrain: flat base + a wide gentle mound and a rounded castle knoll built from
AddSphere CSG ops, a flattened castle plateau (flattenPad) and a flattened pad
under each village house. 12 kit-built village houses (8x8 m, stone walls, gabled
roof, wooden floor, openable original wooden door leaf, candle, chest, stool)
line the winding approach up the hill; the castle on the plateau is assembled from
the modular_fort_01 building kit (two round towers, thin curtain walls, a gate
piece, fire pit, braziers).

Run: python tools/gen_castle_village.py
"""
import json
import math
import os
import random

import road_bake

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "projects", "templates", "castle_village.scene.json")

# kit pieces (procedural palette assets)
STONE_WALL, STONE_WALL_DOOR, STONE_WALL_WINDOW = 3002, 3003, 3004
WOOD_FLOOR, ROOF_SLOPE, WOODEN_DOOR, GLASS_PANE = 3006, 3009, 3013, 3019
# building kit pieces declared as custom assets (files under assets_src/buildings)
def _p(folder, glb):
    return ("assets_src/packs/%s/%s.glb" % (folder, glb),
            "assets_src/packs/%s/%s.meta.json" % (folder, folder))

FORT_TOWER, FORT_GATE = 8250, 8251
FORT_WALL_01, FORT_WALL_03, FORT_WALL_04 = 8252, 8253, 8254
FORT_FIRE_PIT = 8255
FORT_CUSTOM = {
    FORT_TOWER: _p("zzzz_fort_tower_round", "fort_tower_round"),
    FORT_GATE: _p("zzzz_fort_gate", "fort_gate"),
    FORT_WALL_01: _p("zzzz_fort_wall_01", "fort_wall_01"),
    FORT_WALL_03: _p("zzzz_fort_wall_03", "fort_wall_03"),
    FORT_WALL_04: _p("zzzz_fort_wall_04", "fort_wall_04"),
    FORT_FIRE_PIT: _p("zzzz_fort_fire_pit", "fort_fire_pit"),
}
FIRE_LIGHT = 3105

PACKS = {
    "candle": (8101, "assets_src/packs/zz_brass_candleholders/brass_candleholders_4k.gltf", "assets_src/packs/zz_brass_candleholders/zz_brass_candleholders.meta.json", 0.84),
    "goblets": (8102, "assets_src/packs/zz_brass_goblets/brass_goblets_4k.gltf", "assets_src/packs/zz_brass_goblets/zz_brass_goblets.meta.json", 0.28),
    "stool": (8113, "assets_src/models/folding_wooden_stool/folding_wooden_stool_4k.gltf", "assets_src/models/folding_wooden_stool/folding_wooden_stool.meta.json", 0.44),
    "chest": (8114, "assets_src/models/treasure_chest/treasure_chest_4k.gltf", "assets_src/models/treasure_chest/treasure_chest.meta.json", 0.62),
    "barrel": (8115, "assets_src/models/wine_barrel_01/wine_barrel_01_4k.gltf", "assets_src/models/wine_barrel_01/wine_barrel_01.meta.json", 0.88),
    "lantern": (8110, "assets_src/models/Lantern_01/Lantern_01_4k.gltf", "assets_src/models/Lantern_01/Lantern_01.meta.json", 0.30),
    "fir": (8206, "assets_src/packs/zz_fir_tree_01/zz_fir_tree_01.glb", "assets_src/packs/zz_fir_tree_01/zz_fir_tree_01.meta.json", 18.96),
    "islandtree": (8207, "assets_src/packs/zz_island_tree_02/zz_island_tree_02.glb", "assets_src/packs/zz_island_tree_02/zz_island_tree_02.meta.json", 3.41),
    "smalltree": (8208, "assets_src/packs/zz_tree_small_02/zz_tree_small_02.glb", "assets_src/packs/zz_tree_small_02/zz_tree_small_02.meta.json", 4.58),
    "moss01": (8204, "assets_src/packs/zz_rock_moss_set_01/zz_rock_moss_set_01.glb", "assets_src/packs/zz_rock_moss_set_01/zz_rock_moss_set_01.meta.json", 1.21),
    "moss02": (8205, "assets_src/packs/zz_rock_moss_set_02/zz_rock_moss_set_02.glb", "assets_src/packs/zz_rock_moss_set_02/zz_rock_moss_set_02.meta.json", 0.74),
    "boulder": (8111, "assets_src/models/boulder_01/boulder_01_4k.gltf", "assets_src/models/boulder_01/boulder_01.meta.json", 1.0),
    "fern": (8112, "assets_src/models/fern_02/fern_02_4k.gltf", "assets_src/models/fern_02/fern_02.meta.json", 0.42),
    "grassb": (8209, "assets_src/packs/zz_grass_bermuda_01/zz_grass_bermuda_01.glb", "assets_src/packs/zz_grass_bermuda_01/zz_grass_bermuda_01.meta.json", 0.22),
    "grassm": (8210, "assets_src/packs/zz_grass_medium_01/zz_grass_medium_01.glb", "assets_src/packs/zz_grass_medium_01/zz_grass_medium_01.meta.json", 0.23),
    "celandine": (8214, "assets_src/packs/zz_celandine_01/zz_celandine_01.glb", "assets_src/packs/zz_celandine_01/zz_celandine_01.meta.json", 0.20),
}

ADD_SPHERES = [
    (0.0, 6.0 - 120.0, -20.0, 120.0),   # wide gentle mound, top y=6.0 at (0,-20)
    (0.0, 9.2 - 26.0, -20.0, 26.0),     # castle knoll, top y=9.2 at (0,-20)
]
CASTLE_PAD = (0.0, 8.4, -20.0, 12.0, 9.5, 4.0)  # cx, padY, cz, halfX, halfZ, blend

# houses: (cx, cz, facing) facing 'E' door to +X, 'W' door to -X
HOUSES = [
    (-10.5, 34.0, "E"), (10.5, 34.0, "W"),
    (-10.5, 23.5, "E"), (10.5, 23.5, "W"),
    (-10.5, 13.0, "E"), (10.5, 13.0, "W"),
    (-10.5, 2.5, "E"), (10.5, 2.5, "W"),
    (-10.5, -4.5, "E"), (10.5, -4.5, "W"),
    (-21.5, 17.5, "E"), (21.5, 28.0, "W"),
]
HOUSE_W = 8.0  # x -4..4, z -4..4 (door on local +Z wall)
SPAWN = (0.0, 36.0)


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
        self.ops.append({"type": "addSphere", "center": [cx, cy, cz], "radius": r,
                         "bmin": [0.0, 0.0, 0.0], "bmax": [0.0, 0.0, 0.0]})

    def pad(self, cx, pad_y, cz, hx, hz, blend):
        self.pads.append((cx, pad_y, cz, hx, hz, blend))
        self.ops.append({"type": "flattenPad", "center": [cx, pad_y, cz], "radius": blend,
                         "bmin": [cx - hx, pad_y, cz - hz], "bmax": [cx + hx, pad_y, cz + hz]})

    def height_raw(self, x, z):
        h = 0.0
        for (cx, cy, cz, r) in ADD_SPHERES:
            d2 = (x - cx) ** 2 + (z - cz) ** 2
            if d2 < r * r:
                h = max(h, cy + math.sqrt(r * r - d2))
        return h

    def height(self, x, z):
        h = self.height_raw(x, z)
        for (cx, py, cz, hx, hz, blend) in self.pads:
            dx = max((cx - hx) - x, x - (cx + hx))
            dz = max((cz - hz) - z, z - (cz + hz))
            outx = max(dx, 0.0)
            outz = max(dz, 0.0)
            if outx > 0 or outz > 0:
                box = math.hypot(outx, outz)
            else:
                box = max(dx, dz)
            if box <= 0.0:
                h = py
            elif blend > 0.0 and box < blend:
                w = 1.0 - smoothstep(0.0, blend, box)
                h = h * (1.0 - w) + py * w
        return h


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


def rot2(lx, lz, deg):
    """Ry(deg) applied to the local offset (lx, lz)."""
    c, s = math.cos(math.radians(deg)), math.sin(math.radians(deg))
    return lx * c + lz * s, -lx * s + lz * c


instances = []
custom = {}


def add(aid, x, y, z, ry=0.0, sx=1.0, sy=1.0, sz=1.0, rx=0.0, extra=None, rz=0.0):
    if aid in FORT_CUSTOM:
        custom[aid] = FORT_CUSTOM[aid]
    inst = {
        "id": str(1000 + len(instances)),
        "assetId": aid,
        "transform": mat(x, y, z, ry, rx, sx, sy, sz, rz),
        "anchored": True,
        "materialOverrideId": -1,
        "physicsState": {"linearVelocity": [0, 0, 0], "angularVelocity": [0, 0, 0],
                         "sleeping": True, "awake": False},
    }
    if extra:
        inst.update(extra)
    instances.append(inst)
    return inst


def pack(name, x, y, z, ry=0.0, scale=1.0, sx_=None, sz_=None):
    aid, src, meta, raw_h = PACKS[name]
    custom[aid] = (src, meta)
    return add(aid, x, y, z, ry, sx_ if sx_ else scale, scale, sz_ if sz_ else scale)


def fire_light(x, y, z, lumens, radius, kelvin=2300.0, flicker=0.3):
    return add(FIRE_LIGHT, x, y, z, extra={
        "lightType": 2, "lightLumens": lumens, "lightKelvin": kelvin, "lightRadius": radius,
        "lightConeDeg": 45.0, "lightFlicker": flicker, "lightCastShadow": True})


def build_house(t, cx, cz, facing, seed):
    rng = random.Random(seed)
    base = t.height_raw(cx, cz) if False else None
    # pad height = natural terrain (after adds) at the house centre
    pad_y = t.height_raw(cx, cz)
    t.pad(cx, pad_y, cz, 5.0, 5.0, 1.8)
    ry = 90.0 if facing == "E" else -90.0  # local +Z (door wall) -> world +X / -X

    def place(aid, lx, ly, lz, ry_local=0.0, sx=1.0, sy=1.0, sz=1.0):
        wx, wz = rot2(lx, lz, ry)
        add(aid, cx + wx, pad_y + ly, cz + wz, ry=ry + ry_local if ry_local != 0.0 else ry, sx=sx, sy=sy, sz=sz)

    def place_pack(name, lx, ly_local, lz, ry_local=0.0, scale=1.0):
        aid, src, meta, raw_h = PACKS[name]
        custom[aid] = (src, meta)
        wx, wz = rot2(lx, lz, ry)
        add(aid, cx + wx, pad_y + ly_local, cz + wz, ry=ry + ry_local, sx=scale, sy=scale, sz=scale)

    # walls: front (+Z local) with door + windows, back with windows, sides with windows
    front = {(-3): "wall", (-1): "door", 1: "window", 3: "wall"}
    back = {-3: "window", -1: "wall", 1: "wall", 3: "window"}
    side = {-3: "wall", -1: "window", 1: "wall", 3: "window"}
    kinds = {"wall": STONE_WALL, "door": STONE_WALL_DOOR, "window": STONE_WALL_WINDOW}

    def wall_row(row, along_x, fixed, ry_local):
        for c, k in row.items():
            if along_x:
                place(kinds[k], c, 1.5, fixed)
            else:
                place(kinds[k], fixed, 1.5, c, ry_local=90.0)
            if k == "window":
                if along_x:
                    place(GLASS_PANE, c, 1.9, fixed)
                else:
                    place(GLASS_PANE, fixed, 1.9, c, ry_local=90.0)

    wall_row(front, True, 4.0, 0.0)
    wall_row(back, True, -4.0, 0.0)
    wall_row(side, False, -4.0, 0.0)
    wall_row(side, False, 4.0, 0.0)
    # openable wooden door leaf in the door opening (hinged by the traversal door runtime)
    place(WOODEN_DOOR, -1.0, 1.1, 4.0)
    # oak plank floor (top at +0.175)
    for lx in (-3, -1, 1, 3):
        for lz in (-3, -1, 1, 3):
            place(WOOD_FLOOR, lx, 0.05, lz)
    # pitched roof, ridge along local Z
    for lz in (-3, -1, 1, 3):
        place(ROOF_SLOPE, 0.0, 3.75, lz, sx=4.0)
    # interior: candle + fire light, stool, goblets on the floor by the candle, chest in a corner
    cxl, czl = -2.4, 1.6
    place_pack("candle", cxl, 0.175 + 0.42, czl, ry_local=rng.uniform(0, 360))
    wcx, wcz = rot2(cxl, czl, ry)
    fire_light(cx + wcx, pad_y + 1.35, cz + wcz, lumens=300.0, radius=8.0, kelvin=2350.0, flicker=0.3)
    place_pack("stool", cxl + 1.0, 0.175 + 0.22, czl - 0.4, ry_local=rng.uniform(0, 360))
    place_pack("goblets", cxl + 0.45, 0.175 + 0.14, czl + 0.35, ry_local=rng.uniform(0, 360), scale=1.0)
    place_pack("chest", 2.6, 0.175 + 0.31, -2.6, ry_local=rng.uniform(-20, 20))
    # barrel outside beside the front wall
    bx = 2.1 if rng.random() < 0.5 else -2.6
    place_pack("barrel", bx, 0.44, 5.15, ry_local=rng.uniform(0, 360), scale=0.95)


def main():
    t = Terrain()
    for (cx, cy, cz, r) in ADD_SPHERES:
        t.sphere(cx, cy, cz, r)
    # castle plateau first, then house pads
    t.pad(CASTLE_PAD[0], CASTLE_PAD[1], CASTLE_PAD[2], CASTLE_PAD[3], CASTLE_PAD[4], CASTLE_PAD[5])
    for i, (hx, hz, facing) in enumerate(HOUSES):
        build_house(t, hx, hz, facing, 100 + i)

    # ------------------------------------------------------------ castle on the plateau
    cy = CASTLE_PAD[1]  # 8.4
    tscale = 0.62
    tower_h = 13.5 * tscale
    for tx in (-9.8, 9.8):
        add(FORT_TOWER, tx, cy + tower_h * 0.5 - 0.2, -15.5, sx=tscale, sy=tscale, sz=tscale)
    wall_y = cy + 8.6 * 0.5 - 0.15
    # front wall (gate in the middle) along X at z=-13.2
    add(FORT_GATE, 0.0, wall_y, -13.2, ry=90.0)
    add(FORT_WALL_03, -7.4, wall_y, -13.2, ry=90.0)
    add(FORT_WALL_03, 7.4, wall_y, -13.2, ry=90.0)
    # side walls along Z at x=+-11.1
    for sx_ in (-11.1, 11.1):
        add(FORT_WALL_01, sx_, wall_y, -21.0, ry=0.0)
    # back wall along X at z=-28.4
    add(FORT_WALL_04, -7.4, wall_y, -28.4, ry=90.0)
    add(FORT_WALL_04, 0.0, wall_y, -28.4, ry=90.0)
    add(FORT_WALL_04, 7.4, wall_y, -28.4, ry=90.0)
    # bailey: fire pit, braziers, crates, chests
    add(FORT_FIRE_PIT, 0.0, cy + 0.18, -20.0)
    fire_light(0.0, cy + 1.1, -20.0, lumens=900.0, radius=15.0, kelvin=2100.0, flicker=0.35)
    for bx, bz in ((-3.2, -17.0), (3.2, -17.0), (-3.4, -23.2), (3.4, -23.2)):
        pack("candle", bx, cy + 0.42, bz, ry=hash((bx, bz)) % 360)
        fire_light(bx, cy + 1.2, bz, lumens=260.0, radius=8.0, kelvin=2250.0, flicker=0.3)
    pack("chest", -8.2, cy + 0.31, -25.6, ry=14.0, scale=1.1)
    pack("chest", 8.0, cy + 0.31, -25.2, ry=-22.0, scale=1.0)
    pack("barrel", 8.6, cy + 0.44, -22.4, ry=30.0)
    pack("barrel", -8.9, cy + 0.44, -21.0, ry=110.0)

    # ------------------------------------------------------------ baked hill road: spawn -> castle gate
    # Same baked cobble road as the castle hill road in hemlock_castle_town:
    # a smoothed ramp corridor carved with flattenPad ops, overlapping 2.48 m
    # zzzz_floor_cobble tiles fitted to the ramp height/pitch/roll, and mud body +
    # grass shoulder paintLayer dabs. No slab strip, no joint gaps.
    road_path = road_bake.RoadPath([
        (0.0, 35.6), (0.55, 31.0), (-0.55, 26.0), (0.5, 21.0), (-0.45, 16.0),
        (0.55, 11.0), (-0.4, 6.0), (0.3, 1.0), (-0.2, -4.0), (0.0, -8.5), (0.0, -12.2),
    ])
    r_samp, r_hs = road_bake.ramp_profile(road_path, t.height, t.height(0.0, 35.6), 8.4)
    for (_, px, pz), py in zip(r_samp, r_hs):
        t.pad(px, py, pz, 1.9, 1.9, 2.8)
    custom[road_bake.ROAD_ASSET_ID] = (road_bake.ROAD_ASSET_SRC, road_bake.ROAD_ASSET_META)

    def _road_tile(x, y, z, ry, rx, rz, sx, sy, sz):
        add(road_bake.ROAD_ASSET_ID, x, y, z, ry=ry, rx=rx, sx=sx, sy=sy, sz=sz, rz=rz)

    road_tiles = road_bake.lay_road(road_path, t.height, _road_tile, start_pad=0.5, end_pad=0.5)
    road_bake.road_paint(road_path, t.ops, t.height, random.Random(1717))
    road_bake.continuity_check('castle_village hill road', road_path, road_tiles, t.height)

    # ------------------------------------------------------------ path lanterns
    for lz in (30.0, 20.0, 10.0, 0.0):
        side = -1.0 if int(lz) % 20 == 0 else 1.0
        lx = side * 2.9
        gy = t.height(lx, lz)
        pack("lantern", lx, gy + 0.16, lz, ry=15.0 * side)
        fire_light(lx, gy + 0.6, lz, lumens=170.0, radius=6.5, kelvin=2100.0, flicker=0.22)

    # ------------------------------------------------------------ trees, rocks, grass
    rng = random.Random(77123)
    placed = []

    def free(x, z, d):
        for px, pz in placed:
            if (px - x) ** 2 + (pz - z) ** 2 < d * d:
                return False
        return True

    def blocked(x, z):
        if abs(x) < 3.0 and -12.0 < z < 42.0:
            return True  # keep the approach path clear
        for hx, hz, _ in HOUSES:
            if abs(x - hx) < 6.2 and abs(z - hz) < 6.2:
                return True
        if abs(x) < 13.5 and -31.0 < z < -9.5:
            return True  # castle plateau + walls
        return False

    # avenue trees up both sides of the path
    for i in range(160):
        z = rng.uniform(-8.0, 42.0)
        x = rng.choice((-1, 1)) * rng.uniform(5.0, 30.0)
        if blocked(x, z) or not free(x, z, 3.8):
            continue
        gy = t.height(x, z)
        r = rng.random()
        if r < 0.42:
            sc = rng.uniform(0.62, 0.95)
            pack("fir", x, gy + 0.5 * 18.96 * sc, z, ry=rng.uniform(0, 360), scale=sc)
        elif r < 0.8:
            sc = rng.uniform(0.85, 1.3)
            pack("islandtree", x, gy + 0.5 * 3.41 * sc, z, ry=rng.uniform(0, 360), scale=sc)
        else:
            sc = rng.uniform(0.85, 1.25)
            pack("smalltree", x, gy + 0.5 * 4.58 * sc, z, ry=rng.uniform(0, 360), scale=sc)
        placed.append((x, z))

    # rocks + ferns
    for i in range(110):
        z = rng.uniform(-12.0, 44.0)
        x = rng.uniform(-32.0, 32.0)
        if blocked(x, z):
            continue
        gy = t.height(x, z)
        kind = rng.choice(("moss01", "moss02", "boulder"))
        sc = rng.uniform(0.55, 1.25)
        h = PACKS[kind][3]
        pack(kind, x, gy + 0.5 * h * sc - 0.14 * sc, z, ry=rng.uniform(0, 360), scale=sc,
             sx_=sc * rng.uniform(0.85, 1.2), sz_=sc * rng.uniform(0.85, 1.2))
        if rng.random() < 0.5:
            fx, fz = x + rng.uniform(-1.3, 1.3), z + rng.uniform(-1.3, 1.3)
            if not blocked(fx, fz):
                fs = rng.uniform(0.8, 1.4)
                pack("fern", fx, t.height(fx, fz) + 0.5 * 0.42 * fs, fz, ry=rng.uniform(0, 360), scale=fs)

    # grass and flowers (skip pads' interiors and the path itself)
    for i in range(520):
        z = rng.uniform(-12.0, 46.0)
        x = rng.uniform(-34.0, 34.0)
        if abs(x) < 1.2 and -12.0 < z < 44.0:
            continue
        inside_pad = False
        for (pcx, py, pcz, hx, hz, bl) in t.pads:
            if abs(x - pcx) < hx - 0.4 and abs(z - pcz) < hz - 0.4:
                inside_pad = True
                break
        if inside_pad or (abs(x) < 13.5 and -31.0 < z < -9.5):
            continue
        gy = t.height(x, z)
        r = rng.random()
        if r < 0.55:
            sc = rng.uniform(0.9, 1.7)
            pack("grassb", x, gy + 0.5 * 0.22 * sc, z, ry=rng.uniform(0, 360), scale=sc)
        elif r < 0.9:
            sc = rng.uniform(0.9, 1.6)
            pack("grassm", x, gy + 0.5 * 0.23 * sc, z, ry=rng.uniform(0, 360), scale=sc)
        else:
            sc = rng.uniform(0.9, 1.5)
            pack("celandine", x, gy + 0.5 * 0.20 * sc, z, ry=rng.uniform(0, 360), scale=sc)

    spawn_y = t.height(SPAWN[0], SPAWN[1]) + 0.02
    data = {
        "version": 2,
        "terrainSeed": 4242,
        "chunkGridSize": [6, 3, 6],
        "chunkSize": 32,
        "voxelSize": 0.5,
        "terrainPreset": "flat",
        "csgOps": t.ops,
        "instances": instances,
        "customAssets": [
            {"assetId": a, "sourcePath": custom[a][0], "metaPath": custom[a][1], "unitScale": 1.0}
            for a in sorted(custom)
        ],
        "customTextures": [],
        "materialOverrides": [],
        "environment": {
            "present": True, "skyPath": "assets/sky.hdr", "sunElevation": 0.34,
            "sunAzimuth": 1.05, "wetness": 0.0, "rainIntensity": 0.0, "puddleAmount": 0.0,
            "cloudCoverage": 0.22, "cloudDensity": 0.0, "fogDensity": 0.0004,
        },
        "playerPose": {
            "present": True,
            "position": [SPAWN[0], spawn_y + 1.62, SPAWN[1]],
            "yaw": 0.0,
            "pitch": 0.0,
            "mode": "walk",
        },
    }
    with open(OUT, "w") as f:
        json.dump(data, f, indent=2)
    import collections
    c = collections.Counter(i["assetId"] for i in instances)
    print("wrote", OUT, "instances", len(instances), "csgOps", len(t.ops), "spawn foot",
          round(SPAWN[0], 2), round(spawn_y, 2), round(SPAWN[1], 2))
    print(dict(c))


if __name__ == "__main__":
    main()
