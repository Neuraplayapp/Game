#!/usr/bin/env python3
"""Generate a PBR GLB with Microsoft TRELLIS.2 and register it as a project asset.

Must run inside the dedicated TRELLIS.2 environment (see docs/TRELLIS.md):

    D:/tools/trellis2/venv/Scripts/python.exe tools/trellis_generate.py \
        --image refs/sword.png --name sword_prop --height 0.95

TRELLIS.2-4B is a 4B-parameter flow-matching model on an O-Voxel sparse latent.
It produces a full PBR asset (base colour, roughness, metallic) at a voxel
resolution selected by --pipeline-type:

    512           fastest, lowest memory (fits beside a game on a 16 GB card)
    1024          single-stage 1024 voxels (most memory of the single stage)
    1024_cascade  512 then 1024 cascade (recommended default for 16 GB)
    1536_cascade  highest detail; needs ~16 GB free VRAM, falls back at OOM

The output GLB is re-oriented into the project convention (glTF +Y up,
front +Z, pivot at the base contact centre on y=0), scaled to --height
metres, written to assets_src/models/<name>/<name>.glb with a
<name>.meta.json sidecar and an entry in assets_src/ASSETS_MANIFEST.json
under "generated".
"""
import argparse
import json
import os
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TRELLIS2_SRC = ROOT / "external" / "TRELLIS2"
TOOLS_ROOT = Path(os.environ.get("TRELLIS2_HOME", "D:/tools/trellis2"))
MODEL_ID = "microsoft/TRELLIS.2-4B"
# The gated upstream DINOv3 / RMBG-2.0 repos are swapped for public mirrors of
# the same weights; override with TRELLIS2_DINOV3 / TRELLIS2_RMBG if needed.
DINOV3_MODEL = os.environ.get("TRELLIS2_DINOV3", "camenduru/dinov3-vitl16-pretrain-lvd1689m")
RMBG_MODEL = os.environ.get("TRELLIS2_RMBG", "camenduru/RMBG-2.0")
PIPELINE_TYPES = ("512", "1024", "1024_cascade", "1536_cascade")

_T_START = time.time()


def progress(msg):
    """Flushed, timestamped progress line so a run is visible while it works."""
    print(f"[trellis2 +{time.time() - _T_START:6.1f}s] {msg}", flush=True)


def ensure_env():
    for key, sub in (("HF_HOME", "hf"), ("TORCH_HOME", "torch_hub"), ("U2NET_HOME", "u2net")):
        if key not in os.environ:
            p = TOOLS_ROOT / sub
            p.mkdir(parents=True, exist_ok=True)
            os.environ[key] = str(p)
    if TRELLIS2_SRC.is_dir() and str(TRELLIS2_SRC) not in sys.path:
        sys.path.insert(0, str(TRELLIS2_SRC))
    os.environ.setdefault("ATTN_BACKEND", "flash_attn")
    os.environ.setdefault("SPCONV_ALGO", "native")
    os.environ.setdefault("PYTORCH_CUDA_ALLOC_CONF", "expandable_segments:True")
    os.environ.setdefault("OPENCV_IO_ENABLE_OPENEXR", "1")


def write_patched_pipeline_config():
    """Write a pipeline.json next to the cached weights with the public DINOv3 /
    RMBG-2.0 mirrors substituted for the gated upstream repos."""
    from huggingface_hub import snapshot_download
    snap = Path(snapshot_download(MODEL_ID))
    cfg = json.loads((snap / "pipeline.json").read_text(encoding="utf-8"))
    p = cfg["args"]
    p["image_cond_model"]["args"]["model_name"] = DINOV3_MODEL
    p["rembg_model"]["args"]["model_name"] = RMBG_MODEL
    p["low_vram"] = True
    out = snap / "pipeline_project.json"
    out.write_text(json.dumps(cfg, indent=2), encoding="utf-8")
    return snap, out.name


