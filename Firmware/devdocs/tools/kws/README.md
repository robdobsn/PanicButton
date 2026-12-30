# The wake word: training on synthetic speech

The button's wake word detector (plan §6.6; `components/PanicButtonMic/WakeWord.cpp`, fed from the mic's capture task)
is a small keyword-spotting network trained here on synthetic speech, plus clips recorded through the button
itself, and exported as a `.kws` file that the firmware loads from `/local/wake/wake_word.kws`. The wake word is a
name and "Panic". **The model is not in this repository**: it is trained on the name of the person the button was made
for, so to use the wake word, set `NAME` in `phrases.py` and train your own. "The shipped model" below is the one on the
original button. A retrained word is a file upload, not a reflash. Nothing here is needed to build the
firmware; it is how the model file was made, how to make a better one, and how well it does.

## The pieces

| File | What it does |
|-|-|
| `phrases.py` | The texts: `NAME` (set it to yours, with the spellings and sound-alikes beside it); six spellings of the wake word so the synthesisers say it the ways people do, and 406 negatives: 133 near misses (the name, "panic", the name with "picnic", a similar name with "panic", "a mechanic"), the button's 40 commands and questions, 233 everyday sentences (the kitchen, the television, the radio, other assistants' wake words) |
| `gen_polly.py` | Amazon Polly: all 34 English voices, each engine they have (standard/neural/generative), SSML pace and pitch variations for the positives, 60 negatives per voice. 3432 clips (1392 positive), 55k characters (a couple of dollars). Needs `aws login` |
| `gen_piper.py` | Piper: 21 English voices from `rhasspy/piper-voices` on Hugging Face, including the multi-speaker ones (libritts_r has 904 speakers, vctk 109), with random pace and variability per clip. A few minutes on the PC per pass; `--tag <t> --texts neg` makes a second pass of negatives only (the shipped model's data: 12,244 Piper clips, 3718 of them positive) |
| `features.py` | The front end both sides implement: DC blocker, 32 ms frames every 16 ms, Hann, 512-point FFT, 40 mel bands, log, a 1.6 s window normalised to [-1, 0] (gain-free). The reference the C++ must match |
| `train.py` | Makes every example on the fly (clip placed in the window, speed, synthetic reverb, noise or other speech at a random SNR, the mic's few counts and DC offset, int16 rounding, feature jitter; half the synthetic examples through the measured speaker-room-mic path), trains the network, evaluates on held-out voices, measures false accepts per hour on continuous negative speech, exports `wake_word.kws` and test vectors |
| `record_device.py` | Plays clips at the button while the voice component records its microphone raw (`{"recordFile"}`), aligns the recording to what was played and cuts out each clip as the button heard it: the speaker, the room and the PDM mic in the way. `train.py --extra <out>` trains on them (weighted), `eval_device.py` scores a model on them |
| `device_eq.py` | From those paired recordings, the magnitude response of the speaker-room-mic path (one curve per chunk, so the spread is kept) and the mic's noise spectrum, saved as `<device>/eq.npz` for `train.py` to put on the synthetic clips |
| `eval_device.py` | The hit rate and false detections of a model on the device-recorded clips, through the Python streamer |
| `compare_trace.py` | Compares the C++ detector's score trace (host test or device) with the Python reference's |
| `model_report.txt` | The shipped model's training report (run 7, 2026-12-08), for comparison |

## Running it

```
cd Firmware/devdocs/tools/kws
# voices: download <name>.onnx and .onnx.json from huggingface.co/rhasspy/piper-voices into a folder
uv run --with piper-tts --with soundfile --with numpy --with scipy python gen_piper.py <voices> <data> --speakers-per-voice 200
uv run --with piper-tts --with soundfile --with numpy --with scipy python gen_piper.py <voices> <data> --speakers-per-voice 200 --tag b --texts neg --seed 2   # a second pass of negatives only
uv run --with "boto3[crt]" --with soundfile --with numpy python gen_polly.py <data>

# the button's own hearing (the button on the Wi-Fi, the PC speaker near it, wake detection off meanwhile)
uv run --with numpy --with scipy --with soundfile python record_device.py <data> <device> --host <button> --chunks 60
uv run --with numpy --with scipy --with soundfile python record_device.py <data> <device> --host <button> --chunks 40 --held-out-only
uv run --with numpy --with scipy --with soundfile python device_eq.py <device>

# the shipped model's settings (the defaults are the earlier, slower layout)
uv run --with torch --with numpy --with scipy --with soundfile python -u train.py <data> <out> --epochs 30 --workers 24 \
    --strides 2,1,2,1,1 --stride 12 --smooth 2 --extra <device> \
    --bg ../../../systypes/PanicButton/SDCard,<device>/noise
```

`<out>/report.txt` has the numbers; `<out>/wake_word.kws` is the model (about 34 KB for the default widths
16,24,32,32,48,48: 8281 weights). Then try it on the button, and when it is better copy it over
`systypes/PanicButton/FSImage/wake/wake_word.kws` (and the report over `model_report.txt`) so the next build carries it:

```
python ../upload_file.py <out>/wake_word.kws local/wake/wake_word.kws --host <button>
curl "http://<button>/api/devman/cmdjson?body={\"device\":\"mic\",\"wakeReload\":1}"
```

A live test: with the button in a mode that does not act on the word (the dice sub-mode, `modes/select?mode=dice`),
play a WAV of held-out voices at it from the PC speaker and read the mic's `wake` count (in `modes/status`) before and
after; the same with a few minutes of continuous speech for the false wakes. The `wakeTest` command below gives the
exact scores for a file instead, without the speaker and the room.

On Windows: never edit `train.py` while a run is live (the DataLoader workers re-import it on spawn), and run
with `python -u` so the log appears as it goes.

## Checking the device's arithmetic

The C++ runs the same numbers as Python to about 1e-6 on the score. Host check (any g++, e.g. the Docker build
image): compile `components/PanicButtonMic/test/WakeWordTest.cpp` with `WakeWord.cpp`, run it on `<out>/vec_pos.wav`
(`WakeWordTest <model.kws> <file.wav> [sensitivity]`) and compare with `<out>/vec_pos.json` using `compare_trace.py`.
On the device: upload the WAV, then `{"device":"mic","wakeTest":"/local/vec_pos.wav"}` through `devman/cmdjson`; the
scores appear at `http://<button>/files/local/wake_test.json` (and in the mic's debug JSON) with the inference time
per window.

## The real microphone

The synthetic data alone gave a model that scored 0.99 on clean clips and 0.3-0.4 on the same words heard through
the button (2026-12-07: speech reaches the mic at 5-40 counts RMS over a 1-3 count floor, with the PDM mic's own
colouring). Three things closed the gap:

- `record_device.py` records the training clips through the button itself (about 12 s per chunk of three clips,
  a hundred clips in 20 minutes; 810 clips for the shipped model, 310 of them positive) and `train.py --extra`
  trains on them alongside the synthetic data, each device clip listed six times (negatives nine), with the
  button's room noise (`<device>/noise`, cut from the recordings' lead-ins) among the backgrounds. The device clips
  of held-out voices validate rather than train; `eval_device.py --held-out-only` scores a model on them.
- `device_eq.py` measures the path from those pairs. It is brutal: a 17 dB notch at 1 kHz and 20 dB down above
  4 kHz, as much the PC speaker as the mic. `train.py` puts one of the measured curves (at a random partial strength)
  and the measured noise floor on half of the synthetic examples, at the button's own levels, so every synthetic
  negative is also heard the way the button hears it. Without this (run 4) the model learned "device audio = the
  word" and woke on anything played at the button.
- More and harder negatives: the second Piper pass, the near misses listed three times among the negatives
  (`train.py` finds them from the generators' manifests), a batch mix of 30 % positives, 14 % partial words, 44 %
  negatives and 12 % noise, and a loss that weighs a false accept more than a miss (`pos_weight` 0.75).

## The model

Input 100 frames x 40 mel. Conv 3x3 stride 2 (16), then depthwise-separable blocks 16→24 /2, 24→32, 32→32 /2,
32→48, 48→48 (`--strides 2,1,2,1,1`), global average pool, one logit. About 0.9 M multiply-adds per inference,
run every 12 frames (192 ms, `--stride 12`); the ESP32-S3 does one in 80 ms (160 ms when the other core-1 tasks
are busy) on its own low-priority task, so the mic task never waits (its load is 7 %). The first layout (channel-major
activations in PSRAM, every 8 frames, the default strides) took 450 ms: the pointwise layers streamed megabytes per
inference. The detection rule: the mean of the last 2 scores (`--smooth 2`) at or above the threshold (0.85 in the
file), then 2 s of refractory. The device's sensitivity setting (0-100) moves the threshold: 50 is the file's, 100 is
0.5, 0 is 0.98, linear between.

Held-out voices (never trained on): Polly Amy, Matthew, Olivia, Niamh, Kajal; Piper alba, joe,
northern_english_male; every libritts speaker whose id ends in 0.

## Results (the shipped model, run 7, 2026-12-08)

On the held-out voices' windows: accuracy 0.946; at the threshold 0.85, 25 % of whole words missed and 0.9 % of
negative windows accepted; on continuous negative speech dense with near misses, 75 false accepts an hour in the
streamer with a 77 % hit rate (`model_report.txt`). Live, the PC speaker playing at the button, the default sensitivity:

| Test | Result |
|-|-|
| Ten wake words from held-out voices | 8 detected |
| Four minutes of everyday speech | 1 false wake |
| Four minutes of near misses (the name with "Pan", "Pat" or "'s bike", a similar name with "panic") | 7 false wakes (6 at sensitivity 30, still 8 of 10 words) |
| Inference | 80 ms on its own task, 160 ms with the radio busy; a score every 192 ms |

The near misses are the open problem: the model scores them 0.99, so the sensitivity cannot separate them and only
more of that kind of negative will. Eight runs were made; run 8 (more of everything) was worse live (8 words, 2
everyday and 13 near-miss false wakes), so run 7 shipped. Everything above went through one PC speaker, whose
response is in the measured path; the owner's own voice from across the room and an hour of real television are
the tests that count (plan P10).
