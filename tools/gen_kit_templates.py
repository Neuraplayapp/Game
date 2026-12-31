"""Generate kit-built demo templates (palace, gothic library) and dungeon roof.

Every piece is a medieval modular kit asset (3001..3022) or a declared custom
model (8100..8115). Coordinates: right-handed, +Y up; a door in the front wall
at z = +ZW means the player spawns at larger z and walks along -Z.
"""
import json
import math
import os
import random

import road_bake

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TEMPLATES = os.path.join(ROOT, "projects", "templates")

STONE_WALL = 3002
STONE_WALL_DOOR = 3003
STONE_WALL_WINDOW = 3004
STONE_PILLAR = 3005
WOOD_FLOOR = 3006
TIMBER_BEAM = 3007
ROOF_SLOPE = 3009
BATTLEMENT = 3010
COBBLE_SLAB = 3011
STONE_KERB = 3012
WOODEN_DOOR = 3013
GLASS_PANE = 3019
TIMBER_FENCE = 3020
BANNER = 3021
BOULDER = 8111
FERN = 8112
CANDLEHOLDER = 8101
GOBLETS = 8102
TABLEWARE = 8106
STOOL = 8113
CHEST = 8114
BARREL = 8115

CUSTOM_DECLS = {
    road_bake.ROAD_ASSET_ID: (road_bake.ROAD_ASSET_SRC, road_bake.ROAD_ASSET_META),
    8100: ("assets_src/packs/zz_bananas/bananas_4k.gltf", "assets_src/packs/zz_bananas/zz_bananas.meta.json"),
    8101: ("assets_src/packs/zz_brass_candleholders/brass_candleholders_4k.gltf", "assets_src/packs/zz_brass_candleholders/zz_brass_candleholders.meta.json"),
    8102: ("assets_src/packs/zz_brass_goblets/brass_goblets_4k.gltf", "assets_src/packs/zz_brass_goblets/zz_brass_goblets.meta.json"),
    8105: ("assets_src/packs/zz_wooden_bowl_01/wooden_bowl_01_4k.gltf", "assets_src/packs/zz_wooden_bowl_01/zz_wooden_bowl_01.meta.json"),
    8106: ("assets_src/packs/zzz_banquet_ukqocheaw/banquet_ukqocheaw.glb", "assets_src/packs/zzz_banquet_ukqocheaw/zzz_banquet_ukqocheaw.meta.json"),
    8107: ("assets_src/packs/zzz_banquet_wd5ffbnaa/banquet_wd5ffbnaa.glb", "assets_src/packs/zzz_banquet_wd5ffbnaa/zzz_banquet_wd5ffbnaa.meta.json"),
    8108: ("assets_src/packs/zzz_banquet_wjojcfp/banquet_wjojcfp.glb", "assets_src/packs/zzz_banquet_wjojcfp/zzz_banquet_wjojcfp.meta.json"),
    8110: ("assets_src/models/Lantern_01/Lantern_01_4k.gltf", "assets_src/models/Lantern_01/Lantern_01.meta.json"),
    8111: ("assets_src/models/boulder_01/boulder_01_4k.gltf", "assets_src/models/boulder_01/boulder_01.meta.json"),
    8112: ("assets_src/models/fern_02/fern_02_4k.gltf", "assets_src/models/fern_02/fern_02.meta.json"),
    8113: ("assets_src/models/folding_wooden_stool/folding_wooden_stool_4k.gltf", "assets_src/models/folding_wooden_stool/folding_wooden_stool.meta.json"),
    8114: ("assets_src/models/treasure_chest/treasure_chest_4k.gltf", "assets_src/models/treasure_chest/treasure_chest.meta.json"),
    8115: ("assets_src/models/wine_barrel_01/wine_barrel_01_4k.gltf", "assets_src/models/wine_barrel_01/wine_barrel_01.meta.json"),
}


def mat(x, y, z, ry=0.0, rx=0.0, sx=1.0, sy=1.0, sz=1.0, rz=0.0):
    """Column-major 4x4: R = Ry(ry) * Rx(rx) * Rz(rz), then scale, then translate."""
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