def load_pipeline(low_vram=True):
    """Load TRELLIS.2-4B with all sub-models resident on CPU (streamed per stage)."""
    import torch
    import gc
    from trellis2.pipelines import Trellis2ImageTo3DPipeline

    snap, cfg_name = write_patched_pipeline_config()
    progress(f"loading {MODEL_ID} weights into CPU RAM (about 16 GB, takes ~70-90 s)...")
    pipeline = Trellis2ImageTo3DPipeline.from_pretrained(str(snap), config_file=cfg_name)
    progress("weights loaded, switching to low-VRAM staging")
    pipeline.low_vram = bool(low_vram)
    for m in pipeline.models.values():
        m.cpu()
    if pipeline.image_cond_model is not None:
        pipeline.image_cond_model.cpu()
    if pipeline.rembg_model is not None:
        pipeline.rembg_model.cpu()
    # low_vram: to() only records the device; each stage moves its own model.
    # non-low_vram: everything is resident on the GPU for the whole run.
    if low_vram:
        pipeline.to(torch.device("cuda"))
    else:
        pipeline.cuda()
    gc.collect()
    torch.cuda.empty_cache()
    return pipeline


def gpu_free_gib():
    import torch
    free, total = torch.cuda.mem_get_info()
    return free / 2**30, total / 2**30


MIN_FREE_VRAM_GIB = float(os.environ.get("TRELLIS_MIN_FREE_GIB", "12.0"))


def require_free_vram(stage, min_gib=None):
    """Abort instead of pushing the 16 GB card into a freeze/crash."""
    need = MIN_FREE_VRAM_GIB if min_gib is None else float(min_gib)
    free, total = gpu_free_gib()
    if free < need:
        raise SystemExit(
            f"[trellis2] ABORT ({stage}): only {free:.1f} of {total:.1f} GiB GPU memory free; need >= {need:.1f} GiB "
            f"headroom. Close the game, the engine and browsers, then rerun.")
    return free, total


def build_sampler_params(args):
    """Per-stage sampler dicts for Trellis2ImageTo3DPipeline.run()."""
    ss = {"steps": int(args.shape_steps or args.steps)}
    shp = {"steps": int(args.shape_steps or args.steps)}
    tex = {"steps": int(args.tex_steps or args.steps)}
    if args.cfg_ss is not None:
        ss["cfg_strength"] = float(args.cfg_ss)
    if args.cfg_shape is not None:
        shp["cfg_strength"] = float(args.cfg_shape)
    if args.cfg_tex is not None:
        tex["cfg_strength"] = float(args.cfg_tex)
    return {
        "sparse_structure_sampler_params": ss,
        "shape_slat_sampler_params": shp,
        "tex_slat_sampler_params": tex,
    }


