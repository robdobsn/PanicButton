# The assistant service

The small web service behind the button's voice assist, so that the button needs **no Home Assistant** (and no
home automation at all) to listen, understand and answer. The firmware sends it one recording and gets back the
words heard, a command for the button if that is what they were, and a short reply, which it then fetches as speech.

It is one Python file (`handler.py`) that runs as an **AWS Lambda** behind a Function URL, or on **any machine** with
`local_server.py` (the same code; put it behind a reverse proxy or a Cloudflare tunnel for TLS). The firmware does not
know or care which: it has a URL and a device key.

```
device ── POST /assist (WAV, X-Device-Key) ──▶  Transcribe/Deepgram/Groq ─▶ grammar.py ─▶ (Bedrock) ──▶ {text, intent, reply}
device ── GET  /tts?text=...               ──▶  Polly ──▶ WAV
device ── POST /webhook {action, data}      ──▶  (a house without HA; logs it)
```

## The API

| Route | In | Out |
|-|-|-|
| `GET /health` | | `{"ok": true, "auth": <key valid>, "version", "model", "voice"}`. The device's "Check connection" |
| `POST /assist` | `audio/wav`, 16 kHz 16-bit mono PCM, up to 8 s. Headers `X-Device-Key`, `X-Assist-Lang` (en-GB), `X-Assist-Modes` (the device's sub-mode names, `random,panic,party,...`), `X-Assist-Mode` (the current one), `X-Assist-Volume` (its volume level now, 1-10) | `{"text": "party mode", "understood": true, "intent": {"kind": "mode", "mode": "party"}, "reply": "Party mode.", "speak": true, "ms": {...}}`. `intent` is `null` for anything that is not a command for the button; then `reply` is the model's answer, or `understood` is false and the device teases |
| `GET /tts?text=...&lang=en-GB` | `X-Device-Key` | a WAV, 16 kHz 16-bit mono, brought up to the loudness of the device's own spoken clips (Polly's is 8-12 dB quieter) |
| `POST /webhook` | `{"action": "party_on", "data": {}}` from the device's home steps when its webhook URL points here | `{"ok": true}`. Nothing is hooked up; this is where a house without HA would be driven from |

Every route but `/health` needs `X-Device-Key` to be one of `ASSIST_KEYS`. With no keys set, everything is refused.

**Moods** (`moods.py`): who answers. The device sends `X-Assist-Mood` (its `mood` setting) with `/assist` and `/tts`:
`butler` (the default: dry, unflappable, Polly `Arthur`), `teenager` (attitude; `Emma`), `waiter` (a grumpy one;
`Brian`), `excitable` (`Amy`, fast), `marvin` (the Paranoid Android; `Arthur`, slow), `random` (one of those per
request), or any free description ("a pirate"), which goes to the model as the manner and keeps the default voice.
The mood shapes the model's instructions and picks the voice and pace; the grammar turns "be a grumpy waiter",
"talk like a teenager", "act like marvin", "be yourself", "random mood" into a `mood` intent that the device stores,
answered with a greeting in the new voice. `/assist` returns the `mood` it used so the device asks `/tts` in the same
one when the setting is `random`. A mood is a manner, not a different brain: the answer is still the answer.

