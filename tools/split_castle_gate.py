"""Split castle_gate.glb into a stone portal and two door leaves, so the gate opens.

The engine opens any asset whose name contains "door"; names ending in _door_l / _door_r
swing as a pair. This tool only needs the finished GLB, no Blender:

  python tools/split_castle_gate.py

Writes assets_src/packs/zzzzzzz_castle_gate_{portal,door_l,door_r}/ (they sort last, so no other
pack changes its id) and replaces the single gate
in the scene file with the three parts, in exactly the same place. Safe to run again.
"""
import json
import os
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PACKS = os.path.join('assets_src', 'packs')
SOURCE = 'zzzz_castle_gate'
PART = 'zzzzzzz_castle_gate_'
SCENE = os.path.join('projects', 'templates', 'hemlock_castle_town.scene.json')
FORMATS = {5121: ('B', 1), 5123: ('H', 2), 5125: ('I', 4), 5126: ('f', 4)}
WIDTH = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4}


def read_glb(path):
    raw = open(path, 'rb').read()
    size = struct.unpack('<I', raw[12:16])[0]
    return json.loads(raw[20:20 + size]), raw[28 + size:]


def accessor(doc, blob, index):
    a = doc['accessors'][index]
    view = doc['bufferViews'][a['bufferView']]
    fmt, size = FORMATS[a['componentType']]
    n = WIDTH[a['type']]
    start = view.get('byteOffset', 0) + a.get('byteOffset', 0)
    stride = view.get('byteStride', size * n)
    out = [struct.unpack_from('<%d%s' % (n, fmt), blob, start + i * stride) for i in range(a['count'])]
    return [v[0] for v in out] if n == 1 else out


def shells(positions, indices):
    """Connected part of every triangle."""
    ids, parent = {}, []

    def find(c):
        while parent[c] != c:
            parent[c] = parent[parent[c]]
            c = parent[c]
        return c

    def point(i):
        key = tuple(round(v, 4) for v in positions[i])
        if key not in ids:
            ids[key] = len(parent)
            parent.append(ids[key])
        return ids[key]

    corners = [point(i) for i in indices]
    for t in range(0, len(corners), 3):
        for k in (1, 2):
            parent[find(corners[t + k])] = find(corners[t])
    return [find(corners[t]) for t in range(0, len(corners), 3)]


def write_part(doc, blob, parts, name, folder):
    """parts: [(primitive, triangle numbers)]"""
    out = {k: doc[k] for k in ('asset', 'materials', 'textures', 'images', 'samplers') if k in doc}
    out = json.loads(json.dumps(out))
    data, views, accessors = bytearray(), [], []

    def view(payload, target=None):
        while len(data) % 4:
            data.append(0)
        v = {'buffer': 0, 'byteOffset': len(data), 'byteLength': len(payload)}
        if target:
            v['target'] = target
        data.extend(payload)
        views.append(v)
        return len(views) - 1

    lo, hi, primitives = [1e30] * 3, [-1e30] * 3, []
    for prim, triangles in parts:
        index = accessor(doc, blob, prim['indices'])
        used, order, new = {}, [], []
        for t in triangles:
            for i in index[t * 3:t * 3 + 3]:
                if i not in used:
                    used[i] = len(order)
                    order.append(i)
                new.append(used[i])
        attributes = {}
        for attr, acc in prim['attributes'].items():
            values = accessor(doc, blob, acc)
            source = doc['accessors'][acc]
            fmt = FORMATS[source['componentType']][0]
            picked = [values[i] for i in order]
            entry = {'bufferView': view(b''.join(struct.pack('<%d%s' % (len(v), fmt), *v) for v in picked), 34962),
                     'componentType': source['componentType'], 'count': len(picked), 'type': source['type']}
            if attr == 'POSITION':
                entry['min'] = [min(v[k] for v in picked) for k in range(3)]
                entry['max'] = [max(v[k] for v in picked) for k in range(3)]
                lo = [min(a, b) for a, b in zip(lo, entry['min'])]
                hi = [max(a, b) for a, b in zip(hi, entry['max'])]
            accessors.append(entry)
            attributes[attr] = len(accessors) - 1
        accessors.append({'bufferView': view(struct.pack('<%dI' % len(new), *new), 34963),
                          'componentType': 5125, 'count': len(new), 'type': 'SCALAR'})
        primitives.append({'attributes': attributes, 'indices': len(accessors) - 1, 'material': prim['material']})
    for image in out.get('images', []):
        v = doc['bufferViews'][image['bufferView']]
        start = v.get('byteOffset', 0)
        image['bufferView'] = view(blob[start:start + v['byteLength']])
    out.update(scene=0, scenes=[{'nodes': [0]}], nodes=[{'mesh': 0, 'name': name}],
               meshes=[{'name': name, 'primitives': primitives}], accessors=accessors, bufferViews=views,
               buffers=[{'byteLength': len(data)}])
    text = json.dumps(out, separators=(',', ':')).encode()
    text += b' ' * (-len(text) % 4)
    data += b'\0' * (-len(data) % 4)
    os.makedirs(folder, exist_ok=True)
    with open(os.path.join(folder, name.lstrip('z_') + '.glb'), 'wb') as f:
        f.write(struct.pack('<III', 0x46546C67, 2, 28 + len(text) + len(data)))
        f.write(struct.pack('<II', len(text), 0x4E4F534A) + text)
        f.write(struct.pack('<II', len(data), 0x004E4942) + data)
    return lo, hi


