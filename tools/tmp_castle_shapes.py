import bpy
import re
from mathutils import Vector
bpy.ops.wm.open_mainfile(filepath='D:/ASSETS/Castle+Build.blend')
want = ['Castle Wall Building Block Straight', 'Castle Wall Block (B)', 'Castle Wall Building Block Angle', 'Castle Wall Slit (B)',
        'Tower Round (B)', 'Tower Round (S)', 'Tower Square (B)', 'Tower Square (S)', 'Tower Top Round Extension',
        'Tower Top Round Stone', 'Tower Top Square Blocks', 'Tower Top Square Stone', 'Tower Top Square Wood',
        'Roof Castle Tower Round Cone', 'Roof Castle Tower Square Pyramid', 'Tower Roof (L) Stone', 'Tower Roof (L) Wood',
        'Tower Roof (S) Wood', 'Castle Tower Roof Corner', 'Castle Gate', 'Castle Entrance Drawbridge Gate', 'Small Tower',
        'Small Tower Extention', 'Wall Plank x 4', 'Wall Plank Half X 4', 'Chimney Brick', 'Moat Bridge',
        'Wooden Walkway Bridge', 'Stone Stair Steps', 'Castle Wall Stairs']
seen = set()
for o in bpy.data.objects:
    if o.type != 'MESH':
        continue
    base = re.sub(r'\.\d+$', '', o.name)
    if base not in want or base in seen:
        continue
    seen.add(base)
    vs = [Vector(v.co) for v in o.data.vertices]
    mn = [round(min(v[i] for v in vs), 2) for i in range(3)]
    mx = [round(max(v[i] for v in vs), 2) for i in range(3)]
    print('S %-38s loc=(%.1f %.1f %.1f) localmin=%s localmax=%s' % (base, o.location.x, o.location.y, o.location.z, mn, mx))
    # profile zmax per x bin and per y bin (local)
    def prof(axis, label):
        bins = {}
        for v in vs:
            k = round(v[axis] * 2) / 2
            bins[k] = max(bins.get(k, -1e9), v.z)
        ks = sorted(bins)
        step = max(1, len(ks) // 9)
        print('     %s:' % label, ' '.join('%.1f:%.1f' % (k, bins[k]) for k in ks[::step]))
    prof(0, 'xprof')
    prof(1, 'yprof')
print('MISSING', [w for w in want if w not in seen])