class Scene:
    def __init__(self, seed=1337):
        self.seed = seed
        self.instances = []
        self.custom = {}
        self.ops = []

    def need(self, asset):
        if asset in CUSTOM_DECLS:
            self.custom[asset] = CUSTOM_DECLS[asset]

    def add(self, asset, x, y, z, ry=0.0, rx=0.0, sx=1.0, sy=1.0, sz=1.0, rz=0.0):
        self.need(asset)
        self.instances.append({
            "id": str(1000 + len(self.instances)),
            "assetId": asset,
            "transform": mat(x, y, z, ry, rx, sx, sy, sz, rz),
            "anchored": True,
            "materialOverrideId": -1,
            "physicsState": {"linearVelocity": [0, 0, 0], "angularVelocity": [0, 0, 0],
                             "sleeping": True, "awake": False},
        })

    def bake_road(self, name, ctrl, rng, start_pad=0.45, end_pad=0.45):
        """Baked cobble road (same road as the castle hill road): overlapping
        floor_cobble tiles fitted to the flat template terrain (y = 0), with mud
        body and grass shoulder paint dabs baked into the terrain ops."""
        flat = lambda x, z: 0.0
        path = road_bake.RoadPath(ctrl)

        def add_tile(x, y, z, ry, rx, rz, sx, sy, sz):
            self.add(road_bake.ROAD_ASSET_ID, x, y, z, ry=ry, rx=rx, sx=sx, sy=sy, sz=sz, rz=rz)

        tiles = road_bake.lay_road(path, flat, add_tile, start_pad=start_pad, end_pad=end_pad,
                                   lift_margin=-1.0)
        road_bake.road_paint(path, self.ops, flat, rng)
        road_bake.continuity_check('kit ' + name, path, tiles, flat)
        return path

    def dump(self, path, foot, yaw_deg):
        data = {
            "version": 2,
            "terrainSeed": self.seed,
            "chunkGridSize": [6, 3, 6],
            "chunkSize": 32,
            "voxelSize": 0.5,
            "terrainPreset": "flat",
            "csgOps": self.ops,
            "instances": self.instances,
            "customAssets": [
                {"assetId": a, "sourcePath": CUSTOM_DECLS[a][0], "metaPath": CUSTOM_DECLS[a][1],
                 "unitScale": 1.0}
                for a in sorted(self.custom)
            ],
            "customTextures": [],
            "materialOverrides": [],
            "playerPose": {
                "present": True,
                "position": [foot[0], foot[1] + 1.62, foot[2]],
                "yaw": math.radians(yaw_deg),
                "pitch": 0.0,
                "mode": "walk",
            },
        }
        with open(path, "w") as f:
            json.dump(data, f, indent=2)
        print("wrote", path, "instances", len(self.instances))


def wall_kind(kind):
    return {"wall": STONE_WALL, "window": STONE_WALL_WINDOW, "door": STONE_WALL_DOOR}[kind]


def add_table(sc, x, z, floor_top, ry=0.0, length=1.8, depth=1.0, candle=None, goblets=(), stools=()):
    """Trestle table built from wood_floor slabs; long axis along local X (ry=90 -> along Z)."""
    top_y = floor_top + 0.8875
    sc.add(WOOD_FLOOR, x, floor_top + 0.84375, z, ry=ry, sx=length / 2.0, sy=0.35, sz=depth / 2.0)
    c, s = math.cos(math.radians(ry)), math.sin(math.radians(ry))
    for lx in (-length * 0.42, length * 0.42):
        px = x + lx * c
        pz = z - lx * s
        sc.add(WOOD_FLOOR, px, floor_top + 0.4, pz, ry=ry, sx=0.08, sy=3.2, sz=depth * 0.45)
    if candle is not None:
        cx = x + candle[0] * c
        cz = z - candle[0] * s
        sc.add(CANDLEHOLDER, cx, top_y + 0.42, cz, ry=ry + 90.0, sx=0.9, sy=0.9, sz=0.9)
    for gx, gz in goblets:
        # goblet offsets are given in table-local (long, deep) metres
        px = x + gx * c + gz * s
        pz = z - gx * s + gz * c
        sc.add(GOBLETS, px, top_y + 0.14, pz, ry=ry, sx=0.8, sy=0.8, sz=0.8)
    for s2 in stools:
        # stool offsets in world metres relative to the table centre
        sc.add(STOOL, x + s2[0], floor_top + 0.22, z + s2[1], ry=s2[2] if len(s2) > 2 else 0.0)


