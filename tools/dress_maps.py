"""Give every map of the game the same care as Hemlock Forest.

  python tools/dress_maps.py            all of them
  python tools/dress_maps.py palace     only this one

The rooms and buildings of a map stay exactly where they are. Around them come real ground,
hills, trees, rocks, roads, light, animals and people, all from the project's own models by
name; what is not installed is left out by the engine. Run it again after regenerating a map:
it starts from the instances in the scene file and replaces only what it added itself.

Pier Shore, the Coastline and the Gothic Cathedral are built here from the ground up.
"""
import math
import sys

import numpy as np

from worldkit import (CLIFF, COAST_ROCK, FERN, FLOWERS, GIANT, LEAFY, M, MEADOW, MIDDLE, Map, ROCK, SEEDLING, SHRUBS, U, YOUNG, fbm,
                      load, open_sea, polyline, register, save, smooth)

PURE = 'assets_src/skies/%s_puresky_4k.hdr'
VOXEL = 0.5


def rolling(flat, half, hills=9.0, seed=5, roads=(), dips=(), top=0.0):
    """Level ground inside `flat` metres, a rolling country outside it, hills that close the map."""
    def ground(x, z):
        wander = 7.0 * (fbm(x / 19, z / 19, seed, 4) - 0.5)
        r = np.maximum(np.abs(x), np.abs(z)) * 0.55 + np.hypot(x, z) * 0.45
        h = top + smooth(flat, flat + 16, r + 0.5 * wander) * (3.4 * fbm(x / 27, z / 27, seed + 1, 4) - 0.9)
        h += hills * smooth(half * 0.68, half * 0.98, r + wander) * (0.55 + 0.9 * fbm(x / 23, z / 23, seed + 2, 4))
        for cx, cz, rad, deep in dips:
            h -= deep * smooth(rad, rad * 0.3, np.hypot(x - cx, z - cz) + 0.4 * wander)
        for road in roads:
            q, way = polyline(x, z, road)
            h = h + (way + 0.1 * fbm(x / 3, z / 3, 21, 2) - h) * smooth(5.0, 1.6, q + 0.15 * wander) * smooth(flat - 3, flat + 2, r)
        return h
    return ground


def dressed(name, flat, half, seed, env, roads=(), hills=9.0, dips=(), keep=None, spawn=None, yaw=None, drop=None):
    """A Map that carries the instances of an existing scene."""
    src = load(name)
    m = Map(half, int(half * 2 / 0.5) + 1, rolling(flat, half, hills, seed, roads, dips), seed)
    m.dry = True
    m.bring(src, 0, 0, 0, keep=drop and (lambda n, x, z: not drop(n, x, z)))
    for i, inst in enumerate(m.instances):  # ids as they were: saved games refer to them
        if not drop:
            inst['id'] = src['instances'][i].get('id', str(1000 + i))
    m.ops = [op for op in src.get('csgOps', []) if op['type'] != 'paintLayer' or op.get('strength') != 1.45]
    m.keep.append((0.0, 0.0, keep or flat))
    for road in roads:
        m.keep.append([(p[0], p[1]) for p in road] + [5.5])
        m.paint([(p[0], p[1]) for p in road], 3.0, 3, 1.45, every=4.0)
    p = src['playerPose']
    m.spawn = spawn or (p['position'][0], p['position'][2], p['position'][1] - 1.7)
    m.yaw = p['yaw'] if yaw is None else yaw
    m.name, m.env, m.roads, m.src = name, env, src.get('roads', []), src
    return m


def finish(m, low=-6.0, high=40.0):
    n = int(round(m.half * 2 / 16.0))
    s = m.scene(m.name + '_height', low, high, (n, 5, n), VOXEL, m.env, m.spawn, m.yaw)
    for k in ('materialOverrides', 'customTextures'):
        s[k] = getattr(m, 'src', {}).get(k, [])
    save(m.name, s)
    print('%-18s %4d fixed, %4d placed, %2d people' % (m.name, len(m.instances), len(m.items), len(m.people)))


def woods(m, flat, giants=60, middle=60, young=40, cover=420, rocks=26, kinds=None):
    h = m.half - 6
    every = (-h, h, -h, h)
    m.grove(giants, 5.4, kinds or GIANT, every, 0.85, 1.2, glade=0.36, low=-0.5)
    m.grove(middle, 4.2, MIDDLE, every, 0.75, 1.15, glade=0.36, low=-0.5)
    m.grove(young, 2.8, YOUNG, every, 0.7, 1.2, glade=0.34, low=-0.5)
    m.crags(rocks, every, slope=0.42, lo=0.9, hi=2.8, low=-2.0)
    m.cover(cover, FERN + SHRUBS + SEEDLING + FLOWERS, (0, 0, flat * 2.4), 0.8, 1.4, low=-1.0)


def props(m, entries, prefix=M):
    for asset, x, z, yaw in entries:
        m.put(asset if '_0' not in asset and asset.startswith('z') else prefix + asset, x, z, yaw, solid=True, above=-2.0)


def lamps(m, places):
    for x, z in places:
        m.put(M + 'lamppost_01', x, z, 0, solid=True, above=-2.0)


# ---------------------------------------------------------------- the maps

def keep_courtyard():
    road = [(-1, 15, 0.0), (-1, 34, 0.4), (6, 52, 1.0), (14, 68, 2.2)]
    m = dressed('keep_courtyard', 19, 72, 311, {'skyPath': PURE % 'kloofendal_48d_partly_cloudy', 'physicalSky': False}, (road,))
    props(m, (('well_01', 4.6, 4.4, 0), ('cart_01', -14.0, 14.0, 30), ('firewood', 5.6, -5.0, 90), ('barrel_01', 11.5, 3.0, 0), ('barrel_01', 12.4, 3.8, 0),
              ('crate_01', 11.8, 5.2, 20), ('shelter_02', 15.5, 11.0, 270), ('cart_02', 7.5, 20.5, 80), ('signpost_02', 2.4, 33.0, 40), ('bench_01', -5.6, 17.0, 180)))
    m.put('zzzz_fort_fire_pit', 9.5, 14.5, 0, solid=True)
    lamps(m, ((-4.2, 12.5), (2.2, 12.5), (-4.0, 26.0), (3.6, 40.0)))
    m.put('horse_realistic', 13.5, 14.5, 200)
    woods(m, 19, 46, 52, 34, 420, 30)
    for x, z in ((8, 16), (9, 17.2), (-9, 13)):
        m.put('chicken', x, z)
    m.person('steward', 1.4, 13.0, 0, 'Edda', 'steward of the keep. You hold the keys, count the barrels and know who came and went', 'townsman_blacksmith', 2)
    m.person('guard', -4.2, 14.0, 0, 'Bram', path=[(-4.2, 14), (-14, 18), (-16, -2), (-14, 18)])
    m.person('guard', 1.6, 5.0, 0, 'Wulf', '', 'archer_forester', path=[(2, 5), (-5, 5), (-5, -5), (3, -5)])
    m.person('villager', 7.5, 16.0, 0, 'Maja', '', 'peasant_woman', 7)
    for x, z in ((26, 44), (30, 46), (28, 49)):
        m.person('bandit', x, z, 200)
    m.spawn = (-1.0, 24.0)
    finish(m)


