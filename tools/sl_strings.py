"""Scan a binary for printable ASCII/UTF-16 strings matching keywords.

Usage: python tools/sl_strings.py <file> [keyword ...]
"""
import re
import sys


def main() -> int:
    if len(sys.argv) < 2:
        print("usage: sl_strings.py <file> [keyword ...]")
        return 2
    path = sys.argv[1]
    keys = [k.lower() for k in sys.argv[2:]]
    data = open(path, "rb").read()
    seen = set()
    found = []
    for m in re.finditer(rb"[\x20-\x7e]{5,}", data):
        s = m.group(0).decode("ascii", "ignore")
        if keys and not any(k in s.lower() for k in keys):
            continue
        if s in seen:
            continue
        seen.add(s)
        found.append(s)
    for m in re.finditer(rb"(?:[\x20-\x7e]\x00){5,}", data):
        s = m.group(0).decode("utf-16le", "ignore")
        if keys and not any(k in s.lower() for k in keys):
            continue
        if s in seen:
            continue
        seen.add(s)
        found.append(s)
    for s in found:
        print(s)
    print("matches:", len(found))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
