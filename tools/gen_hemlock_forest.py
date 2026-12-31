"""Build the Hemlock Forest scene: one large walkable forest with four composed places and a village.

  python tools/gen_hemlock_forest.py            the project's own models
  python tools/gen_hemlock_forest.py --built-in the simple models in packs/zzzzzzzz_builtin_*

  1 calm river   ferns and flowers on the near bank, hemlocks and mossy stones across
  2 rock face    a granite mountain with a cave, dead trunks and a needle path up to it
  3 log bridge   a hazy path between two knolls with a fallen trunk resting across
  4 the falls    a stream over gravel, roots and logs, a waterfall at its head
  village        houses round a well, a field, a stable, animals, a pier on the river

Writes projects/templates/hemlock_forest_height.png (16 bit) and hemlock_forest.scene.json.
Models are named, not measured: the engine reads their size when the scene loads and skips
any that are not installed.
"""
import json
import math
import os
import random
import struct
import sys
import zlib

import numpy as np

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, 'projects', 'templates')
HALF = 112.0               # 14 chunks of 16 m
LOW, HIGH = -8.0, 40.0     # height range stored in the image
RES = 897                  # one sample every 0.25 m

# The stream: x, z, half width. It leaves the pool under the falls and widens into the river.
STREAM = [(6, -43, 5.0), (4, -36, 3.2), (-2, -27, 2.6), (-3, -19, 2.8), (3, -9, 3.0), (3.5, -1, 3.1),
          (-1, 7, 3.6), (-6, 17, 3.4), (-7, 28, 3.6), (-1, 39, 4.6), (12, 47, 6.5), (30, 52, 7.5), (52, 55, 8.0),
          (80, 56, 8.0), (96, 58, 6.0)]
PATH_CAVE = [(50, 34), (51, 22), (55, 10), (59, -2), (62, -13), (64, -22), (65, -30)]
PATH_LOG = [(-52, 48), (-52, 36), (-50, 24), (-47, 12), (-46, 2), (-48, -8), (-53, -20), (-60, -34), (-66, -50)]
PATH_LINK = [(-52, 40), (-34, 36), (-16, 33)]
PATH_EAST = [(50, 34), (38, 37), (24, 38), (12, 34)]
PATH_VILLAGE = [(50, 34), (62, 32), (79, 29), (80, 44)]
PATHS = (PATH_CAVE, PATH_LOG, PATH_LINK, PATH_EAST, PATH_VILLAGE)
VILLAGE = (79.0, 29.0)
FIELD = (67.0, 11.0)
CAVE = (65.0, -33.0)
FALLS = (6.0, -48.0)


def noise(x, z, seed):
    """Smooth value noise, 0..1."""
    xi, zi = np.floor(x), np.floor(z)
    fx, fz = x - xi, z - zi
    fx, fz = fx * fx * (3 - 2 * fx), fz * fz * (3 - 2 * fz)

    def h(a, b):
        v = np.sin(a * 127.1 + b * 311.7 + seed * 74.7) * 43758.5453
        return v - np.floor(v)
    return (h(xi, zi) * (1 - fx) + h(xi + 1, zi) * fx) * (1 - fz) + \
        (h(xi, zi + 1) * (1 - fx) + h(xi + 1, zi + 1) * fx) * fz


def fbm(x, z, seed, octaves=5, ridged=False):
    total, amp, norm = 0.0, 1.0, 0.0
    for k in range(octaves):
        # Every octave turned, so the lattice never lines up.
        c, s = math.cos(0.7 + 1.9 * k), math.sin(0.7 + 1.9 * k)
        n = noise((x * c - z * s) * 2 ** k, (x * s + z * c) * 2 ** k, seed + k * 13)
        total = total + amp * ((1 - np.abs(2 * n - 1)) if ridged else n)
        norm += amp
        amp *= 0.5
    return total / norm


def smooth(a, b, x):
    t = np.clip((x - a) / (b - a), 0, 1)
    return t * t * (3 - 2 * t)


def polyline(x, z, points):
    """Distance to a line and the interpolated third value of its points."""
    best = np.full(np.shape(x), 1e9)
    value = np.zeros(np.shape(x))
    for a, b in zip(points, points[1:]):
        dx, dz = b[0] - a[0], b[1] - a[1]
        t = np.clip(((x - a[0]) * dx + (z - a[1]) * dz) / (dx * dx + dz * dz), 0, 1)
        d = np.hypot(x - a[0] - t * dx, z - a[1] - t * dz)
        near = d < best
        best = np.where(near, d, best)
        if len(a) > 2:
            value = np.where(near, a[2] + t * (b[2] - a[2]), value)
    return best, value


