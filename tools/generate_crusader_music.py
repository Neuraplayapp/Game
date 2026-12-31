#!/usr/bin/env python3
"""Generate the crusader adaptive score with a local ACE-Step 1.5 server.

Workflow (all offline, MIT-licensed model, no network at game runtime):
1. text2music: three candidate "calm" medieval crusader themes (D Dorian, 72 BPM).
2. Pick the best calm candidate with a simple musical balance heuristic.
3. cover: turn the chosen theme into "tension" and "danger" arrangements with the
   same melody/structure but heavier instrumentation (audio cover strength).
4. Pick the best variant per layer and write raw/<layer>.wav + crusader_meta.json,
   ready for tools/cook_crusader_music.py.

Usage:
  python tools/generate_crusader_music.py --api http://127.0.0.1:8001 \
      --out D:/ACE-Step-1.5/output/crusader
"""
import argparse
import json
import math
import os
import sys
import time
import urllib.request

import numpy as np

BPM = 72
KEYSCALE = "D Dorian"
TIMESIG = "4/4"
DURATION = 44.0
MODEL = "acestep-v15-turbo"

CALM_PROMPT = (
    "Instrumental medieval crusader camp song, 13th century Holy Land. Slow 72 BPM, 4/4, D Dorian. "
    "A lone medieval lute and small gut-strung harp play a noble modal melody in open fifths and "
    "fourths over a soft buzzing hurdy-gurdy drone, warm low vielle bowed strings, a sparse hand "
    "frame drum and a distant chapel bell. Earthy, rustic, hopeful and solemn like a pilgrim road at "
    "dawn. Acoustic period medieval instruments only; no electric guitar, no synthesizer, no modern "
    "drum kit, no vocals, no lyrics."
)
TENSION_PROMPT = (
    "Instrumental medieval crusader march in suspense, 13th century Holy Land. Slow 72 BPM, 4/4, "
    "D Dorian. Low bowed vielle and bass strings play a tense repeating ostinato, a nasal shawm and "
    "wooden recorder answer with a modal countermelody, a male choir hums a quiet Kyrie drone in open "
    "fifths, soft hurdy-gurdy drone, slow building frame drum and tambourine. Watchful, ominous, "
    "marching toward battle. Acoustic medieval period instruments only; no synths, no electric "
    "instruments, no modern drums, no lead vocals."
)
DANGER_PROMPT = (
    "Instrumental medieval crusader battle charge, 13th century Holy Land. Driving 72 BPM, 4/4, "
    "D Dorian. Thunderous war drums, deep frame drums and tambourines beat a marching charge, low "
    "heraldic war horns and brass shawms call a fierce motif, reed pipes and shawm play the melody in "
    "octaves, a male choir chants Kyrie eleison in unison, hurdy-gurdy and vielle tremolo drone, "
    "clashing steel and bells. Heroic, gritty, epic and solemn. Acoustic medieval instruments only; "
    "no electric guitar, no synthesizer, no modern rock drums, no pop production."
)


def post_json(url, payload, timeout=60):
    data = json.dumps(payload).encode("utf-8")
    req = urllib.request.Request(url, data=data, headers={"Content-Type": "application/json"})
    with urllib.request.urlopen(req, timeout=timeout) as resp:
        return json.loads(resp.read().decode("utf-8"))


def download(url, path):
    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    with urllib.request.urlopen(url, timeout=120) as resp, open(path, "wb") as f:
        while True:
            chunk = resp.read(1 << 20)
            if not chunk:
                break
            f.write(chunk)


def post_multipart(url, fields, files, timeout=120):
    boundary = "----acestepcrusader7f3a"
    parts = []
    for k, v in fields.items():
        parts.append(f"--{boundary}\r\nContent-Disposition: form-data; name=\"{k}\"\r\n\r\n{v}\r\n".encode("utf-8"))
    for k, (filename, data) in files.items():
        head = (f"--{boundary}\r\nContent-Disposition: form-data; name=\"{k}\"; "
                f"filename=\"{filename}\"\r\nContent-Type: audio/wav\r\n\r\n")
        parts.append(head.encode("utf-8") + data + b"\r\n")
    parts.append(f"--{boundary}--\r\n".encode("utf-8"))
    body = b"".join(parts)
    req = urllib.request.Request(url, data=body,
                                 headers={"Content-Type": f"multipart/form-data; boundary={boundary}"})
    with urllib.request.urlopen(req, timeout=timeout) as resp:
        return json.loads(resp.read().decode("utf-8"))


