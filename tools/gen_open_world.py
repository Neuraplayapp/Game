"""Build The Vale: one large open world that brings the other maps together.

  python tools/gen_open_world.py

  north-west   Hemlock Forest as it is, with its village, falls, cave and log bridge
  middle       the stream has become a river; a bridge, the crossroads
  east         the coast: cliffs in the north, the harbour with its piers, the long beach
  north-east   the castle on its hill (the scanned Eastnor castle) and the Great Hall
  south        the Gothic Library in its own woods, the ruins that the bandits took
  south-west   the farming village with church, fields, stable and animals

480 x 480 m. Reads hemlock_forest, gothic_library, great_hall, sliced_castle and village_ruins
from projects/templates, so changes there come along the next time this runs. Everything is
placed by name; models that are not installed are left out by the engine.
"""
import math

import numpy as np

import gen_hemlock_forest as forest
from worldkit import (CLIFF, COAST_ROCK, FERN, FLOWERS, GIANT, LEAFY, M, MEADOW, MIDDLE, Map, ROCK, SEEDLING, SHRUBS, U, YOUNG, fbm,
                      load, open_sea, polyline, register, save, smooth)

HALF, LOW, HIGH = 240.0, -12.0, 44.0
FX, FZ = -112.0, -76.0                      # middle of the forest
TOWN = (FX + forest.VILLAGE[0], FZ + forest.VILLAGE[1])
CASTLE, HALL = (84.0, -122.0), (84.0, -176.0)
HARBOUR, FARM, LIBRARY, RUINS, CAMP = (122.0, 62.0), (-120.0, 118.0), (12.0, 124.0), (-38.0, 178.0), (22.0, -112.0)
CROSS, BRIDGE = (44.0, 44.0), (38.0, -3.0)
RIVER = [(-16, -18, 6.0), (10, -12, 6.0), (38, -3, 4.6), (62, 7, 6.5), (92, 11, 8.0), (122, 16, 10.0), (150, 22, 14.0), (178, 26, 22.0)]
# Roads: x, z, height of the way.
R_EAST = [(-24, -47, 1.9), (0, -44, 2.3), (22, -36, 2.4), (34, -18, 1.7), (38, -3, 1.0), (41, 12, 1.7), (44, 44, 2.6)]
R_CASTLE = [(22, -36, 2.4), (40, -54, 5.0), (58, -70, 9.5), (76, -82, 14.0), (83.5, -88.5, 15.0)]
R_HARBOUR = [(44, 44, 2.6), (74, 50, 3.0), (102, 60, 2.4), (140, 63, 1.9)]
R_LIBRARY = [(44, 44, 2.6), (34, 68, 3.4), (18, 88, 4.4), (10.5, 104, 4.5)]
R_FARM = [(44, 44, 2.6), (10, 56, 3.0), (-28, 66, 3.6), (-66, 84, 3.2), (-96, 104, 3.0), (-120, 118, 3.0)]
R_RUINS = [(-96, 104, 3.0), (-88, 134, 3.4), (-64, 160, 4.6), (-38, 172, 6.0), (0, 176, 5.2), (52, 164, 3.6), (104, 132, 2.6), (124, 96, 2.2), (122, 70, 2.1)]
R_CAMP = [(40, -54, 5.0), (32, -80, 6.4), (24, -104, 7.0)]
ROADS = (R_EAST, R_CASTLE, R_HARBOUR, R_LIBRARY, R_FARM, R_RUINS, R_CAMP)


def shoreline(z):
    z = np.asarray(z, float)
    return 154 + 11 * np.sin(z / 47.0 + 0.6) + 14 * (fbm(z / 31.0, z * 0.0 + 3.7, 12, 3) - 0.5) - 10 * np.exp(-((z - 64) / 26.0) ** 2)


