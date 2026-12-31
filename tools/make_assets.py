"""Every generated model in a list -> game-ready, photoreal, in one run.

    blender --background --factory-startup --python tools/make_assets.py -- generated/list.json

list.json, paths relative to the list:
[
  {"file": "gilded_sallet.glb", "name": "knight_gilded_sallet", "slot": "head", "item": "iron_helm"},
  {"file": "cuirass.glb", "name": "knight_cuirass", "slot": "chest", "item": "steel_cuirass", "placed": true},
  {"file": "barrel.glb", "name": "oak_barrel", "size": 0.95, "mass": 40}
]
With "slot": worn armour. Without: a prop, "size" is its longest side in metres.
Optional: character, yaw, lift, scale, bone, placed, tris, bake, mass, detail (texels per metre).
Finished pieces are skipped until their source changes; --again redoes all.
"""
import json
import math
import os
import sys
import traceback

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bpy
from mathutils import Matrix, Vector
import rig_armour as rig

KNIGHT = 'assets_src/rigged/knight_templar/knight_templar.glb'


def worn(e, source):
    argv = ['--character', e.get('character', KNIGHT), '--piece', source, '--name', e['name'],
            '--slot', e['slot'], '--item', e['item'], '--tris', str(e.get('tris', 50000)),
            '--bake', str(e.get('bake', -1)), '--detail', str(e.get('detail', 2400)), '--yaw', str(e.get('yaw', 0)),
            '--size', str(e.get('scale', 1)), '--lift', str(e.get('lift', 0)), '--bone', e.get('bone', '')]
    sys.argv = ['rig_armour', '--'] + argv + (['--placed'] if e.get('placed') else [])
    rig.main()


def prop(e, source, folder):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    parts = [o for o in rig.bring_in(source) if o.type == 'MESH']
    if not parts:
        raise SystemExit('no mesh in the file')
    for o in parts:
        rig.to_world(o)
    rig.only(*parts)
    if len(parts) > 1:
        bpy.ops.object.join()
    high = bpy.context.view_layer.objects.active
    high.data.transform(Matrix.Rotation(math.radians(e.get('yaw', 0)), 4, 'Z'))
    lo, hi = rig.box([v.co for v in high.data.vertices])
    foot = Vector(((lo.x + hi.x) / 2, (lo.y + hi.y) / 2, lo.z))  # stands on the ground, centred
    high.data.transform(Matrix.Scale(e['size'] / max(hi - lo), 4) @ Matrix.Translation(-foot))
    area = sum(p.area for p in high.data.polygons)
    low = rig.lighter(high, e.get('tris') or int(min(max(30000 * math.sqrt(area), 6000), 100000)))
    low.name = low.data.name = e['name']
    size = e.get('bake') or rig.texture_size(low, e.get('detail', 1500))
    rig.bake_shape(high, low, size)
    os.makedirs(folder, exist_ok=True)
    rig.only(low)
    bpy.ops.export_scene.gltf(filepath=os.path.abspath(os.path.join(folder, e['name'] + '.glb')),
                              export_format='GLB', use_selection=True, export_animations=False, export_yup=True)
    meta = {'colliderType': 'box', 'mass': float(e.get('mass', 0)), 'friction': 0.6, 'restitution': 0.05,
            'destructible': bool(e.get('destructible', True)), 'snapGridMeters': 0.25, 'supportTag': 'structure',
            'breakStageAssetId': '', 'maxTriangles': 0, 'maxTextureSize': size}
    with open(os.path.join(folder, e['name'] + '.meta.json'), 'w', encoding='utf-8', newline='\n') as f:
        json.dump(meta, f, indent=2)


def main():
    argv = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else sys.argv[1:]
    again = '--again' in argv
    listing = os.path.abspath(next(a for a in argv if not a.startswith('--')))
    with open(listing, encoding='utf-8') as f:
        entries = json.load(f)
    failed = []
    for i, e in enumerate(entries):
        name = e.get('name', '?')
        try:
            source = os.path.join(os.path.dirname(listing), e['file'])
            if not os.path.isfile(source):
                raise SystemExit('no file ' + source)
            folder = os.path.join('assets_src', 'rigged' if 'slot' in e else 'packs', name)
            done = os.path.join(folder, name + '.glb')
            if not again and os.path.exists(done) and os.path.getmtime(done) > os.path.getmtime(source):
                continue
            print('[make] %d/%d %s' % (i + 1, len(entries), name), flush=True)
            worn(e, source) if 'slot' in e else prop(e, source, folder)
        except (Exception, SystemExit) as why:  # one bad model does not stop the night's run
            if not isinstance(why, SystemExit):
                traceback.print_exc()
            failed.append('%s: %s' % (name, why))
    print('[make] %d of %d without errors' % (len(entries) - len(failed), len(entries)))
    for line in failed:
        print('[make] FAILED ' + line)


if __name__ == '__main__':
    main()
