"""Shared pieces for the map generators: noise and shapes, 16-bit height images, placement by
name (the engine measures the models), whole scenes moved into another map, water and people.
"""
import copy
import json
import math
import os
import random

import numpy as np

from gen_hemlock_forest import fbm, noise, polyline, smooth, write_png16  # noqa: F401  (re-exported)

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, 'projects', 'templates')

U = 'zzzz_ue_sm_'
M = 'zzzz_mh_'
GIANT = [U + 'hemlock_forest_' + s for s in ('1a', '2a', '3a')]
MIDDLE = [U + 'hemlock_field_' + s for s in ('1a', '1b', '2a')]
YOUNG = [U + 'hemlock_sapling_' + s for s in ('1a', '1b', '2a')]
SEEDLING = [U + 'hemlock_seedling_1a', U + 'hemlock_seedling_1b']
LEAFY = [M + 'tree_0%d' % k for k in range(1, 5)] + ['zz_island_tree_02', 'zz_tree_small_02', 'zz_jacaranda_tree']
ROCK = [U + 'rock_0%d' % k for k in range(1, 8)]
COAST_ROCK = ['zz_coast_rocks_03', 'zz_coast_rocks_05', 'zz_sand_rocks_small_01', 'zz_namaqualand_boulder_02']
CLIFF = ['zz_namaqualand_cliff_01', 'zz_namaqualand_cliff_02', 'zz_namaqualand_boulder_02']
FERN = [U + 'fern_1a_lush'] * 4 + [U + 'fern_1a'] * 2 + [U + 'fern_1a_gold']
MEADOW = [U + n for n in ('grass', 'grass_lush', 'talldrygrass_spring', 'talldrygrass', 'clovers', 'clovers_spring')] + [
    M + 'grass_01', M + 'grass_02', M + 'grass_03', 'zz_grass_medium_01', 'zz_grass_bermuda_01']
FLOWERS = [U + n for n in ('dandelion', 'poppy', 'violetdead', 'vibirnum')] + ['zz_celandine_01', 'zz_dandelion_01']
SHRUBS = [M + 'bush_01', U + 'nettle_lush', U + 'plantcover_01_lush', U + 'eldenplant_02_lush']
# Doors of the village houses: model, offset from the middle of the house in its own units, yaw.
DOORS = {'house_01': [('door_l', (-2.0, -3.85, 6.0), 0)], 'house_03': [('02_door_l', (-3.02, -5.37, 6.65), 0)],
         'house_05': [('door_l', (0.0, -3.51, 5.36), 0)],
         'house_08': [('02_door_l', (1.99, -5.55, -7.36), 180), ('03_door_l', (-2.01, -5.55, 6.64), 0)]}


def load(name):
    with open(os.path.join(OUT, name + '.scene.json'), encoding='utf-8') as f:
        return json.load(f)


def save(name, scene):
    with open(os.path.join(OUT, name + '.scene.json'), 'w', encoding='utf-8', newline='\n') as f:
        json.dump(scene, f, indent=1)
        f.write('\n')


def register(scene_id, title, after=None, first=False):
    """Puts the scene in the game's world list once."""
    path = os.path.join(ROOT, 'projects', 'the_medieval_experience', 'game.json')
    with open(path, encoding='utf-8') as f:
        data = json.load(f)
    scenes = data['demo']['scenes']
    if any(s['id'] == scene_id for s in scenes):
        return
    entry = {'id': scene_id, 'title': title, 'sceneFile': 'projects/templates/%s.scene.json' % scene_id}
    at = 0 if first else next((i + 1 for i, s in enumerate(scenes) if s['id'] == after), len(scenes))
    scenes.insert(at, entry)
    with open(path, 'w', encoding='utf-8', newline='\n') as f:
        json.dump(data, f, indent=2)
        f.write('\n')


