#!/usr/bin/env python3
"""One-command release packaging for vk_triangle.

Builds (or reuses) the Release executable, cooks the runtime seed content into
encrypted, tamper-checked .vkasset packs, writes a signed package manifest
(source, licence and order number for every asset), verifies the folder and
optionally runs a clean-folder boot smoke test.

Usage:
  python tools/package_release.py
  python tools/package_release.py --skip-build --verify-only
  python tools/package_release.py --verify build/package/vk_triangle
  python tools/package_release.py --self-test
  python tools/package_release.py --make-update OLD_PACKAGE NEW_PACKAGE DELTA_DIR
"""
import argparse
import base64
import hashlib
import hmac
import io
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DEFAULT_OUT = ROOT / "build" / "package" / "vk_triangle"
DEFAULT_ENGINE = ROOT / "build" / "windows-x64-release" / "vk_triangle.exe"
CONTENT_CONFIG = ROOT / "packaging" / "package_content.json"
METADATA_PATH = ROOT / "assets_metadata.json"
PINS_PATH = ROOT / "packaging" / "source_pins.json"
# X-5: reproducibility and provenance. The cook tool itself is pinned by sha256 in
# packaging/source_pins.json together with the source inputs of every asset.
COOK_TOOL = "tools/package_release.py"
LICENCE_ALLOWLIST_DEFAULT = ["CC0-1.0", "CC0", "CC-BY-4.0", "CC-BY-SA-4.0", "project"]

# Must match src/asset_pack.cpp.
PACK_KEY = bytes.fromhex("7a3f1c9e5b2d8640a1f0c3e7b9d2546f8c1e0a4b6d9f2c3e5a7b8c9d0e1f2436")
# Release manifests are signed with Ed25519 (audit P6-3). The private key stays
# outside the shipped package; override the path with VK_TRIANGLE_SIGNING_KEY.
OPENSSL_BIN = shutil.which("openssl") or "openssl"
SIGNING_PRIV = Path(os.environ.get("VK_TRIANGLE_SIGNING_KEY",
    str(ROOT / "packaging" / "release_signing_key.pem")))
SIGNING_PUB = ROOT / "packaging" / "release_signing_pub.pem"
MAGIC = b"VKASSET1"
HEADER_PREFIX = struct.Struct("<8sIIIIII16s")  # 48 bytes
MAC_SIZE = 32
HEADER_SIZE = HEADER_PREFIX.size + MAC_SIZE  # 80 bytes
PACK_TYPES = {"image": 0, "hdr": 1, "blob": 2}
BANNED_EXTENSIONS = {
    ".fbx", ".obj", ".gltf", ".exr", ".tif", ".tiff", ".psd", ".blend", ".zip",
    ".jpg", ".jpeg", ".png", ".bmp", ".tga",
}


def log(msg):
    print(f"[package] {msg}", flush=True)


def ensure_signing_keys(priv_path=None, pub_path=None):
    priv = Path(priv_path) if priv_path else SIGNING_PRIV
    pub = Path(pub_path) if pub_path else SIGNING_PUB
    if priv.exists() and pub.exists():
        return priv, pub
    priv.parent.mkdir(parents=True, exist_ok=True)
    pub.parent.mkdir(parents=True, exist_ok=True)
    if not priv.exists():
        r = subprocess.run([OPENSSL_BIN, "genpkey", "-algorithm", "ED25519", "-out", str(priv)],
                           capture_output=True)
        if r.returncode != 0:
            raise RuntimeError("openssl genpkey failed: " + r.stderr.decode(errors="replace"))
    r = subprocess.run([OPENSSL_BIN, "pkey", "-in", str(priv), "-pubout", "-out", str(pub)],
                       capture_output=True)
    if r.returncode != 0:
        raise RuntimeError("openssl pubout failed: " + r.stderr.decode(errors="replace"))
    return priv, pub


def sign_ed25519(data, priv_path=None, pub_path=None):
    priv, _ = ensure_signing_keys(priv_path, pub_path)
    with tempfile.TemporaryDirectory() as tmp:
        in_path = Path(tmp) / "data.bin"
        sig_path = Path(tmp) / "data.sig"
        in_path.write_bytes(data)
        r = subprocess.run([OPENSSL_BIN, "pkeyutl", "-sign", "-inkey", str(priv), "-rawin",
                            "-in", str(in_path), "-out", str(sig_path)], capture_output=True)
        if r.returncode != 0:
            raise RuntimeError("openssl sign failed: " + r.stderr.decode(errors="replace"))
        sig = sig_path.read_bytes()
    if len(sig) != 64:
        raise RuntimeError(f"unexpected Ed25519 signature size {len(sig)}")
    return base64.b64encode(sig).decode("ascii")


def verify_ed25519(data, sig_b64, pub_path=None):
    pub = Path(pub_path) if pub_path else SIGNING_PUB
    if not pub.exists():
        return False
    try:
        sig = base64.b64decode(str(sig_b64).strip(), validate=True)
    except Exception:
        return False
    if len(sig) != 64:
        return False
    with tempfile.TemporaryDirectory() as tmp:
        in_path = Path(tmp) / "data.bin"
        sig_path = Path(tmp) / "data.sig"
        in_path.write_bytes(data)
        sig_path.write_bytes(sig)
        r = subprocess.run([OPENSSL_BIN, "pkeyutl", "-verify", "-pubin", "-inkey", str(pub),
                            "-rawin", "-in", str(in_path), "-sigfile", str(sig_path)],
                           capture_output=True)
        return r.returncode == 0


def xor_keystream(data, nonce):
    out = bytearray(len(data))
    blocks = (len(data) + 31) // 32
    for i in range(blocks):
        stream = hmac.new(PACK_KEY, nonce + struct.pack("<I", i), hashlib.sha256).digest()
        off = i * 32
        chunk = data[off:off + len(stream)]
        if not chunk:
            break
        n = len(chunk)
        value = int.from_bytes(chunk, "little") ^ int.from_bytes(stream[:n], "little")
        out[off:off + n] = value.to_bytes(n, "little")
    return bytes(out)


def make_pack(payload, ptype, width=0, height=0):
    nonce = hashlib.sha256(PACK_KEY + struct.pack("<I", ptype) + payload).digest()[:16]
    cipher = xor_keystream(payload, nonce)
    prefix = HEADER_PREFIX.pack(MAGIC, 1, ptype, int(width), int(height), len(payload),
                                len(cipher), nonce)
    mac = hmac.new(PACK_KEY, prefix + cipher, hashlib.sha256).digest()
    return prefix + mac + cipher


