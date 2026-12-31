# Release packaging (Phase 6, L19)

One command builds the Release game, cooks the runtime seed content into
encrypted `.vkasset` packs, writes a signed package manifest and verifies the
result:

```sh
python tools/package_release.py --smoke
```

Useful variants:

```sh
python tools/package_release.py --skip-build --smoke   # reuse the Release exe
python tools/package_release.py --verify build/package/vk_triangle
python tools/package_release.py --self-test
python tools/package_release.py --make-update OLD NEW DELTA_DIR
```

The output folder is `build/package/vk_triangle` (about 190 MB with 1024 px
cooked textures). It contains only cooked runtime data:

- `vk_triangle.exe`, `shaders/*.spv`, `streamline/*.dll`, `run_game.bat`
- `assets/optics.cfg`, `assets/lighting.cfg` (packaged asset dirs and
  `skyPath = assets/sky.vkasset`), `assets/weather_grade.cube`
- `assets/sky.vkasset`
- `assets/audio/music/crusader_calm.wav`, `crusader_tension.wav`, `crusader_danger.wav`, `crusader_music.json` (48 kHz mono 16-bit, 1,280,000 frames = 8 bars at 72 BPM; cooked offline by `tools/cook_crusader_music.py` from ACE-Step 1.5 output; the engine falls back to procedural loops if they are missing)
- `assets_cooked/textures/<set>/<map>.vkasset`
- `assets_cooked/models/<name>/<name>.glb` + `.meta.json`
- `assets_cooked/packs/<name>/<name>.glb` + `.meta.json`
- `package_manifest.json` and `package_manifest.sig`
- `projects/templates/*.scene.json` (the playable curated templates listed in `sceneFiles`)

No `assets_src` folder, FBX, OBJ, glTF, loose JPEG/PNG/HDR, EXR or archive is
copied. `package_release.py --verify` rejects any of those, parses every
shipped scene JSON (`version` 2 and an `instances` list), and checks every
listed file hash and the Ed25519 manifest signature.

## Cooked pack format

`src/asset_pack.h/.cpp` reads the `.vkasset` container used for textures and
the sky:

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 8 | magic `VKASSET1` |
| 8 | 4 | version (1) |
| 12 | 4 | type: 0 image bytes, 1 HDR bytes, 2 opaque blob |
| 16 | 8 | cooked width / height |
| 24 | 4 | plaintext size |
| 28 | 4 | payload size |
| 32 | 16 | nonce |
| 48 | 32 | HMAC-SHA256 over bytes 0..48 and the ciphertext |
| 80 | n | XOR keystream payload (HMAC-SHA256(key, nonce || counter)) |

The loader checks the HMAC before decrypting, so a changed, truncated or
extended file fails to load with `asset pack tamper check failed`. The HMAC
key is embedded in both the engine and packer and is therefore obfuscation and
accidental-corruption detection, not DRM: anyone holding the binary can forge a
pack. Release manifests and update manifests are signed separately with
Ed25519; `packaging/release_signing_pub.pem` verifies them while the private
key (`packaging/release_signing_key.pem`, override with
`VK_TRIANGLE_SIGNING_KEY`) never enters the package. Cooked model GLBs are
re-packed from glTF/GLB with all buffers and resized/re-encoded images embedded,
so the game never reads source texture folders.

## Content and provenance

`packaging/package_content.json` lists the seed texture sets, model folders,
pack folders and shipped scene templates. Provenance comes from `assets_metadata.json`; the six raw
Poly Haven sets without directory rows have explicit overrides there. The
manifest records `source`, `licence` and `orderNumber` for every asset and the
build fails if any field is empty, `unknown`, `verify` or `n/a`. The three
banquet packs are intentionally excluded because their licence row still says
"verify before redistribution"; add them only after that is resolved.

## Source pins, derived transforms and licence gate (audit X-5)

`packaging/source_pins.json` is the committed provenance ledger. Generate or
refresh it after adding or changing source content:

```sh
python tools/package_release.py --write-pins
```

It records, for every packaged source folder (and the sky HDR):

- `inputs`: every source file under the folder with size and SHA-256, plus an
  aggregate `inputsSha256` digest;
- `cook`: the cook tool (`tools/package_release.py`) and its SHA-256, and the
  cook operation (`cook_texture`, `cook_glb`, `make_pack_hdr`);
- `origin`, `licence` and `licenceApproved`;
- `sourceArchive`: external origin plus an honest note when the original
  download archive is not redistributed (all current entries are
  `repo-files-pinned`); each such gap is listed in `acceptedExternalGaps` so it
  is an explicit acknowledgement instead of a silent omission.

Every asset entry in `package_manifest.json` now carries:

- `licenceApproved`: true when the licence is in the policy allowlist
  (`CC0-1.0`, `CC0`, `CC-BY-4.0`, `CC-BY-SA-4.0`, `project`); any other licence
  (purchased, third-party) is rejected unless the entry has a
  `licenceApproval` record with `approved: true`, `approvedBy` and `approvedAt`;
- `derived`: `pin`, `inputsSha256`, `cookTool`, `cookToolSha256`, `cookParams`
  and `sourceArchive` state, i.e. the recorded transform from pinned inputs to
  the cooked output.

The gate runs at packaging time (`cook_content` refuses to run without the pins
file, `write_signed_manifest` validates every entry) and again on `--verify`:
a missing transform record, a pin missing from the ledger, an inputs digest or
cook tool digest that disagrees with the ledger, an unacknowledged external
gap, an unapproved licence, or a source folder / cook tool that changed since
the pins were written all fail verification with a named asset. Packages built
before X-5 therefore fail `--verify` until rebuilt with `--write-pins` and a
fresh package. `python tools/package_release.py --self-test` exercises the
licence gate and the pin ledger rules without touching real files.

## Updates and saves

`--make-update OLD NEW OUT` compares two signed package manifests and writes a
delta folder containing only changed files plus `update_manifest.json` (and its
signature) with changed files, removed files and affected asset chunks.

`--smoke` copies the package to an isolated folder, boots the packaged exe for
three frames, checks the capture, loads the existing v2 test save
(`tools/tests/wall_test.scene.json`) and boots every shipped scene template
(`projects/templates/*.scene.json`) to confirm old saves and templates load in
the packaged runtime.
