"""Exercise a running assistant service from the PC, as the device would (no dependencies beyond Python).

    python test_assist.py <url> --key <device key>                       GET /health
    python test_assist.py <url> --key <device key> --wav party16.wav     POST the WAV to /assist, then fetch the reply from /tts
    python test_assist.py <url> --key <device key> --wav party16.wav --repeat 10   the same 10 times: stt and round trip min/median/max
    python test_assist.py <url> --key <device key> --say "Hello there"   GET /tts only, saved as reply.wav

The WAV must be 16 kHz 16-bit mono PCM, as the device records. One way to make one: Piper on the PC, then
ffmpeg -i in.wav -ar 16000 -ac 1 -c:a pcm_s16le out.wav (the clips README has the Piper recipe).
"""
import argparse
import json
import sys
import time
import urllib.error
import urllib.parse
import urllib.request

MODES = "random,panic,party,fun,cars,voice,dice"


def call(url, key, method="GET", data=None, headers=None):
    req = urllib.request.Request(url, data=data, method=method, headers={"X-Device-Key": key, **(headers or {})})
    t0 = time.time()
    try:
        with urllib.request.urlopen(req, timeout=60) as r:
            return r.status, r.headers.get("Content-Type", ""), r.read(), time.time() - t0
    except urllib.error.HTTPError as e:
        return e.code, e.headers.get("Content-Type", ""), e.read(), time.time() - t0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("url")
    ap.add_argument("--key", required=True)
    ap.add_argument("--wav", help="a 16 kHz 16-bit mono WAV to send as the request")
    ap.add_argument("--say", help="text for /tts only")
    ap.add_argument("--mode", default="random", help="the device's current mode (X-Assist-Mode)")
    ap.add_argument("--mood", default="butler", help="the responder's mood (X-Assist-Mood): butler, teenager, waiter, excitable, marvin, random, or a description")
    ap.add_argument("--out", default="reply.wav")
    ap.add_argument("--repeat", type=int, default=1, help="send the WAV this many times and summarise the timings")
    args = ap.parse_args()
    base = args.url.rstrip("/")

    status, _, body, dt = call(base + "/health", args.key)
    print(f"health {status} in {dt:.2f}s: {body.decode()}")
    if status != 200:
        sys.exit(1)

    reply = args.say
    out = {}
    if args.wav:
        wav = open(args.wav, "rb").read()
        stt, total = [], []
        for _ in range(max(1, args.repeat)):
            status, _, body, dt = call(base + "/assist", args.key, "POST", wav,
                                       {"Content-Type": "audio/wav", "X-Assist-Lang": "en-GB", "X-Assist-Modes": MODES, "X-Assist-Mode": args.mode, "X-Assist-Mood": args.mood})
            print(f"assist {status} in {dt:.2f}s: {body.decode()}")
            if status != 200:
                sys.exit(1)
            out = json.loads(body)
            stt.append(out.get("ms", {}).get("stt", 0))
            total.append(int(dt * 1000))
        if len(stt) > 1:
            print(f"{len(stt)} requests: stt ms min {min(stt)} median {sorted(stt)[len(stt) // 2]} max {max(stt)}; "
                  f"round trip ms min {min(total)} median {sorted(total)[len(total) // 2]} max {max(total)}")
        reply = out.get("reply") if out.get("speak") else None
    if reply:
        status, ctype, body, dt = call(base + "/tts?" + urllib.parse.urlencode({"text": reply, "lang": "en-GB", "mood": out.get("mood") or args.mood}), args.key)
        print(f"tts {status} {ctype} {len(body)} bytes in {dt:.2f}s")
        if status == 200 and body[:4] == b"RIFF":
            open(args.out, "wb").write(body)
            print(f"saved {args.out} ({(len(body) - 44) / 32000:.1f} s of speech)")
        else:
            print(body[:200])


if __name__ == "__main__":
    main()
