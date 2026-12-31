#!/usr/bin/env python3
"""Repairs scene files in place: python tools/fix_worlds.py [scene.json ...]   (default: all templates)

Takes out the scans that are something else than what they were used for (a 21 x 28 m sheet of beach
as a "rock", a church scan that lies on its side, cliffs without a back) and puts stones and the
cliff_* models in their place. Everything else in the file stays as it is, also what was moved or
painted by hand. Running it twice changes nothing more. A backup lands in <scene>.before_fix.
"""
import glob
import json
import os
import random
import shutil
import sys
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
STONES = ['zzzz_ue_sm_rock_0%d' % k for k in range(1, 8)]
CLIFFS = ['cliff_wall_a', 'cliff_outcrop_a', 'cliff_ledge_a', 'cliff_boulder_cluster_a', 'cliff_sea_stack_a']
# scan -> (lowest, highest) of the stone that takes its place
AS_STONE = {'coast_rocks_03': (0.7, 1.7), 'coast_rocks_05': (0.5, 1.2), 'namaqualand_boulder_02': (0.9, 2.0), 'sand_rocks_small_01': (0.18, 0.45),
            'rock_moss_set_01': (0.4, 1.0), 'rock_moss_set_02': (0.4, 1.0), 'rockbulk1': (1.2, 2.1)}
AS_CLIFF = ('namaqualand_cliff_01', 'namaqualand_cliff_02')
AWAY = ('st_giles_cripplegate', 'eastnor_castle')
TALLEST_STONE = 2.2


def kind(name):
    for k in AS_CLIFF:
        if k in name:
            return 'cliff'
    for k in AWAY:
        if k in name:
            return 'away'
    return next((k for k in AS_STONE if k in name), None)


def keep_on_the_hill(scene):
    """Where the scanned castle stood: the keep of Hemlock Castle Town with its gate, door and floors."""
    with open(os.path.join(ROOT, 'projects', 'templates', 'hemlock_castle_town.scene.json'), encoding='utf-8') as f:
        town = json.load(f)
    want = ('castle_keep', 'castle_gate', 'floor_flagstone', 'floor_marble', 'mh_door_l')
    source = {a['assetId']: a for a in town['customAssets']}
    used, n = {}, 0
    top = max([int(i['id']) for i in scene['instances']] or [100000])
    for i in town['instances']:
        x, y, z = i['transform'][12:15]
        a = source.get(i['assetId'])
        if a is None or not any(w in a['sourcePath'] for w in want) or abs(x) > 22 or not -104 < z < -56.5:
            continue
        new = json.loads(json.dumps(i))
        new['transform'][12:15] = [round(x + 84.0, 4), round(y - 21.5 + 15.17, 4), round(z + 80.5 - 122.0, 4)]
        n += 1
        new['id'] = str(top + n)
        scene['instances'].append(new)
        used[i['assetId']] = a
    have = {a['assetId'] for a in scene['customAssets']}
    scene['customAssets'] += [a for k, a in used.items() if k not in have]
    return n


def church_by_the_village(scene):
    """The Gothic Cathedral, upright, west of the farm village with its doors toward the houses."""
    if any(i.get('group') == 'village_church' for i in scene['instances']):
        return 0
    with open(os.path.join(ROOT, 'projects', 'templates', 'gothic_cathedral.scene.json'), encoding='utf-8') as f:
        source = json.load(f)
    cx, cz, y = -168.0, 118.0, 3.05
    top = max([int(i['id']) for i in scene['instances']] or [100000])
    n = 0
    for i in source['instances']:
        t = i['transform']
        new = json.loads(json.dumps(i))
        out = []
        for c in range(4):  # a quarter turn: what looked south looks east
            a, b, d, w = t[4 * c:4 * c + 4]
            out += [round(d + (cx if c == 3 else 0.0), 5), round(b + (y if c == 3 else 0.0), 5), round(-a + (cz if c == 3 else 0.0), 5), w]
        new['transform'] = out
        n += 1
        new['id'] = str(top + n)
        new['group'] = 'village_church'
        scene['instances'].append(new)
    scene.setdefault('csgOps', []).append({'type': 'flattenPad', 'center': [cx, y - 0.06, cz], 'radius': 9.0, 'bmin': [cx - 21.5, y, cz - 12.5],
                                           'bmax': [cx + 21.5, y, cz + 12.5], 'layer': 0, 'strength': 1.0})
    return n


