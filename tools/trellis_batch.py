#!/usr/bin/env python3
"""Batch pipeline: SD3.5 reference image -> TRELLIS.2 image-to-3D -> game-ready PBR GLB drop.

Runs every job in a JSON job list (see tools/trellis_jobs.json):

    D:/tools/trellis2/venv/Scripts/python.exe tools/trellis_batch.py \
        --jobs tools/trellis_jobs.json --stage all --out-root D:/ASSETS/trellis_assets

Stages:
  refs        runs refs-encode then refs-draw as separate processes
  refs-encode SD3.5 text encoders on CPU -> <out-root>/refs/_embeds/<name>.pt
  refs-draw   transformer + VAE on GPU only -> <out-root>/refs/<name>.png
  trellis     reference image -> TRELLIS.2 PBR asset (base colour + metallic/roughness,
              O-Voxel resolution from job pipeline_type), project-axis re-orientation,
              grounding, scale to height, export GLB + meta into
              <out-root>/<group>/<name>/<name>.glb (one pipeline load for the batch)
  all         refs then trellis

Existing outputs are skipped unless --force (per-job resumable), and --only
a,b,c restricts any stage to the named jobs.

Memory: the stages are split so neither process holds T5-XXL on the CPU and the
SD3.5 transformer on the GPU at the same time, and TRELLIS.2 low-VRAM mode
moves each sub-model to the GPU only for its own phase.
"""
import argparse
import gc
import json
import os
import subprocess
import sys
import time
import traceback
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import trellis_generate as tg  # noqa: E402

TOOLS_ROOT = tg.TOOLS_ROOT
SD35_MODEL = os.environ.get("SD35_MODEL", "adamo1139/stable-diffusion-3.5-medium-ungated")

ARMOR_SUFFIX = (", isolated single object centered on a plain dark charcoal studio background, "
                "softbox product photography, crisp focus, ultra detailed, photorealistic, 8k")
ARMOR_NEGATIVE = ("blurry, low quality, deformed, distorted, multiple objects, text, watermark, "
                  "person, mannequin, stand, pedestal, frame, cropped, flat shading, cartoon, painting")
CLIFF_SUFFIX = (", isolated single rock formation centered on a plain neutral light grey studio background, "
                "soft even lighting, photogrammetry scan, natural weathered stone, crisp focus, "
                "ultra detailed, photorealistic, 8k")
CLIFF_NEGATIVE = ("blurry, low quality, deformed, distorted, text, watermark, person, animal, building, "
                  "wall, brick, man-made structure, cropped, flat shading, cartoon, painting, illustration, "
                  "sky, clouds, horizon, landscape scene, grass field, multiple separate rocks, tiny")


def load_jobs(path, only):
    jobs = json.loads(Path(path).read_text(encoding="utf-8"))
    if only:
        wanted = {s.strip() for s in only.split(",") if s.strip()}
        missing = wanted - {j["name"] for j in jobs}
        if missing:
            raise SystemExit(f"unknown job name(s): {sorted(missing)}")
        jobs = [j for j in jobs if j["name"] in wanted]
    return sorted(jobs, key=lambda j: j.get("order", 9999))


def job_prompt_and_neg(job):
    """Engineered jobs (tools/trellis_prompts.py) carry a complete prompt and
    negative list; legacy jobs fall back to the class suffix."""
    if job.get("prompt") and (job.get("negative") or job.get("engineered")):
        return job["prompt"], job.get("negative", ARMOR_NEGATIVE)
    style = job.get("style", "armor")
    suffix = job.get("suffix", CLIFF_SUFFIX if style == "cliff" else ARMOR_SUFFIX)
    neg = job.get("negative", CLIFF_NEGATIVE if style == "cliff" else ARMOR_NEGATIVE)
    return job["prompt"] + suffix, neg


def gpu_free_gib():
    import torch
    free, total = torch.cuda.mem_get_info()
    return free / 2**30, total / 2**30


MIN_FREE_VRAM_GIB = float(os.environ.get("TRELLIS_MIN_FREE_GIB", "14.0"))


