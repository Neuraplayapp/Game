"""Generate projects/templates/gothic_library.scene.json with the BIG gothic library.

The SHC Gothic Library GLB (assets_src/packs/zzzz_gothic_library/gothic_library.glb,
350k tris: stained-glass gothic windows, multi-storey bookshelf galleries, stone
pillars and a cruciform footprint) is placed as the real library hall. The engine
recentres imported meshes on their bounds centre (local y 0..22.77 -> -11.38..11.38),
so the instance sits at y = 8.8535 to put the model's wooden floor (local y 2.53)
at world y = 0. The player walks in under the south (+Z) bay along the verified
clear line x = -1.5 from the forecourt into the crossing and the north nave.

Dressing: candleholders with warm fire lights along the nave and crossing, two
lanterns flanking the forecourt, firs / island trees / rocks / ferns / grass /
flowers scattered organically around the library (seeded, no straight rows), and
a chest + barrels by the entrance.

Run: python tools/gen_gothic_library.py
"""
import json
import math
import os
import random

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "projects", "templates", "gothic_library.scene.json")

LIB_ID = 8130
LIB_SRC = "assets_src/packs/zzzz_gothic_library/gothic_library.glb"
LIB_META = "assets_src/packs/zzzz_gothic_library/zzzz_gothic_library.meta.json"
LIB_Y = 8.8535  # model floor local y 2.53 -> world 0 (half height 11.3835 - 2.53)
LIB_HALF = 16.02  # footprint half extent (model bounds +-16.02)
FIRE_LIGHT = 3105  # editor_light_fire palette asset

PACKS = {
    "fir": (8206, "assets_src/packs/zz_fir_tree_01/zz_fir_tree_01.glb", "assets_src/packs/zz_fir_tree_01/zz_fir_tree_01.meta.json"),
    "islandtree": (8207, "assets_src/packs/zz_island_tree_02/zz_island_tree_02.glb", "assets_src/packs/zz_island_tree_02/zz_island_tree_02.meta.json"),
    "smalltree": (8208, "assets_src/packs/zz_tree_small_02/zz_tree_small_02.glb", "assets_src/packs/zz_tree_small_02/zz_tree_small_02.meta.json"),
    "moss01": (8204, "assets_src/packs/zz_rock_moss_set_01/zz_rock_moss_set_01.glb", "assets_src/packs/zz_rock_moss_set_01/zz_rock_moss_set_01.meta.json"),
    "moss02": (8205, "assets_src/packs/zz_rock_moss_set_02/zz_rock_moss_set_02.glb", "assets_src/packs/zz_rock_moss_set_02/zz_rock_moss_set_02.meta.json"),
    "namaboulder": (8202, "assets_src/packs/zz_namaqualand_boulder_02/zz_namaqualand_boulder_02.glb", "assets_src/packs/zz_namaqualand_boulder_02/zz_namaqualand_boulder_02.meta.json"),
    "sandrocks": (8203, "assets_src/packs/zz_sand_rocks_small_01/sand_rocks_small_01_4k.gltf", "assets_src/packs/zz_sand_rocks_small_01/zz_sand_rocks_small_01.meta.json"),
    "grassb": (8209, "assets_src/packs/zz_grass_bermuda_01/zz_grass_bermuda_01.glb", "assets_src/packs/zz_grass_bermuda_01/zz_grass_bermuda_01.meta.json"),
    "grassm": (8210, "assets_src/packs/zz_grass_medium_01/zz_grass_medium_01.glb", "assets_src/packs/zz_grass_medium_01/zz_grass_medium_01.meta.json"),
    "celandine": (8214, "assets_src/packs/zz_celandine_01/zz_celandine_01.glb", "assets_src/packs/zz_celandine_01/zz_celandine_01.meta.json"),
    "dandelion": (8215, "assets_src/packs/zz_dandelion_01/zz_dandelion_01.glb", "assets_src/packs/zz_dandelion_01/zz_dandelion_01.meta.json"),
    "boulder": (8111, "assets_src/models/boulder_01/boulder_01_4k.gltf", "assets_src/models/boulder_01/boulder_01.meta.json"),
    "fern": (8112, "assets_src/models/fern_02/fern_02_4k.gltf", "assets_src/models/fern_02/fern_02.meta.json"),
    "lantern": (8110, "assets_src/models/Lantern_01/Lantern_01_4k.gltf", "assets_src/models/Lantern_01/Lantern_01.meta.json"),
    "candle": (8101, "assets_src/packs/zz_brass_candleholders/brass_candleholders_4k.gltf", "assets_src/packs/zz_brass_candleholders/zz_brass_candleholders.meta.json"),
    "chest": (8114, "assets_src/models/treasure_chest/treasure_chest_4k.gltf", "assets_src/models/treasure_chest/treasure_chest.meta.json"),
    "barrel": (8115, "assets_src/models/wine_barrel_01/wine_barrel_01_4k.gltf", "assets_src/models/wine_barrel_01/wine_barrel_01.meta.json"),
}

