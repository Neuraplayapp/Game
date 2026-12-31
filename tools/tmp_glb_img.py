import json
import struct

b = open('assets_src/packs/zzzz_castle_keep/castle_keep.glb', 'rb').read()
l = struct.unpack_from('<I', b, 12)[0]
j = json.loads(b[20:20 + l])
bin_off = 20 + l + 8
im = j['images']
for idx, out in ((1, 'build/tests/tmp_tex_wall_small.jpg'), (26 + 1, 'build/tests/tmp_tex_wall_norocks.jpg'), (7, 'build/tests/tmp_tex_rock.jpg')):
    bv = j['bufferViews'][im[idx]['bufferView']]
    data = b[bin_off + bv.get('byteOffset', 0): bin_off + bv.get('byteOffset', 0) + bv['byteLength']]
    open(out, 'wb').write(data)
    print('wrote', out, len(data), im[idx].get('name'))