def run_pipeline(pipeline, image, args, pipeline_type=None):
    """Sample one asset with the TRELLIS.2 staged sequence; returns (MeshWithVoxel, info).

    Mirrors Trellis2ImageTo3DPipeline.run() but releases the conditioning,
    sampler tensors and decoded shape latents before the decoders and shell
    filling run, and keeps the texture voxels on CPU while CuMesh fills holes.
    That is what lets 1536_cascade finish on a 16 GB card (upstream #188/#211).
    """
    import gc
    import torch
    from trellis2.representations import MeshWithVoxel

    ptype = pipeline_type or args.pipeline_type
    params = build_sampler_params(args)
    seed = int(args.seed)
    max_tokens = int(args.max_tokens)
    torch.cuda.reset_peak_memory_stats()
    t0 = time.time()

    with torch.no_grad():
        progress(f"stage 1/6: preprocess image + DINOv3 conditioning ({ptype})")
        torch.manual_seed(seed)
        img = pipeline.preprocess_image(image)
        cond_512 = pipeline.get_cond([img], 512)
        cond_1024 = pipeline.get_cond([img], 1024) if ptype != "512" else None
        progress("stage 2/6: sparse structure sampling (12 steps, tqdm bar below)")
        ss_res = {"512": 32, "1024": 64, "1024_cascade": 32, "1536_cascade": 32}[ptype]
        ss_p = params["sparse_structure_sampler_params"]
        sh_p = params["shape_slat_sampler_params"]
        tx_p = params["tex_slat_sampler_params"]

        coords = pipeline.sample_sparse_structure(cond_512, ss_res, 1, ss_p)
        progress(f"stage 3/6: shape SLat flow sampling ({ptype}, tqdm bar below)")
        if ptype == "512":
            shape_slat = pipeline.sample_shape_slat(
                cond_512, pipeline.models["shape_slat_flow_model_512"], coords, sh_p)
            res = 512
        elif ptype == "1024":
            shape_slat = pipeline.sample_shape_slat(
                cond_1024, pipeline.models["shape_slat_flow_model_1024"], coords, sh_p)
            res = 1024
        elif ptype == "1024_cascade":
            shape_slat, res = pipeline.sample_shape_slat_cascade(
                cond_512, cond_1024,
                pipeline.models["shape_slat_flow_model_512"], pipeline.models["shape_slat_flow_model_1024"],
                512, 1024, coords, sh_p, max_tokens)
        elif ptype == "1536_cascade":
            shape_slat, res = pipeline.sample_shape_slat_cascade(
                cond_512, cond_1024,
                pipeline.models["shape_slat_flow_model_512"], pipeline.models["shape_slat_flow_model_1024"],
                512, 1536, coords, sh_p, max_tokens)
        else:
            raise ValueError(f"Invalid pipeline type: {ptype}")
        progress(f"stage 4/6: texture SLat flow sampling (resolution {res}, tqdm bar below)")
        if ptype == "512":
            tex_slat = pipeline.sample_tex_slat(
                cond_512, pipeline.models["tex_slat_flow_model_512"], shape_slat, tx_p)
        else:
            tex_slat = pipeline.sample_tex_slat(
                cond_1024, pipeline.models["tex_slat_flow_model_1024"], shape_slat, tx_p)

        # Release conditioning + sampler state before the decoders run. The four
        # flow models (~13 GB of CPU RAM) and the conditioners are single-use;
        # dropping them keeps system commit low during decode and xatlas packing.
        del cond_512, cond_1024, coords, img, image
        for m in pipeline.models.values():
            m.cpu()
        for k in list(pipeline.models.keys()):
            if k not in ("shape_slat_decoder", "tex_slat_decoder"):
                pipeline.models.pop(k, None)
        pipeline.image_cond_model = None
        pipeline.rembg_model = None
        gc.collect()
        torch.cuda.empty_cache()
        progress(f"stage 5/6: decoding shape at resolution {res} (shape decoder -> mesh)")

        meshes, subs = pipeline.decode_shape_slat(shape_slat, res)
        del shape_slat
        pipeline.models["shape_slat_decoder"].cpu()
        gc.collect()
        torch.cuda.empty_cache()
        progress("stage 6/6: decoding texture voxels (texture decoder)")
        tex_voxels = pipeline.decode_tex_slat(tex_slat, subs)
        del tex_slat, subs
        pipeline.models["tex_slat_decoder"].cpu()
        gc.collect()
        torch.cuda.empty_cache()
        progress("filling mesh holes (CuMesh)")

        v = tex_voxels[0]
        feats_cpu = v.feats.detach().cpu()
        coords_cpu = v.coords.detach().cpu()
        voxel_shape = torch.Size([*v.shape, *v.spatial_shape])
        del tex_voxels, v
        gc.collect()
        torch.cuda.empty_cache()
        progress("mesh decoded, preparing O-Voxel volume for bake")

        for m in meshes:
            m.fill_holes()

        out = []
        for m in meshes:
            out.append(MeshWithVoxel(
                m.vertices, m.faces,
                origin=[-0.5, -0.5, -0.5],
                voxel_size=1 / res,
                coords=coords_cpu.cuda()[:, 1:],
                attrs=feats_cpu.cuda(),
                voxel_shape=voxel_shape,
                layout=pipeline.pbr_attr_layout,
            ))
    mesh = out[0]
    progress(f"sampling done in {time.time() - t0:.1f}s, peak VRAM {torch.cuda.max_memory_allocated() / 2**30:.2f} GiB")
    info = {
        "pipelineType": ptype,
        "seed": int(args.seed),
        "steps": int(args.steps),
        "shapeSteps": int(args.shape_steps or args.steps),
        "texSteps": int(args.tex_steps or args.steps),
        "sampleSeconds": round(time.time() - t0, 1),
        "peakVramGiB": round(torch.cuda.max_memory_allocated() / 2**30, 2),
    }
    return mesh, info


