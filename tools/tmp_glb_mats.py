import json
import struct

b = open('assets_src/packs/zzzz_castle_keep/castle_keep.glb', 'rb').read()
l = struct.unpack_from('<I', b, 12)[0]
j = json.loads(b[20:20 + l])
im = j['images']
te = j['textures']
for i in range(len(im)):
    print('IMG', i, repr(im[i].get('name')), im[i].get('mimeType'), j['bufferViews'][im[i]['bufferView']]['byteLength'] // 1024)
print('---')
for m in j['materials']:
    p = m.get('pbrMetallicRoughness', {})
    bt = None
    if 'baseColorTexture' in p and 'index' in p['baseColorTexture']:
        bt = im[te[p['baseColorTexture']['index']]['source']]['name']
    nt = None
    if 'normalTexture' in m and 'index' in m['normalTexture']:
        nt = im[te[m['normalTexture']['index']]['source']]['name']
    print('MAT', repr(m['name']), 'base->', bt, 'nrm->', nt, 'doubleSided', m.get('doubleSided'), 'alpha', m.get('alphaMode'))