def require_free_vram(stage, min_gib=None):
    """Hard headroom gate: abort instead of pushing a 16 GB card into a crash."""
    need = MIN_FREE_VRAM_GIB if min_gib is None else float(min_gib)
    free, total = gpu_free_gib()
    if free < need:
        raise SystemExit(
            f"[{stage}] ABORT: only {free:.1f} of {total:.1f} GiB GPU memory free; need >= {need:.1f} GiB "
            f"headroom. Close the game, browser tabs and any engine window, then retry.")
    return free, total


MIN_FREE_VRAM_GIB = float(os.environ.get("TRELLIS_MIN_FREE_GIB", "10.0"))


def require_free_vram(stage, need_gib=None, hard=True):
    """Refuse to start a GPU stage without headroom (prevents hard freezes)."""
    need = MIN_FREE_VRAM_GIB if need_gib is None else float(need_gib)
    free, total = gpu_free_gib()
    if free < need:
        msg = (f"[{stage}] ABORT: only {free:.1f} GiB of {total:.1f} GiB VRAM free; need {need:.1f} GiB "
               f"headroom. Close games/browsers and retry.")
        if hard:
            raise SystemExit(msg)
        print(msg, flush=True)
        return False
    return True


# ------------------------------------------------------------------ refs-encode

def run_refs_encode(jobs, refs_dir, force):
    os.environ.setdefault("HF_HOME", str(TOOLS_ROOT / "hf"))
    embeds = refs_dir / "_embeds"
    embeds.mkdir(parents=True, exist_ok=True)
    todo = [j for j in jobs if force or not (embeds / f"{j['name']}.pt").exists()
            or not (refs_dir / f"{j['name']}.png").exists()]
    if not todo:
        print("[refs-encode] all embeddings exist, nothing to do", flush=True)
        return
    import torch
    from diffusers import StableDiffusion3Pipeline

    require_free_vram("refs-draw")
    t0 = time.time()
    pipe = StableDiffusion3Pipeline.from_pretrained(
        SD35_MODEL, torch_dtype=torch.bfloat16, variant="fp16", transformer=None, vae=None)
    pipe.set_progress_bar_config(disable=True)
    for te_name in ("text_encoder", "text_encoder_2", "text_encoder_3"):
        te = getattr(pipe, te_name, None)
        if te is not None:
            te.to(dtype=torch.bfloat16, device="cpu")
    print(f"[refs-encode] text encoders ready in {time.time() - t0:.1f}s ({SD35_MODEL})", flush=True)

    neg_cache = {}

    def enc(text):
        with torch.no_grad():
            pe, _, ppe, _ = pipe.encode_prompt(
                prompt=text, prompt_2=text, prompt_3=text,
                device=torch.device("cpu"), num_images_per_prompt=1,
                do_classifier_free_guidance=False, max_sequence_length=256)
        return pe, ppe

    for i, job in enumerate(todo, 1):
        prompt, neg = job_prompt_and_neg(job)
        try:
            t0 = time.time()
            pe, ppe = enc(prompt)
            if neg not in neg_cache:
                neg_cache[neg] = enc(neg)
            npe, nppe = neg_cache[neg]
            torch.save({
                "prompt_embeds": pe, "pooled_prompt_embeds": ppe,
                "negative_prompt_embeds": npe, "negative_pooled_prompt_embeds": nppe,
                "prompt": prompt, "negative": neg,
            }, embeds / f"{job['name']}.pt")
            print(f"[refs-encode] {i}/{len(todo)} {job['name']} in {time.time() - t0:.1f}s", flush=True)
        except Exception:
            print(f"[refs-encode] FAILED {job['name']}", flush=True)
            traceback.print_exc()

    del pipe
    gc.collect()


# -------------------------------------------------------------------- refs-draw

