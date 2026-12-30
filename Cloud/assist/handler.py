"""The Lucy Panic Button's assistant service: one Lambda (or any server through local_server.py).

Routes (a Lambda Function URL event, or the same shape from local_server.py):
  GET  /health                 {"ok": true, "auth": <the key was valid>}      - the device's "Check connection"
  POST /assist   (audio/wav)   {"text", "understood", "intent", "reply", "speak", "mood"}
  GET  /tts?text=...&lang=..   a WAV (16 kHz, 16-bit, mono) of the text spoken, in the mood's voice
  POST /webhook  (json)        {"ok": true}: a home action from the device ({"action": "party_on", "data": {}}); a
                               place to hook up a house without Home Assistant. Logs it and does nothing else.

Auth: every route but /health needs X-Device-Key to be one of ASSIST_KEYS (comma separated). With no keys set the
service refuses everything (503), so a deploy can't be left open by mistake.

What /assist does: Amazon Transcribe (TranscribeAudio, or its streaming API), or Deepgram or Groq (ASSIST_STT), for the text; the mode grammar (grammar.py) for the button's own
commands, answered without any model; otherwise a one-sentence reply from Bedrock (ASSIST_MODEL). The device then
asks /tts for the reply, which Amazon Polly speaks. The audio is used for the one request and nothing is stored.

Moods (moods.py): the device sends X-Assist-Mood (its `mood` setting: a name such as teenager, waiter, excitable,
marvin, the default butler, "random", or any free description); it shapes the model's manner and picks the Polly
voice and pace. The grammar understands "be a grumpy waiter" and the like as a mood intent, which the device stores.
/assist answers with the mood it used ("mood"), which the device sends back on /tts so a random pick keeps its voice.

Environment: ASSIST_KEYS, ASSIST_MODEL, ASSIST_VOICE (Polly voice, default Arthur), ASSIST_POLLY_ENGINE (neural),
ASSIST_LANG (en-GB), ASSIST_STT (transcribe, stream, deepgram or groq; with DEEPGRAM_API_KEY or GROQ_API_KEY, and
ASSIST_DEEPGRAM_HOST / ASSIST_DEEPGRAM_MODEL / ASSIST_GROQ_MODEL to change those), ASSIST_PERSONA (extra lines for the model's instructions, every mood), ASSIST_VOICE (the voice
for the default mood, Arthur), AWS_REGION (set by Lambda).
"""
import asyncio
import array
import base64
import http.client
import json
import math
import os
import re
import secrets
import struct
import time
import urllib.parse

import grammar
import moods

VERSION = "2026-12-07"
KEYS = {k.strip() for k in os.environ.get("ASSIST_KEYS", "").split(",") if k.strip()}
REGION = os.environ.get("AWS_REGION") or os.environ.get("AWS_DEFAULT_REGION") or "eu-west-2"
# Claude Haiku 4.5 through Bedrock's EU cross-region inference profile: the bare model id is refused for on-demand
# calls ("retry with an inference profile"); the eu. profile keeps the request inside EU regions. Haiku 5.5
# (eu.anthropic.claude-haiku-5-5, cheaper) is "not available for this account" on Rob's account as of 2026-12-05
MODEL = os.environ.get("ASSIST_MODEL", "eu.anthropic.claude-haiku-4-5-20251001-v1:0")
VOICE = os.environ.get("ASSIST_VOICE", "Arthur")
POLLY_ENGINE = os.environ.get("ASSIST_POLLY_ENGINE", "neural")
LANG = os.environ.get("ASSIST_LANG", "en-GB")
# Speech to text: "transcribe" (the default: Amazon Transcribe's synchronous TranscribeAudio), "stream" (Transcribe's
# streaming API, which the others fall back to), or Deepgram or Groq (each needs an API key)
STT = os.environ.get("ASSIST_STT", "transcribe").strip().lower()
DEEPGRAM_KEY = os.environ.get("DEEPGRAM_API_KEY", "")
DEEPGRAM_HOST = os.environ.get("ASSIST_DEEPGRAM_HOST", "api.deepgram.com")
DEEPGRAM_MODEL = os.environ.get("ASSIST_DEEPGRAM_MODEL", "nova-3")
GROQ_KEY = os.environ.get("GROQ_API_KEY", "")
GROQ_MODEL = os.environ.get("ASSIST_GROQ_MODEL", "whisper-large-v3-turbo")
MAX_AUDIO_BYTES = 16000 * 2 * 12            # 12 s of 16 kHz 16-bit mono: the device never sends more than 8 s
MAX_TTS_CHARS = 600
TTS_RMS = 32768 * 10 ** (-15.6 / 20)        # the spoken reply's level: the device's own clips' (see normalise)
# Words the button's own commands use, sent to speech to text (with the mode names) as words to listen for: heard
# through the button's mic, "volume" came back as "pain" and "mode" as "mood" without them
HINT_WORDS = ["volume", "louder", "quieter", "mode", "next mode", "what mode", "dice", "roll"]

