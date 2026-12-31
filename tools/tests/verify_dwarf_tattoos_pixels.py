#!/usr/bin/env python3
"""Pixel assertion for the dwarf body-tattoo menu option (verify_dwarf_tattoos.json).

Compares the same shoulder close-up with the 'Body tattoos (arms & back)' option
on and with 'None': the tattooed capture must show a large dark ink area inside
the upper-arm crop, the clean capture must not. Exit 0 and print PASS.
"""
import os
import sys

import numpy as np
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
# Upper-arm / shoulder crop inside the 1280x720 character-creation preview.
BOX = (470, 250, 740, 560)

ON_MIN_DARK = 0.35
OFF_MAX_DARK = 0.18
DELTA_MIN = 0.25


def dark_fraction(path):
    im = np.asarray(Image.open(path).convert('RGB')).astype(np.float32) / 255.0
    a = im[BOX[1]:BOX[3], BOX[0]:BOX[2]]
    luma = 0.299 * a[..., 0] + 0.587 * a[..., 1] + 0.114 * a[..., 2]
    return float((luma < 0.10).mean())


def main():
    on_path = os.path.join(ROOT, 'build', 'tests', 'verify_dwarf_tattoos_on.png')
    off_path = os.path.join(ROOT, 'build', 'tests', 'verify_dwarf_tattoos_off.png')
    for p in (on_path, off_path):
        if not os.path.isfile(p):
            print('[dwarf-tattoos] missing capture %s -> FAIL' % p)
            return 1
    on = dark_fraction(on_path)
    off = dark_fraction(off_path)
    delta = on - off
    print('[dwarf-tattoos] on_dark=%.3f off_dark=%.3f delta=%.3f' % (on, off, delta))
    ok = on >= ON_MIN_DARK and off <= OFF_MAX_DARK and delta >= DELTA_MIN
    print('[dwarf-tattoos] ink_on=%d clean_off=%d toggles=%d -> %s' % (
        1 if on >= ON_MIN_DARK else 0, 1 if off <= OFF_MAX_DARK else 0,
        1 if delta >= DELTA_MIN else 0, 'PASS' if ok else 'FAIL'))
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main())
