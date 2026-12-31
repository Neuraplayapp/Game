#!/usr/bin/env python3
"""Headless Blender 5.3 slicer for large photogrammetry scans.

Turns a monolithic scan (eastnor_castle, mar_saba_monastery,
st_giles_cripplegate, or any glTF/GLB) into capped, convex-collidable
structural chunks wired for the engine's lazy loader and BFS collapse:

  blender --background --python tools/fracture_scan.py -- \
      --src assets_src/imported_scans/mar_saba_monastery/scene.gltf \
      --id mar_saba_monastery --out-dir assets_src/imported_scans \
      --size 40 --grid 3,2,2 --inner-textures assets_src/textures/ashlar_stone \
      --texcap 1024 --max-chunk-tris 20000

Steps: import + join, normalise scale so the horizontal extent equals --size
metres, centre XZ and ground minY = 0, slice faces into an NX x NY x NZ grid of
chunks by face centroid (no slow booleans on multi-million-tri scans), solidify
every chunk to a closed volume with the engine PBR inner material on the new
rim/inner faces, decimate to --max-chunk-tris, and export each chunk as
<out-dir>/sliced_<id>_cXX/sliced_<id>_cXX.glb plus a summary JSON.
"""
import json
import os
import sys

import bpy  # pyright: ignore[reportMissingImports]
import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))


def parse_args():
    argv = sys.argv
    if '--' in argv:
        argv = argv[argv.index('--') + 1:]
    class A:
        src = ''
        id = 'scan'
        out_dir = 'assets_src/imported_scans'
        size = 40.0
        grid = '3,2,2'
        inner_textures = 'assets_src/textures/ashlar_stone'
        texcap = 1024
        max_chunk_tris = 20000
        thickness = 0.0
        uv_tile = 2.0
    a = A()
    i = 0
    while i < len(argv):
        k = argv[i]
        if k == '--src': a.src = argv[i + 1]; i += 2
        elif k == '--id': a.id = argv[i + 1]; i += 2
        elif k == '--out-dir': a.out_dir = argv[i + 1]; i += 2
        elif k == '--size': a.size = float(argv[i + 1]); i += 2
        elif k == '--grid': a.grid = argv[i + 1]; i += 2
        elif k == '--inner-textures': a.inner_textures = argv[i + 1]; i += 2
        elif k == '--texcap': a.texcap = int(argv[i + 1]); i += 2
        elif k == '--max-chunk-tris': a.max_chunk_tris = int(argv[i + 1]); i += 2
        elif k == '--thickness': a.thickness = float(argv[i + 1]); i += 2
        elif k == '--uv-tile': a.uv_tile = float(argv[i + 1]); i += 2
        else: i += 1
    return a


def prep_tex(path, cap, tmpdir):
    if not os.path.exists(path):
        return None
    try:
        img = bpy.data.images.load(os.path.abspath(path), check_existing=False)
        w, h = img.size
        if max(w, h) <= cap:
            bpy.data.images.remove(img)
            return os.path.abspath(path)
        scale = float(cap) / float(max(w, h))
        nw, nh = max(1, int(w * scale)), max(1, int(h * scale))
        img.scale(nw, nh)
        os.makedirs(tmpdir, exist_ok=True)
        out = os.path.join(tmpdir, os.path.splitext(os.path.basename(path))[0] + '_cap%d.jpg' % cap)
        img.filepath_raw = os.path.abspath(out)
        img.file_format = 'JPEG'
        img.save()
        bpy.data.images.remove(img)
        return os.path.abspath(out)
    except Exception as e:
        print('[fracture_scan] prep_tex failed', path, e)
        return os.path.abspath(path)


def resize_loaded_images(cap):
    for img in list(bpy.data.images):
        try:
            w, h = img.size
            if w == 0 or h == 0 or max(w, h) <= cap:
                continue
            src = bpy.path.abspath(img.filepath)
            if not src or not os.path.exists(src):
                continue
            out = os.path.splitext(src)[0] + '_cap%d.jpg' % cap
            scale = float(cap) / float(max(w, h))
            nw, nh = max(1, int(w * scale)), max(1, int(h * scale))
            img.scale(nw, nh)
            img.filepath_raw = out
            img.file_format = 'JPEG'
            img.save()
            img.filepath = out
            img.reload()
        except Exception as e:
            print('[fracture_scan] image cap skipped:', img.name, e)


