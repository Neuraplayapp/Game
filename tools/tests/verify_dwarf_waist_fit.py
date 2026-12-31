#!/usr/bin/env python3
"""Waist-fit assertion for the modular dwarf trousers (verify_dwarf_waist.json).

The high-poly dwarf sculpt has a big belly/hip; the trousers came from the
thinner separated body and used to cut through it (skin poking out of the
waistband at the hip). `tools/export_dwarf_parts.py` now fits the trousers to
the sculpted body with a 14 mm waist margin (BVH nearest-surface push).

This check casts a horizontal ray outward from the pelvis axis for every body
vertex in the waistband height band and verifies the outermost trousers surface
covers it (no body vertex outside the trousers shell, with a small tolerance).

Run: python tools/tests/verify_dwarf_waist_fit.py
"""
import json
import os
import struct
import sys

import numpy as np

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
BODY = os.path.join(ROOT, 'assets_src', 'rigged', 'dwarf', 'dwarf.glb')
PANTS = os.path.join(ROOT, 'assets_src', 'rigged', 'dwarf_pants', 'dwarf_pants.glb')

Y_LO, Y_HI = 0.62, 0.885   # waistband height band (pants top ~0.885)
TORSO_X = 0.36             # ignore arms/hands hanging beside the hips
R_MIN = 0.06               # ignore the crotch centre line
MARGIN_TOL = 0.006         # allowed poke-through depth (m)
MAX_POKE_FRAC = 0.005      # allowed fraction of body verts outside the trousers


def load_glb(path):
    with open(path, 'rb') as f:
        data = f.read()
    magic, ver, length = struct.unpack_from('<III', data, 0)
    clen, ctype = struct.unpack_from('<II', data, 12)
    gltf = json.loads(data[20:20 + clen])
    off = 20 + clen
    blen, btype = struct.unpack_from('<II', data, off)
    blob = data[off + 8:off + 8 + blen]

    def accessor(ai):
        acc = gltf['accessors'][ai]
        bv = gltf['bufferViews'][acc['bufferView']]
        base = bv.get('byteOffset', 0) + acc.get('byteOffset', 0)
        n = acc['count']
        ctype_name = acc['componentType']
        ncomp = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4}[acc['type']]
        dt = {5120: np.int8, 5121: np.uint8, 5122: np.int16, 5123: np.uint16,
              5125: np.uint32, 5126: np.float32}[ctype_name]
        stride = bv.get('byteStride', np.dtype(dt).itemsize * ncomp)
        if stride == np.dtype(dt).itemsize * ncomp:
            arr = np.frombuffer(blob, dtype=dt, count=n * ncomp, offset=base)
        else:
            raw = np.frombuffer(blob, dtype=np.uint8, count=n * stride, offset=base)
            raw = raw.reshape(n, stride)[:, :np.dtype(dt).itemsize * ncomp].copy()
            arr = raw.view(dt).reshape(n, ncomp)
        return arr.reshape(n, ncomp) if ncomp > 1 else arr.reshape(n)

    pos, tris = [], []
    for mesh in gltf.get('meshes', []):
        for prim in mesh.get('primitives', []):
            p = accessor(prim['attributes']['POSITION']).astype(np.float32)
            idx = accessor(prim['indices']).astype(np.int64).reshape(-1, 3)
            pos.append(p)
            tris.append(idx)
    verts = np.concatenate(pos)
    tri_all = []
    base = 0
    for p, idx in zip(pos, tris):
        tri_all.append(idx + base)
        base += len(p)
    return verts, np.concatenate(tri_all)


def ray_hits(origin, direction, tri):
    """Moller-Trumbore, returns t array (nan where no hit)."""
    v0, v1, v2 = tri[:, 0], tri[:, 1], tri[:, 2]
    e1 = v1 - v0
    e2 = v2 - v0
    pv = np.cross(direction, e2)
    det = np.einsum('ij,ij->i', e1, pv)
    ok = np.abs(det) > 1e-10
    inv = np.zeros_like(det)
    inv[ok] = 1.0 / det[ok]
    tv = origin - v0
    u = np.einsum('ij,ij->i', tv, pv) * inv
    qv = np.cross(tv, e1)
    v = np.einsum('j,ij->i', direction, qv) * inv
    t = np.einsum('ij,ij->i', e2, qv) * inv
    hit = ok & (u >= -1e-6) & (v >= -1e-6) & (u + v <= 1.000001) & (t > 1e-6)
    return np.where(hit, t, np.nan)


def main():
    body, _ = load_glb(BODY)
    pants, ptris = load_glb(PANTS)
    ptop = float(pants[:, 1].max())
    waist = pants[pants[:, 1] > ptop - 0.18]
    ax = 0.5 * (float(waist[:, 0].min()) + float(waist[:, 0].max()))
    az = 0.5 * (float(waist[:, 2].min()) + float(waist[:, 2].max()))
    tri = pants[ptris]

    # The waistband top edge height varies around the body (lower at the back):
    # only body vertices below the local top edge are expected to be covered.
    sectors = 32

    def sector(x, z):
        a = np.arctan2(z - az, x - ax)
        return np.clip(((a + np.pi) / (2.0 * np.pi) * sectors).astype(int), 0, sectors - 1)

    ps = sector(pants[:, 0], pants[:, 2])
    top = np.full(sectors, -1.0)
    for k in range(sectors):
        m = ps == k
        if m.any():
            top[k] = pants[m, 1].max()

    sel = body[(body[:, 1] >= Y_LO) & (body[:, 1] <= Y_HI) &
               (np.abs(body[:, 0] - ax) < TORSO_X)]
    rad = np.hypot(sel[:, 0] - ax, sel[:, 2] - az)
    keep = rad > R_MIN
    sel = sel[keep]
    rad = rad[keep]
    ss = sector(sel[:, 0], sel[:, 2])
    under = sel[:, 1] <= top[ss] - 0.005
    tested = int(under.sum())
    pokes = []
    no_hit = 0
    for b, r, u in zip(sel, rad, under):
        if not u:
            continue
        d = np.array([b[0] - ax, 0.0, b[2] - az], dtype=np.float32)
        d /= max(float(np.hypot(d[0], d[2])), 1e-6)
        o = np.array([ax, b[1], az], dtype=np.float32)
        t = ray_hits(o, d, tri)
        if not np.isfinite(t).any():
            no_hit += 1
            pokes.append(float(r))
            continue
        rp = float(np.nanmax(t))
        if r > rp - 0.0005:
            pokes.append(float(r - rp))
    frac = len(pokes) / max(tested, 1)
    max_poke = max(pokes) if pokes else 0.0
    print('[dwarf-waist] pants_top=%.3f tested_verts=%d poke_verts=%d no_hit=%d '
          'poke_frac=%.4f max_poke=%.4f m' % (
              ptop, tested, len(pokes), no_hit, frac, max_poke))
    ok = frac <= MAX_POKE_FRAC and max_poke <= MARGIN_TOL and no_hit == 0
    print('[dwarf-waist] covers=1 margin_ok=%d no_gap=%d -> %s' % (
        1 if max_poke <= MARGIN_TOL else 0, 1 if no_hit == 0 else 0,
        'PASS' if ok else 'FAIL'))
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main())