def verify_pack_bytes(data, path="<bytes>"):
    if len(data) < HEADER_SIZE:
        raise ValueError(f"{path}: pack too small")
    magic, version, ptype, width, height, plain_size, payload_size, nonce = \
        HEADER_PREFIX.unpack_from(data, 0)
    if magic != MAGIC:
        raise ValueError(f"{path}: bad magic")
    if version != 1:
        raise ValueError(f"{path}: unsupported version {version}")
    if ptype not in PACK_TYPES.values():
        raise ValueError(f"{path}: unknown pack type {ptype}")
    if plain_size != payload_size:
        raise ValueError(f"{path}: plaintext/payload size mismatch")
    if plain_size > 512 * 1024 * 1024:
        raise ValueError(f"{path}: plaintext size out of range")
    if HEADER_SIZE + payload_size != len(data):
        raise ValueError(f"{path}: size mismatch (truncated or extended)")
    if ptype == PACK_TYPES["image"] and (
            width == 0 or height == 0 or width > 16384 or height > 16384):
        raise ValueError(f"{path}: image dimensions out of range")
    if ptype == PACK_TYPES["hdr"] and (
            (width != 0 and width > 16384) or (height != 0 and height > 16384)):
        raise ValueError(f"{path}: HDR dimensions out of range")
    stored_mac = data[48:48 + MAC_SIZE]
    expected = hmac.new(PACK_KEY, data[:48] + data[HEADER_SIZE:], hashlib.sha256).digest()
    if not hmac.compare_digest(stored_mac, expected):
        raise ValueError(f"{path}: tamper check failed")
    plain = xor_keystream(data[HEADER_SIZE:], nonce)
    if len(plain) != plain_size:
        raise ValueError(f"{path}: decrypted size mismatch")
    return {"type": ptype, "width": width, "height": height, "payload_size": payload_size,
            "plain": plain}


def get_pil():
    try:
        from PIL import Image
        return Image
    except ImportError as exc:
        raise RuntimeError("Pillow is required for texture and GLB cooking") from exc


def encode_image(Image, img, max_size, quality):
    if max_size and max(img.size) > max_size:
        scale = float(max_size) / float(max(img.size))
        new_w = max(1, int(round(img.size[0] * scale)))
        new_h = max(1, int(round(img.size[1] * scale)))
        img = img.resize((new_w, new_h), Image.Resampling.LANCZOS)
    has_alpha = img.mode in ("RGBA", "LA") or (img.mode == "P" and "transparency" in img.info)
    buf = io.BytesIO()
    if has_alpha:
        if img.mode not in ("RGBA", "LA"):
            img = img.convert("RGBA")
        img.save(buf, format="PNG", compress_level=6)
        mime = "image/png"
    else:
        if img.mode not in ("RGB", "L"):
            img = img.convert("RGB")
        img.save(buf, format="JPEG", quality=int(quality), optimize=False,
                 subsampling=1 if img.mode == "RGB" else 0)
        mime = "image/jpeg"
    return buf.getvalue(), mime, img.size[0], img.size[1]


def texture_quality(map_name):
    if map_name == "normal":
        return 94
    if map_name in ("height", "roughness", "ao"):
        return 88
    if map_name == "swatch":
        return 86
    return 90


def cook_texture(src_path, dst_path, map_name, max_size):
    Image = get_pil()
    if not src_path.exists():
        return None
    with Image.open(src_path) as img:
        img.load()
        data, _mime, width, height = encode_image(
            Image, img, max_size, texture_quality(map_name))
    dst_path.parent.mkdir(parents=True, exist_ok=True)
    dst_path.write_bytes(make_pack(data, PACK_TYPES["image"], width, height))
    return {"width": width, "height": height, "bytes": dst_path.stat().st_size}


def resolve_uri_bytes(uri, base_dir):
    if uri.startswith("data:"):
        _, encoded = uri.split(",", 1)
        return base64.b64decode(encoded)
    return (base_dir / uri.replace("\\", "/")).read_bytes()


def read_gltf_source(path):
    if path.suffix.lower() == ".glb":
        raw = path.read_bytes()
        magic, _version, _length = struct.unpack_from("<4sII", raw, 0)
        if magic != b"glTF":
            raise ValueError(f"{path}: not a GLB")
        pos = 12
        doc = None
        bin_chunk = b""
        while pos + 8 <= len(raw):
            clen, ctype = struct.unpack_from("<II", raw, pos)
            pos += 8
            chunk = raw[pos:pos + clen]
            pos += clen
            if ctype == 0x4E4F534A:
                doc = json.loads(chunk.decode("utf-8").rstrip("\x00 "))
            elif ctype == 0x004E4942:
                bin_chunk = chunk
        if doc is None:
            raise ValueError(f"{path}: missing JSON chunk")
        return doc, bin_chunk, path.parent
    doc = json.loads(path.read_text(encoding="utf-8"))
    return doc, b"", path.parent


def cook_glb(src_path, dst_path, max_tex):
    Image = get_pil()
    doc, bin_chunk, base_dir = read_gltf_source(src_path)
    buffers = []
    for buf in doc.get("buffers", []):
        if "uri" in buf and buf["uri"]:
            buffers.append(resolve_uri_bytes(buf["uri"], base_dir))
        else:
            length = int(buf.get("byteLength", len(bin_chunk)))
            buffers.append(bin_chunk[:length])
    old_views = []
    for view in doc.get("bufferViews", []):
        buf = buffers[int(view.get("buffer", 0))]
        off = int(view.get("byteOffset", 0))
        length = int(view.get("byteLength", 0))
        old_views.append(buf[off:off + length])

    referenced = set()
    for acc in doc.get("accessors", []):
        if "bufferView" in acc:
            referenced.add(int(acc["bufferView"]))
        sparse = acc.get("sparse")
        if sparse:
            referenced.add(int(sparse["indices"]["bufferView"]))
            referenced.add(int(sparse["values"]["bufferView"]))

    cooked_images = []
    for img in doc.get("images", []):
        raw = None
        if img.get("uri"):
            try:
                raw = resolve_uri_bytes(img["uri"], base_dir)
            except OSError:
                raw = None
        elif "bufferView" in img:
            raw = old_views[int(img["bufferView"])]
        if raw is None:
            cooked_images.append(None)
            continue
        try:
            with Image.open(io.BytesIO(raw)) as pil:
                pil.load()
                data, mime, _w, _h = encode_image(Image, pil, max_tex, 90)
            cooked_images.append((data, mime))
        except Exception:
            mime = img.get("mimeType", "image/png")
            cooked_images.append((raw, mime))

    new_blob = bytearray()
    new_views = []

    def add_view(data, extra=None):
        while len(new_blob) % 4:
            new_blob.append(0)
        offset = len(new_blob)
        new_blob.extend(data)
        view = {"buffer": 0, "byteOffset": offset, "byteLength": len(data)}
        if extra:
            view.update(extra)
        new_views.append(view)
        return len(new_views) - 1

    remap = {}
    for old_idx in sorted(referenced):
        if old_idx >= len(old_views):
            continue
        old_view = doc["bufferViews"][old_idx]
        extra = {}
        for key in ("byteStride", "target", "name"):
            if key in old_view:
                extra[key] = old_view[key]
        remap[old_idx] = add_view(old_views[old_idx], extra)

    for acc in doc.get("accessors", []):
        if "bufferView" in acc:
            acc["bufferView"] = remap[int(acc["bufferView"])]
        sparse = acc.get("sparse")
        if sparse:
            sparse["indices"]["bufferView"] = remap[int(sparse["indices"]["bufferView"])]
            sparse["values"]["bufferView"] = remap[int(sparse["values"]["bufferView"])]

    for index, img in enumerate(doc.get("images", [])):
        cooked = cooked_images[index] if index < len(cooked_images) else None
        if cooked is None:
            continue
        data, mime = cooked
        view_index = add_view(data)
        img.pop("uri", None)
        img["bufferView"] = view_index
        img["mimeType"] = mime

    doc["bufferViews"] = new_views
    doc["buffers"] = [{"byteLength": len(new_blob)}]
    json_bytes = json.dumps(doc, separators=(",", ":")).encode("utf-8")
    json_bytes += b" " * ((4 - len(json_bytes) % 4) % 4)
    bin_bytes = bytes(new_blob)
    bin_bytes += b"\x00" * ((4 - len(bin_bytes) % 4) % 4)
    total = 12 + 8 + len(json_bytes) + 8 + len(bin_bytes)
    out = bytearray()
    out += struct.pack("<4sII", b"glTF", 2, total)
    out += struct.pack("<II", len(json_bytes), 0x4E4F534A) + json_bytes
    out += struct.pack("<II", len(bin_bytes), 0x004E4942) + bin_bytes
    dst_path.parent.mkdir(parents=True, exist_ok=True)
    dst_path.write_bytes(bytes(out))
    return {"bytes": dst_path.stat().st_size}