def ground(x, z):
    wander = 9.0 * (fbm(x / 19, z / 19, 51, 4) - 0.5)
    crag = fbm(x / 13, z / 13, 5, 6, ridged=True)
    h = 1.5 + 6.0 * np.maximum(fbm(x / 62, z / 62, 71, 4) - 0.34, 0) + 0.5 * fbm(x / 9, z / 9, 72, 3)
    # Hills close the west and the south; the sea closes the east.
    out = np.maximum(np.maximum(np.abs(z), -x) + wander, 0)
    inland = smooth(150, 96, x)
    h += inland * 17 * smooth(192, 236, out) * (0.55 + 0.9 * fbm(x / 34, z / 34, 3))
    # High ground behind the northern cliffs.
    d = x - shoreline(z)
    north = smooth(-22, -62, z + 0.6 * wander)
    h += north * 9.0 * smooth(-105, -45, d) * (0.75 + 0.5 * fbm(x / 28, z / 28, 74, 3))

    # The forest, opened to the south and the east.
    lx, lz = x - FX, z - FZ
    hills = np.clip(1 - smooth(20, 62, lx) * smooth(-95, -58, lz) - smooth(30, 74, lz) * smooth(-90, -40, lx), 0, 1)
    f = forest.terrain(lx, lz, hills)
    # Its hills and its mountain run on over the edge of the map in the north and the west.
    e = np.maximum(lx - 16 * smooth(-26, -44, lz), lz) + 0.35 * wander
    h = h + (f - h) * smooth(113, 96, e)

    # The castle hill, and level ground for whatever stands somewhere.
    dx, dz = np.abs(x - 84) - 20, np.abs(z + 146) - 40
    d_c = np.hypot(np.maximum(dx, 0), np.maximum(dz, 0)) + 5 * (crag - 0.5) + 0.5 * wander
    h = h + (15.0 + 0.25 * fbm(x / 7, z / 7, 61, 2) - h) * smooth(44, 15, d_c)
    for (cx, cz), r, top, soft in ((HARBOUR, 24, 2.0, 16), (FARM, 34, 3.0, 24), (LIBRARY, 23, 4.5, 20), (RUINS, 15, 6.0, 16), (CAMP, 8, 7.0, 12), ((-76, 146), 15, 3.2, 12)):
        q = np.hypot(x - cx, z - cz) + 0.25 * wander
        h = h + (top + 0.18 * fbm(x / 7, z / 7, 61, 2) - h) * smooth(r + soft, r, q)
    for road in ROADS:
        q, way = polyline(x, z, road)
        h = h + (way + 0.12 * fbm(x / 3, z / 3, 21, 2) - h) * smooth(7.0, 2.1, q + 0.2 * wander)

    # The river below the forest.
    wx, wz = x + 6 * (fbm(x / 17, z / 17, 41, 3) - 0.5), z + 6 * (fbm(x / 17, z / 17, 43, 3) - 0.5)
    near = np.exp(-(((x - BRIDGE[0]) / 12) ** 2 + ((z - BRIDGE[1]) / 12) ** 2))  # straight under the bridge
    q, w = polyline(wx + (x - wx) * near, wz + (z - wz) * near, RIVER)
    bank = q - w
    here = smooth(-22, -14, x)
    low_bank = 0.4 + 0.4 * fbm(x / 5, z / 5, 31, 3)
    h = h + (low_bank - h) * (1 - smooth(0.8, 7.5 + 0.4 * wander, bank)) * here * (1 - 0.75 * near)
    bed = -0.4 - 1.2 * smooth(0.0, 0.8, 1 - q / np.maximum(w, 0.1)) * (1 - 0.72 * near)
    h = h + (bed - h) * smooth(0.7, -1.0, bank) * here

    # The sea: a beach that runs out flat, or a cliff.
    beach = np.where(d < 0, -d * 0.085, -d * 0.105)
    flat = h + (np.maximum(beach, -8.0) - h) * smooth(-19, -5, d + 0.35 * wander)
    drop = h + (np.maximum(-1.4 - 0.14 * np.maximum(d, 0), -8.0) - h) * smooth(-5.5, 1.5, d + 7 * (crag - 0.5))
    h = flat + (drop - flat) * north
    return np.clip(h, LOW + 0.5, HIGH - 1)


def add_forest(m):
    """Everything of the forest that lies inside its frame, moved here."""
    src = load('hemlock_forest')
    for e in src['dressing']:
        x, z = e['at']
        # The outermost rows stood on the hills that are open country now.
        if x > 99 or z > 97 or (e['asset'] in GIANT + MIDDLE + YOUNG and (x > 92 or z > 88) and m.rng.random() < 0.5):
            continue
        n = dict(e, at=[round(x + FX, 2), round(z + FZ, 2)])
        if 'to' in e:
            n['to'] = [round(e['to'][0] + FX, 2), round(e['to'][1] + FZ, 2)]
        m.items.append(n)
        if e['asset'] in GIANT + MIDDLE + YOUNG:
            m.trees.append(tuple(n['at']))
    for op in src['csgOps']:
        if op['type'] == 'paintLayer' and len(m.ops) % 2:  # every second dab, a little wider
            m.ops.append(None)
            continue
        c = op['center']
        m.ops.append(dict(op, center=[round(c[0] + FX, 2), c[1], round(c[2] + FZ, 2)], radius=op['radius'] * (1.35 if op['type'] == 'paintLayer' else 1.0)))
    m.ops = [o for o in m.ops if o]
    m.keep.append((TOWN[0], TOWN[1], 26))
    m.keep.append((FX + forest.FIELD[0], FZ + forest.FIELD[1], 10))


