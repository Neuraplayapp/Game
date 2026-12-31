import bpy
bpy.ops.wm.open_mainfile(filepath='D:/ASSETS/_extracted/medieval_houses/Modular Pieces.blend')
names = ['Roof_Slate_Mid', 'Roof_Slate_End', 'Roof_Slate_Intersection', 'Ridge_Slate_Mid', 'Ridge_Slate_End',
         'Gable_Wood_03', 'Gable_Plaster_03', 'Beam_Roof', 'Beam_Vertical', 'Beam_Horizontal_Simple',
         'Wall_Bricks_Simple', 'Wall_Bricks_Window_02', 'Floor_1F_Stone', 'Floor_2F', 'Door_01', 'Roof_Wood_Mid', 'Ridge_Wood_Mid']
for nm in names:
    o = bpy.data.objects.get(nm)
    if o is None or o.type != 'MESH':
        print('MISSING', nm)
        continue
    xs = [v.co.x for v in o.data.vertices]
    ys = [v.co.y for v in o.data.vertices]
    zs = [v.co.z for v in o.data.vertices]
    print('B', nm, 'loc', tuple(round(v, 1) for v in o.location),
          'min', (round(min(xs), 2), round(min(ys), 2), round(min(zs), 2)),
          'max', (round(max(xs), 2), round(max(ys), 2), round(max(zs), 2)), 'n', len(xs))
