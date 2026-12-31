"""Repack the two Unreal log packs from the clean LOD4 glTF exports.

The LOD1 log exports are unwelded triangle soups with 325k vertices, which the
engine renders shredded into giant brown spikes. LOD4 is a solid 20k-triangle
mesh with the same bounds and textures, so it replaces LOD1 inside the existing
zzzz_ue_sm_log_lod1 / zzzz_ue_sm_log_mossy_lod1 packs (asset ids stay valid).

Run: python tools/repack_hemlock_logs.py
"""
import json
import os

import pack_hemlock_ue as P

ROOT = P.ROOT
PAIRS = [
    ('SM_Log_LOD4', 'zzzz_ue_sm_log_lod1', 'sm_log_lod1.glb'),
    ('SM_Log_Mossy_LOD4', 'zzzz_ue_sm_log_mossy_lod1', 'sm_log_mossy_lod1.glb'),
]


def main():
    manifest = json.load(open(P.MANIFEST))
    for src_name, folder, file_name in PAIRS:
        src = os.path.join(P.SRC, src_name + '.glb')
        dst_dir = os.path.join(P.PACKS, folder)
        dst = os.path.join(dst_dir, file_name)
        dims, mn, mx, tris = P.process_glb(src, dst)
        manifest[folder] = {
            'glb': os.path.relpath(dst, ROOT).replace('\\', '/'),
            'dims': [round(v, 3) for v in dims],
            'min': [round(v, 3) for v in mn],
            'max': [round(v, 3) for v in mx],
            'tris': tris,
            'size_mb': round(os.path.getsize(dst) / 1e6, 2),
        }
        print('repacked', folder, 'from', src_name, 'tris', tris, 'dims', manifest[folder]['dims'])
    json.dump(manifest, open(P.MANIFEST, 'w'), indent=1)
    print('updated', P.MANIFEST)


if __name__ == '__main__':
    main()
