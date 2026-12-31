"""Recolour the horse pack's bright red inner-anatomy/mouth texture islands.

The shared HORSE.black atlas paints inner muscle, tongue and mouth geometry
bright red. When those hidden submeshes poke through (double-sided skinning and
decimated seams) they read as bright red patches on the neck, chest, belly,
ears and legs. Desaturate those islands into dark coat colour so no internal
layer can glow red, and append the corrected PNG as a fresh bufferView.
"""
import io
import json
import struct

import numpy as np
from PIL import Image

PATH = "assets_src/rigged/horse_realistic/horse_realistic.glb"
data = open(PATH, "rb").read()
jl = struct.unpack_from("<I", data, 12)[0]
doc = json.loads(data[20:20 + jl].decode("utf-8"))
boff = 20 + jl
blen, _ = struct.unpack_from("<II", data, boff)
blob = bytearray(data[boff + 8:boff + 8 + blen])

# Find the HORSE_JET_BLACK_Base_Color image.
img_index = None
for i, img in enumerate(doc["images"]):
    if "JET_BLACK_Base_Color" in img.get("name", ""):
        img_index = i
        break
assert img_index is not None, "base-colour image not found"
bv = doc["bufferViews"][doc["images"][img_index]["bufferView"]]
off = bv.get("byteOffset", 0)
png = bytes(blob[off:off + bv["byteLength"]])
im = Image.open(io.BytesIO(png)).convert("RGB")
arr = np.asarray(im).astype(np.float32)
r, g, b = arr[..., 0], arr[..., 1], arr[..., 2]
# Red/orange saturated islands (tongue, inner muscle, mouth, hooves).
red = (r > 42.0) & (r > g * 1.55) & (r > b * 1.55)
print("red pixels", int(red.sum()), "of", r.size, "(%.2f%%)" % (100.0 * red.mean()))
# Pull them down to a dark charcoal-brown coat tone while keeping detail.
scale = np.array([0.16, 0.14, 0.13], dtype=np.float32)
arr[red] = np.clip(arr[red] * scale[None, :], 0.0, 255.0)
out = Image.fromarray(arr.astype(np.uint8))
buf = io.BytesIO()
out.save(buf, format="PNG", optimize=False)
new_png = buf.getvalue()
print("new png bytes", len(new_png))
# Append as a new 4-byte aligned bufferView and point the image at it.
while len(blob) % 4:
    blob.append(0)
new_off = len(blob)
blob += new_png
new_bv = {"buffer": 0, "byteOffset": new_off, "byteLength": len(new_png)}
doc["bufferViews"].append(new_bv)
doc["images"][img_index]["bufferView"] = len(doc["bufferViews"]) - 1
doc["buffers"][0]["byteLength"] = len(blob)

new_json = json.dumps(doc, separators=(",", ":")).encode("utf-8")
pad = (4 - (len(new_json) % 4)) % 4
new_json += b" " * pad
total = 12 + 8 + len(new_json) + 8 + len(blob)
out_bytes = bytearray()
out_bytes += struct.pack("<III", 0x46546C67, 2, total)
out_bytes += struct.pack("<II", len(new_json), 0x4E4F534A)
out_bytes += new_json
out_bytes += struct.pack("<II", len(blob), 0x004E4942)
out_bytes += blob
open(PATH, "wb").write(out_bytes)
print("wrote", PATH, len(out_bytes))
