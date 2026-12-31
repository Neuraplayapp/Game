"""Print robust vertex extents (1st..99th percentile) of an imported glTF scene.

Usage: blender --background --python tools/scan_extent.py -- <scene.gltf> [more...]
"""
import sys
import bpy  # pyright: ignore[reportMissingImports]

files = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else []
for path in files:
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=path)
    xs, ys, zs = [], [], []
    for obj in bpy.context.scene.objects:
        if obj.type != 'MESH':
            continue
        mw = obj.matrix_world
        for v in obj.data.vertices:
            w = mw @ v.co
            xs.append(w.x)
            ys.append(w.y)
            zs.append(w.z)
    def pct(vals, q):
        s = sorted(vals)
        return s[min(len(s) - 1, max(0, int(q * (len(s) - 1))))]
    def report(label, a, b):
        print('[extent] %s %s x=[%.1f %.1f] y=[%.1f %.1f] z=[%.1f %.1f]' % (
            path.split('/')[-2], label, a[0], a[1], b[0], b[1], b[2], b[3]))
    report('all', (min(xs), max(xs)), (min(ys), max(ys), min(zs), max(zs)))
    report('p1-p99', (pct(xs, 0.01), pct(xs, 0.99)),
           (pct(ys, 0.01), pct(ys, 0.99), pct(zs, 0.01), pct(zs, 0.99)))
    report('p10-p90', (pct(xs, 0.10), pct(xs, 0.90)),
           (pct(ys, 0.10), pct(ys, 0.90), pct(zs, 0.10), pct(zs, 0.90)))
