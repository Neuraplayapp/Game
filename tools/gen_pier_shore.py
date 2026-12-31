"""Generate projects/templates/pier_shore.scene.json as an organic cove.

Terrain: flat 0 m base sculpted with ball-shaped CSG ops (AddSphere headlands and
dunes first, then CarveSphere bays and open sea) so the shoreline is curved and
lobed with no straight cuts. Props: coast rock packs, cliffs, driftwood, stumps,
firs / island trees / small trees, grass and flower scatter, plus the wooden pier
standing slightly askew in the cove. Spawn is on the pier deck looking out to sea.

Run: python tools/gen_pier_shore.py
"""
import json
import math
import os

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "projects", "templates", "pier_shore.scene.json")

PIER = (4904, "assets_src/packs/zzzz_modular_wooden_pier/modular_wooden_pier_8k.gltf",
        "assets_src/packs/zzzz_modular_wooden_pier/zzzz_modular_wooden_pier.meta.json")

PACKS = {
    "coast3": (8200, "assets_src/packs/zz_coast_rocks_03/coast_rocks_03_4k.gltf",
               "assets_src/packs/zz_coast_rocks_03/zz_coast_rocks_03.meta.json", 3.20),
    "coast5": (8201, "assets_src/packs/zz_coast_rocks_05/coast_rocks_05_4k.gltf",
               "assets_src/packs/zz_coast_rocks_05/zz_coast_rocks_05.meta.json", 1.33),
    "namaboulder": (8202, "assets_src/packs/zz_namaqualand_boulder_02/zz_namaqualand_boulder_02.glb",
                    "assets_src/packs/zz_namaqualand_boulder_02/zz_namaqualand_boulder_02.meta.json", 0.88),
    "sandrocks": (8203, "assets_src/packs/zz_sand_rocks_small_01/sand_rocks_small_01_4k.gltf",
                  "assets_src/packs/zz_sand_rocks_small_01/zz_sand_rocks_small_01.meta.json", 0.53),
    "moss01": (8204, "assets_src/packs/zz_rock_moss_set_01/zz_rock_moss_set_01.glb",
               "assets_src/packs/zz_rock_moss_set_01/zz_rock_moss_set_01.meta.json", 1.21),
    "moss02": (8205, "assets_src/packs/zz_rock_moss_set_02/zz_rock_moss_set_02.glb",
               "assets_src/packs/zz_rock_moss_set_02/zz_rock_moss_set_02.meta.json", 0.74),
    "fir": (8206, "assets_src/packs/zz_fir_tree_01/zz_fir_tree_01.glb",
            "assets_src/packs/zz_fir_tree_01/zz_fir_tree_01.meta.json", 18.96),
    "islandtree": (8207, "assets_src/packs/zz_island_tree_02/zz_island_tree_02.glb",
                   "assets_src/packs/zz_island_tree_02/zz_island_tree_02.meta.json", 3.41),
    "smalltree": (8208, "assets_src/packs/zz_tree_small_02/zz_tree_small_02.glb",
                  "assets_src/packs/zz_tree_small_02/zz_tree_small_02.meta.json", 4.58),
    "grassb": (8209, "assets_src/packs/zz_grass_bermuda_01/zz_grass_bermuda_01.glb",
               "assets_src/packs/zz_grass_bermuda_01/zz_grass_bermuda_01.meta.json", 0.22),
    "grassm": (8210, "assets_src/packs/zz_grass_medium_01/zz_grass_medium_01.glb",
               "assets_src/packs/zz_grass_medium_01/zz_grass_medium_01.meta.json", 0.23),
    "branches": (8211, "assets_src/packs/zz_dry_branches_medium_01/zz_dry_branches_medium_01.glb",
                 "assets_src/packs/zz_dry_branches_medium_01/zz_dry_branches_medium_01.meta.json", 0.34),
    "stump": (8212, "assets_src/packs/zz_tree_stump_02/tree_stump_02_4k.gltf",
              "assets_src/packs/zz_tree_stump_02/zz_tree_stump_02.meta.json", 0.52),
    "roots": (8213, "assets_src/packs/zz_root_cluster_01/root_cluster_01_4k.gltf",
              "assets_src/packs/zz_root_cluster_01/zz_root_cluster_01.meta.json", 1.51),
    "celandine": (8214, "assets_src/packs/zz_celandine_01/zz_celandine_01.glb",
                  "assets_src/packs/zz_celandine_01/zz_celandine_01.meta.json", 0.20),
    "dandelion": (8215, "assets_src/packs/zz_dandelion_01/zz_dandelion_01.glb",
                  "assets_src/packs/zz_dandelion_01/zz_dandelion_01.meta.json", 0.13),
    "cliff": (8216, "assets_src/packs/zz_namaqualand_cliff_01/namaqualand_cliff_01_4k.gltf",
              "assets_src/packs/zz_namaqualand_cliff_01/zz_namaqualand_cliff_01.meta.json", 4.96),
    "boulder": (8111, "assets_src/models/boulder_01/boulder_01_4k.gltf",
                "assets_src/models/boulder_01/boulder_01.meta.json", 1.0),
    "fern": (8112, "assets_src/models/fern_02/fern_02_4k.gltf",
             "assets_src/models/fern_02/fern_02.meta.json", 0.42),
    "barrel": (8115, "assets_src/models/wine_barrel_01/wine_barrel_01_4k.gltf",
               "assets_src/models/wine_barrel_01/wine_barrel_01.meta.json", 0.88),
    "chest": (8114, "assets_src/models/treasure_chest/treasure_chest_4k.gltf",
              "assets_src/models/treasure_chest/treasure_chest.meta.json", 0.62),
}