ENVIRONMENT = {
    "present": True, "skyPath": "assets/sky.hdr", "sunElevation": 0.30, "sunAzimuth": 2.35,
    "wetness": 0.0, "rainIntensity": 0.0, "puddleAmount": 0.0, "cloudCoverage": 0.22,
    "cloudDensity": 0.0, "fogDensity": 0.0004,
}

SPAWN = (-1.5, 0.02, 9.0)  # foot on the wooden floor just inside the south bay
SPAWN_YAW_DEG = 0.0        # camera looks -Z (north) into the crossing and nave

rng = random.Random(20122026)
instances = []
custom = {LIB_ID: (LIB_SRC, LIB_META)}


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


def add(asset, x, y, z, ry=0.0, sx=1.0, sy=1.0, sz=1.0, rx=0.0, extra=None):
    if asset in PACKS:
        aid, src, meta = PACKS[asset]
        custom[aid] = (src, meta)
    else:
        aid = asset
    inst = {
        "id": str(1000 + len(instances)),
        "assetId": aid,
        "transform": mat(x, y, z, ry, rx, sx, sy, sz),
        "anchored": True,
        "materialOverrideId": -1,
        "physicsState": {"linearVelocity": [0, 0, 0], "angularVelocity": [0, 0, 0],
                         "sleeping": True, "awake": False},
    }
    if extra:
        inst.update(extra)
    instances.append(inst)
    return inst


def fire_light(x, y, z, lumens=650.0, radius=13.0, kelvin=2400.0, flicker=0.30, cone=45.0):
    return add(FIRE_LIGHT, x, y, z, extra={
        "lightType": 2, "lightLumens": lumens, "lightKelvin": kelvin,
        "lightRadius": radius, "lightConeDeg": cone, "lightFlicker": flicker,
        "lightCastShadow": True,
    })


def candle(x, z, y_floor=0.0, scale=1.0):
    add("candle", x, y_floor + 0.42 * scale, z, ry=rng.uniform(0, 360), sx=scale, sy=scale, sz=scale)
    fire_light(x, y_floor + 1.05 * scale, z, lumens=760.0 * scale, radius=15.0 * scale, kelvin=2400.0, flicker=0.32)


def in_building(x, z, margin=1.5):
    return abs(x) < LIB_HALF + margin and abs(z) < LIB_HALF + margin


def on_path(x, z, half=2.6):
    return abs(x - SPAWN[0]) < half and 14.0 < z < 44.0


# ---------------------------------------------------------------- the big library
add(LIB_ID, 0.0, LIB_Y, 0.0)

# ---------------------------------------------------------------- interior lights
# South antechamber / nave: free floor lies to the west of the clear x=-1.5 line.
for (cx, cz, sc) in [(-3.7, 8.2, 1.0), (-3.7, 11.6, 1.0), (3.4, 8.4, 1.0), (3.4, 11.8, 0.9),
                     (-4.6, 0.4, 1.1), (4.3, 0.0, 1.0),
                     (-3.7, -7.6, 1.0), (-3.7, -10.8, 1.0), (-3.4, -13.4, 0.95),
                     (-8.5, 0.5, 1.0), (-10.6, -7.8, 0.95), (-10.9, 8.4, 0.95)]:
    candle(cx, cz, 0.0, sc)