def main():
    source = os.path.join(ROOT, PACKS, SOURCE)
    doc, blob = read_glb(os.path.join(source, 'castle_gate.glb'))
    groups = {'portal': [], 'door_l': [], 'door_r': []}
    glo, ghi = [1e30] * 3, [-1e30] * 3
    for prim in doc['meshes'][0]['primitives']:
        positions = accessor(doc, blob, prim['attributes']['POSITION'])
        index = accessor(doc, blob, prim['indices'])
        glo = [min(a, min(p[k] for p in positions)) for k, a in enumerate(glo)]
        ghi = [max(a, max(p[k] for p in positions)) for k, a in enumerate(ghi)]
        count = len(index) // 3
        if 'stone' in doc['materials'][prim['material']]['name'].lower():
            groups['portal'].append((prim, list(range(count))))
            continue
        shell = shells(positions, index)
        side = {}
        for t in range(count):
            side.setdefault(shell[t], []).append(sum(positions[i][0] for i in index[t * 3:t * 3 + 3]))
        middle = 0.5 * (glo[0] + ghi[0])
        left = [t for t in range(count) if sum(side[shell[t]]) / (3 * len(side[shell[t]])) < middle]
        chosen = set(left)
        groups['door_l'].append((prim, left))
        groups['door_r'].append((prim, [t for t in range(count) if t not in chosen]))

    meta = json.load(open(os.path.join(source, SOURCE + '.meta.json')))
    made = {}
    for part, content in groups.items():
        name = PART + part
        folder = os.path.join(ROOT, PACKS, name)
        lo, hi = write_part(doc, blob, [c for c in content if c[1]], name, folder)
        m = dict(meta, supportTag='structure' if part == 'portal' else 'door', destructible=True,
                 mass=0.0 if part == 'portal' else 420.0, source='tools/split_castle_gate.py')
        json.dump(m, open(os.path.join(folder, name + '.meta.json'), 'w'), indent=2)
        # The engine centres every import on its bounds.
        made[name] = [0.5 * (lo[k] + hi[k]) - 0.5 * (glo[k] + ghi[k]) for k in range(3)]
        print('%s: %d triangles' % (name, sum(len(c[1]) for c in content)))

    path = os.path.join(ROOT, SCENE)
    if '--no-scene' in sys.argv or not os.path.exists(path):
        return
    text = open(path, encoding='utf-8').read()
    scene = json.loads(text)
    gate = next(a for a in scene['customAssets'] if a['sourcePath'].replace('\\', '/').endswith(SOURCE + '/castle_gate.glb'))
    old = [i for i in scene['instances'] if i['assetId'] == gate['assetId']]
    if not old:
        print('scene already uses the split gate')
        return
    next_asset = max(a['assetId'] for a in scene['customAssets']) + 1
    next_id = max(int(i['id']) for i in scene['instances']) + 1
    for name, shift in made.items():
        base = '%s/%s/' % (PACKS.replace('\\', '/'), name)
        scene['customAssets'].append({'assetId': next_asset, 'sourcePath': base + name.lstrip('z_') + '.glb',
                                      'metaPath': base + name + '.meta.json', 'unitScale': 1.0})
        for inst in old:
            new = json.loads(json.dumps(inst))
            m = new['transform']
            for row in range(3):
                m[12 + row] += sum(m[col * 4 + row] * shift[col] for col in range(3))
            new.update(id=str(next_id), assetId=next_asset)
            scene['instances'].append(new)
            next_id += 1
        next_asset += 1
    scene['instances'] = [i for i in scene['instances'] if i['assetId'] != gate['assetId']]
    with open(path, 'w', encoding='utf-8', newline='\n') as f:
        json.dump(scene, f, indent=2)
        f.write('\n')
    print('scene updated: the gate now opens with E')


if __name__ == '__main__':
    main()