ENVIRONMENT = {
    "present": True, "skyPath": "assets/sky.hdr", "sunElevation": 0.1381, "sunAzimuth": 0.948,
    "wetness": 1.0, "rainIntensity": 0.0, "puddleAmount": 1.0, "cloudCoverage": 0.25,
    "cloudDensity": 0.0, "fogDensity": 0.0,
}

PIER_POS = (0.4, 0.75, -6.2)
PIER_YAW = 7.0          # degrees; the pier is not axis-aligned
DECK_TOP_Y = 0.63       # world deck height for this pier instance


def mat(x, y, z, ry=0.0, rx=0.0, sx=1.0, sy=1.0, sz=1.0):
    cry, sry = math.cos(math.radians(ry)), math.sin(math.radians(ry))
    crx, srx = math.cos(math.radians(rx)), math.sin(math.radians(rx))
    a = [[cry, 0.0, sry], [0.0, 1.0, 0.0], [-sry, 0.0, cry]]
    b = [[1.0, 0.0, 0.0], [0.0, crx, -srx], [0.0, srx, crx]]
    r = [[sum(a[i][k] * b[k][j] for k in range(3)) for j in range(3)] for i in range(3)]
    out = []
    for j, s in enumerate((sx, sy, sz)):
        for i in range(3):
            v = r[i][j] * s
            out.append(0.0 if abs(v) < 1e-12 else v)
        out.append(0.0)
    out += [x, y, z, 1.0]
    return out


class Terrain:
    def __init__(self):
        self.ops = []

    def add(self, x, y, z, r):
        self.ops.append({"type": "addSphere", "center": [x, y, z], "radius": r,
                         "bmin": [0.0, 0.0, 0.0], "bmax": [0.0, 0.0, 0.0]})

    def carve(self, x, y, z, r):
        self.ops.append({"type": "carveSphere", "center": [x, y, z], "radius": r,
                         "bmin": [0.0, 0.0, 0.0], "bmax": [0.0, 0.0, 0.0]})

    def height(self, x, z):
        h = 0.0
        for op in self.ops:
            cx, cy, cz = op["center"]
            r = op["radius"]
            d2 = (x - cx) ** 2 + (z - cz) ** 2
            if d2 >= r * r:
                continue
            s = math.sqrt(r * r - d2)
            if op["type"] == "addSphere":
                h = max(h, cy + s)
            else:
                lo, hi = cy - s, cy + s
                if lo < h <= hi:
                    h = lo
        return h


