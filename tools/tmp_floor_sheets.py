import glob
import io
import os
import zipfile

from PIL import Image

os.makedirs('build/tests/latest', exist_ok=True)
zips = []
for pat in ('*floor*', '*pathway*', '*tile*floor*', '*plank*', '*parquet*', '*carpet*'):
    zips.extend(glob.glob('D:/ASSETS/' + pat + '.zip'))
zips = sorted(set(z for z in zips if 'gltf' in os.path.basename(z).lower() or 'texture' in os.path.basename(z).lower()))
tiles = []
names = []
for zpath in zips:
    try:
        z = zipfile.ZipFile(zpath)
        imgs = [n for n in z.namelist() if n.lower().endswith(('.jpg', '.jpeg', '.png'))]
        base = [n for n in imgs if any(k in os.path.basename(n).lower() for k in ('diff', 'base', 'albedo', 'color'))
                and not any(k in os.path.basename(n).lower() for k in ('nor', 'rough', 'ao', 'disp', 'arm', 'metal'))]
        if not base:
            continue
        im = Image.open(io.BytesIO(z.read(base[0]))).convert('RGB').resize((360, 360))
        tiles.append(im)
        names.append(os.path.basename(zpath).replace('.gltf.zip', '').replace('_4k', ''))
    except Exception as e:
        print('ERR', zpath, e)
for extra in ('Tile_Planks_C.png',):
    p = 'D:/ASSETS/_extracted/medieval_houses/Textures/' + extra
    if os.path.exists(p):
        tiles.append(Image.open(p).convert('RGB').resize((360, 360)))
        names.append('medieval_' + extra.replace('_C.png', ''))
print('ORDER', names)
cols = 5
rows = (len(tiles) + cols - 1) // cols
sheet = Image.new('RGB', (360 * cols, 360 * rows), (24, 24, 24))
for i, t in enumerate(tiles):
    sheet.paste(t, ((i % cols) * 360, (i // cols) * 360))
sheet.save('build/tests/latest/floor_all_options.png')
print('OK', len(tiles))