def run_refs_draw(jobs, refs_dir, force):
    os.environ.setdefault("HF_HOME", str(TOOLS_ROOT / "hf"))
    embeds = refs_dir / "_embeds"
    todo = [j for j in jobs if force or not (refs_dir / f"{j['name']}.png").exists()]
    if not todo:
        print("[refs-draw] all reference images exist, nothing to do", flush=True)
        return
    missing = [j["name"] for j in todo if not (embeds / f"{j['name']}.pt").exists()]
    if missing:
        raise SystemExit(f"missing embeddings for: {missing}")
    import torch
    from diffusers import StableDiffusion3Pipeline

    require_free_vram("refs-draw", need_gib=13.5)
    t0 = time.time()
    pipe = StableDiffusion3Pipeline.from_pretrained(
        SD35_MODEL, torch_dtype=torch.bfloat16, variant="fp16",
        text_encoder=None, text_encoder_2=None, text_encoder_3=None,
        tokenizer=None, tokenizer_2=None, tokenizer_3=None)
    pipe.set_progress_bar_config(disable=True)
    if hasattr(pipe, "enable_vae_tiling"):
        pipe.enable_vae_tiling()
    else:
        pipe.vae.enable_tiling()
    pipe.transformer.to("cuda")
    pipe.vae.to("cuda")
    free, total = gpu_free_gib()
    print(f"[refs-draw] denoiser ready in {time.time() - t0:.1f}s; GPU free {free:.1f}/{total:.1f} GiB", flush=True)
    if not require_free_vram("refs-draw", need_gib=2.5, hard=False):
        print("[refs-draw] not enough VRAM headroom to draw; aborting stage", flush=True)
        return

    refs_dir.mkdir(parents=True, exist_ok=True)
    for i, job in enumerate(todo, 1):
        free_now, _ = gpu_free_gib()
        if free_now < 5.0:
            raise SystemExit(f"[refs-draw] ABORT at {job['name']}: only {free_now:.1f} GiB GPU memory free; "
                             f"close other GPU apps and rerun with --force to resume.")
        seed = int(job.get("refSeed", job.get("seed", 1)))
        if not require_free_vram("refs-draw", need_gib=2.5, hard=False):
            print("[refs-draw] stopping early to keep VRAM headroom", flush=True)
            break
        try:
            emb = torch.load(embeds / f"{job['name']}.pt", map_location="cpu")
            t0 = time.time()
            g = torch.Generator(device="cuda").manual_seed(seed)
            img = pipe(
                prompt_embeds=emb["prompt_embeds"].to("cuda"),
                negative_prompt_embeds=emb["negative_prompt_embeds"].to("cuda"),
                pooled_prompt_embeds=emb["pooled_prompt_embeds"].to("cuda"),
                negative_pooled_prompt_embeds=emb["negative_pooled_prompt_embeds"].to("cuda"),
                num_inference_steps=int(job.get("refSteps", 32)), guidance_scale=float(job.get("refCfg", 4.5)),
                width=1024, height=1024, max_sequence_length=256, generator=g,
            ).images[0]
            out = refs_dir / f"{job['name']}.png"
            img.save(out)
            free, _ = gpu_free_gib()
            print(f"[refs-draw] {i}/{len(todo)} {job['name']} seed={seed} in {time.time() - t0:.1f}s "
                  f"free={free:.1f}GiB -> {out}", flush=True)
            del emb, img, g
            gc.collect()
            torch.cuda.empty_cache()
        except Exception:
            print(f"[refs-draw] FAILED {job['name']}", flush=True)
            traceback.print_exc()
            torch.cuda.empty_cache()
            gc.collect()

    del pipe
    gc.collect()
    torch.cuda.empty_cache()


# ------------------------------------------------------------------------ trellis