def hill(t, x, z, height, radius):
    """AddSphere producing a dome of `height` above y=0 with footprint radius `radius`."""
    if height <= 1e-4:
        return
    r = (radius * radius + height * height) / (2.0 * height)
    cy = height - r
    t.add(x, cy, z, r)


def build_terrain():
    t = Terrain()
    # ---- Land first: rounded headlands, dunes and hills (organic, no flats) ----
    # Broad base rise behind the beach so the shore sits above the waterline.
    hill(t, 1.0, 12.0, 1.6, 17.0)
    hill(t, -6.0, 16.0, 2.4, 14.0)
    hill(t, 9.0, 15.0, 2.2, 13.0)
    # Dunes just behind the beach.
    hill(t, 0.6, 6.4, 1.15, 4.4)
    hill(t, -4.8, 4.4, 0.95, 3.8)
    hill(t, 5.0, 3.4, 1.05, 3.6)
    hill(t, 9.5, 5.6, 1.3, 4.6)
    hill(t, -10.5, 6.6, 1.2, 4.8)
    # West headland arm curving out into the bay.
    hill(t, -13.5, 2.0, 2.6, 5.2)
    hill(t, -16.5, -2.5, 3.1, 4.6)
    hill(t, -20.5, -7.0, 2.4, 4.0)
    hill(t, -24.0, 4.0, 5.5, 7.0)
    hill(t, -17.0, 9.0, 4.2, 7.5)
    # East headland arm.
    hill(t, 14.0, -0.5, 2.8, 5.0)
    hill(t, 17.0, -5.0, 3.3, 4.4)
    hill(t, 20.5, -9.5, 2.2, 3.8)
    hill(t, 24.5, 3.0, 5.2, 6.8)
    hill(t, 17.5, 9.0, 4.0, 7.0)
    # Rolling hills further inland.
    hill(t, 5.5, 22.0, 5.2, 8.0)
    hill(t, -7.5, 23.5, 5.6, 8.4)
    hill(t, 16.0, 20.0, 4.8, 8.0)
    hill(t, -19.0, 20.0, 5.0, 8.0)
    hill(t, 0.0, 30.0, 4.0, 9.0)
    # ---- Water second: lobed cove around the pier then open sea to the horizon ----
    for cx, cy, cz, r in (
            (0.4, -2.2, -15.5, 6.0), (-5.0, -2.0, -10.5, 5.0), (5.5, -2.0, -10.0, 4.8),
            (-1.5, -1.7, -6.0, 3.4), (2.6, -1.6, -5.0, 3.1), (-9.0, -1.9, -6.0, 4.0),
            (9.5, -1.9, -5.5, 3.8), (-0.5, -1.5, -1.8, 2.3), (2.2, -1.4, -0.9, 1.8),
            (-13.0, -2.2, -12.0, 6.0), (13.5, -2.2, -12.5, 6.0),
            (-19.0, -2.2, -11.0, 5.0), (19.5, -2.2, -11.5, 5.0),
            # open sea: overlapping big scoops so open water reaches the horizon
            (-4.0, -3.2, -25.0, 13.0), (12.0, -3.2, -25.5, 13.0), (-20.0, -3.2, -25.0, 13.0),
            (28.0, -3.2, -24.0, 13.0), (-36.0, -3.2, -23.0, 13.0),
            (-10.0, -3.4, -42.0, 16.0), (11.0, -3.4, -43.0, 16.0), (-30.0, -3.4, -42.0, 16.0),
            (31.0, -3.4, -41.0, 16.0), (-51.0, -3.4, -41.0, 16.0), (52.0, -3.4, -40.0, 16.0),
            (0.0, -3.6, -62.0, 19.0), (-25.0, -3.6, -62.0, 19.0), (26.0, -3.6, -62.0, 19.0),
            (-52.0, -3.6, -60.0, 19.0), (53.0, -3.6, -59.0, 19.0),
            (-2.0, -3.8, -84.0, 22.0), (-34.0, -3.8, -82.0, 22.0), (34.0, -3.8, -82.0, 22.0),
            (-66.0, -3.8, -80.0, 22.0), (67.0, -3.8, -80.0, 22.0)):
        t.carve(cx, cy, cz, r)
    return t


