#!/usr/bin/env python3
"""Cook ACE-Step 1.5 crusader score output into seamless 72 BPM game loops.

Takes generated music tracks (one per adaptive layer: calm, tension, danger),
measures the real tempo, resamples to the shared 72 BPM grid used by the music
layers, locks to the strongest downbeat, cuts an exact 8-bar (32 beat) loop
with a circular equal-power seam fade, levels each layer to its RMS/peak target
and writes 48 kHz mono 16-bit WAV loops plus a provenance record.

Usage:
  python tools/cook_crusader_music.py --self-test
  python tools/cook_crusader_music.py --layers raw/calm.wav,raw/tension.wav,raw/danger.wav \
      --out-dir assets/audio/music --meta raw/crusader_meta.json
"""
import argparse
import hashlib
import json
import math
import os
import sys
import wave

import numpy as np

SR = 48000
TARGET_BPM = 72.0
BEATS_PER_BAR = 4
BARS = 8
BEATS_TOTAL = BEATS_PER_BAR * BARS
BEAT_SAMPLES = int(round(SR * 60.0 / TARGET_BPM))  # 40000
LOOP_SAMPLES = BEATS_TOTAL * BEAT_SAMPLES  # 1280000 = 26.6667 s
FADE_SECONDS = 0.06
LAYER_ORDER = ["calm", "tension", "danger"]
# (target RMS, peak cap) per layer; RMS differs by > 0.012 so layer signatures stay distinct.
LAYER_LEVELS = {
    "calm": (0.045, 0.72),
    "tension": (0.062, 0.80),
    "danger": (0.082, 0.90),
}
OUTPUT_NAMES = {
    "calm": "crusader_calm.wav",
    "tension": "crusader_tension.wav",
    "danger": "crusader_danger.wav",
}


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def read_wav_mono(path):
    from scipy.io import wavfile

    sr, data = wavfile.read(path)
    if data.ndim > 1:
        data = data.mean(axis=1)
    if data.dtype == np.int16:
        x = data.astype(np.float32) / 32768.0
    elif data.dtype == np.int32:
        x = data.astype(np.float32) / 2147483648.0
    elif data.dtype == np.uint8:
        x = (data.astype(np.float32) - 128.0) / 128.0
    else:
        x = data.astype(np.float32)
    return x, int(sr)


