"""Synthetic speech for the wake word model from Amazon Polly: every English voice, every engine it has, with
SSML pace and pitch variations for the positives, and a share of the negative phrases per voice.

    uv run --with "boto3[crt]" --with soundfile --with numpy python gen_polly.py <out dir> [--region eu-west-2] [--neg-per-voice 60]

Needs AWS credentials (`aws login`). Writes <out>/pos/polly_<voice>_<engine>_<n>.wav and <out>/neg/... as 16 kHz
16-bit mono WAV, and a manifest line per file in <out>/polly_manifest.tsv (path, label, text, voice, engine).
Costs: about 12k characters of positives and ~150k of negatives, a few dollars at the neural/generative rates.
Files that already exist are skipped, so a rerun only fills gaps.
"""
import argparse
import concurrent.futures as cf
import os
import random
import sys
import time

import numpy as np
import soundfile as sf

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import phrases  # noqa: E402

RATES = ["slow", "medium", "fast"]
PITCHES = ["low", "medium", "high"]


def ssml(text, rate=None, pitch=None):
    attrs = ""
    if rate and rate != "medium":
        attrs += f' rate="{rate}"'
    if pitch and pitch != "medium":
        attrs += f' pitch="{pitch}"'
    esc = text.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")
    body = f"<prosody{attrs}>{esc}</prosody>" if attrs else esc
    return f"<speak>{body}</speak>"


def jobs_for(voices, neg_per_voice, seed=1):
    rng = random.Random(seed)
    jobs = []
    for vid, engines in voices:
        for eng in engines:
            for ti, text in enumerate(phrases.POSITIVE_TEXTS):
                if eng == "standard":
                    for r in RATES:
                        for p in PITCHES:
                            jobs.append(("pos", vid, eng, f"{ti}_{r}_{p}", ssml(text, r, p), True, text))
                elif eng == "neural":
                    for r in RATES:
                        jobs.append(("pos", vid, eng, f"{ti}_{r}", ssml(text, r), True, text))
                else:
                    jobs.append(("pos", vid, eng, f"{ti}", text, False, text))
        # Negatives: a different random share of the phrases per voice, spread over its engines
        negs = rng.sample(phrases.NEGATIVE_TEXTS, min(neg_per_voice, len(phrases.NEGATIVE_TEXTS)))
        for ni, text in enumerate(negs):
            eng = engines[ni % len(engines)]
            jobs.append(("neg", vid, eng, f"{phrases.NEGATIVE_TEXTS.index(text)}", text, False, text))
    return jobs


def main():
    import boto3
    ap = argparse.ArgumentParser()
    ap.add_argument("out")
    ap.add_argument("--region", default="eu-west-2")
    ap.add_argument("--neg-per-voice", type=int, default=60)
    ap.add_argument("--workers", type=int, default=4)
    ap.add_argument("--dry", action="store_true")
    args = ap.parse_args()
    session = boto3.Session(region_name=args.region)
    polly = session.client("polly")
    voices = []
    for v in polly.describe_voices()["Voices"]:
        if v["LanguageCode"].startswith("en"):
            voices.append((v["Id"], [e for e in ("standard", "neural", "generative") if e in v["SupportedEngines"]]))
    voices.sort()
    jobs = jobs_for(voices, args.neg_per_voice)
    chars = sum(len(j[6]) for j in jobs)
    print(f"{len(voices)} voices, {len(jobs)} clips ({sum(1 for j in jobs if j[0] == 'pos')} positive), {chars} characters")
    if args.dry:
        return
    for sub in ("pos", "neg"):
        os.makedirs(os.path.join(args.out, sub), exist_ok=True)
    manifest = open(os.path.join(args.out, "polly_manifest.tsv"), "a", encoding="utf-8")

    def one(job):
        label, vid, eng, tag, body, is_ssml, text = job
        path = os.path.join(args.out, label, f"polly_{vid}_{eng}_{tag}.wav")
        if os.path.exists(path):
            return path, label, text, vid, eng, "skip"
        for attempt in range(5):
            try:
                kw = dict(VoiceId=vid, Engine=eng, OutputFormat="pcm", SampleRate="16000", Text=body,
                          TextType="ssml" if is_ssml else "text")
                resp = polly.synthesize_speech(**kw)
                pcm = np.frombuffer(resp["AudioStream"].read(), dtype="<i2")
                sf.write(path, pcm, 16000, subtype="PCM_16")
                return path, label, text, vid, eng, "ok"
            except Exception as e:  # noqa: BLE001
                msg = str(e)
                if "Throttling" in msg or "Rate" in msg or "429" in msg:
                    time.sleep(1.5 * (attempt + 1))
                    continue
                return path, label, text, vid, eng, "fail " + msg[:80]
        return path, label, text, vid, eng, "fail throttled"

    done = 0
    fails = 0
    t0 = time.time()
    with cf.ThreadPoolExecutor(max_workers=args.workers) as ex:
        for path, label, text, vid, eng, status in ex.map(one, jobs):
            done += 1
            if status.startswith("fail"):
                fails += 1
                print(status, vid, eng, text[:40])
            elif status == "ok":
                manifest.write(f"{os.path.relpath(path, args.out)}\t{label}\t{text}\t{vid}\t{eng}\n")
            if done % 200 == 0:
                print(f"{done}/{len(jobs)} ({time.time() - t0:.0f} s)")
                manifest.flush()
    manifest.close()
    print(f"done: {done} clips, {fails} failed, {time.time() - t0:.0f} s")


if __name__ == "__main__":
    main()
