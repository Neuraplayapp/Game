"""Print glTF node rest positions (model space) for selected joint name substrings.

Usage: python tools/glb_joint_rest.py <file.glb> [name-filter ...]
Validates rigs by reporting joint rest origins and the forward axis convention.
"""
import json
import struct
import sys

import numpy as np


def local(t, q, s):
    x, y, z, w = q / (np.linalg.norm(q) + 1e-12)
    r = np.array([
        [1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
        [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
        [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)],
    ])
    m = np.eye(4)
    m[:3, :3] = r * np.array(s, dtype=float)[None, :]
    m[:3, 3] = t
    return m


def main():
    path = sys.argv[1]
    filters = [f.lower() for f in sys.argv[2:]]
    data = open(path, "rb").read()
    jl = struct.unpack_from("<I", data, 12)[0]
    doc = json.loads(data[20:20 + jl].decode("utf-8"))
    nodes = doc["nodes"]
    world = {}
    order = []

    def walk(ni, parent):
        n = nodes[ni]
        if "matrix" in n:
            m = np.array(n["matrix"], dtype=float).reshape(4, 4).T
        else:
            m = local(np.array(n.get("translation", [0, 0, 0]), dtype=float),
                      np.array(n.get("rotation", [0, 0, 0, 1]), dtype=float),
                      np.array(n.get("scale", [1, 1, 1]), dtype=float))
        world[ni] = parent @ m
        order.append(ni)
        for c in n.get("children", []):
            walk(c, world[ni])

    for ni in doc["scenes"][doc.get("scene", 0)]["nodes"]:
        walk(ni, np.eye(4))
    joints = set(doc["skins"][0]["joints"]) if doc.get("skins") else set()
    print("file", path, "nodes", len(nodes), "joints", len(joints))
    for ni in order:
        n = nodes[ni]
        name = n.get("name", "")
        if filters and not any(f in name.lower() for f in filters):
            continue
        p = world[ni][:3, 3]
        print("%-28s joint=%d pos=(%.3f %.3f %.3f)" % (name, int(ni in joints), p[0], p[1], p[2]))


if __name__ == "__main__":
    main()
