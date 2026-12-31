"""Build colour-graded foliage variants from the Unreal Hemlock Forest packs.

Each variant copies one pack GLB, re-grades its base-colour textures (deep
lush green, golden autumn, fresh spring) while preserving alpha masks, and
downsamples every embedded image to 512 px so the extra packs stay light.
Writes assets_src/packs/zzzz_ue_<name>_<variant>/ and
build/tests/foliage_variants.json (same schema as hemlock_ue_assets.json).

Run: python tools/make_foliage_variants.py
"""
import io
import json
import os
import struct

import numpy as np
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PACKS = os.path.join(ROOT, 'assets_src', 'packs')
SRC_MANIFEST = os.path.join(ROOT, 'build', 'tests', 'hemlock_ue_assets.json')
OUT_MANIFEST = os.path.join(ROOT, 'build', 'tests', 'foliage_variants.json')
MAX_TEX = 512

GRADES = {
    'lush': {'gain': (0.62, 0.88, 0.58), 'sat': 1.14, 'gamma': 1.06, 'bright': 0.96},
    'gold': {'gain': (1.26, 1.00, 0.50), 'sat': 1.12, 'gamma': 1.00, 'bright': 1.00},
    'spring': {'gain': (1.02, 1.12, 0.62), 'sat': 1.10, 'gamma': 1.00, 'bright': 1.04},
    'dark': {'gain': (0.52, 0.70, 0.50), 'sat': 1.06, 'gamma': 1.10, 'bright': 0.92},
}

# source pack key -> variant names
SPECS = [
    ('zzzz_ue_sm_fern_1a', ['lush', 'gold']),
    ('zzzz_ue_sm_fern_1a_cluster1', ['lush']),
    ('zzzz_ue_sm_grass', ['lush', 'gold']),
    ('zzzz_ue_sm_talldrygrass', ['spring']),
    ('zzzz_ue_sm_nettle', ['lush']),
    ('zzzz_ue_sm_clovers', ['spring']),
    ('zzzz_ue_sm_eldenplant_02', ['gold', 'lush']),
    ('zzzz_ue_sm_plantcover_01', ['lush']),
    ('zzzz_ue_sm_vibirnum', ['gold']),
]


def grade_image(img, grade):
    rgba = img.convert('RGBA')
    arr = np.asarray(rgba, dtype=np.float32) / 255.0
    rgb = arr[..., :3] * np.array(grade['gain'], dtype=np.float32)
    lum = rgb @ np.array([0.30, 0.59, 0.11], dtype=np.float32)
    rgb = lum[..., None] + (rgb - lum[..., None]) * grade['sat']
    rgb = np.clip(rgb, 0.0, 1.0) ** grade['gamma'] * grade['bright']
    arr[..., :3] = np.clip(rgb, 0.0, 1.0)
    out = Image.fromarray((arr * 255.0 + 0.5).astype(np.uint8), 'RGBA')
    return out


def fit_image(img, max_size=MAX_TEX):
    w, h = img.size
    m = max(w, h)
    if m > max_size:
        s = max_size / float(m)
        img = img.resize((max(1, int(round(w * s))), max(1, int(round(h * s)))), Image.LANCZOS)
    return img