def add_castle(m):
    y = m.at(*CASTLE)[0]
    m.bring(load('sliced_castle'), CASTLE[0], y - 0.15, CASTLE[1], 0, 1.5)
    m.bring(load('great_hall'), HALL[0], m.at(*HALL)[0], HALL[1], 180)
    m.keep += [(CASTLE[0], CASTLE[1], 30), (HALL[0], HALL[1], 27)]
    for x, z, yaw in ((78.6, -93.5, 0), (89.4, -93.5, 0)):
        m.put('zzzz_fort_tower_round', x + (-3.5 if x < 84 else 3.5), z, yaw, solid=True, height=11.0, sink=0.02)
        m.put(M + 'lamppost_01', x, z + 4.6, 0, solid=True)
    m.put('zzzz_fort_gate', 84, -93.8, 0, solid=True, sink=0.01)
    for a, b in (((70.5, -93.5), (50.0, -98.0)), ((97.5, -93.5), (117.0, -98.0)), ((49.0, -100.0), (47.0, -136.0)), ((118.5, -100.0), (120.0, -136.0))):
        m.put('zzzz_fort_wall_01', *a, yaw=0, to=list(b), solid=True, sink=0.03)
    for asset, x, z, yaw in (('cart_02', 71, -99.5, 30), ('barrel_01', 96.0, -98.0, 0), ('barrel_01', 97.1, -98.6, 30), ('crate_01', 98.8, -99.0, 10),
                             ('well_02', 64.0, -147.5, 0), ('bench_01', 104.0, -147.0, 90), ('firewood', 60.0, -150.0, 80), ('table_01', 66, -152.5, 0)):
        m.put(M + asset, x, z, yaw, solid=True)
    m.put('cannon_01', 112.0, -112.0, 90, solid=True)
    m.put('cannon_01', 112.0, -124.0, 90, solid=True)
    for x in (76.0, 92.0):
        m.put(M + 'lamppost_01', x, -152.0, 0, solid=True)
    # Moss and scree on the flanks of the hill.
    m.crags(70, (40, 140, -205, -72), lo=1.8, hi=4.2, slope=0.62)
    m.cover(170, MEADOW + SHRUBS + FLOWERS, (52, 116, -196, -90))


def add_harbour(m):
    hx, hz = HARBOUR
    for kind, x, z, face in (('house_01', 108, 45, (122, 58)), ('house_05', 124, 42.5, (122, 58)), ('house_03', 104, 78, (120, 66)),
                             ('house_08', 121, 82, (121, 66)), ('house_05', 138, 80, (136, 66)), ('house_01', 138.5, 45.5, (134, 60))):
        m.house(kind, x, z, face)
    sx = float(shoreline(63.0))
    m.keep.append((sx - 4, 63, 13))
    # Two piers, end to end out over the water, and sheds at the water's edge.
    m.put('zzzz_modular_wooden_pier', sx - 5, 63.5, 0, to=[sx + 23, 63.5], solid=True, middle=0.85)
    m.put('zzzz_modular_wooden_pier', sx - 1, 87.0, 0, to=[sx + 13, 87.0], solid=True, middle=0.85)
    m.put(M + 'shelter_01', sx - 14, 74.0, 90, solid=True, sink=0.02)
    m.put(M + 'shelter_02', sx - 13, 51.5, 90, solid=True, sink=0.02)
    for asset, x, z, yaw in (('well_01', 121, 57.0, 0), ('cart_01', 113.6, 56.6, 70), ('cart_02', 129.5, 70.0, 160), ('signpost_02', 97.5, 56.4, 90),
                             ('bench_01', 116.0, 69.6, 190), ('table_01', 114.0, 70.6, 190), ('lamppost_01', 110.6, 63.6, 0),
                             ('lamppost_01', 125.4, 65.6, 0), ('lamppost_01', 139.0, 60.4, 0), ('firewood', 131.5, 47.5, 20), ('bucket_01', 122.6, 57.6, 0)):
        m.put(M + asset, x, z, yaw, solid=True)
    for k in range(16):  # goods waiting for a ship
        x, z = sx - 10 + m.rng.uniform(-3.5, 3.0), 66.5 + m.rng.uniform(0, 5.5)
        m.put(m.rng.choice([M + 'barrel_01', M + 'crate_01', 'wine_barrel_01', M + 'crate_01']), x, z, solid=True)
    m.put('zzzz_fort_fire_pit', 127.0, 60.0, 0, solid=True)
    for x, z in ((118.0, 62.0), (117.0, 63.4), (119.4, 63.0), (128.0, 74.0)):
        m.put('chicken', x, z)
    m.put('trellis_storage_chest', sx - 12.5, 72.0, 40, solid=True)


