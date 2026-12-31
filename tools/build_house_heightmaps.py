"""Build parallax height maps for house, castle and prop materials.

The hemlock town packs ship albedo / normal / metallic-roughness only (no
displacement maps), so house walls, roofs, doors, planks, gates and the paved
floors had no real parallax relief. This tool extracts each material's normal
map from the pack GLBs that the hemlock scene actually places, integrates the
normal field into a height field (Frankot-Chellappa in the frequency domain,
same method as tools/make_height_from_normal.py), removes the low-frequency
plane drift so tiles stay seamless, normalises the relief and writes one
grayscale PNG per material under assets_src/textures/house/.

The engine binds <normalised material name>_height.png by material name in
SceneLoader (single-channel BC4 upload) so the shared POM path in
resolve.frag.glsl gives houses and walls the same authored-relief parallax as
the castle keep walls.

Run: python tools/build_house_heightmaps.py
"""
import hashlib
import json
import os
import re
import struct

import numpy as np
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SCENE = os.path.join(ROOT, 'projects', 'templates', 'hemlock_castle_town.scene.json')
OUT_DIR = os.path.join(ROOT, 'assets_src', 'textures', 'house')

# Architectural materials that should carry parallax relief. Metals, cloth,
# organic roots/stumps and foliage cards deliberately stay flat (normal map
# shading only). Names are matched after stripping glTF ".NNN" duplicates.
INCLUDE = {
    'bed_sheet': False,
    'tile_wood': True,
    'tile_planks': True,
    'tile_plaster': True,
    'tile_damagedplaster': True,
    'tile_stonebricks': True,
    'tile_stonefloor': True,
    'tile_bricks': True,
    'tile_roof_slate': True,
    'tile_roof_wood': True,
    'stonebricks': True,
    'props_wooden': True,
    'woodenfence': True,
    'door': True,
    'chimney': True,
    'wooden_planks': True,
    'weathered_wood': True,
    'roof_circle': True,
    'roof_square': True,
    'stone_floor': True,
    'bricks': True,
    'gate_stone': True,
    'gate_wood': True,
    'floor_cobblestone': True,
    'floor_marble_01': True,
}


def norm_key(name: str) -> str:
    """Mirror SceneLoader::houseHeightKey: base name, lowercase, [a-z0-9] only."""
    base = re.sub(r'\.\d+$', '', name.strip())
    out = []
    prev_us = False
    for ch in base.lower():
        if ch.isalnum():
            out.append(ch)
            prev_us = False
        else:
            if not prev_us and out:
                out.append('_')
            prev_us = True
    return ''.join(out).strip('_')


def read_glb(path):
    with open(path, 'rb') as f:
        head = f.read(20)
        if len(head) < 20 or head[:4] != b'glTF':
            return None, None
        json_len = struct.unpack('<I', head[12:16])[0]
        js = json.loads(f.read(json_len))
        bin_len = struct.unpack('<I', f.read(4))[0]
        f.read(4)
        blob = f.read(bin_len)
    return js, blob


def collect_normals():
    scene = json.load(open(SCENE, encoding='utf-8'))
    asset_paths = {a['assetId']: a['sourcePath'] for a in scene.get('customAssets', [])}
    used = set(i['assetId'] for i in scene.get('instances', []))
    found = {}
    for aid in sorted(used):
        path = asset_paths.get(aid)
        if not path or not path.lower().endswith('.glb') or not os.path.exists(path):
            continue
        js, blob = read_glb(path)
        if not js:
            continue
        for mat in js.get('materials', []):
            if mat.get('alphaMode') == 'MASK':
                continue
            raw_name = mat.get('name', '?')
            key = norm_key(raw_name)
            if key in found or key not in INCLUDE or not INCLUDE[key]:
                continue
            nt = mat.get('normalTexture')
            if nt is None:
                continue
            tex = js['textures'][nt['index']]
            img_idx = tex.get('source')
            if img_idx is None:
                continue
            img = js['images'][img_idx]
            bv = js['bufferViews'][img['bufferView']]
            off = bv.get('byteOffset', 0)
            data = blob[off:off + bv['byteLength']]
            found[key] = (raw_name, hashlib.md5(data).hexdigest(), data)
    return found


def integrate_height(normal_rgb: np.ndarray) -> np.ndarray:
    nor = normal_rgb.astype(np.float32) / 255.0
    nx = nor[:, :, 0] * 2.0 - 1.0
    ny = nor[:, :, 1] * 2.0 - 1.0
    nz = np.maximum(nor[:, :, 2] * 2.0 - 1.0, 0.2)
    n = np.sqrt(nx * nx + ny * ny + nz * nz)
    nx, ny, nz = nx / n, ny / n, nz / n
    p = -nx / nz
    q = ny / nz
    h, w = nz.shape
    wc = 2.0 * np.pi * np.fft.fftfreq(w)[None, :]
    wr = 2.0 * np.pi * np.fft.fftfreq(h)[:, None]
    P = np.fft.fft2(p)
    Q = np.fft.fft2(q)
    denom = wc * wc + wr * wr
    denom[0, 0] = 1.0
    Z = (-1j * wc * P - 1j * wr * Q) / denom
    Z[0, 0] = 0.0
    height = np.real(np.fft.ifft2(Z)).astype(np.float32)
    # Remove the low-frequency drift (tile must stay seamless) and denoise.
    F = np.fft.fft2(height)
    k2 = wc * wc + wr * wr
    highpass = 1.0 - np.exp(-0.5 * k2 * 120.0 ** 2)
    denoise = np.exp(-0.5 * k2 * 0.7 ** 2)
    height = np.real(np.fft.ifft2(F * highpass * denoise)).astype(np.float32)
    lo, hi = np.percentile(height, 1.0), np.percentile(height, 99.0)
    return np.clip((height - lo) / max(hi - lo, 1e-6), 0.0, 1.0)


def main():
    os.makedirs(OUT_DIR, exist_ok=True)
    found = collect_normals()
    index = {}
    for key in sorted(found):
        raw_name, digest, data = found[key]
        import io
        pil = Image.open(io.BytesIO(data)).convert('RGB')
        if pil.width > 1024 or pil.height > 1024:
            pil = pil.resize((1024, 1024), Image.LANCZOS)
        height = integrate_height(np.asarray(pil))
        # Full depth relief in [0.02, 0.98]; the engine's global POM depth
        # (5 cm) turns this into shared authored-style parallax.
        out = 0.02 + height * 0.96
        fn = key + '_height.png'
        Image.fromarray((out * 255.0 + 0.5).astype(np.uint8), mode='L').save(
            os.path.join(OUT_DIR, fn))
        index[key] = fn
        print('height %-22s <- %-22s (%dx%d) md5=%s std=%.3f' % (
            key, raw_name, pil.width, pil.height, digest[:8], float(out.std())))
    with open(os.path.join(OUT_DIR, 'height_index.json'), 'w', encoding='utf-8') as f:
        json.dump(index, f, indent=2, sort_keys=True)
    print('wrote', len(index), 'height maps to', OUT_DIR)


if __name__ == '__main__':
    main()
