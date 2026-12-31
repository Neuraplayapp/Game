"""Scan all prefabs: report PrefabInstances with transform mods on more than one target,
and check which target matches the source prefab root transform."""
import re
import tarfile

PKG = 'D:/ASSETS/_extracted/medieval_houses/Unity Package - 2022.3/Medieval Houses - Modular.unitypackage'
tf = tarfile.open(PKG, 'r:gz')
members = {m.name: m for m in tf.getmembers()}
paths = {}
for k in [n[:-9] for n in members if n.endswith('/pathname')]:
    paths[k] = tf.extractfile(members[k + '/pathname']).read().decode('utf-8', 'replace').splitlines()[0]
guid_of = {k.split('/')[0]: v for k, v in paths.items()}
path_of = {v: k for k, v in guid_of.items()}

prefab_txt = {}
for guid, path in guid_of.items():
    if path.endswith('.prefab'):
        prefab_txt[guid] = tf.extractfile(members[path_of[path] + '/asset']).read().decode('utf-8', 'replace')

root_tid = {}
for guid, txt in prefab_txt.items():
    for b in txt.split('--- !u!'):
        if b.startswith('4 '):
            fa = re.search(r'm_Father: \{fileID: (-?\d+)\}', b)
            if fa and fa.group(1) == '0' and 'stripped' not in b:
                root_tid[guid] = b.split('\n', 1)[0].split('&')[-1].strip()
                break

multi = 0
mismatch = 0
total = 0
for guid, txt in prefab_txt.items():
    if 'Houses (Examples)' not in guid_of[guid] and '/Prefabs/' not in guid_of[guid]:
        continue
    for b in txt.split('--- !u!'):
        if not b.startswith('1001 '):
            continue
        src = re.search(r'm_SourcePrefab: \{fileID: \d+, guid: ([0-9a-f]+)', b)
        if not src:
            continue
        srcg = src.group(1)
        targets = {}
        for m in re.finditer(r'- target: \{fileID: (-?\d+)(?:, guid: ([0-9a-f]+))?[^}]*\}\s*\n\s*propertyPath: (\S+)\s*\n\s*value: ([^\n]*?)\s*\n', b):
            prop = m.group(3)
            if prop.startswith(('m_LocalPosition', 'm_LocalRotation', 'm_LocalScale')):
                targets.setdefault((m.group(1), m.group(2)), []).append(prop)
        total += 1
        if len(targets) > 1:
            multi += 1
            print('MULTI', guid_of[guid].split('/')[-1], '->', guid_of.get(srcg, '?').split('/')[-1], list(targets.keys()), root_tid.get(srcg))
        if len(targets) == 1:
            (tid, tg) = list(targets.keys())[0]
            if tid != root_tid.get(srcg, 'NO_ROOT'):
                mismatch += 1
                print('NONROOT', guid_of[guid].split('/')[-1], '->', guid_of.get(srcg, '?').split('/')[-1], 'target', tid, 'guid', tg, 'root', root_tid.get(srcg))
print('total instances', total, 'multi', multi, 'nonroot', mismatch)