def submit(api, prompt, seed, duration, src_audio=None, cover_strength=None):
    payload = {
        "prompt": prompt,
        "lyrics": "[Instrumental]",
        "model": MODEL,
        "bpm": BPM,
        "key_scale": KEYSCALE,
        "time_signature": TIMESIG,
        "audio_duration": duration,
        "inference_steps": 8,
        "use_random_seed": False,
        "seed": int(seed),
        "batch_size": 1,
        "audio_format": "wav",
        "thinking": False,
        "use_cot_caption": False,
        "use_cot_language": False,
        "use_adg": False,
        "infer_method": "ode",
    }
    if src_audio:
        payload["task_type"] = "cover"
        payload["audio_cover_strength"] = float(cover_strength if cover_strength is not None else 0.7)
        payload["instruction"] = "Render the same medieval crusader melody with new instrumentation and intensity."
        with open(src_audio, "rb") as f:
            wav_bytes = f.read()
        fields = {k: str(v).lower() if isinstance(v, bool) else str(v) for k, v in payload.items()}
        res = post_multipart(api + "/release_task", fields,
                             {"src_audio": (os.path.basename(src_audio), wav_bytes)})
    else:
        res = post_json(api + "/release_task", payload)
    if res.get("code") != 200:
        raise RuntimeError(f"release_task failed: {res}")
    return res["data"]["task_id"]


def wait_tasks(api, task_ids, timeout=1800, poll=3.0):
    pending = list(task_ids)
    results = {}
    start = time.time()
    while pending:
        if time.time() - start > timeout:
            raise RuntimeError(f"timeout waiting for tasks {pending}")
        res = post_json(api + "/query_result", {"task_id_list": pending})
        rows = res.get("data") or []
        for row in rows:
            tid = row.get("task_id")
            status = row.get("status")
            if status == 1:
                results[tid] = row
                pending.remove(tid)
            elif status == 2:
                results[tid] = row
                pending.remove(tid)
                print(f"[ace] task {tid} failed: {row.get('result')}", flush=True)
        if pending:
            time.sleep(poll)
    return results


def parse_task_files(row):
    out = []
    raw = row.get("result")
    if not raw:
        return out
    entries = json.loads(raw) if isinstance(raw, str) else raw
    if isinstance(entries, dict):
        entries = [entries]
    for e in entries:
        if isinstance(e, dict) and e.get("file"):
            out.append(e)
    return out


def analyse_candidate(path):
    from scipy.io import wavfile

    sr, data = wavfile.read(path)
    if data.ndim > 1:
        data = data.mean(axis=1)
    x = data.astype(np.float32)
    if np.issubdtype(data.dtype, np.integer):
        x /= float(np.iinfo(data.dtype).max if data.dtype != np.int16 else 32768.0)
    if sr != 48000:
        n = int(round(x.shape[0] * 48000.0 / sr))
        x = np.interp(np.linspace(0, x.shape[0] - 1, n), np.arange(x.shape[0]), x).astype(np.float32)
    rms = float(np.sqrt(np.mean(x.astype(np.float64) ** 2)) + 1e-9)
    peak = float(np.max(np.abs(x)))
    crest = peak / rms
    blocks = x.shape[0] // 24000
    brms = np.array([float(np.sqrt(np.mean(x[b * 24000:(b + 1) * 24000].astype(np.float64) ** 2) + 1e-9))
                     for b in range(max(1, blocks))])
    silence = float(np.mean(brms < 0.10 * max(float(np.median(brms)), 1e-4)))
    spec = np.abs(np.fft.rfft(x[: min(x.shape[0], 48000 * 12)] * np.hanning(min(x.shape[0], 48000 * 12))))
    freqs = np.fft.rfftfreq(min(x.shape[0], 48000 * 12), 1.0 / 48000.0)
    power = spec ** 2
    centroid = float((freqs * power).sum() / max(power.sum(), 1e-12))
    # Score: avoid silence, avoid brickwalled or overly quiet mixes, prefer mid centroid.
    score = 1.0 - 2.5 * silence
    if crest < 2.0:
        score -= 0.8
    if rms < 0.01:
        score -= 1.5
    if 300.0 <= centroid <= 3200.0:
        score += 0.4
    else:
        score -= 0.3
    return {
        "rms": round(rms, 5),
        "peak": round(peak, 5),
        "crest": round(crest, 3),
        "silence_fraction": round(silence, 3),
        "spectral_centroid_hz": round(centroid, 1),
        "score": round(score, 4),
    }