SYSTEM_PROMPT = (
    "You are the voice of a big red panic button that lives on someone's desk. It plays sound clips, throws a party, "
    "rolls dice and answers questions. Reply in one short spoken sentence of fifteen words at most: plain words, "
    "no lists, no emoji, no markdown, no stage directions or actions in asterisks (the words are read aloud by a "
    "speech synthesiser, so only what is said). Answer general knowledge "
    "questions straight, without caveats about what you are. You cannot control anything in the house, set timers, "
    "or fetch live information such as news, weather or prices; only when asked for one of those, say so in a few "
    "words rather than pretending. If you don't know, say you don't know." + (" " + os.environ["ASSIST_PERSONA"] if os.environ.get("ASSIST_PERSONA") else "")
)

_clients = {}
_conns = {}
_sync_off = ""          # why TranscribeAudio is off on this instance ("" while it is on)
stt_used = ""           # the speech to text service that answered the last clip


def _client(name):
    if name not in _clients:
        import boto3
        _clients[name] = boto3.client(name, region_name=REGION)
    return _clients[name]


# In a Lambda the clients are made while it starts (the init phase), not inside the first request
if os.environ.get("AWS_LAMBDA_FUNCTION_NAME"):
    for _name in ("transcribe", "bedrock-runtime", "polly"):
        try:
            _client(_name)
        except Exception as _e:     # noqa: BLE001 - the request that needs it will say why
            print(f"init: no {_name} client: {_e!r}")


# --------------------------------------------------------------------------------------------------------------------
# The AWS pieces. Module-level names so a test (or local_server.py --mock) can swap them.
def transcribe_fn(pcm, rate, lang, hints=None):
    """The words in the clip, from ASSIST_STT's service; Transcribe streaming if that one fails. hints: words to
    listen for (the device's mode names), for a service that takes them. stt_used says which one answered."""
    global stt_used
    fn = {"transcribe": _transcribe_audio, "deepgram": _deepgram, "groq": _groq}.get(STT)
    if fn:
        try:
            text = fn(pcm, rate, lang, hints)
            stt_used = STT
            return text
        except Exception as e:      # noqa: BLE001 - any failure falls back to Transcribe streaming
            print(f"{STT} failed, using Transcribe streaming: {e!r}")
    stt_used = "stream"
    return _transcribe_stream(pcm, rate, lang)


def _transcribe_audio(pcm, rate, lang, hints):
    """Amazon Transcribe's synchronous API (TranscribeAudio): the WAV in one request, the transcript in the answer;
    the hints go in as inline vocabulary phrases. The streaming API works through audio at the pace it was spoken,
    so a clip handed over whole still took its own length to come back. A refusal that will not change (no such
    operation, no permission) turns it off for the life of this instance."""
    global _sync_off
    if _sync_off:
        raise RuntimeError(f"TranscribeAudio off on this instance: {_sync_off}")
    client = _client("transcribe")
    if not hasattr(client, "transcribe_audio"):
        _sync_off = "this boto3 has no TranscribeAudio"
        raise RuntimeError(_sync_off)
    least = rate * 2 * 6 // 10          # it takes 0.5 s at the least: a shorter clip is padded with quiet
    if len(pcm) < least:
        pcm += b"\0" * (least - len(pcm))
    base = lang.split("-")[0]           # a base language ("en"); the dialect is its business
    kw = {"Media": {"MediaBytes": wav_bytes(pcm, rate)}, "Language": base}
    if hints:
        kw["VocabularySettings"] = [{"Language": base, "Phrases": [{"Text": h} for h in hints[:100]]}]
    try:
        resp = client.transcribe_audio(**kw)
    except Exception as e:
        code = getattr(e, "response", {}).get("Error", {}).get("Code", "")
        if code in ("AccessDeniedException", "UnknownOperationException", "UnrecognizedClientException"):
            _sync_off = code
        raise
    return (resp.get("TranscriptResponse", {}).get("Results", {}).get("Transcript") or "").strip()