def great_hall():
    road = [(-13.5, -20, 0.0), (-13.5, -34, 0.2), (-4, -50, 1.0), (6, -68, 2.0)]
    m = dressed('great_hall', 26, 80, 322, {'skyPath': PURE % 'kloppenheim_06', 'physicalSky': False}, (road,))
    # Along the walls and down the middle of the room. Inside a building nothing steps aside.
    for x in (-1.5, 5.5):
        for z in (-7.5, -4.6, -1.7, 1.2, 4.1, 7.0):
            m.put(M + 'table_01', x, z, 90, sink=0.0)
            m.put(M + 'bench_01', x - 1.35, z, 90, sink=0.0)
            m.put(M + 'bench_01', x + 1.35, z, 90, sink=0.0)
    for x, z in ((-1.5, -9.8), (5.5, -9.8), (-1.5, 9.4), (5.5, 9.4)):
        m.put('zz_brass_candleholders', x, z, 0, sink=0.0)
    m.keep.append((0, 0, 24))
    for asset, x, z, yaw in (('well_02', -24.0, -24.0, 0), ('cart_02', -21.5, -31.0, 60), ('barrel_01', -8.0, -21.5, 0), ('barrel_01', -7.0, -22.1, 0), ('crate_01', -5.8, -21.3, 10),
                             ('firewood', 2.0, -21.5, 90), ('bench_01', -19.0, -20.5, 180), ('signpost_02', -9.5, -36.0, 0)):
        m.put(M + asset, x, z, yaw, solid=True)
    lamps(m, ((-17.0, -20.5), (-10.0, -20.5), (-16.8, -33.0), (-10.4, -35.0)))
    woods(m, 26, 60, 60, 40, 460, 28)
    m.person('steward', -12.0, -12.0, 180, 'Brother Anselm', 'cellarer of the Great Hall: food, wine and gossip', 'monk', 2, floor=0.0)
    m.person('villager', 2.0, 2.0, 0, 'Frida', '', 'peasant_woman', 6, floor=0.0)
    m.person('villager', -4.5, 5.0, 0, 'Knut', '', 'townsman_blacksmith', 6, floor=0.0)
    m.person('villager', 2.0, -6.0, 0, 'Lady Alda', '', 'noblewoman', 5, floor=0.0)
    m.person('guard', -17.0, -23.0, 180, 'Ulf', '', 'knight_templar', 2)
    m.person('guard', -10.0, -23.0, 180, 'Sten', '', 'knight_templar', path=[(-10, -23), (6, -24), (28, -20), (6, -24)])
    finish(m)


def gothic_library():
    road = [(-1.5, 18, 0.0), (-1.5, 30, 0.0), (4, 46, 0.6), (10, 72, 1.8)]
    inside = {'zzzz_gothic_library', 'zz_brass_candleholders', 'Lantern_01', 'wine_barrel_01', 'treasure_chest', 3105}
    m = dressed('gothic_library', 26, 80, 333, {'sunElevation': 0.42, 'sunAzimuth': 2.35, 'fogDensity': 0.0016}, (road,), drop=lambda n, x, z: n not in inside, keep=21)
    m.name = 'gothic_library'
    m.put(M + 'well_02', 9.5, 23.0, 0, solid=True)
    for x, z, yaw in ((-6.5, 20.5, 0), (3.6, 20.5, 0), (-6.8, 30.0, 90), (4.6, 31.0, 270)):
        m.put(M + 'bench_01', x, z, yaw, solid=True)
    lamps(m, ((-4.6, 19.5), (1.8, 19.5), (-4.4, 28.5), (1.6, 29.5), (0.0, 44.0)))
    for k in range(30):
        a = 2 * math.pi * k / 30 + m.rng.uniform(-0.08, 0.08)
        x, z = 21.5 * math.cos(a), 21.5 * math.sin(a)
        if z < 0 or abs(x + 1.5) > 5.5:
            m.put(m.rng.choice(['zz_rock_moss_set_01', 'zz_rock_moss_set_02'] + ROCK[:3]), x, z, height=m.rng.uniform(0.5, 1.4), sink=0.25)
    # Ivy-grown fallen stone and flower beds along the walls.
    for side in (-1, 1):
        for k in range(16):
            m.put(m.rng.choice(FLOWERS + FERN + SHRUBS), side * m.rng.uniform(17.2, 19.4), -15 + 2.0 * k, scale=m.rng.uniform(0.8, 1.3), sink=0.05)
    woods(m, 24, 84, 70, 46, 620, 34)
    m.person('steward', 1.6, 12.0, 200, 'Magister Corvin', 'keeper of the Gothic Library. Learned, absent-minded, delighted by questions. You know the history of the vale, '
             'of herbs, stars and stone', 'wizard', 2, floor=0.0)
    m.person('villager', -1.5, -2.0, 0, 'Sister Runa', '', 'noblewoman', 5, floor=0.0)
    m.person('villager', -1.5, 3.0, 0, 'Brother Ivar', '', 'monk', 5, floor=0.0)
    m.person('villager', 7.0, 25.0, 0, 'Gorm', '', 'townsman_blacksmith', 7)
    m.person('guard', -5.0, 24.0, 0, 'Halvard', '', 'archer_forester', path=[(-5, 24), (4, 44), (-5, 24), (-24, 10)])
    m.spawn, m.yaw = (-1.5, 34.0), 0.0
    finish(m)