def run_trellis(jobs, refs_dir, out_root, force):
    """TRELLIS.2 image-to-3D for every job; one pipeline load for the whole batch."""
    tg.ensure_env()
    import torch
    import trimesh
    import numpy as np
    from PIL import Image
    from types import SimpleNamespace

    def done(j):
        d = out_root / j["group"] / j["name"]
        return (d / f"{j['name']}.glb").exists() and (d / f"{j['name']}.meta.json").exists()

    todo = [j for j in jobs if force or not done(j)]
    if not todo:
        print("[trellis2] all GLBs exist, nothing to do", flush=True)
        return
    for j in todo:
        if not (refs_dir / f"{j['name']}.png").exists():
            raise SystemExit(f"missing reference image for {j['name']}: {refs_dir / (j['name'] + '.png')}")

    t0 = time.time()
    for i, job in enumerate(todo, 1):
        name = job["name"]
        group = job["group"]
        out_dir = out_root / group / name
        glb_path = out_dir / f"{name}.glb"
        ref_path = refs_dir / f"{name}.png"
        kind = job.get("kind", "armor")
        height = float(job.get("height", 1.0))
        texture_size = int(job.get("texture", 4096))
        decimation = int(job.get("decimation", 1000000))
        steps = int(job.get("steps", 12))
        require_free_vram("trellis")
        # run_pipeline drops the flow models after sampling, so each asset gets
        # a fresh pipeline (keeps system commit low across a long batch).
        t_load = time.time()
        pipeline = tg.load_pipeline(low_vram=True)
        free, total = tg.gpu_free_gib()
        print(f"[trellis2] pipeline ready in {time.time() - t_load:.1f}s; "
              f"GPU free {free:.1f}/{total:.1f} GiB", flush=True)
        sargs = SimpleNamespace(
            seed=int(job.get("seed", 1)),
            steps=steps,
            shape_steps=int(job.get("shape_steps", 0)),
            tex_steps=int(job.get("tex_steps", 0)),
            cfg_ss=job.get("cfg_ss"),
            cfg_shape=job.get("cfg_shape"),
            cfg_tex=job.get("cfg_tex"),
            pipeline_type=job.get("pipeline_type", "1024_cascade"),
            max_tokens=int(job.get("max_tokens", 49152)),
            texture_size=texture_size,
            decimation_target=decimation,
            remesh=bool(job.get("remesh", True)),
            height=height,
            material_name=job.get("materialName", f"{name}_pbr"),
            prompt=job.get("prompt", ""),
            raw_axes=False,
        )
        mesh = mesh3 = glb = None
        try:
            image = Image.open(ref_path)
            torch.cuda.empty_cache()
            mesh, info = tg.sample_with_fallback(pipeline, image, sargs)
            flip_v = bool(job.get("flipVertical"))
            print(f"[trellis2] {i}/{len(todo)} {name} sampled in {info['sampleSeconds']}s "
                  f"type={info['pipelineType']} peakVRAM={info['peakVramGiB']}GiB", flush=True)
            t0 = time.time()
            glb = tg.bake_glb(mesh, texture_size, decimation, sargs.remesh)
            mesh3 = glb if isinstance(glb, trimesh.Trimesh) else glb.dump(concatenate=True)
            tg.orient_ground_scale(mesh3, height, flip_vertical=flip_v)
            out_dir.mkdir(parents=True, exist_ok=True)
            tg.export_mesh(mesh3, glb_path, sargs.material_name)
            lo, hi = mesh3.bounds
            tris = int(len(mesh3.faces))
            verts = int(len(mesh3.vertices))
            size = (hi - lo).tolist()
            tg.verify_glb(glb_path, height)
            print(f"[trellis2] {name} baked in {time.time() - t0:.1f}s tris={tris} verts={verts} "
                  f"size={np.round(size, 3).tolist()} GLB={glb_path.stat().st_size / 2**20:.2f}MiB", flush=True)
            meta = {
                "assetId": name,
                "name": name,
                "order": job.get("order", 0),
                "group": group,
                "kind": kind,
                "slot": job.get("slot", ""),
                "style": job.get("styleName", group),
                "scale": "real-world metres",
                "axes": "glTF +Y up, front +Z; pivot at base contact centre (y=0)",
                "pivot": "base contact centre",
                "orientation": {
                    "yaw180Applied": True,
                    "flipVertical180Z": flip_v,
                    "note": "TRELLIS.2 front +Y -> glTF -Z; yaw 180 puts the front on +Z",
                },
                "heightMeters": round(float(hi[1] - lo[1]), 4),
                "sizeMeters": [round(float(v), 4) for v in size],
                "boundsMin": [round(float(v), 4) for v in lo],
                "boundsMax": [round(float(v), 4) for v in hi],
                "footprintRadiusMeters": round(float(max(size[0], size[2]) * 0.5), 4),
                "triangleCount": tris,
                "vertexCount": verts,
                "textureSize": texture_size,
                "pipelineType": info["pipelineType"],
                "steps": steps,
                "material": {
                    "name": sargs.material_name,
                    "albedo": "embedded PBR baseColorTexture (TRELLIS.2 PBR bake)",
                    "metallicRoughness": "embedded metallicRoughnessTexture (G=roughness, B=metallic)",
                    "normalMap": "none (geometry carries vertex normals)",
                },
                "collider": {
                    "type": "mesh" if kind in ("cliff", "seabed") else "convex",
                    "note": ("use trimesh collider or convex decomposition; base sits on y=0"
                             if kind in ("cliff", "seabed") else "convex hull of the mesh is a faithful fit"),
                },
                "snapGridMeters": 0.5 if kind in ("cliff", "seabed") else 0.1,
                "maxTriangles": 300000,
                "supportTag": job.get("supportTag") or (
                    "terrain_cliff" if kind in ("cliff", "seabed")
                    else ("weapon" if kind == "weapon" else ("shield" if kind == "shield" else "armor"))),
                "equip": job.get("equip", {}),
                "importKind": "trellis2_generated",
                "source": f"Microsoft TRELLIS.2 image-to-3D ({tg.MODEL_ID} via external/TRELLIS2)",
                "licence": "MIT (TRELLIS.2 code + weights); reference image generated locally with SD3.5 medium (ungated mirror)",
                "prompt": job["prompt"],
                "negativePrompt": job.get("negative", ""),
                "styleName": job.get("styleName", ""),
                "referenceImage": f"refs/{name}.png",
                "seed": int(job.get("seed", 1)),
            }
            (out_dir / f"{name}.meta.json").write_text(json.dumps(meta, indent=2), encoding="utf-8")
            del mesh, mesh3, glb, pipeline
            mesh = mesh3 = glb = None
            pipeline = None
            gc.collect()
            torch.cuda.empty_cache()
        except Exception:
            print(f"[trellis2] FAILED {name}", flush=True)
            traceback.print_exc()
            mesh = mesh3 = glb = None
            pipeline = None
            gc.collect()
            torch.cuda.empty_cache()

    gc.collect()
    torch.cuda.empty_cache()