def sample_with_fallback(pipeline, image, args):
    """run_pipeline with a 1536 -> 1024 cascade downgrade on CUDA OOM."""
    import gc
    import torch
    try:
        return run_pipeline(pipeline, image, args)
    except torch.OutOfMemoryError:
        if args.pipeline_type != "1536_cascade":
            raise
        print("[trellis2] OOM at 1536_cascade, reloading and falling back to 1024_cascade")
        del pipeline
        gc.collect()
        torch.cuda.empty_cache()
        fresh = load_pipeline(low_vram=True)
        return run_pipeline(fresh, image, args, pipeline_type="1024_cascade")


def bake_glb(mesh, texture_size=4096, decimation_target=1000000, remesh=True):
    """O-Voxel -> textured trimesh with base colour + metallic/roughness maps."""
    import gc
    import torch
    import o_voxel
    # The flow models are back on CPU after sampling, but the torch caching
    # allocator can still hold several GB; CuMesh allocates outside it, so
    # release the cache before the remesh/simplify passes.
    gc.collect()
    torch.cuda.empty_cache()
    res = int(round(1.0 / float(mesh.voxel_size)))
    if remesh and res > 1024:
        # 1536 cascade (or a 1408 token-capped cascade) remeshes to 40-55M faces,
        # which does not fit CuMesh simplify on a 16 GB card; the plain simplify
        # branch reaches the same decimated target without the remesh pass.
        print(f"[trellis2] voxel resolution {res}: Dual Contouring remesh exceeds 16 GB, using plain simplify")
        remesh = False
    progress(f"bake: resolution {res}, decimation target {decimation_target} verts, "
             f"texture {texture_size}px, remesh={remesh} (remesh, simplify, UV unwrap and bake print below)")
    t0 = time.time()
    kw = dict(
        vertices=mesh.vertices,
        faces=mesh.faces,
        attr_volume=mesh.attrs,
        coords=mesh.coords,
        attr_layout=mesh.layout,
        voxel_size=mesh.voxel_size,
        aabb=[[-0.5, -0.5, -0.5], [0.5, 0.5, 0.5]],
        decimation_target=int(decimation_target),
        texture_size=int(texture_size),
        remesh_band=1,
        remesh_project=0,
        verbose=True,
    )
    try:
        glb = o_voxel.postprocess.to_glb(remesh=bool(remesh), **kw)
    except RuntimeError as exc:
        # A failed remesh leaves CuMesh memory wedged, so do not retry in-process.
        if remesh and "out of memory" in str(exc).lower():
            raise RuntimeError(
                "Dual Contouring remesh ran out of GPU memory for this shape; rerun with --no-remesh "
                "(cliff/seabed jobs default to plain simplify).") from exc
        raise
    print(f"[trellis2] baked PBR GLB in {time.time() - t0:.1f}s", flush=True)
    return glb


