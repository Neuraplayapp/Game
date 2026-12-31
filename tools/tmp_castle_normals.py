import bpy
import re
from mathutils import Vector
bpy.ops.wm.open_mainfile(filepath='D:/ASSETS/Castle+Build.blend')
for want in ['Tower Round (B)', 'Tower Top Round Extension', 'Small Tower']:
    for o in bpy.data.objects:
        if o.type == 'MESH' and re.sub(r'\.\d+$', '', o.name) == want:
            me = o.data
            bins = {}
            for p in me.polygons:
                if abs(p.normal.z) > 0.5:
                    continue
                c = p.center
                rad = Vector((c.x, c.y, 0.0))
                r = rad.length
                rb = round(r * 2) / 2
                key = (rb, 'out' if p.normal.dot(rad.normalized()) > 0 else 'in')
                mat = me.materials[p.material_index].name if me.materials else '?'
                k = (rb, key[1], mat)
                d = bins.setdefault(k, [0, 0.0])
                d[0] += 1
                d[1] += p.area
            print('N', want)
            for k in sorted(bins):
                print('   r=%.1f %s %-12s polys=%d area=%.2f' % (k[0], k[1], k[2], bins[k][0], bins[k][1]))
            break
