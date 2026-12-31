import bpy
bpy.ops.wm.open_mainfile(filepath='D:/ASSETS/_extracted/medieval_houses/Modular Pieces.blend')
for nm in ['Roof_Slate_Mid', 'Roof_Slate_End', 'Ridge_Slate_Mid', 'Gable_Plaster_03', 'Beam_Roof', 'Ridge_Slate_End']:
    o = bpy.data.objects[nm]
    vs = [v.co for v in o.data.vertices]
    zmax = max(vs, key=lambda v: v.z)
    zmin = min(vs, key=lambda v: v.z)
    xmin = min(vs, key=lambda v: v.x)
    xmax = max(vs, key=lambda v: v.x)
    print('P', nm, 'top', tuple(round(c, 2) for c in zmax), 'bottom', tuple(round(c, 2) for c in zmin),
          'xmin_v', tuple(round(c, 2) for c in xmin), 'xmax_v', tuple(round(c, 2) for c in xmax))
    # coarse profile: z range for x bins
    bins = {}
    for v in vs:
        k = round(v.x * 2) / 2
        lo, hi = bins.get(k, (9e9, -9e9))
        bins[k] = (min(lo, v.z), max(hi, v.z))
    print('   prof', ' '.join('%s:[%.1f,%.1f]' % (k, v[0], v[1]) for k, v in sorted(bins.items())))