def orient_ground_scale(mesh, height, raw_axes=False, flip_vertical=False):
    """Project axes: glTF +Y up, front +Z, base pivot y=0, metres.

    o_voxel.to_glb already leaves the camera-facing side (TRELLIS front) on
    glTF +Z; verified on the bright-steel helm and the storage chest renders
    (a yaw 180 was needed for TRELLIS 1, not for TRELLIS 2).
    """
    import numpy as np
    if raw_axes:
        return mesh
    if flip_vertical:
        mesh.apply_transform(np.array([[-1.0, 0.0, 0.0, 0.0],
                                       [0.0, -1.0, 0.0, 0.0],
                                       [0.0, 0.0, 1.0, 0.0],
                                       [0.0, 0.0, 0.0, 1.0]]))
    ext = mesh.extents
    mesh.apply_scale(float(height) / float(ext[1]))
    lo, hi = mesh.bounds
    mesh.apply_translation([-(lo[0] + hi[0]) * 0.5, -lo[1], -(lo[2] + hi[2]) * 0.5])
    return mesh


def export_mesh(mesh, glb_path, material_name="trellis2_pbr"):
    mat = getattr(getattr(mesh, "visual", None), "material", None)
    if mat is not None:
        mat.name = material_name
    mesh._cache.clear()
    _ = mesh.vertex_normals  # populate cache so the exporter writes NORMAL
    mesh.export(str(glb_path))


def verify_glb(glb_path, expect_height=None):
    """Automated contract checks: attributes, PBR maps, grounding and height."""
    import struct
    data = glb_path.read_bytes()
    jl = struct.unpack_from("<I", data, 12)[0]
    doc = json.loads(data[20:20 + jl].decode("utf-8"))
    assert len(doc["meshes"]) >= 1, "no mesh in GLB"
    prim = doc["meshes"][0]["primitives"][0]
    attrs = prim["attributes"]
    for need in ("POSITION", "NORMAL", "TEXCOORD_0"):
        assert need in attrs, f"missing {need} attribute"
    assert "images" in doc and len(doc["images"]) >= 2, "expected base colour + metallic/roughness images"
    pbr = doc["materials"][0]["pbrMetallicRoughness"]
    assert "baseColorTexture" in pbr, "missing baseColorTexture"
    assert "metallicRoughnessTexture" in pbr, "missing metallicRoughnessTexture (PBR map)"
    acc = doc["accessors"][attrs["POSITION"]]
    lo, hi = acc["min"], acc["max"]
    import math
    assert all(math.isfinite(v) for v in lo + hi), f"non-finite bounds {lo} {hi}"
    ex, ey, ez = hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]
    assert ex > 1e-3 and ez > 1e-3, f"degenerate mesh footprint: extents=({ex:.6f},{ey:.6f},{ez:.6f})"
    if expect_height is not None:
        assert abs(lo[1]) < 2e-2, f"base not grounded: minY={lo[1]:.5f}"
        got = hi[1] - lo[1]
        assert abs(got - expect_height) < 2e-2, f"height {got:.4f} != {expect_height}"
        cx = 0.5 * (lo[0] + hi[0])
        cz = 0.5 * (lo[2] + hi[2])
        assert abs(cx) < 2e-2 and abs(cz) < 2e-2, f"pivot off centre: ({cx:.4f},{cz:.4f})"
    print(f"[verify] PASS attrs={sorted(attrs)} pbr=base+metal/rough baseY={lo[1]:.5f} "
          f"height={hi[1] - lo[1]:.4f}")
    return {"attrs": sorted(attrs), "primitives": len(doc["meshes"][0]["primitives"]),
            "images": len(doc["images"]), "materials": len(doc.get("materials", []))}


def polygon_stats(glb_path):
    import struct
    data = glb_path.read_bytes()
    jl = struct.unpack_from("<I", data, 12)[0]
    doc = json.loads(data[20:20 + jl].decode("utf-8"))
    prim = doc["meshes"][0]["primitives"][0]
    pos = doc["accessors"][prim["attributes"]["POSITION"]]["count"]
    idx = doc["accessors"][prim["indices"]]["count"] if "indices" in prim else pos
    return pos, idx // 3