def open_sea(half, east):
    """Big water tiles from the edge of the map to the horizon, in the east (+x) or the north (-z)."""
    tiles = [(half + 120.0 + 240.0 * i, 240.0 * k, 10.0) for i in range(4) for k in range(-3, 4)]
    tiles += [(half + 960.0 + 480.0 + 960.0 * i, 960.0 * k, 40.0) for i in range(2) for k in range(-3, 4)]
    tiles += [(half + 480.0, side * (840.0 + 480.0 + 960.0 * k), 40.0) for side in (-1, 1) for k in range(2)]
    return tiles if east else [(z, -x, s) for x, z, s in tiles]


class Map:
    """A square map: ground from a function, things by name."""

    def __init__(self, half, res, ground, seed):
        self.half, self.res = half, res
        self.axis = np.linspace(-half, half, res)
        self.step = self.axis[1] - self.axis[0]
        gx, gz = np.meshgrid(self.axis, self.axis)
        self.grid = ground(gx, gz)
        self.rng = random.Random(seed)
        self.items, self.instances, self.assets, self.ops, self.people, self.roads = [], [], {}, [], [], []
        self.keep = []      # (x, z, r) or [points..., r]: no trees or plants here
        self.trees = []
        self.dry = False    # no water anywhere: hollows are ground like any other

    def at(self, x, z):
        """Height, slope and the slope's direction."""
        i = min(max(int(round((x + self.half) / self.step)), 1), self.res - 2)
        k = min(max(int(round((z + self.half) / self.step)), 1), self.res - 2)
        sx = (self.grid[k, i + 1] - self.grid[k, i - 1]) / (2 * self.step)
        sz = (self.grid[k + 1, i] - self.grid[k - 1, i]) / (2 * self.step)
        return float(self.grid[k, i]), math.hypot(sx, sz), float(sx), float(sz)

    def put(self, asset, x, z, yaw=None, **more):
        e = {'asset': asset, 'at': [round(x, 2), round(z, 2)],
             'yaw': round(self.rng.uniform(0, 360) if yaw is None else yaw, 1), 'solid': False}
        if self.dry:
            e['above'] = -20.0
        e.update({k: (round(v, 3) if isinstance(v, float) else v) for k, v in more.items()})
        self.items.append(e)
        return e

    def house(self, kind, x, z, face, scale=0.82):
        """A village house that looks toward the point `face`, with its doors."""
        yaw = math.degrees(math.atan2(face[0] - x, face[1] - z)) + self.rng.uniform(-6, 6)
        e = self.put(M + kind, x, z, yaw, solid=True, scale=scale, sink=0.01)
        e['parts'] = [{'asset': M + d, 'offset': list(o), 'yaw': y} for d, o, y in DOORS[kind]]
        self.keep.append((x, z, 6.5))
        for _ in range(7):
            a, q = self.rng.uniform(0, 2 * math.pi), self.rng.uniform(6.0, 8.5)
            self.put(M + 'grass_0%d' % self.rng.randint(1, 3), x + q * math.cos(a), z + q * math.sin(a), scale=self.rng.uniform(0.8, 1.2))
        return e

    def person(self, role, x, z, yaw=0.0, name='', about='', model='', roam=6.0, path=None, floor=None):
        p = {'role': role, 'model': model, 'name': name, 'about': about, 'at': [round(x, 2), round(z, 2)],
             'yaw': round(yaw, 1), 'roam': roam}
        if path:
            p['path'] = [[round(a, 2), round(b, 2)] for a, b in path]
        if floor is not None:
            p['floor'] = round(floor, 2)
        self.people.append(p)

    def paint(self, points, radius, layer, strength=1.4, every=None):
        """Paints ground along a line. One dab costs every pixel a little, so they are few and large."""
        for a, b in zip(points, points[1:]):
            n = max(int(math.hypot(b[0] - a[0], b[1] - a[1]) / (every or radius * 1.15)), 1)
            for i in range(n):
                x, z = a[0] + (b[0] - a[0]) * i / n, a[1] + (b[1] - a[1]) * i / n
                self.ops.append({'type': 'paintLayer', 'center': [round(x, 2), round(self.at(x, z)[0], 2), round(z, 2)],
                                 'radius': radius, 'bmin': [0, 0, 0], 'bmax': [0, 0, 0], 'layer': layer, 'strength': strength})

    def bring(self, scene, x, y, z, yaw=0.0, scale=1.0, keep=None, limit=None):
        """Moves the instances of a whole scene here, turned and scaled together.
        keep(name, local_x, local_z) picks them; doors, lights and everything else stay as they were."""
        source = {a['assetId']: a for a in scene.get('customAssets', [])}
        c, s = math.cos(math.radians(yaw)), math.sin(math.radians(yaw))
        n = 0
        for inst in scene['instances']:
            t = inst['transform']
            name = os.path.basename(os.path.dirname(source[inst['assetId']]['sourcePath'])) if inst['assetId'] in source else ''
            if limit and max(abs(t[12]), abs(t[14])) > limit:
                continue
            if keep and not keep(name or inst['assetId'], t[12], t[14]):
                continue
            new = copy.deepcopy(inst)
            m = np.array(t, float).reshape(4, 4).T
            r = np.array([[c, 0, s, 0], [0, 1, 0, 0], [-s, 0, c, 0], [0, 0, 0, 1]], float) * [[scale], [scale], [scale], [1]]
            r[:3, 3] = (x, y, z)
            new['transform'] = [round(float(v), 5) for v in (r @ m).T.reshape(-1)]
            new['id'] = str(100000 + len(self.instances))
            self.instances.append(new)
            if inst['assetId'] in source:
                self.assets[inst['assetId']] = source[inst['assetId']]
            n += 1
        return n

    def place(self, asset_id, x, y, z, scale=1.0, yaw=0.0):
        c, s = math.cos(math.radians(yaw)) * scale, math.sin(math.radians(yaw)) * scale
        self.instances.append({'id': str(100000 + len(self.instances)), 'assetId': asset_id, 'anchored': True, 'materialOverrideId': -1,
                               'transform': [c, 0.0, -s, 0.0, 0.0, 1.0, 0.0, 0.0, s, 0.0, c, 0.0, float(x), float(y), float(z), 1.0],
                               'physicsState': {'linearVelocity': [0, 0, 0], 'angularVelocity': [0, 0, 0], 'sleeping': True, 'awake': False}})

    def water(self, level=0.0, where=None, far=()):
        """Water tiles of 24 m wherever the ground goes below the level; far: big tiles outside the map (x, z, scale)."""
        n = int(math.ceil(self.half / 24.0))
        for i in range(-n, n + 1):
            for k in range(-n, n + 1):
                x, z = 24.0 * i, 24.0 * k
                i0, i1 = (int((v + self.half) / self.step) for v in (max(x - 12, -self.half), min(x + 12, self.half)))
                k0, k1 = (int((v + self.half) / self.step) for v in (max(z - 12, -self.half), min(z + 12, self.half)))
                if i1 <= i0 or k1 <= k0 or self.grid[k0:k1, i0:i1].min() > level - 0.05 or (where and not where(x, z)):
                    continue
                self.place(3103, x, level, z)
        for x, z, scale in far:
            self.place(3103, x, level, z, scale)

    # ---- growing things
    def free(self, x, z, gap, slope=1.0, low=0.9, high=60.0):
        h, s, _, _ = self.at(x, z)
        if s > slope or h < low or h > high or max(abs(x), abs(z)) > self.half - 5:
            return False
        for k in self.keep:
            if isinstance(k, tuple):
                if (x - k[0]) ** 2 + (z - k[1]) ** 2 < k[2] ** 2:
                    return False
            elif float(polyline(np.float64(x), np.float64(z), k[:-1])[0]) < k[-1]:
                return False
        return gap <= 0 or all((x - a) ** 2 + (z - b) ** 2 > gap * gap for a, b in self.trees)

    def grove(self, count, gap, kinds, where, lo, hi, glade=0.42, **limits):
        """where: (x0, x1, z0, z1) or (cx, cz, r)."""
        made = 0
        for _ in range(count * 30):
            if made == count:
                break
            if len(where) == 4:
                x, z = self.rng.uniform(where[0], where[1]), self.rng.uniform(where[2], where[3])
            else:
                a, r = self.rng.uniform(0, 2 * math.pi), where[2] * math.sqrt(self.rng.random())
                x, z = where[0] + r * math.cos(a), where[1] + r * math.sin(a)
            if float(fbm(np.float64(x / 26), np.float64(z / 26), 77, 3)) < self.rng.uniform(glade - 0.12, glade + 0.1) or not self.free(x, z, gap, **limits):
                continue
            self.trees.append((x, z))
            self.put(self.rng.choice(kinds), x, z, scale=self.rng.uniform(lo, hi), sink=0.012, pitch=self.rng.uniform(-2, 2))
            made += 1
        return made

    def cover(self, count, kinds, where, lo=0.8, hi=1.3, patchy=0.35, slope=1.1, low=0.5):
        """Low plants in drifts."""
        made = 0
        for _ in range(count * 12):
            if made == count:
                break
            if len(where) == 4:
                x, z = self.rng.uniform(where[0], where[1]), self.rng.uniform(where[2], where[3])
            else:
                x, z = self.rng.gauss(where[0], where[2] * 0.5), self.rng.gauss(where[1], where[2] * 0.5)
            if float(noise(np.float64(x / 5.5), np.float64(z / 5.5), 91)) < self.rng.uniform(patchy - 0.2, patchy + 0.3):
                continue
            if not self.free(x, z, 0, slope=slope, low=low):
                continue
            self.put(self.rng.choice(kinds), x, z, scale=self.rng.uniform(lo, hi), sink=0.05)
            made += 1
        return made

    def crags(self, count, where, kinds=None, slope=0.9, lo=1.6, hi=3.6, sink=0.36, low=0.4):
        """Real stone over the ground wherever it is steep."""
        laid = []
        for _ in range(count * 60):
            if len(laid) >= count:
                break
            x, z = self.rng.uniform(where[0], where[1]), self.rng.uniform(where[2], where[3])
            h, s, sx, sz = self.at(x, z)
            if s < slope or h < low or not self.free(x, z, 0, slope=9.0, low=low):
                continue
            size = self.rng.uniform(lo, hi)
            if any((x - a) ** 2 + (z - b) ** 2 < (0.6 * (size + c)) ** 2 for a, b, c in laid):
                continue
            laid.append((x, z, size))
            self.put(self.rng.choice(kinds or ROCK), x, z, math.degrees(math.atan2(-sx, -sz)) + self.rng.uniform(-35, 35),
                     height=size, sink=sink, pitch=self.rng.uniform(-14, 14), above=-6.0)
        return len(laid)

    def scene(self, height_name, low, high, chunks, voxel, env, spawn, yaw):
        write_png16(os.path.join(OUT, height_name + '.png'), np.clip((self.grid - low) / (high - low) * 65535, 0, 65535))
        out = {'version': 2, 'terrainSeed': 1337, 'chunkGridSize': list(chunks), 'chunkSize': 32, 'voxelSize': voxel,
               'terrainPreset': 'flat', 'heightmapPath': 'projects/templates/%s.png' % height_name, 'heightmapMinY': low,
               'heightmapMaxY': high, 'csgOps': self.ops, 'instances': self.instances, 'customAssets': list(self.assets.values()),
               'customTextures': [], 'materialOverrides': [],
               'environment': dict({'present': True, 'skyPath': 'assets/sky.hdr', 'physicalSky': True, 'sunElevation': 0.78,
                                    'sunAzimuth': -2.45, 'wetness': 0.0, 'rainIntensity': 0.0, 'puddleAmount': 0.0,
                                    'cloudCoverage': 0.34, 'cloudDensity': 0.4, 'fogDensity': 0.0009, 'fogStartDist': 30.0,
                                    'sunIntensity': 4.2, 'volumetricDensity': 0.005, 'primaryGroundTexture': 'forest_leaves_02',
                                    'exposureKey': 0.15}, **env),
               'dressing': self.items, 'people': self.people,
               'playerPose': {'present': True, 'position': [spawn[0], round((spawn[2] if len(spawn) > 2 else self.at(*spawn[:2])[0]) + 1.7, 2), spawn[1]],
                              'yaw': yaw, 'pitch': 0.0, 'mode': 'walk'}}
        if self.roads:
            out['roads'] = self.roads
        return out
