"""Score a model on the clips recorded through the button (record_device.py): each device clip, with 1.6 s of the
button's own room noise in front, through the Python streamer (the same arithmetic as the device), so the hit rate
and the false accepts are for the real speaker-room-mic path.

    uv run --with torch --with numpy --with scipy --with soundfile python eval_device.py <model.pt> <device dir>
        [--strides 2,1,2,1,1] [--stride 12] [--smooth 2] [--threshold 0.85] [--held-out-only]
"""
import argparse
import glob
import os
import sys

import numpy as np
import soundfile as sf

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import features as F  # noqa: E402
import train as T  # noqa: E402


def main():
    import torch
    ap = argparse.ArgumentParser()
    ap.add_argument("model")
    ap.add_argument("device")
    ap.add_argument("--widths", default="16,24,32,32,48,48")
    ap.add_argument("--strides", default="2,1,2,1,1")
    ap.add_argument("--stride", type=int, default=12)
    ap.add_argument("--smooth", type=int, default=2)
    ap.add_argument("--threshold", type=float, default=0.85)
    ap.add_argument("--held-out-only", action="store_true")
    args = ap.parse_args()
    model = T.build_model([int(w) for w in args.widths.split(",")], [int(x) for x in args.strides.split(",")])
    model.load_state_dict(torch.load(args.model, map_location="cpu"))
    model.eval()
    st = T.Streamer(model, args.stride, args.smooth, args.threshold)
    # Room noise: the first 0.7 s of each recorded chunk (before the playback reaches the mic)
    noise = []
    for rec in sorted(glob.glob(os.path.join(args.device, "chunks", "rec_*.wav"))):
        a, _ = sf.read(rec, dtype="int16")
        noise.append(a[1600:int(0.7 * F.SAMPLE_RATE)])
    noise = np.concatenate(noise) if noise else np.zeros(F.SAMPLE_RATE, dtype=np.int16)
    rng = np.random.default_rng(0)
    results = {}
    for label in ("pos", "neg"):
        files = sorted(glob.glob(os.path.join(args.device, label, "*.wav")))
        if args.held_out_only:
            files = [f for f in files if T.Clips.held_out(f)]
        hits, maxes = 0, []
        for f in files:
            a, _ = sf.read(f, dtype="int16")
            lead = int(1.7 * F.SAMPLE_RATE)
            s = rng.integers(0, max(1, len(noise) - lead))
            pre = noise[s:s + lead]
            if len(pre) < lead:
                pre = np.tile(pre, lead // max(1, len(pre)) + 1)[:lead]
            tail = noise[:int(0.6 * F.SAMPLE_RATE)]
            pcm = np.concatenate([pre, a, tail]).astype(np.int16)
            scores, dets = st.run(pcm)
            mx = max(p for _, p in scores) if scores else 0.0
            maxes.append(mx)
            hits += 1 if dets else 0
        results[label] = (len(files), hits, maxes)
    n, h, m = results["pos"]
    print(f"device positives: {n} clips, detected {h} ({h / max(1, n):.3f}); max score median {np.median(m):.3f}, "
          f"quartiles {np.percentile(m, 25):.3f}-{np.percentile(m, 75):.3f}" if n else "no device positives")
    n, h, m = results["neg"]
    print(f"device negatives: {n} clips, false detections {h}; max score median {np.median(m):.3f}, 90th pct {np.percentile(m, 90):.3f}" if n else "no device negatives")


if __name__ == "__main__":
    main()
