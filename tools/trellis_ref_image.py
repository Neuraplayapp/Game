#!/usr/bin/env python3
"""Render a photoreal reference image with Stable Diffusion 3.5 for TRELLIS.2 image-to-3D.

Feeds the TRELLIS.2 pipeline (text -> SD3.5 image -> TRELLIS.2 image mode).  Uses
the ungated diffusers mirror of SD3.5 medium (the official repo needs a license
login).  Runs in the TRELLIS.2 environment:

    D:/tools/trellis2/venv/Scripts/python.exe tools/trellis_ref_image.py \
        --prompt "museum product photo of an ornate medieval knight great helm, ..." \
        --out build/trellis_refs/knight_helm_gold.png --seed 1
"""
import argparse
import os
import time
from pathlib import Path

TOOLS_ROOT = Path(os.environ.get("TRELLIS2_HOME", "D:/tools/trellis2"))
MODEL_ID = os.environ.get("SD35_MODEL", "adamo1139/stable-diffusion-3.5-medium-ungated")
NEGATIVE = ("blurry, low quality, deformed, distorted, multiple objects, text, watermark, "
            "person, mannequin, stand, pedestal, frame, cropped, flat shading, cartoon, painting")

STYLE_SUFFIX = (", isolated single object centered on a plain dark charcoal studio background, "
                "softbox product photography, crisp focus, ultra detailed, photorealistic, 8k")


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--prompt", required=True)
    ap.add_argument("--negative", default=NEGATIVE)
    ap.add_argument("--out", required=True)
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--steps", type=int, default=32)
    ap.add_argument("--cfg", type=float, default=4.5)
    ap.add_argument("--width", type=int, default=1024)
    ap.add_argument("--height", type=int, default=1024)
    ap.add_argument("--no-style", action="store_true", help="do not append the studio style suffix")
    ap.add_argument("--lowvram", action="store_true", help="sequential CPU offload (slow, tiny VRAM)")
    args = ap.parse_args()

    os.environ.setdefault("HF_HOME", str(TOOLS_ROOT / "hf"))
    import torch
    from diffusers import StableDiffusion3Pipeline

    t0 = time.time()
    pipe = StableDiffusion3Pipeline.from_pretrained(
        MODEL_ID, torch_dtype=torch.bfloat16, variant="fp16")
    pipe.set_progress_bar_config(disable=True)
    if args.lowvram:
        pipe.enable_sequential_cpu_offload()
    else:
        pipe.enable_model_cpu_offload()
    print(f"[sd35] pipeline ready in {time.time() - t0:.1f}s ({MODEL_ID})")

    prompt = args.prompt if args.no_style else args.prompt + STYLE_SUFFIX
    g = torch.Generator(device="cuda").manual_seed(args.seed)
    t0 = time.time()
    image = pipe(
        prompt=prompt, prompt_2=prompt, prompt_3=prompt,
        negative_prompt=args.negative, negative_prompt_2=args.negative, negative_prompt_3=args.negative,
        num_inference_steps=args.steps, guidance_scale=args.cfg,
        width=args.width, height=args.height, max_sequence_length=256, generator=g,
    ).images[0]
    out = Path(args.out)
    out.parent.mkdir(parents=True, exist_ok=True)
    image.save(out)
    print(f"[sd35] generated {out} ({args.width}x{args.height}) in {time.time() - t0:.1f}s seed={args.seed}")


if __name__ == "__main__":
    main()