def fix(path):
    with open(path, encoding='utf-8') as f:
        scene = json.load(f)
    rng = random.Random(zlib.crc32(os.path.basename(path).encode()))
    count = {'stones': 0, 'cliffs': 0, 'taken out': 0, 'made smaller': 0}
    items = []
    for e in scene.get('dressing', []):
        k = kind(e['asset'])
        if k == 'away':
            count['taken out'] += 1
            continue
        if k == 'cliff':
            # As high as it was modelled; left out by the engine until the model is there.
            high = e.get('height', 5.0)
            e = {x: v for x, v in e.items() if x not in ('height', 'pitch')}
            e.update(asset=rng.choice(CLIFFS[:4]) if high < 9 else rng.choice(CLIFFS[:2] + CLIFFS[4:]), scale=1.0, sink=0.10)
            count['cliffs'] += 1
        elif k:
            lo, hi = AS_STONE[k]
            e = {x: v for x, v in e.items() if x != 'scale'}
            e.update(asset=rng.choice(STONES), height=round(rng.uniform(lo, hi), 2), sink=max(e.get('sink', 0.2), 0.22))
            count['stones'] += 1
        elif '_rock_' in e['asset'] and e.get('height', 0) > TALLEST_STONE:
            e['height'] = round(rng.uniform(1.5, TALLEST_STONE), 2)
            count['made smaller'] += 1
        items.append(e)
    if 'dressing' in scene:
        scene['dressing'] = items
    bad = {a['assetId'] for a in scene.get('customAssets', []) if kind(a.get('sourcePath', '')) and 'sliced_castle' not in path}
    if bad:
        before = len(scene['instances'])
        keep_at = []
        for i in scene['instances']:
            if i['assetId'] in bad:
                source = next(a['sourcePath'] for a in scene['customAssets'] if a['assetId'] == i['assetId'])
                k = kind(source)
                if k in AS_STONE:
                    t = i['transform']
                    keep_at.append({'asset': rng.choice(STONES), 'at': [round(t[12], 2), round(t[14], 2)], 'yaw': round(rng.uniform(0, 360), 1),
                                    'solid': False, 'height': round(rng.uniform(*AS_STONE[k]), 2), 'sink': 0.25})
        scene['instances'] = [i for i in scene['instances'] if i['assetId'] not in bad]
        scene['customAssets'] = [a for a in scene['customAssets'] if a['assetId'] not in bad]
        scene.setdefault('dressing', []).extend(keep_at)
        count['stones'] += len(keep_at)
        count['taken out'] += before - len(scene['instances']) - len(keep_at)
        if os.path.basename(path).startswith('open_world'):
            count['castle pieces'] = keep_on_the_hill(scene)
            count['church pieces'] = church_by_the_village(scene)
    if not any(count.values()):
        print('%-46s nothing to do' % os.path.basename(path))
        return
    if not os.path.exists(path + '.before_fix'):
        shutil.copyfile(path, path + '.before_fix')
    with open(path, 'w', encoding='utf-8', newline='\n') as f:
        json.dump(scene, f, indent=1)
        f.write('\n')
    print('%-46s %s' % (os.path.basename(path), ', '.join('%d %s' % (n, k) for k, n in count.items() if n)))


if __name__ == '__main__':
    for p in sys.argv[1:] or sorted(glob.glob(os.path.join(ROOT, 'projects', 'templates', '*.scene.json'))):
        if os.path.basename(p).split('.')[0] in ('horizon_landmarks', 'sliced_castle', 'stream_world', 'empty_flat'):
            continue  # these scenes are about those scans
        fix(p)