def build_palace():
    sc = Scene()
    # Hall: interior x -7.8..7.8, z -10.8..10.8; wall rows on a 2 m grid, two storeys.
    front_z, back_z, side_x = 11.0, -11.0, 8.0
    L1, L2 = 1.5, 4.5
    front_l1 = {-7: "wall", -5: "window", -3: "window", -1: "door", 1: "window", 3: "window",
                5: "window", 7: "wall"}
    front_l2 = {-7: "wall", -5: "window", -3: "window", -1: "window", 1: "window",
                3: "window", 5: "window", 7: "wall"}
    back_l1 = {-7: "wall", -5: "window", -3: "window", -1: "wall", 1: "window", 3: "window",
               5: "window", 7: "wall"}
    side_l1 = {-10: "wall", -8: "window", -6: "wall", -4: "window", -2: "wall", 0: "window",
               2: "wall", 4: "window", 6: "wall", 8: "window", 10: "wall"}
    side_l2 = {-10: "window", -8: "wall", -6: "window", -4: "wall", -2: "window", 0: "wall",
               2: "window", 4: "wall", 6: "window", 8: "wall", 10: "window"}
    def emit_wall_row(row, y, along_x, fixed, ry):
        for c, k in row.items():
            if along_x:
                sc.add(wall_kind(k), c, y, fixed)
            else:
                sc.add(wall_kind(k), fixed, y, c, ry=ry)
            if k == "window":
                gy = y + 0.40
                if along_x:
                    sc.add(GLASS_PANE, c, gy, fixed)
                else:
                    sc.add(GLASS_PANE, fixed, gy, c, ry=ry)

    emit_wall_row(front_l1, L1, True, front_z, 0.0)
    emit_wall_row(front_l2, L2, True, front_z, 0.0)
    emit_wall_row(back_l1, L1, True, back_z, 0.0)
    emit_wall_row(front_l2, L2, True, back_z, 0.0)
    emit_wall_row(side_l1, L1, False, -side_x, 90.0)
    emit_wall_row(side_l1, L1, False, side_x, 90.0)
    emit_wall_row(side_l2, L2, False, -side_x, 90.0)
    emit_wall_row(side_l2, L2, False, side_x, 90.0)
    # Door leaf in the front doorway (E to open).
    sc.add(WOODEN_DOOR, -1, 1.1, front_z)
    # Cobble floor (top y = 0.11).
    for x in range(-7, 8, 2):
        for z in range(-10, 11, 2):
            if x == -1 and z == 11:
                continue
            sc.add(COBBLE_SLAB, x, 0.05, z)
    # Baked approach road from the spawn to the palace door (overlaps the
    # threshold slab that closes the interior floor).
    sc.bake_road('palace approach',
                 [(-1.0, 27.5), (-0.92, 23.8), (-1.08, 20.0), (-0.94, 16.0), (-1.0, 12.2)],
                 random.Random(6061), start_pad=0.5, end_pad=0.4)
    # Two rows of pillars carrying the roof beams.
    for px in (-4, 4):
        for pz in (-6, -2, 2, 6):
            sc.add(STONE_PILLAR, px, L1, pz)
            sc.add(STONE_PILLAR, px, L2, pz)
    for pz in (-6, -2, 2, 6):
        sc.add(TIMBER_BEAM, 0, 5.80, pz, sx=4.0)
    for px in (-4, 4):
        for pz in (-4, 0, 4):
            sc.add(TIMBER_BEAM, px, 5.80, pz, ry=90.0, sx=2.0)
    # Pitched roof, ridge along Z (eaves rest on the 6 m wall top).
    for z in range(-10, 11, 2):
        sc.add(ROOF_SLOPE, 0, 6.75, z, sx=8.0, sy=1.0, sz=1.0)
    # Dais with two chests at the far end.
    for x in (-2, 0, 2):
        sc.add(WOOD_FLOOR, x, 0.175, -9.6, sy=1.0)
    sc.add(CHEST, -2.6, 0.61, -10.0, ry=8.0)
    sc.add(CHEST, 2.6, 0.61, -10.0, ry=-8.0)
    # Trestle tables in the nave aisles with candles and goblets.
    add_table(sc, -2.7, -4.5, 0.11, ry=90.0, candle=(-0.1, 0.0), goblets=[(-0.55, 0.15), (0.5, -0.2)],
              stools=[(-0.95, -0.1, 15.0), (0.95, 0.15, -20.0)])
    add_table(sc, -2.7, 1.5, 0.11, ry=90.0, candle=(0.1, 0.0), goblets=[(-0.5, -0.15), (0.55, 0.1)],
              stools=[(-0.95, 0.2, 10.0), (0.95, -0.1, 25.0)])
    add_table(sc, 2.7, -4.5, 0.11, ry=90.0, candle=(0.0, 0.0), goblets=[(-0.5, 0.2), (0.5, 0.2)],
              stools=[(-0.95, 0.1, -12.0), (0.95, -0.2, 18.0)])
    add_table(sc, 2.7, 1.5, 0.11, ry=90.0, candle=(-0.05, 0.0), goblets=[(-0.55, 0.1), (0.5, -0.1)],
              stools=[(-0.95, -0.15, -25.0), (0.95, 0.2, 8.0)])
    # Standing banners flanking the dais and the doorway.
    for bx in (-6.4, 6.4):
        sc.add(BANNER, bx, 1.43, -8.6)
        sc.add(BANNER, bx, 1.43, 8.6)
    # Barrels in the corners.
    for bx, bz in ((-6.8, 9.6), (6.8, 9.6), (-6.8, -7.6), (6.8, -7.6)):
        sc.add(BARREL, bx, 0.55, bz, ry=(bx * 37.0) % 360.0, sx=0.95, sy=0.95, sz=0.95)
    sc.dump(os.path.join(TEMPLATES, "palace.scene.json"), foot=(-1.0, 0.0, 28.0), yaw_deg=0.0)