def meta_document(name, args, glb_path, info, height_m, input_image):
    verts, tris = polygon_stats(glb_path)
    return {
        "assetId": name,
        "name": name,
        "importKind": "trellis2_generated",
        "source": f"Microsoft TRELLIS.2 image-to-3D ({MODEL_ID} via external/TRELLIS2)",
        "licence": "MIT (TRELLIS.2 code + weights); reference image user-supplied",
        "prompt": args.prompt,
        "inputImage": str(input_image) if input_image else "",
        "seed": args.seed,
        "pipelineType": info["pipelineType"],
        "steps": info["steps"],
        "shapeSteps": info["shapeSteps"],
        "texSteps": info["texSteps"],
        "textureSize": int(args.texture_size),
        "decimationTarget": int(args.decimation_target),
        "remesh": bool(args.remesh),
        "triangleCount": tris,
        "vertexCount": verts,
        "heightMeters": round(float(height_m), 4),
        "axes": "glTF +Y up, front +Z, pivot at base contact centre (y=0)",
        "normalConvention": "n/a (TRELLIS.2 bakes base colour + metallic/roughness; geometry carries vertex normals)",
        "colliderType": "convex",
        "maxTriangles": 300000,
        "mass": 20.0,
        "friction": 0.6,
        "restitution": 0.05,
        "destructible": False,
        "snapGridMeters": 1.0,
        "supportTag": "prop",
        "material": {"porosity": 0.0, "pomScaleOverride": -1.0, "isFoliageOrFabric": False},
    }


def register_manifest(name, glb_path, args, info, height_m, input_image):
    manifest_path = ROOT / "assets_src" / "ASSETS_MANIFEST.json"
    m = json.loads(manifest_path.read_text(encoding="utf-8"))
    m.setdefault("sources", {})["trellis"] = {
        "note": "Assets generated locally with Microsoft TRELLIS.2 (external/TRELLIS2); see docs/TRELLIS.md.",
    }
    out_dir = glb_path.parent
    rel_folder = out_dir.relative_to(ROOT).as_posix()
    rel_glb = glb_path.relative_to(ROOT).as_posix()
    verts, tris = polygon_stats(glb_path)
    gen = [e for e in m.get("generated", []) if e.get("assetId") != name]
    gen.append({
        "assetId": name,
        "name": name,
        "role": args.prompt or "TRELLIS.2 image-to-3D generated prop",
        "folder": rel_folder,
        "source": f"Microsoft TRELLIS.2 ({MODEL_ID})",
        "license": "MIT",
        "inputImage": str(input_image) if input_image else "",
        "seed": args.seed,
        "pipelineType": info["pipelineType"],
        "triangleCount": tris,
        "textureSize": int(args.texture_size),
        "heightMeters": round(float(height_m), 4),
        "normalConvention": "n/a (base colour + metallic/roughness maps)",
        "files": [{"path": rel_glb, "bytes": glb_path.stat().st_size}],
    })
    m["generated"] = gen
    manifest_path.write_text(json.dumps(m, indent=2), encoding="utf-8")
    print(f"[trellis2] registered '{name}' in assets_src/ASSETS_MANIFEST.json")


