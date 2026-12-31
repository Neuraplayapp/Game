"""Parse the Medieval Houses Unity package example house prefabs into a JSON assembly list.

Output: build/tests/medieval_houses.json
  {"houses": {"House_01": [{"module": "Wall_Bricks_Simple", "pos": [x,y,z], "quat": [x,y,z,w], "scale": [sx,sy,sz], "fbx": "Wall/Wall_Bricks_Simple"}...]}}
Coordinates are Unity prefab local coordinates (Y up, left-handed, X as Unity shows the FBX).
"""
import json
import os
import re
import tarfile

PKG = 'D:/ASSETS/_extracted/medieval_houses/Unity Package - 2022.3/Medieval Houses - Modular.unitypackage'
OUT = 'build/tests/medieval_houses.json'
os.makedirs('build/tests', exist_ok=True)

tf = tarfile.open(PKG, 'r:gz')
members = {m.name: m for m in tf.getmembers()}
paths = {}
for k in [n[:-9] for n in members if n.endswith('/pathname')]:
    paths[k] = tf.extractfile(members[k + '/pathname']).read().decode('utf-8', 'replace').splitlines()[0]
guid_of = {k.split('/')[0]: v for k, v in paths.items()}
path_of = {v: k for k, v in guid_of.items()}


def asset(path):
    return tf.extractfile(members[path_of[path] + '/asset']).read().decode('utf-8', 'replace')


def parse_vec(txt, key, default):
    m = re.search(r'%s: \{([^}]*)\}' % key, txt)
    if not m:
        return default
    out = dict(default)
    for k, v in re.findall(r'(\w+):\s*(-?[\d.eE+-]+)', m.group(1)):
        out[k] = float(v)
    return out


# mesh guid -> fbx asset path (needed while parsing prefabs to skip collision-only meshes)
fbx_by_guid = {}
for guid, path in guid_of.items():
    if path.lower().endswith('.fbx'):
        fbx_by_guid[guid] = path

FBX_ROOT_FID = '-8679921383154817045'  # Unity's default root Transform fileID inside imported model files


def parse_mods(block):
    """Group m_Modifications by (target fileID, target guid). A PrefabInstance can override several
    targets (root transform, child transforms, renderer settings); each group must be applied to its own target."""
    mods = {}
    for m in re.finditer(r'- target: \{fileID: (-?\d+)(?:, guid: ([0-9a-f]+))?[^}]*\}\s*\n\s*propertyPath: (\S+)\s*\n\s*value: ([^\n]*?)\s*\n', block):
        fid, g, prop, val = m.group(1), m.group(2), m.group(3), m.group(4)
        mods.setdefault((fid, g), {})[prop] = val
    mp = re.search(r'm_TransformParent: \{fileID: (-?\d+)\}', block)
    src = re.search(r'm_SourcePrefab: \{fileID: \d+, guid: ([0-9a-f]+)', block)
    return {'mods': mods, 'parent': mp.group(1) if mp else None, 'src': src.group(1) if src else None}


def parse_prefab(path):
    txt = asset(path)
    blocks = txt.split('--- !u!')
    info = {'mesh': None, 'instances': [], 'transforms': {}, 'root_fid': None, 'mesh_go': None, 'mesh_local': None}
    mesh_pairs = []
    for b in blocks:
        if b.startswith('33 '):
            # Unity writes negative fileIDs for some FBX meshes (roofs, gables, floors, doors):
            # the old regex required digits only and silently dropped every one of those modules.
            go = re.search(r'm_GameObject: \{fileID: (-?\d+)\}', b)
            for m in re.finditer(r'm_Mesh: \{fileID: -?\d+, guid: ([0-9a-f]+)', b):
                mesh_pairs.append((m.group(1), go.group(1) if go else None))
        elif b.startswith('4 ') and ' stripped' not in b.split('\n', 1)[0]:
            fid = b.split('\n', 1)[0].split('&')[-1].strip()
            tr = parse_vec(b, 'm_LocalPosition', {'x': 0.0, 'y': 0.0, 'z': 0.0})
            rr = parse_vec(b, 'm_LocalRotation', {'x': 0.0, 'y': 0.0, 'z': 0.0, 'w': 1.0})
            fa = re.search(r'm_Father: \{fileID: (-?\d+)\}', b)
            go = re.search(r'm_GameObject: \{fileID: (-?\d+)\}', b)
            info['transforms'][fid] = {
                'pos': [tr.get('x', 0.0), tr.get('y', 0.0), tr.get('z', 0.0)],
                'quat': [rr.get('x', 0.0), rr.get('y', 0.0), rr.get('z', 0.0), rr.get('w', 1.0)],
                'father': fa.group(1) if fa else '0',
                'go': go.group(1) if go else None}
            if info['root_fid'] is None and info['transforms'][fid]['father'] == '0':
                info['root_fid'] = fid
        elif b.startswith('1001 '):
            inst = parse_mods(b)
            inst['_block'] = b
            info['instances'].append(inst)
    for g, gog in mesh_pairs:
        p = fbx_by_guid.get(g)
        if p and 'Collision' in p:
            continue
        info['mesh'] = g
        info['mesh_go'] = gog
        break
    if info['mesh'] is None and mesh_pairs:
        info['mesh'] = mesh_pairs[0][0]
        info['mesh_go'] = mesh_pairs[0][1]
    return info