def _https(host, method, path, body, headers):
    """One request on an HTTPS connection kept open between calls (a warm Lambda skips the TLS handshake):
    (status, body). A connection the far end has closed is reopened once."""
    for attempt in (0, 1):
        conn = _conns.get(host)
        if conn is None:
            conn = _conns[host] = http.client.HTTPSConnection(host, timeout=10)
        try:
            conn.request(method, path, body=body, headers=headers)
            resp = conn.getresponse()
            return resp.status, resp.read()
        except (http.client.HTTPException, OSError):
            conn.close()
            _conns.pop(host, None)
            if attempt:
                raise


def _deepgram(pcm, rate, lang, hints):
    """Deepgram's pre-recorded API (Nova-3): the WAV in, the transcript out; the hints go in as key terms."""
    if not DEEPGRAM_KEY:
        raise RuntimeError("no DEEPGRAM_API_KEY")
    q = [("model", DEEPGRAM_MODEL), ("language", lang), ("smart_format", "true")] + [("keyterm", h) for h in hints or []]
    status, body = _https(DEEPGRAM_HOST, "POST", "/v1/listen?" + urllib.parse.urlencode(q), wav_bytes(pcm, rate),
                          {"Authorization": "Token " + DEEPGRAM_KEY, "Content-Type": "audio/wav"})
    if status != 200:
        raise RuntimeError(f"deepgram {status}: {body[:200]!r}")
    alts = json.loads(body)["results"]["channels"][0]["alternatives"]
    return alts[0]["transcript"].strip() if alts else ""


def _groq(pcm, rate, lang, hints):
    """Groq's Whisper (OpenAI-style transcriptions endpoint): the WAV in a multipart form, the text out."""
    if not GROQ_KEY:
        raise RuntimeError("no GROQ_API_KEY")
    boundary = "lucypanic" + secrets.token_hex(8)
    fields = {"model": GROQ_MODEL, "language": lang.split("-")[0], "response_format": "json", "temperature": "0"}
    parts = [f'--{boundary}\r\nContent-Disposition: form-data; name="{k}"\r\n\r\n{v}\r\n'.encode() for k, v in fields.items()]
    parts.append(f'--{boundary}\r\nContent-Disposition: form-data; name="file"; filename="clip.wav"\r\n'
                 f'Content-Type: audio/wav\r\n\r\n'.encode() + wav_bytes(pcm, rate) + f"\r\n--{boundary}--\r\n".encode())
    status, body = _https("api.groq.com", "POST", "/openai/v1/audio/transcriptions", b"".join(parts),
                          {"Authorization": "Bearer " + GROQ_KEY, "Content-Type": f"multipart/form-data; boundary={boundary}"})
    if status != 200:
        raise RuntimeError(f"groq {status}: {body[:200]!r}")
    return json.loads(body).get("text", "").strip()


def _transcribe_stream(pcm, rate, lang):
    """Amazon Transcribe streaming: the whole clip in, the final transcript out."""
    from amazon_transcribe.client import TranscribeStreamingClient
    from amazon_transcribe.handlers import TranscriptResultStreamHandler

    async def run():
        client = TranscribeStreamingClient(region=REGION)
        stream = await client.start_stream_transcription(language_code=lang, media_sample_rate_hz=rate, media_encoding="pcm")

        async def send():
            for i in range(0, len(pcm), 8000):
                await stream.input_stream.send_audio_event(audio_chunk=pcm[i:i + 8000])
            await stream.input_stream.end_stream()

        class Collect(TranscriptResultStreamHandler):
            def __init__(self, s):
                super().__init__(s)
                self.parts = []

            async def handle_transcript_event(self, ev):
                for r in ev.transcript.results:
                    if not r.is_partial and r.alternatives:
                        self.parts.append(r.alternatives[0].transcript)

        handler = Collect(stream.output_stream)
        await asyncio.gather(send(), handler.handle_events())
        return " ".join(handler.parts).strip()

    return asyncio.run(run())


def think_fn(text, lang, mood=None):
    """One short reply from the model, or None when it can't be had."""
    name, m = moods.resolve(mood)
    # A mood other than the butler's leads the instructions, so it is not lost behind the house rules
    system = (SYSTEM_PROMPT + " " + m["prompt"]) if name == moods.DEFAULT else (m["prompt"] + " " + SYSTEM_PROMPT + " Stay in that manner in every reply.")
    try:
        resp = _client("bedrock-runtime").converse(
            modelId=MODEL,
            system=[{"text": system}],
            messages=[{"role": "user", "content": [{"text": text}]}],
            inferenceConfig={"maxTokens": 80, "temperature": 0.7},
        )
        parts = resp.get("output", {}).get("message", {}).get("content", [])
        reply = " ".join(p.get("text", "") for p in parts).strip()
        # Stage directions ("*sighs heavily*") would be read out; the model is told not to, this is the safety net
        reply = re.sub(r"\*[^*\n]{0,60}\*", "", reply).replace("*", "")
        reply = re.sub(r"\s{2,}", " ", reply).strip(" ,;-—")
        return reply or None
    except Exception as e:      # noqa: BLE001 - any failure means "no reply", which the device teases about
        print(f"think failed: {e!r}")
        return None


