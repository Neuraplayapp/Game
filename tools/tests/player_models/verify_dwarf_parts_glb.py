"""Verify the modular dwarf GLB set: shared skeleton, labelled metas, triangle counts.

Run: python tools/tests/player_models/verify_dwarf_parts_glb.py
Exit 0 PASS, 1 FAIL. Prints one line per piece plus a summary.
"""
import json
import os
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
RIGGED = os.path.join(ROOT, 'assets_src', 'rigged')
EXPECTED = {
    'dwarf': {},
    'dwarf_hair': {'equipSlot': 'head', 'partCategory': 'hair', 'defaultEquipped': True},
    'dwarf_pants': {'equipSlot': 'legs', 'partCategory': 'armor', 'defaultEquipped': True},
    'dwarf_boots': {'equipSlot': 'feet', 'partCategory': 'armor'},
    'dwarf_belt': {'equipSlot': 'waist', 'partCategory': 'armor'},
    'dwarf_bracelet_1': {'equipSlot': 'shoulders', 'partCategory': 'armor'},
    'dwarf_bracelet_2': {'equipSlot': 'hands', 'partCategory': 'armor'},
    'dwarf_bag': {'equipSlot': 'back', 'partCategory': 'armor'},
    'dwarf_fabric': {'equipSlot': 'chest', 'partCategory': 'armor'},
    'dwarf_warpaint': {'equipSlot': '', 'partCategory': 'paint', 'defaultEquipped': False},
}


def read_glb_json(path):
    with open(path, 'rb') as f:
        magic, version, length = struct.unpack('<4sII', f.read(12))
        if magic != b'glTF' or version != 2:
            raise ValueError('not a glTF 2.0 GLB: %s' % path)
        chunk_len, chunk_type = struct.unpack('<II', f.read(8))
        if chunk_type != 0x4E4F534A:
            raise ValueError('first GLB chunk is not JSON: %s' % path)
        return json.loads(f.read(chunk_len).decode('utf-8'))


failures = []
joint_ref = None
joint_ref_name = None
for name, meta_expect in EXPECTED.items():
    d = os.path.join(RIGGED, name)
    glb = os.path.join(d, name + '.glb')
    meta_path = os.path.join(d, name + '.meta.json')
    if not os.path.isfile(glb) or not os.path.isfile(meta_path):
        failures.append('%s: missing glb or meta' % name)
        continue
    g = read_glb_json(glb)
    nodes = g.get('nodes', [])
    skins = g.get('skins', [])
    if not skins:
        failures.append('%s: no skin' % name)
        continue
    joints = [nodes[j].get('name', '?') for j in skins[0].get('joints', [])]
    if joint_ref is None:
        joint_ref, joint_ref_name = joints, name
    elif joints != joint_ref:
        failures.append('%s: joint order differs from %s' % (name, joint_ref_name))
    tris = 0
    skinned_prims = 0
    for mesh in g.get('meshes', []):
        for prim in mesh.get('primitives', []):
            attrs = prim.get('attributes', {})
            if 'JOINTS_0' in attrs and 'WEIGHTS_0' in attrs:
                skinned_prims += 1
            idx = prim.get('indices')
            if idx is not None:
                tris += g['accessors'][idx]['count'] // 3
    meta = json.load(open(meta_path, encoding='utf-8'))
    ok = True
    if skinned_prims == 0:
        failures.append('%s: no skinned primitives' % name)
        ok = False
    if not meta.get('rigged') or not meta.get('proceduralHumanoid'):
        failures.append('%s: meta rigged/proceduralHumanoid not set' % name)
        ok = False
    if meta.get('animLibrary') is not False:
        failures.append('%s: meta animLibrary must be false (procedural rig)' % name)
        ok = False
    for k, v in meta_expect.items():
        if meta.get(k) != v:
            failures.append('%s: meta %s=%r expected %r' % (name, k, meta.get(k), v))
            ok = False
    if name != 'dwarf':
        if meta.get('character') != 'dwarf' or meta.get('itemId') != name:
            failures.append('%s: meta character/itemId labels missing' % name)
            ok = False
        if not meta.get('displayName'):
            failures.append('%s: meta displayName missing' % name)
            ok = False
    print('%-18s joints=%d tris=%6d prims=%d meta=%s %s' % (
        name, len(joints), tris, len(g.get('meshes', [])),
        meta.get('equipSlot', 'body'), 'OK' if ok else 'FAIL'))

if failures:
    for f in failures:
        print('FAIL:', f)
    print('RESULT FAIL failures=%d -> FAIL' % len(failures))
    sys.exit(1)
print('RESULT pieces=%d joints=%d shared_skeleton=1 -> PASS' % (len(EXPECTED), len(joint_ref or [])))
