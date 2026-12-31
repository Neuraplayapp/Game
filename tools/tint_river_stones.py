"""Give the mh_pebbles pack a damp grey river-stone tint.

The UE 'Pebbles' export ships a neutral light-grey Rock_C albedo with factor 1.0;
under the warm low sun it reads as cream 'biscuit' blobs on the banks. A cool,
darker baseColorFactor turns it into wet grey river pebbles that sit naturally in
the soil. Run once after rebuilding the pack: python tools/tint_river_stones.py
"""
import json
import os
import struct

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TINTS = {
    'zzzz_mh_pebbles': [0.42, 0.45, 0.50, 1.0],
    # compact river/outcrop rock packs: neutral Rock_C albedo reads pale blue-white under
    # the warm low sun; a cool damp-stone factor seats them in the wet banks and bed
    'zzzz_mh_rock_01': [0.56, 0.58, 0.62, 1.0],
    'zzzz_mh_rock_02': [0.56, 0.58, 0.62, 1.0],
}


def patch_glb_tint(path, tint):
    data = open(path, 'rb').read()
    magic, ver, total = struct.unpack('<III', data[:12])
    jlen, jtype = struct.unpack('<II', data[12:20])
    doc = json.loads(data[20:20 + jlen])
    rest = data[20 + jlen:]
    for mat in doc.get('materials', []):
        mat.setdefault('pbrMetallicRoughness', {})['baseColorFactor'] = tint
    js = json.dumps(doc, separators=(',', ':')).encode('utf-8')
    while len(js) % 4:
        js += b' '
    out = struct.pack('<III', magic, ver, 12 + 8 + len(js) + len(rest)) + \
        struct.pack('<II', len(js), jtype) + js + rest
    open(path, 'wb').write(out)


def main():
    for folder, tint in TINTS.items():
        pack_dir = os.path.join(ROOT, 'assets_src', 'packs', folder)
        glbs = [f for f in os.listdir(pack_dir) if f.endswith('.glb')]
        for g in glbs:
            p = os.path.join(pack_dir, g)
            patch_glb_tint(p, tint)
            print('tinted', folder, g, tint)


if __name__ == '__main__':
    main()