def build_library():
    sc = Scene()
    # Scriptorium hall: interior x -5.8..5.8, z -8.8..8.8; walls 6 m to the eaves.
    front_z, back_z, side_x = 9.0, -9.0, 6.0
    L1, L2 = 1.5, 4.5
    front_l1 = {-5: "wall", -3: "window", -1: "door", 1: "window", 3: "window", 5: "wall"}
    front_l2 = {-5: "wall", -3: "window", -1: "window", 1: "window", 3: "window", 5: "wall"}
    back_l1 = {-5: "wall", -3: "window", -1: "wall", 1: "window", 3: "window", 5: "wall"}
    back_l2 = {-5: "wall", -3: "window", -1: "window", 1: "window", 3: "window", 5: "wall"}
    side_l1 = {-8: "wall", -6: "window", -4: "wall", -2: "window", 0: "wall", 2: "window",
               4: "wall", 6: "window", 8: "wall"}
    side_l2 = {-8: "window", -6: "wall", -4: "window", -2: "wall", 0: "window", 2: "wall",
               4: "window", 6: "wall", 8: "window"}
    def emit_wall_row(row, y, along_x, fixed, ry):
        for c, k in row.items():
            if along_x:
                sc.add(wall_kind(k), c, y, fixed)
            else:
                sc.add(wall_kind(k), fixed, y, c, ry=ry)
            if k == "window":
                gy = y + 0.40
                if along_x:
                    sc.add(GLASS_PANE, c, gy, fixed)
                else:
                    sc.add(GLASS_PANE, fixed, gy, c, ry=ry)

    emit_wall_row(front_l1, L1, True, front_z, 0.0)
    emit_wall_row(front_l2, L2, True, front_z, 0.0)
    emit_wall_row(back_l1, L1, True, back_z, 0.0)
    emit_wall_row(back_l2, L2, True, back_z, 0.0)
    emit_wall_row(side_l1, L1, False, -side_x, 90.0)
    emit_wall_row(side_l1, L1, False, side_x, 90.0)
    emit_wall_row(side_l2, L2, False, -side_x, 90.0)
    emit_wall_row(side_l2, L2, False, side_x, 90.0)
    sc.add(WOODEN_DOOR, -1, 1.1, front_z)
    # Oak plank floor (top y = 0.175).
    for x in range(-5, 6, 2):
        for z in range(-8, 9, 2):
            sc.add(WOOD_FLOOR, x, 0.05, z)
    # Pillars + beams.
    for px in (-3.5, 3.5):
        for pz in (-5, -1, 3):
            sc.add(STONE_PILLAR, px, L1, pz)
            sc.add(STONE_PILLAR, px, L2, pz)
    for pz in (-5, -1, 3):
        sc.add(TIMBER_BEAM, 0, 5.80, pz, sx=3.5)
    for px in (-3.5, 3.5):
        for pz in (-3, 1):
            sc.add(TIMBER_BEAM, px, 5.80, pz, ry=90.0, sx=2.0)
    for z in range(-8, 9, 2):
        sc.add(ROOF_SLOPE, 0, 6.75, z, sx=6.0, sy=1.0, sz=1.0)
    # Tall wooden book presses along the side walls.
    for px in (-5.45, 5.45):
        for pz in (-6, -3, 0, 3, 6):
            sc.add(WOOD_FLOOR, px, 1.275, pz, ry=90.0, rx=90.0, sx=1.0, sy=2.0, sz=1.1)
    # Reading tables with candles and goblets; central entry path stays clear.
    add_table(sc, 0.95, -4.5, 0.175, ry=90.0, candle=(-0.1, 0.0),
              goblets=[(-0.55, 0.18), (0.55, -0.18), (0.2, 0.2)],
              stools=[(-0.95, 0.1, 10.0), (0.95, -0.15, -14.0)])
    add_table(sc, 0.95, 0.5, 0.175, ry=90.0, candle=(0.05, 0.0),
              goblets=[(-0.5, -0.2), (0.5, 0.15)],
              stools=[(-0.95, -0.2, -18.0), (0.95, 0.2, 12.0)])
    add_table(sc, -2.75, -4.5, 0.175, ry=90.0, candle=(0.0, 0.0),
              goblets=[(-0.55, 0.1), (0.45, 0.2)],
              stools=[(-0.95, -0.1, 20.0), (0.95, 0.15, -10.0)])
    add_table(sc, -2.75, 0.5, 0.175, ry=90.0, candle=(0.0, 0.0),
              goblets=[(-0.5, 0.15), (0.55, 0.0)],
              stools=[(-0.95, 0.2, -8.0), (0.95, -0.1, 16.0)])
    # Reading lectern near the far wall with a treasure chest of scrolls.
    add_table(sc, 0.0, 6.2, 0.175, ry=0.0, length=1.6, depth=0.8,
              candle=(0.45, 0.0), goblets=[(-0.45, 0.12)],
              stools=[(0.0, 0.85, 5.0)])
    sc.add(CHEST, -4.9, 0.485, 8.1, ry=12.0)
    sc.add(CHEST, 4.9, 0.485, 8.1, ry=-12.0)
    for bx, bz in ((-5.2, -7.9), (5.2, -7.9)):
        sc.add(BARREL, bx, 0.615, bz, ry=40.0, sx=0.95, sy=0.95, sz=0.95)
    for bx in (-5.3, 5.3):
        sc.add(BANNER, bx, 1.605, 4.5)
    sc.dump(os.path.join(TEMPLATES, "gothic_library.scene.json"), foot=(-1.0, 0.0, 28.0),
            yaw_deg=0.0)


