"""Lift the horse_realistic JET_BLACK base-colour atlas out of pure black.

The pack ships a jet-black coat (median sRGB 0), so under AgX the face and
shaded neck collapse to a featureless silhouette no matter how the material
is tuned (baseColorFactor can only lift it so far before light patches blow
out). Apply a levels lift that keeps the coat dark charcoal while leaving the
lighter muzzle/eye detail and normal maps intact. Idempotent: marks the image
name and skips if already lifted.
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

img_index = None
for i, img in enumerate(doc["images"]):
    if "JET_BLACK_Base_Color" in img.get("name", ""):
        img_index = i
        break
assert img_index is not None, "base-colour image not found"
if "_lifted" in doc["images"][img_index].get("name", ""):
    print("already lifted; nothing to do")
    raise SystemExit(0)

bv = doc["bufferViews"][doc["images"][img_index]["bufferView"]]
off = bv.get("byteOffset", 0)
png = bytes(blob[off:off + bv["byteLength"]])
im = Image.open(io.BytesIO(png)).convert("RGB")
arr = np.asarray(im).astype(np.float32)
before = float(arr.mean())
# Levels lift: 25.5 + 0.62 * x keeps relative detail and a mid grey floor.
arr = np.clip(25.5 + 0.62 * arr, 0.0, 255.0)
print("mean %.2f -> %.2f" % (before, float(arr.mean())))
out = Image.fromarray(arr.astype(np.uint8))
buf = io.BytesIO()
out.save(buf, format="PNG", optimize=False)
new_png = buf.getvalue()
while len(blob) % 4:
    blob.append(0)
new_off = len(blob)
blob += new_png
doc["bufferViews"].append({"buffer": 0, "byteOffset": new_off, "byteLength": len(new_png)})
doc["images"][img_index]["bufferView"] = len(doc["bufferViews"]) - 1
doc["images"][img_index]["name"] = doc["images"][img_index].get("name", "") + "_lifted"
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