def add_farm(m):
    vx, vz = FARM
    ring = (('house_03', -100, 25), ('house_05', -62, 26), ('house_01', -22, 25), ('house_08', 20, 27), ('house_05', 62, 25), ('house_01', 100, 26),
            ('house_03', 142, 27))
    for kind, deg, r in ring:
        a = math.radians(deg)
        m.house(kind, vx + r * math.cos(a), vz + r * math.sin(a), FARM)
    m.put('scan_st_giles_cripplegate', vx - 40, vz + 2, 90, height=27.0, solid=True, sink=0.01)
    m.keep.append((vx - 40, vz + 2, 27))
    for x, z, to in ((vx - 24, vz - 16, (vx - 24, vz - 3)), (vx - 24, vz + 7, (vx - 24, vz + 20))):
        m.put(M + 'stonefence_01', x, z, 0, to=list(to), solid=True, sink=0.12)
    for asset, x, z, yaw in (('well_02', vx + 1, vz + 2, 0), ('cart_01', vx - 9, vz + 9, 120), ('cart_02', vx + 12, vz - 9, 40), ('table_01', vx + 8, vz + 8, 20),
                             ('bench_01', vx + 9.6, vz + 9.4, 20), ('bench_01', vx + 6.4, vz + 6.6, 200), ('barrel_01', vx + 13, vz + 3, 0),
                             ('barrel_01', vx + 14, vz + 3.6, 0), ('crate_01', vx + 14.4, vz + 1.6, 30), ('firewood', vx - 8, vz - 14, 60),
                             ('bucket_01', vx + 2.6, vz + 3.2, 0), ('signpost_02', -92.5, 100.0, 40), ('trunk', vx - 12, vz - 11, 80),
                             ('lamppost_01', vx - 5, vz + 5, 0), ('lamppost_01', vx + 6, vz - 5, 0), ('lamppost_01', vx - 14, vz + 1, 0), ('lamppost_01', vx + 14, vz + 14, 0)):
        m.put(M + asset, x, z, yaw, solid=True)
    m.put('zzzz_fort_fire_pit', vx - 4, vz - 5, 0, solid=True)
    # Fields with fences, wheat in rows, the stable beside them.
    for cx, cz, w, d in ((-80, 148, 13, 9), (-58, 128, 9, 7)):
        m.keep.append((cx, cz, max(w, d) + 3))
        for a, b in (((cx - w, cz - d), (cx + w, cz - d)), ((cx + w, cz - d), (cx + w, cz + d)), ((cx - w, cz + d), (cx - w, cz - d)), ((cx + 3, cz + d), (cx + w, cz + d)), ((cx - w, cz + d), (cx - 2, cz + d))):
            m.put(M + 'fence_a', *a, yaw=0, to=list(b), solid=True, sink=0.05)
        m.put(M + 'fence_entrance', cx + 0.5, cz + d, 0, solid=True, sink=0.05)
        for row in range(int(2 * d / 1.5) - 1):
            for k in range(int(2 * w / 0.95) - 2):
                m.put(U + ('talldrygrass' if row % 3 else 'talldrygrass_spring'), cx - w + 1.4 + 0.95 * k + m.rng.uniform(-0.12, 0.12),
                      cz - d + 1.5 + 1.5 * row + m.rng.uniform(-0.1, 0.1), height=m.rng.uniform(0.75, 1.05), sink=0.04)
    m.put(M + 'shelter_02', -98, 143, 90, solid=True, sink=0.02)
    m.put(M + 'shelter_01', -100, 131, 90, solid=True, sink=0.02)
    m.keep += [(-98, 143, 7), (-100, 131, 6)]
    for k in range(9):
        m.put('chicken' if k % 5 else 'rooster', vx + m.rng.uniform(-12, 12), vz + m.rng.uniform(-10, 12))
    for x, z in ((vx - 20, vz - 24), (vx + 24, vz + 26), (vx + 34, vz + 4)):
        m.trees.append((x, z))
        m.put(M + 'tree_0%d' % m.rng.randint(1, 4), x, z, scale=1.15)
    m.cover(260, MEADOW + FLOWERS, (vx, vz, 46))