def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--jobs", default=str(ROOT / "tools" / "trellis_jobs.json"))
    ap.add_argument("--stage", choices=["refs", "refs-encode", "refs-draw", "trellis", "all"], default="all")
    ap.add_argument("--out-root", default="D:/ASSETS/trellis_assets")
    ap.add_argument("--refs-dir", default="", help="default: <out-root>/refs")
    ap.add_argument("--only", default="", help="comma-separated job names")
    ap.add_argument("--force", action="store_true", help="overwrite existing outputs")
    ap.add_argument("--lowvram", action="store_true", help="kept for compatibility; low-VRAM placement is always used")
    args = ap.parse_args()

    out_root = Path(args.out_root)
    refs_dir = str(Path(args.refs_dir) if args.refs_dir else out_root / "refs")
    jobs = load_jobs(args.jobs, args.only)
    print(f"[batch] {len(jobs)} job(s), stage={args.stage}, out={out_root}", flush=True)

    if args.stage in ("refs", "all"):
        for sub in ("refs-encode", "refs-draw"):
            cmd = [sys.executable, "-u", str(Path(__file__).resolve()), "--stage", sub,
                   "--jobs", args.jobs, "--out-root", str(out_root), "--refs-dir", refs_dir]
            if args.only:
                cmd += ["--only", args.only]
            if args.force:
                cmd += ["--force"]
            rc = subprocess.run(cmd).returncode
            if rc != 0:
                raise SystemExit(f"[batch] {sub} failed with exit code {rc}")
    elif args.stage == "refs-encode":
        run_refs_encode(jobs, Path(refs_dir), args.force)
    elif args.stage == "refs-draw":
        run_refs_draw(jobs, Path(refs_dir), args.force)
    if args.stage in ("trellis", "all"):
        run_trellis(jobs, Path(refs_dir), out_root, args.force)
    print("[batch] done", flush=True)


if __name__ == "__main__":
    main()
