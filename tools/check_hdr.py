import sys
import numpy as np

path = sys.argv[1] if len(sys.argv) > 1 else "assets/sky.hdr"
data = open(path, "rb").read()
pos = 0
w = h = 0
while True:
    end = data.index(b"\n", pos)
    line = data[pos:end].decode("ascii", "replace")
    pos = end + 1
    if line.startswith("-Y "):
        parts = line.split()
        h = int(parts[1])
        w = int(parts[3])
        break

rgb = np.zeros((h, w, 3), dtype=np.float64)
for y in range(h):
    if data[pos] == 2 and data[pos + 1] == 2:
        pos += 4
        scan = np.zeros((4, w), dtype=np.uint8)
        for c in range(4):
            x = 0
            while x < w:
                cnt = data[pos]
                pos += 1
                if cnt > 128:
                    cnt -= 128
                    val = data[pos]
                    pos += 1
                    scan[c, x:x + cnt] = val
                    x += cnt
                else:
                    scan[c, x:x + cnt] = np.frombuffer(data, dtype=np.uint8, count=cnt, offset=pos)
                    pos += cnt
                    x += cnt
        e = scan[3].astype(np.int32)
        scale = np.where(e > 0, np.exp2(e - 136.0), 0.0)
        rgb[y, :, 0] = scan[0] * scale
        rgb[y, :, 1] = scan[1] * scale
        rgb[y, :, 2] = scan[2] * scale
    else:
        raise RuntimeError("unexpected scanline encoding")

print("resolution:", w, "x", h)
print("min:", rgb.min(), "max:", rgb.max())
print("max per channel:", rgb.reshape(-1, 3).max(axis=0))
print("num > 65504 (half max):", int((rgb > 65504.0).sum()))
print("num > 65000:", int((rgb > 65000.0).sum()))
print("p99.9:", np.percentile(rgb, 99.9), "p99.99:", np.percentile(rgb, 99.99))
idx = np.unravel_index(np.argmax(rgb), rgb.shape)
print("brightest pixel (y,x,c):", idx, "value:", rgb[idx])
print("pixels over 1000:", int((rgb > 1000.0).sum()), "over 10000:", int((rgb > 10000.0).sum()))
