"""The assistant service on any machine: the same handler as the Lambda behind a plain HTTP server.

    python local_server.py --key <device key> [--port 8787]              real AWS calls (credentials from the usual places)
    python local_server.py --key <device key> --mock [--mock-text "party mode"] [--mock-wav reply.wav]

--mock answers without AWS: every /assist "hears" --mock-text (default "party mode") and /tts returns --mock-wav
(any 16 kHz 16-bit mono WAV) or a short beep. That is enough to test the firmware's whole path from the device:
set the device's assistant URL to http://<this PC>:8787 and the key, then Ask (or send a file) on the Voice tab.

Plain HTTP: fine on a LAN or behind a reverse proxy that does TLS; the device accepts both.
"""
import argparse
import base64
import json
import math
import os
import struct
import sys
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlsplit


def beep_pcm(ms=400, hz=660, rate=16000):
    n = rate * ms // 1000
    return b"".join(struct.pack("<h", int(9000 * math.sin(2 * math.pi * hz * i / rate) * min(1, (n - i) / (rate * 0.05)))) for i in range(n))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, default=8787)
    ap.add_argument("--key", required=True, help="the device key (ASSIST_KEYS); several with commas")
    ap.add_argument("--mock", action="store_true", help="no AWS: canned text and a beep (or --mock-wav) for speech")
    ap.add_argument("--mock-text", default="party mode")
    ap.add_argument("--mock-wav", help="a 16 kHz 16-bit mono WAV to return from /tts in --mock")
    ap.add_argument("--stt", choices=("transcribe", "stream", "deepgram", "groq"),
                    help="speech to text service (ASSIST_STT); deepgram and groq read DEEPGRAM_API_KEY / GROQ_API_KEY from the environment")
    args = ap.parse_args()
    os.environ["ASSIST_KEYS"] = args.key
    if args.stt:
        os.environ["ASSIST_STT"] = args.stt
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import handler        # after the key is in the environment

    if args.mock:
        handler.transcribe_fn = lambda pcm, rate, lang, hints=None: args.mock_text
        handler.think_fn = lambda text, lang, mood=None: f"You said {text}. I'm only the mock."
        if args.mock_wav:
            wav = open(args.mock_wav, "rb").read()
            rate, pcm = handler.parse_wav(wav)
            handler.tts_fn = lambda text, lang, mood=None: pcm
        else:
            handler.tts_fn = lambda text, lang, mood=None: beep_pcm()

    class H(BaseHTTPRequestHandler):
        def _serve(self, method):
            u = urlsplit(self.path)
            length = int(self.headers.get("Content-Length") or 0)
            body = self.rfile.read(length) if length else b""
            event = {
                "rawPath": u.path,
                "requestContext": {"http": {"method": method}},
                "headers": {k: v for k, v in self.headers.items()},
                "queryStringParameters": {k: v[0] for k, v in parse_qs(u.query).items()},
                "body": base64.b64encode(body).decode("ascii"),
                "isBase64Encoded": True,
            }
            resp = handler.lambda_handler(event)
            data = resp.get("body", "")
            data = base64.b64decode(data) if resp.get("isBase64Encoded") else data.encode("utf-8")
            self.send_response(resp.get("statusCode", 200))
            for k, v in (resp.get("headers") or {}).items():
                self.send_header(k, v)
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)
            if u.path.startswith("/assist"):
                print(data.decode("utf-8", "replace"))

        def do_GET(self):
            self._serve("GET")

        def do_POST(self):
            self._serve("POST")

        def log_message(self, fmt, *a):
            print(f"{self.address_string()} {fmt % a}")

    print(f"assistant service on port {args.port} ({'MOCK: no AWS' if args.mock else 'AWS region ' + handler.REGION + ', speech to text ' + handler.STT})")
    ThreadingHTTPServer(("", args.port), H).serve_forever()


if __name__ == "__main__":
    main()