**Intents** (`grammar.py`, the firmware acts on them in `PanicButtonModes::voiceIntent`): `mode` (a sub-mode name or
`random`), `next`, `query` (the reply names the current mode), `party` (`on` true/false), `stop`, `dice` (`count` 1-6
or 0 for unchanged, `roll`), `volume` (`level` 1-10; `step` +n/-n when the device did not say its level; `query`: the reply
says the level). Volume: "louder", "a lot louder", "turn it down", "too loud", "volume seven", "set the volume to
8", "maximum volume", "what's the volume"; a house word ("turn the music up", "the kitchen speaker") leaves it to the
model. The rules: a mode word counts with a mode verb ("switch to party"), the word "mode" ("car
mode") or alone in a short utterance ("party"); house verbs ("turn", "play", "dim"...) never match, so "turn the party
lights on" goes to the model. `python test_grammar.py` runs the phrase table.

## Deploying to AWS

```
uv run --with "boto3[crt]" python deploy.py                 # first time: role + function + URL, a new device key, printed at the end
uv run --with "boto3[crt]" python deploy.py --key <key>     # or choose the key (several with commas)
uv run --with "boto3[crt]" python deploy.py                 # again: updates the code, keeps the key
uv run --with "boto3[crt]" python deploy.py --delete
```

Needs AWS credentials with IAM and Lambda rights: `aws login` from the AWS CLI v2 (the `[crt]` extra is for its
credential provider), or `aws configure`, or `AWS_ACCESS_KEY_ID` / `AWS_SECRET_ACCESS_KEY` in the environment. The
dependencies are packaged as Linux wheels with `uv pip` (or `pip` if there is no uv). Region: `--region`, default
`eu-west-2` (London); Transcribe, Polly and Bedrock must all exist there. Model: `--model`, default Claude Haiku 4.5
through the EU inference profile `eu.anthropic.claude-haiku-4-5-20251001-v1:0`; Haiku 5.5 (`eu.anthropic.claude-haiku-5-5`)
is cheaper per token but was "not available for this account" when tried (Bedrock refuses a bare model id for on-demand calls; `aws bedrock list-inference-profiles --region eu-west-2` shows what the account can use). If the
model can't be called, the button's own commands still work, free-form questions get the tease, and the reason is one
line in the log: `aws logs tail /aws/lambda/panicbutton-assist --since 30m`.

**Anthropic's use case form**, once per AWS account, or every model call fails with "Model use case details have not
been submitted". The new Bedrock console has no obvious place for it; the API takes the form as base64 JSON, with
`intendedUsers` `"0"` for internal users and `industryOption` a plain name such as `Technology` (PowerShell shown;
it takes up to 15 minutes to apply, and `get-use-case-for-model-access` shows what was sent):

```
$form = '{"companyName":"...","companyWebsite":"https://www....","intendedUsers":"0","industryOption":"Technology","otherIndustryOption":"","useCases":"..."}'
aws bedrock put-use-case-for-model-access --region eu-west-2 --form-data ([Convert]::ToBase64String([Text.Encoding]::UTF8.GetBytes($form)))
```

Voice: `--voice`, a Polly neural voice,
default `Arthur` (British English); `Amy` is the female one.

Wake name: `--wake-name Daisy` (`ASSIST_WAKE_NAME`) for a button whose wake word is "Daisy Panic", so that "Daisy, party
mode" is understood too. The function is called `panicbutton-assist`; set `ASSIST_FUNCTION` before running `deploy.py` to
update one with another name.

**Speech to text**: `--stt transcribe` (the default: Amazon Transcribe's synchronous `TranscribeAudio`, the whole
WAV in one request, with the device's mode names as inline vocabulary phrases), `--stt stream` (Transcribe's
streaming API, which is what it used before: it works through audio at the pace it was spoken, so a clip handed over
whole still took about its own length to come back), `--stt deepgram` (Deepgram Nova-3's pre-recorded API, the mode
names as key terms) or `--stt groq` (Groq's Whisper large v3 turbo). Deepgram and Groq each need an API key from their
site, given with `--deepgram-key` / `--groq-key` or the `DEEPGRAM_API_KEY` / `GROQ_API_KEY` environment variables, and
kept in the Lambda's environment like the device key. If the chosen one fails (no key, an error, a timeout) that
request falls back to Transcribe streaming and the reason is one log line; a `TranscribeAudio` refusal that won't
change (no permission, no such operation in the region) turns it off until the Lambda next starts. The package carries
its own boto3 because `TranscribeAudio` is newer than the one in the Lambda runtime may be. `sttBy` in each answer and
log line says which one answered. `/health` says which is in use, and `ms.stt` in every `/assist` answer is
the time it took: compare them with `test_assist.py ... --repeat 10` on the same WAVs (redeploy with another
`--stt` in between). Deepgram sends the audio to the
US unless `ASSIST_DEEPGRAM_HOST` names one of its other regions; Groq's is the US.

Cost at a few hundred requests a month: Transcribe about 2.4 cents per audio minute (Deepgram Nova-3 pre-recorded
about 0.43 cents), Polly neural 1.6 cents per thousand
characters, Bedrock Haiku a fraction of a cent per reply, Lambda and the URL inside the free tier. About a pound a month.

Try it from the PC: `python test_assist.py <url> --key <key> --wav party16.wav` (`--mood marvin` for a mood) (a 16 kHz mono WAV; make one with Piper
and `ffmpeg -ar 16000 -ac 1 -c:a pcm_s16le`). Then on the device's **Voice tab**: Assistant service URL and key, Save,
Check connection, and "Send a file" with a WAV uploaded to `/local` on the Sounds tab, or press the button in Voice
mode and speak.

## Running it yourself instead

```
python local_server.py --key <key>                 # real AWS calls, credentials from the usual places
python local_server.py --key <key> --mock          # no AWS: hears "party mode", speaks a beep; tests the firmware path
```

The device's URL is then `http://<host>:8787` on the LAN, or whatever TLS front you put on it. The device trusts the
ESP-IDF certificate bundle (the common CAs: Amazon, Let's Encrypt, DigiCert and the rest); a connection to a Lambda
URL costs it about 2.5 s of TLS handshake, which the service's response time comes on top of. The device keeps the
connection open between requests to the same host (HomeLink's `keepAliveMs`, 15 s), so the `/tts` fetch that follows
`/assist` skips the handshake: measured from the button, 2.4 s from the end of speech to the answer on a warm
connection, 6 s on a cold one, and 2 s more for the reply's speech (with Transcribe, and the device waiting 1 s of
quiet before it stopped listening; that is 700 ms now, the voice device's `silenceMs`). The device now also opens
the connection when the button is pressed (a GET of `/health` while the prompt plays and the owner speaks), so the
recording's POST finds it open and a cold Lambda has started by then; the Lambda has 1024 MB, which gives Python more
CPU. The device trims its recording to 300 ms either side of the speech (`trimMs`), and keeps the spoken replies to
the button's own commands ("Volume six.", "Party mode.") on the SD card in `/sd/ttscache` (`ttsCache`), keyed by mood, language
and text, so each is fetched once; delete that folder after changing a mood's voice.

## Privacy

The recording is one request's audio, sent after the owner pressed the button and heard the prompt (or, later, said the
wake word), and is used for that transcription only. Nothing is stored: the Lambda has no bucket and writes no files;
CloudWatch gets one log line per request with the text heard, the intent and the timings, and the owner of the AWS
account can see that. The device shows the words in red for the whole capture. A command for the button is acted on
from the text and never reaches the model.
