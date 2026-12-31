"""Strip the opaque MI_Hemlock_Caps primitive from the Unreal hemlock GLB packs.

The Unreal export carries a canopy "Caps" primitive (material MI_Hemlock_Caps,
alphaMode OPAQUE) that renders as huge flat brown sheets above every hemlock.
The real foliage lives on the MI_Hemlock_Atlas alpha-masked cards, so the caps
primitive is removed from the mesh JSON while the binary buffer stays intact.

Run: python tools/strip_hemlock_caps.py
"""
import glob
import json
import os
import struct

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def strip_glb(path):
    data = open(path, 'rb').read()
    magic, version, length = struct.unpack('<III', data[:12])
    if magic != 0x46546C67 or version != 2:
        raise SystemExit('not a glTF 2.0 GLB: %s' % path)
    json_len, json_type = struct.unpack('<II', data[12:20])
    if json_type != 0x4E4F534A:
        raise SystemExit('first chunk is not JSON: %s' % path)
    doc = json.loads(data[20:20 + json_len])
    rest = data[20 + json_len:]
    mats = [m.get('name', '') for m in doc.get('materials', [])]
    caps = {i for i, n in enumerate(mats) if n.lower().endswith('caps') or n.lower().endswith('_cap')}
    if not caps:
        return 0
    removed = 0
    for mesh in doc.get('meshes', []):
        keep = [p for p in mesh.get('primitives', []) if p.get('material') not in caps]
        removed += len(mesh.get('primitives', [])) - len(keep)
        mesh['primitives'] = keep
    if removed == 0:
        return 0
    json_bytes = json.dumps(doc, separators=(',', ':')).encode('utf-8')
    while len(json_bytes) % 4 != 0:
        json_bytes += b' '
    total = 12 + 8 + len(json_bytes) + len(rest)
    out = struct.pack('<III', magic, version, total)
    out += struct.pack('<II', len(json_bytes), json_type) + json_bytes + rest
    with open(path, 'wb') as f:
        f.write(out)
    return removed


def main():
    total = 0
    for path in sorted(glob.glob(os.path.join(ROOT, 'assets_src', 'packs', 'zzzz_ue_sm_hemlock_*', '*.glb'))):
        n = strip_glb(path)
        if n:
            print('stripped caps primitive:', os.path.relpath(path, ROOT), 'removed', n)
        total += n
    print('done, primitives removed:', total)


if __name__ == '__main__':
    main()