def find_gltf_file(folder):
    candidates = []
    for path in folder.iterdir():
        if path.is_file() and path.suffix.lower() in (".gltf", ".glb"):
            candidates.append(path)
    if not candidates:
        return None
    for path in candidates:
        if "_4k" in path.name.lower():
            return path
    return sorted(candidates)[0]


def load_metadata_rows():
    if not METADATA_PATH.exists():
        return []
    try:
        return json.loads(METADATA_PATH.read_text(encoding="utf-8")).get("rows", [])
    except Exception:
        return []


def find_metadata_row(rows, rel_path, name):
    rel = rel_path.replace("\\", "/").rstrip("/")
    matches = [r for r in rows if str(r.get("path", "")).replace("\\", "/").rstrip("/") == rel]
    if not matches and name:
        matches = [r for r in rows if r.get("asset") == name]
    return matches[0] if matches else None


def provenance_from_row(row, name):
    if not row:
        return {"source": "", "licence": "", "orderNumber": ""}
    licence = str(row.get("licence") or "").strip()
    source = str(row.get("source") or "").strip()
    order = ""
    low = licence.lower()
    if low.startswith("cc0"):
        order = "N/A (CC0 public domain)"
    elif low == "project":
        order = "N/A (project)"
    return {"source": source, "licence": licence, "orderNumber": order}


# ---- X-5: source pins, derived-asset transforms and the licence approval gate ----
def load_source_pins(path=None):
    p = Path(path) if path else PINS_PATH
    if not p.exists():
        return None
    try:
        return json.loads(p.read_text(encoding="utf-8"))
    except Exception:
        return None


def tool_sha256(rel_tool):
    path = ROOT / rel_tool
    return sha256_file(path) if path.exists() else ""


def inputs_digest(source_files):
    """Order-independent digest over pinned inputs [{path, sha256}]"""
    h = hashlib.sha256()
    for item in sorted(source_files, key=lambda it: str(it.get("path", ""))):
        h.update(str(item.get("path", "")).encode("utf-8"))
        h.update(b"\0")
        h.update(str(item.get("sha256", "")).encode("ascii"))
        h.update(b"\n")
    return h.hexdigest()


def source_files_for(path_rel):
    root = ROOT / path_rel
    files = []
    if root.is_file():
        files = [root]
    elif root.is_dir():
        files = [p for p in sorted(root.rglob("*")) if p.is_file()]
    return [{"path": p.relative_to(ROOT).as_posix(), "bytes": p.stat().st_size,
             "sha256": sha256_file(p)} for p in files]


def licence_approval_ok(licence, approval, policy):
    """Allowlisted licences pass; anything else (purchased, third-party) needs an
    explicit licenceApproval {approved: true, approvedBy, approvedAt} record."""
    allow = [str(a).lower() for a in (policy or {}).get("allowlist", LICENCE_ALLOWLIST_DEFAULT)]
    low = str(licence or "").strip().lower()
    if any(low == a or low.startswith(a) for a in allow):
        return True, ""
    if isinstance(approval, dict) and approval.get("approved") is True:
        if str(approval.get("approvedBy", "")).strip() and str(approval.get("approvedAt", "")).strip():
            return True, ""
        return False, f"licence approval record lacks approvedBy/approvedAt ({licence})"
    return False, f"licence not approved ({licence})"


def derived_from_pin(pins, pin_path, params):
    pin = pins["sources"][pin_path]
    return {
        "pin": pin_path,
        "inputsSha256": pin["inputsSha256"],
        "cookTool": pin["cook"]["tool"],
        "cookToolSha256": pin["cook"]["toolSha256"],
        "cookParams": params,
        "sourceArchive": pin["sourceArchive"]["state"],
    }


def build_source_pins():
    content = json.loads(CONTENT_CONFIG.read_text(encoding="utf-8"))
    rows = load_metadata_rows()
    tool_rel = COOK_TOOL
    tool_hash = sha256_file(ROOT / tool_rel)
    policy = {
        "allowlist": list(LICENCE_ALLOWLIST_DEFAULT),
        "rule": ("Allowlisted licences may be packaged. Any other licence (purchased or "
                 "third-party) needs licenceApproval {approved: true, approvedBy, approvedAt} "
                 "on the asset entry or pin; packaging and verify fail without it."),
    }
    sources = {}
    gaps = {}

    def add_pin(path_rel, kind, prov, params):
        inputs = source_files_for(path_rel)
        if not inputs:
            raise FileNotFoundError(f"no source files to pin under {path_rel}")
        ok, reason = licence_approval_ok(prov.get("licence", ""), prov.get("licenceApproval"), policy)
        if not ok:
            raise RuntimeError(f"{path_rel}: {reason}")
        origin = str(prov.get("source", ""))
        sources[path_rel] = {
            "kind": kind,
            "path": path_rel,
            "origin": origin,
            "licence": prov.get("licence", ""),
            "licenceApproved": ok,
            "inputs": inputs,
            "inputsSha256": inputs_digest(inputs),
            "cook": {"tool": tool_rel, "toolSha256": tool_hash, "params": params},
            "sourceArchive": {
                "state": "repo-files-pinned",
                "externalOrigin": origin,
                "externalSha256": "",
                "note": ("original download archive is not redistributed; the extracted "
                         "repo source files are pinned by sha256 instead"),
            },
        }
        gaps[path_rel] = {
            "note": (f"external archive for {path_rel} not vendored (origin: "
                     f"{origin or 'unknown'}); the extracted repo files are pinned"),
        }

    for set_name in content.get("textureSets", []):
        row = find_metadata_row(rows, f"assets_src/textures/{set_name}", set_name)
        prov = provenance_from_row(row, set_name)
        if set_name in content.get("textureProvenance", {}):
            prov = dict(content["textureProvenance"][set_name])
        add_pin(f"assets_src/textures/{set_name}", "textureSet", prov, "cook_texture")
    for list_name, root_rel, kind in (("modelDirs", "assets_src/models", "model"),
                                      ("packDirs", "assets_src/packs", "pack")):
        for folder in content.get(list_name, []):
            row = find_metadata_row(rows, f"{root_rel}/{folder}", folder)
            prov = provenance_from_row(row, folder)
            add_pin(f"{root_rel}/{folder}", kind, prov, "cook_glb")
    sky_cfg = content.get("sky")
    if sky_cfg:
        prov = {"source": sky_cfg.get("origin", sky_cfg.get("source", "")),
                "licence": sky_cfg.get("licence", ""),
                "licenceApproval": sky_cfg.get("licenceApproval")}
        add_pin(sky_cfg.get("source", "assets/sky.hdr"), "sky", prov, "make_pack_hdr")
    return {
        "format": "vk_triangle_source_pins",
        "version": 1,
        "generatedBy": "python tools/package_release.py --write-pins",
        "licencePolicy": policy,
        "sources": sources,
        "acceptedExternalGaps": gaps,
    }


