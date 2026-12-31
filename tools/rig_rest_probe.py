"""Print rest-pose world positions of selected joints in a rigged glTF/GLB."""
import json
import struct
import sys

import numpy as np

PATH = sys.argv[1]
FILTER = sys.argv[2].split(",") if len(sys.argv) > 2 else ["pelvis", "spine", "thigh", "root"]
data = open(PATH, "rb").read()
jl = struct.unpack_from("<I", data, 12)[0]
doc = json.loads(data[20:20 + jl].decode("utf-8"))
nodes = doc["nodes"]
par = {}
for i, n in enumerate(nodes):
    for c in n.get("children", []):
        par[c] = i


def T(n):
    M = np.eye(4)
    t = n.get("translation", [0, 0, 0])
    q = n.get("rotation", [0, 0, 0, 1])
    s = n.get("scale", [1, 1, 1])
    x, y, z, w = q
    R = np.array([
        [1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
        [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
        [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)],
    ])
    M[:3, :3] = R * np.array(s)
    M[:3, 3] = t
    return M


def W(i):
    p = par.get(i, -1)
    return (W(p) if p >= 0 else np.eye(4)) @ T(nodes[i])


for i, n in enumerate(nodes):
    nm = n.get("name", "")
    if any(k in nm.lower() for k in FILTER):
        print(i, nm, np.round(W(i)[:3, 3], 3))