# ---------------------------------------------------------------- forecourt props
add("chest", -4.2, 0.33, 18.6, ry=18.0, sx=0.9, sy=0.9, sz=0.9)
add("barrel", -5.4, 0.45, 19.2, ry=40.0, sx=0.94, sy=0.94, sz=0.94)
add("barrel", 2.6, 0.45, 18.9, ry=-22.0, sx=0.9, sy=0.9, sz=0.9)
add("lantern", -3.9, 0.16, 16.9, ry=15.0)
add("lantern", 1.4, 0.16, 16.9, ry=-20.0)
fire_light(-3.9, 0.55, 16.9, lumens=210.0, radius=7.0, kelvin=2100.0, flicker=0.22)
fire_light(1.4, 0.55, 16.9, lumens=210.0, radius=7.0, kelvin=2100.0, flicker=0.22)

# ---------------------------------------------------------------- avenue + ring scatter
# Trees: firs and island trees flanking the approach and ringing the library.
placed = []


def far_enough(x, z, d):
    for px, pz in placed:
        if (px - x) ** 2 + (pz - z) ** 2 < d * d:
            return False
    return True


# avenue trees along both sides of the approach path
for side in (-1, 1):
    for z in (21.0, 26.0, 31.0, 36.5, 42.0):
        for _ in range(8):
            x = SPAWN[0] + side * rng.uniform(5.5, 11.5)
            zz = z + rng.uniform(-2.0, 2.0)
            if in_building(x, zz) or on_path(x, zz, 3.2) or not far_enough(x, zz, 3.6):
                continue
            if rng.random() < 0.55:
                sc = rng.uniform(0.72, 0.95)
                add("fir", x, 18.96 * 0.5 * sc, zz, ry=rng.uniform(0, 360), sx=sc, sy=sc, sz=sc)
            else:
                sc = rng.uniform(0.85, 1.25)
                add("islandtree", x, 3.41 * 0.5 * sc, zz, ry=rng.uniform(0, 360), sx=sc, sy=sc, sz=sc)
            placed.append((x, zz))
            break

# ring of trees around the library (organic angular scatter, skip the south path)
for i in range(150):
    ang = rng.uniform(0.0, 2.0 * math.pi)
    rad = rng.uniform(21.0, 44.0)
    x = math.sin(ang) * rad + rng.uniform(-2.5, 2.5)
    z = math.cos(ang) * rad + rng.uniform(-2.5, 2.5)
    if in_building(x, z, 4.0) or on_path(x, z, 4.0):
        continue
    if not far_enough(x, z, 4.2):
        continue
    r = rng.random()
    if r < 0.45:
        sc = rng.uniform(0.65, 1.0)
        add("fir", x, 18.96 * 0.5 * sc, z, ry=rng.uniform(0, 360), sx=sc, sy=sc, sz=sc)
    elif r < 0.78:
        sc = rng.uniform(0.8, 1.3)
        add("islandtree", x, 3.41 * 0.5 * sc, z, ry=rng.uniform(0, 360), sx=sc, sy=sc, sz=sc)
    else:
        sc = rng.uniform(0.8, 1.2)
        add("smalltree", x, 4.58 * 0.5 * sc, z, ry=rng.uniform(0, 360), sx=sc, sy=sc, sz=sc)
    placed.append((x, z))