def patch_dungeon():
    """Close the roofless dungeon room with a pitched roof and add an openable door leaf."""
    path = os.path.join(TEMPLATES, "dungeon.scene.json")
    d = json.load(open(path))
    ins = d["instances"]
    ids = {int(i.get("id", 0)) for i in ins}
    have_leaf = any(i["assetId"] == WOODEN_DOOR for i in ins)
    have_roof = any(i["assetId"] == ROOF_SLOPE for i in ins)
    nid = 9000
    def add(asset, x, y, z, ry=0.0, rx=0.0, sx=1.0, sy=1.0, sz=1.0):
        nonlocal nid
        while nid in ids:
            nid += 1
        ids.add(nid)
        ins.append({
            "id": str(nid), "assetId": asset, "transform": mat(x, y, z, ry, rx, sx, sy, sz),
            "anchored": True, "materialOverrideId": -1,
            "physicsState": {"linearVelocity": [0, 0, 0], "angularVelocity": [0, 0, 0],
                             "sleeping": True, "awake": False},
        })
    if not have_roof:
        for z in (-3.1, 3.1):
            add(ROOF_SLOPE, 0.0, 5.56, z, sx=6.3, sy=1.0, sz=3.1)
    if not have_leaf:
        add(WOODEN_DOOR, 0.0, 1.1, -5.9)
    # Flat ground so the player can approach the north door from outside; the
    # old valley_ridge carve pit dropped 4 m right outside the doorway.
    d["terrainPreset"] = "flat"
    d["csgOps"] = []
    pose = d.get("playerPose", {})
    # The room GLB only has a traversable opening on its north side (the south
    # arched door is baked into the mesh collider), so spawn inside facing it.
    if abs(pose.get("position", [0, 0, 0])[2] - 2.0) > 0.01:
        d["playerPose"] = {"present": True, "position": [0.0, 1.62, 2.0],
                           "yaw": 0.0, "pitch": 0.0, "mode": "walk"}
    json.dump(d, open(path, "w"), indent=2)
    print("patched dungeon: instances", len(ins))