def group_world(pr, fid):
    """Compose plain Transform parents up to the prefab root (identity at fileID 0)."""
    pos = [0.0, 0.0, 0.0]
    quat = [0.0, 0.0, 0.0, 1.0]
    seen = 0
    while fid and fid != '0' and fid in pr['transforms'] and seen < 8:
        tr = pr['transforms'][fid]
        qp = tr['quat']
        pp = qrot(qp, pos)
        pos = [tr['pos'][i] + pp[i] for i in range(3)]
        quat = qmul(qp, quat)
        fid = tr['father']
        seen += 1
    return pos, quat


# parse all prefabs
prefabs = {}
for guid, path in guid_of.items():
    if path.endswith('.prefab'):
        prefabs[guid] = parse_prefab(path)


def qmul(a, b):
    ax, ay, az, aw = a
    bx, by, bz, bw = b
    return [aw * bx + ax * bw + ay * bz - az * by,
            aw * by - ax * bz + ay * bw + az * bx,
            aw * bz + ax * by - ay * bx + az * bw,
            aw * bw - ax * bx - ay * by - az * bz]


def qrot(q, v):
    x, y, z, w = q
    vx, vy, vz = v
    tx = 2 * (y * vz - z * vy)
    ty = 2 * (z * vx - x * vz)
    tz = 2 * (x * vy - y * vx)
    return [vx + w * tx + (y * tz - z * ty),
            vy + w * ty + (z * tx - x * tz),
            vz + w * tz + (x * ty - y * tx)]


# --- mesh transform inside a prefab (root-space) and root Transform fileID per prefab
for guid, pr in prefabs.items():
    if pr['mesh_go'] is not None:
        for fid, tr in pr['transforms'].items():
            if tr['go'] == pr['mesh_go']:
                if fid == pr['root_fid']:
                    pr['mesh_local'] = ([0.0, 0.0, 0.0], [0.0, 0.0, 0.0, 1.0])
                else:
                    pr['mesh_local'] = group_world(pr, fid)
                break

root_cache = {}


def root_transform(guid, depth=0):
    """fileID of the root Transform that prefab-instance modifications of `guid` target."""
    if guid in root_cache:
        return root_cache[guid]
    res = None
    if depth < 8:
        pr = prefabs.get(guid)
        if pr is not None:
            if pr['root_fid'] is not None:
                res = pr['root_fid']
            else:
                nested = [i for i in pr['instances'] if i['src']]
                if len(nested) == 1:
                    res = root_transform(nested[0]['src'], depth + 1)
        elif guid in fbx_by_guid:
            res = FBX_ROOT_FID
    root_cache[guid] = res
    return res