def river(x, z):
    """Distance outside the water's edge (negative inside) and depth into the channel, 0..1."""
    wx = x + 5.0 * (fbm(x / 15, z / 15, 41, 3) - 0.5) + 1.3 * (fbm(x / 4, z / 4, 42, 2) - 0.5)
    wz = z + 5.0 * (fbm(x / 15, z / 15, 43, 3) - 0.5) + 1.3 * (fbm(x / 4, z / 4, 44, 2) - 0.5)
    d, w = polyline(wx, wz, STREAM)
    w = w * (0.80 + 0.45 * fbm(x / 9, z / 9, 45, 2))
    return d - w, 1 - d / np.maximum(w, 0.1)


def terrain(x, z, hills=1.0):
    """Ground height. hills: 0..1, how much of the closing hills to keep (the open world opens two sides)."""
    x, z = np.asarray(x, float), np.asarray(z, float)
    wander = 9.0 * (fbm(x / 19, z / 19, 51, 4) - 0.5)
    h = 1.5 + 1.5 * fbm(x / 26, z / 26, 1) + 0.35 * fbm(x / 6, z / 6, 2, 3)
    # Hills close the horizon.
    edge = (np.abs(x) ** 5 + np.abs(z) ** 5) ** 0.2 + wander
    h += hills * 15 * smooth(70, 112, edge) * (0.55 + 0.9 * fbm(x / 34, z / 34, 3))
    crag = fbm(x / 13, z / 13, 5, 6, ridged=True)
    steps = fbm(x / 21 + 3, z / 21, 9, 4, ridged=True)

    # 2: the mountain. A broken wall facing the clearing, a summit behind it.
    d = np.hypot((x - 64) / 1.35, z + 66)
    wall = smooth(-24, -34, z + 5.5 * (crag - 0.5) + 0.0016 * (x - 64) ** 2) * smooth(50, 28, np.abs(x - 66) + wander)
    h += wall * (9.5 + 9 * steps) + 19 * smooth(33, 4, d) * (0.45 + 0.85 * crag)
    # 4: the cliff the water falls from.
    cliff = smooth(-44.5, -49.0, z + 2.2 * (crag - 0.5) + 0.012 * (x - 6) ** 2) * smooth(38, 14, np.abs(x - 4) + 1.6 * wander + 0.25 * np.maximum(-52 - z, 0))
    h += cliff * (12.5 + 3.5 * steps)
    # 3: two knolls with the trunk between them.
    for cx, cz, r, top in ((-59.5, 2, 10.5, 8.2), (-35.5, -1, 10.5, 8.6), (-31, 14, 7, 4.2), (-66, 18, 8, 4.0)):
        d = np.hypot(x - cx, (z - cz) * 0.86) + 3.2 * (crag - 0.5) + 0.7 * wander
        h += top * smooth(r, r * 0.42, d) * (0.72 + 0.5 * steps)
    # 1: a stony rise behind the far bank of the river.
    d = np.hypot((x - 26) / 1.5, z - 25) + 4 * (crag - 0.5) + 0.6 * wander
    h += 7.5 * smooth(15, 5, d) * (0.65 + 0.6 * steps)

    # The village and its field stand on level ground.
    for (cx, cz), r in ((VILLAGE, 25.0), (FIELD, 8.5)):
        d = np.hypot(x - cx, z - cz)
        h = h + (1.75 + 0.2 * fbm(x / 7, z / 7, 61, 2) - h) * smooth(r + 17, r - 2, d + 0.3 * wander)
    # Paths are worn in and level across.
    for path in PATHS:
        d, _ = polyline(x, z, path)
        along = 1.6 + 0.0 * d
        if path is PATH_LOG:
            along = 1.7 + 2.6 * smooth(26, -4, z) + 2.0 * smooth(-10, -50, z)
        h = h + (along + 0.18 * fbm(x / 3, z / 3, 21, 2) - h) * smooth(5.2, 1.3, d + 0.25 * wander)

    # The water: banks slope down to gravel, the bed lies below 0.
    out, deep = river(x, z)
    bank = 0.32 + 0.35 * fbm(x / 5, z / 5, 31, 3)
    not_cliff = 1 - cliff * smooth(-46.0, -47.5, z)
    reach = 5.5 + wander * 0.4  # some banks are steep, some run out flat
    h = h + (bank - h) * (1 - smooth(0.8, reach, out)) * not_cliff
    bed = -0.35 - 0.95 * smooth(0.0, 0.75, deep) + 0.25 * fbm(x / 2.2, z / 2.2, 33, 3)
    h = h + (bed - h) * smooth(0.6, -0.9, out) * not_cliff
    # The brook on top of the cliff cuts a notch for the falls.
    notch = smooth(3.4, 1.6, np.abs(x - FALLS[0])) * smooth(-46.5, -48.0, z)
    h -= 1.4 * notch
    return h