def make_inner_material(tex_dir, cap, tmpdir):
    mat = bpy.data.materials.new('scan_inner_ashlar')
    mat.use_nodes = True
    nt = mat.node_tree
    nt.nodes.clear()
    out = nt.nodes.new('ShaderNodeOutputMaterial')
    bsdf = nt.nodes.new('ShaderNodeBsdfPrincipled')
    nt.links.new(bsdf.outputs['BSDF'], out.inputs['Surface'])
    bsdf.inputs['Roughness'].default_value = 0.88
    albedo = prep_tex(os.path.join(tex_dir, 'albedo.jpg'), cap, tmpdir) or prep_tex(os.path.join(tex_dir, 'albedo.png'), cap, tmpdir)
    normal = prep_tex(os.path.join(tex_dir, 'normal.jpg'), cap, tmpdir) or prep_tex(os.path.join(tex_dir, 'normal.png'), cap, tmpdir)
    if albedo:
        t = nt.nodes.new('ShaderNodeTexImage')
        t.image = bpy.data.images.load(albedo, check_existing=True)
        nt.links.new(t.outputs['Color'], bsdf.inputs['Base Color'])
    if normal:
        n = nt.nodes.new('ShaderNodeTexImage')
        n.image = bpy.data.images.load(normal, check_existing=True)
        n.image.colorspace_settings.name = 'Non-Color'
        nm = nt.nodes.new('ShaderNodeNormalMap')
        nt.links.new(n.outputs['Color'], nm.inputs['Color'])
        nt.links.new(nm.outputs['Normal'], bsdf.inputs['Normal'])
    rough = prep_tex(os.path.join(tex_dir, 'roughness.jpg'), cap, tmpdir)
    if rough:
        r = nt.nodes.new('ShaderNodeTexImage')
        r.image = bpy.data.images.load(rough, check_existing=True)
        r.image.colorspace_settings.name = 'Non-Color'
        nt.links.new(r.outputs['Color'], bsdf.inputs['Roughness'])
    return mat


def make_surface_material(src_mat, cap, tmpdir, tag):
    """Clean Principled material using the scan's baseColor image capped to
    `cap` px. Packed glTF images are scaled in memory and saved once so every
    chunk embeds a small 1K copy instead of the full 8K scan texture."""
    mat = bpy.data.materials.new('surface_' + tag)
    mat.use_nodes = True
    nt = mat.node_tree
    nt.nodes.clear()
    out = nt.nodes.new('ShaderNodeOutputMaterial')
    bsdf = nt.nodes.new('ShaderNodeBsdfPrincipled')
    nt.links.new(bsdf.outputs['BSDF'], out.inputs['Surface'])
    bsdf.inputs['Roughness'].default_value = 0.86
    bsdf.inputs['Metallic'].default_value = 0.0
    img = None
    if src_mat is not None and src_mat.use_nodes:
        for n in src_mat.node_tree.nodes:
            if n.type == 'BSDF_PRINCIPLED':
                inp = n.inputs.get('Base Color')
                if inp is not None and inp.is_linked:
                    sn = inp.links[0].from_node
                    if sn.type == 'TEX_IMAGE' and sn.image is not None:
                        img = sn.image
                        break
            elif n.type == 'TEX_IMAGE' and n.image is not None and img is None:
                img = n.image
    if img is not None:
        try:
            w, h = img.size
            os.makedirs(tmpdir, exist_ok=True)
            out_path = os.path.abspath(os.path.join(tmpdir, tag + '_surface_cap%d.jpg' % cap))
            if max(w, h) > cap and w > 0 and h > 0:
                sc = float(cap) / float(max(w, h))
                img.scale(max(1, int(w * sc)), max(1, int(h * sc)))
            img.filepath_raw = out_path
            img.file_format = 'JPEG'
            img.save()
            print('[fracture_scan] surface texture', tag, w, 'x', h, '->', tuple(img.size), '->', out_path)
            # Drop the original packed image so the exporter embeds the capped file,
            # not the stale 8K packed buffer, then load a fresh image from disk.
            if src_mat is not None and src_mat.use_nodes:
                for n in src_mat.node_tree.nodes:
                    if n.type == 'TEX_IMAGE' and n.image is img:
                        n.image = None
            try:
                img.user_clear()
                bpy.data.images.remove(img)
            except Exception:
                pass
            t = nt.nodes.new('ShaderNodeTexImage')
            t.image = bpy.data.images.load(out_path, check_existing=False)
            nt.links.new(t.outputs['Color'], bsdf.inputs['Base Color'])
        except Exception as e:
            print('[fracture_scan] surface texture cap failed', e)
            bsdf.inputs['Base Color'].default_value = (0.55, 0.52, 0.48, 1.0)
    else:
        bsdf.inputs['Base Color'].default_value = (0.55, 0.52, 0.48, 1.0)
    return mat