def write_source_pins():
    pins = build_source_pins()
    PINS_PATH.write_text(json.dumps(pins, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    log(f"wrote {PINS_PATH.relative_to(ROOT).as_posix()}: {len(pins['sources'])} pinned sources, "
        f"{len(pins['acceptedExternalGaps'])} acknowledged external gaps")
    return pins


def validate_asset_entry(entry, pins=None):
    for key in ("id", "kind", "source", "licence", "orderNumber"):
        value = str(entry.get(key, "")).strip()
        if not value:
            return f"{entry.get('id', '?')}: missing {key}"
        if key in ("licence", "orderNumber"):
            low = value.lower()
            if low in ("?", "-", "n/a", "unknown") or "unknown" in low or "verify" in low:
                return f"{entry.get('id', '?')}: incomplete {key} ({value})"
    if not entry.get("files"):
        return f"{entry.get('id', '?')}: no files"
    policy = (pins or {}).get("licencePolicy", {})
    ok, reason = licence_approval_ok(entry.get("licence", ""), entry.get("licenceApproval"), policy)
    if not ok:
        return f"{entry.get('id', '?')}: {reason}"
    derived = entry.get("derived")
    if not isinstance(derived, dict):
        return f"{entry.get('id', '?')}: missing derived-asset transform record"
    for key in ("pin", "cookTool", "cookToolSha256", "cookParams", "inputsSha256"):
        if not str(derived.get(key, "")).strip():
            return f"{entry.get('id', '?')}: derived record missing {key}"
    for key in ("cookToolSha256", "inputsSha256"):
        val = str(derived.get(key, ""))
        if len(val) != 64 or any(c not in "0123456789abcdef" for c in val):
            return f"{entry.get('id', '?')}: derived {key} is not a sha256 hex digest"
    if pins is not None:
        pin = (pins.get("sources") or {}).get(derived.get("pin"))
        if not isinstance(pin, dict):
            return (f"{entry.get('id', '?')}: derived pin not found in "
                    f"packaging/source_pins.json ({derived.get('pin')})")
        if pin.get("inputsSha256") != derived.get("inputsSha256"):
            return f"{entry.get('id', '?')}: derived inputs digest does not match the pin ledger"
        if (pin.get("cook") or {}).get("toolSha256") != derived.get("cookToolSha256"):
            return f"{entry.get('id', '?')}: derived cook tool digest does not match the pin ledger"
        archive = pin.get("sourceArchive") or {}
        if not str(archive.get("externalSha256", "")).strip():
            gaps = pins.get("acceptedExternalGaps") or {}
            if derived.get("pin") not in gaps:
                return (f"{entry.get('id', '?')}: external source archive is not pinned and "
                        "not acknowledged in acceptedExternalGaps")
        tool_rel = str((pin.get("cook") or {}).get("tool", ""))
        if tool_rel:
            current = tool_sha256(tool_rel)
            if current and current != pin["cook"]["toolSha256"]:
                return (f"{entry.get('id', '?')}: {tool_rel} changed since source_pins.json "
                        "was written; re-run --write-pins")
        src_rel = str(pin.get("path", ""))
        if src_rel and (ROOT / src_rel).exists():
            current_inputs = inputs_digest(source_files_for(src_rel))
            if current_inputs != pin.get("inputsSha256"):
                return (f"{entry.get('id', '?')}: source inputs changed since "
                        f"source_pins.json was written ({src_rel}); re-run --write-pins")
    return None


def validate_manifest_assets(manifest, pins=None):
    errors = []
    assets = manifest.get("assets")
    if not isinstance(assets, list) or not assets:
        return ["manifest has no assets list"]
    for entry in assets:
        problem = validate_asset_entry(entry, pins)
        if problem:
            errors.append(problem)
    return errors


def copy_runtime(out_dir, engine_path):
    if not engine_path.exists():
        raise FileNotFoundError(f"Release engine not found: {engine_path}")
    out_dir.mkdir(parents=True, exist_ok=True)
    shutil.copy2(engine_path, out_dir / "vk_triangle.exe")
    build_dir = engine_path.parent
    shader_src = build_dir / "shaders"
    shader_dst = out_dir / "shaders"
    if shader_src.exists():
        shader_dst.mkdir(parents=True, exist_ok=True)
        count = 0
        for spv in sorted(shader_src.glob("*.spv")):
            shutil.copy2(spv, shader_dst / spv.name)
            count += 1
        log(f"copied {count} shader modules")
    else:
        log("WARNING: build shaders directory missing")
    sl_src = build_dir / "streamline"
    if sl_src.exists():
        sl_dst = out_dir / "streamline"
        sl_dst.mkdir(parents=True, exist_ok=True)
        count = 0
        for dll in sorted(sl_src.glob("*.dll")):
            shutil.copy2(dll, sl_dst / dll.name)
            count += 1
        log(f"copied {count} Streamline DLLs")
    else:
        log("WARNING: Streamline DLL directory missing")


def write_package_configs(out_dir):
    assets_dir = out_dir / "assets"
    assets_dir.mkdir(parents=True, exist_ok=True)
    for name in ("optics.cfg", "lighting.cfg", "weather_grade.cube"):
        src = ROOT / "assets" / name
        if src.exists():
            shutil.copy2(src, assets_dir / name)
    lighting = assets_dir / "lighting.cfg"
    if lighting.exists():
        with lighting.open("a", encoding="utf-8") as f:
            f.write("\n# Packaged runtime layout (cooked assets only)\n")
            f.write("modelsDir = assets_cooked/models\n")
            f.write("packsDir = assets_cooked/packs\n")
            f.write("texturesDir = assets_cooked/textures\n")
            f.write("assetSrcDir = assets_cooked\n")
            f.write("assetCookedDir = assets_cooked\n")
            f.write("skyPath = assets/sky.vkasset\n")
    run_bat = out_dir / "run_game.bat"
    run_bat.write_text("@echo off\r\ncd /d \"%~dp0\"\r\nstart \"\" vk_triangle.exe %*\r\n",
                       encoding="ascii")
    copy_music_assets(assets_dir)


def copy_music_assets(assets_dir):
    music_src = ROOT / "assets" / "audio" / "music"
    if not music_src.is_dir():
        log("WARNING: music asset directory missing")
        return
    music_dst = assets_dir / "audio" / "music"
    music_dst.mkdir(parents=True, exist_ok=True)
    count = 0
    for item in sorted(music_src.iterdir()):
        if item.is_file():
            shutil.copy2(item, music_dst / item.name)
            count += 1
    log(f"copied {count} music files")


def copy_scene_files(out_dir, content):
    for rel in content.get("sceneFiles", []):
        src = ROOT / rel
        if not src.is_file():
            raise FileNotFoundError(f"scene file missing: {src}")
        if not rel.endswith(".scene.json"):
            raise ValueError(f"sceneFiles entry is not a .scene.json: {rel}")
        dst = out_dir / rel
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(src, dst)
        log(f"copied scene {rel}")


def cook_content(out_dir, content, tex_size):
    pins = load_source_pins()
    if pins is None:
        raise RuntimeError("packaging/source_pins.json missing; run: python tools/package_release.py --write-pins")
    rows = load_metadata_rows()
    asset_manifest = []
    cooked_dir = out_dir / "assets_cooked"

    texture_root = ROOT / "assets_src" / "textures"
    for set_name in content.get("textureSets", []):
        src_dir = texture_root / set_name
        if not src_dir.is_dir():
            raise FileNotFoundError(f"texture set missing: {src_dir}")
        files = []
        source_files = []
        for map_name in content.get("textureMaps", []):
            src_file = None
            for ext in (".jpg", ".png"):
                candidate = src_dir / (map_name + ext)
                if candidate.exists():
                    src_file = candidate
                    break
            if src_file is None:
                continue
            cap = 256 if map_name == "swatch" else tex_size
            dst = cooked_dir / "textures" / set_name / (map_name + ".vkasset")
            cook_texture(src_file, dst, map_name, cap)
            files.append(dst.relative_to(out_dir).as_posix())
            source_files.append(src_file.relative_to(ROOT).as_posix())
        if not files:
            raise FileNotFoundError(f"no usable maps in texture set {set_name}")
        row = find_metadata_row(rows, f"assets_src/textures/{set_name}", set_name)
        prov = provenance_from_row(row, set_name)
        if set_name in content.get("textureProvenance", {}):
            prov = dict(content["textureProvenance"][set_name])
        pin_path = f"assets_src/textures/{set_name}"
        approved, _reason = licence_approval_ok(prov.get("licence", ""),
                                                prov.get("licenceApproval"),
                                                pins.get("licencePolicy", {}))
        entry = {
            "id": set_name,
            "kind": "textureSet",
            "sourcePath": pin_path,
            "sourceFiles": source_files,
            "files": files,
            **prov,
            "licenceApproved": approved,
            "derived": derived_from_pin(pins, pin_path, f"cook_texture max={tex_size}"),
        }
        if prov.get("licenceApproval"):
            entry["licenceApproval"] = prov["licenceApproval"]
        asset_manifest.append(entry)
        log(f"cooked texture set {set_name}: {len(files)} maps")

    def cook_model_group(kind, list_name, root_rel):
        src_root = ROOT / root_rel
        out_root = cooked_dir / ("models" if kind == "model" else "packs")
        for folder in content.get(list_name, []):
            src_dir = src_root / folder
            if not src_dir.is_dir():
                raise FileNotFoundError(f"{kind} directory missing: {src_dir}")
            gltf_src = find_gltf_file(src_dir)
            if gltf_src is None:
                raise FileNotFoundError(f"{kind} has no glTF/GLB: {src_dir}")
            out_folder = out_root / folder
            out_folder.mkdir(parents=True, exist_ok=True)
            glb_dst = out_folder / (folder + ".glb")
            info = cook_glb(gltf_src, glb_dst, tex_size)
            files = [glb_dst.relative_to(out_dir).as_posix()]
            meta_src = src_dir / (folder + ".meta.json")
            if meta_src.exists():
                meta_dst = out_folder / (folder + ".meta.json")
                shutil.copy2(meta_src, meta_dst)
                files.append(meta_dst.relative_to(out_dir).as_posix())
            row = find_metadata_row(rows, f"{root_rel}/{folder}", folder)
            prov = provenance_from_row(row, folder)
            pin_path = f"{root_rel}/{folder}"
            approved, _reason = licence_approval_ok(prov.get("licence", ""),
                                                    prov.get("licenceApproval"),
                                                    pins.get("licencePolicy", {}))
            asset_manifest.append({
                "id": folder,
                "kind": kind,
                "sourcePath": pin_path,
                "sourceFiles": [gltf_src.relative_to(ROOT).as_posix()],
                "files": files,
                **prov,
                "licenceApproved": approved,
                "derived": derived_from_pin(pins, pin_path, f"cook_glb maxTex={tex_size}"),
            })
            log(f"cooked {kind} {folder}: glb {info['bytes']} bytes")

    cook_model_group("model", "modelDirs", "assets_src/models")
    cook_model_group("pack", "packDirs", "assets_src/packs")

    sky_cfg = content.get("sky")
    if sky_cfg:
        sky_src = ROOT / sky_cfg.get("source", "assets/sky.hdr")
        if not sky_src.exists():
            raise FileNotFoundError(f"sky source missing: {sky_src}")
        sky_dst = out_dir / "assets" / "sky.vkasset"
        sky_dst.write_bytes(make_pack(sky_src.read_bytes(), PACK_TYPES["hdr"]))
        sky_rel = sky_cfg.get("source", "assets/sky.hdr")
        sky_approved, _sky_reason = licence_approval_ok(sky_cfg.get("licence", ""),
                                                        sky_cfg.get("licenceApproval"),
                                                        pins.get("licencePolicy", {}))
        asset_manifest.append({
            "id": "sky",
            "kind": "sky",
            "sourcePath": sky_rel,
            "sourceFiles": [sky_rel],
            "files": ["assets/sky.vkasset"],
            "source": sky_cfg.get("source", ""),
            "licence": sky_cfg.get("licence", ""),
            "orderNumber": sky_cfg.get("orderNumber", ""),
            "licenceApproved": sky_approved,
            "derived": derived_from_pin(pins, sky_rel, "make_pack hdr"),
        })
        if sky_cfg.get("licenceApproval"):
            asset_manifest[-1]["licenceApproval"] = sky_cfg["licenceApproval"]
        # Fix source vs local path: provenance 'source' must describe origin, not
        # the repository path, so use the origin string when provided.
        asset_manifest[-1]["source"] = sky_cfg.get("origin", sky_cfg.get("source", ""))
        log(f"cooked sky pack: {sky_dst.stat().st_size} bytes")

    return asset_manifest


def sha256_file(path):
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest()


def write_signed_manifest(out_dir, assets):
    pins = load_source_pins()
    errors = []
    for entry in assets:
        problem = validate_asset_entry(entry, pins)
        if problem:
            errors.append(problem)
    if errors:
        raise RuntimeError("asset manifest validation failed: " + "; ".join(errors))

    file_entries = []
    for path in sorted(out_dir.rglob("*")):
        if not path.is_file():
            continue
        rel = path.relative_to(out_dir).as_posix()
        if rel in ("package_manifest.json", "package_manifest.sig"):
            continue
        file_entries.append({"path": rel, "bytes": path.stat().st_size,
                             "sha256": sha256_file(path)})
    manifest = {
        "format": "vk_triangle_package",
        "version": 1,
        "app": "vk_triangle",
        "appVersion": "0.1.0",
        "config": "Release",
        "sceneFormatVersion": 2,
        "assets": assets,
        "files": file_entries,
    }
    data = (json.dumps(manifest, indent=2, sort_keys=True) + "\n").encode("utf-8")
    signature = sign_ed25519(data)
    (out_dir / "package_manifest.json").write_bytes(data)
    (out_dir / "package_manifest.sig").write_text(signature + "\n", encoding="ascii")
    return manifest, len(file_entries)


def load_signed_manifest(package_dir):
    manifest_path = package_dir / "package_manifest.json"
    sig_path = package_dir / "package_manifest.sig"
    if not manifest_path.exists() or not sig_path.exists():
        raise FileNotFoundError("package manifest or signature missing")
    data = manifest_path.read_bytes()
    actual = sig_path.read_text(encoding="ascii").strip()
    if not verify_ed25519(data, actual):
        raise ValueError("package manifest Ed25519 signature does not match")
    return json.loads(data.decode("utf-8"))


def verify_package(package_dir, decode_packs=True):
    errors = []
    try:
        manifest = load_signed_manifest(package_dir)
    except Exception as exc:
        return [f"manifest: {exc}"]
    pins = load_source_pins()
    if pins is None:
        errors.append("packaging/source_pins.json missing; provenance pins cannot be verified")
    errors.extend(validate_manifest_assets(manifest, pins))
    by_path = {}
    for item in manifest.get("files", []):
        rel = item.get("path", "")
        path = package_dir / rel
        by_path[rel] = item
        if not path.exists():
            errors.append(f"missing file: {rel}")
            continue
        if path.stat().st_size != item.get("bytes"):
            errors.append(f"size mismatch: {rel}")
            continue
        if sha256_file(path) != item.get("sha256"):
            errors.append(f"hash mismatch: {rel}")
    pack_count = 0
    for path in sorted(package_dir.rglob("*")):
        if not path.is_file():
            continue
        rel = path.relative_to(package_dir).as_posix()
        if rel in ("package_manifest.json", "package_manifest.sig"):
            continue
        ext = path.suffix.lower()
        if ext in BANNED_EXTENSIONS:
            errors.append(f"source or editor file in package: {rel}")
        if "assets_src" in Path(rel).parts:
            errors.append(f"source asset directory in package: {rel}")
        if rel.endswith(".scene.json"):
            try:
                scene_data = json.loads(path.read_text(encoding="utf-8"))
                if (not isinstance(scene_data, dict) or scene_data.get("version") != 2 or
                        not isinstance(scene_data.get("instances", []), list)):
                    errors.append(f"invalid scene file: {rel}")
            except Exception as exc:
                errors.append(f"invalid scene JSON {rel}: {exc}")
        if ext == ".vkasset":
            pack_count += 1
            try:
                info = verify_pack_bytes(path.read_bytes(), rel)
                if decode_packs and info["type"] == PACK_TYPES["image"]:
                    get_pil()
                    from PIL import Image
                    with Image.open(io.BytesIO(info["plain"])) as pil:
                        pil.load()
                elif decode_packs and info["type"] == PACK_TYPES["hdr"]:
                    if not info["plain"].startswith(b"#?"):
                        errors.append(f"invalid HDR payload: {rel}")
            except Exception as exc:
                errors.append(str(exc))
        if rel not in by_path and not rel.startswith("assets_cache/"):
            errors.append(f"unlisted file in package: {rel}")
    for rel in sorted(by_path):
        if not (package_dir / rel).exists():
            continue
    log(f"verified {len(by_path)} listed files, {pack_count} encrypted packs, "
        f"{len(manifest.get('assets', []))} assets")
    return errors


def run_build():
    build_dir = ROOT / "build" / "windows-x64-release"
    if not (build_dir / "CMakeCache.txt").exists():
        log("Release build directory not configured; configuring preset")
        subprocess.run(["cmake", "--preset", "windows-x64-release"], cwd=ROOT, check=True)
    log("building Release preset")
    subprocess.run(["cmake", "--build", "--preset", "windows-x64-release"], cwd=ROOT, check=True)


def run_smoke(package_dir, screenshot_path, log_path):
    smoke_dir = package_dir.parent / (package_dir.name + "_smoke")
    if smoke_dir.exists():
        shutil.rmtree(smoke_dir)
    shutil.copytree(package_dir, smoke_dir)
    engine = smoke_dir / "vk_triangle.exe"
    if not engine.exists():
        return False, f"packaged exe missing: {engine}"
    args = [
        str(engine),
        "--scene", "sandbox",
        "--frames", "3",
        "--width", "640",
        "--height", "360",
        "--max-tex-size", "512",
        "--screenshot", str(screenshot_path),
    ]
    log_path.parent.mkdir(parents=True, exist_ok=True)
    if screenshot_path.exists():
        screenshot_path.unlink()
    with log_path.open("w", encoding="utf-8", errors="replace") as logf:
        logf.write("CMD " + " ".join(args) + "\n")
        logf.flush()
        proc = subprocess.run(args, cwd=smoke_dir, stdout=logf, stderr=subprocess.STDOUT,
                              timeout=300)
    text = log_path.read_text(encoding="utf-8", errors="replace")
    failures = []
    if proc.returncode != 0:
        failures.append(f"exit code {proc.returncode}")
    if not screenshot_path.exists() or screenshot_path.stat().st_size == 0:
        failures.append("screenshot missing or empty")
    if "[model] failed to load" in text:
        failures.append("model failed to load")
    if "failed to decode" in text.lower() or "tamper check failed" in text.lower():
        failures.append("asset decode failure in log")
    old_save_name = ""
    old_save_hash = ""
    if not failures:
        save_src = ROOT / "tools" / "tests" / "wall_test.scene.json"
        if save_src.exists():
            saves_dir = smoke_dir / "saves"
            saves_dir.mkdir(parents=True, exist_ok=True)
            shutil.copy2(save_src, saves_dir / "old_wall_test.scene.json")
            old_shot = screenshot_path.with_name(screenshot_path.stem + "_old_save" +
                                                 screenshot_path.suffix)
            old_log = log_path.with_name(log_path.stem + "_old_save" + log_path.suffix)
            if old_shot.exists():
                old_shot.unlink()
            old_args = [
                str(engine),
                "--scene", "sandbox",
                "--scene-file", "saves/old_wall_test.scene.json",
                "--frames", "3",
                "--width", "640",
                "--height", "360",
                "--max-tex-size", "512",
                "--screenshot", str(old_shot),
            ]
            with old_log.open("w", encoding="utf-8", errors="replace") as logf:
                logf.write("CMD " + " ".join(old_args) + "\n")
                logf.flush()
                old_proc = subprocess.run(old_args, cwd=smoke_dir, stdout=logf,
                                          stderr=subprocess.STDOUT, timeout=300)
            old_text = old_log.read_text(encoding="utf-8", errors="replace")
            if old_proc.returncode != 0:
                failures.append(f"old-save exit code {old_proc.returncode}")
            if not old_shot.exists() or old_shot.stat().st_size == 0:
                failures.append("old-save screenshot missing or empty")
            if "loaded manifest saves/old_wall_test.scene.json" not in old_text:
                failures.append("old save did not load in packaged runtime")
            if "unknown scene version" in old_text.lower():
                failures.append("old save compatibility error")
            old_save_name = old_log.name
            for needle in old_text.splitlines():
                if "loaded manifest saves/old_wall_test.scene.json" in needle:
                    if "hash=" in needle:
                        old_save_hash = needle.split("hash=")[-1].strip()
                    break
        else:
            failures.append("tools/tests/wall_test.scene.json missing for old-save check")
    # Every shipped scene template must load from the packaged runtime.
    template_root = smoke_dir / "projects" / "templates"
    template_scenes = sorted(template_root.glob("*.scene.json")) if template_root.exists() else []
    if not template_scenes:
        failures.append("no shipped scene templates in package")
    for scene_path in template_scenes:
        rel = scene_path.relative_to(smoke_dir).as_posix()
        t_shot = screenshot_path.with_name(screenshot_path.stem + "_" + scene_path.stem + ".png")
        t_log = log_path.with_name(log_path.stem + "_" + scene_path.stem + ".log")
        if t_shot.exists():
            t_shot.unlink()
        t_args = [
            str(engine),
            "--scene", "sandbox",
            "--scene-file", rel,
            "--frames", "3",
            "--width", "640",
            "--height", "360",
            "--max-tex-size", "512",
            "--screenshot", str(t_shot),
        ]
        with t_log.open("w", encoding="utf-8", errors="replace") as logf:
            logf.write("CMD " + " ".join(t_args) + "\n")
            logf.flush()
            try:
                t_proc = subprocess.run(t_args, cwd=smoke_dir, stdout=logf,
                                        stderr=subprocess.STDOUT, timeout=300)
            except subprocess.TimeoutExpired:
                failures.append(f"template {rel} timed out")
                continue
        t_text = t_log.read_text(encoding="utf-8", errors="replace")
        if t_proc.returncode != 0:
            failures.append(f"template {rel} exit code {t_proc.returncode}")
        if not t_shot.exists() or t_shot.stat().st_size == 0:
            failures.append(f"template {rel} screenshot missing or empty")
        if f"loaded manifest {rel}" not in t_text:
            failures.append(f"template {rel} did not load")
        if "failed to load" in t_text.lower() or "VUID-" in t_text:
            failures.append(f"template {rel} load/validation failure")
    if failures:
        return False, "; ".join(failures)
    return True, (f"exit 0, isolated copy {smoke_dir}, capture {screenshot_path} "
                  f"({screenshot_path.stat().st_size} bytes), old save hash={old_save_hash} "
                  f"log={old_save_name}")


def make_update(old_dir, new_dir, out_dir):
    old_manifest = load_signed_manifest(old_dir)
    new_manifest = load_signed_manifest(new_dir)
    old_files = {f["path"]: f["sha256"] for f in old_manifest.get("files", [])}
    new_files = {f["path"]: f["sha256"] for f in new_manifest.get("files", [])}
    changed = sorted(p for p, h in new_files.items() if old_files.get(p) != h)
    removed = sorted(p for p in old_files if p not in new_files)
    if out_dir.exists():
        shutil.rmtree(out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)
    for rel in changed:
        src = new_dir / rel
        dst = out_dir / rel
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(src, dst)
    # Assets are the update chunks: a changed asset carries all of its files.
    asset_chunks = []
    for asset in new_manifest.get("assets", []):
        files = asset.get("files", [])
        if any(f in changed for f in files):
            asset_chunks.append({"id": asset.get("id"), "kind": asset.get("kind"),
                                 "files": [f for f in files if f in new_files]})
    update = {
        "format": "vk_triangle_update",
        "version": 1,
        "basePackageVersion": old_manifest.get("appVersion"),
        "packageVersion": new_manifest.get("appVersion"),
        "changedFiles": changed,
        "removedFiles": removed,
        "assets": asset_chunks,
    }
    (out_dir / "update_manifest.json").write_text(
        json.dumps(update, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    sig = sign_ed25519((out_dir / "update_manifest.json").read_bytes())
    (out_dir / "update_manifest.sig").write_text(sig + "\n", encoding="ascii")
    return update


def self_test():
    failures = []
    ensure_signing_keys()
    demo_sig = sign_ed25519(b"release manifest test")
    if not verify_ed25519(b"release manifest test", demo_sig):
        failures.append("Ed25519 signature rejected valid data")
    if verify_ed25519(b"release manifest tesT", demo_sig):
        failures.append("Ed25519 signature accepted tampered data")
    # 1. Manifest validation rejects missing provenance fields.
    bad_entries = [
        {"id": "a", "kind": "textureSet", "source": "x", "licence": "", "orderNumber": "x",
         "files": ["a"]},
        {"id": "b", "kind": "model", "source": "", "licence": "CC0-1.0", "orderNumber": "x",
         "files": ["b"]},
        {"id": "c", "kind": "model", "source": "x", "licence": "unknown", "orderNumber": "x",
         "files": ["c"]},
        {"id": "d", "kind": "model", "source": "x", "licence": "CC0-1.0", "orderNumber": "",
         "files": ["d"]},
        {"id": "e", "kind": "sky", "source": "x", "licence": "CC0-1.0", "orderNumber": "x",
         "files": []},
    ]
    for entry in bad_entries:
        if validate_asset_entry(entry) is None:
            failures.append(f"validation accepted bad entry {entry['id']}")
    test_pins = {
        "licencePolicy": {"allowlist": list(LICENCE_ALLOWLIST_DEFAULT)},
        "sources": {
            "assets_src/packs/test": {
                "path": "assets_src/packs/test",
                "inputsSha256": "a" * 64,
                "cook": {"tool": "", "toolSha256": "b" * 64},
                "sourceArchive": {"state": "repo-files-pinned", "externalSha256": "c" * 64},
            },
            "assets_src/packs/ext": {
                "path": "assets_src/packs/ext",
                "inputsSha256": "d" * 64,
                "cook": {"tool": "", "toolSha256": "b" * 64},
                "sourceArchive": {"state": "repo-files-pinned", "externalSha256": ""},
            },
        },
        "acceptedExternalGaps": {"assets_src/packs/ext": {"note": "self-test gap"}},
    }
    good = {
        "id": "ok", "kind": "model", "source": "https://example", "licence": "CC0-1.0",
        "orderNumber": "N/A (CC0 public domain)", "files": ["x"], "licenceApproved": True,
        "derived": {"pin": "assets_src/packs/test", "inputsSha256": "a" * 64,
                    "cookTool": "tools/package_release.py", "cookToolSha256": "b" * 64,
                    "cookParams": "cook_glb maxTex=1024", "sourceArchive": "repo-files-pinned"},
    }
    if validate_asset_entry(good, test_pins) is not None:
        failures.append("validation rejected good entry")
    # X-5 licence approval gate: allowlisted licences pass, purchased ones need a record.
    unapproved = dict(good, id="purchased", licence="CGTrader Standard")
    if validate_asset_entry(unapproved, test_pins) is None:
        failures.append("licence gate accepted an unapproved purchased licence")
    approved = dict(unapproved, licenceApproval={"approved": True, "approvedBy": "producer",
                                                 "approvedAt": "2026-12-25"})
    if validate_asset_entry(approved, test_pins) is not None:
        failures.append("licence gate rejected an approved licence")
    incomplete_approval = dict(unapproved, licenceApproval={"approved": True, "approvedBy": "producer"})
    if validate_asset_entry(incomplete_approval, test_pins) is None:
        failures.append("licence gate accepted an approval without approvedAt")
    # X-5 derived-asset transform record + pin ledger consistency.
    no_derived = {k: v for k, v in good.items() if k != "derived"}
    if validate_asset_entry(no_derived, test_pins) is None:
        failures.append("validation accepted an asset without a derived transform record")
    bad_tool = dict(good, derived=dict(good["derived"], cookToolSha256="0" * 64))
    if validate_asset_entry(bad_tool, test_pins) is None:
        failures.append("validation accepted a derived tool digest that differs from the pin ledger")
    bad_pin = dict(good, id="nopin", derived=dict(good["derived"], pin="assets_src/packs/missing"))
    if validate_asset_entry(bad_pin, test_pins) is None:
        failures.append("validation accepted a derived record with an unknown pin")
    bad_digest = dict(good, id="drift", derived=dict(good["derived"], inputsSha256="e" * 64))
    if validate_asset_entry(bad_digest, test_pins) is None:
        failures.append("validation accepted a derived digest that differs from the pinned inputs")
    gap_ok = dict(good, id="ext", derived=dict(good["derived"], pin="assets_src/packs/ext",
                                               inputsSha256="d" * 64))
    if validate_asset_entry(gap_ok, test_pins) is not None:
        failures.append("validation rejected an acknowledged external gap")
    gap_pins = dict(test_pins, acceptedExternalGaps={})
    if validate_asset_entry(gap_ok, gap_pins) is None:
        failures.append("validation accepted an unacknowledged external gap")
    # 2. Pack round-trip and tamper check.
    payload = b"tamper test payload " * 200
    packed = make_pack(payload, PACK_TYPES["blob"], 4, 5)
    info = verify_pack_bytes(packed)
    if info["plain"] != payload or info["width"] != 4 or info["height"] != 5:
        failures.append("pack round-trip mismatch")
    tampered = bytearray(packed)
    tampered[HEADER_SIZE + 10] ^= 0x01
    try:
        verify_pack_bytes(bytes(tampered))
        failures.append("tampered pack passed tamper check")
    except ValueError:
        pass
    # 3. Update delta only ships changed files.
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        old_dir = tmp / "old"
        new_dir = tmp / "new"
        delta_dir = tmp / "delta"
        for d, value in ((old_dir, "aaaa"), (new_dir, "bbbb")):
            (d / "assets_cooked").mkdir(parents=True)
            (d / "same.txt").write_text("same", encoding="utf-8")
            (d / "changed.vkasset").write_bytes(make_pack(
                value.encode(), PACK_TYPES["blob"]))
            manifest = {
                "appVersion": "0.1.0",
                "assets": [{"id": "changed", "kind": "blob", "source": "s", "licence": "CC0",
                            "orderNumber": "N/A", "files": ["changed.vkasset"]}],
                "files": [
                    {"path": "same.txt", "bytes": (d / "same.txt").stat().st_size,
                     "sha256": sha256_file(d / "same.txt")},
                    {"path": "changed.vkasset", "bytes": (d / "changed.vkasset").stat().st_size,
                     "sha256": sha256_file(d / "changed.vkasset")},
                ],
            }
            data = (json.dumps(manifest, indent=2, sort_keys=True) + "\n").encode("utf-8")
            (d / "package_manifest.json").write_bytes(data)
            (d / "package_manifest.sig").write_text(
                sign_ed25519(data) + "\n", encoding="ascii")
        update = make_update(old_dir, new_dir, delta_dir)
        if update["changedFiles"] != ["changed.vkasset"]:
            failures.append(f"unexpected changed files: {update['changedFiles']}")
        if not (delta_dir / "changed.vkasset").exists():
            failures.append("delta missing changed file")
        if (delta_dir / "same.txt").exists():
            failures.append("delta shipped unchanged file")
    ok = not failures
    for failure in failures:
        print(f"[package] SELF-TEST FAIL: {failure}")
    print(f"[package] self-test: manifest validation, provenance pins + licence gate, "
          f"tamper check, delta update -> {'PASS' if ok else 'FAIL'}")
    return ok


def main():
    ap = argparse.ArgumentParser(description="Build, cook, sign and verify a vk_triangle release package")
    ap.add_argument("--out", default=str(DEFAULT_OUT), help="output package directory")
    ap.add_argument("--skip-build", action="store_true", help="reuse existing Release executable")
    ap.add_argument("--tex-size", type=int, default=1024, help="max cooked texture size (longest edge)")
    ap.add_argument("--smoke", action="store_true", help="run packaged exe on a clean folder")
    ap.add_argument("--verify", default="", help="verify an existing package folder and exit")
    ap.add_argument("--verify-only", action="store_true", help="do not rebuild; verify --out")
    ap.add_argument("--make-update", nargs=3, metavar=("OLD", "NEW", "OUT"),
                    help="write a delta update folder containing only changed chunks")
    ap.add_argument("--self-test", action="store_true", help="run packer self-tests")
    ap.add_argument("--write-pins", action="store_true",
                    help="pin packaged source inputs, licences and cook transforms into packaging/source_pins.json")
    args = ap.parse_args()

    if args.self_test:
        return 0 if self_test() else 1

    if args.write_pins:
        write_source_pins()
        return 0

    if args.make_update:
        old_dir, new_dir, out_dir = [Path(p) for p in args.make_update]
        update = make_update(old_dir, new_dir, out_dir)
        print(f"[package] update delta {out_dir}: changed={len(update['changedFiles'])} "
              f"removed={len(update['removedFiles'])} assets={len(update['assets'])}")
        return 0

    if args.verify:
        errors = verify_package(Path(args.verify))
        for error in errors:
            print(f"[package] VERIFY FAIL: {error}")
        if errors:
            return 1
        print("[package] verify: PASS")
        return 0

    out_dir = Path(args.out)
    if args.verify_only:
        errors = verify_package(out_dir)
        for error in errors:
            print(f"[package] VERIFY FAIL: {error}")
        return 1 if errors else 0

    if not args.skip_build:
        run_build()
    engine_path = ROOT / "build" / "windows-x64-release" / "vk_triangle.exe"
    content = json.loads(CONTENT_CONFIG.read_text(encoding="utf-8"))
    if out_dir.exists():
        shutil.rmtree(out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)
    copy_runtime(out_dir, engine_path)
    write_package_configs(out_dir)
    copy_scene_files(out_dir, content)
    assets = cook_content(out_dir, content, args.tex_size)
    manifest, file_count = write_signed_manifest(out_dir, assets)
    log(f"manifest: {len(assets)} assets, {file_count} files, signed")
    errors = verify_package(out_dir)
    if errors:
        for error in errors:
            print(f"[package] VERIFY FAIL: {error}")
        return 1
    log(f"package written to {out_dir}")
    if args.smoke:
        shot = ROOT / "build" / "tests" / "l19_package_boot.png"
        log_path = ROOT / "build" / "tests" / "l19_package_boot.log"
        ok, detail = run_smoke(out_dir, shot, log_path)
        if ok:
            log(f"smoke: PASS ({detail}) log={log_path}")
        else:
            log(f"smoke: FAIL ({detail}) log={log_path}")
            return 1
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Exception as exc:
        print(f"[package] FAIL: {exc}", flush=True)
        sys.exit(1)
