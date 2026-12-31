# Unreal Editor (5.8) python commandlet script: export every Hemlock Forest static mesh to GLB
# and dump the placement transforms of each level (including foliage instances) to layout.json.
# Run: UnrealEditor-Cmd.exe HemlockForest.uproject -run=pythonscript -script=tools/ue_export_hemlock.py
import json
import os
import time

import unreal

FORCE = os.environ.get('HEMLOCK_FORCE', '0') == '1'
SKIP_LAYOUT = os.environ.get('HEMLOCK_SKIP_LAYOUT', '0') == '1'
OUT = 'D:/ASSETS/_extracted/hemlock_export'
GLB_DIR = OUT + '/glb'
os.makedirs(GLB_DIR, exist_ok=True)
LOG = OUT + '/ue_export.log'


def log(msg):
    line = '[ue_export] ' + str(msg)
    unreal.log(line)
    try:
        with open(LOG, 'a') as f:
            f.write(line + '\n')
    except Exception:
        pass


def export_meshes():
    opts = unreal.GLTFExportOptions()
    for prop, val in (('bake_material_inputs', unreal.GLTFMaterialBakeMode.USE_MESH_DATA),
                      ('export_source_model', True)):
        try:
            opts.set_editor_property(prop, val)
        except Exception as e:
            log('option %s not set: %s' % (prop, e))
    paths = unreal.EditorAssetLibrary.list_assets('/Game/Hemlock_Forest/Meshes', recursive=True)
    log('assets under Meshes: %d' % len(paths))
    done = []
    for p in paths:
        try:
            a = unreal.EditorAssetLibrary.load_asset(p)
        except Exception as e:
            log('load fail %s %s' % (p, e))
            continue
        if not isinstance(a, unreal.StaticMesh):
            continue
        name = a.get_name()
        glb = GLB_DIR + '/' + name + '.glb'
        if not FORCE and os.path.exists(glb) and os.path.getsize(glb) > 1000:
            done.append(name)
            continue
        t0 = time.time()
        try:
            unreal.GLTFExporter.export_to_gltf(a, glb, opts, set())
            ok = os.path.exists(glb)
            log('mesh %s -> %s (%d KB, %.1fs)' % (name, 'ok' if ok else 'FAIL', (os.path.getsize(glb) // 1024) if ok else 0, time.time() - t0))
            if ok:
                done.append(name)
        except Exception as e:
            log('export fail %s: %s' % (name, e))
    return done


def tr_to_dict(t):
    try:
        tr = t.translation
        ro = t.rotation
        sc = t.scale3d
        return ([round(tr.x, 3), round(tr.y, 3), round(tr.z, 3)],
                [round(ro.x, 5), round(ro.y, 5), round(ro.z, 5), round(ro.w, 5)],
                [round(sc.x, 4), round(sc.y, 4), round(sc.z, 4)])
    except Exception as e:
        log('transform fail %s' % e)
        return None


def collect_actors():
    actors = None
    try:
        eas = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
        if eas is not None:
            actors = eas.get_all_level_actors()
    except Exception as e:
        log('EditorActorSubsystem fail %s' % e)
    if not actors:
        actors = unreal.EditorLevelLibrary.get_all_level_actors()
    return actors


def export_levels():
    maps = ['/Game/Hemlock_Forest/Levels/HemlockForest_Scene',
            '/Game/Hemlock_Forest/Levels/HemlockForest_SceneEdir',
            '/Game/Hemlock_Forest/Levels/L_Overview']
    levels = {}
    for m in maps:
        short = m.split('/')[-1]
        t0 = time.time()
        try:
            world = unreal.EditorLoadingAndSavingUtils.load_map(m)
        except Exception as e:
            log('load_map fail %s %s' % (m, e))
            continue
        actors = collect_actors()
        log('map %s loaded: %d actors (%.1fs)' % (short, len(actors or []), time.time() - t0))
        items = []
        kinds = {}
        for a in actors or []:
            try:
                comps = a.get_components_by_class(unreal.StaticMeshComponent)
            except Exception:
                comps = []
            for c in comps:
                try:
                    mesh = c.static_mesh
                except Exception:
                    mesh = None
                if mesh is None:
                    continue
                mname = mesh.get_name()
                is_ism = isinstance(c, unreal.InstancedStaticMeshComponent)
                if is_ism:
                    try:
                        cnt = c.get_instance_count()
                    except Exception:
                        cnt = 0
                    kinds[mname] = kinds.get(mname, 0) + cnt
                    for i in range(cnt):
                        t = None
                        try:
                            t = c.get_instance_transform(i, True)
                        except Exception:
                            try:
                                t = c.get_instance_transform(i)
                            except Exception:
                                t = None
                        if t is None:
                            continue
                        d = tr_to_dict(t)
                        if d:
                            items.append({'m': mname, 't': d[0], 'q': d[1], 's': d[2], 'i': 1})
                else:
                    kinds[mname] = kinds.get(mname, 0) + 1
                    try:
                        t = c.get_world_transform()
                    except Exception:
                        t = None
                    d = tr_to_dict(t) if t is not None else None
                    if d:
                        items.append({'m': mname, 't': d[0], 'q': d[1], 's': d[2], 'i': 0})
        levels[short] = items
        log('map %s items %d kinds %s' % (short, len(items), sorted(kinds.items(), key=lambda kv: -kv[1])[:12]))
    json.dump({'levels': levels}, open(OUT + '/layout.json', 'w'))
    log('wrote layout.json')


log('start')
done = export_meshes()
log('meshes exported: %d %s' % (len(done), done))
if not SKIP_LAYOUT:
    export_levels()
log('done')
