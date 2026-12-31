#!/usr/bin/env python3
"""Bounds and validation fixtures for the .vkasset reader.

Generates valid packs and malformed packs (empty, truncated header, bad magic,
bad version, bad type, plaintext/payload size mismatch with a valid MAC, size
mismatch, bad dimensions, oversized plaintext, tampered payload), then runs the
standalone asset_pack_bounds_test executable and the Python pack verifier over
every fixture and checks both agree accept/reject.

Usage:
  python tools/test_asset_pack_bounds.py
  python tools/test_asset_pack_bounds.py --exe build/windows-x64-debug/asset_pack_bounds_test.exe
"""
import argparse
import hashlib
import hmac
import shutil
import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import package_release as pr  # noqa: E402

FIXTURE_DIR = ROOT / "build" / "tests" / "pack_bounds"
DEFAULT_EXE = ROOT / "build" / "windows-x64-release" / "asset_pack_bounds_test.exe"


def rebuild_mac(prefix, cipher):
    return hmac.new(pr.PACK_KEY, prefix + cipher, hashlib.sha256).digest()


def craft(prefix_fields, cipher, magic=None):
    magic, version, ptype, width, height, plain_size, payload_size, nonce = prefix_fields
    if magic is None:
        magic = pr.MAGIC
    prefix = pr.HEADER_PREFIX.pack(magic, version, ptype, width, height, plain_size,
                                   payload_size, nonce)
    return prefix + rebuild_mac(prefix, cipher) + cipher


def pack_with_header(payload, ptype, width, height, **overrides):
    nonce = hashlib.sha256(pr.PACK_KEY + struct.pack("<I", ptype) + payload).digest()[:16]
    cipher = pr.xor_keystream(payload, nonce)
    fields = {
        "magic": pr.MAGIC, "version": 1, "ptype": ptype, "width": width,
        "height": height, "plain_size": len(payload), "payload_size": len(cipher),
        "nonce": nonce,
    }
    magic_override = overrides.pop("magic", pr.MAGIC)
    fields.update(overrides)
    return craft((
        magic_override, fields["version"], fields["ptype"], fields["width"],
        fields["height"], fields["plain_size"], fields["payload_size"], fields["nonce"],
    ), cipher)


def build_fixtures():
    if FIXTURE_DIR.exists():
        shutil.rmtree(FIXTURE_DIR)
    FIXTURE_DIR.mkdir(parents=True)

    def write(name, data):
        (FIXTURE_DIR / name).write_bytes(data)

    # Valid packs (the payload text is embedded in the fixture name).
    img_payload = b"hello-valid-image-pack"
    hdr_payload = b"hdr-valid-pack"
    blob_payload = b"blob-valid-pack"
    write("ok_valid_image_t0_4x5__hello-valid-image-pack.vkasset",
          pr.make_pack(img_payload, 0, 4, 5))
    write("ok_valid_hdr_t1_0x0__hdr-valid-pack.vkasset",
          pr.make_pack(hdr_payload, 1, 0, 0))
    write("ok_valid_blob_t2_0x0__blob-valid-pack.vkasset",
          pr.make_pack(blob_payload, 2, 0, 0))

    valid = pr.make_pack(img_payload, 0, 4, 5)
    write("reject_empty.vkasset", b"")
    write("reject_short_header.vkasset", valid[:40])
    write("reject_magic.vkasset", pack_with_header(img_payload, 0, 4, 5, magic=b"VKASSETX"))
    write("reject_version.vkasset", pack_with_header(img_payload, 0, 4, 5, version=2))
    write("reject_type.vkasset", pack_with_header(img_payload, 9, 4, 5))
    # The audit exploit: plainSize larger than payloadSize but MAC is valid.
    write("reject_plain_gt_payload.vkasset",
          pack_with_header(img_payload, 0, 4, 5, plain_size=len(valid) + 4096))
    write("reject_plain_lt_payload.vkasset",
          pack_with_header(img_payload, 0, 4, 5, plain_size=len(img_payload) - 1))
    write("reject_size_truncated.vkasset", valid[:-5])
    write("reject_size_extended.vkasset", valid + b"extra")
    write("reject_payload_claim.vkasset",
          pack_with_header(img_payload, 0, 4, 5, payload_size=len(valid)))
    write("reject_oversized_plain.vkasset",
          pack_with_header(img_payload, 0, 4, 5,
                           plain_size=0xFFFFFFFF, payload_size=0xFFFFFFFF))
    write("reject_image_zero_dims.vkasset", pack_with_header(img_payload, 0, 0, 0))
    write("reject_image_huge_dims.vkasset", pack_with_header(img_payload, 0, 20000, 10))
    write("reject_hdr_huge_dims.vkasset", pack_with_header(hdr_payload, 1, 20000, 0))
    tampered = bytearray(valid)
    tampered[-1] ^= 0x5A
    write("reject_tampered_payload.vkasset", bytes(tampered))


def main():
    ap = argparse.ArgumentParser(description="Asset pack bounds fixture test")
    ap.add_argument("--exe", default=str(DEFAULT_EXE))
    args = ap.parse_args()
    exe = Path(args.exe)
    if not exe.exists():
        print(f"FAIL asset_pack_bounds: exe not found: {exe}")
        return 1
    build_fixtures()
    failures = []
    for path in sorted(FIXTURE_DIR.glob("*.vkasset")):
        stem = path.stem
        expect_ok = stem.startswith("ok_")
        if not expect_ok and not stem.startswith("reject_"):
            failures.append(f"{stem}: unknown fixture prefix")
            continue
        try:
            info = pr.verify_pack_bytes(path.read_bytes(), path.name)
            py_ok = True
        except ValueError as exc:
            info = None
            py_ok = False
            py_err = str(exc)
        if py_ok != expect_ok:
            failures.append(
                f"{stem}: python verifier accepted={py_ok}, expected={expect_ok}"
                + ("" if py_ok else f" ({py_err})"))
        if py_ok and expect_ok:
            expected_plain = stem.split("__", 1)[1].encode("utf-8")
            if info["plain"] != expected_plain:
                failures.append(f"{stem}: python verifier plaintext mismatch")
    proc = subprocess.run([str(exe), str(FIXTURE_DIR)], cwd=ROOT,
                          stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    print(proc.stdout, end="")
    if proc.returncode != 0:
        failures.append(f"asset_pack_bounds_test exit code {proc.returncode}")
    if "-> PASS" not in proc.stdout:
        failures.append("asset_pack_bounds_test did not report PASS")
    if "failures=0" not in proc.stdout:
        failures.append("asset_pack_bounds_test did not report zero failures")
    if failures:
        print("FAIL asset_pack_bounds")
        for item in failures:
            print("  -", item)
        return 1
    print("PASS asset_pack_bounds (fixtures in build/tests/pack_bounds)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
