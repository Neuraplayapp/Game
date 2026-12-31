"""Compact dump of a prefab: transforms, mesh guids, prefab instances with all target groups."""
import re
import sys
import tarfile

PKG = 'D:/ASSETS/_extracted/medieval_houses/Unity Package - 2022.3/Medieval Houses - Modular.unitypackage'
want = sys.argv[1] if len(sys.argv) > 1 else 'Door_01.prefab'
tf = tarfile.open(PKG, 'r:gz')
members = {m.name: m for m in tf.getmembers()}
paths = {}
for k in [n[:-9] for n in members if n.endswith('/pathname')]:
    paths[k] = tf.extractfile(members[k + '/pathname']).read().decode('utf-8', 'replace').splitlines()[0]
guid_of = {k.split('/')[0]: v for k, v in paths.items()}
path_of = {v: k for k, v in guid_of.items()}
cand = [p for p in path_of if p.endswith('/' + want) or p == want]
want = cand[0]
txt = tf.extractfile(members[path_of[want] + '/asset']).read().decode('utf-8', 'replace')
print('FILE', want)
for b in txt.split('--- !u!'):
    head = b.split('\n', 1)[0].strip()
    if b.startswith('4 '):
        m = re.search(r'm_LocalRotation: \{([^}]*)\}', b)
        p = re.search(r'm_LocalPosition: \{([^}]*)\}', b)
        fa = re.search(r'm_Father: \{fileID: (-?\d+)\}', b)
        print('TR', head.split('&')[-1].strip().replace(' stripped', 'S'), 'father', fa.group(1) if fa else '?',
              'pos', p.group(1) if p else 'STRIPPED', 'rot', m.group(1) if m else '')
    elif b.startswith('33 '):
        for m in re.finditer(r'm_Mesh: \{fileID: -?\d+, guid: ([0-9a-f]+)', b):
            print('MESH', guid_of.get(m.group(1), m.group(1)))
    elif b.startswith('1001 '):
        src = re.search(r'm_SourcePrefab: \{fileID: \d+, guid: ([0-9a-f]+)', b)
        mp = re.search(r'm_TransformParent: \{fileID: (-?\d+)\}', b)
        print('INST ->', guid_of.get(src.group(1), '?') if src else '?', 'parent', mp.group(1) if mp else '0')
        groups = {}
        for m in re.finditer(r'- target: \{fileID: (-?\d+)[^}]*\}\s*\n\s*propertyPath: (\S+)\s*\n\s*value: ([^\n]*?)\s*\n', b):
            groups.setdefault(m.group(1), []).append(m.group(2) + '=' + m.group(3))
        for t, kv in groups.items():
            print('   tgt', t, ' '.join(kv))
