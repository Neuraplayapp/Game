import bpy, sys, os

def probe(path):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.fbx(filepath=path)
    print('==', os.path.basename(path))
    for o in bpy.data.objects:
        if o.type != 'MESH':
            continue
        me = o.data
        print('  mesh', o.name, 'polys', len(me.polygons), 'uvs', [l.name for l in me.uv_layers])
        for i, m in enumerate(me.materials):
            if m is None:
                continue
            polys = [p for p in me.polygons if p.material_index == i]
            if not polys:
                continue
            tris = sum(len(p.vertices) - 2 for p in polys)
            ys = [me.vertices[vi].co.y for p in polys for vi in p.vertices]
            info = '  mat %-18s polys=%5d tris=%5d y=%.2f..%.2f' % (m.name, len(polys), tris, min(ys), max(ys))
            if me.uv_layers:
                us = []
                vs = []
                for p in polys:
                    for li in p.loop_indices:
                        uv = me.uv_layers[0].data[li].uv
                        us.append(uv[0]); vs.append(uv[1])
                info += ' uv u=%.2f..%.2f v=%.2f..%.2f' % (min(us), max(us), min(vs), max(vs))
            print(info)

for name in ['SK_Dwarf_Body.fbx', 'SK_Dwarf_Hair.fbx', 'SK_Dwarf_Pants.fbx', 'SK_Dwarf_Boots.fbx', 'SK_Dwarf_Belt.fbx', 'SK_Dwarf_Bag.fbx', 'SK_Dwarf_fabric.fbx', 'SK_Dwarf_Bracelet1.fbx', 'SK_Dwarf_Bracelet2.fbx']:
    probe(os.path.join('D:/ASSETS/dwarf/separated', name))