def add_library(m):
    lx, lz = LIBRARY
    y = m.at(lx, lz)[0]
    inside = {'zzzz_gothic_library', 'zz_brass_candleholders', 'Lantern_01', 'wine_barrel_01', 'treasure_chest', 3105}
    # Its door bay looks south in the scene; the road comes from the north.
    m.bring(load('gothic_library'), lx, y, lz, 180, 1.0, keep=lambda n, x, z: n in inside)
    m.keep.append((lx, lz, 21))
    m.keep.append([(lx + 1.5, lz - 16), (10.5, 100), 3.5])
    for x, z in ((lx - 3.4, lz - 21), (lx + 6.4, lz - 21), (lx - 3.4, lz - 30), (lx + 6.4, lz - 30)):
        m.put(M + 'lamppost_01', x, z, 0, solid=True)
    m.put(M + 'bench_01', lx - 6.5, lz - 23, 180, solid=True)
    m.put(M + 'bench_01', lx + 9.0, lz - 23, 180, solid=True)
    m.put(M + 'signpost_02', 41.0, 50.5, 120, solid=True)
    for k in range(26):
        a = 2 * math.pi * k / 26 + m.rng.uniform(-0.08, 0.08)
        x, z = lx + 23.5 * math.cos(a), lz + 23.5 * math.sin(a)
        if abs(x - lx - 1.5) > 5 or z > lz:
            m.put(m.rng.choice(['zz_rock_moss_set_01', 'zz_rock_moss_set_02'] + ROCK[:3]), x, z, height=m.rng.uniform(0.5, 1.3), sink=0.25)
    m.grove(46, 5.2, GIANT, (lx, lz, 62), 0.85, 1.2, glade=0.30)
    m.grove(44, 4.0, MIDDLE + YOUNG, (lx, lz, 66), 0.7, 1.15, glade=0.30)
    m.cover(330, FERN + SHRUBS + FLOWERS + SEEDLING, (lx, lz, 54), 0.8, 1.45, low=1.0)


def add_wild_places(m):
    rx, rz = RUINS
    m.bring(load('village_ruins'), rx, m.at(rx, rz)[0], rz, 35)
    m.keep.append((rx, rz, 11))
    for asset, x, z, yaw in (('zzzz_fort_fire_pit', rx + 3, rz + 11.5, 0), (M + 'crate_01', rx + 8, rz + 9.5, 20), (M + 'barrel_01', rx + 9.2, rz + 9.0, 0),
                             (M + 'firewood', rx + 0.4, rz + 13.5, 30), ('zzzz_log_fallen', rx + 6, rz + 13.2, 100), ('zzzz_fort_wall_03', rx - 12, rz + 4, 80),
                             ('zzzz_fort_wall_04', rx + 13, rz - 5, 95)):
        m.put(asset, x, z, yaw, solid=True)
    m.crags(26, (rx - 26, rx + 26, rz - 22, rz + 24), slope=0.25, lo=0.8, hi=2.2)
    cx, cz = CAMP
    m.keep.append((cx, cz, 6.5))
    m.put('stone_fire_pit', cx, cz, 0, solid=True)
    m.put(M + 'shelter_01', cx - 5.6, cz - 2.0, 60, solid=True, sink=0.02)
    for asset, x, z, yaw in (('crate_01', cx + 4.5, cz + 2.5, 0), ('crate_01', cx + 5.4, cz + 1.4, 30), ('barrel_01', cx + 4.4, cz - 2.8, 0), ('trunk', cx + 0.6, cz + 3.2, 90),
                             ('cart_01', cx - 2.5, cz + 6.0, 200)):
        m.put(M + asset, x, z, yaw, solid=True)
    m.put('treasure_chest', cx - 3.4, cz - 4.2, 30, solid=True)
    # The bridge: planks over the narrows, a hand's breadth above the water; the ford below it is shallow.
    m.put('zzzz_modular_wooden_pier', 36.4, -11.5, 0, to=[39.6, 5.5], solid=True, middle=1.12)
    m.keep.append((BRIDGE[0], BRIDGE[1], 9))
    m.put(M + 'signpost_02', CROSS[0] + 3.6, CROSS[1] - 3.4, 20, solid=True)
    m.put(M + 'lamppost_01', CROSS[0] - 3.4, CROSS[1] + 3.6, 0, solid=True)
    m.put(M + 'stonefence_01', 52.0, 42.0, 0, to=[68.0, 45.2], solid=True, sink=0.12)