def write_png16(path, values):
    rows = values.astype('>u2').tobytes()
    width = values.shape[1] * 2
    raw = b''.join(b'\0' + rows[i * width:(i + 1) * width] for i in range(values.shape[0]))

    def chunk(kind, data):
        return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))
    with open(path, 'wb') as f:
        f.write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', values.shape[1], values.shape[0], 16, 0, 0, 0, 0))
                + chunk(b'IDAT', zlib.compress(raw, 9)) + chunk(b'IEND', b''))


def main():
    axis = np.linspace(-HALF, HALF, RES)
    gx, gz = np.meshgrid(axis, axis)
    grid = terrain(gx, gz)
    # Loose material settles; rock keeps its edges.
    write_png16(os.path.join(OUT, 'hemlock_forest_height.png'),
                np.clip((grid - LOW) / (HIGH - LOW) * 65535, 0, 65535))
    step = axis[1] - axis[0]

    def at(x, z):
        i = min(max(int(round((x + HALF) / step)), 1), RES - 2)
        k = min(max(int(round((z + HALF) / step)), 1), RES - 2)
        sx = (grid[k, i + 1] - grid[k, i - 1]) / (2 * step)
        sz = (grid[k + 1, i] - grid[k - 1, i]) / (2 * step)
        return grid[k, i], math.hypot(sx, sz), sx, sz

    def water(x, z):
        return float(river(np.float64(x), np.float64(z))[0])

    def to_path(x, z):
        return min(float(polyline(np.float64(x), np.float64(z), p)[0]) for p in PATHS)

    rng = random.Random(4711)
    items = []

    def put(asset, x, z, yaw=None, **more):
        e = {'asset': asset, 'at': [round(x, 2), round(z, 2)], 'yaw': round(rng.uniform(0, 360) if yaw is None else yaw, 1),
             'solid': False}
        e.update({k: (round(v, 3) if isinstance(v, float) else v) for k, v in more.items()})
        items.append(e)

    U = 'zzzz_ue_sm_'
    GIANT = [U + 'hemlock_forest_' + s for s in ('1a', '2a', '3a')]
    MIDDLE = [U + 'hemlock_field_' + s for s in ('1a', '1b', '2a')]
    YOUNG = [U + 'hemlock_sapling_' + s for s in ('1a', '1b', '2a')]
    SEEDLING = [U + 'hemlock_seedling_1a', U + 'hemlock_seedling_1b']
    ROCK = [U + 'rock_0%d' % k for k in range(1, 8)]
    FERN = [U + 'fern_1a_lush'] * 4 + [U + 'fern_1a'] * 2 + [U + 'fern_1a_gold']
    LOW_PLANTS = [U + n for n in ('plantcover_01_lush', 'clovers', 'clovers_spring', 'nettle_lush', 'grass_lush',
                                  'eldenplant_02_lush', 'vibirnum', 'grass',
                                  'plantcover_01', 'nettle', 'eldenplant_01', 'fern_1a_cluster1', 'fern_1a_cluster1_lush')] + [
                      'zzzz_mh_bush_01', 'zz_celandine_01', 'zz_grass_medium_01']
    FLOWERS = [U + n for n in ('violetdead', 'dandelion', 'poppy', 'vibirnum_gold', 'eldenplant_02_gold', 'grass_gold', 'talldrygrass_spring', 'talldrygrass')]
    CLIFF = ['zz_namaqualand_cliff_01', 'zz_namaqualand_cliff_02', 'zz_namaqualand_boulder_02']

    # ---- views stay open: (eye, target, half angle)
    views = [((27.0, 64.5), (4.0, 38.0), 0.40), ((51.0, 14.0), (63.0, -40.0), 0.42),
             ((-52.5, 33.0), (-47.0, -10.0), 0.17), ((-9.0, 17.5), (5.0, -46.0), 0.13)]

    def in_view(x, z):
        for (ex, ez), (tx, tz), half in views:
            d = math.hypot(x - ex, z - ez)
            if d < 4.5:
                return True
            a = math.atan2(z - ez, x - ex) - math.atan2(tz - ez, tx - ex)
            a = abs((a + math.pi) % (2 * math.pi) - math.pi)
            if a < half and d < 0.72 * math.hypot(tx - ex, tz - ez):
                return True
        return False

    def settled(x, z, village=25.0, field=8.0):
        return math.hypot(x - VILLAGE[0], z - VILLAGE[1]) < village or math.hypot(x - FIELD[0], z - FIELD[1]) < field

    # ---- the village: first, so nothing takes its room
    M = 'zzzz_mh_'
    DOORS = {'house_01': [('door_l', (-2.0, -3.85, 6.0), 0)], 'house_03': [('02_door_l', (-3.02, -5.37, 6.65), 0)],
             'house_05': [('door_l', (0.0, -3.51, 5.36), 0)],
             'house_08': [('02_door_l', (1.99, -5.55, -7.36), 180), ('03_door_l', (-2.01, -5.55, 6.64), 0)]}

    def village(asset, deg, r, turn=0.0, **more):
        a = math.radians(deg)
        x, z = VILLAGE[0] + r * math.cos(a), VILLAGE[1] + r * math.sin(a)
        put(M + asset, x, z, math.degrees(math.atan2(-math.cos(a), -math.sin(a))) + turn, **dict({'solid': True}, **more))
        return x, z
    for house, deg, r in (('house_05', -112, 17.5), ('house_01', -66, 17.5), ('house_03', -22, 18.0), ('house_08', -155, 18.5),
                          ('house_01', 26, 18.0), ('house_05', 62, 17.0)):
        x, z = village(house, deg, r, rng.uniform(-7, 7), scale=0.82, sink=0.01)
        items[-1]['parts'] = [{'asset': M + d, 'offset': list(o), 'yaw': yaw} for d, o, yaw in DOORS[house]]
        for _ in range(9):
            a, q = rng.uniform(0, 2 * math.pi), rng.uniform(6.0, 8.5)
            put(M + 'grass_0%d' % rng.randint(1, 3), x + q * math.cos(a), z + q * math.sin(a), scale=rng.uniform(0.8, 1.2))
    village('shelter_02', 128, 16.0, sink=0.02)       # the stable
    village('shelter_01', 152, 15.0, sink=0.02)
    put('horse_realistic', 72.6, 37.2, 150)
    put(M + 'well_01', 79.0, 25.6, solid=True)
    for asset, x, z, yaw in (('cart_01', 73.6, 25.2, 35), ('cart_02', 85.4, 36.6, 200), ('table_01', 83.4, 24.4, 80),
                             ('bench_01', 85.2, 24.0, 85), ('barrel_01', 75.4, 20.6, 0), ('barrel_01', 76.3, 20.2, 40),
                             ('barrel_01', 88.6, 30.8, 10), ('crate_01', 74.2, 21.6, 15), ('crate_01', 88.4, 32.4, 50),
                             ('crate_01', 82.4, 42.6, 20), ('firewood', 88.0, 21.4, 60), ('firewood', 70.0, 22.6, 100),
                             ('bucket_01', 80.6, 26.2, 0), ('bucket_01', 71.4, 38.8, 0), ('signpost_02', 58.6, 34.6, 90),
                             ('trunk', 87.0, 20.0, 30), ('lamppost_01', 65.6, 34.0, 0), ('lamppost_01', 74.6, 32.6, 0),
                             ('lamppost_01', 82.6, 33.0, 0), ('lamppost_01', 77.6, 42.4, 0)):
        put(M + asset, x, z, yaw, solid=True)
    put('zzzz_fort_fire_pit', 75.8, 29.0, 0, solid=True, above=0.0)
    put('zzzz_modular_wooden_pier', 80.0, 48.5, 0, above=-3.0, lift=0.35, sink=0.0)
    for a, b in (((60.5, 5.5), (73.5, 5.5)), ((73.5, 5.5), (73.5, 16.5)), ((60.5, 16.5), (60.5, 5.5)), ((66.5, 16.5), (73.5, 16.5))):
        put(M + 'fence_a', *a, yaw=0, to=list(b), solid=True, sink=0.05)
    put(M + 'fence_entrance', 63.6, 16.5, 0, solid=True, sink=0.05)
    put(M + 'stonefence_01', 60.0, 30.2, yaw=0, to=[52.5, 30.8], solid=True, sink=0.12)
    for row in range(7):
        for k in range(13):
            put(U + ('talldrygrass' if row % 3 else 'talldrygrass_spring'), 62.2 + 0.8 * k + rng.uniform(-0.12, 0.12),
                6.8 + 1.4 * row + rng.uniform(-0.1, 0.1), height=rng.uniform(0.75, 1.0), sink=0.04)
    for asset, x, z in (('chicken', 83.8, 28.2), ('chicken', 84.9, 29.4), ('chicken', 82.9, 30.6), ('chicken', 70.4, 27.6),
                        ('chicken', 71.3, 28.6), ('deer_female', -22.0, -6.0), ('deer_female', -24.5, -4.0), ('deer_male', -20.0, -9.5),
                        ('deer_female', 32.0, -4.0)):
        put(asset, x, z)
    put(M + 'tree_01', 92.0, 12.0, scale=1.1)
    put(M + 'tree_03', 97.5, 38.0)

    # ---- trees
    trees = []

    def free(x, z, gap, bank=1.4, path=2.4, slope=1.1):
        h, s, _, _ = at(x, z)
        return (s < slope and h > 0.35 and water(x, z) > bank and to_path(x, z) > path and not in_view(x, z)
                and math.hypot(x - CAVE[0], z - CAVE[1] - 5) > 9 and not settled(x, z)
                and all((x - a) ** 2 + (z - b) ** 2 > gap * gap for a, b in trees))

    def grove(count, gap, kinds, box, lo, hi, **limits):
        made = 0
        for _ in range(count * 40):
            if made == count:
                break
            x, z = rng.uniform(box[0], box[1]), rng.uniform(box[2], box[3])
            glade = float(fbm(np.float64(x / 24), np.float64(z / 24), 77, 3))
            if glade < rng.uniform(0.30, 0.52) or not free(x, z, gap, **limits):
                continue
            trees.append((x, z))
            put(rng.choice(kinds), x, z, scale=rng.uniform(lo, hi), sink=0.012, pitch=rng.uniform(-2.0, 2.0))
            made += 1

    # Framing trunks, placed by eye for each view.
    for kind, x, z, sc in ((GIANT[1], -14.2, 11.5, 1.1), (GIANT[0], 9.8, 2.6, 1.0), (GIANT[2], -10.6, 1.0, 1.05),
                           (GIANT[0], 13.4, -8.5, 1.0), (GIANT[1], -12.0, -14.5, 1.0), (GIANT[2], 14.0, -24.0, 1.0),
                           (GIANT[1], -57.6, 27.0, 1.15), (GIANT[0], -47.6, 21.5, 0.95), (GIANT[2], -55.0, 17.5, 0.95),
                           (GIANT[0], -44.2, 26.0, 1.05), (GIANT[1], -56.4, 12.0, 0.9), (GIANT[2], -41.6, 18.0, 1.0),
                           (GIANT[1], 43.6, 9.4, 1.05), (GIANT[0], 70.4, 6.5, 1.0), (GIANT[2], 40.0, 0.5, 1.0),
                           (MIDDLE[0], 74.2, -4.0, 1.0), (MIDDLE[2], 46.4, -10.6, 0.95), (MIDDLE[1], 78.0, -14.0, 1.05),
                           (GIANT[2], 17.0, 63.5, 1.05), (GIANT[0], 11.0, 36.8, 1.0), (GIANT[1], 18.6, 40.4, 1.0),
                           (GIANT[2], 27.4, 41.8, 0.95), (GIANT[0], 5.0, 33.5, 1.0), (MIDDLE[2], 14.6, 39.6, 0.8),
                           (GIANT[1], 36.2, 41.6, 1.0), (YOUNG[2], 22.6, 43.4, 0.9)):
        trees.append((x, z))
        put(kind, x, z, scale=sc, sink=0.012)
    everywhere = (-108, 108, -108, 108)
    grove(250, 5.6, GIANT, everywhere, 0.85, 1.25)
    grove(190, 4.2, MIDDLE, everywhere, 0.75, 1.2)
    grove(150, 2.6, YOUNG, everywhere, 0.7, 1.25, path=1.9)
    # Trees that found a hold on the ledges of the mountain.
    grove(46, 4.0, MIDDLE + YOUNG[1:], (26, 104, -96, -34), 0.45, 0.85, slope=1.7)

    # ---- rock: real stone over the terrain wherever it is steep
    laid = []
    for _ in range(9000):
        if len(laid) >= 210:
            break
        x, z = rng.uniform(-100, 108), rng.uniform(-104, 60)
        h, s, sx, sz = at(x, z)
        if s < 1.05 or h < 1.0 or math.hypot(x - CAVE[0], z - CAVE[1]) < 6.0 or to_path(x, z) < 2.6 or settled(x, z, 27, 9):
            continue
        if abs(x - FALLS[0]) < 3.6 and z < -44:
            continue
        size = rng.uniform(1.6, 3.4) * (1.5 if h > 9 else 1.0)
        if any((x - a) ** 2 + (z - b) ** 2 < (0.62 * (size + c)) ** 2 for a, b, c in laid):
            continue
        laid.append((x, z, size))
        downhill = math.degrees(math.atan2(-sx, -sz))
        put(rng.choice(ROCK), x, z, downhill + rng.uniform(-35, 35), height=size, sink=0.36, pitch=rng.uniform(-14, 14))
    # Large slabs give the mountain and the falls their silhouette.
    for x, z, size in ((49, -31, 9), (56, -34, 11), (74, -34, 11), (83, -31, 9), (91, -34, 8), (58, -45, 12), (70, -48, 13),
                       (64, -60, 13), (52, -54, 10), (79, -52, 11), (-6, -48, 9), (15.5, -48, 9), (23, -47, 7),
                       (-60, 0, 6), (-35, -2, 6.5)):
        _, _, sx, sz = at(x, z)
        put(rng.choice(CLIFF), x, z, math.degrees(math.atan2(-sx, -sz)) + rng.uniform(-20, 20), height=float(size), sink=0.45)

    # 1: the group of mossy boulders where the river turns.
    for x, z, size in ((39.5, 44.2, 3.4), (42.6, 43.2, 2.6), (41.6, 46.4, 1.7), (45.0, 45.2, 1.9), (38.0, 46.6, 1.1), (36.6, 45.0, 0.8)):
        put(rng.choice(ROCK), x, z, height=size, sink=0.24, above=-1.5)

    # ---- stream: stones in the water, gravel on the banks, wood that the floods left
    for _ in range(1500):
        k = rng.uniform(0, len(STREAM) - 1.001)
        a, b, t = STREAM[int(k)], STREAM[int(k) + 1], k % 1
        x, z, w = (a[i] + t * (b[i] - a[i]) for i in range(3))
        ang, r = rng.uniform(0, 2 * math.pi), rng.uniform(0, w + 2.6)
        x, z = x + r * math.cos(ang), z + r * math.sin(ang)
        d = water(x, z)
        if d > 2.4 or (z > 44 and d < -2.2) or z < -46:
            continue
        if d > -1.0:
            if rng.random() < 0.34:
                put('zzzz_mh_pebbles', x, z, scale=rng.uniform(0.8, 1.5), sink=0.1, above=-0.8)
            elif rng.random() < 0.22:
                put('zz_sand_rocks_small_01', x, z, scale=rng.uniform(0.6, 1.1), sink=0.25, above=-0.8)
            elif rng.random() < 0.5:
                put(rng.choice(ROCK), x, z, height=rng.uniform(0.18, 0.55), sink=0.3, above=-0.8)
        elif rng.random() < 0.13 and z < 44:
            put(rng.choice(ROCK + ['zzzz_mh_rock_01', 'zzzz_mh_rock_02', U + 'rockbulk1_lod0', 'zz_coast_rocks_03', 'zz_coast_rocks_05']), x, z, height=rng.uniform(0.7, 1.5), sink=0.2, above=-2.5)
    for x, z, size in ((0.5, -40.5, 2.6), (11.8, -40.0, 3.2), (13.6, -36.6, 2.2), (-1.6, -37.0, 1.8), (9.6, -44.0, 2.4), (2.0, -44.4, 2.0)):
        put(rng.choice(ROCK), x, z, height=size, sink=0.25, above=-3.0)
    LOGS = [U + 'log_mossy_lod1', U + 'log_lod1', 'zzzz_log_mossy']
    for kind, x, z, yaw, lift, pitch in ((0, -0.5, -24.5, 8, 0.9, 3), (1, 6.4, 2.6, 24, 0.55, -6), (2, 0.2, 1.4, 52, 0.15, 5),
                                         (2, -4.6, 5.2, 118, 0.1, -9), (0, -12.5, 24.0, 70, 0.1, 0), (1, 5.4, 26.5, 150, 0.1, 2),
                                         (0, 30.0, 40.5, 20, 0.1, 0), (2, 59.0, 3.0, 64, 0.05, 4), (1, -40.0, 9.5, 100, 0.1, 3)):
        put(LOGS[kind], x, z, yaw, lift=float(lift), pitch=float(pitch), above=-3.0, sink=0.06)
    for x, z in ((-9.4, 6.0), (-8.6, 3.2), (-10.6, 1.4), (8.8, 0.6), (-11.4, 13.0), (9.4, 3.8)):
        put('zzzz_root_cluster_01', x, z, scale=rng.uniform(0.9, 1.4), sink=0.12, above=-1.5)
        put('zzzz_single_root', x + rng.uniform(-1, 1), z + rng.uniform(-1, 1), sink=0.25, above=-1.5)

    # 3: the trunk across the path, resting on both knolls.
    put(U + 'log_lod0', -47.4, 0.6, 4, height=1.5, lift=5.2, pitch=5.0, sink=0.0)
    # 2: what a storm left standing in front of the cave.
    for x, z, size in ((57.2, 1.0, 0.95), (60.6, 4.4, 0.6), (54.0, -4.6, 0.7), (69.4, -8.0, 0.9), (47.0, 3.0, 0.55), (-43.8, 19.6, 0.7), (-7.6, 8.8, 0.8)):
        put('zzzz_tree_stump_02', x, z, height=size, sink=0.08)

    # ---- the falls: three curtains side by side
    for dx, z, size in ((-0.9, -46.2, 13.6), (1.3, -46.0, 13.2), (4.8, -46.6, 11.8)):
        put('waterfall_sheet', FALLS[0] + dx, z, 0, height=size, sink=0.02, above=-9.0)

    # ---- ground cover: thick near water, paths and the four views, thinner in deep shade
    spots = [(27, 60), (52, 8), (-50, 22), (-6, 12), (4, -14), (62, -16), (18, 41)]
    count = 0
    while count < 2900:
        if rng.random() < 0.55:
            cx, cz = rng.choice(spots)
            x, z = rng.gauss(cx, 13), rng.gauss(cz, 13)
        else:
            x, z = rng.uniform(-92, 100), rng.uniform(-72, 90)
        h, s, _, _ = at(x, z)
        path = to_path(x, z)
        if settled(x, z, 13, 7.5) or (settled(x, z) and rng.random() < 0.75):
            continue
        if s > 1.25 or h < 0.3 or water(x, z) < 0.7 or path < rng.uniform(0.7, 1.7):
            continue
        patch = float(noise(np.float64(x / 5.5), np.float64(z / 5.5), 91))
        near = 1.0 if path < 6 or water(x, z) < 7 else 0.6
        if patch < rng.uniform(0.15, 0.75) * (1.4 - near):
            continue
        if patch > 0.52:
            kind, lo, hi = rng.choice(FERN), 0.85, 1.55
        elif patch > 0.34:
            kind, lo, hi = rng.choice(LOW_PLANTS), 0.8, 1.35
        else:
            kind, lo, hi = rng.choice(FLOWERS + SEEDLING), 0.8, 1.3
        put(kind, x, z, scale=rng.uniform(lo, hi), sink=0.05)
        count += 1
    for x, z in trees[::9]:
        put(rng.choice(('zz_dry_branches_medium_01', 'zz_bark_debris_01', 'zz_root_cluster_01')), x + rng.uniform(-1.6, 1.6),
            z + rng.uniform(-1.6, 1.6), sink=0.05)
    for x, z in trees[:150]:
        put(U + 'pinesneedles', x + rng.uniform(-1.5, 1.5), z + rng.uniform(-1.5, 1.5), scale=rng.uniform(0.9, 1.4), sink=0.0)

    # ---- cave and painted ground
    ops = []

    def op(kind, x, y, z, r, **more):
        ops.append(dict({'type': kind, 'center': [round(x, 2), round(y, 2), round(z, 2)], 'radius': r,
                         'bmin': [0, 0, 0], 'bmax': [0, 0, 0]}, **more))
    for k, (dy, r) in enumerate(((2.0, 3.4), (2.2, 3.7), (2.3, 3.6), (2.0, 3.8), (1.8, 4.2), (2.0, 4.6))):
        op('carveSphere', CAVE[0] + 0.9 * math.sin(k), at(CAVE[0], CAVE[1] + 4)[0] + dy, CAVE[1] + 1.5 - 2.6 * k, r)
    for path in PATHS:
        for a, b in zip(path, path[1:]):
            n = max(int(math.hypot(b[0] - a[0], b[1] - a[1]) / 3.0), 1)
            for i in range(n):
                x, z = a[0] + (b[0] - a[0]) * i / n, a[1] + (b[1] - a[1]) * i / n
                op('paintLayer', x, at(x, z)[0], z, 2.6, layer=3, strength=1.4)

    # ---- water, only where the bed is below it
    instances = []
    tiles = sorted({(24 * round(x / 24 + dx * 0.5), 24 * round(z / 24 + dz * 0.5)) for x, z, _ in STREAM
                    for dx in (-1, 0, 1) for dz in (-1, 0, 1)})
    for x, z in tiles:
        i0, i1 = (int((v + HALF) / step) for v in (max(x - 12, -HALF), min(x + 12, HALF)))
        k0, k1 = (int((v + HALF) / step) for v in (max(z - 12, -HALF), min(z + 12, HALF)))
        if i1 <= i0 or k1 <= k0 or grid[k0:k1, i0:i1].min() > -0.05:
            continue
        instances.append({'id': str(1000 + len(instances)), 'assetId': 3103, 'anchored': True, 'materialOverrideId': -1,
                          'transform': [1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, float(x), 0.0, float(z), 1.0],
                          'physicsState': {'linearVelocity': [0, 0, 0], 'angularVelocity': [0, 0, 0], 'sleeping': True, 'awake': False}})

    scene = {
        'version': 2, 'terrainSeed': 1337, 'chunkGridSize': [14, 5, 14], 'chunkSize': 32, 'voxelSize': 0.5,
        'terrainPreset': 'flat', 'heightmapPath': 'projects/templates/hemlock_forest_height.png',
        'heightmapMinY': LOW, 'heightmapMaxY': HIGH, 'csgOps': ops, 'instances': instances,
        'customAssets': [], 'customTextures': [], 'materialOverrides': [],
        'environment': {'present': True, 'skyPath': 'assets/sky.hdr', 'physicalSky': True, 'sunElevation': 0.78,
                        'sunAzimuth': -2.45, 'wetness': 0.0, 'rainIntensity': 0.0, 'puddleAmount': 0.0, 'cloudCoverage': 0.34,
                        'cloudDensity': 0.4, 'fogDensity': 0.0012, 'fogStartDist': 24.0, 'sunIntensity': 4.2,
                        'volumetricDensity': 0.006, 'primaryGroundTexture': 'forest_leaves_02', 'exposureKey': 0.15},
        'dressing': items,
        'playerPose': {'present': True, 'position': [50.5, round(float(at(50.5, 29.0)[0]) + 1.7, 2), 29.0], 'yaw': 0.25,
                       'pitch': -0.05, 'mode': 'walk'},
    }
    built_in = '--built-in' in sys.argv
    name, title = ('hemlock_forest_builtin', 'Hemlock Forest (built-in models)') if built_in else ('hemlock_forest', 'Hemlock Forest')
    if built_in:
        for e in items + [p for i in items for p in i.get('parts', [])]:
            if e['asset'].startswith('zz'):
                e['asset'] = 'zzzzzzzz_builtin_' + e['asset'].lstrip('z').lstrip('_')
    path = os.path.join(OUT, name + '.scene.json')
    with open(path, 'w', encoding='utf-8', newline='\n') as f:
        json.dump(scene, f, indent=1)
        f.write('\n')

    game = os.path.join(ROOT, 'projects', 'the_medieval_experience', 'game.json')
    if os.path.exists(game):
        text = open(game, encoding='utf-8').read()
        data = json.loads(text)
        if all(s['id'] != name for s in data['demo']['scenes']):
            data['demo']['scenes'].insert(0 if not built_in else 1, {'id': name, 'title': title,
                                              'sceneFile': 'projects/templates/%s.scene.json' % name})
            with open(game, 'w', encoding='utf-8', newline='\n') as f:
                json.dump(data, f, indent=2)
                f.write('\n')
    print('%d trees, %d pieces of rock, %d placements in all, %d water tiles' % (len(trees), len(laid), len(items), len(instances)))
    for (ex, ez), (tx, tz), _ in views:
        print('view: flyto %.1f %.1f %.1f %.0f' % (ex, at(ex, ez)[0] + 1.7, ez, math.degrees(math.atan2(tx - ex, -(tz - ez)))))


if __name__ == '__main__':
    main()