# rocks and boulders hugging the walls and scattered on the lawn
ROCKS = [("moss01", 0.55), ("moss02", 0.42), ("namaboulder", 0.30), ("boulder", 0.50), ("sandrocks", 0.30)]
for i in range(120):
    ang = rng.uniform(0.0, 2.0 * math.pi)
    rad = rng.uniform(17.2, 34.0)
    x = math.sin(ang) * rad + rng.uniform(-1.5, 1.5)
    z = math.cos(ang) * rad + rng.uniform(-1.5, 1.5)
    if abs(x) < LIB_HALF + 0.8 and abs(z) < LIB_HALF + 0.8:
        continue
    if on_path(x, z, 2.4):
        continue
    kind = rng.choices([k for k, _ in ROCKS], weights=[w for _, w in ROCKS])[0]
    sc = rng.uniform(0.55, 1.25) * (1.35 if kind in ("namaboulder", "boulder") else 1.0)
    sink = {"moss01": 0.5, "moss02": 0.34, "namaboulder": 0.66, "boulder": 0.5, "sandrocks": 0.30}[kind] * sc * 0.55
    add(kind, x, sink - 0.08, z, ry=rng.uniform(0, 360), sx=sc * rng.uniform(0.85, 1.25), sy=sc * rng.uniform(0.8, 1.1),
        sz=sc * rng.uniform(0.85, 1.25))
    if rng.random() < 0.55:
        fx = x + rng.uniform(-1.2, 1.2)
        fz = z + rng.uniform(-1.2, 1.2)
        if not on_path(fx, fz, 2.2) and not in_building(fx, fz, 0.6):
            fsc = rng.uniform(0.8, 1.4)
            add("fern", fx, 0.5 * 0.42 * fsc, fz, ry=rng.uniform(0, 360), sx=fsc, sy=fsc, sz=fsc)

# grass tufts and flowers: dense near the walls and along the path edges, thin further out
for i in range(520):
    ang = rng.uniform(0.0, 2.0 * math.pi)
    rad = rng.uniform(16.6, 42.0)
    x = math.sin(ang) * rad + rng.uniform(-2.0, 2.0)
    z = math.cos(ang) * rad + rng.uniform(-2.0, 2.0)
    if in_building(x, z, 0.4):
        continue
    if on_path(x, z, 1.3):
        continue
    if rad > 30.0 and rng.random() < 0.55:
        continue
    r = rng.random()
    if r < 0.5:
        sc = rng.uniform(0.8, 1.6)
        add("grassb", x, 0.5 * 0.22 * sc, z, ry=rng.uniform(0, 360), sx=sc, sy=sc * rng.uniform(0.8, 1.3), sz=sc)
    elif r < 0.8:
        sc = rng.uniform(0.8, 1.5)
        add("grassm", x, 0.5 * 0.23 * sc, z, ry=rng.uniform(0, 360), sx=sc, sy=sc * rng.uniform(0.8, 1.3), sz=sc)
    elif r < 0.92:
        sc = rng.uniform(0.9, 1.6)
        add("celandine", x, 0.5 * 0.20 * sc, z, ry=rng.uniform(0, 360), sx=sc, sy=sc, sz=sc)
    else:
        sc = rng.uniform(0.9, 1.7)
        add("dandelion", x, 0.5 * 0.13 * sc, z, ry=rng.uniform(0, 360), sx=sc, sy=sc, sz=sc)

data = {
    "version": 2,
    "terrainSeed": 1337,
    "chunkGridSize": [6, 3, 6],
    "chunkSize": 32,
    "voxelSize": 0.5,
    "terrainPreset": "flat",
    "csgOps": [],
    "instances": instances,
    "customAssets": [
        {"assetId": a, "sourcePath": custom[a][0], "metaPath": custom[a][1], "unitScale": 1.0}
        for a in sorted(custom)
    ],
    "customTextures": [],
    "materialOverrides": [],
    "environment": ENVIRONMENT,
    "playerPose": {
        "present": True,
        "position": [SPAWN[0], SPAWN[1] + 1.62, SPAWN[2]],
        "yaw": math.radians(SPAWN_YAW_DEG),
        "pitch": 0.0,
        "mode": "walk",
    },
}
with open(OUT, "w") as f:
    json.dump(data, f, indent=2)
import collections
c = collections.Counter(i["assetId"] for i in instances)
print("wrote", OUT, "instances", len(instances), "customAssets", len(custom))
print(dict(c))