def add_coast(m):
    # Cliffs of real rock in the north, boulders at their feet and in the surf.
    for k in range(34):
        z = -228 + 5.4 * k + m.rng.uniform(-1.5, 1.5)
        x = float(shoreline(z)) + m.rng.uniform(-4.0, 0.5)
        h, s, sx, sz = m.at(x, z)
        m.put(m.rng.choice(CLIFF[:2] if k % 3 else CLIFF), x, z, math.degrees(math.atan2(-sx, -sz)) + m.rng.uniform(-18, 18),
              height=m.rng.uniform(8, 13), sink=0.34, above=-9.0)
    for _ in range(150):
        z = m.rng.uniform(-230, 230)
        if 40 < z < 100 or 8 < z < 36:
            continue
        north = z < -30
        x = float(shoreline(z)) + (m.rng.uniform(-1, 13) if north else m.rng.gauss(2.0, 6.0))
        m.put(m.rng.choice(COAST_ROCK), x, z, height=m.rng.uniform(0.8, 3.4 if north else 1.7), sink=0.3, above=-7.0)
    # What the sea left on the beach.
    for _ in range(46):
        z = m.rng.uniform(98, 226)
        x = float(shoreline(z)) - m.rng.uniform(4, 13)
        m.put(m.rng.choice(['zz_dry_branches_medium_01', M + 'pebbles', 'zz_sand_rocks_small_01', 'zzzz_root_cluster_01', M + 'pebbles', 'zz_bark_debris_01']), x, z, sink=0.12, above=0.1)
    for z in (112, 141, 168, 199):
        m.put('zzzz_log_fallen', float(shoreline(z)) - 9, z, m.rng.uniform(60, 120), sink=0.12)
    # Dune grass behind it.
    for _ in range(330):
        z = m.rng.uniform(96, 230)
        x = float(shoreline(z)) - 14 - abs(m.rng.gauss(0, 8))
        if m.free(x, z, 0, low=1.0):
            m.put(m.rng.choice([U + 'talldrygrass', U + 'talldrygrass_spring', U + 'grass_gold', U + 'talldrygrass']), x, z, scale=m.rng.uniform(0.8, 1.3), sink=0.05)
    # Stones along the river.
    for _ in range(210):
        k = m.rng.uniform(0.3, len(RIVER) - 1.6)
        a, b, t = RIVER[int(k)], RIVER[int(k) + 1], k % 1
        x, z, w = (a[i] + t * (b[i] - a[i]) for i in range(3))
        side = m.rng.choice((-1, 1))
        n = math.atan2(b[1] - a[1], b[0] - a[0]) + math.pi / 2
        r = w + m.rng.gauss(0.3, 1.3)
        x, z = x + side * r * math.cos(n), z + side * r * math.sin(n)
        if math.hypot(x - BRIDGE[0], z - BRIDGE[1]) < 7:
            continue
        if m.rng.random() < 0.5:
            m.put(M + 'pebbles', x, z, scale=m.rng.uniform(0.8, 1.5), sink=0.1, above=-1.0)
        else:
            m.put(m.rng.choice(ROCK), x, z, height=m.rng.uniform(0.3, 1.2), sink=0.3, above=-2.0)


