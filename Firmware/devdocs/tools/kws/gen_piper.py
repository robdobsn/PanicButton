"""Synthetic speech for the wake word model from Piper: many voices (the multi-speaker ones give hundreds of
speakers), each saying the positives several ways (pace, variability) and a share of the negative phrases.

    uv run --with piper-tts --with soundfile --with numpy --with scipy python gen_piper.py <voices dir> <out dir>
        [--speakers-per-voice 120] [--pos-per-speaker 6] [--neg-per-speaker 6] [--seed 1]

<voices dir> holds <name>.onnx and <name>.onnx.json (from huggingface.co/rhasspy/piper-voices). Writes
<out>/pos/piper_<voice>_<speaker>_<n>.wav and <out>/neg/... as 16 kHz 16-bit mono WAV, and appends to
<out>/piper_manifest.tsv (path, label, text, voice, speaker). Files that exist are skipped.
"""
import argparse
import glob
import json
import os
import random
import sys
import time

import numpy as np
import soundfile as sf
from scipy.signal import resample_poly

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import phrases  # noqa: E402


def to16k(audio, rate):
    if rate == 16000:
        return audio
    from math import gcd
    g = gcd(16000, rate)
    return resample_poly(audio, 16000 // g, rate // g)


def main():
    from piper import PiperVoice, SynthesisConfig
    ap = argparse.ArgumentParser()
    ap.add_argument("voices")
    ap.add_argument("out")
    ap.add_argument("--speakers-per-voice", type=int, default=120)
    ap.add_argument("--pos-per-speaker", type=int, default=6)
    ap.add_argument("--neg-per-speaker", type=int, default=6)
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--only", help="comma separated voice names")
    ap.add_argument("--tag", default="", help="a tag in the file names, so another pass with a new seed adds files instead of skipping")
    ap.add_argument("--texts", default="all", help="all, or neg: only negative phrases")
    args = ap.parse_args()
    rng = random.Random(args.seed)
    for sub in ("pos", "neg"):
        os.makedirs(os.path.join(args.out, sub), exist_ok=True)
    manifest = open(os.path.join(args.out, "piper_manifest.tsv"), "a", encoding="utf-8")
    models = sorted(glob.glob(os.path.join(args.voices, "*.onnx")))
    if args.only:
        keep = set(args.only.split(","))
        models = [m for m in models if os.path.basename(m)[:-5] in keep]
    total = 0
    t0 = time.time()
    for model in models:
        name = os.path.basename(model)[:-5]
        cfg = json.load(open(model + ".json", encoding="utf-8"))
        num_speakers = int(cfg.get("num_speakers", 1))
        rate = int(cfg["audio"]["sample_rate"])
        voice = PiperVoice.load(model, model + ".json")
        speakers = list(range(num_speakers))
        if num_speakers > args.speakers_per_voice:
            speakers = sorted(rng.sample(speakers, args.speakers_per_voice))
        made = 0
        for spk in speakers:
            sid = spk if num_speakers > 1 else None
            texts = [("pos", t) for t in rng.sample(phrases.POSITIVE_TEXTS, min(args.pos_per_speaker, len(phrases.POSITIVE_TEXTS)))]
            while len(texts) < args.pos_per_speaker:
                texts.append(("pos", rng.choice(phrases.POSITIVE_TEXTS)))
            if args.texts == "neg":
                texts = []
            texts += [("neg", t) for t in rng.sample(phrases.NEGATIVE_TEXTS, args.neg_per_speaker)]
            for n, (label, text) in enumerate(texts):
                path = os.path.join(args.out, label, f"piper_{name}_{spk}_{args.tag}{n}.wav")
                if os.path.exists(path):
                    continue
                syn = SynthesisConfig(speaker_id=sid, length_scale=rng.uniform(0.75, 1.35), noise_scale=rng.uniform(0.3, 1.0),
                                      noise_w_scale=rng.uniform(0.4, 1.2), normalize_audio=True)
                try:
                    chunks = [c.audio_int16_array.astype(np.float32) / 32768.0 for c in voice.synthesize(text, syn)]
                except Exception as e:  # noqa: BLE001
                    print("fail", name, spk, text, e)
                    continue
                if not chunks:
                    continue
                audio = np.concatenate(chunks).astype(np.float32)
                audio = to16k(audio, rate)
                pcm = np.clip(np.round(audio * 32767.0), -32768, 32767).astype(np.int16)
                sf.write(path, pcm, 16000, subtype="PCM_16")
                manifest.write(f"{os.path.relpath(path, args.out)}\t{label}\t{text}\t{name}\t{spk}\n")
                made += 1
        manifest.flush()
        total += made
        print(f"{name}: {len(speakers)} speakers, {made} clips ({time.time() - t0:.0f} s)")
    manifest.close()
    print(f"done: {total} clips in {time.time() - t0:.0f} s")


if __name__ == "__main__":
    main()
