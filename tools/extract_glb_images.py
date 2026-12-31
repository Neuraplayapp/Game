"""Extract embedded images from a GLB into a folder."""
import json
import os
import struct
import sys

PATH = sys.argv[1]
OUT = sys.argv[2] if len(sys.argv) > 2 else "build/glb_images"
data = open(PATH, "rb").read()
jl = struct.unpack_from("<I", data, 12)[0]
doc = json.loads(data[20:20 + jl].decode("utf-8"))
boff = 20 + jl
bl, _ = struct.unpack_from("<II", data, boff)
blob = data[boff + 8:boff + 8 + bl]
os.makedirs(OUT, exist_ok=True)
for i, img in enumerate(doc.get("images", [])):
    bv = doc["bufferViews"][img["bufferView"]]
    off = bv.get("byteOffset", 0)
    raw = blob[off:off + bv["byteLength"]]
    ext = ".png" if img.get("mimeType") == "image/png" else ".jpg"
    name = img.get("name", "img%02d" % i)
    fn = os.path.join(OUT, "%02d_%s%s" % (i, name.replace("/", "_").replace(" ", "_"), ext))
    open(fn, "wb").write(raw)
    print(fn, len(raw))