def add_country(m):
    """Trees, hedges and meadows between the places."""
    m.grove(60, 5.5, GIANT + MIDDLE, (8, 70, -100, -44), 0.8, 1.2, glade=0.36, low=2.0)
    m.grove(34, 5.0, GIANT + MIDDLE, (0, 46, -230, -120), 0.8, 1.2, glade=0.30)
    m.grove(70, 5.2, GIANT + MIDDLE, (-236, -20, 192, 236), 0.8, 1.25, glade=0.30, slope=1.3)
    m.grove(40, 5.0, MIDDLE + YOUNG + GIANT, (-236, -170, 44, 200), 0.8, 1.2, glade=0.34, slope=1.3)
    m.grove(95, 5.5, LEAFY + MIDDLE[:1], (-165, 110, 36, 112), 0.85, 1.25, glade=0.46)
    m.grove(55, 5.5, LEAFY, (46, 134, 92, 190), 0.85, 1.25, glade=0.42)
    m.grove(48, 5.5, LEAFY + MIDDLE, (46, 136, -40, 40), 0.85, 1.2, glade=0.46)
    m.grove(30, 6.0, MIDDLE + YOUNG, (100, 146, -220, -40), 0.55, 0.95, glade=0.42, slope=1.2)
    m.cover(900, MEADOW + FLOWERS + SHRUBS, (-170, 135, 36, 190), 0.85, 1.35)
    m.cover(420, MEADOW + SHRUBS + FERN, (2, 128, -84, 40), 0.85, 1.35)
    for road in ROADS:  # the verges are what a traveller sees
        for a, b in zip(road, road[1:]):
            n = int(math.hypot(b[0] - a[0], b[1] - a[1]) * 0.75)
            for _ in range(n):
                t, off = m.rng.random(), m.rng.choice((-1, 1)) * m.rng.uniform(2.5, 6.5)
                ang = math.atan2(b[1] - a[1], b[0] - a[0]) + math.pi / 2
                x, z = a[0] + t * (b[0] - a[0]) + off * math.cos(ang), a[1] + t * (b[1] - a[1]) + off * math.sin(ang)
                if m.free(x, z, 0, low=0.8):
                    m.put(m.rng.choice(MEADOW + FLOWERS + SHRUBS[:2]), x, z, scale=m.rng.uniform(0.8, 1.3), sink=0.05)
    m.grove(60, 5.5, LEAFY + YOUNG, (-160, 120, 140, 196), 0.85, 1.25, glade=0.42)
    m.crags(40, (-238, 60, 150, 238), slope=0.75)
    for x, z in ((-20, 100), (-26, 104), (66, 92), (70, 96), (-150, 70), (-146, 74)):
        m.put('deer_female' if m.rng.random() < 0.7 else 'deer_male', x, z)


def add_people(m):
    tx, tz = TOWN
    m.person('steward', tx + 2.5, tz + 0.5, 200, 'Ysolde', 'the reeve of Hemlock village. You keep the stores, settle quarrels and know every path '
             'in the forest: the falls to the west, the cave under the mountain, the log bridge. You worry about the bandits', 'noblewoman', 3)
    m.person('villager', tx - 5, tz + 6, 90, 'Bertil', '', 'townsman_blacksmith', 9)
    m.person('villager', tx + 6, tz - 5, 0, 'Agnes', '', 'peasant_woman', 9)
    m.person('villager', FX + forest.FIELD[0] + 1, FZ + forest.FIELD[1] + 8, 0, 'Tove', '', 'peasant_woman', 6)
    m.person('guard', tx + 20, tz + 0.5, 90, 'Alrik', '', 'knight_templar', path=[(tx + 20, tz), (0, -44), (20, -37), (0, -43)])
    m.person('steward', CASTLE[0] + 5, -99, 0, 'Sir Godfrey', 'castellan of the castle on the hill. Proud, dry, fair. The Great Hall behind the castle is yours to '
             'open. You offer thanks to whoever clears the bandits from the ruins in the south and from the camp west of the castle road', 'knight_templar', 3)
    m.person('guard', 80.5, -89, 0, 'Osric', '', 'knight_templar', roam=2)
    m.person('guard', 87.5, -89, 0, 'Rolf', '', 'archer_forester', path=[(87.5, -89), (76, -82), (58, -70), (76, -82)])
    m.person('steward', HALL[0] + 10, HALL[1] + 22, 0, 'Brother Anselm', 'cellarer of the Great Hall: food, wine and gossip', 'monk', 3)
    m.person('steward', LIBRARY[0] + 3.5, LIBRARY[1] - 20, 180, 'Magister Corvin', 'keeper of the Gothic Library. Learned, absent-minded, delighted by questions. '
             'You know the history of the vale, of herbs, stars and stone', 'wizard', 3)
    m.person('steward', HARBOUR[0] + 4, HARBOUR[1] + 2, 270, 'Mother Hedda', 'harbour mistress. Blunt and funny. You know tides, ships, fish and prices', 'peasant_woman', 3)
    m.person('villager', HARBOUR[0] - 6, HARBOUR[1] + 7, 0, 'Nils', '', 'townsman_blacksmith', 10)
    m.person('villager', HARBOUR[0] + 15, HARBOUR[1] - 3, 0, 'Kerstin', '', 'peasant_woman', 9)
    m.person('guard', 132, 63, 90, 'Haakon', '', 'viking_warrior', path=[(134, 63), (108, 61), (122, 70), (124, 92), (122, 70)])
    m.person('steward', FARM[0] - 14, FARM[1] + 3, 90, 'Father Lars', 'priest of the farming village and its church. Calm, practical, keeps bees', 'monk', 3)
    m.person('villager', FARM[0] + 4, FARM[1] + 4, 0, 'Ingrid', '', 'peasant_woman', 10)
    m.person('villager', FARM[0] - 6, FARM[1] - 8, 0, 'Olof', '', 'townsman_blacksmith', 10)
    m.person('villager', -80, 160, 0, 'Sven', '', 'townsman_blacksmith', 6)
    m.person('guard', FARM[0] + 18, FARM[1] - 8, 60, 'Torsten', '', 'archer_forester', path=[(-100, 107), (-66, 84), (-96, 104), (-88, 132)])
    for k, (x, z) in enumerate(((3, 14), (6.5, 12), (-1, 12), (2, -12))):
        m.person('bandit', RUINS[0] + x, RUINS[1] + z, 180, '', '', ('viking_warrior', 'archer_forester', 'viking_warrior')[k % 3], 5)
    for k, (x, z) in enumerate(((2, 3), (-2, 3.4), (3, -2))):
        m.person('bandit', CAMP[0] + x, CAMP[1] + z, 200, '', '', ('archer_forester', 'viking_warrior', 'archer_forester')[k], 4)
    m.person('bandit', 4, 175, 90, '', '', 'viking_warrior', path=[(4, 175), (30, 171), (4, 175)])