class Scene:
    def __init__(self):
        self.instances = []
        self.assets = {}

    def use(self, decl):
        self.assets[decl[0]] = (decl[1], decl[2])

    def add(self, decl, x, y, z, ry=0.0, rx=0.0, sx=1.0, sy=1.0, sz=1.0):
        self.use(decl)
        self.instances.append({
            "id": str(3000 + len(self.instances)),
            "assetId": decl[0],
            "transform": mat(x, y, z, ry, rx, sx, sy, sz),
            "anchored": True,
            "materialOverrideId": -1,
            "physicsState": {"linearVelocity": [0, 0, 0], "angularVelocity": [0, 0, 0],
                             "sleeping": True, "awake": False},
        })


def main():
    t = build_terrain()
    sc = Scene()
    H = t.height

    def pack(name, x, z, ry, scale, lift=0.0, sink=0.0, raw_h=None):
        decl = PACKS[name]
        h = raw_h if raw_h is not None else decl[3]
        ground = H(x, z)
        y = ground + 0.5 * h * scale + lift - sink
        sc.add(decl[:3], x, y, z, ry=ry, sx=scale, sy=scale, sz=scale)

    # ---- Water: the built-in glossy water plane tiles (top at y = +0.02) ----
    for wx in (-36.0, -12.0, 12.0, 36.0):
        for wz in (-8.0, -32.0, -56.0):
            sc.instances.append({
                "id": str(2500 + len(sc.instances)),
                "assetId": 3103,
                "transform": mat(wx, 0.0, wz),
                "anchored": True,
                "materialOverrideId": -1,
                "physicsState": {"linearVelocity": [0, 0, 0], "angularVelocity": [0, 0, 0],
                                 "sleeping": True, "awake": False},
            })

    # ---- Pier: slightly askew, standing in the cove ----
    sc.add(PIER, PIER_POS[0], PIER_POS[1], PIER_POS[2], ry=PIER_YAW)

    # ---- Shoreline rocks (half sunk where the land meets the water) ----
    pack("coast3", -7.8, -4.6, 24.0, 0.22, sink=0.30)
    pack("coast3", 8.6, -4.2, 118.0, 0.20, sink=0.32)
    pack("coast5", 3.5, 0.9, 35.0, 0.90, sink=0.22)
    pack("coast5", -1.7, 1.4, 140.0, 0.75, sink=0.18)
    pack("coast5", 5.9, 2.2, 250.0, 0.62, sink=0.12)
    pack("sandrocks", -2.6, 0.9, 12.0, 0.95, sink=0.10)
    pack("sandrocks", 1.9, -2.1, 70.0, 0.85, sink=0.02)
    pack("sandrocks", -0.6, -3.9, 200.0, 0.9, sink=0.02)
    pack("moss01", -4.9, 2.2, 50.0, 1.10, sink=0.12)
    pack("moss01", 8.4, 2.8, 310.0, 1.25, sink=0.10)
    pack("moss01", -12.3, 1.0, 170.0, 1.4, sink=0.15)
    pack("moss01", 13.2, 0.9, 95.0, 1.35, sink=0.15)
    pack("moss02", 2.3, 2.9, 20.0, 1.35, sink=0.08)
    pack("moss02", -7.8, 3.6, 260.0, 1.5, sink=0.08)
    pack("moss02", 6.4, 4.2, 150.0, 1.25, sink=0.08)
    for x, z, ry, s in ((-3.4, -1.3, 15.0, 1.25), (4.4, -1.7, 205.0, 1.05),
                        (-9.6, -2.6, 80.0, 1.5), (10.8, -2.2, 300.0, 1.4),
                        (-15.6, -1.2, 40.0, 1.7), (16.4, -1.8, 230.0, 1.6),
                        (1.2, -7.8, 120.0, 1.2), (-4.4, -6.4, 330.0, 1.4),
                        (6.2, -6.8, 60.0, 1.3)):
        decl = PACKS["namaboulder"]
        y = H(x, z) + 0.5 * 0.88 * s - 0.16 * s
        sc.add(decl[:3], x, y, z, ry=ry, sx=s, sy=s, sz=s)
    pack("boulder", -8.6, 0.7, 25.0, 1.25, sink=0.30)
    pack("boulder", 11.4, 0.5, 160.0, 1.1, sink=0.28)
    pack("boulder", 3.6, 6.6, 280.0, 0.8, sink=0.18)

    # ---- Rock outcrops on the two headlands ----
    pack("cliff", -15.4, 0.4, 62.0, 1.05, sink=0.35)
    pack("cliff", -18.6, -3.2, -24.0, 0.85, sink=0.30)
    pack("cliff", 15.6, -2.2, 118.0, 1.0, sink=0.35)
    pack("cliff", 18.8, -6.4, 205.0, 0.8, sink=0.30)

    # ---- Driftwood, stumps and roots on the beach ----
    pack("branches", -2.9, 2.7, 30.0, 2.1, sink=0.02)
    pack("branches", 2.7, 1.5, 115.0, 1.7, sink=0.02)
    pack("branches", 0.9, 4.2, -40.0, 2.4, sink=0.02)
    pack("stump", -1.9, 4.4, 15.0, 1.25, sink=0.02)
    pack("stump", 4.1, 4.8, 130.0, 1.0, sink=0.02)
    pack("roots", -3.9, 3.6, 20.0, 0.85, sink=0.12, raw_h=1.51)
    pack("roots", 6.2, 3.3, 200.0, 0.75, sink=0.12, raw_h=1.51)

    # ---- Trees: headlands, behind the beach and the inland rise ----
    firs = [(-16.2, 3.8, 0.46), (-13.0, 6.6, 0.50), (-19.6, 1.6, 0.40), (-21.5, 6.0, 0.52),
            (16.8, 1.4, 0.44), (13.2, 3.4, 0.50), (19.8, 0.2, 0.38), (22.5, 4.6, 0.54),
            (-7.2, 11.4, 0.50), (-2.6, 13.4, 0.46), (3.6, 12.6, 0.55), (8.6, 10.8, 0.48),
            (12.8, 13.0, 0.42), (-13.2, 12.4, 0.50), (-18.0, 10.2, 0.46), (18.2, 8.8, 0.5),
            (0.6, 17.6, 0.42), (-5.2, 18.4, 0.52), (7.2, 18.6, 0.46), (-12.0, 19.0, 0.44),
            (13.6, 19.6, 0.5), (1.5, 25.5, 0.5), (-9.0, 27.0, 0.48), (10.0, 27.5, 0.52)]
    for x, z, s in firs:
        pack("fir", x, z, (x * 37.0 + z * 19.0) % 360.0, s)
    for x, z, s, ry in ((-11.6, 3.6, 1.3, 20.0), (12.4, 1.4, 1.25, 150.0),
                        (5.9, 7.6, 1.15, 260.0), (-4.9, 8.2, 1.2, 80.0),
                        (9.6, 8.8, 1.05, 310.0), (-10.2, 9.0, 1.1, 190.0),
                        (15.2, 6.8, 1.3, 40.0), (-15.8, 8.2, 1.2, 280.0)):
        pack("islandtree", x, z, ry, s)
    for x, z, s, ry in ((-6.2, 6.8, 1.15, 15.0), (4.6, 6.4, 1.05, 95.0),
                        (9.8, 5.2, 1.2, 205.0), (-9.8, 5.4, 1.1, 300.0),
                        (14.2, 6.6, 1.0, 60.0), (-14.6, 5.2, 1.05, 170.0),
                        (1.4, 10.4, 1.2, 240.0), (12.6, 10.6, 1.0, 350.0)):
        pack("smalltree", x, z, ry, s)
    pack("fern", -5.9, 3.9, 30.0, 1.6, sink=0.02, raw_h=0.42)
    pack("fern", 5.4, 3.6, 160.0, 1.4, sink=0.02, raw_h=0.42)
    pack("fern", 10.6, 4.0, 70.0, 1.5, sink=0.02, raw_h=0.42)
    pack("fern", -11.0, 4.6, 250.0, 1.5, sink=0.02, raw_h=0.42)

    # ---- Grass and flowers: seeded scatter on dry land only ----
    seed = 12345

    def rnd():
        nonlocal seed
        seed = (1103515245 * seed + 12345) & 0x7FFFFFFF
        return seed / 2147483647.0

    grass_count = 0
    tries = 0
    while grass_count < 70 and tries < 2000:
        tries += 1
        x = -20.0 + 42.0 * rnd()
        z = -1.0 + 26.0 * rnd()
        if H(x, z) < 0.14:
            continue
        if abs(x - PIER_POS[0] + 0.12 * (z - PIER_POS[2])) < 1.9 and -1.5 < z < 5.0:
            continue  # keep the pier approach clear
        name = "grassb" if rnd() < 0.5 else "grassm"
        s = 1.5 + 1.4 * rnd()
        pack(name, x, z, 360.0 * rnd(), s)
        grass_count += 1
    flower_specs = [(-2.4, 5.6), (-0.8, 6.9), (2.6, 5.4), (1.2, 7.8), (5.2, 5.1), (-4.2, 6.2),
                    (7.8, 4.9), (-7.4, 5.8), (9.9, 6.9), (-9.6, 7.4), (3.4, 9.4), (-1.8, 10.2),
                    (6.6, 11.0), (-6.4, 12.2), (11.2, 9.6), (-11.8, 10.6), (0.6, 13.6),
                    (8.4, 13.8), (-3.6, 14.8), (13.8, 12.2), (-13.6, 13.4)]
    for i, (x, z) in enumerate(flower_specs):
        pack("celandine" if i % 2 == 0 else "dandelion", x, z, (i * 67.0) % 360.0,
             1.5 + 0.6 * ((i * 13) % 5) / 4.0)

    # ---- A few man-made props on the landward end of the pier ----
    for x, z, ry in ((2.7, 3.8, 25.0), (-0.1, 4.4, 70.0)):
        ground = H(x, z)
        sc.add(PACKS["barrel"][:3], x, ground + 0.44, z, ry=ry)
    sc.add(PACKS["chest"][:3], -1.5, H(-1.5, 5.3) + 0.31, 5.3, ry=12.0)

    # ---- Spawn on the pier deck, looking along the pier out to sea ----
    ry = math.radians(PIER_YAW)
    local_z = -6.0
    sx = PIER_POS[0] + math.sin(ry) * local_z
    sz = PIER_POS[2] + math.cos(ry) * local_z
    # Face back along the pier toward the shore so the spawn view frames the cove.
    pose_yaw = math.pi - ry

    data = {
        "version": 2,
        "terrainSeed": 1337,
        "chunkGridSize": [6, 3, 6],
        "chunkSize": 32,
        "voxelSize": 0.5,
        "terrainPreset": "flat",
        "csgOps": t.ops,
        "instances": sc.instances,
        "customAssets": [
            {"assetId": a, "sourcePath": sc.assets[a][0], "metaPath": sc.assets[a][1], "unitScale": 1.0}
            for a in sorted(sc.assets)
        ],
        "customTextures": [],
        "materialOverrides": [],
        "environment": ENVIRONMENT,
        "playerPose": {
            "present": True,
            "position": [sx, DECK_TOP_Y + 1.62, sz],
            "yaw": pose_yaw,
            "pitch": 0.0,
            "mode": "walk",
        },
    }
    with open(OUT, "w") as f:
        json.dump(data, f, indent=2)
    print("wrote", OUT, "instances", len(sc.instances), "csgOps", len(t.ops),
          "spawn", round(sx, 2), round(sz, 2), "pose_yaw", round(math.degrees(pose_yaw), 1),
          "land_h", round(H(sx, sz), 2))


if __name__ == "__main__":
    main()