def rebuild_glb(data, grade):
    magic, ver, total = struct.unpack_from('<III', data, 0)
    off = 12
    chunks = []
    while off < total:
        clen, ctype = struct.unpack_from('<II', data, off)
        chunks.append([ctype, bytearray(data[off + 8:off + 8 + clen])])
        off += 8 + clen
    jchunk = next(c for c in chunks if c[0] == 0x4E4F534A)
    bchunk = next(c for c in chunks if c[0] == 0x004E4942)
    j = json.loads(bytes(jchunk[1]).decode('utf-8'))
    binc = bchunk[1]
    views = j.get('bufferViews', [])
    images = j.get('images', [])
    textures = j.get('textures', [])
    base_color_images = set()
    for mat in j.get('materials', []):
        pbr = mat.get('pbrMetallicRoughness') or {}
        bct = pbr.get('baseColorTexture')
        if bct is not None:
            ti = bct.get('index')
            if ti is not None and ti < len(textures):
                si = textures[ti].get('source')
                if si is not None:
                    base_color_images.add(si)
    new_view_bytes = {}
    for ii, im in enumerate(images):
        bv = im.get('bufferView')
        if bv is None or bv >= len(views) or im.get('mimeType') != 'image/png':
            continue
        v = views[bv]
        o = v.get('byteOffset', 0)
        bs = binc[o:o + v['byteLength']]
        try:
            pim = Image.open(io.BytesIO(bytes(bs)))
            pim.load()
        except Exception as exc:
            print('  skip image', ii, exc)
            continue
        if ii in base_color_images:
            pim = grade_image(pim, grade)
        pim = fit_image(pim)
        buf = io.BytesIO()
        pim.save(buf, format='PNG', optimize=True)
        new_view_bytes[bv] = buf.getvalue()
        im['mimeType'] = 'image/png'
    # Repack every bufferView sequentially with 4-byte alignment.
    out_bin = bytearray()
    for bi, v in enumerate(views):
        if bi in new_view_bytes:
            raw = new_view_bytes[bi]
        else:
            o = v.get('byteOffset', 0)
            raw = bytes(binc[o:o + v['byteLength']])
        while len(out_bin) % 4:
            out_bin.append(0)
        v['byteOffset'] = len(out_bin)
        v['byteLength'] = len(raw)
        out_bin += raw
    while len(out_bin) % 4:
        out_bin.append(0)
    j['buffers'] = [{'byteLength': len(out_bin)}]
    jchunk[1] = bytearray(json.dumps(j, separators=(',', ':')).encode('utf-8'))
    while len(jchunk[1]) % 4:
        jchunk[1].append(0x20)
    bchunk[1] = out_bin
    out = bytearray(struct.pack('<III', magic, 2, 12 + sum(8 + len(c[1]) for c in chunks)))
    for ctype, cdata in chunks:
        out += struct.pack('<II', len(cdata), ctype)
        out += cdata
    return bytes(out)


def main():
    src_summary = json.load(open(SRC_MANIFEST))
    summary = {}
    for key, variants in SPECS:
        if key not in src_summary:
            print('missing source', key)
            continue
        entry = src_summary[key]
        src_glb = os.path.join(ROOT, entry['glb'])
        data = open(src_glb, 'rb').read()
        src_base = key[len('zzzz_ue_sm_'):]
        for variant in variants:
            grade = GRADES[variant]
            folder = key + '_' + variant
            out_dir = os.path.join(PACKS, folder)
            os.makedirs(out_dir, exist_ok=True)
            glb_name = src_base + '_' + variant + '.glb'
            glb_path = os.path.join(out_dir, glb_name)
            open(glb_path, 'wb').write(rebuild_glb(data, grade))
            src_meta = json.load(open(os.path.join(PACKS, key, key + '.meta.json')))
            src_meta['source'] = src_meta.get('source', '') + ' (colour variant: ' + variant + ')'
            json.dump(src_meta, open(os.path.join(out_dir, folder + '.meta.json'), 'w'), indent=2)
            summary[folder] = {
                'glb': os.path.relpath(glb_path, ROOT).replace('\\', '/'),
                'dims': entry['dims'], 'min': entry['min'], 'max': entry['max'],
                'tris': entry['tris'],
                'size_mb': round(os.path.getsize(glb_path) / 1e6, 2),
                'variant': variant, 'sourcePack': key,
            }
            print('VARIANT %-36s %5.2f MB' % (folder, summary[folder]['size_mb']))
    json.dump(summary, open(OUT_MANIFEST, 'w'), indent=1)
    print('wrote', OUT_MANIFEST, len(summary))


if __name__ == '__main__':
    main()
