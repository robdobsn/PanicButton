"""Hear the training clips through the button: the PC plays a few clips at the button while the voice component
records the microphone raw ({"recordFile"}), the recording is fetched, aligned to what was played, and cut into
the clips as the button heard them (speaker, room and the PDM mic in the way). These device-domain clips go into
training (train.py --extra <out>) and make a validation set the Python streamer can be run on.

    uv run --with numpy --with scipy --with soundfile python record_device.py <data dir> <out dir> [--host panicbutton.local]
        [--chunks 20] [--seconds 8] [--held-out-only]

Each chunk: 3 clips (positives and negatives mixed, random voices) with 1.3 s gaps, played with Windows'
SoundPlayer while the button records <seconds> s. The recording is aligned to the played chunk by cross-correlating
the two energy envelopes; each clip's span (plus 0.15 s either side) is saved as <out>/pos|neg/dev_<n>_<orig>.wav.
Chunks whose alignment is poor are skipped. The device recordings are quiet (tens of counts), as the mic hears.
"""
import argparse
import glob
import json
import os
import random
import subprocess
import sys
import time
import urllib.parse
import urllib.request

import numpy as np
import soundfile as sf
from scipy.signal import fftconvolve

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import train as T  # noqa: E402  (Clips.held_out, trim)

SR = 16000


def api(host, path):
    with urllib.request.urlopen(f"http://{host}/api/{path}", timeout=10) as r:
        return json.loads(r.read().decode())


def envelope(x, win=400):
    e = np.abs(x.astype(np.float32))
    k = np.ones(win, dtype=np.float32) / win
    return fftconvolve(e, k, mode="same")


def align(played, recorded):
    """Lag (samples) of the recording relative to the played audio, and the normalised correlation peak."""
    ep = envelope(played)
    er = envelope(recorded)
    ep = (ep - ep.mean()) / (ep.std() + 1e-6)
    er = (er - er.mean()) / (er.std() + 1e-6)
    # decimate for speed
    d = 16
    ep, er = ep[::d], er[::d]
    corr = fftconvolve(er, ep[::-1], mode="full")
    lag = int(np.argmax(corr)) - (len(ep) - 1)
    peak = float(corr.max() / len(ep))
    return lag * d, peak


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("data")
    ap.add_argument("out")
    ap.add_argument("--host", default="panicbutton.local")
    ap.add_argument("--chunks", type=int, default=20)
    ap.add_argument("--seconds", type=float, default=8.0)
    ap.add_argument("--held-out-only", action="store_true")
    ap.add_argument("--seed", type=int, default=11)
    ap.add_argument("--pos-frac", type=float, default=0.6, help="share of positives among the clips played (negatives are the scarcer need)")
    args = ap.parse_args()
    rng = random.Random(args.seed)
    pos = sorted(glob.glob(os.path.join(args.data, "pos", "*.wav")))
    neg = sorted(glob.glob(os.path.join(args.data, "neg", "*.wav")))
    if args.held_out_only:
        pos = [p for p in pos if T.Clips.held_out(p)]
        neg = [p for p in neg if T.Clips.held_out(p)]
    for sub in ("pos", "neg", "chunks"):
        os.makedirs(os.path.join(args.out, sub), exist_ok=True)
    manifest = open(os.path.join(args.out, "manifest.tsv"), "a", encoding="utf-8")
    kept = 0
    for c in range(args.chunks):
        # Three clips, gaps of 1.3 s, 0.8 s lead-in
        picks = [("pos", rng.choice(pos)) if rng.random() < args.pos_frac else ("neg", rng.choice(neg)) for _ in range(3)]
        sig = [np.zeros(int(SR * 0.8), dtype=np.int16)]
        spans = []
        pos_s = int(SR * 0.8)
        for label, path in picks:
            a = T.trim(T.read_wav(path), pad=200).astype(np.int16)
            if len(a) > SR * 2.2:
                a = a[:int(SR * 2.2)]
            spans.append((label, path, pos_s, pos_s + len(a)))
            sig += [a, np.zeros(int(SR * 1.3), dtype=np.int16)]
            pos_s += len(a) + int(SR * 1.3)
        played = np.concatenate(sig)
        # The recording starts about a second after the command (the mic handover and wake-up), so what is played
        # must end well inside it
        limit = int(SR * (args.seconds - 1.8))
        if len(played) > limit:
            played = played[:limit]
            spans = [(l, p, s0, min(s1, limit)) for (l, p, s0, s1) in spans if s0 < limit - SR // 2]
        chunk_path = os.path.join(args.out, "chunks", f"played_{c:03d}.wav")
        sf.write(chunk_path, played, SR, subtype="PCM_16")
        # Record on the device, play on the PC
        body = json.dumps({"device": "voice", "recordFile": "/local/rec.wav", "seconds": args.seconds})
        try:
            r = api(args.host, "devman/cmdjson?body=" + urllib.parse.quote(body))
        except Exception as e:  # noqa: BLE001
            print("record command failed:", e)
            time.sleep(5)
            continue
        if r.get("rslt") != "ok":
            print("record command refused:", r)
            time.sleep(3)
            continue
        time.sleep(0.9)                 # the mic handover (prompt-less: about 0.3 s) and the mic's wake-up
        ps = subprocess.Popen(["powershell", "-NoProfile", "-Command", f"(New-Object System.Media.SoundPlayer '{chunk_path}').PlaySync()"])
        ps.wait()
        # Wait for the recording to finish, then fetch it
        for _ in range(60):
            try:
                st = api(args.host, "modes/status")
                if not st["voice"].get("busy"):
                    break
            except Exception:  # noqa: BLE001
                pass
            time.sleep(0.3)
        time.sleep(0.3)
        try:
            with urllib.request.urlopen(f"http://{args.host}/files/local/rec.wav", timeout=20) as rr:
                data = rr.read()
        except Exception as e:  # noqa: BLE001
            print("fetch failed:", e)
            continue
        rec_path = os.path.join(args.out, "chunks", f"rec_{c:03d}.wav")
        open(rec_path, "wb").write(data)
        rec, sr = sf.read(rec_path, dtype="int16")
        if sr != SR or len(rec) < SR * 2:
            print("bad recording", sr, len(rec))
            continue
        lag, peak = align(played, rec)
        level = float(np.sqrt(np.mean(rec.astype(np.float32) ** 2)))
        print(f"chunk {c}: recorded {len(rec) / SR:.1f} s, lag {lag / SR:+.2f} s, corr {peak:.2f}, rms {level:.0f} counts")
        if peak < 0.25 or lag < -SR or lag > int(SR * 3):
            print("  alignment poor, skipped")
            continue
        for i, (label, path, s0, s1) in enumerate(spans):
            a0 = s0 + lag - int(SR * 0.15)
            a1 = s1 + lag + int(SR * 0.15)
            if a0 < 0 or a1 > len(rec):
                continue
            name = f"dev_{c:03d}_{i}_{os.path.basename(path)}"
            outp = os.path.join(args.out, label, name)
            sf.write(outp, rec[a0:a1], SR, subtype="PCM_16")
            manifest.write(f"{label}/{name}\t{label}\t{os.path.basename(path)}\t{c}\n")
            kept += 1
    manifest.close()
    print(f"kept {kept} device clips in {args.out}")


if __name__ == "__main__":
    main()
