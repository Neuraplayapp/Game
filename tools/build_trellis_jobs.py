#!/usr/bin/env python3
"""Regenerate tools/trellis_jobs.json (standard) and tools/trellis_jobs_hd.json.

Single source of truth: tools/trellis_prompts.py. The two JSON files differ only
in flow steps (12 standard / 16 HD); both ask for 1536_cascade, 4096 px PBR maps
and a 1M-vertex decimation target.
"""
import json
from pathlib import Path

import trellis_prompts as tp

ROOT = Path(__file__).resolve().parent.parent


def main():
    std = tp.build_jobs(hd=False)
    hd = tp.build_jobs(hd=True)
    (ROOT / "tools" / "trellis_jobs.json").write_text(json.dumps(std, indent=2) + "\n", encoding="utf-8")
    (ROOT / "tools" / "trellis_jobs_hd.json").write_text(json.dumps(hd, indent=2) + "\n", encoding="utf-8")
    print(f"[jobs] wrote {len(std)} standard jobs and {len(hd)} HD jobs")
    from collections import Counter
    c = Counter(j["group"] for j in std)
    for g, n in sorted(c.items()):
        print(f"  {g}: {n}")


if __name__ == "__main__":
    main()
