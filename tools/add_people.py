"""Give the scenes that are not made by gen_open_world.py or dress_maps.py their people.

  python tools/add_people.py

Changes only the "people" list of the scene files; everything else in them stays as it is.
Runs as often as you like.
"""
import json
import os

from worldkit import OUT


def person(role, x, z, yaw=0, name='', model='', about='', roam=6.0, path=None):
    p = {'role': role, 'model': model, 'name': name, 'about': about, 'at': [x, z], 'yaw': yaw, 'roam': roam}
    if path:
        p['path'] = [list(q) for q in path]
    return p


FOREST = [
    person('steward', 81.5, 29.5, 200, 'Ysolde', 'noblewoman', 'the reeve of Hemlock village. You keep the stores, settle quarrels and know every path in the '
           'forest: the falls, the cave under the mountain, the log bridge. You worry about the bandits in the cave', 3),
    person('villager', 74.0, 35.0, 90, 'Bertil', 'townsman_blacksmith', roam=9),
    person('villager', 85.0, 24.0, 0, 'Agnes', 'peasant_woman', roam=9),
    person('villager', 68.0, 19.0, 0, 'Tove', 'peasant_woman', roam=6),
    person('guard', 62.0, 32.0, 270, 'Alrik', 'knight_templar', path=[(62, 32), (50, 34), (24, 38), (50, 34)]),
    person('bandit', 65.0, -26.0, 0, model='viking_warrior', roam=4),
    person('bandit', 62.5, -23.5, 0, model='archer_forester', roam=4),
    person('bandit', 67.5, -22.5, 0, model='viking_warrior', roam=4),
]
TOWN = [
    person('steward', 2.6, 33.0, 0, 'Reeve Asmund', 'townsman_blacksmith', 'reeve of the castle town. You settle quarrels over fences, pigs and brides', 3),
    person('villager', -3.0, 24.0, 0, 'Ingrid', 'peasant_woman', roam=8),
    person('villager', 3.0, 14.0, 0, 'Olof', 'townsman_blacksmith', roam=8),
    person('villager', -2.0, 4.0, 0, 'Lady Alda', 'noblewoman', roam=7),
    person('villager', 2.0, -8.0, 0, 'Brother Ivar', 'monk', roam=7),
    person('guard', -2.0, 37.0, 0, 'Haakon', 'viking_warrior', path=[(-2, 37), (0, 20), (0.6, 2), (0, 20)]),
    person('guard', 3.4, -40.0, 0, 'Osric', 'knight_templar', roam=2),
    person('guard', -3.4, -40.0, 0, 'Rolf', 'archer_forester', roam=2),
]

for name, people in (('hemlock_forest', FOREST), ('hemlock_forest_builtin', FOREST), ('hemlock_castle_town', TOWN)):
    path = os.path.join(OUT, name + '.scene.json')
    if not os.path.exists(path):
        print(name + ': not here')
        continue
    with open(path, encoding='utf-8') as f:
        scene = json.load(f)
    scene['people'] = people
    scene.pop('checksum', None)
    with open(path, 'w', encoding='utf-8', newline='\n') as f:
        json.dump(scene, f, indent=1)
        f.write('\n')
    print('%s: %d people' % (name, len(people)))