def main():
    args = parse_args()
    grid = [int(v) for v in args.grid.split(',')]
    nx, ny, nz = grid[0], grid[1], grid[2]
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=os.path.abspath(args.src))
    meshes = [o for o in bpy.context.scene.objects if o.type == 'MESH']
    if not meshes:
        print('[fracture_scan] no meshes')
        sys.exit(2)
    bpy.ops.object.select_all(action='DESELECT')
    for o in meshes:
        o.select_set(True)
    bpy.context.view_layer.objects.active = meshes[0]
    if len(meshes) > 1:
        bpy.ops.object.join()
    obj = bpy.context.view_layer.objects.active
    # Triangulate for uniform numpy slicing
    tri = obj.modifiers.new('tri', 'TRIANGULATE')
    bpy.ops.object.modifier_apply(modifier=tri.name)
    bpy.context.view_layer.update()

    # World-space vertex array (handles import parent/scale nesting)
    me = obj.data
    nv = len(me.vertices)
    verts = np.zeros(nv * 3, dtype=np.float32)
    me.vertices.foreach_get('co', verts)
    verts = verts.reshape(-1, 3).astype(np.float64)
    mw = np.array(obj.matrix_world, dtype=np.float64)
    verts = verts @ mw[:3, :3].T + mw[:3, 3]

    # Normalise: horizontal extent -> args.size, centre XY, ground Z min = 0
    vmin = verts.min(axis=0)
    vmax = verts.max(axis=0)
    horiz = max(vmax[0] - vmin[0], vmax[1] - vmin[1], 1e-6)
    scale = args.size / horiz
    verts[:, 0] = (verts[:, 0] - (vmin[0] + vmax[0]) * 0.5) * scale
    verts[:, 1] = (verts[:, 1] - (vmin[1] + vmax[1]) * 0.5) * scale
    verts[:, 2] = (verts[:, 2] - vmin[2]) * scale
    norm_size = (vmax - vmin) * scale
    print('[fracture_scan] normalised size', tuple(round(float(v), 2) for v in norm_size), 'scale', round(scale, 5))

    out_root = os.path.join(args.out_dir, 'sliced_' + args.id + '_tex')
    os.makedirs(out_root, exist_ok=True)
    inner_mat = make_inner_material(args.inner_textures, args.texcap, out_root)

    me = obj.data
    nloops = len(me.loops)
    lv = np.zeros(nloops, dtype=np.int32)
    me.loops.foreach_get('vertex_index', lv)
    npoly = len(me.polygons)
    starts = np.zeros(npoly, dtype=np.int32)
    me.polygons.foreach_get('loop_start', starts)
    tris = lv[starts[:, None] + np.array([0, 1, 2], dtype=np.int32)]
    # Source UVs per triangle corner (needed so exported materials reference UV0)
    tri_uvs = None
    if len(me.uv_layers) > 0:
        uvflat = np.zeros(nloops * 2, dtype=np.float32)
        me.uv_layers.active.data.foreach_get('uv', uvflat)
        uvflat = uvflat.reshape(-1, 2)
        tri_uvs = uvflat[starts[:, None] + np.array([0, 1, 2], dtype=np.int32)]
    centers = verts[tris].mean(axis=1)
    gmin = verts.min(axis=0)
    gmax = verts.max(axis=0)
    gsize = np.maximum(gmax - gmin, 1e-6)
    bins = np.clip(((centers - gmin) / gsize * np.array([nx, ny, nz])).astype(np.int32),
                   [0, 0, 0], [nx - 1, ny - 1, nz - 1])
    cell_id = bins[:, 0] * (ny * nz) + bins[:, 1] * nz + bins[:, 2]

    src_mat = None
    for m in me.materials:
        if m is not None:
            src_mat = m
            break
    if src_mat is None:
        src_mat = bpy.data.materials.new('scan_surface')
        src_mat.use_nodes = True
        nt = src_mat.node_tree
        nt.nodes.clear()
        out = nt.nodes.new('ShaderNodeOutputMaterial')
        bsdf = nt.nodes.new('ShaderNodeBsdfPrincipled')
        nt.links.new(bsdf.outputs['BSDF'], out.inputs['Surface'])
        bsdf.inputs['Base Color'].default_value = (0.55, 0.53, 0.50, 1.0)
        bsdf.inputs['Roughness'].default_value = 0.9
    surface_mat = make_surface_material(src_mat, args.texcap, out_root, args.id)

    diag = float(np.linalg.norm(gsize))
    thickness = args.thickness if args.thickness > 0 else max(0.15, 0.022 * diag)
    summary = {'id': args.id, 'src': args.src, 'grid': [nx, ny, nz], 'targetSize': args.size,
               'appliedScale': scale, 'thickness': thickness, 'texcap': args.texcap, 'chunks': []}

    chunk_no = 0
    for ix in range(nx):
        for iy in range(ny):
            for iz in range(nz):
                cid = ix * (ny * nz) + iy * nz + iz
                face_mask = cell_id == cid
                face_count = int(face_mask.sum())
                if face_count < 8:
                    continue
                sub = tris[face_mask]
                uniq, inv = np.unique(sub, return_inverse=True)
                cverts = verts[uniq]
                cfaces = inv.reshape(-1, 3)
                cmesh = bpy.data.meshes.new('chunk_%02d' % chunk_no)
                cmesh.from_pydata(cverts.tolist(), [], cfaces.tolist())
                cmesh.update()
                uvl = cmesh.uv_layers.new(name='UVMap')
                if tri_uvs is not None:
                    cuv = tri_uvs[face_mask].reshape(-1, 2).astype(np.float32)
                else:
                    # No source UVs: box-project in metres so texel density is uniform
                    p = cverts[cfaces]
                    fn = np.cross(p[:, 1] - p[:, 0], p[:, 2] - p[:, 0])
                    ax = np.argmax(np.abs(fn), axis=1)
                    cuv = np.zeros((len(cfaces), 3, 2), dtype=np.float32)
                    for a in range(3):
                        axm = ax == a
                        if a == 0:
                            cuv[axm, :, 0] = p[axm, :, 2] / args.uv_tile
                            cuv[axm, :, 1] = p[axm, :, 1] / args.uv_tile
                        elif a == 1:
                            cuv[axm, :, 0] = p[axm, :, 0] / args.uv_tile
                            cuv[axm, :, 1] = p[axm, :, 2] / args.uv_tile
                        else:
                            cuv[axm, :, 0] = p[axm, :, 0] / args.uv_tile
                            cuv[axm, :, 1] = p[axm, :, 1] / args.uv_tile
                    cuv = cuv.reshape(-1, 2)
                uvl.data.foreach_set('uv', cuv.reshape(-1))
                cmat = surface_mat.copy()
                cmat.name = 'chunk_surface_%02d' % chunk_no
                cmesh.materials.append(cmat)
                cmesh.materials.append(inner_mat)
                cobj = bpy.data.objects.new('sliced_%s_c%02d' % (args.id, chunk_no), cmesh)
                bpy.context.collection.objects.link(cobj)
                bpy.ops.object.select_all(action='DESELECT')
                cobj.select_set(True)
                bpy.context.view_layer.objects.active = cobj
                # Solidify + cap with inner material on the new inner/rim faces
                sol = cobj.modifiers.new('solidify', 'SOLIDIFY')
                sol.thickness = thickness
                sol.offset = -1.0
                sol.use_rim = True
                sol.use_rim_only = False
                sol.material_offset = 1
                sol.material_offset_rim = 1
                try:
                    bpy.ops.object.modifier_apply(modifier=sol.name)
                except Exception as e:
                    print('[fracture_scan] solidify failed', chunk_no, e)
                tris_now = len(cobj.data.polygons)
                if tris_now > args.max_chunk_tris:
                    dec = cobj.modifiers.new('dec', 'DECIMATE')
                    dec.ratio = max(0.05, float(args.max_chunk_tris) / float(tris_now))
                    bpy.ops.object.modifier_apply(modifier=dec.name)
                # World-scale box UVs on inner/rim faces (material slot 1) so the
                # engine PBR stone shows uniform texel density on capped cuts.
                cme = cobj.data
                cuvl = cme.uv_layers.active
                if cuvl is not None:
                    tile = max(0.25, float(args.uv_tile))
                    uvdata = cuvl.data
                    for poly in cme.polygons:
                        if poly.material_index != 1:
                            continue
                        n = poly.normal
                        ax = 0 if abs(n.x) >= abs(n.y) and abs(n.x) >= abs(n.z) else (1 if abs(n.y) >= abs(n.z) else 2)
                        for li in poly.loop_indices:
                            co = cme.vertices[cme.loops[li].vertex_index].co
                            if ax == 0:
                                uvdata[li].uv = (co.z / tile, co.y / tile)
                            elif ax == 1:
                                uvdata[li].uv = (co.x / tile, co.z / tile)
                            else:
                                uvdata[li].uv = (co.x / tile, co.y / tile)
                name = 'sliced_%s_c%02d' % (args.id, chunk_no)
                out_dir = os.path.join(args.out_dir, name)
                os.makedirs(out_dir, exist_ok=True)
                out_glb = os.path.join(out_dir, name + '.glb')
                bpy.ops.export_scene.gltf(
                    filepath=os.path.abspath(out_glb), export_format='GLB', use_selection=True,
                    export_apply=True, export_yup=True, export_materials='EXPORT',
                    export_image_format='AUTO', export_jpeg_quality=90,
                    export_texcoords=True, export_normals=True, export_tangents=False)
                co2 = np.zeros(len(cobj.data.vertices) * 3, dtype=np.float32)
                cobj.data.vertices.foreach_get('co', co2)
                co2 = co2.reshape(-1, 3)
                mn2 = [float(v) for v in co2.min(axis=0)]
                mx2 = [float(v) for v in co2.max(axis=0)]
                summary['chunks'].append({
                    'index': chunk_no, 'asset': name, 'file': name + '.glb',
                    'tris': len(cobj.data.polygons),
                    'boundsMin': [round(v, 3) for v in mn2],
                    'boundsMax': [round(v, 3) for v in mx2],
                    'tier': iz,
                    'grounded': bool(iz == 0),
                })
                meta = {
                    'colliderType': 'convex',
                    'mass': 900.0 if iz == 0 else 500.0,
                    'friction': 0.85,
                    'restitution': 0.02,
                    'destructible': True,
                    'snapGridMeters': 1.0,
                    'supportTag': 'foundation' if iz == 0 else 'structure',
                    'breakStageAssetId': '',
                    'slicedScanId': args.id,
                    'slicedChunkIndex': chunk_no,
                    'slicedTier': iz,
                    'grounded': bool(iz == 0),
                    'material': {'porosity': 0.0, 'pomScaleOverride': -1.0, 'isFoliageOrFabric': False},
                }
                with open(os.path.join(out_dir, name + '.meta.json'), 'w', encoding='utf-8') as mf:
                    json.dump(meta, mf, indent=2)
                print('[fracture_scan]', name, 'tris', len(cobj.data.polygons),
                      'min', [round(float(v), 2) for v in mn2], 'max', [round(float(v), 2) for v in mx2])
                bpy.data.objects.remove(cobj, do_unlink=True)
                chunk_no += 1
    summary['chunkCount'] = len(summary['chunks'])
    with open(os.path.join(args.out_dir, '_sliced_%s.json' % args.id), 'w', encoding='utf-8') as f:
        json.dump(summary, f, indent=2)
    print('[fracture_scan] DONE', args.id, 'chunks', summary['chunkCount'])


if __name__ == '__main__':
    main()
