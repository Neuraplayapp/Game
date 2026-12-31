import bpy
import re
bpy.ops.wm.open_mainfile(filepath='D:/ASSETS/Castle+Build.blend')
for c in bpy.data.collections:
    names = sorted(set(re.sub(r'\.\d+$', '', o.name) for o in c.objects if o.type == 'MESH'))
    if names:
        print('C', c.name, '|', ' ; '.join(names))