def parse_args(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--image", required=True, help="reference image (single object, clean background preferred)")
    ap.add_argument("--name", default="", help="asset name (default: image stem)")
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--pipeline-type", choices=PIPELINE_TYPES, default="1536_cascade",
                    help="voxel resolution / cascade (default 1536_cascade; falls back to 1024_cascade on OOM)")
    ap.add_argument("--steps", type=int, default=12, help="flow sampler steps (all stages unless overridden)")
    ap.add_argument("--shape-steps", type=int, default=0, help="override steps for sparse-shape + shape SLat")
    ap.add_argument("--tex-steps", type=int, default=0, help="override steps for texture SLat")
    ap.add_argument("--cfg-ss", type=float, default=None, help="sparse-structure CFG strength (default 7.5)")
    ap.add_argument("--cfg-shape", type=float, default=None, help="shape SLat CFG strength (default 7.5)")
    ap.add_argument("--cfg-tex", type=float, default=None, help="texture SLat CFG strength (default 1.0)")
    ap.add_argument("--max-tokens", type=int, default=49152, help="token budget for the cascade upsampler")
    ap.add_argument("--texture-size", type=int, default=4096, help="baked PBR texture edge in pixels")
    ap.add_argument("--decimation-target", type=int, default=1000000, help="target vertex count after decimation")
    ap.add_argument("--remesh", dest="remesh", action="store_true", default=True)
    ap.add_argument("--no-remesh", dest="remesh", action="store_false")
    ap.add_argument("--height", type=float, default=1.0, help="target height in metres")
    ap.add_argument("--material-name", default="", help="glTF material name")
    ap.add_argument("--prompt", default="", help="metadata note (TRELLIS.2 is image-conditioned only)")
    ap.add_argument("--out-root", default=str(ROOT / "assets_src" / "models"),
                    help="assets_src/models is auto-scanned by the engine")
    ap.add_argument("--raw-axes", action="store_true", help="skip re-orientation/scale/grounding (debug)")
    ap.add_argument("--flip-vertical", action="store_true", help="180 deg about Z (blade-down reference)")
    ap.add_argument("--no-low-vram", dest="low_vram", action="store_false", default=True)
    ap.add_argument("--no-register", action="store_true", help="skip manifest update")
    return ap.parse_args(argv)


def main(argv=None):
    args = parse_args(argv)
    ensure_env()
    import numpy as np
    import torch
    from PIL import Image

    img_path = Path(args.image).resolve()
    name = args.name or img_path.stem
    out_dir = Path(args.out_root) / name
    out_dir.mkdir(parents=True, exist_ok=True)
    glb_path = out_dir / f"{name}.glb"

    t0 = time.time()
    progress(f"starting {name}: {args.pipeline_type}, texture {args.texture_size}, decimation {args.decimation_target}")
    require_free_vram("load")
    pipeline = load_pipeline(low_vram=args.low_vram)
    free, total = gpu_free_gib()
    progress(f"pipeline ready in {time.time() - t0:.1f}s ({MODEL_ID}); GPU free {free:.1f}/{total:.1f} GiB")

    image = Image.open(img_path)
    progress(f"reference image {img_path.name} ({image.width}x{image.height})")
    mesh, info = sample_with_fallback(pipeline, image, args)
    progress(f"sampled in {info['sampleSeconds']}s peakVRAM={info['peakVramGiB']} GiB")

    require_free_vram("bake", 8.0)
    progress("baking PBR GLB (this is the longest pass: remesh/simplify, UV unwrap, 4096 texture bake)")
    glb = bake_glb(mesh, args.texture_size, args.decimation_target, args.remesh)
    progress("exporting GLB (orient, scale, ground, write file)")
    import trimesh
    mesh3 = glb if isinstance(glb, trimesh.Trimesh) else glb.dump(concatenate=True)
    orient_ground_scale(mesh3, args.height, raw_axes=args.raw_axes, flip_vertical=args.flip_vertical)
    export_mesh(mesh3, glb_path, args.material_name or f"{name}_pbr")
    lo, hi = mesh3.bounds
    height_m = float(hi[1] - lo[1])
    print(f"[trellis2] wrote {glb_path} bounds_min={np.round(lo, 4).tolist()} bounds_max={np.round(hi, 4).tolist()}")
    stats = verify_glb(glb_path, None if args.raw_axes else args.height)

    meta = meta_document(name, args, glb_path, info, height_m, img_path)
    (out_dir / f"{name}.meta.json").write_text(json.dumps(meta, indent=2), encoding="utf-8")
    if not args.no_register:
        register_manifest(name, glb_path, args, info, height_m, img_path)
    print(f"[trellis2] done tris={meta['triangleCount']} verts={meta['vertexCount']} "
          f"images={stats['images']} GLB={glb_path.stat().st_size / 2**20:.1f}MiB")


if __name__ == "__main__":
    main()