def pick_transform(inst):
    """Apply only the modification group that targets the source prefab's root Transform."""
    src = inst['src']
    rt = root_transform(src) if src else None
    chosen = None
    if rt is not None:
        for (fid, g), props in inst['mods'].items():
            if fid == rt and (g is None or g == src):
                chosen = props
                break
    if chosen is None:
        for (fid, g), props in inst['mods'].items():
            if 'm_LocalPosition.x' in props:
                chosen = props
                break
    pos = [0.0, 0.0, 0.0]
    rot = [0.0, 0.0, 0.0, 1.0]
    scl = [1.0, 1.0, 1.0]
    if chosen:
        for prop, val in chosen.items():
            try:
                f = float(val)
            except ValueError:
                continue
            if prop == 'm_LocalPosition.x': pos[0] = f
            elif prop == 'm_LocalPosition.y': pos[1] = f
            elif prop == 'm_LocalPosition.z': pos[2] = f
            elif prop == 'm_LocalRotation.x': rot[0] = f
            elif prop == 'm_LocalRotation.y': rot[1] = f
            elif prop == 'm_LocalRotation.z': rot[2] = f
            elif prop == 'm_LocalRotation.w': rot[3] = f
            elif prop == 'm_LocalScale.x': scl[0] = f
            elif prop == 'm_LocalScale.y': scl[1] = f
            elif prop == 'm_LocalScale.z': scl[2] = f
    return {'pos': pos, 'quat': rot, 'scale': scl, 'parent': inst['parent'], 'src': src}


for guid, pr in prefabs.items():
    pr['instances'] = [pick_transform(i) for i in pr['instances']]


def module_name_of(path):
    return os.path.splitext(os.path.basename(path))[0]


def fbx_of(guid):
    p = fbx_by_guid.get(guid)
    if not p:
        return None
    parts = p.split('/')
    return parts[-2] + '/' + module_name_of(p) if len(parts) >= 2 else module_name_of(p)


def resolve(guid, pos, quat, scale, depth, out, parent_name):
    """Flatten a prefab (module) at a given transform into leaf mesh entries."""
    if depth > 6:
        return
    pr = prefabs.get(guid)
    if pr is None:
        # Model prefabs (Door_01) source their FBX directly by guid: treat as a leaf mesh.
        p = fbx_by_guid.get(guid)
        if p and 'Collision' not in p:
            parts = p.split('/')
            leaf = parts[-2] + '/' + module_name_of(p) if len(parts) >= 2 else module_name_of(p)
            out.append({'module': module_name_of(p), 'fbx': leaf, 'pos': [round(v, 4) for v in pos],
                        'quat': [round(v, 5) for v in quat], 'scale': [round(v, 4) for v in scale]})
        return
    if pr['mesh'] is not None:
        fx = fbx_of(pr['mesh'])
        if fx:
            ml = pr.get('mesh_local') or ([0.0, 0.0, 0.0], [0.0, 0.0, 0.0, 1.0])
            mpos = qrot(quat, ml[0])
            opos = [pos[i] + mpos[i] for i in range(3)]
            oquat = qmul(quat, ml[1])
            out.append({'module': parent_name, 'fbx': fx, 'pos': [round(v, 4) for v in opos],
                        'quat': [round(v, 5) for v in oquat], 'scale': [round(v, 4) for v in scale]})
    for inst in pr['instances']:
        if inst['src'] is None:
            continue
        ipos = [inst['pos'][i] * scale[i] for i in range(3)]
        rp = qrot(quat, ipos)
        npos = [pos[i] + rp[i] for i in range(3)]
        nquat = qmul(quat, inst['quat'])
        nscale = [scale[i] * inst['scale'][i] for i in range(3)]
        resolve(inst['src'], npos, nquat, nscale, depth + 1, out, parent_name)


houses = {}
for guid, path in sorted(guid_of.items(), key=lambda kv: kv[1]):
    if '/Houses (Examples)/House_' in path and path.endswith('.prefab'):
        name = module_name_of(path)
        pr = prefabs[guid]
        out = []
        for inst in pr['instances']:
            if inst['src'] is None:
                continue
            child_path = guid_of.get(inst['src'], '')
            cname = module_name_of(child_path)
            gpos, gquat = group_world(pr, inst['parent'] or '0')
            lp = qrot(gquat, inst['pos'])
            wpos = [gpos[i] + lp[i] for i in range(3)]
            wquat = qmul(gquat, inst['quat'])
            resolve(inst['src'], wpos, wquat, inst['scale'], 0, out, cname)
        houses[name] = out

# summary
for name, items in sorted(houses.items()):
    mods = sorted(set(i['module'] for i in items))
    print(name, 'instances', len(items), 'modules', len(mods), 'doors', sum(1 for i in items if i['module'].startswith('Door')))
all_mods = sorted(set(i['module'] for items in houses.values() for i in items))
print('all modules used:', len(all_mods))
print(' '.join(all_mods))
missing = sorted(set(i['fbx'] for items in houses.values() for i in items))
json.dump({'houses': houses}, open(OUT, 'w'), indent=0)
print('wrote', OUT)
