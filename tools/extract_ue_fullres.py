"""Extract full-resolution embedded PNG textures from Dwarf UE 4.21 uassets.

Each Texture2D uasset contains its source image as a PNG stream embedded in
the package. The stream is split into 8192-byte IDAT payloads that are
occasionally separated by a few inserted bytes (package bulk headers) and in
a few files a chunk of foreign data. This script gathers every IDAT payload in
file order, repairs short byte insertions that break the zlib stream, inflates
the scanlines and writes assets_src/textures_full/dwarf/<asset>.png.

Run: python tools/extract_ue_fullres.py
"""
import os
import struct
import sys
import zlib

from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = 'D:/ASSETS/dwarf/ue_project/Dwarf/Content/Dwarf'
OUT = os.path.join(ROOT, 'assets_src', 'textures_full', 'dwarf')

PNG_SIG = b'\x89PNG\r\n\x1a\n'


def parse_png_layout(blob, start):
    """Yield compressed payload pieces of the biggest PNG starting at start."""
    if blob[start:start + 8] != PNG_SIG:
        return None
    if blob[start + 12:start + 16] != b'IHDR':
        return None
    w, h, depth, ctype, comp, filt, inter = struct.unpack('>IIBBBBB', blob[start + 16:start + 29])
    if depth != 8 or comp != 0 or filt != 0 or inter != 0:
        return None
    bpp = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}.get(ctype)
    if bpp is None:
        return None
    pos = start + 33
    pieces = []
    limit = min(len(blob), start + 64 * 1024 * 1024)
    while pos + 8 <= limit:
        if blob[pos + 4:pos + 8] == b'IDAT':
            ln = struct.unpack('>I', blob[pos:pos + 4])[0]
            data = blob[pos + 8:pos + 8 + ln]
            if len(data) < ln or ln > 1 << 20:
                break
            pieces.append(data)
            pos += 12 + ln
            continue
        # Look ahead for the next IDAT payload (small header insertions and
        # one large foreign block can sit between payloads).
        q = blob.find(b'IDAT', pos, min(limit, pos + 200000))
        if q < 4:
            break
        ln = struct.unpack('>I', blob[q - 4:q])[0]
        if ln == 0 or ln > 1 << 20:
            break
        pos = q - 4
    return {'w': w, 'h': h, 'ctype': ctype, 'bpp': bpp, 'pieces': pieces, 'header_at': start}


def inflate(data):
    d = zlib.decompressobj()
    try:
        out = d.decompress(data)
        return out, d.eof, None
    except zlib.error as e:
        return b'', False, str(e)


def find_fail_offset(data):
    """Byte offset where inflation stops succeeding (len(data) if it never does)."""
    step = 512
    good = 0
    while good < len(data):
        d = zlib.decompressobj()
        try:
            d.decompress(data[:good + step])
            good += step
        except zlib.error:
            break
    lo, hi = good, min(len(data), good + step)
    d = zlib.decompressobj()
    try:
        d.decompress(data[:lo])
    except zlib.error:
        pass
    while lo < hi:
        mid = (lo + hi + 1) // 2
        d2 = zlib.decompressobj()
        try:
            d2.decompress(data[:mid])
            lo = mid
        except zlib.error:
            hi = mid - 1
    return lo


def repair_inflate(data, expected, depth=0):
    """Inflate data, removing small accidental byte insertions when zlib trips."""
    out, eof, err = inflate(data)
    if err is None and len(out) >= expected:
        return out
    if depth > 40:
        return None
    fail_at = find_fail_offset(data)
    if fail_at >= len(data):
        return out if len(out) >= expected else None
    best = (len(out), None)
    for skip in range(1, 33):
        for back in range(0, 16):
            cut = fail_at - back
            if cut < 0:
                continue
            trial = data[:cut] + data[cut + skip:]
            o, e, er = inflate(trial)
            if len(o) > best[0]:
                best = (len(o), (cut, skip))
    if best[1] is None:
        return None
    cut, skip = best[1]
    fixed = data[:cut] + data[cut + skip:]
    return repair_inflate(fixed, expected, depth + 1)


def decode_png(layout):
    expected = layout['h'] * (1 + layout['w'] * layout['bpp'])
    data = b''.join(layout['pieces'])
    raw = repair_inflate(data, expected)
    if raw is None or len(raw) < expected:
        raise RuntimeError('inflate short %d/%d' % (len(raw) if raw else 0, expected))
    raw = raw[:expected]
    w, h, bpp = layout['w'], layout['h'], layout['bpp']
    stride = w * bpp
    out = bytearray(h * stride)
    prev = bytearray(stride)
    pos = 0
    for y in range(h):
        ft = raw[pos]
        pos += 1
        line = bytearray(raw[pos:pos + stride])
        pos += stride
        if ft == 1:
            for i in range(bpp, stride):
                line[i] = (line[i] + line[i - bpp]) & 255
        elif ft == 2:
            for i in range(stride):
                line[i] = (line[i] + prev[i]) & 255
        elif ft == 3:
            for i in range(stride):
                a = line[i - bpp] if i >= bpp else 0
                line[i] = (line[i] + ((a + prev[i]) >> 1)) & 255
        elif ft == 4:
            for i in range(stride):
                a = line[i - bpp] if i >= bpp else 0
                b = prev[i]
                c = prev[i - bpp] if i >= bpp else 0
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                if pa <= pb and pa <= pc:
                    pr = a
                elif pb <= pc:
                    pr = b
                else:
                    pr = c
                line[i] = (line[i] + pr) & 255
        elif ft != 0:
            raise RuntimeError('bad filter %d' % ft)
        out[y * stride:(y + 1) * stride] = line
        prev = line
    mode = {0: 'L', 2: 'RGB', 4: 'LA', 6: 'RGBA'}[ctype_or(layout)]
    img = Image.frombytes(mode, (w, h), bytes(out))
    return img


def ctype_or(layout):
    return layout['ctype']


def main():
    os.makedirs(OUT, exist_ok=True)
    only = sys.argv[1:] if len(sys.argv) > 1 else None
    done = 0
    failed = []
    for root, dirs, files in os.walk(SRC):
        if 'Demo' in root.split(os.sep):
            continue
        for f in sorted(files):
            if not f.endswith('.uasset'):
                continue
            name = os.path.splitext(f)[0]
            if only and not any(o.lower() in name.lower() for o in only):
                continue
            p = os.path.join(root, f)
            blob = open(p, 'rb').read()
            # Every PNG signature in the file is a candidate; pick the one that
            # parses as the largest complete PNG.
            best = None
            pos = 0
            while True:
                i = blob.find(PNG_SIG, pos)
                if i < 0:
                    break
                lay = parse_png_layout(blob, i)
                if lay is not None and lay['pieces']:
                    area = lay['w'] * lay['h']
                    if best is None or area > best['w'] * best['h']:
                        best = lay
                pos = i + 8
            if best is None:
                continue
            try:
                img = decode_png(best)
                out = os.path.join(OUT, name + '.png')
                img.save(out)
                print('%-42s %4dx%-4d %s -> %s' % (name, best['w'], best['h'], img.mode, os.path.basename(out)))
                done += 1
            except Exception as e:
                failed.append((name, str(e)))
    print('fullres extracted %d textures, %d failed' % (done, len(failed)))
    for n, e in failed:
        print('  FAIL', n, e)
    return 0 if not failed else 1


if __name__ == '__main__':
    sys.exit(main())
