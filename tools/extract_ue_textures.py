"""Extract the PNG mip streams embedded in the Dwarf UE 4.21 texture uassets.

UE 4.21 stores Texture2D mip data as one embedded PNG per texture (the PNG is
2x tall: the top half is mip 0, the rows below hold the smaller mips packed as
a virtual mip chain). This script walks every .uasset under the extracted UE
project, extracts the first complete PNG stream (up to IEND) and writes the
mip-0 image to assets_src/textures/dwarf/<asset>.png using Pillow (top-half
crop when the PNG height is twice a power-of-two width).

Run: python tools/extract_ue_textures.py
"""
import io
import os
import struct
import sys

from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = 'D:/ASSETS/dwarf/ue_project/Dwarf/Content/Dwarf'
OUT = os.path.join(ROOT, 'assets_src', 'textures', 'dwarf')

PNG_SIG = b'\x89PNG\r\n\x1a\n'


def find_pngs(raw):
    """Yield complete PNG byte streams found in raw."""
    pos = 0
    while True:
        i = raw.find(PNG_SIG, pos)
        if i < 0:
            return
        j = i + len(PNG_SIG)
        ok = True
        while j + 8 <= len(raw):
            ln, typ = struct.unpack('>I4s', raw[j:j + 8])
            j += 8 + ln + 4
            if typ == b'IEND':
                break
            if j > len(raw):
                ok = False
                break
        if not ok:
            pos = i + 8
            continue
        yield i, raw[i:j]
        pos = j


def mip0(img):
    w, h = img.size
    if h == 2 * w:
        return img.crop((0, 0, w, w))
    return img


def main():
    os.makedirs(OUT, exist_ok=True)
    done = 0
    failed = []
    for root, dirs, files in os.walk(SRC):
        if 'Demo' in root.split(os.sep):
            continue  # UE mannequin demo content, not the dwarf
        for f in sorted(files):
            if not f.endswith('.uasset'):
                continue
            p = os.path.join(root, f)
            name = os.path.splitext(f)[0]
            raw = open(p, 'rb').read()
            pngs = list(find_pngs(raw))
            if not pngs:
                continue
            # Largest PNG = mip chain (mip 0 on top).
            _, data = max(pngs, key=lambda t: len(t[1]))
            try:
                img = Image.open(io.BytesIO(data))
                img.load()
                img = mip0(img)
                out = os.path.join(OUT, name + '.png')
                img.save(out)
                print('%-40s %s %5dx%-5d -> %s' % (name, img.mode, img.size[0], img.size[1], out))
                done += 1
            except Exception as e:
                failed.append((name, str(e)))
    print('extracted %d textures, %d failed' % (done, len(failed)))
    for n, e in failed:
        print('  FAIL', n, e)
    return 0 if not failed else 1


if __name__ == '__main__':
    sys.exit(main())
