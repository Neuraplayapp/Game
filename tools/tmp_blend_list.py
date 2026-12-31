import bpy
bpy.ops.wm.open_mainfile(filepath='D:/ASSETS/_extracted/medieval_houses/Modular Pieces.blend')
names = ['Wall_Bricks_Simple', 'Wall_Bricks_Door', 'Beam_Vertical', 'Beam_Horizontal_Simple', 'Beam_Roof',
         'Roof_Slate_Mid', 'Roof_Slate_End', 'Roof_Wood_Mid', 'Ridge_Slate_Mid', 'Ridge_Wood_Mid',
         'Gable_Wood_03', 'Gable_Plaster_03', 'Gable_Wood_02', 'Floor_1F_Stone', 'Floor_2F', 'Door_01',
         'Roof_Window_03', 'Stairs_Interior_A_02', 'Roof_Slate_Intersection']
for n in names:
    o = bpy.data.objects.get(n)
    if o is None:
        print('OBJ', n, 'MISSING')
        continue
    mw = o.matrix_world
    loc = mw.to_translation()
    rot = mw.to_euler()
    scl = mw.to_scale()
    import math
    print('OBJ %-26s loc=(%.2f %.2f %.2f) rot_deg=(%.1f %.1f %.1f) scale=(%.2f %.2f %.2f) parent=%s' % (
        n, loc.x, loc.y, loc.z, math.degrees(rot.x), math.degrees(rot.y), math.degrees(rot.z),
        scl.x, scl.y, scl.z, o.parent.name if o.parent else None))