def emit_walls(sc, row, y, along_x, fixed, ry=0.0, glass=True):
    """row: {coord: kind}. Adds wall pieces and (optionally) glass panes in windows."""
    for c, k in row.items():
        if along_x:
            sc.add(wall_kind(k), c, y, fixed)
        else:
            sc.add(wall_kind(k), fixed, y, c, ry=ry)
        if glass and k == "window":
            if along_x:
                sc.add(GLASS_PANE, c, y + 0.40, fixed)
            else:
                sc.add(GLASS_PANE, fixed, y + 0.40, c, ry=ry)


def build_keep_courtyard():
    sc = Scene()
    # Wall line: keep back z=-14 .. courtyard front z=+8; side walls x=+-6.
    # Side walls run continuously from z=-14 to z=8 so no pieces overlap.
    keep_side_z = [-14, -12, -10, -8]
    yard_side_z = [-6, -4, -2, 0, 2, 4, 6, 8]
    for sx in (-6.0, 6.0):
        for z in keep_side_z:
            k = "window" if z in (-12, -10) else "wall"
            sc.add(wall_kind(k), sx, 1.5, z, ry=90.0)
            if k == "window":
                sc.add(GLASS_PANE, sx, 1.9, z, ry=90.0)
            k2 = "window" if z in (-12, -8) else "wall"
            sc.add(wall_kind(k2), sx, 4.5, z, ry=90.0)
            if k2 == "window":
                sc.add(GLASS_PANE, sx, 4.9, z, ry=90.0)
        for z in yard_side_z:
            sc.add(STONE_WALL, sx, 1.5, z, ry=90.0)
    # Courtyard gate wall at z=+8 with an openable gate door at x=-1.
    emit_walls(sc, {-5: "wall", -3: "wall", -1: "door", 1: "wall", 3: "wall", 5: "wall"},
               1.5, True, 8.0, glass=False)
    sc.add(WOODEN_DOOR, -1, 1.1, 8.0)
    # Keep front wall at z=-8 (two storeys) with its own door at x=-1.
    keep_front_l1 = {-5: "wall", -3: "window", -1: "door", 1: "window", 3: "window", 5: "wall"}
    keep_front_l2 = {-5: "wall", -3: "window", -1: "window", 1: "window", 3: "window", 5: "wall"}
    keep_back_l1 = {-5: "wall", -3: "window", -1: "wall", 1: "window", 3: "window", 5: "wall"}
    emit_walls(sc, keep_front_l1, 1.5, True, -8.0)
    emit_walls(sc, keep_front_l2, 4.5, True, -8.0)
    emit_walls(sc, keep_back_l1, 1.5, True, -14.0)
    emit_walls(sc, keep_front_l2, 4.5, True, -14.0)
    sc.add(WOODEN_DOOR, -1, 1.1, -8.0)
    # Crest battlements above the single-storey courtyard wall.
    for x in range(-5, 6, 2):
        sc.add(BATTLEMENT, x, 3.5, 8.0)
    for sx in (-6.0, 6.0):
        for z in range(-6, 9, 2):
            sc.add(BATTLEMENT, sx, 3.5, z, ry=90.0)
    # Keep roof (eaves on the 6 m wall top) closing z -14..-8.
    for z in (-13, -11, -9):
        sc.add(ROOF_SLOPE, 0, 6.75, z, sx=6.0, sy=1.0, sz=1.0)
    # Floors: courtyard x/z -7..7, keep x -5..5, z -13..-9 (adjacent, no overlap).
    for x in range(-7, 8, 2):
        for z in range(-7, 8, 2):
            sc.add(COBBLE_SLAB, x, 0.05, z)
    for x in range(-5, 6, 2):
        for z in (-13, -11, -9):
            sc.add(COBBLE_SLAB, x, 0.05, z)
    # Baked approach road outside the gate: the same cobble road as the castle
    # hill road (overlapping floor_cobble tiles, mud body + grass shoulders
    # painted into the terrain ops) from the spawn to the gate threshold.
    sc.bake_road('keep approach',
                 [(-1.0, 17.4), (-0.9, 15.0), (-1.1, 12.6), (-0.95, 10.4), (-1.0, 8.9)],
                 random.Random(5151), start_pad=0.45, end_pad=0.45)
    # Keep interior: banners, chests, table with candle, barrel.
    for bx in (-4.6, 4.6):
        sc.add(BANNER, bx, 1.54, -12.4)
    sc.add(CHEST, -4.8, 0.42, -13.1, ry=10.0)
    sc.add(CHEST, 4.8, 0.42, -13.1, ry=-10.0)
    add_table(sc, -2.4, -11.7, 0.11, ry=0.0, length=1.6, depth=0.9, candle=(0.35, 0.0),
              goblets=[(-0.4, 0.1), (0.0, -0.15)], stools=[(0.0, -0.85, 0.0), (0.0, 0.85, 180.0)])
    sc.add(CHEST, 1.0, 0.42, -13.1, ry=6.0)
    sc.add(BARREL, 4.9, 0.55, -9.3, ry=25.0)
    # Courtyard props: barrels, table with candle, stools, chest.
    for bx, bz, ry in ((5.1, 6.7, 10.0), (5.1, 2.2, 35.0), (-5.1, 6.8, 55.0), (-5.15, 0.6, 5.0)):
        sc.add(BARREL, bx, 0.55, bz, ry=ry)
    add_table(sc, -4.3, 3.6, 0.11, ry=0.0, length=1.6, depth=0.9, candle=(0.35, 0.0),
              goblets=[(-0.35, 0.1), (0.1, -0.12)], stools=[(0.0, -0.85, 0.0), (0.0, 0.85, 180.0)])
    sc.add(CHEST, 5.0, 0.42, 7.0, ry=-14.0)
    for bx in (-3.8, 3.8):
        sc.add(BANNER, bx, 1.54, 6.6)
    # Boulders and ferns outside the wall to break the flat lawn (organic only).
    for x, z, s in ((-4.8, 11.0, 0.9), (3.2, 10.4, 0.7), (4.6, 13.0, 1.1), (-6.2, 12.6, 0.65),
                    (6.6, 9.8, 0.55), (-2.6, 15.8, 0.45)):
        sc.add(BOULDER, x, 0.42 * s, z, ry=(x * 53.0) % 360.0, sx=s, sy=s, sz=s)
    for x, z, s, ry in ((3.0, 9.6, 0.9, 20.0), (-3.6, 9.8, 0.8, 70.0), (5.6, 11.4, 1.0, 130.0),
                        (-5.6, 10.2, 0.85, 200.0), (1.6, 8.9, 0.6, 260.0)):
        sc.add(FERN, x, 0.17 * s, z, ry=ry, sx=s, sy=s, sz=s)
    sc.dump(os.path.join(TEMPLATES, "keep_courtyard.scene.json"), foot=(-1.0, 0.0, 18.0), yaw_deg=0.0)