def cathedral_pieces(m):
    """The nave from the project's stone kit: 14 m wide, 40 m long, 12 m to the eaves, twin doors, glass in every bay."""
    WALL, WINDOW, PILLAR, BEAM, ROOF, SLAB, DOOR, GLASS, BANNER = 3002, 3004, 3005, 3007, 3009, 3011, 3013, 3019, 3021

    def add(asset, x, y, z, yaw=0.0, wide=1.0, tall=1.0, deep=1.0):
        m.place(asset, x, y, z, 1.0, yaw)
        t = m.instances[-1]['transform']
        if asset == WALL:
            wide = 1.045  # its blocks end four centimetres short of the next one
        for i in (0, 2):
            t[i] *= wide
        t[5] *= tall
        for i in (8, 10):
            t[i] *= deep
    W, L = 7, 20
    for ix in range(-W + 1, W, 2):
        for iz in range(-L + 1, L, 2):
            add(SLAB, ix, 0.1, iz)
    for level in range(4):
        y = 1.5 + 3.0 * level
        for iz in range(-L + 1, L, 2):
            tall = (iz // 2) % 2 == 0 and level < 3
            for side in (-W, W):
                add(WINDOW if tall else WALL, side, y, iz, 90)
                if tall:
                    add(GLASS, side, y, iz, 90)
        for ix in range(-W + 1, W, 2):
            rose = level == 2 and abs(ix) <= 2
            add(WINDOW if rose or (level < 3 and ix % 4 == 0) else WALL, ix, y, -L)
            if rose or (level < 3 and ix % 4 == 0):
                add(GLASS, ix, y, -L)
            if level == 0 and abs(ix) < 1.5:
                continue  # the portal
            add(WINDOW if level == 2 and abs(ix) <= 2 else WALL, ix, y, L)
            if level == 2 and abs(ix) <= 2:
                add(GLASS, ix, y, L)
    for iz in range(-L + 4, L - 2, 4):
        for side in (-3.6, 3.6):
            for level in range(4):
                add(PILLAR, side, 1.5 + 3.0 * level, iz, 0, 2.4, 1.0, 2.4)
    for iz in range(-L + 1, L, 2):  # one roof piece per bay, drawn out to the span
        add(ROOF, 0, 12.0 + 0.75 * 4.4, iz, 0, 7.5, 4.4)
    # Two leaves of a metre each, as high as the portal.
    add(DOOR, -0.5, 0.2 + 1.1 * 1.25, L, 0, 1.0, 1.25)
    add(DOOR, 0.5, 0.2 + 1.1 * 1.25, L, 180, 1.0, 1.25)
    # Buttresses between the windows and two towers at the front.
    for iz in range(-L + 2, L - 4, 4):
        for side in (-W - 0.45, W + 0.45):
            for level in range(3):
                add(PILLAR, side, 1.5 + 3.0 * level, iz, 0, 3.4 - 0.6 * level, 1.0, 2.6)
    for tx in (-W - 2, W + 2):
        for level in range(7):
            for d in (-1, 1):
                slit = WINDOW if level in (2, 4, 6) else WALL
                add(slit, tx + d, 1.5 + 3.0 * level, L, 0)
                add(WALL, tx + d, 1.5 + 3.0 * level, L - 4, 0)
                add(slit, tx - 2, 1.5 + 3.0 * level, L - 2 + d, 90)
                add(slit, tx + 2, 1.5 + 3.0 * level, L - 2 + d, 90)
        for d in (-1, 1):
            add(ROOF, tx, 21.0 + 0.75 * 3.2, L - 2 + d, 0, 2.3, 3.2)
    for iz in (-12, -4, 4, 12):
        for side in (-3.6, 3.6):
            add(BANNER, side, 5.6, iz + 0.42)


def gothic_cathedral():
    road = [(0, 23, 0.0), (0, 36, 0.0), (-6, 52, 0.8), (-12, 78, 2.0)]
    m = Map(80, 321, rolling(30, 80, 10, 344, (road,)), 344)
    m.dry = True
    m.name, m.env = 'gothic_cathedral', {'sunElevation': 0.62, 'sunAzimuth': 1.15, 'fogDensity': 0.0012, 'volumetricDensity': 0.014}
    cathedral_pieces(m)
    # Candle light along the nave (fire lights of the editor with a holder under each).
    for iz in (-14, -8, -2, 4, 10):
        for side in (-2.9, 2.9):
            m.put('zz_brass_candleholders', side, iz, 0, sink=0.0, lift=0.2)
            m.place(3105, side, 1.15, iz)
    for iz in range(-11, 15, 2):
        for side in (-1.75, 1.75):
            m.put(M + 'bench_01', side, iz, 0, sink=0.0, lift=0.2)
    m.put(M + 'table_01', 0, -16.5, 0, sink=0.0, lift=0.2)
    for x in (-0.6, 0.6):
        m.put('zz_brass_goblets', x, -16.5, 0, sink=0.0, lift=1.05)
    m.put('zz_brass_candleholders', -1.8, -17.2, 0, sink=0.0, lift=0.2)
    m.put('zz_brass_candleholders', 1.8, -17.2, 0, sink=0.0, lift=0.2)
    m.keep.append((0, 0, 12))
    m.keep.append([(0, -20), (0, 24), 13.5])
    m.keep.append([(p[0], p[1]) for p in road] + [5.5])
    m.paint([(p[0], p[1]) for p in road], 3.0, 3, 1.45, every=4.0)
    # Churchyard: wall, graves of worn stone, a lime tree or two, the well.
    for a, b in (((-24, 30), (-3, 30)), ((3, 30), (24, 30)), ((24, 30), (24, -28)), ((-24, -28), (-24, 30)), ((24, -28), (-24, -28))):
        m.put(M + 'stonefence_01', *a, yaw=0, to=list(b), solid=True, sink=0.1)
    for k in range(34):
        x = (-1 if k % 2 else 1) * m.rng.uniform(13.5, 21.5)
        z = m.rng.uniform(-24, 26)
        m.put(m.rng.choice([M + 'rock_01', M + 'rock_02'] + ROCK[:2]), x, z, m.rng.uniform(-12, 12), height=m.rng.uniform(0.5, 1.1), sink=0.18)
        m.put(m.rng.choice(FLOWERS + MEADOW), x + 0.5, z + 0.6, scale=m.rng.uniform(0.8, 1.2), sink=0.05)
    for x, z in ((-19, 22), (19.5, 20), (-20, -20), (20, -18)):
        m.trees.append((x, z))
        m.put(M + 'tree_0%d' % m.rng.randint(1, 4), x, z, scale=1.1)
    m.put(M + 'well_02', 9.5, 27.0, 0, solid=True)
    m.put(M + 'bench_01', -8.5, 26.0, 180, solid=True)
    lamps(m, ((-3.6, 23.0), (3.6, 23.0), (-3.6, 32.0), (3.6, 32.0)))
    m.keep.append((0, 0, 27))
    woods(m, 28, 50, 60, 36, 420, 28)
    m.person('steward', 0.0, -13.5, 0, 'Father Lars', 'priest of the cathedral. Calm, practical, keeps bees', 'monk', 1, floor=0.2)
    m.person('villager', -2.6, 6.0, 180, 'Sister Runa', '', 'noblewoman', 4, floor=0.2)
    m.person('villager', 4.8, 0.0, 180, 'Brother Ivar', '', 'monk', 5, floor=0.2)
    m.person('villager', -14.0, 12.0, 0, 'Gorm', '', 'townsman_blacksmith', 7)
    m.person('guard', 5.0, 34.0, 0, 'Halvard', '', 'knight_templar', path=[(5, 34), (-6, 50), (5, 34), (26, 33)])
    m.spawn, m.yaw = (0.0, 40.0), 0.0
    finish(m)


def palace():
    road = [(-1, 14, 0.0), (-1, 40, 0.0), (0, 56, 0.4), (2, 78, 1.6)]
    m = dressed('palace', 32, 80, 355, {'skyPath': PURE % 'citrus_orchard', 'physicalSky': False}, (road,), hills=8)
    # The great house behind the hall, and a garden laid out on its axis.
    m.put('zzzz_palace', -1, -44, 0, height=24.0, solid=True, sink=0.005)
    m.keep.append((-1, -44, 30))
    m.put(M + 'well_02', -1.0, 30.0, 0, solid=True)
    for side in (-1, 1):
        for k in range(6):
            x, z = -1 + side * 9.0, 15.0 + 6.5 * k
            m.trees.append((x, z))
            m.put(M + 'tree_0%d' % (k % 4 + 1), x, z, scale=0.8)
            for q in range(5):
                m.put(m.rng.choice(FLOWERS), -1 + side * m.rng.uniform(3.4, 4.6), z - 2.6 + 1.3 * q, scale=m.rng.uniform(0.9, 1.3), sink=0.05)
        for z in (20.0, 33.0):
            m.put(M + 'bench_01', -1 + side * 6.2, z, 90 * side, solid=True)
        m.put(M + 'stonefence_01', -1 + side * 14.5, 13.0, 0, to=[-1 + side * 14.5, 50.0], solid=True, sink=0.1)
        for k in range(20):
            m.put(M + 'bush_01', -1 + side * 13.2, 13.5 + 1.8 * k, scale=m.rng.uniform(0.75, 0.95), sink=0.05)
    lamps(m, [(-1 + s * 3.6, z) for s in (-1, 1) for z in (14.0, 24.0, 36.0, 48.0)])
    m.keep.append((-1, 32, 17))
    woods(m, 34, 34, 40, 24, 260, 18, LEAFY + GIANT[:1])
    m.person('steward', 1.0, 6.0, 0, 'Lord Chamberlain Ivo', 'chamberlain of the palace. Formal, observant, secretly fond of jokes', 'noblewoman', 2, floor=0.2)
    m.person('villager', -4.8, 0.0, 90, 'Lady Alda', '', 'noblewoman', 5, floor=0.2)
    m.person('villager', 0.0, -3.0, 0, 'Frida', '', 'peasant_woman', 5, floor=0.2)
    m.person('guard', -3.4, 13.2, 0, 'Ulf', '', 'knight_templar', 1)
    m.person('guard', 1.4, 13.2, 0, 'Sten', '', 'knight_templar', 1)
    m.person('guard', 4.0, 36.0, 0, 'Bo', '', 'archer_forester', path=[(3, 36), (3, 18), (-5, 18), (-5, 36)])
    m.person('villager', -6.0, 26.0, 0, 'Tove', '', 'peasant_woman', 8)
    m.spawn = (-1.0, 44.0)
    finish(m)


def dungeon():
    road = [(0, -10, 0.0), (0, -24, 0.2), (8, -40, 1.6), (14, -68, 4.0)]
    m = dressed('dungeon', 14, 72, 366, {'sunElevation': 0.26, 'sunAzimuth': -1.2, 'cloudCoverage': 0.62, 'cloudDensity': 0.6, 'fogDensity': 0.0045, 'fogStartDist': 10.0,
                                         'sunIntensity': 2.6}, (road,), hills=16)
    # The gaol yard above ground: broken curtain wall, tower, gallows humour in timber and iron.
    for asset, x, z, yaw, kw in (('zzzz_fort_wall_03', -13, -14, 90, {}), ('zzzz_fort_wall_04', 13, -14, 90, {}), ('zzzz_fort_wall_01', -9, -23, 0, {}), ('zzzz_fort_wall_01', 10, -23, 0, {}),
                                 ('zzzz_fort_tower_round', -16, 12, 0, {'height': 12.0}), (M + 'cart_02', 6.5, -14.0, 50, {}), (M + 'barrel_01', -5.0, -11.5, 0, {}), (M + 'crate_01', -6.2, -12.2, 20, {}),
                                 (M + 'firewood', 5.6, -10.0, 90, {}), ('zzzz_fort_fire_pit', -2.8, -15.5, 0, {}), (M + 'signpost_02', 3.0, -25.5, 180, {}), ('large_iron_gate', 0, -23, 0, {})):
        m.put(asset, x, z, yaw, solid=True, **kw)
    lamps(m, ((-2.4, -9.4), (2.4, -9.4), (-3.4, -21.0)))
    woods(m, 16, 54, 60, 30, 360, 60)
    for k in range(16):
        a = m.rng.uniform(0, 6.28)
        m.put('zzzz_tree_stump_02', 20 * math.cos(a), 20 * math.sin(a) - 4, height=m.rng.uniform(0.4, 0.9), sink=0.08)
    m.person('bandit', 1.2, -2.2, 0, '', '', 'viking_warrior', 2, floor=0.0)
    m.person('steward', -2.4, -17.0, 0, 'Grim', 'gaoler of the dungeon. Gallows humour, sore back, a soft spot for rats', 'townsman_blacksmith', 2)
    m.person('guard', 3.0, -13.0, 180, 'Wulf', path=[(3, -13), (3, -24), (-6, -18)])
    for x, z in ((10, -44), (13, -47), (6, -46)):
        m.person('bandit', x, z, 0)
    finish(m)


def village_ruins():
    road = [(-3, 12, 0.0), (-4, 28, 0.2), (4, 46, 1.2), (10, 68, 2.6)]
    m = dressed('village_ruins', 14, 72, 377, {'sunElevation': 0.34, 'sunAzimuth': -0.7, 'fogDensity': 0.003, 'fogStartDist': 14.0}, (road,), hills=11)
    for asset, x, z, yaw, h in (('zzzz_fort_wall_03', -14, -12, 20, 0), ('zzzz_fort_wall_04', 12, -13, 70, 0), ('zzzz_fort_wall_03', 14, 6, 100, 0), ('zzzz_fort_tower_round', -17, 6, 0, 9.0)):
        m.put(asset, x, z, yaw, solid=True, sink=0.12, **({'height': h} if h else {}))
    for k in range(60):  # fallen stone, overgrown
        a, r = m.rng.uniform(0, 6.28), m.rng.uniform(8.5, 19)
        m.put(m.rng.choice([M + 'rock_01', M + 'rock_02'] + ROCK), r * math.cos(a), r * math.sin(a), height=m.rng.uniform(0.25, 1.0), sink=0.3)
        m.put(m.rng.choice(FERN + SHRUBS), r * math.cos(a) + 0.7, r * math.sin(a) + 0.4, scale=m.rng.uniform(0.7, 1.3), sink=0.05)
    m.put('zzzz_fort_fire_pit', 6.5, 8.0, 0, solid=True)
    props(m, (('crate_01', 9.0, 8.6, 20), ('barrel_01', 9.6, 7.2, 0), ('firewood', 4.0, 11.0, 60), ('cart_01', -9.5, 14.0, 200), ('signpost_02', 0.4, 27.0, 60)))
    m.put('zzzz_log_fallen', 7.0, 11.0, 100, solid=True)
    woods(m, 14, 74, 60, 44, 620, 44)
    m.person('guard', -3.0, 34.0, 180, 'Torsten', '', 'archer_forester', 3)
    for k, (x, z) in enumerate(((5, 6), (8, 10), (4.5, 9.5), (-2, -5))):
        m.person('bandit', x, z, 200, '', '', ('viking_warrior', 'archer_forester', 'viking_warrior')[k % 3], 4)
    m.spawn, m.yaw = (-3.0, 40.0), 0.0
    finish(m)


def castle_village():
    road = [(0, 47, 0.0), (0, 58, 0.4), (4, 78, 2.0)]
    m = dressed('castle_village', 50, 96, 388, {}, (road,), hills=13, keep=37)
    m.env = {k: v for k, v in m.src.get('environment', {}).items() if k != 'present'}
    m.env.update({'skyPath': PURE % 'mud_road', 'physicalSky': False, 'fogDensity': 0.0008, 'fogStartDist': 30.0, 'primaryGroundTexture': 'forest_leaves_02'})
    m.keep.append([(0, 30), (0, 50), 9])
    m.put('zzzz_castle_keep', 0, -66, 0, height=26.0, solid=True, sink=0.02)
    m.keep.append((0, -66, 24))
    for cx, cz in ((-52, 14), (52, 6)):
        m.keep.append((cx, cz, 13))
        for a, b in (((cx - 10, cz - 8), (cx + 10, cz - 8)), ((cx + 10, cz - 8), (cx + 10, cz + 8)), ((cx + 10, cz + 8), (cx + 2, cz + 8)), ((cx - 2, cz + 8), (cx - 10, cz + 8)), ((cx - 10, cz + 8), (cx - 10, cz - 8))):
            m.put(M + 'fence_a', *a, yaw=0, to=list(b), solid=True, sink=0.05, above=-2.0)
        for row in range(9):
            for k in range(17):
                m.put(U + ('talldrygrass' if row % 3 else 'talldrygrass_spring'), cx - 8.6 + 1.05 * k + m.rng.uniform(-0.1, 0.1), cz - 6.6 + 1.6 * row,
                      height=m.rng.uniform(0.75, 1.0), sink=0.04, above=-2.0)
    props(m, (('cart_01', 6.0, 48.0, 30), ('signpost_02', 3.6, 57.0, 0), ('shelter_02', -44.0, 28.0, 100), ('firewood', -40.0, 25.0, 0)))
    m.put('horse_realistic', -42.0, 31.0, 140)
    woods(m, 52, 70, 80, 50, 640, 44)
    m.person('steward', 2.6, 33.0, 20, 'Reeve Asmund', 'reeve of the castle village. You settle quarrels over fences, pigs and brides', 'townsman_blacksmith', 3)
    for n, x, z, mod in (('Ingrid', -4, 26, 'peasant_woman'), ('Olof', 5, 20, 'townsman_blacksmith'), ('Kerstin', -6, 10, 'noblewoman'), ('Nils', 4, 6, 'monk')):
        m.person('villager', x, z, 0, n, '', mod, 9)
    m.person('guard', -2.5, 40.0, 0, 'Alrik', '', 'knight_templar', path=[(-2.5, 40), (-1.5, 22), (1, 4), (-1.5, 22)])
    m.person('guard', 2.5, 42.0, 0, 'Haakon', '', 'viking_warrior', 2)
    for x, z in ((60, 52), (64, 55), (58, 57)):
        m.person('bandit', x, z, 230)
    finish(m)


def banquet_table():
    road = [(-4, 4, 0.0), (-4, 20, 0.0), (0, 40, 0.8), (6, 68, 2.4)]
    m = dressed('banquet_table', 13, 72, 399, {'sunElevation': 0.2, 'sunAzimuth': 0.9, 'fogDensity': 0.002}, (road,), keep=12)
    props(m, (('well_01', 2.0, 6.5, 0), ('barrel_01', -8.6, 1.5, 0), ('barrel_01', -9.4, 0.6, 0), ('firewood', -9.6, -2.5, 90), ('cart_02', 4.8, 1.0, 40), ('bench_01', -7.0, 5.4, 180)))
    m.put('zzzz_fort_fire_pit', -1.0, 9.5, 0, solid=True)
    lamps(m, ((-6.2, 3.0), (-1.8, 3.0), (-6.2, 14.0)))
    for kind, x, z in (('house_01', 14, 12), ('house_05', -22, 10), ('house_03', 16, -10)):
        m.house(kind, x, z, (-4, 12))
    woods(m, 16, 60, 60, 40, 520, 30)
    m.person('steward', -4.0, 6.0, 0, 'Cook Berta', 'cook and hostess. Nobody leaves your table hungry', 'peasant_woman', 3)
    m.person('villager', 2.0, 10.0, 0, 'Knut', '', 'townsman_blacksmith', 7)
    m.person('villager', -10.0, 10.0, 0, 'Agnes', '', 'noblewoman', 7)
    m.person('guard', -1.0, 20.0, 0, 'Rolf', '', 'archer_forester', path=[(-1, 20), (2, 40), (-1, 20)])
    m.spawn, m.yaw = (-4.0, 17.0), 0.0
    finish(m)


# ---------------------------------------------------------------- the coast

def coast_ground(line, cliff, half, pads=(), roads=(), river=None):
    """The sea lies to the north (-z). line(x): z of the water's edge. cliff(x): 0 beach .. 1 cliff."""
    def ground(x, z):
        wander = 8.0 * (fbm(x / 19, z / 19, 51, 4) - 0.5)
        crag = fbm(x / 13, z / 13, 5, 6, ridged=True)
        d = line(x) - z          # metres out to sea
        c = cliff(x + 0.7 * wander)
        h = 1.7 + 4.2 * np.maximum(fbm(x / 34, z / 34, 71, 4) - 0.36, 0) * smooth(-14, -40, d) + 0.35 * fbm(x / 7, z / 7, 72, 3)
        h += 1.5 * smooth(-13, -19, d) * smooth(-34, -22, d) * (1 - c) * (0.5 + fbm(x / 11, z / 11, 73, 3))  # dunes
        h += 11 * smooth(half * 0.62, half * 0.96, np.maximum(z, 0) + wander) * (0.55 + 0.9 * fbm(x / 30, z / 30, 3))
        h += c * 8.5 * smooth(-52, -20, d) * (0.75 + 0.5 * fbm(x / 22, z / 22, 74, 3))
        for cx, cz, r, top, soft in pads:
            h = h + (top + 0.12 * fbm(x / 7, z / 7, 61, 2) - h) * smooth(r + soft, r, np.hypot(x - cx, z - cz) + 0.2 * wander)
        for road in roads:
            q, way = polyline(x, z, road)
            h = h + (way + 0.1 * fbm(x / 3, z / 3, 21, 2) - h) * smooth(5.5, 1.8, q + 0.2 * wander)
        beach = np.where(d < 0, -d * 0.095, -d * 0.11)
        flat = h + (np.maximum(beach, -7.0) - h) * smooth(-17, -5, d + 0.35 * wander)
        drop = h + (np.maximum(-1.2 - 0.14 * np.maximum(d, 0), -7.0) - h) * smooth(-5.0, 1.5, d + 6 * (crag - 0.5))
        h = flat + (drop - flat) * c
        if river:
            q, w = polyline(x + 4 * (fbm(x / 15, z / 15, 41, 3) - 0.5), z + 4 * (fbm(x / 15, z / 15, 43, 3) - 0.5), river)
            h = h + (0.35 - h) * (1 - smooth(0.5, 6.5, q - w))
            h = h + (-0.9 - h) * smooth(0.6, -1.0, q - w)
        return np.clip(h, -7.5, 39)
    return ground


def shore_things(m, line, cliff, span, rocks, cliffs):
    for k in range(cliffs):
        x = m.rng.uniform(*span)
        if cliff(np.float64(x)) < 0.6:
            continue
        z = float(line(np.float64(x))) + m.rng.uniform(-0.5, 3.5)
        _, _, sx, sz = m.at(x, z)
        m.put(m.rng.choice(CLIFF[:2] if k % 3 else CLIFF), x, z, math.degrees(math.atan2(-sx, -sz)) + m.rng.uniform(-18, 18), height=m.rng.uniform(6.5, 11), sink=0.34, above=-8.0)
    for _ in range(rocks):
        x = m.rng.uniform(*span)
        c = float(cliff(np.float64(x)))
        z = float(line(np.float64(x))) - (m.rng.uniform(-1, 12) if c > 0.5 else m.rng.gauss(2.0, 5.0))
        if any(isinstance(k, tuple) and math.hypot(x - k[0], z - k[1]) < k[2] for k in m.keep):
            continue
        m.put(m.rng.choice(COAST_ROCK), x, z, height=m.rng.uniform(0.7, 3.0 if c > 0.5 else 1.5), sink=0.3, above=-7.0)
    for _ in range(int((span[1] - span[0]) * 0.42)):
        x = m.rng.uniform(*span)
        if cliff(np.float64(x)) > 0.4:
            continue
        z = float(line(np.float64(x))) + m.rng.uniform(3.5, 13)
        m.put(m.rng.choice(['zz_dry_branches_medium_01', M + 'pebbles', 'zz_sand_rocks_small_01', 'zzzz_root_cluster_01', M + 'pebbles', 'zz_bark_debris_01', 'zzzz_single_root']), x, z, sink=0.12, above=0.1)
    for _ in range(int((span[1] - span[0]) * 2.0)):  # dune grass
        x = m.rng.uniform(*span)
        z = float(line(np.float64(x))) + 14 + abs(m.rng.gauss(0, 7))
        if m.free(x, z, 0, low=0.9):
            m.put(m.rng.choice([U + 'talldrygrass', U + 'talldrygrass_spring', U + 'grass_gold', U + 'talldrygrass']), x, z, scale=m.rng.uniform(0.8, 1.3), sink=0.05)
    for x in np.arange(span[0] + 10, span[1] - 10, 27):
        if cliff(np.float64(x)) < 0.4:
            m.put(m.rng.choice(['zzzz_log_fallen', 'zzzz_log_mossy']), float(x), float(line(np.float64(x))) + 9, m.rng.uniform(-20, 20), sink=0.12)
    step = 15
    for x in range(int(span[0]), int(span[1]) + step, step):
        if cliff(np.float64(x)) < 0.7:
            m.ops.append({'type': 'paintLayer', 'center': [x, 0.0, round(float(line(np.float64(x))) - 3, 1)], 'radius': 24.0,
                          'bmin': [0, 0, 0], 'bmax': [0, 0, 0], 'layer': 2, 'strength': 4.0})


def far_sea(half):
    return open_sea(half, False)


def pier_shore():
    """A cove with a real beach, a fishing hamlet, two piers and the open sea."""
    def line(x):
        x = np.asarray(x, float)
        return -6 + 16 * smooth(24, 80, np.abs(x)) * -1 + 3.0 * np.sin(x / 13.0) + 5 * (fbm(x / 17, x * 0 + 2.3, 12, 3) - 0.5)

    def cliff(x):
        return smooth(46, 66, np.abs(np.asarray(x, float) - 6))
    road = [(6, 24, 1.8), (2, 38, 2.0), (10, 56, 2.8), (16, 92, 5.0)]
    m = Map(96, 385, coast_ground(line, cliff, 96, ((4, 20, 16, 1.9, 10),), (road,)), 411)
    m.name = 'pier_shore'
    m.env = {'skyPath': 'assets_src/skies/secluded_beach_4k.hdr', 'physicalSky': False, 'fogDensity': 0.0006, 'fogStartDist': 40.0, 'shoreTexture': 'sand_01',
             'primaryGroundTexture': 'forrest_ground_01'}
    edge = float(line(np.float64(0.4)))
    m.keep.append((0.4, edge - 6, 9))
    m.keep.append((4, 20, 17))
    m.keep.append([(p[0], p[1]) for p in road] + [5.5])
    m.paint([(p[0], p[1]) for p in road], 3.0, 3, 1.4, every=4.0)
    m.put('zzzz_modular_wooden_pier', 0.4, edge + 6.5, 0, to=[0.4, edge - 30.0], solid=True, middle=0.80)
    m.put('zzzz_modular_wooden_pier', 19.0, float(line(np.float64(19.0))) + 5.0, 0, to=[19.0, float(line(np.float64(19.0))) - 9.0], solid=True, middle=0.80)
    for kind, x, z in (('house_01', -13, 22), ('house_05', 3, 33), ('house_03', 20, 28), ('house_08', -11, 36)):
        m.house(kind, x, z, (3, 14))
    m.put(M + 'shelter_01', 10.5, 9.5, 180, solid=True, sink=0.02)
    m.put(M + 'shelter_02', -9.5, 9.0, 180, solid=True, sink=0.02)
    props(m, (('well_01', 3.0, 21.0, 0), ('cart_01', 12.5, 17.5, 60), ('bench_01', -3.6, 8.2, 180), ('bench_01', 5.4, 8.6, 180), ('table_01', -4.4, 17.0, 20),
              ('firewood', -6.0, 26.5, 80), ('signpost_02', 5.6, 38.0, 0), ('bucket_01', 4.4, 21.6, 0)))
    for k in range(18):
        m.put(m.rng.choice([M + 'barrel_01', M + 'crate_01', 'wine_barrel_01', M + 'crate_01']), m.rng.choice((-5.0, 4.6, 15.0)) + m.rng.uniform(-1.6, 1.6), m.rng.uniform(3.5, 7.0), solid=True)
    m.put('treasure_chest', -2.4, 6.0, 20, solid=True)
    m.put('zzzz_fort_fire_pit', -1.0, 12.5, 0, solid=True)
    lamps(m, ((-1.8, 4.0), (2.6, 4.0), (-7.0, 15.0), (9.0, 14.0), (2.0, 27.0)))
    shore_things(m, line, cliff, (-90, 90), 130, 44)
    m.grove(46, 5.2, LEAFY + ['zz_fir_tree_01'], (-90, 90, 16, 60), 0.8, 1.2, glade=0.36)
    m.grove(90, 5.0, GIANT + MIDDLE, (-92, 92, 44, 92), 0.8, 1.2, glade=0.30)
    m.crags(34, (-92, 92, -10, 90), slope=0.6)
    m.cover(520, MEADOW + FLOWERS + SHRUBS, (-88, 88, 10, 66), 0.8, 1.3)
    m.cover(200, FERN + SEEDLING, (-88, 88, 48, 90), 0.8, 1.4)
    for x, z in ((-3, 14), (-2, 15), (6, 16), (7.5, 15)):
        m.put('chicken', x, z)
    m.person('steward', 2.8, 9.0, 180, 'Mother Hedda', 'harbour mistress. Blunt and funny. You know tides, ships, fish and prices', 'peasant_woman', 2)
    m.person('villager', -6.0, 14.0, 0, 'Nils', '', 'townsman_blacksmith', 8)
    m.person('villager', 11.0, 20.0, 0, 'Kerstin', '', 'peasant_woman', 8)
    m.person('villager', 18.0, 10.0, 180, 'Old Tor', '', 'townsman_blacksmith', 3)
    m.person('guard', 6.0, 26.0, 0, 'Haakon', '', 'viking_warrior', path=[(6, 25), (2, 38), (9, 54), (2, 38)])
    for x, z in ((-46, 26), (-49, 28), (-44, 30)):
        m.person('bandit', x, z, 90)
    m.water(0.0, None, far_sea(96))
    m.spawn, m.yaw = (0.4, 15.0), 0.0
    finish(m, -8.0)


def coastline():
    """A long stretch of coast to walk: beach, river mouth, headlands, watchtower, camp."""
    def line(x):
        x = np.asarray(x, float)
        return -34 + 17 * np.sin(x / 31.0 + 0.9) + 14 * (fbm(x / 24, x * 0 + 7.7, 12, 3) - 0.5) - 13 * smooth(46, 80, x) * smooth(118, 92, x)

    def cliff(x):
        x = np.asarray(x, float)
        return np.maximum(smooth(38, 56, x) * smooth(136, 122, x), smooth(-88, -104, x))
    river = [(-10, 126, 3.4), (-18, 90, 3.6), (-8, 56, 4.0), (-24, 22, 4.6), (-18, -8, 5.6), (-22, -44, 8.0)]
    road = [(-124, 30, 3.4), (-84, 22, 2.6), (-46, 14, 2.0), (-27.5, 10, 1.2), (-10, 10, 1.8), (20, 6, 3.0), (48, 0, 7.0), (78, -10, 9.8), (112, 16, 8.0)]
    m = Map(128, 513, coast_ground(line, cliff, 128, ((-62, 8, 13, 2.1, 9), (82, -14, 9, 10.0, 12)), (road,), river), 422)
    m.name = 'coastline'
    m.env = {'fogDensity': 0.0009, 'fogStartDist': 40.0, 'shoreTexture': 'sand_01', 'sunElevation': 0.5, 'sunAzimuth': 2.6, 'cloudCoverage': 0.42}
    m.keep += [(-62, 8, 14), (82, -14, 9), (-19, 10, 8), [(p[0], p[1]) for p in road] + [3.2], [(p[0], p[1]) for p in river] + [6.5]]
    m.paint([(p[0], p[1]) for p in road], 3.2, 3, 1.4, every=4.5)
    m.put('zzzz_modular_wooden_pier', -28.0, 10.0, 0, to=[-10.5, 10.0], solid=True, middle=1.1)
    # Fishing camp on the beach.
    bz = float(line(np.float64(-62)))
    m.put('zzzz_modular_wooden_pier', -62, bz + 5.5, 0, to=[-62, bz - 20], solid=True, middle=0.8)
    m.keep.append((-62, bz - 4, 8))
    for kind, x, z in (('house_05', -72, 15), ('house_01', -54, 17)):
        m.house(kind, x, z, (-62, 4))
    m.put(M + 'shelter_01', -70.5, 1.0, 170, solid=True, sink=0.02)
    props(m, (('well_02', -61, 9, 0), ('cart_01', -53, 5, 100), ('barrel_01', -66, 0, 0), ('barrel_01', -65, -0.8, 0), ('crate_01', -58.6, -0.6, 20), ('crate_01', -57.4, 0.4, 0),
              ('bench_01', -62.0, 0.6, 180), ('signpost_02', -43.5, 10.5, 90), ('firewood', -66.5, 10, 0)))
    m.put('zzzz_fort_fire_pit', -62.6, 3.8, 0, solid=True)
    lamps(m, ((-64.5, -1.5), (-59.5, -1.5), (-56, 11)))
    # The watchtower on the headland, half given up.
    m.put('zzzz_fort_tower_round', 84, -16, 0, height=15.0, solid=True, sink=0.02)
    m.put('zzzz_fort_wall_03', 76, -19, 20, solid=True, sink=0.1)
    m.put('zzzz_fort_wall_04', 90, -10, 110, solid=True, sink=0.1)
    m.put('stone_fire_pit', 78, -13, 0, solid=True)
    props(m, (('crate_01', 80, -9.5, 0), ('barrel_01', 81.2, -9.0, 0), ('firewood', 75.5, -10.5, 40)))
    m.put('cannon_01', 82, -22, 180, solid=True)
    m.put('treasure_chest', 87.5, -12.5, 200, solid=True)
    shore_things(m, line, cliff, (-124, 124), 190, 70)
    for x, z, s in ((66, -72, 9), (74, -80, 7), (96, -84, 10), (58, -66, 5), (-110, -62, 8), (-118, -70, 6)):  # stacks standing in the sea
        m.put(m.rng.choice(CLIFF[:2]), x, z, height=float(s) + 6, sink=0.3, above=-9.0)
    for _ in range(150):
        k = m.rng.uniform(0, len(river) - 1.01)
        a, b, t = river[int(k)], river[int(k) + 1], k % 1
        x, z, w = (a[i] + t * (b[i] - a[i]) for i in range(3))
        x += m.rng.choice((-1, 1)) * (w + m.rng.gauss(0.2, 1.2))
        if math.hypot(x + 19, z - 10) > 6:
            m.put(m.rng.choice([M + 'pebbles'] * 3 + ROCK), x, z, sink=0.2, above=-1.6, **({} if m.rng.random() < 0.5 else {'height': m.rng.uniform(0.25, 0.9)}))
    m.grove(70, 5.4, LEAFY + ['zz_fir_tree_01'], (-124, 124, -8, 70), 0.8, 1.2, glade=0.40)
    m.grove(170, 5.2, GIANT + MIDDLE, (-124, 124, 48, 124), 0.8, 1.25, glade=0.30, slope=1.2)
    m.grove(40, 3.0, YOUNG, (-124, 124, 20, 120), 0.7, 1.2, glade=0.34)
    m.crags(60, (-124, 124, -40, 122), slope=0.6)
    m.cover(900, MEADOW + FLOWERS + SHRUBS, (-122, 122, -14, 80), 0.8, 1.35)
    m.cover(320, FERN + SEEDLING, (-122, 122, 50, 120), 0.8, 1.4)
    for x, z in ((30, 40), (33, 42), (36, 39)):
        m.put('deer_female', x, z)
    m.person('steward', -60.0, 1.5, 180, 'Skipper Arvid', 'fisherman who runs the landing place. Superstitious, generous, talks about the weather first', 'viking_warrior', 2)
    m.person('villager', -64, 7, 0, 'Signe', '', 'peasant_woman', 8)
    m.person('villager', -56, 7, 0, 'Peder', '', 'townsman_blacksmith', 8)
    m.person('guard', -46, 13, 90, 'Alrik', '', 'knight_templar', path=[(-46, 13), (-30, 11), (-46, 13), (-84, 22)])
    for k, (x, z) in enumerate(((79, -10), (76, -14), (82, -11), (60, -4))):
        m.person('bandit', x, z, 250, '', '', ('viking_warrior', 'archer_forester', 'viking_warrior')[k % 3], 4)
    m.water(0.0, None, far_sea(128))
    m.spawn, m.yaw = (-46.0, 12.0), -1.0
    finish(m, -8.0)
    register('coastline', 'Coastline', after='pier_shore')


MAPS = {f.__name__: f for f in (keep_courtyard, great_hall, gothic_library, gothic_cathedral, banquet_table, village_ruins, pier_shore, coastline, palace, dungeon, castle_village)}

if __name__ == '__main__':
    for wanted in sys.argv[1:] or MAPS:
        MAPS[wanted]()