def main():
    try:
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    except Exception:
        pass
    ap = argparse.ArgumentParser(description="ACE-Step crusader score generator")
    ap.add_argument("--api", default="http://127.0.0.1:8001")
    ap.add_argument("--out", default="D:/ACE-Step-1.5/output/crusader")
    ap.add_argument("--base-candidates", type=int, default=3)
    ap.add_argument("--variant-candidates", type=int, default=2)
    ap.add_argument("--duration", type=float, default=DURATION)
    ap.add_argument("--tension-cover", type=float, default=0.75)
    ap.add_argument("--danger-cover", type=float, default=0.55)
    args = ap.parse_args()
    os.makedirs(args.out, exist_ok=True)
    meta_path = os.path.join(args.out, "crusader_meta.json")
    meta = {}

    # 1) Calm base theme candidates.
    base_seeds = [1001, 2002, 3003][: max(1, args.base_candidates)]
    print(f"[ace] submitting {len(base_seeds)} calm base candidates", flush=True)
    tasks = {}
    for i, seed in enumerate(base_seeds):
        tid = submit(args.api, CALM_PROMPT, seed, args.duration)
        tasks[tid] = ("calm_raw", i, seed)
        print(f"[ace] calm candidate {i} seed={seed} task={tid}", flush=True)
    results = wait_tasks(args.api, list(tasks.keys()))
    calm_candidates = []
    for tid, (tag, i, seed) in tasks.items():
        row = results.get(tid, {})
        files = parse_task_files(row)
        if not files:
            continue
        dst = os.path.join(args.out, f"calm_seed{seed}.wav")
        download(args.api + files[0]["file"], dst)
        stats = analyse_candidate(dst)
        stats.update({"file": dst.replace("\\", "/"), "seed": seed, "prompt": CALM_PROMPT,
                      "task_id": tid, "raw": files[0]})
        calm_candidates.append(stats)
        brief = {k: v for k, v in stats.items() if k not in ("raw", "prompt")}
        print(f"[ace] calm seed={seed} stats={brief}", flush=True)
    if not calm_candidates:
        print("[ace] no calm candidates generated -> ISSUE")
        return 1
    calm_candidates.sort(key=lambda c: c["score"], reverse=True)
    best_calm = calm_candidates[0]
    print(f"[ace] chosen calm seed={best_calm['seed']} score={best_calm['score']}", flush=True)
    meta["calm"] = {"chosen": best_calm, "candidates": calm_candidates}

    # 2) Tension and danger as covers of the chosen calm theme so melody/structure stay related.
    variant_plan = {
        "tension": (TENSION_PROMPT, args.tension_cover, [11, 12][: max(1, args.variant_candidates)]),
        "danger": (DANGER_PROMPT, args.danger_cover, [21, 22][: max(1, args.variant_candidates)]),
    }
    for layer, (prompt, cover, seeds) in variant_plan.items():
        print(f"[ace] submitting {len(seeds)} {layer} cover candidates (strength={cover})", flush=True)
        vtasks = {}
        for i, seed in enumerate(seeds):
            tid = submit(args.api, prompt, seed, args.duration, src_audio=best_calm["file"],
                         cover_strength=cover)
            vtasks[tid] = (layer, i, seed)
            print(f"[ace] {layer} candidate {i} seed={seed} task={tid}", flush=True)
        vres = wait_tasks(args.api, list(vtasks.keys()))
        cands = []
        for tid, (tag, i, seed) in vtasks.items():
            row = vres.get(tid, {})
            files = parse_task_files(row)
            if not files:
                continue
            dst = os.path.join(args.out, f"{layer}_seed{seed}.wav")
            download(args.api + files[0]["file"], dst)
            stats = analyse_candidate(dst)
            stats.update({"file": dst.replace("\\", "/"), "seed": seed, "prompt": prompt,
                          "cover_strength": cover, "src": best_calm["file"], "task_id": tid,
                          "raw": files[0]})
            cands.append(stats)
            brief = {k: v for k, v in stats.items() if k not in ("raw", "prompt")}
            print(f"[ace] {layer} seed={seed} stats={brief}", flush=True)
        if not cands:
            print(f"[ace] no {layer} candidates generated -> ISSUE")
            return 1
        cands.sort(key=lambda c: c["score"], reverse=True)
        meta[layer] = {"chosen": cands[0], "candidates": cands}
        print(f"[ace] chosen {layer} seed={cands[0]['seed']} score={cands[0]['score']}", flush=True)

    meta["model"] = MODEL
    meta["bpm"] = BPM
    meta["key_scale"] = KEYSCALE
    meta["time_signature"] = TIMESIG
    meta["duration"] = args.duration
    meta["ace_step_repo"] = "https://github.com/ACE-Step/ACE-Step-1.5"
    meta["ace_step_licence"] = "MIT"
    with open(meta_path, "w", encoding="utf-8") as f:
        json.dump(meta, f, indent=2, sort_keys=True)
        f.write("\n")
    chosen = {layer: meta[layer]["chosen"]["file"].replace("\\", "/") for layer in ("calm", "tension", "danger")}
    print("[ace] chosen=" + ",".join(f"{k}={v}" for k, v in chosen.items()), flush=True)
    print(f"[ace] meta={meta_path.replace(os.sep, '/')} -> PASS", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