def main():
    m = Map(HALF, 961, ground, 90210)
    for road in ROADS:
        m.keep.append([(p[0], p[1]) for p in road] + [3.4])
    m.keep.append([(p[0], p[1]) for p in RIVER] + [9.0])
    add_forest(m)
    add_castle(m)
    add_harbour(m)
    add_farm(m)
    add_library(m)
    add_wild_places(m)
    add_coast(m)
    add_country(m)
    add_people(m)
    m.put('horse_realistic', TOWN[0] - 6.4, TOWN[1] + 8.2, 150)
    m.items = [e for i, e in enumerate(m.items) if e['asset'] != 'horse_realistic' or i == len(m.items) - 1]  # one horse to ride

    # Sand along the coast (layer 2 is the shore texture here), worn earth on the ways that are not paved.
    for z in range(94, 236, 15):
        m.ops.append({'type': 'paintLayer', 'center': [round(float(shoreline(z)) + 3, 1), 0.0, z], 'radius': 27.0,
                      'bmin': [0, 0, 0], 'bmax': [0, 0, 0], 'layer': 2, 'strength': 4.0})
    for z in (40, 55, 70, 84):
        m.ops.append({'type': 'paintLayer', 'center': [round(float(shoreline(z)) + 6, 1), -1.0, z], 'radius': 17.0,
                      'bmin': [0, 0, 0], 'bmax': [0, 0, 0], 'layer': 2, 'strength': 4.0})
    for road in (R_FARM, R_RUINS, R_LIBRARY, R_CAMP):
        m.paint(road, 3.6, 3, 1.5, every=5.0)
    for (cx, cz), r in ((FARM, 9.0), (HARBOUR, 9.0), (CAMP, 5.0), ((-80, 148), 10.0), ((-58, 128), 7.0), (RUINS, 8.0)):
        for k in range(5):
            m.ops.append({'type': 'paintLayer', 'center': [round(cx + 0.55 * r * math.cos(k * 1.257), 1), round(m.at(cx, cz)[0], 2), round(cz + 0.55 * r * math.sin(k * 1.257), 1)],
                          'radius': r * 0.75, 'bmin': [0, 0, 0], 'bmax': [0, 0, 0], 'layer': 3, 'strength': 1.3})
    m.roads = [{'name': n, 'surface': 'zzzzzzz_road_cobble', 'surfaceAsset': 0, 'width': 2.8, 'uvMeters': 2.5, 'points': [[p[0], p[1]] for p in r]}
               for n, r in (('east_road', [q for q in R_EAST if q[1] < -20] + [(34.0, -18.0), (36.2, -11.0)]), ('castle_road', R_CASTLE), ('harbour_road', [(39.8, 5.0), (41.0, 12.0), (42.8, 28.0)] + R_HARBOUR))]

    m.water(0.0, None, open_sea(HALF, True))
    scene = m.scene('open_world_height', LOW, HIGH, (15, 3, 15), 1.0, {'shoreTexture': 'sand_01', 'fogDensity': 0.0007, 'fogStartDist': 40.0},
                    (TOWN[0] - 17.0, TOWN[1] + 3.0), 1.45)
    save('open_world', scene)
    register('open_world', 'The Vale (open world)', first=True)
    print('%d trees, %d placements, %d fixed pieces, %d people, %d dabs' % (len(m.trees), len(m.items), len(m.instances), len(m.people), len(m.ops)))
    return m


if __name__ == '__main__':
    main()
