"""Dress Hemlock Castle Town with models from assets_src/packs the scene did not use yet.

  python tools/dress_hemlock.py            write the "dressing" list into the scene file
  python tools/dress_hemlock.py --clear    remove it again

Only names and rough places are listed here. The engine reads each model's real size, sets it on
the real ground, keeps the street and the river free, leaves out what has no room and skips
models that are not installed.
"""
import json
import math
import os
import random
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SCENE = os.path.join(ROOT, 'projects', 'templates', 'hemlock_castle_town.scene.json')


def main():
    scene = json.loads(open(SCENE, encoding='utf-8').read())
    scene.pop('dressing', None)
    if '--clear' not in sys.argv:
        scene['dressing'] = dress(scene)
        print('%d dressing entries' % len(scene['dressing']))
    with open(SCENE, 'w', encoding='utf-8', newline='\n') as f:
        json.dump(scene, f, indent=2)
        f.write('\n')


def dress(scene):
    rng = random.Random(20261230)
    names = {a['assetId']: a['sourcePath'].replace('\\', '/').split('/')[-2] for a in scene['customAssets']}
    where = {}
    for i in scene['instances']:
        t = i['transform']
        size = math.sqrt(t[4] ** 2 + t[5] ** 2 + t[6] ** 2)
        where.setdefault(names.get(i['assetId'], ''), []).append((t[12], t[14], size))
    out = []

    def put(asset, x, z, yaw=None, **more):
        out.append(dict({'asset': 'zzzz_' + asset, 'at': [round(x, 2), round(z, 2)],
                         'yaw': round(rng.uniform(0, 360) if yaw is None else yaw, 1)}, **more))

    # --- the street: a well square, a market corner, light, and low walls up to the castle
    put('mh_well_01', 4.6, -8.6)
    put('mh_well_02', -10.2, 8.8)
    put('mh_table_01', -4.8, -7.4, 80)
    put('mh_bench_01', -4.6, -9.8, 85)
    put('mh_crate_01', -5.9, -6.0)
    put('mh_barrel_01', -6.4, -7.1)
    put('mh_cart_02', 4.9, -13.6, 24)
    put('mh_firewood', 11.6, -6.4, 90)
    put('mh_barrel_01', 11.2, 1.8)
    put('mh_barrel_01', 12.0, 2.5)
    put('mh_crate_01', -11.4, -1.6)
    put('mh_bucket_01', 5.7, -7.5)
    put('mh_signpost_02', 3.1, 5.6, 200)
    for x, z in ((-2.4, 3.0), (2.6, -11.0), (-2.2, -18.2), (2.6, -25.4), (-2.6, -33.0), (2.4, -40.0), (-2.4, -47.5)):
        put('mh_lamppost_01', x, z)
    for a, b in (((2.7, -28.0), (2.2, -38.6)), ((-2.9, -28.8), (-2.5, -39.0)),
                 ((3.4, -42.5), (2.8, -52.0)), ((-2.9, -42.5), (-3.2, -52.0))):
        put('mh_stonefence_01', *a, yaw=0, to=list(b), sink=0.12)
    put('mh_fence_a', -9.6, 4.6, yaw=0, to=[-16.4, 7.8], sink=0.05)
    put('mh_fence_entrance', -7.6, 3.8, 30, sink=0.05)

    # --- houses get a garden edge
    for house in ('mh_house_01', 'mh_house_03', 'mh_house_05', 'mh_house_08'):
        for x, z, _ in where.get('zzzz_' + house, []):
            for k in range(9):
                a, r = rng.uniform(0, 2 * math.pi), rng.uniform(5.2, 8.5)
                put('mh_grass_0%d' % rng.randint(1, 3), x + r * math.cos(a), z + r * math.sin(a), solid=False,
                    scale=round(rng.uniform(0.8, 1.2), 2))
            a = rng.uniform(0, 2 * math.pi)
            put(rng.choice(('mh_tree_03', 'mh_tree_04')), x + 9.5 * math.cos(a), z + 9.5 * math.sin(a),
                scale=round(rng.uniform(0.85, 1.15), 2))

    # --- forest floor: litter and young ferns at the foot of the hemlocks near the path
    trees = [t for n in where if 'hemlock_forest' in n or 'hemlock_field' in n for t in where[n]]
    near = sorted(trees, key=lambda t: math.hypot(t[0] + 4.0, t[1] - 24.0))[:46]
    for n, (x, z, size) in enumerate(near):
        for _ in range(2):
            a, r = rng.uniform(0, 2 * math.pi), rng.uniform(0.6, 2.6)
            put('ue_sm_pinesneedles', x + r * math.cos(a), z + r * math.sin(a), solid=False, sink=0.0,
                scale=round(rng.uniform(0.8, 1.3), 2))
        if n % 2 == 0:
            a = rng.uniform(0, 2 * math.pi)
            put(rng.choice(('ue_sm_fern_1a_cluster1_lush', 'ue_sm_fern_1a_cluster1')), x + 1.9 * math.cos(a),
                z + 1.9 * math.sin(a), solid=False, sink=0.06, scale=round(rng.uniform(0.7, 1.05), 2))
        if n % 5 == 0:
            a = rng.uniform(0, 2 * math.pi)
            put('single_root', x + 0.9 * math.cos(a), z + 0.9 * math.sin(a), yaw=math.degrees(-a), solid=False,
                sink=0.35)

    # --- the forest itself: the hills beside the town and behind the castle were bare
    houses = [(x, z) for n in where if 'house' in n or 'castle' in n for x, z, _ in where[n]]
    road = scene['roads'][0]['points']
    stand = [(x, z) for x, z, _ in trees]

    def room(x, z, gap):
        return (all(math.hypot(x - a, z - b) > 8.5 for a, b in houses)
                and all(math.hypot(x - a, z - b) > 5.0 for a, b in road)
                and not (abs(x) < 24 and -104 < z < -56)          # the castle and its yard
                and all(math.hypot(x - a, z - b) > gap for a, b in stand))

    def grove(count, gap, kinds, area):
        made = 0
        for _ in range(count * 30):
            if made == count:
                break
            x, z = area()
            # Groves with glades between them, not an even orchard.
            if math.sin(x * 0.11 + 1.3) * math.cos(z * 0.09 - 0.4) + math.sin((x + z) * 0.047) < rng.uniform(-1.0, 0.7):
                continue
            if not room(x, z, gap):
                continue
            stand.append((x, z))
            put(rng.choice(kinds), x, z, scale=round(rng.uniform(0.78, 1.18), 2), sink=0.01, solid=False)
            made += 1
            # Everything that grows under it.
            for _ in range(rng.randint(1, 3)):
                a, r = rng.uniform(0, 2 * math.pi), rng.uniform(0.8, 3.0)
                put(rng.choice(under), x + r * math.cos(a), z + r * math.sin(a), solid=False, sink=0.05,
                    scale=round(rng.uniform(0.7, 1.25), 2))

    under = ('ue_sm_fern_1a_lush', 'ue_sm_fern_1a_lush', 'ue_sm_fern_1a', 'ue_sm_plantcover_01_lush',
             'ue_sm_clovers', 'ue_sm_hemlock_seedling_1a', 'ue_sm_hemlock_seedling_1b', 'ue_sm_pinesneedles')
    giant = ('ue_sm_hemlock_forest_1a', 'ue_sm_hemlock_forest_2a', 'ue_sm_hemlock_forest_3a')
    middle = ('ue_sm_hemlock_field_1a', 'ue_sm_hemlock_field_1b', 'ue_sm_hemlock_field_2a')
    young = ('ue_sm_hemlock_sapling_1a', 'ue_sm_hemlock_sapling_1b', 'ue_sm_hemlock_sapling_2a')

    def flank():
        return rng.choice((-1, 1)) * rng.uniform(17, 66), rng.uniform(-62, 6)

    def behind():
        return rng.uniform(-66, 66), rng.uniform(-118, -64)

    def bank():
        return rng.choice((-1, 1)) * rng.uniform(10, 36), rng.uniform(8, 60)

    grove(70, 5.0, giant, flank)
    grove(80, 3.8, middle, flank)
    grove(70, 2.2, young, flank)
    grove(60, 5.5, giant, behind)
    grove(45, 4.0, middle, behind)
    grove(22, 4.2, giant, bank)
    grove(60, 1.6, young, bank)

    # --- big shapes: fallen giants and mossy stone groups that break up the slopes
    for x, z, yaw in ((-20.5, 31.0, 28), (22.6, 27.0, 118), (16.4, 44.6, 74), (-26.0, 14.8, 160)):
        put('ue_sm_log_mossy_lod1', x, z, yaw, sink=0.16)
    for x, z in ((-13.2, 21.8), (-17.8, 30.6), (9.8, 30.8), (13.6, 20.4), (19.4, 14.6), (-20.6, 2.2),
                 (6.6, -15.8), (-6.8, -30.8), (7.0, -34.2), (-8.4, -46.6), (8.8, -50.2)):
        for k in range(3):
            a, r = rng.uniform(0, 2 * math.pi), (0.0, 1.1, 1.7)[k]
            put('ue_sm_rock_0%d' % rng.randint(1, 7), x + r * math.cos(a), z + r * math.sin(a),
                height=round((1.15, 0.6, 0.38)[k] * rng.uniform(0.8, 1.25), 2), sink=0.30, solid=k == 0)
    return out


if __name__ == '__main__':
    main()
