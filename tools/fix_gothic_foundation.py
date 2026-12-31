"""Add a solid stone foundation plinth under the gothic library floor slab.

The pack is modelled as a raised library on sparse pillars; placed at terrain
height its 2.5 m floor slab still leaves an open undercroft the player can walk
into. This appends a closed stone plinth (12 triangles, material 'Stone') from
y=0 to the underside of the wood floor over the full footprint so the mesh
collider (Jolt MeshShape) blocks entry underneath and the base reads as a solid
foundation instead of floating columns.
"""
import json
import struct

PATH = "assets_src/packs/zzzz_gothic_library/gothic_library.glb"
data = open(PATH, "rb").read()
jl = struct.unpack_from("<I", data, 12)[0]
doc = json.loads(data[20:20 + jl].decode("utf-8"))
boff = 20 + jl
bl, _ = struct.unpack_from("<II", data, boff)
blob = bytearray(data[boff + 8:boff + 8 + bl])

HX, HZ = 15.9, 15.9
Y0, Y1 = 0.0, 2.52
# 6 faces, 4 verts each: position, normal, uv
faces = [
    ((-HX, Y0, -HZ), (-HX, Y0, HZ), (-HX, Y1, HZ), (-HX, Y1, -HZ), (-1, 0, 0)),
    ((HX, Y0, HZ), (HX, Y0, -HZ), (HX, Y1, -HZ), (HX, Y1, HZ), (1, 0, 0)),
    ((-HX, Y1, -HZ), (-HX, Y1, HZ), (HX, Y1, HZ), (HX, Y1, -HZ), (0, 1, 0)),
    ((-HX, Y0, HZ), (-HX, Y0, -HZ), (HX, Y0, -HZ), (HX, Y0, HZ), (0, -1, 0)),
    ((-HX, Y0, HZ), (HX, Y0, HZ), (HX, Y1, HZ), (-HX, Y1, HZ), (0, 0, 1)),
    ((HX, Y0, -HZ), (-HX, Y0, -HZ), (-HX, Y1, -HZ), (HX, Y1, -HZ), (0, 0, -1)),
]
pos = bytearray()
nrm = bytearray()
uv = bytearray()
idx = bytearray()
for fi, (a, b, c, d, n) in enumerate(faces):
    for p in (a, b, c, d):
        pos += struct.pack("<3f", *p)
        nrm += struct.pack("<3f", *n)
        uv += struct.pack("<2f", (p[0] + HX) / 4.0, (p[2] + HZ) / 4.0 if fi != 2 and fi != 3 else (p[1]) / 4.0)
    base = fi * 4
    for t in ((0, 1, 2), (0, 2, 3)):
        for k in t:
            idx += struct.pack("<I", base + k)

# append aligned sections
def append(data_bytes):
    while len(blob) % 4:
        blob.append(0)
    off = len(blob)
    blob.extend(data_bytes)
    return off

# align and create buffer views (targets optional; loader reads accessor offsets)
pos_off = append(bytes(pos))
nrm_off = append(bytes(nrm))
uv_off = append(bytes(uv))
idx_off = append(bytes(idx))
# pad final
while len(blob) % 4:
    blob.append(0)

bv_count = len(doc["bufferViews"])
bv_pos = {"buffer": 0, "byteOffset": pos_off, "byteLength": len(pos)}
bv_nrm = {"buffer": 0, "byteOffset": nrm_off, "byteLength": len(nrm)}
bv_uv = {"buffer": 0, "byteOffset": uv_off, "byteLength": len(uv)}
bv_idx = {"buffer": 0, "byteOffset": idx_off, "byteLength": len(idx)}
for bv in (bv_pos, bv_nrm, bv_uv, bv_idx):
    doc["bufferViews"].append(bv)

acc_base = len(doc["accessors"])
doc["accessors"].append({"bufferView": bv_count, "componentType": 5126, "count": 24, "type": "VEC3",
                         "min": [-HX, Y0, -HZ], "max": [HX, Y1, HZ]})
doc["accessors"].append({"bufferView": bv_count + 1, "componentType": 5126, "count": 24, "type": "VEC3"})
doc["accessors"].append({"bufferView": bv_count + 2, "componentType": 5126, "count": 24, "type": "VEC2"})
doc["accessors"].append({"bufferView": bv_count + 3, "componentType": 5125, "count": 36, "type": "SCALAR"})
prim = {
    "attributes": {"POSITION": acc_base, "NORMAL": acc_base + 1, "TEXCOORD_0": acc_base + 2},
    "indices": acc_base + 3,
    "material": 1,
    "mode": 4,
}
doc["meshes"][0]["primitives"].append(prim)
doc["buffers"][0]["byteLength"] = len(blob)

new_json = json.dumps(doc, separators=(",", ":")).encode("utf-8")
pad = (4 - (len(new_json) % 4)) % 4
new_json += b" " * pad
total = 12 + 8 + len(new_json) + 8 + len(blob)
out = bytearray()
out += struct.pack("<III", 0x46546C67, 2, total)
out += struct.pack("<II", len(new_json), 0x4E4F534A)
out += new_json
out += struct.pack("<II", len(blob), 0x004E4942)
out += blob
open(PATH, "wb").write(out)
print("appended stone foundation prim; wrote", PATH, len(out))