def write_wav16(path, samples):
    rng = np.random.default_rng(0xC0C0A11)
    dither = (rng.random(samples.shape[0]) - rng.random(samples.shape[0])) / 32768.0
    pcm = np.clip(samples + dither, -1.0, 1.0)
    pcm = np.round(pcm * 32767.0).astype(np.int16)
    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    with wave.open(path, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(SR)
        w.writeframes(pcm.tobytes())


def resample_linear(x, factor):
    """Resamples x so its time axis shrinks by `factor` (factor<1 speeds up)."""
    if abs(factor - 1.0) < 1e-5:
        return x.copy()
    n_out = max(2, int(round(x.shape[0] * factor)))
    idx = np.arange(n_out, dtype=np.float64) / factor
    idx = np.clip(idx, 0, x.shape[0] - 1)
    out = np.interp(idx, np.arange(x.shape[0], dtype=np.float64), x.astype(np.float64))
    return out.astype(np.float32)


def onset_envelope(x, sr, hop, win):
    """Spectral-flux onset envelope with one value per hop."""
    if x.shape[0] < win + hop:
        return np.zeros(1, dtype=np.float32)
    frames = 1 + (x.shape[0] - win) // hop
    window = np.hanning(win).astype(np.float32)
    mags = np.empty((frames, win // 2 + 1), dtype=np.float32)
    for t in range(frames):
        seg = x[t * hop:t * hop + win] * window
        spec = np.abs(np.fft.rfft(seg))
        mags[t] = np.log1p(spec * 32.0)
    flux = np.zeros(frames, dtype=np.float32)
    flux[1:] = np.maximum(0.0, mags[1:] - mags[:-1]).sum(axis=1)
    return flux


def estimate_beat_period(flux, hop, sr, hint_bpm=TARGET_BPM):
    if flux.shape[0] < 16:
        return 60.0 / hint_bpm, 0.0
    e = flux - flux.mean()
    ac = np.correlate(e, e, mode="full")[e.shape[0] - 1:]
    lag_lo = int(round((60.0 / (hint_bpm * 1.22)) * sr / hop))
    lag_hi = int(round((60.0 / (hint_bpm * 0.82)) * sr / hop))
    lag_lo = max(2, lag_lo)
    lag_hi = min(ac.shape[0] - 2, lag_hi)
    if lag_hi <= lag_lo:
        return 60.0 / hint_bpm, 0.0
    hint_lag = (60.0 / hint_bpm) * sr / hop
    lags = np.arange(lag_lo, lag_hi + 1)
    weight = np.exp(-0.5 * ((lags - hint_lag) / (0.16 * hint_lag)) ** 2)
    scores = ac[lags] * weight
    best = int(np.argmax(scores))
    lag = float(lags[best])
    if 0 < best < scores.shape[0] - 1:
        a, b, c = scores[best - 1], scores[best], scores[best + 1]
        denom = a - 2.0 * b + c
        if abs(denom) > 1e-9:
            lag += 0.5 * (a - c) / denom
    period = lag * hop / float(sr)
    return period, float(scores[best])


def estimate_bar_phase(flux, hop, beat_samples):
    """Finds beat phase and the strongest downbeat offset within one bar."""
    hops_per_beat = beat_samples / float(hop)
    hops_per_bar = hops_per_beat * BEATS_PER_BAR
    if abs(hops_per_beat - round(hops_per_beat)) > 1e-6:
        raise RuntimeError("hop must divide the beat length evenly")
    hpb = int(round(hops_per_beat))
    hpbars = int(round(hops_per_bar))
    best_phase = 0
    best_score = -1.0
    for phase in range(hpb):
        idx = np.arange(phase, flux.shape[0], hpb)
        score = float(flux[idx].sum())
        if score > best_score:
            best_score = score
            best_phase = phase
    best_down = 0
    best_down_score = -1.0
    for offset in range(BEATS_PER_BAR):
        idx = np.arange(best_phase + offset * hpb, flux.shape[0], hpbars)
        if idx.size == 0:
            continue
        score = float(flux[idx].sum())
        if score > best_down_score:
            best_down_score = score
            best_down = offset
    phase_samples = (best_phase + best_down * hpb) * hop
    bar_samples = hpbars * hop
    phase_samples %= bar_samples
    return phase_samples, best_down, best_score


def window_score(x, start, length):
    blocks = length // 24000
    rms = np.empty(blocks, dtype=np.float64)
    for b in range(blocks):
        seg = x[start + b * 24000:start + (b + 1) * 24000]
        rms[b] = math.sqrt(float(np.mean(seg.astype(np.float64) ** 2)) + 1e-9)
    log_rms = np.log(rms + 1e-4)
    median = float(np.median(rms))
    quiet = float(np.mean(rms < 0.12 * max(median, 1e-3)))
    seg = x[start:start + length].astype(np.float64)
    energy = float(np.mean(seg * seg)) + 1e-9
    bright = float(np.mean(np.diff(seg) ** 2)) / energy
    return float(log_rms.mean() - 1.4 * log_rms.std() - 3.0 * quiet + 0.6 * min(bright, 1.5))


def fold_loop(x, start, fade_samples):
    seg = x[start:start + LOOP_SAMPLES].astype(np.float32).copy()
    tail = x[start + LOOP_SAMPLES:start + LOOP_SAMPLES + fade_samples]
    fade = min(fade_samples, tail.shape[0], seg.shape[0])
    if fade > 8:
        u = (np.arange(fade, dtype=np.float64) + 0.5) / float(fade)
        w_in = np.sin(u * math.pi * 0.5).astype(np.float32)
        w_out = np.cos(u * math.pi * 0.5).astype(np.float32)
        seg[:fade] = seg[:fade] * w_in + tail[:fade].astype(np.float32) * w_out
    seg -= np.float32(seg.mean())
    return seg


def _bq_low_shelf(x, sr, fc, gain_db, slope=0.7):
    from scipy.signal import lfilter
    A = 10.0 ** (gain_db / 40.0)
    w0 = 2.0 * math.pi * fc / sr
    cw = math.cos(w0)
    sw = math.sin(w0)
    alpha = sw * 0.5 * math.sqrt((A + 1.0 / A) * (1.0 / slope - 1.0) + 2.0)
    sq = 2.0 * math.sqrt(A) * alpha
    b0 = A * ((A + 1.0) - (A - 1.0) * cw + sq)
    b1 = 2.0 * A * ((A - 1.0) - (A + 1.0) * cw)
    b2 = A * ((A + 1.0) - (A - 1.0) * cw - sq)
    a0 = (A + 1.0) + (A - 1.0) * cw + sq
    a1 = -2.0 * ((A - 1.0) + (A + 1.0) * cw)
    a2 = (A + 1.0) + (A - 1.0) * cw - sq
    return lfilter([b0 / a0, b1 / a0, b2 / a0], [1.0, a1 / a0, a2 / a0], x)


def _bq_high_shelf(x, sr, fc, gain_db, slope=0.7):
    from scipy.signal import lfilter
    A = 10.0 ** (gain_db / 40.0)
    w0 = 2.0 * math.pi * fc / sr
    cw = math.cos(w0)
    sw = math.sin(w0)
    alpha = sw * 0.5 * math.sqrt((A + 1.0 / A) * (1.0 / slope - 1.0) + 2.0)
    sq = 2.0 * math.sqrt(A) * alpha
    b0 = A * ((A + 1.0) + (A - 1.0) * cw + sq)
    b1 = -2.0 * A * ((A - 1.0) + (A + 1.0) * cw)
    b2 = A * ((A + 1.0) + (A - 1.0) * cw - sq)
    a0 = (A + 1.0) - (A - 1.0) * cw + sq
    a1 = 2.0 * ((A - 1.0) - (A + 1.0) * cw)
    a2 = (A + 1.0) - (A - 1.0) * cw - sq
    return lfilter([b0 / a0, b1 / a0, b2 / a0], [1.0, a1 / a0, a2 / a0], x)


def master_loop(seg):
    """Circular mastering: 30 Hz high-pass, -4 dB low shelf (150 Hz), +4 dB high shelf (1.6 kHz).
    The loop tail is pre-rolled through the filters so the seam stays continuous."""
    from scipy.signal import lfilter
    sr = SR
    w0 = 2.0 * math.pi * 30.0 / sr
    cw = math.cos(w0)
    alpha = math.sin(w0) / (2.0 * 0.70710678)
    a0 = 1.0 + alpha
    hp = [((1.0 + cw) * 0.5) / a0, (-(1.0 + cw)) / a0, ((1.0 + cw) * 0.5) / a0]
    ha = [1.0, (-2.0 * cw) / a0, (1.0 - alpha) / a0]
    pre = min(seg.shape[0], 4800)
    ext = np.concatenate([seg[-pre:], seg]).astype(np.float64)
    ext = lfilter(hp, ha, ext)
    ext = _bq_low_shelf(ext, sr, 150.0, -4.0)
    ext = _bq_high_shelf(ext, sr, 1600.0, 4.0)
    out = ext[pre:].astype(np.float32)
    out -= np.float32(out.mean())
    return out


def level_normalize(seg, target_rms, peak_cap):
    rms = float(np.sqrt(np.mean(seg.astype(np.float64) ** 2)) + 1e-12)
    scale = target_rms / rms
    peak = float(np.max(np.abs(seg)))
    if peak * scale > peak_cap:
        scale = peak_cap / max(peak, 1e-9)
    out = (seg * np.float32(scale)).astype(np.float32)
    out_rms = float(np.sqrt(np.mean(out.astype(np.float64) ** 2)))
    out_peak = float(np.max(np.abs(out)))
    return out, out_rms, out_peak


def seam_metrics(seg):
    delta = abs(float(seg[0]) - float(seg[-1]))
    typical = float(np.median(np.abs(np.diff(seg[:4096])))) + 1e-6
    return delta, delta / typical


def cook_array(x, sr, layer):
    """Runs the full cook pipeline on a mono track. Returns (loop, stats)."""
    if sr != SR:
        x = resample_linear(x, SR / float(sr))
        sr = SR
    hop_coarse = 256
    flux = onset_envelope(x, sr, hop_coarse, 1024)
    period, strength = estimate_beat_period(flux, hop_coarse, sr)
    measured_bpm = 60.0 / period
    factor = measured_bpm / TARGET_BPM
    x2 = resample_linear(x, factor)
    beat_samples = BEAT_SAMPLES
    hop_fine = 200  # 40000 / 200 = 200 hops per beat exactly
    flux2 = onset_envelope(x2, SR, hop_fine, 1024)
    phase, downbeat, beat_score = estimate_bar_phase(flux2, hop_fine, beat_samples)
    bar_samples = BEATS_PER_BAR * beat_samples
    fade_samples = int(round(FADE_SECONDS * SR))
    candidates = []
    b = 0
    while True:
        start = phase + b * bar_samples
        if start + LOOP_SAMPLES + fade_samples > x2.shape[0]:
            break
        candidates.append((start, b))
        b += 1
    if not candidates:
        raise RuntimeError(
            f"track too short after resample: {x2.shape[0]} samples, need "
            f"{phase + LOOP_SAMPLES + fade_samples}")
    scored = []
    for start, bar_index in candidates:
        s = window_score(x2, start, LOOP_SAMPLES) - 0.03 * bar_index
        scored.append((s, start, bar_index))
    scored.sort(reverse=True)
    _, best_start, best_bar = scored[0]
    seg = fold_loop(x2, best_start, fade_samples)
    seg = master_loop(seg)
    target_rms, peak_cap = LAYER_LEVELS[layer]
    seg, rms, peak = level_normalize(seg, target_rms, peak_cap)
    delta, ratio = seam_metrics(seg)
    stats = {
        "layer": layer,
        "input_seconds": round(x.shape[0] / float(sr), 3),
        "measured_bpm": round(measured_bpm, 3),
        "tempo_strength": round(strength, 4),
        "resample_factor": round(factor, 5),
        "start_bar": best_bar,
        "start_sample": int(best_start),
        "cycle_phase": int(phase),
        "downbeat_offset": int(downbeat),
        "beat_score": round(beat_score, 2),
        "loop_beats": BEATS_TOTAL,
        "loop_samples": int(seg.shape[0]),
        "loop_seconds": round(seg.shape[0] / float(SR), 4),
        "rms": round(rms, 5),
        "peak": round(peak, 5),
        "seam_delta": round(delta, 5),
        "seam_ratio": round(ratio, 3),
    }
    return seg, stats


def lookup_layer(path):
    base = os.path.basename(path).lower()
    for name in LAYER_ORDER:
        if name in base:
            return name
    raise RuntimeError(f"cannot infer layer from file name: {path}")


def self_test():
    rng = np.random.default_rng(7)
    ok = True
    rows = []
    for idx, (layer, bpm_real) in enumerate(zip(LAYER_ORDER, (71.2, 72.4, 71.6))):
        seconds = 42.0
        n = int(seconds * SR)
        t = np.arange(n, dtype=np.float64) / SR
        beat = 60.0 / bpm_real
        y = np.zeros(n, dtype=np.float64)
        # Kick + noise ticks on a bar grid with a short silent intro and a dropout.
        pos = 0.0
        k = 0
        while pos < seconds - 0.5:
            s = int(round(pos * SR))
            length = min(int(0.18 * SR), n - s)
            if length > 16:
                tt = np.arange(length) / SR
                f = 58.0 + 30.0 * idx
                env = np.exp(-18.0 * tt)
                tone = np.sin(2.0 * math.pi * f * tt) * env
                tick = rng.standard_normal(length) * np.exp(-80.0 * tt) * 0.25
                y[s:s + length] += (tone * 0.6 + tick * (0.2 + 0.1 * idx))
            pos += beat
            k += 1
        # Pad/tones between kicks to give spectra and RMS differences.
        y += (0.08 + 0.03 * idx) * np.sin(2.0 * math.pi * (110.0 + 37.0 * idx) * t) * \
            (0.6 + 0.4 * np.sin(2.0 * math.pi * 0.11 * t))
        y[: int(2.0 * SR)] *= 0.25  # intro
        x = y.astype(np.float32)
        seg, st = cook_array(x, SR, layer)
        seam_ok = st["seam_ratio"] < 8.0
        bpm_ok = abs(st["measured_bpm"] - bpm_real) < 0.8
        len_ok = st["loop_samples"] == LOOP_SAMPLES
        level_ok = (abs(st["rms"] - LAYER_LEVELS[layer][0]) < 0.010 and
                    st["peak"] <= LAYER_LEVELS[layer][1] + 1e-4)
        row_ok = seam_ok and bpm_ok and len_ok and level_ok
        ok = ok and row_ok
        rows.append((layer, st, row_ok))
        print(f"[cook-music-selftest] layer={layer} bpm_in={bpm_real} bpm_est={st['measured_bpm']} "
              f"factor={st['resample_factor']} start_bar={st['start_bar']} "
              f"loop={st['loop_samples']} rms={st['rms']} peak={st['peak']} "
              f"seam_ratio={st['seam_ratio']} -> {'PASS' if row_ok else 'ISSUE'}")
    distinct = (abs(rows[0][1]["rms"] - rows[1][1]["rms"]) > 0.012 and
                abs(rows[1][1]["rms"] - rows[2][1]["rms"]) > 0.012)
    ok = ok and distinct
    print(f"[cook-music-selftest] layers=3 loop_samples={LOOP_SAMPLES} loop_seconds="
          f"{LOOP_SAMPLES / SR:.3f} distinct={1 if distinct else 0} -> {'PASS' if ok else 'ISSUE'}")
    return ok


def main():
    parser = argparse.ArgumentParser(description="Cook crusader music loops")
    parser.add_argument("--self-test", action="store_true")
    parser.add_argument("--layers", default="", help="comma list: calm=path,tension=path,danger=path")
    parser.add_argument("--out-dir", default="assets/audio/music")
    parser.add_argument("--meta", default="", help="optional generation metadata JSON")
    args = parser.parse_args()
    if args.self_test:
        return 0 if self_test() else 1
    if not args.layers:
        parser.error("--layers is required (or pass --self-test)")
    meta = {}
    if args.meta and os.path.isfile(args.meta):
        with open(args.meta, "r", encoding="utf-8") as f:
            meta = json.load(f)
    layers = {}
    for item in args.layers.split(","):
        if "=" not in item:
            continue
        name, path = item.split("=", 1)
        layers[name.strip().lower()] = path.strip()
    if sorted(layers.keys()) != sorted(LAYER_ORDER):
        print(f"[cook-music] expected layers {LAYER_ORDER}, got {sorted(layers.keys())} -> ISSUE")
        return 1
    os.makedirs(args.out_dir, exist_ok=True)
    provenance = {
        "kind": "crusader_adaptive_score",
        "generator": "ACE-Step 1.5 (https://github.com/ACE-Step/ACE-Step-1.5, MIT licence)",
        "target_bpm": TARGET_BPM,
        "beats_per_bar": BEATS_PER_BAR,
        "bars": BARS,
        "loop_samples": LOOP_SAMPLES,
        "sample_rate": SR,
        "fade_seconds": FADE_SECONDS,
        "layers": {},
    }
    all_ok = True
    for layer in LAYER_ORDER:
        src = layers[layer]
        x, sr = read_wav_mono(src)
        seg, st = cook_array(x, sr, layer)
        out_path = os.path.join(args.out_dir, OUTPUT_NAMES[layer])
        write_wav16(out_path, seg)
        info = dict(st)
        info["source_file"] = src
        info["source_sha256"] = sha256_file(src)
        info["output_file"] = out_path.replace("\\", "/")
        info["output_sha256"] = sha256_file(out_path)
        lm = meta.get(layer, {}) if isinstance(meta, dict) else {}
        if isinstance(lm, dict) and "chosen" in lm:
            ch = lm.get("chosen") or {}
            lm = {
                "prompt": ch.get("prompt"),
                "seed": ch.get("seed"),
                "model": meta.get("model"),
                "duration": meta.get("duration"),
                "keyscale": meta.get("key_scale"),
                "timesignature": meta.get("time_signature"),
                "cover_strength": ch.get("cover_strength"),
                "src": ch.get("src"),
                "task_id": ch.get("task_id"),
                "candidate_stats": {k: ch.get(k) for k in
                    ("rms", "peak", "crest", "silence_fraction", "spectral_centroid_hz", "score")},
                "ace_step_repo": meta.get("ace_step_repo"),
                "ace_step_licence": meta.get("ace_step_licence"),
                "candidates": [
                    {k: c.get(k) for k in ("file", "seed", "rms", "peak", "crest", "score")}
                    for c in (lm.get("candidates") or [])],
            }
        for key in ("prompt", "seed", "model", "duration", "keyscale", "timesignature",
                    "generation_info", "lm_model", "dit_model", "cover_strength", "src",
                    "task_id", "ace_step_repo", "ace_step_licence", "candidate_stats",
                    "candidates"):
            if key in lm:
                info[key] = lm[key]
        provenance["layers"][layer] = info
        row_ok = (st["loop_samples"] == LOOP_SAMPLES and st["seam_ratio"] < 8.0 and
                  st["rms"] > 0.01 and st["peak"] >= 0.05)
        all_ok = all_ok and row_ok
        print(f"[cook-music] layer={layer} src={os.path.basename(src)} "
              f"in={st['input_seconds']}s bpm_est={st['measured_bpm']} factor={st['resample_factor']} "
              f"start_bar={st['start_bar']} loop={st['loop_samples']} "
              f"loop_s={st['loop_seconds']} rms={st['rms']} peak={st['peak']} "
              f"seam_delta={st['seam_delta']} seam_ratio={st['seam_ratio']} "
              f"-> {'PASS' if row_ok else 'ISSUE'}")
    prov_path = os.path.join(args.out_dir, "crusader_music.json")
    with open(prov_path, "w", encoding="utf-8") as f:
        json.dump(provenance, f, indent=2, sort_keys=True)
        f.write("\n")
    print(f"[cook-music] provenance={prov_path} result={sum(1 for k in provenance['layers'] if k)}/3 "
          f"-> {'PASS' if all_ok else 'ISSUE'}")
    return 0 if all_ok else 1


if __name__ == "__main__":
    sys.exit(main())
