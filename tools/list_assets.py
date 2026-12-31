"""Write a small text summary of the models in assets_src (no geometry or images are copied).

  python tools/list_assets.py                 -> asset_list.json
  python tools/list_assets.py hemlock fern    -> only folders whose path contains a word

For every .glb/.gltf: size, triangles, bounds, materials (transparency, colours, which textures
and their sizes), vertex colours, node names, bones and animation names.
"""
import json
import os
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def load(path):
    with open(path, 'rb') as f:
        head = f.read(20)
        if head[:4] == b'glTF':
            size = struct.unpack('<I', head[12:16])[0]
            return json.loads(f.read(size)), 28 + size
    return json.load(open(path, encoding='utf-8')), 0


def picture_size(path, start, doc, image):
    """Width and height from the first bytes of an embedded or external PNG/JPEG."""
    try:
        if 'bufferView' in image and start:
            view = doc['bufferViews'][image['bufferView']]
            with open(path, 'rb') as f:
                f.seek(start + view.get('byteOffset', 0))
                data = f.read(min(view['byteLength'], 400000))
        elif 'uri' in image and not image['uri'].startswith('data:'):
            with open(os.path.join(os.path.dirname(path), image['uri']), 'rb') as f:
                data = f.read(400000)
        else:
            return None
        if data[:4] == b'\x89PNG':
            return list(struct.unpack('>II', data[16:24])) + [{6: 'rgba', 4: 'gray+alpha'}.get(data[25], 'no alpha')]
        i = 2
        while data[:2] == b'\xff\xd8' and i + 9 < len(data):
            if data[i] != 0xFF:
                i += 1
            elif 0xC0 <= data[i + 1] <= 0xC3:
                h, w = struct.unpack('>HH', data[i + 5:i + 9])
                return [w, h, 'no alpha']
            else:
                i += 2 + struct.unpack('>H', data[i + 2:i + 4])[0]
    except (OSError, KeyError, struct.error, IndexError):
        pass
    return None


def describe(path):
    doc, start = load(path)
    acc = doc.get('accessors', [])
    images = [picture_size(path, start, doc, i) for i in doc.get('images', [])]

    def tex(ref):
        if not ref:
            return None
        source = doc['textures'][ref['index']].get('source')
        return {'image': source, 'size': images[source] if source is not None else None}

    materials = []
    for m in doc.get('materials', []):
        p = m.get('pbrMetallicRoughness', {})
        materials.append({
            'name': m.get('name'), 'alphaMode': m.get('alphaMode', 'OPAQUE'), 'alphaCutoff': m.get('alphaCutoff'),
            'doubleSided': m.get('doubleSided', False), 'baseColorFactor': p.get('baseColorFactor'),
            'roughness': p.get('roughnessFactor', 1), 'metallic': p.get('metallicFactor', 1),
            'baseColor': tex(p.get('baseColorTexture')), 'metallicRoughness': tex(p.get('metallicRoughnessTexture')),
            'normal': tex(m.get('normalTexture')), 'occlusion': tex(m.get('occlusionTexture')),
            'emissive': tex(m.get('emissiveTexture')), 'extensions': sorted(m.get('extensions', {}))})
    parts, lo, hi = [], [1e30] * 3, [-1e30] * 3
    for mesh in doc.get('meshes', []):
        for prim in mesh['primitives']:
            a = prim['attributes']
            pos = acc[a['POSITION']]
            count = acc[prim['indices']]['count'] if 'indices' in prim else pos['count']
            parts.append({'mesh': mesh.get('name'), 'triangles': count // 3, 'material': prim.get('material'),
                          'attributes': sorted(a)})
            lo = [min(x, y) for x, y in zip(lo, pos.get('min', lo))]
            hi = [max(x, y) for x, y in zip(hi, pos.get('max', hi))]
    nodes = doc.get('nodes', [])
    return {'megabytes': round(os.path.getsize(path) / 1e6, 2), 'triangles': sum(p['triangles'] for p in parts),
            'min': [round(v, 3) for v in lo], 'max': [round(v, 3) for v in hi], 'parts': parts, 'materials': materials,
            'nodes': [n.get('name') for n in nodes][:60],
            'bones': [[nodes[j].get('name') for j in s['joints']] for s in doc.get('skins', [])],
            'animations': [a.get('name') for a in doc.get('animations', [])]}


def main():
    words = [w.lower() for w in sys.argv[1:]]
    out = {}
    for folder, _, files in os.walk(os.path.join(ROOT, 'assets_src')):
        for name in sorted(files):
            path = os.path.join(folder, name)
            key = os.path.relpath(path, ROOT).replace('\\', '/')
            if not name.lower().endswith(('.glb', '.gltf')) or (words and not any(w in key.lower() for w in words)):
                continue
            try:
                out[key] = describe(path)
            except Exception as e:  # one odd file must not stop the list
                out[key] = {'error': '%s: %s' % (type(e).__name__, e)}
    target = os.path.join(ROOT, 'asset_list.json')
    with open(target, 'w', encoding='utf-8') as f:
        json.dump(out, f, indent=1)
    print('%d models listed in %s (%.0f KB)' % (len(out), target, os.path.getsize(target) / 1000))


if __name__ == '__main__':
    main()