def build_village_ruins():
    sc = Scene()
    # Ruined cottage: interior x -6..0, z -8..-2, single storey, half the roof gone.
    front = {-5: "wall", -3: "door", -1: "window"}
    back = {-5: "window", -3: "wall", -1: "wall"}
    emit_walls(sc, front, 1.5, True, -2.0, glass=False)
    emit_walls(sc, back, 1.5, True, -8.0)
    # Left wall intact; right wall lost its middle bay (collapsed).
    for z in (-8, -6, -4, -2):
        k = "window" if z == -6 else "wall"
        sc.add(wall_kind(k), -6.0, 1.5, z, ry=90.0)
        if k == "window":
            sc.add(GLASS_PANE, -6.0, 1.9, z, ry=90.0)
    for z in (-8, -2):
        sc.add(STONE_WALL, 0.0, 1.5, z, ry=90.0)
    sc.add(WOODEN_DOOR, -3.0, 1.1, -2.0)
    # Remaining roof bay over the back third (eave y=3.0) + fallen sheet in the yard.
    sc.add(ROOF_SLOPE, -3.0, 3.75, -7.0, sx=3.0, sy=1.0, sz=1.0)
    sc.add(ROOF_SLOPE, 2.3, 0.55, -0.4, ry=32.0, rx=14.0, sx=2.2, sy=0.8, sz=1.0)
    # Cottage floor.
    for x in (-5, -3, -1):
        for z in (-7, -5, -3):
            sc.add(COBBLE_SLAB, x, 0.05, z)
    # Baked road from the spawn to the cottage door (replaces the flat slab strip).
    sc.bake_road('ruins approach',
                 [(-3.0, 9.55), (-2.92, 6.6), (-3.08, 3.6), (-2.96, 0.8), (-3.0, -1.3)],
                 random.Random(7373), start_pad=0.45, end_pad=0.45)
    # Broken gable / bell tower on the right: stack two wall bays with a window on top.
    sc.add(STONE_WALL, 5.0, 1.5, -7.0, ry=90.0)
    sc.add(STONE_WALL_WINDOW, 5.0, 4.5, -7.0, ry=90.0)
    sc.add(GLASS_PANE, 5.0, 4.9, -7.0, ry=90.0)
    sc.add(STONE_WALL, 3.0, 1.5, -7.0)
    sc.add(STONE_WALL_WINDOW, 3.0, 4.5, -7.0)
    sc.add(GLASS_PANE, 3.0, 4.9, -7.0)
    sc.add(STONE_WALL, 1.0, 1.5, -7.0)
    sc.add(TIMBER_BEAM, 3.0, 3.2, -7.0, sx=1.0)
    # Well: kerb ring with two posts and a cross beam at the old square.
    for dx, dz, ry in ((0.55, 0.0, 90.0), (-0.55, 0.0, 90.0), (0.0, 0.55, 0.0), (0.0, -0.55, 0.0)):
        sc.add(STONE_KERB, 2.6 + dx, 0.16, 2.4 + dz, ry=ry)
    sc.add(STONE_PILLAR, 2.05, 1.1, 2.4, sx=0.6, sy=0.75, sz=0.6)
    sc.add(STONE_PILLAR, 3.15, 1.1, 2.4, sx=0.6, sy=0.75, sz=0.6)
    sc.add(TIMBER_BEAM, 2.6, 1.72, 2.4, sx=0.62)
    # Props: barrels, chest, table, candleholder, stool, lantern.
    sc.add(BARREL, 0.9, 0.55, -0.7, ry=20.0)
    sc.add(BARREL, -5.15, 0.55, -1.1, ry=50.0)
    sc.add(CHEST, -5.0, 0.42, -7.0, ry=8.0)
    add_table(sc, -1.6, -5.4, 0.11, ry=0.0, length=1.6, depth=0.85, candle=(0.3, 0.0),
              goblets=[(-0.35, 0.1)], stools=[(0.0, -0.8, 0.0), (0.0, 0.8, 180.0)])
    sc.add(STOOL, 4.2, 0.33, 1.4, ry=30.0)
    # Ruin rubble: broken wall stubs, tumbled beams, boulders and ferns (organic).
    sc.add(STONE_WALL, 4.9, 0.95, -3.4, ry=90.0, sx=0.9, sy=0.63, sz=0.8)
    sc.add(STONE_WALL, 0.7, 1.0, -1.0, ry=12.0, sx=0.9, sy=0.66, sz=0.9)
    sc.add(TIMBER_BEAM, -0.9, 0.4, -3.2, ry=55.0, rx=8.0, sx=1.2)
    sc.add(TIMBER_BEAM, 1.4, 0.28, -5.6, ry=20.0, sx=1.6)
    sc.add(STONE_PILLAR, 4.4, 1.3, -1.8, sx=0.9, sy=0.87, sz=0.9)
    for x, z, s, ry in ((0.9, -1.6, 0.7, 15.0), (1.6, -3.9, 0.95, 80.0), (-6.9, -3.6, 0.8, 140.0),
                        (5.9, -5.2, 1.0, 210.0), (3.9, 4.6, 0.55, 300.0), (-5.9, 6.2, 0.75, 45.0),
                        (0.7, 5.4, 0.5, 100.0), (-1.2, 8.4, 0.42, 250.0)):
        sc.add(BOULDER, x, 0.42 * s, z, ry=ry, sx=s, sy=s, sz=s)
    for x, z, s, ry in ((0.7, -0.4, 1.0, 10.0), (1.9, -4.4, 1.1, 75.0), (-6.4, -2.4, 0.9, 160.0),
                        (4.9, -6.4, 1.0, 220.0), (-4.6, 1.2, 0.85, 300.0), (4.3, 5.6, 0.9, 30.0),
                        (-0.6, 6.8, 0.8, 200.0), (6.5, -1.6, 0.9, 120.0)):
        sc.add(FERN, x, 0.17 * s, z, ry=ry, sx=s, sy=s, sz=s)
    # Broken post-and-rail fence along the right side of the path.
    for z, ry in ((1.6, 0.0), (2.6, 4.0), (3.7, -6.0), (5.4, 25.0)):
        sc.add(TIMBER_FENCE, -0.6, 0.0, z, ry=90.0 + ry)
    sc.dump(os.path.join(TEMPLATES, "village_ruins.scene.json"), foot=(-3.0, 0.0, 10.0), yaw_deg=0.0)


if __name__ == "__main__":
    build_palace()
    build_library()
    patch_dungeon()
    build_keep_courtyard()
    build_village_ruins()