def tts_fn(text, lang, mood=None):
    """Amazon Polly: 16 kHz 16-bit mono PCM of the text, in the mood's voice and pace."""
    name, m = moods.resolve(mood)
    voice = VOICE if name == moods.DEFAULT else m["voice"]
    kw = {"VoiceId": voice, "Engine": POLLY_ENGINE, "OutputFormat": "pcm", "SampleRate": "16000", "LanguageCode": lang}
    text = text[:MAX_TTS_CHARS]
    if m.get("rate"):
        esc = text.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")
        kw.update(Text='<speak><prosody rate="%s">%s</prosody></speak>' % (m["rate"], esc), TextType="ssml")
    else:
        kw.update(Text=text)
    resp = _client("polly").synthesize_speech(**kw)
    return normalise(resp["AudioStream"].read())


def normalise(pcm):
    """16-bit PCM brought to the level of the device's own spoken clips (wish, tease...: loudness-normalised to
    -16 LUFS by clips.py, about -15.6 dBFS RMS over the speech), which Polly's raw output is 8-12 dB below. The RMS is
    over 20 ms blocks within 20 dB of the loudest (the pauses don't count); the gain is at most x4, and a soft limiter
    above -3 dBFS keeps the peaks under -1.5 dBFS."""
    a = array.array("h")
    a.frombytes(pcm[:len(pcm) // 2 * 2])
    n = 320
    blocks = [math.sqrt(sum(x * x for x in a[i:i + n]) / n) for i in range(0, len(a) - n + 1, n)]
    top = max(blocks, default=0)
    if top < 1:
        return pcm
    loud = [b for b in blocks if b > top / 10]
    rms = math.sqrt(sum(b * b for b in loud) / len(loud))
    gain = min(TTS_RMS / rms, 4.0)
    if gain <= 1.05:
        return pcm
    knee, ceil = 0.7 * 32767, 0.84 * 32767
    span = ceil - knee
    for i, x in enumerate(a):
        y = x * gain
        if abs(y) > knee:
            y = math.copysign(knee + span * math.tanh((abs(y) - knee) / span), y)
        a[i] = int(y)
    return a.tobytes()


# --------------------------------------------------------------------------------------------------------------------
def parse_wav(data):
    """(sample rate, PCM bytes) of a 16-bit mono PCM WAV; ValueError otherwise."""
    if len(data) < 44 or data[:4] != b"RIFF" or data[8:12] != b"WAVE":
        raise ValueError("not a WAV file")
    pos = 12
    rate = None
    pcm = None
    while pos + 8 <= len(data):
        cid = data[pos:pos + 4]
        clen = struct.unpack("<I", data[pos + 4:pos + 8])[0]
        body = data[pos + 8:pos + 8 + clen]
        if cid == b"fmt ":
            fmt, channels, rate, _, _, bits = struct.unpack("<HHIIHH", body[:16])
            if fmt != 1 or channels != 1 or bits != 16:
                raise ValueError(f"need 16-bit mono PCM (format {fmt}, {channels} ch, {bits} bits)")
        elif cid == b"data":
            pcm = body if clen else data[pos + 8:]          # a streamed WAV may say 0 for the length
            break
        pos += 8 + clen + (clen & 1)
    if rate is None or pcm is None:
        raise ValueError("WAV without fmt or data")
    if rate not in (8000, 16000):
        raise ValueError(f"sample rate {rate} (need 8000 or 16000)")
    return rate, pcm[:MAX_AUDIO_BYTES]


def wav_bytes(pcm, rate=16000):
    hdr = b"RIFF" + struct.pack("<I", 36 + len(pcm)) + b"WAVEfmt " + struct.pack("<IHHIIHH", 16, 1, 1, rate, rate * 2, 2, 16)
    return hdr + b"data" + struct.pack("<I", len(pcm)) + pcm


def _json(status, obj, extra_headers=None):
    headers = {"Content-Type": "application/json"}
    headers.update(extra_headers or {})
    return {"statusCode": status, "headers": headers, "body": json.dumps(obj)}


def _body_bytes(event):
    body = event.get("body") or ""
    if isinstance(body, bytes):
        return body
    if event.get("isBase64Encoded"):
        return base64.b64decode(body)
    return body.encode("utf-8")


def assist(wav, modes, current, lang, mood=None, volume=None):
    """The whole of /assist as plain Python: the response object's fields."""
    mood, _ = moods.resolve(mood)                 # "random" becomes one mood for this request
    t0 = time.time()
    rate, pcm = parse_wav(wav)
    hints = list(dict.fromkeys(modes + [m + " mode" for m in modes] + HINT_WORDS))     # "party mode" was heard as "auntie mode"
    text = transcribe_fn(pcm, rate, lang, hints) if pcm else ""
    t1 = time.time()
    out = {"text": text, "sttBy": stt_used if pcm else "", "understood": False, "intent": None, "reply": "", "speak": False, "mood": mood,
           "ms": {"stt": int((t1 - t0) * 1000), "think": 0}, "audioMs": int(len(pcm) / (rate * 2) * 1000)}
    if not text:
        return out
    intent = grammar.match(text, modes, current, volume)
    if intent:
        reply, speak = grammar.reply_for(intent, modes, current, volume)
        if intent.get("kind") == "mood":
            out["mood"], _ = moods.resolve(intent["mood"])      # the greeting is spoken in the new mood's voice
        out.update(understood=True, intent=intent, reply=reply, speak=speak)
        return out
    reply = think_fn(text, lang, mood)
    out["ms"]["think"] = int((time.time() - t1) * 1000)
    if reply:
        out.update(understood=True, reply=reply, speak=True)
    return out


def lambda_handler(event, context=None):
    path = (event.get("rawPath") or event.get("path") or "/").rstrip("/") or "/"
    method = (event.get("requestContext", {}).get("http", {}).get("method") or event.get("httpMethod") or "GET").upper()
    headers = {k.lower(): v for k, v in (event.get("headers") or {}).items()}
    query = event.get("queryStringParameters") or {}
    key_ok = bool(KEYS) and headers.get("x-device-key", "") in KEYS

    if path in ("/", "/health"):
        return _json(200, {"ok": True, "service": "lucypanic-assist", "version": VERSION, "auth": key_ok,
                           "keysConfigured": bool(KEYS), "region": REGION, "model": MODEL, "voice": VOICE, "stt": STT,
                           "moods": moods.NAMES})
    if not KEYS:
        return _json(503, {"error": "no device keys configured (ASSIST_KEYS)"})
    if not key_ok:
        return _json(401, {"error": "bad or missing X-Device-Key"})
    lang = headers.get("x-assist-lang") or query.get("lang") or LANG
    mood = headers.get("x-assist-mood") or query.get("mood") or moods.DEFAULT

    if path == "/assist" and method == "POST":
        modes = [m.strip() for m in headers.get("x-assist-modes", "").split(",") if m.strip()]
        current = headers.get("x-assist-mode", "") or None
        vol = headers.get("x-assist-volume", "")
        volume = max(1, min(10, int(vol))) if vol.strip().isdigit() else None
        try:
            out = assist(_body_bytes(event), modes, current, lang, mood, volume)
        except ValueError as e:
            return _json(400, {"error": str(e)})
        print(json.dumps({"heard": out["text"], "intent": out["intent"], "reply": out["reply"], "mood": out["mood"], "sttBy": out["sttBy"], "ms": out["ms"], "audioMs": out["audioMs"]}))
        return _json(200, out)

    if path == "/tts" and method == "GET":
        text = (query.get("text") or "").strip()
        if not text:
            return _json(400, {"error": "no text"})
        pcm = tts_fn(text, lang, mood)
        return {"statusCode": 200, "headers": {"Content-Type": "audio/wav", "Cache-Control": "no-store"},
                "isBase64Encoded": True, "body": base64.b64encode(wav_bytes(pcm)).decode("ascii")}

    if path == "/webhook" and method == "POST":
        try:
            req = json.loads(_body_bytes(event).decode("utf-8") or "{}")
        except ValueError:
            return _json(400, {"error": "not JSON"})
        print(json.dumps({"webhook": req}))
        # A house without Home Assistant would be driven from here (SmartThings, Hue, IFTTT...). Nothing yet.
        return _json(200, {"ok": True, "action": req.get("action"), "did": "nothing (no house hooked up)"})

    return _json(404, {"error": f"no route {method} {path}"})
