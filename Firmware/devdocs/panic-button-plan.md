# Plan: the panic button (modes, power, voice assist and home automation)

**Status:** implemented in firmware on 2026-11-28 (phases P0-P5 written; see §12 for what is built and what is
untested). Decisions answered 2026-11-25 (§1). **Revised 2026-12-02** (§13): the modes become a tree of sub-modes
and variants chosen from a React web UI built by Raft's WebUI step (§4.2, §8), speech output gets a local-first
path (§6.5) and speech input gains an on-device wake word, **a name and "Panic"** (§6.6); phases P7-P10 in §10.
Decisions of the revision confirmed by Rob on 2026-12-02 (§13).

This plan turns the PanicButton board into a self-contained novelty button: one big button, a speaker, the words DON'T and PANIC lit from
behind, Wi-Fi, and a link to the home automation system at `https://home.example.com`. The device's hostname is
`panicbutton`.

**Sources:** the components in this project (`PanicButtonPower`, `PanicButtonLight`, `PanicButtonLEDs`, `PanicButtonSynth`, `PanicButtonMic`,
`MainSysMod`), RaftCore 1.69.0 / RaftSysMods 1.33.0 / RaftWebServer 1.20.0 as pinned by
`features.cmake`, and a check of `home.example.com` on 2026-11-24 (it redirects to a Cloudflare Access login, so
the server itself could not be identified from outside; this plan assumes Home Assistant, see §7).

## 0. The brief, restated

| Feature | Asked for |
|-|-|
| Power | On battery, stay awake for 30 minutes after the last activity, then switch off. A press of the power button switches it back on. Low battery also switches it off. |
| Button | Detect presses of the main button. What a press does depends on the mode: **random**, **voice assist**, **panic**, **party**. |
| Random | Each press does a random action: Rick Roll (play Rick Astley), "Dive! Dive! Dive!" submarine klaxon with the Don't Panic lights flashing, Dad's Army "Don't panic! Don't panic!" with the Don't Panic lights flashing, more to be decided. |
| Voice assist | Says "your wish is my command", listens for a request, then either does it (play a track on Spotify, turn the lights off, and so on, through the home automation) or says something like "nah, only teasing". |
| Panic | Cycles through the panic actions from the random list. |
| Party | Through the home automation: dim the lights in the current room, start an 80s rave track, turn on flashing lights if there are any. |
| Web page | Hosted on the device, reached over Wi-Fi, for the home automation set-up. Hostname `panicbutton`. |

## 1. Decisions (answered 2026-11-25)

1. **"The main button" is the plunger over IR3**, the thumb button, read by `PanicButtonLight` (`pressed` bit 2,
   `fallsWhenPressed`). The power button (GPIO8) stays the power button: short press switches on, long press
   switches off. **Confirmed.**
2. **The lights are 7 LEDs, not the 14 the board was designed with.** This board has only the side LED (not
   visible to the user), three LEDs under the **DON'T** panel (LED1, LED2 and LED12, to be checked) and three under
   the **PANIC** panel (LED5, LED6 and LED7, to be checked). The centre LED and the rest of the ring are not fitted.
   So there is no ring and no centre: all light feedback is the two words (§4.4). The chain is wired side LED,
   LED1, LED2, LED12, LED5, LED6, LED7, so each word is a contiguous run (§4.4.1).
3. **The home automation system is Home Assistant** (HA), reached on the LAN with a long-lived access token
   (`home.example.com` is behind Cloudflare Access, which a device can only pass with a service token; both routes
   are supported, LAN first, §7.2). **Confirmed.**
4. **Voice assist sends microphone audio off the device**, to HA's speech-to-text, for up to about 8 seconds after
   the prompt, with both words lit red the whole time. This is a deliberate exception to `PanicButtonMic`'s rule that no
   audio ever leaves the device (§6.3), confined to one component compiled in only for this build. **Accepted.**
5. **Sound clips of copyrighted recordings** (Rick Astley, Dad's Army) are fine on this one-off personal device.
   They must not go into a product build or a public repository; §5.4 keeps them out of git. **Accepted.**
6. **This is a separate build (SysType)** of the same project, `PanicButton`, next to a hardware test build. It shares every
   component and adds the mode engine, the home link and the voice component. The test build is not
   affected and its 10 / 20 minute auto-off stays. (Not asked; assumed.)

## 2. Architecture

```
          plunger (IR3)            power button              web page (panicbutton.local)      HA (LAN or Cloudflare)
               │                        │                      REST over Wi-Fi                     ▲   ▲
               ▼                        ▼                           │                              │   │
  PanicButtonLight ──pressed──►  PanicButtonModes (device "modes")  ◄─────────┘             HomeLink ────────┘   │
                            gestures → mode → action      ──── home/call ───────► (SysMod "HomeLink")  │
                            runs an action sequence                                                    │
                               │        │        │                                                     │
                      synth    │   leds │        │  voice                                              │
                     play clip │ pattern│        └────────► PanicButtonVoice ── stt / conversation / tts ───┘
                     notes     │        │                   (mic PDM capture for one request)
                               ▼        ▼
                        PanicButtonSynth   PanicButtonLEDs                   PanicButtonPower: 30 min idle-off on battery,
                        (+ clips)                                  low battery off, activity from all of the above
```

New pieces (each a Raft device or SysMod, so the dashboard, scripts and the web page all see the same values and
actions):

| Piece | Kind | Does |
|-|-|-|
| `PanicButtonModes` (`modes`) | static device | Button gestures from the light device's `pressed` bit; the current mode; the list of actions; runs one action at a time as a sequence of steps (clip, notes, LED pattern, HA call, wait). Publishes `mode`, `action`, `busy`, `presses`. Actions: `mode`, `nextMode`, `press` (as if pressed), `run` (an action by name), `stop`. |
| Clips in `PanicButtonSynth` | extension | `play` (clip by name), `stopClip`; WAV files from the file system through ESP32Synth's existing stream path, plus IMA ADPCM so the clips fit (§5.4). |
| `HomeLink` | SysMod | One HTTPS client to HA on its own task; settings (URL, token, Cloudflare token, room, script names) in NVS; `home/...` REST for the web page; named value `online`. Calls HA *scripts* by name, so what "party" does is decided in HA (§7). |
| `PanicButtonVoice` (`voice`) | static device | The voice-assist request: prompt, capture, STT, conversation, TTS, reply; LED feedback; a hard cap on capture time (§6). |
| Web page | files in `FSImage` | Set-up and test page served by RaftWebServer from LittleFS (§8). |
| `PanicButton` SysType | config | Hostname, Wi-Fi, 30 minute idle-off, the modes and actions, HA script names (§9). |

**Why a C++ mode engine rather than MicroPython scripts:** the on-device MicroPython has no networking
(`MICROPY_PY_NETWORK` is 0) and runs one script at a time with a start-up cost, and the button must respond at once
every time. The actions themselves are *data* (JSON sequences in the file system, §4.3), so adding an action needs
no firmware change. A sequence step can still run a MicroPython script for anything too elaborate for the sequencer.

## 3. Power

`PanicButtonPower` already does most of this (already built). Changes:

- **30 minutes on battery.** `idleOffS` 1800 and `idleOffConnS` 1800 in the PanicButton SysType (the BLE-connected
  figure too, so a phone left connected doesn't change the behaviour). On USB the board stays on, as now.
- **"Activity" gains the plunger, the mode engine and the home link.** `checkActivity()` reads the light device's
  `pressed` named value as it reads the strip's `loc`; `PanicButtonModes` and `HomeLink` count as activity whenever they
  run something (the synth sounding and REST traffic already count). A voice request counts for its whole duration.
- **Low battery switches off.** The existing states do this: at `lowBattPct` (15 %) the volume is capped and the side
  LED shows it; at `critBattPct` (5 %) the board switches off after `criticalOffS`. For this device set
  `criticalOffS` 60 and, on entering critical, run a `battery` action (a short "I need charging" clip or jingle, both
  words red) before the shutdown so the owner knows why it went quiet. On entering low battery once per power cycle, a
  quieter hint. Both are ordinary actions in the sequence files, triggered by `PanicButtonModes` from the power device's
  `state`.
- **Power button press switches back on.** This is hardware: the button enables the regulator and the bootloader
  hook latches `POWER_EN`. Nothing to do except keep the bootloader hook in the PanicButton build. While on, a short
  press of the power button does nothing (a long press switches off, as now). A 2 second press gives LED feedback
  (`pressPct` already exists for this; wire it to the words: DON'T, then PANIC, then both, as the press goes on).
- **Battery life for 30 minutes of Wi-Fi.** Wi-Fi station mode with modem sleep is typically 30-60 mA average on the
  ESP32-S3 plus the board's 20-30 mA; worst case about 100 mA, so 30 minutes idle costs about 50 mAh. Check the
  cell's capacity (not recorded in the project) and measure once: with a 500 mAh cell a full
  charge gives several hours of idle plus the clips. Light sleep is not needed.
- **Wi-Fi off while idle?** Not at first. The web page and HA both need the device reachable while it is on, and
  30 minutes is the owner's choice of trade-off. If battery life disappoints, drop Wi-Fi after 5 idle minutes and
  reconnect on the first press (connection takes 1-3 s, which the first action's prompt can cover).

## 4. Button detection and the mode engine (`PanicButtonModes`)

### 4.1 Reading the plunger

- Source: `light.pressed` bit 2 (IR3, inverted response, 90 % emitter duty;
  2026-11-20). The light device publishes at 50 Hz and the analog scan runs every 20 ms, so a press is seen within
  about 40 ms.
- **Reliability work before anything else:**
  - **Per-channel press thresholds.** `pressThresh` / `releaseThresh` are shared by the three sensors. IR3 after
    `lockRange` reads 100 fully pressed but an eccentric press reads lower (520-1280 mV against 2500-2600 mV up), so
    the threshold should be set from IR3's own span: about 45 press / 30 release. Add `pressThresh` and
    `releaseThresh` arrays (one per channel) to `PanicButtonLight`, keeping the scalar form.
  - **Factory calibration of IR3** in the PanicButton set-up: `autoRange`, press the button fully a few times,
    `lockRange`. Saved in NVS already. The web page gets a "calibrate button" control that does this (§8).
  - **Daylight.** The reflected reading is lit minus dark, so steady ambient light cancels, but the receiver can
    saturate in direct sun (dark reading near the ADC ceiling). Report `amb0` on the web page; if it is a problem,
    lower the emitter duty when `amb0` is high.
  - **Stuck press.** If `pressed` stays set for more than 10 s, treat it as not pressed until it clears (the
    plunger has been left down, or the baseline has drifted) and log it.
- **Gestures** (in `PanicButtonModes`, from the pressed edges; all times configurable):

  | Gesture | Timing | Does |
  |-|-|-|
  | Press | release within 600 ms, no second press within 350 ms | The mode's action (§4.2) |
  | Double press | second press within 350 ms of the first release | Next mode, announced (§4.2) |
  | Long press | held 1.5 s | Stop whatever is running (party off, voice cancelled) |
  | Very long press | held 8 s | Wi-Fi set-up: start the access point and say so (§8.3) |

  A press that arrives while an action is running stops it and starts the new one, except during the listening part
  of a voice request, where it cancels. Nothing is queued.

### 4.2 Modes: a tree of sub-modes and variants (revised 2026-12-02; implemented 2026-12-03, see §12)

As built (2026-11-28) there were four flat modes, each with its own list in `SysTypes.json`. The revision makes
the structure explicit and puts it under the web UI's control (§8):

```
mode selector ─── random ──── every enabled variant of every sub-mode, in a shuffled cycle
             └─── a sub-mode ─┬─ panic  ── variants: dive, dadsarmy, redalert, siren, sadtrombone, keepcalm, ...
                              ├─ party  ── variants: 80s rave, disco, chill, ...  (each = sounds + lights + HA scene/script)
                              ├─ fun    ── variants: rickroll, airhorn, ...       (the jokes that are not panic)
                              └─ voice  ── variants: butler, HAL, ...             (prompt clips, agent, tease %)
```

- **A variant is one action file** (§4.3) with two extra keys, `"submode"` and `"variant"` (a display name), and
  optionally `"on"` / `"off"` step lists for toggle sub-modes and `"home"` fields naming an HA scene or script. So
  the catalogue of variants is the `actions` folder, as now; nothing is hard-coded in firmware. Sub-modes come in
  three kinds the engine knows about: **one-shot** (panic, fun: a press runs the variant), **toggle** (party: a
  press turns the variant on, the next press turns it off, and switching variant while on runs the old variant's
  `off` first) and **request** (voice: a press, or the wake word, starts a voice request with the variant's prompt
  and agent). New sub-modes are a new kind only if they behave differently; a new one of the same kind is just a
  new `"submode"` value in the files.
- **Selection state** (NVS, `panicmodes`): `{"mode": "random" | "<submode>", "pinned": "<variant>" | "",
  "enabled": {"<variant>": 0|1}, "weights": {"<variant>": n}, "order": "shuffle" | "cycle"}`. In a sub-mode with no
  pinned variant, presses step through that sub-mode's enabled variants in order (panic as now) or at random with
  weights (configurable per sub-mode). In `random`, the cycle covers every enabled variant across all sub-modes and
  reshuffles when it has run through them all, so each one is heard before any repeats ("cycle through each
  sub-mode and variant"). Request-kind variants are included in `random` only if `"randomOk": true` is set on
  them, because a voice request in the middle of a random session is a different experience.
- **REST** for the UI: `modes/tree` (every variant grouped by sub-mode, with kind, description, availability and
  the current selection), `modes/select` (POST the selection state or any part of it), `modes/status` as now
  (adds `submode`, `variant`), `modes/run` by name (as now through `cmdjson`), `modes/stop`.
- **The button** keeps its gestures: double press steps the selector random → panic → party → fun → cars →
  voice → random, with the jingle and the words flashing once for random and once more per sub-mode along that
  order; long press stops (party off, voice cancelled). The web UI is the primary way to choose a specific variant;
  the button cannot, by design (a party is one gesture).
- **White only (2026-12-03).** The LEDs sit behind the printed words, so colour does not come through: every
  pattern on the words is shown in white at the brightness of its strongest channel (`"mono": 1` on the `dont`,
  `panic` and `words` segments in `PanicButtonLEDs`), the idle pattern is a white breathe whose rate says the mode
  (random slow, cars fast), and the mode announcement is white flashes. The side LED keeps its power colours.
- **Sub-modes as built:** `panic` (klaxons, alarms, dive; cycles in order), `party` (one toggle variant with
  `on` / `off`), `fun` (Monty Python, Dad's Army, the rickrolls, the sad trombone), `cars` (Formula One) and
  `voice`. The clips are categorised the same way: panic clips in flash (they must work without the card), fun and
  cars clips on the card (`devdocs/tools/upload_clips.py` sends a folder of WAVs over Wi-Fi and has the synth
  rescan).
- Sub-modes that need HA (party, voice) still work when HA is unreachable: the device plays the local part and
  says "can't reach the house" instead of pretending. `HomeLink.online` drives this.
- Volume: the synth's `maxVolume` cap applies to clips too; a `volume` setting in the UI.
- **Migration:** the `random` / `panic` / `party` lists in `SysTypes.json` become defaults for the `enabled` map
  and the `weights`, read only when NVS has no selection yet. The existing action files gain `submode` (and the
  party pair becomes one `party` variant file with `on` / `off`).

### 4.3 Actions as sequences

An action is a JSON file in `FSImage/actions/<name>.json`, loaded at start-up and listed in the `modes` record, so
the web page and `run` can offer them by name:

```json
{
  "name": "dive",
  "desc": "Dive! Dive! Dive!",
  "steps": [
    {"leds": {"words": "alternate", "colour": [255, 0, 0], "onMs": 250}},
    {"synth": {"klaxon": {"from": 52, "to": 59, "ms": 600, "n": 3}}},
    {"play": "dive"},
    {"wait": 2500},
    {"leds": {"words": "off"}}
  ]
}
```

Step types: `play` (a clip, waits for it unless `"bg": true`), `synth` (a note list, a chord, a klaxon sweep using
`glide`; rendered by the synth device), `leds` (any `leds` action and pattern params), `home` (call an HA script by
its configured name, with optional data), `wait`, `script` (run a MicroPython file, for anything bigger), `say`
(TTS text through HA, §6.4). The engine advances steps from `loop()`; nothing blocks the main task. Each step is a
device action through `DeviceManager::sendDeviceAction`, the same path the dashboard and scripts use.

**The first list of actions:**

| Name | Sound | Lights | Needs HA | Notes |
|-|-|-|-|-|
| `rickroll` | Clip: "Never Gonna Give You Up" chorus, 10-15 s | Both words, rainbow, in time with the beat (`rateMs` 500) | no | Fallback with no clip: the melody as a chip-tune on the synth (the synth plays it well; see `tune.py`) |
| `dive` | Synth klaxon (two-tone sweep ×3) then clip "Dive! Dive! Dive!" | DON'T and PANIC alternately in red, 2 Hz | no | The klaxon alone works without a clip |
| `dadsarmy` | Clip: Jones, "Don't panic! Don't panic!" | Both words flash amber with each "don't panic", then a slow red breathe | no | |
| `keepcalm` | Synth: a calm two-note chime | Both words, green breathe | no | A panic-list breather |
| `redalert` | Synth: Star Trek style red alert whoop | Both words red, rising and falling with the whoop | no | |
| `sadtrombone` | Clip or synth: wah wah wah waah (brass instrument, glides) | Dim blue, PANIC fading out last | no | Synth version is easy |
| `siren` | Synth: air-raid siren rise and fall, 6 s | Alternate amber, speeding up and slowing with the pitch | no | |
| `battery` | Clip or synth: "I need charging" | Both words red, 3 pulses | no | Run by the power state, not a press |
| `partyon` / `partyoff` | Clip: short rave stab / "party's over" | Fast multicolour strobe, words alternating / fade out | **yes** | HA scripts `panicbutton_party_on` and `panicbutton_party_off` |
| `cantreach` | Clip or synth: a flat buzz | Both words red, 2 flashes | no | When HA is needed and offline |

### 4.4 Lights: the two words

The board has 7 LEDs: the side LED (hidden) and three under each word. Everything the ring and centre did on the
PanicButton becomes a two-word display, which is simpler and in some ways better: each word is one lamp.

#### 4.4.1 The LED chain (confirmed 2026-11-25)

This board's chain runs side LED → LED1 → LED2 → LED12 → LED5 → LED6 → LED7, seven LEDs with the data wired
straight past the unpopulated positions. So the chain indices are:

| Chain index | LED | Under |
|-|-|-|
| 0 | side LED | hidden |
| 1, 2, 3 | LED1, LED2, LED12 | DON'T |
| 4, 5, 6 | LED5, LED6, LED7 | PANIC |

Each word is a contiguous run, so RaftCore's start-and-count segments serve as they are: `side` 0/1, `dont` 1/3,
`panic` 4/3 and `words` 1/6. The strip has `num` 7. The one remaining check is which word each run sits under (the
brief says "I think"): `setLed` from the console, one LED at a time, before the SysType is fixed.

#### 4.4.2 `PanicButtonLEDs` changes

- **Segments from config only.** The PanicButton SysType defines `side`, `dont`, `panic` and `words` (the two words
  overlap `words`; `LEDPixels` allows overlapping segments, and the device stops a word's own pattern when a
  `words` pattern starts and the other way round). The PanicButton SysType keeps `ring` / `centre` / `side`.
- **Segment names from config.** The device's `ring` / `centre` / `side` actions are hard-coded. Generalise to
  "pattern on a named segment" (`seg` action with the segment name in the map, or one action per configured
  segment generated into the record), so the PanicButton record offers `dont`, `panic` and `words` (both).
- **New patterns** (in `PanicButtonLEDPatterns.h`, each over the `words` segment of 6 pixels with a 3 / 3 split given
  in params): `Alternate` (DON'T then PANIC, `onMs`, colour), `Pulse` (both, n pulses, colour), `Beat` (a flash
  per beat at `rateMs`, colour cycling). `Flash`, `Breathe` and `Rainbow` already work on any segment. `Spin`,
  `Gauge` and `Tilt` make no sense on two words and are left out of the PanicButton record.
- **The side LED** keeps showing the power state (charging, low battery, long press) as now, even though it is
  hidden: it is useful on the bench and costs nothing.
- **Brightness.** Behind a diffusing panel the LEDs can run brighter than on the PanicButton's exposed ring; set
  `brightnessPct` per segment from a look at the real housing. `ledtest.py` and `leds.py` get a `words` version.

The `random` list is every action but `battery`, `partyon`, `partyoff` and `cantreach`; the `panic` list is `dive`,
`dadsarmy`, `redalert`, `siren`, `keepcalm`. Both lists are in the SysType config, so they can be changed without a
rebuild and from the web page.

## 5. Sound clips

### 5.1 Playback

ESP32Synth already streams WAV files through `stdio` (`playStream(voice, path, ...)`, 8- or 16-bit PCM, mono or
stereo, any sample rate, resampled to the synth's 32 kHz). LittleFS is mounted at `/local` (RaftCore `FileSystem`), so
`playStream(v, "/local/clips/dive.wav")` works as it stands; it takes one of the 8 voices and mixes with any notes.
Add to `PanicButtonSynth`:

- Actions `play` (a clip by name from a `map` of the files found in `/local/clips` at start-up) and `stopClip`; a
  `clip` attribute (which clip is playing, 0 none) and `clipMs` (position), so a sequence knows when it has
  finished.
- The amp turns on for a clip as for a note (`ampIdleOffMs` already handles turning it off).
- The stream reader runs on the render task and reads from flash as it goes. LittleFS reads are fast enough (tens
  of KB/s needed, hundreds available) but a read can stall while the file system writes (a settings save). Keep
  the stream ring buffer at 2048 samples (64 ms) and avoid NVS/FS writes during a clip; measure for drop-outs.

### 5.2 Storage: the file system is too small as it is

The file system is 896 KB (`fs`, 0xe0000) with 65 KB used. 16-bit PCM at 16 kHz is 32 KB/s, so the whole partition
holds under 30 s of audio. Two changes:

1. **Shrink the app slot and grow the file system.** The app is 2.06 MB of its 3 MB slot. Move 512 KB: `app0`
   0x280000 (2.5 MB, 440 KB headroom for the new components, TLS and the certificate bundle) and `fs` 0x160000
   (1.375 MB). No OTA slot exists so nothing else moves. Reflashing the partition table wipes the file system and
   NVS, which is fine before release.
2. **IMA ADPCM** (4 bits per sample): 16 kHz mono is 8 KB/s, so 1.3 MB holds about 2.5 minutes of clips, enough for
   ten clips of 10-15 s. ESP32Synth's stream path has no ADPCM decoder: add one (about 100 lines, the standard
   IMA step table, decoding a block at a time into the existing ring buffer). `ffmpeg -ar 16000 -ac 1 -c:a
   adpcm_ima_wav` produces the files. 8 kHz for speech clips halves it again where the quality allows.

The alternative, streaming clips from the home server over HTTP, has no size limit but makes every action depend on
Wi-Fi; keep it as an option for a later `"url"` step rather than the base.

### 5.3 Making the clips

`devdocs/tools/clips.py`: takes a source file and in/out times, trims, normalises loudness, converts to 16 kHz mono
IMA ADPCM WAV with `ffmpeg`, and writes a `clips.json` manifest (name, file, duration, source) that the firmware and
web page read. Prompts and replies for voice assist ("your wish is my command", "nah, only teasing", "can't reach
the house", the mode names) can be generated once with HA's TTS (Piper) and stored as clips, so they play with no
network.

### 5.4 Licensing and the repository

Clips of commercial recordings and broadcasts stay out of git: `FSImage/clips/` is in `.gitignore` with a README
listing what belongs there and where it came from, and `clips.py` builds them on the owner's machine. Synth-made
sounds and TTS prompts are fine to commit.

### 5.5 The party music tracks (2026-11-29)

Sixteen singles were bought as CD-quality FLAC (44.1 kHz, 16-bit, 2 to 7.5 minutes each, 625 MB in all): Baddadan,
Levitating, Padam Padam, Espresso, Von dutch, HOT TO GO!, Pink Pony Club (rock cover), We Will Rock You (Megan Thee
Stallion version), Titanium (Future Rave remix and extended mix), Levels (four versions), kernkraft 400 tekkno,
Sandstorm (three versions), I Gotta Feeling, and the three LMFAO tribute singles. The originals are filed in
`Y:\OwnedMusic` as `Artist\Album\NN Title.flac` (tag names; `LMFAO Tribute` groups the three tribute acts, Black
Eyed Peas and Kylie Minogue use the folders that already existed). The extracted copies are in
`Downloads\PartyMusicExtracted`.

How the button can use them, in order of fit:

1. **Party mode plays them through Home Assistant** (this is what the plan intends): the room speakers, full
   quality, nothing on the board. Copy the tracks (FLAC or MP3) into HA's `media` folder, or mount the OwnedMusic
   share into HA's media dirs, and have `script.panicbutton_party_on` start a shuffled playlist on the media player
   while the words strobe. The board only triggers it.
2. **Short hooks on the board** for when HA is out of reach or for the random list: 16 kHz mono IMA ADPCM is 8 KB/s
   and about 1.15 MB of the file system is free, so roughly 140 s of music in total: eight hooks of 15 s, or all
   sixteen at 8 s. The synth already resamples, so any source rate works. `clips.py add <name> <flac> --start
   --end` makes them; the choice of the 10-15 s hook in each track is by ear.
3. **Streaming over Wi-Fi** from HA or a PC (a `url` step in actions, HTTP into the synth's ring buffer): full
   tracks at 8 KB/s with no storage limit. Not written yet; a day's work on PanicButtonSynth plus a small server.
4. **microSD: on the modified board (2026-11-30).** As built, the v0.1 board's SD chip-select pin (GPIO26) is the
   PSRAM's chip select, so the slot could not be used. The board was then modified: the DAT3 trace is cut and wired
   to GPIO1 (TP8). CMD, DAT0 and DAT3 have no pull-ups on the board, so `main.cpp` enables the chip's internal ones
   (about 45k) before the file system starts and again after it. The PanicButton SysType mounts the card at `/sd`
   (`FileManager`: `SDEnabled`, CLK 33, MOSI 34, MISO 35, CS 1; `/local` stays the default file system). The synth's
   `play` action takes a path, so `{"play":"/sd/music/track.wav"}` plays a file from the card (WAV, PCM or IMA ADPCM;
   the synth resamples). The next board still moves the SD lines . Testing: see §12.
   **Done (2026-12-01):** the synth's `clipDir` is a list, `/sd/clips,/local/clips`, searched in that order, so a
   clip name resolves to the card when it is there and to flash otherwise (the safety prompts stay in flash). A
   `play` step or command takes `start`, `end` and `fade` in seconds to play a part of a file: the engine queues the
   seek before the first read (nothing of the beginning is heard), stops the stream at the end point, and the synth
   fades the voice out over `fade` (default 0.4 s) before it. So the sixteen singles go on the card whole, as 16 kHz
   mono PCM made by `clips.py tracks` (23 files, about 200 MB, written in a PC card reader since Wi-Fi upload runs
   at 20 KB/s), and each hook is a `start`/`end` pair chosen by ear in the action. ADPCM seeks land on block
   boundaries (128 ms at 16 kHz), PCM seeks on the sample.
   Tested on the board (2026-12-01): `rickroll` by name resolves to `/sd/clips/rickroll.wav`; the hook
   `start 43, end 55.5` of a 199.9 s card track reported `clipPlaying` 0 at 12.51 s after the command. Streaming
   a card file costs about 16 KB of internal heap while it plays (loader task stack, stdio and FatFs buffers), out
   of about 41 KB free after boot; one run saw the since-boot minimum fall to 1.1 KB around the end of a hook while
   the web server was busy. **Internal RAM, measured and fixed (2026-12-01):** SysManager's heap report
   (`api/sysman/heap?heapDetail=1&interval=5`, pools on the serial log every 5 s) showed 266 KB of internal heap with
   31 KB free at idle, a 15 KB transient for a card directory listing, 20 KB for a clip start (loader task stack plus
   FatFs 4 KB sector buffers), and a since-boot minimum of 840 bytes (DMA pool 236 bytes). PSRAM: 2 MB, 1.69 MB
   free. Changes: FatFs 512-byte sectors (SD cards' real size; 12 KB less per open file), Wi-Fi/lwIP, mDNS and
   mbedTLS allocating from PSRAM, BSS in PSRAM for the synth's 8 KB sine table, the synth loader task created at
   setup (it never exited anyway; its stack must stay internal as it reads flash clips), BLE compiled out and
   MicroPython disabled (`sdkconfig.defaults`, `SysTypes.json`). Result, same test: 98 KB free at idle, lowest 56 KB,
   card listing and clip start no longer visible. mDNS, the web server, card clips and hooks retested. Still to do
   before HTTPS to Home Assistant goes live: nothing, a TLS handshake now comes from PSRAM. BLE can come back when
   there is a use for it (comments in sdkconfig.defaults say how).

**Encoding:** MP3 is not needed for the board. The synth plays PCM and IMA ADPCM WAV only; adding an MP3 decoder
(libhelix, about 30 KB of code and a share of the CPU) buys nothing over ADPCM at this quality. For HA, FLAC and
MP3 both play as they are. MP3 copies are only worth making if the library needs them for other players.

## 6. Voice assist (`PanicButtonVoice`)

### 6.1 The flow

1. Press in `voice` mode: play the prompt clip "your wish is my command" (local, instant), both words solid blue.
2. **Listen:** both words pulse red. Capture 16 kHz 16-bit mono PCM from the PDM mic for up to 8 s, stopping 1 s after
   the sound level drops back to the floor once speech has been heard (the mic's `level` gives the level without
   touching the samples). A press cancels.
3. **Speech to text:** POST the WAV to HA `/api/stt/<provider>` with the `X-Speech-Content` header
   (`format=wav; codec=pcm; sample_rate=16000; bit_rate=16; channel=1; language=en-GB`). Response: the text.
4. **Intent:** POST `/api/conversation/process` with the text (and `agent_id` from the settings). HA's Assist does
   the work: lights, media players, scenes, and whatever the configured agent (the built-in one or an LLM) can do.
   Response: `response.speech.plain.speech` and `response_type` (`action_done`, `query_answer`, `error`).
5. **Reply:** on `action_done` or `query_answer`, speak HA's reply through TTS (§6.4) or, if TTS is off, a
   "done" jingle; on `error` (not understood, nothing matched), play the tease clip "nah, only teasing". A
   `teasePct` setting (default 0) makes it tease even when it could have done it, for the joke, with the request
   not sent.
6. Words back to the mode colour. The whole request is one `PanicButtonVoice` state machine driven from `loop()`, with
   the HTTP work on `HomeLink`'s task; the main task is never blocked.

Each step is testable with `curl` against HA before any firmware exists, which is how §10 phase V starts.

### 6.2 Why REST and not a pipeline protocol

HA also offers the Assist pipeline over WebSocket (`assist_pipeline/run` with binary audio frames), the ESPHome
voice protocol and the Wyoming satellite protocol. Any of these does STT, intent and TTS in one connection with
streaming audio, and would be the route to wake-word use. They need a persistent WebSocket or TCP server on the
device and more code. Three REST calls are enough for press-to-talk, and the device already has the HTTP client for
§7. Revisit if latency (expect 2-5 s from release to reply) is too long.

### 6.3 Privacy: the exception to the microphone rule

`PanicButtonMic.h` says no audio leaves the device by any route, and its code has no sample path. Keep that true of
`PanicButtonMic`. The voice component is separate and works by **handover**, not by a tap:

- `PanicButtonMic` gains `suspend` / `resume` (C++ only, not actions): it stops its capture task and releases I2S0.
- `PanicButtonVoice` opens its own PDM RX channel on I2S0 for one request only, writes into a PSRAM buffer sized for the
  8 s cap (256 KB), sends it, and wipes the buffer and closes the channel. It then resumes the mic.
- Both words are red for the whole capture; a `listening` attribute is published; the capture cap is a compile-time
  constant; audio is sent only to the configured HA URL over TLS (or to a LAN address the owner chose); nothing is
  written to the file system.
- The component is compiled only into the PanicButton SysType (a `features.cmake` flag), so the test
  firmware has no sample path at all.
- The comment at the top of `PanicButtonMic.h` gets a paragraph pointing at this exception.

### 6.4 Text to speech

POST `/api/tts_get_url` with the message and `options` `{"preferred_format": "wav", "preferred_sample_rate": 16000,
"preferred_sample_channels": 1, "preferred_sample_bytes": 2}` (the options ESPHome voice devices use, so Piper
returns plain 16-bit WAV); GET the URL and stream it to the synth. The stream reader gains a source that reads from
an HTTP response instead of a file, buffered ahead by 0.5 s. Until that exists, replies are the fixed clips
("done", "nah, only teasing") and TTS is phase V's last step.

### 6.5 Speech output, local first (revised 2026-12-02)

Everything the device says falls into two groups, and they take different routes:

1. **Fixed phrases** (the prompt, the tease, "done", "pardon", "can't reach the house", the sub-mode names,
   "party on", "battery low", the digits for the IP address) are **clips made in advance** with `clips.py tts`
   (Piper through HA, or any TTS on the PC) and stored in flash (`/local/clips`), so they play at once and with
   no network. The voice variants (§4.2) choose the set: a `butler` variant and a `HAL` variant are the same
   phrases recorded in two voices, named `wish_butler`, `wish_hal` and so on, with the variant file naming the
   suffix.
2. **Dynamic text** (HA's conversation reply, anything a `say` step composes) goes to HA's TTS as now
   (`/api/tts_get_url`, §6.4). Two changes: the WAV is **streamed straight into the synth's clip voice** from the
   HTTP response rather than written to `/local/tts.wav` first (a flash write of 100-300 KB stalls the audio task
   and wears the flash; the stream reader gains an HTTP source with 0.5 s of read-ahead), and the result is
   **cached on the card** as `/sd/tts/<fnv1a of voice+text>.wav`, so a phrase heard once plays instantly the next
   time and survives HA being offline. The cache is bounded (64 files, oldest removed) and is a speaker-side cache
   of HA's own output, not microphone audio, so it is outside the privacy rule of §6.3.

Fully local text-to-speech on the ESP32-S3 was looked at and rejected for now: Espressif's `esp-tts` is Chinese
only, and the English options (Flite, eSpeak-NG) need 1-2 MB of flash for a voice that sounds worse than the
pre-made Piper clips. The two-group design gives the same result for everything the device says on its own.

### 6.6 Speech input with a local wake word (revised 2026-12-02)

Press-to-talk stays (§6.1). The addition is a **wake word detected on the device**, so that in the voice sub-mode
(or whenever `wakeAlways` is set) saying the word starts a request without touching the button. Nothing about
privacy changes: detection is local and emits a boolean; only after the wake word, as after a press, does the 8 s
capture go to HA, with the words lit red.

**Engine choice.** Two candidates were compared (2026-12-02; numbers from Espressif's esp-sr docs and the
microWakeWord README):

| | esp-sr WakeNet9 | microWakeWord |
|-|-|-|
| Form | Espressif component (IDF component registry), closed model, C API | TFLite Micro model + feature generator; ESPHome is the documented runtime, so a port of its C++ to a Raft component is needed |
| Words | Pre-trained "Hi, ESP", "Alexa" and others; a custom word is a paid Espressif service | Free custom words trained from Piper-generated speech; "okay nabu", "hey jarvis" and others ready-made |
| Memory | 16 KB internal + ~324 KB PSRAM for WakeNet alone (the AFE is not used: it would add 60 KB internal and 740 KB PSRAM for echo cancellation and VAD) | Tens of KB; the model is ~50-150 KB and can be a file in LittleFS loaded into PSRAM |
| CPU | 3 ms per 32 ms frame on one core (~10 %) | similar or less |
| Flash | A `model` partition, several hundred KB to about 1 MB for one wn9 word (check the file in esp-sr's `model/wakenet_model` before fixing the table) | None beyond the model file |
| Maturity | Supported, benchmarked, used in production | "early release"; good results in ESPHome voice satellites |

**Decision (Rob, 2026-12-02): the wake word is a name and "Panic", so the engine is microWakeWord.** A custom word
from Espressif is a paid service with a corpus requirement, and the pre-trained words are the wrong words;
microWakeWord trains a custom word for nothing from synthetic speech. Four syllables with distinct vowels
is a good wake word by the project's own guidance (three or more syllables, few common
sub-words). What this means in practice:

- **The model.** Trained with the microWakeWord notebooks (Google Colab is enough): Piper's sample generator
  speaks the word a few thousand times in many voices, speeds and pitches, mixed with room impulse responses
  and background noise; the negative sets are the ones the notebook downloads. Output: one streaming `.tflite`
  model of roughly 50-150 KB and a small manifest with the probability cut-off and the sliding-window size. The
  model is **a file in LittleFS** (`/local/wake/wake_word.tflite`), loaded into a PSRAM tensor arena at start,
  so there is **no model partition** and a retrained word is a file upload, not a reflash. Spell the word in the
  training phrase list as it is written, with a comma, and as it sounds, so the generator's
  pronunciation covers how people say it.
- **The runtime.** Espressif's `esp-tflite-micro` component (the IDF component registry) plus the TFLite Micro
  audio frontend (`microfrontend`: 40 log-mel features per 10 ms from a 30 ms window at 16 kHz), as ESPHome's
  `micro_wake_word` uses them. ESPHome's C++ for the streaming model and the feature pipeline is a few hundred
  lines and is ported into a Raft component (`PanicButtonMic`) behind the interface `feed(frame) → bool`. Code size
  is a few hundred KB; the app slot has 480 KB spare, plus 168 KB when MicroPython leaves this build (§13).
- **RAM.** Tensor arena and feature buffers of some tens of KB, all in PSRAM (ESPHome does the same); internal
  RAM use is the task's stack only.
- **Fallback.** If the trained word's accuracy is poor in the hand (the gate in P10), WakeNet9 with "Hi, ESP"
  is the stopgap: supported, measured, but needing a `model` partition and the flash re-plan of §13, and not our
  word. The detector interface is the same, so the swap is contained.

Both engines take 16 kHz mono 16-bit PCM, which is what the mic already produces; microWakeWord wants it in
10 ms (160-sample) steps, which the capture task's 512-sample frames are cut into.

**As built (2026-12-07, Rob: "go ahead with a keyword spotting model trained on synthetic samples").** The
microWakeWord idea, with our own pipeline and runtime instead of its notebooks and TFLite Micro: the training
toolchain for microWakeWord (pymicro-features, the sample generator) does not run on the Windows PC, esp-tflite-micro
would add some 300 KB of code to the app slot, and an exact match between the PC's and the device's arithmetic was
wanted. So, in `devdocs/tools/kws`: Piper (21 voices, ~700 speakers through libritts_r and vctk) and Polly (34
voices, 3 engines, SSML pace and pitch) say the word six ways and ~200 negatives (near misses, the button's
commands, everyday sentences); `train.py` makes every example on the fly (placement in a 1.6 s window, speed,
synthetic reverb, noise or other speech at a random SNR, the mic's own few counts and DC offset, int16 rounding),
trains a 8 k-weight depthwise-separable CNN on 100 x 40 log-mel frames (PyTorch, CPU, minutes per epoch), evaluates
on held-out voices and on continuous negative speech (false accepts per hour), and exports `wake_word.kws`:
front-end parameters, the mel filterbank and the folded weights, ~34 KB. The runtime is `components/PanicButtonMic/WakeWord.cpp`:
plain C++ (DC blocker, FFT, mel, log, the layers, the detection rule), no ESP dependency, its buffers in PSRAM
(~350 KB: three activation buffers of 100 KB), fed from the mic's task as planned, paused while the speaker sounds;
`test/WakeWordTest.cpp` runs it on a PC against the Python reference (scores agree to 1e-6), and on the device
`{"wakeTest":"/local/x.wav"}` replays a file and writes the scores to `/local/wake_test.json`. The model file lives
at `/local/wake/wake_word.kws`; the Voice tab has the switch, the sensitivity (0-100, 50 = the file's threshold),
the score and the reload. `PanicButtonModes` polls the mic's `wake` count and starts a voice request (the ding clip as
the prompt) in the voice sub-mode or when `wakeAlways` is configured.

**Results (2026-12-08, the PC speaker playing at the button, detections counted in a non-voice mode so no request
interrupts).** Synthetic data alone was not enough: the first models scored 0.99 on clean clips and 0.3-0.4 on the same
words through the button (speech at 5-40 counts RMS; the path measured from the paired recordings has a 17 dB notch
at 1 kHz and is 20 dB down above 4 kHz). What closed the gap: recording the training clips through the button itself
(`record_device.py`, 810 clips), training on them (`--extra`) with the measured path put on synthetic clips too
(`device_eq.py`), 406 negative texts, the near misses listed three times, and a loss that weighs a false accept more
than a miss. The model shipped in `FSImage/wake/wake_word.kws` (run 7; `devdocs/tools/kws/model_report.txt`) at the
default sensitivity: 8 of 10 held-out-voice words detected, 1 false wake in 4 minutes of everyday speech, 7 in 4
minutes of near misses (the name with "Pan" or "Pat", a similar name with "panic": scored 0.99, so the threshold does not separate them;
only more such negatives will). Inference 80 ms on its own task (160 ms with the radio busy), a score every 192 ms,
mic task load 7 %. Open: Rob's own voice from 2 m (the P10 gate), an hour of real television, and the near misses.

**Where it runs.** `PanicButtonMic` keeps its rule (no sample path out of the capture task). The detector is a
consumer *inside* the capture task, next to the analyser: each 512-sample frame is handed to the detector, the
frame is wiped as now, and only the detection event leaves (`wake` count and `wakeMs` in the mic's status, a
`wakeWord` named value). The detector is paused while the synth is sounding (`spkIdleMs` already tells the mic
this), so the device does not wake itself with its own clips, and while a voice request is in progress. CPU: the
mic task is on core 0 at priority 5 below the synth's render task, so a 3 ms detect per 32 ms frame fits; if the
analyser plus detector overrun, the analyser's spectrum rate (`rate`) drops first.

**What happens on the word.** `PanicButtonModes` sees the `wake` event and, if the voice sub-mode (or `wakeAlways`)
allows it, starts a voice request with a short earcon (a two-note "ding", 150 ms) instead of the spoken prompt,
then the usual handover and capture (§6.3). The handover gap (mic task stops, voice opens its own channel) is
~100 ms, which the earcon covers: the user speaks after the ding, as with every other assistant. A press during
the request cancels it, as now. The wake word is off by default; the web UI turns it on and shows a mic symbol
whenever detection is running, and a long press of the button in voice sub-mode mutes it until the next press.

**Streaming to HA later.** With a wake word the natural next step is HA's Assist pipeline over WebSocket
(§6.2): streaming audio with HA's own VAD and the reply in one connection. Not in this revision; the three REST
calls stay.

### 6.7 Voice without Home Assistant: the assistant service (2026-12-05)

The button is a present, and whoever gets it may well have no Home Assistant, now or ever. So the voice side must not
need it, and the home-automation side must not assume it. Decision (Rob, 2026-12-05): **the device talks to a small
service of our own**, and that service talks to whatever is behind it. The firmware has a URL and a device key, and
knows nothing else.

**The service** lives in `Cloud/assist`: one Python handler that runs as an **AWS Lambda behind a Function URL**
(in Rob's account; a few hundred requests a month cost about a pound) or on any machine through `local_server.py`.
Its API is three routes: `POST /assist` takes the WAV and returns the text heard, an **intent** when the words were a
command for the button (the §14 grammar, ported to Python and run in the service: a mode by name, "next mode",
"what mode", "party on / off", "stop", "roll two dice") and a one-sentence reply (Bedrock, Claude Haiku, with a
persona prompt); `GET /tts?text=` returns the reply as a 16 kHz WAV (Amazon Polly, the voice `Arthur`);
`GET /health` is the device's connection check. Every route but `/health` needs `X-Device-Key`, which the device
stores write-only like the HA token. Amazon Transcribe streaming does the speech to text. The service keeps nothing:
no bucket, no files, one log line per request (text, intent, timings).

**The device side.** `HomeLink` gains the settings `assistUrl` and `assistKey` and a `home/probe` REST (GET any URL,
result in the status: the way HTTPS was proved from the board). `PanicButtonVoice` picks its backend per request: the
assistant service when `assistUrl` is set, else HA as in §6.1. With the service the three HA calls become one POST
and one GET; the intent goes to the mode engine as the modes device's `{"voice": {"text", "intent"}}` command
(`PanicButtonModes::voiceIntent`, which selects, steps, toggles, stops or sets the dice and rolls), the result code
`RESULT_MODE` (8) says a command was done, and the reply is spoken. The mode engine keeps the voice device told of
its sub-mode names and the current one (sent as `X-Assist-Modes` / `X-Assist-Mode`, so the grammar names only
modes that exist and can answer "what mode"). `{"sendFile": "/local/x.wav"}` on the voice device sends a WAV from
the file system instead of recording, so the whole path can be tested without anyone speaking; the Voice tab has
the URL, key, Check connection, the last text heard and what was done, and the send-a-file box.

**Why a service of our own and not AWS straight from the board:** every AWS API wants SigV4 signing with rotating
credentials, which would bake AWS into the firmware just as HA was; and the service is where the home-automation
adapter for a house without HA can live (§7). Hosting: cloud for the gift (nothing of Rob's house needs to be up),
the same code at home for Rob's own device if wanted. A Cloudflare Worker was the one alternative weighed: no cold
start, free, but weaker voices than Polly.

**TLS from the board (measured 2026-12-05):** the ESP-IDF certificate bundle (common CAs) verifies Amazon's chain;
a request to an AWS host takes about 2.5 s including the handshake, `example.com` took 15 s (its RSA chain), and
`cloudflare.com` failed verification with the common bundle (its root isn't in it; the full bundle would be needed
for a Worker). Internal RAM stayed above 58 KB minimum through the handshakes. Two connections per request (assist,
then TTS) means about 5 s of TLS on top of the service's own time. Since 2026-12-07 `HomeLink` keeps one HTTPS
connection open between requests to the same host (the `/tts` for the reply follows `/assist` within seconds, so it
reuses the connection and skips the handshake) and drops it after `keepAliveMs` (15 s) idle so the TLS buffers are
not held; a kept connection the server has closed is detected on the next request and retried fresh. Measured
from the REST status with a stored question: send to answer 2.4 s with a warm connection (6 s cold, the handshake
plus the Lambda's own cold start), the spoken reply 2 s after that (the download and file write, no handshake).

**Moods (2026-12-07, Rob's idea):** the responder can be "a teenager with attitude", "a grumpy waiter", "a super-excitable
person" or "Marvin the Paranoid Android" as well as the usual butler, or anything described in a few words ("a pirate").
The mood is a `HomeLink` setting (`mood`) sent as `X-Assist-Mood` with every request and the reply; the service
(`Cloud/assist/moods.py`) adds the manner to the model's instructions and picks the Polly voice and pace per mood
(Arthur, Emma, Brian, Amy fast, Arthur slow), and `random` picks one per request (the service says which, so the
reply is fetched in the same voice). Set on the Voice tab or by voice: "be a grumpy waiter", "talk like a teenager",
"be yourself", "random mood" (a `mood` intent from the grammar, stored by `PanicButtonVoice`, greeted in the new voice).
Tested 2026-12-07: all five moods and a free one ("a pirate": "Arr, that be Paris, matey!") answer in character from
the PC; from the board, Marvin answered the stored question and a stored "be a grumpy waiter" changed the setting
and was greeted in the waiter's voice. The mood's manner leads the model's instructions (appended, the teenager was
lost behind the house rules) and stage directions ("*sighs*") are forbidden and stripped, since Polly reads them.

**Privacy (adds to §6.3):** the audio goes to the assistant service instead of HA, over TLS, for the one request,
and the recipient of the gift should know that it goes to Rob's AWS account. A command for the button is acted on
from the text and never reaches the model.

## 7. Home automation integration (`HomeLink`)

**Without Home Assistant (2026-12-05).** The button must work in a house with no home automation, and should be able
to drive one that isn't HA. So: nothing below is required for any mode to work (a party with no `home` step is still
a party), and `HomeLink` has a second, generic way to reach a house: a **webhook**. With no HA URL set but a
`webhook` URL, every home action (`party_on`, `party_off`, `pressed`...) is a `POST {"action": "<key>", "data": {...}}`
to that URL with the device key in `X-Device-Key`, for whatever the house has to act on it: a SmartThings or Hue
routine, IFTTT, a Shortcut, or the assistant service's own `/webhook` (§6.7), which is where an adapter for another
system would go. `homeReady()` (HA online, or a webhook with no HA) gates the `home` steps and the status's
`home.ready`. The rest of this section describes the HA route, which stays for Rob's own house.

**Scenes as well as scripts (revised 2026-12-02).** Party variants (§4.2) name an HA *scene* or *script*
directly: `"home": {"scene": "scene.lounge_rave"}` or `"home": {"script": "script.panicbutton_party_on"}`.
`HomeLink` gains a `home/scenes` list (the template API, like `home/scripts`) and `scene.turn_on` through
`/api/services/scene/turn_on`; the web UI offers both lists as pickers when HA is online. Restoring the room after
a party stays an HA script's job (`scene.create` on the way in), since the device cannot see the room's state.

### 7.1 What the device asks HA to do

The device calls **HA scripts by name** and never addresses lights or players itself. Which room, which lights, which
rave track, whether there are flashing lights: all of that lives in HA, where it is easy to change. Scripts to make
in HA (names configurable on the device's web page):

| HA script | Does |
|-|-|
| `script.panicbutton_party_on` | Dim the room's lights to 20 % in a colour, start the party playlist on the room's speaker (Spotify through `media_player.play_media` or a playlist entity), turn on any disco/strobe lights, remember the previous light state (`scene.create`) |
| `script.panicbutton_party_off` | Restore the scene, stop the music, lights back to normal |
| `script.panicbutton_lights_off` | Lights off in the room (a voice shortcut) |
| `script.panicbutton_pressed` | Optional: called on every press with `mode` and `action` as fields, so HA can log or react (an automation that plays the clip on the house speakers too) |

Voice requests go to HA's Assist (§6), which needs an Assist pipeline set up in HA: STT (Whisper via the Wyoming
add-on or HA Cloud), a conversation agent, TTS (Piper). The device only needs the names of the STT provider,
agent and TTS engine.

### 7.2 Reaching HA

- **LAN:** `http://homeassistant.local:8123` or the server's IP, with a long-lived access token (made in the HA
  profile page) as `Authorization: Bearer`. Plain HTTP on the LAN is acceptable here; HTTPS if HA has a certificate.
- **Through `home.example.com`:** the site is behind Cloudflare Access (verified 2026-11-24). A device needs a
  Cloudflare Access *service token* and sends `CF-Access-Client-Id` and `CF-Access-Client-Secret` on every request,
  plus the HA bearer token. Supported as two optional settings. TLS needs the certificate bundle
  (`CONFIG_MBEDTLS_CERTIFICATE_BUNDLE`, about 60-100 KB of flash) and a correct clock: RaftCore's `NetworkSystem`
  starts SNTP once connected, and `HomeLink` waits for the time to be set before its first HTTPS call.
- **Settings in NVS** (`RaftJsonNVS`, namespace `homelink`): `url`, `token`, `cfId`, `cfSecret`, `room`, the script
  names, the voice names. The token and secret are write-only over REST: `home/settings` returns whether they are
  set, never their values.
- **Reachability:** a `GET /api/` every 60 s (and after every failure) sets `online`; the mode engine reads it. Each
  call has a 5 s timeout and one retry; failures are logged with the HTTP status and shown on the web page.
- **Its own task.** `esp_http_client` blocks, so `HomeLink` runs the calls on a task (as `LoggerLoki` does) with a
  request queue from the main task and results back through a `ThreadSafeQueue`, read in `loop()`. The sequence
  engine's `home` step waits for the result (or a timeout) before the next step.

### 7.3 REST for the web page

`home/settings` (GET, POST JSON), `home/status` (online, last call, last error, time set), `home/call?script=<name>`
(test a script), `home/scripts` (GET from HA: the list of `script.*` entities, so the page can offer a picker).

## 8. The web page

### 8.1 Serving it: Raft's WebUI build, React and Parcel (revised 2026-12-02)

The first page (2026-11-28) is one plain `index.html` in `FSImage`. The revision replaces it with a React app
built by the WebUI step that Raft already has, so the UI can grow into the mode tree of §4.2 without hand-written
DOM code. How that step works (read from `RaftBootstrapPhase2.cmake` and `scripts/GenWebUI.py` in RaftCore,
2026-12-02):

- `set(UI_SOURCE_PATH "../PanicButton/WebUI")` in **`systypes/PanicButton/features.cmake`** (not Common, so the
  test build is untouched). The path is relative to the SysType folder. The folder must hold a
  `package.json` or the build stops.
- At build time (inside the `raftbuilder` Docker image, which has Node 20) a `WebUI` target runs `GenWebUI.py`:
  `npm install`, `npm run build`, then gzips every `.html`, `.js` and `.css` in `dist/` and copies **only the
  top-level files** into the file system image on top of `FSImage` (`CopyFSAndWebUI`). Images, fonts and subfolders
  are dropped, so icons are inline SVG and there are no subfolders. `index.html.gz` is served in preference to the
  old `index.html`, which is deleted from `FSImage` (RaftWebServer sends `Content-Encoding: gzip`).
- Rebuilds trigger on changes under `WebUI/src/`; a change to `package.json` or `.parcelrc` needs
  `touch CMakeLists.txt`. `npm install` runs every time the UI is rebuilt (the flag that skips it is inverted in
  the script), so a UI rebuild adds about a minute and needs the network.
- **Development loop without flashing:** `npm start` runs Parcel's dev server with a `.proxyrc.json` forwarding
  `/api` and `/ws` to `http://panicbutton.local`, so the UI is developed in a desktop browser against the live
  board and only flashed when done.

**The app:** TypeScript, React 18, Parcel 2 with `@parcel/transformer-typescript-tsc`, `"build": "parcel build
src/index.html --public-url ./"` with `optimize: true`, no CDN links (it must work over the set-up access point
with no internet), no UI framework beyond a small CSS file (hand-written, dark, phone first). Talks to the device
with `fetch('/api/...')` against the endpoints below and polls `modes/status` and `home/status` once a second
while the tab is visible; `@robdobsn/raftjs` and the WebSocket are not used in this revision (polling is enough for
a control page and keeps the bundle small). Target bundle: under 200 KB gzipped (React alone is ~45 KB gzipped;
the example apps in the Raft repos come to 150-250 KB with chart.js, which this does not use). The PanicButton
file system partition has 1.1 MB free, so size is not the constraint; load time over the access point is.

### 8.2 What it shows (revised 2026-12-02)

One page, a tab bar at the bottom on a phone and at the side on a desktop:

- **Mode** (the home tab). The selector as a row of large buttons: **Random**, **Panic**, **Party**, **Fun**,
  **Voice**. Under it, the chosen sub-mode's variants as cards (or, in Random, every sub-mode as a section): each
  card has an enable switch, a weight (when the sub-mode is set to random order), a **Try** button, and a **Pin**
  button that makes it the only variant for presses. Party cards show the HA scene or script they call and whether
  HA is online; voice cards show the prompt voice and tease %. A **Stop** bar appears while anything is running,
  with the current action and the words' state, and a **Press** button simulates the plunger. Everything here is
  `modes/tree` and `modes/select`.
- **Voice.** Wake word on/off, `wakeAlways`, sensitivity, the mic symbol while detection runs, a wake-event
  counter; the STT provider, agent and TTS voice names; TTS cache size and "clear"; the last heard text and reply
  (`voice/status`); **Say** (a text box that runs a `say` step, for testing TTS).
- **Home.** HA URL, token (write-only, shows "set"), Cloudflare Id/Secret, room; the scene and script pickers
  from `home/scenes` and `home/scripts` when online; **Test** per entry; last call and last error.
- **Sounds.** The clips on the card and in flash (`filelist`), which actions use each, volume, upload (RaftCore's
  file API) and delete; the `/sd/music` tracks with a start/end/fade tester so hooks can be chosen by ear.
- **Button.** IR3's live reading and `prox2`, **Calibrate** (autoRange, three full presses, lockRange), the press
  thresholds, the gesture timings.
- **Device.** Battery (% and V, charging, USB), idle-off countdown, Wi-Fi (SSID, IP, hostname, scan and join
  through Raft's existing `w/` REST), firmware version, free internal RAM and PSRAM (`sysman`), restart, a log
  tail.

The Mode tab is the one that matters: anyone in the house should be able to open `panicbutton.local` on a phone and
choose what the button does in under ten seconds.

### 8.3 Finding it: `panicbutton.local`

The web UI needs the device on the Wi-Fi, which is now a requirement rather than a convenience: the mode tree is
chosen there. The AP set-up flow below is therefore the first thing a new owner meets, and the React bundle must
load over the access point (hence the size target in §8.1).

The hostname comes from the NetMan config (`defaultHostname`, or the friendly name set with `friendlyname`) and
mDNS is on by default, so `http://panicbutton.local` works on Macs, iPhones and Windows 10+; Android needs the IP, which
the device can speak on a very long press (the digits as a clip per digit, or shown on the web page of whichever
device last connected). **First set-up without Wi-Fi:** the 8 s press (§4.1) starts the access point
`PanicButton` (NetMan `wifiAPEn` on demand) with a captive page for the SSID and password; the device says "join the
PanicButton Wi-Fi" (clip). Check that RaftCore's `NetworkSystem` supports switching AP on at run time; otherwise the
AP is on whenever the station is not connected.

### 8.4 Security

The page has no login: anyone on the Wi-Fi can press the button remotely and change settings, but cannot read the
HA token. For a home device that is acceptable; note it on the page. Do not expose the device through the router.

## 9. The `PanicButton` SysType

`systypes/PanicButton/` with: `SysTypeName` `PanicButton`; NetMan `defaultHostname`
`panicbutton`, station on; power `idleOffS` 1800, `idleOffConnS` 1800, `criticalOffS` 60; light per-channel
thresholds; the LED strip with `num` 7 and the segments `side` (start 0, num 1), `dont` (1, 3), `panic` (4, 3)
and `words` (1, 6) from §4.4.1; the `modes`, `voice` devices and `HomeLink` SysMod; the partition table of §5.2; `features.cmake` with
the voice flag and the certificate bundle. Sketch of the additions:

```json
"HomeLink": {"enable": 1, "pollS": 60, "timeoutMs": 5000},
"DevMan": {"Devices": [
  {"class": "PanicButtonModes", "name": "modes", "enable": 1, "light": "light", "pressBit": 2,
   "pressMaxMs": 600, "doubleMs": 350, "longMs": 1500, "setupMs": 8000,
   "mode": "random",
   "random": [{"a": "rickroll", "w": 2}, {"a": "dive"}, {"a": "dadsarmy"}, {"a": "redalert"}, {"a": "siren"},
              {"a": "sadtrombone"}, {"a": "keepcalm"}],
   "panic": ["dive", "dadsarmy", "redalert", "siren", "keepcalm"],
   "party": {"on": "partyon", "off": "partyoff"},
   "voice": "voice", "lowBatt": "battery", "offline": "cantreach"},
  {"class": "PanicButtonVoice", "name": "voice", "enable": 1, "mic": "mic", "synth": "synth",
   "maxCaptureMs": 8000, "silenceMs": 1000, "prompt": "wish", "tease": "tease", "teasePct": 0}
]}
```

## 10. Phases

| # | Work | Done when |
|-|-|-|
| P0 | **Groundwork.** Confirm which word each LED run sits under (§4.4.1); fix the reboot seen when the tune switched instruments (PR #8's open issue); check the latest RaftCore (1.69.0, LED fix) builds; new partition table; `PanicButton` SysType building and running the existing devices with the hostname `panicbutton` on the home Wi-Fi | All 7 LEDs light from `setLed`; `panicbutton.local` answers; no reboot through `tune.py` ten times |
| P1 | **Button and words.** Per-channel thresholds in `PanicButtonLight`; IR3 calibration; `PanicButtonLEDs` named segments from config and the `Alternate` / `Pulse` / `Beat` patterns (§4.4.2); `PanicButtonModes` with gestures, modes, NVS, announcements on the synth and the words; `random` and `panic` lists with synth-only actions (klaxon, siren, red alert, sad trombone, chime); power activity from the plunger; the 30 minute idle-off and the `battery` action | 50 presses in a row detected with no misses or doubles, including eccentric presses; double press changes mode; off after 30 idle minutes on battery; battery action then off at critical |
| P2 | **Clips.** ADPCM in the stream reader; `play` / `stopClip`; `clips.py`; the first clips (Rick Roll, Dive, Dad's Army, prompts); `.gitignore` | Each clip plays cleanly from the file system while notes sound; a 15 s clip has no drop-outs with the LEDs running |
| P3 | **Web page.** Status, modes, try-it, button set-up, Wi-Fi, clip upload | Everything in §8.2 except the HA section works from a phone on the LAN |
| P4 | **Home link.** `HomeLink` with settings, task, `online`, `home/...` REST; the HA scripts; `party` mode; the HA section of the page; Cloudflare service token path tried | Party on and off from the button changes the room's lights and music; unplugging HA gives "can't reach the house", not a hang |
| P5 | **Voice.** Mic suspend/resume; `PanicButtonVoice` capture to PSRAM; STT, conversation, fixed-clip replies; then TTS streaming | "Turn the kitchen lights off" works end to end; nonsense gets the tease; a press cancels; reply within 5 s; review of the privacy exception by someone other than its author |
| P6 | **Polish.** Spoken IP, AP set-up flow, battery measurement over a day, volume and clip levels matched, more actions | A full day's use on battery; set-up from scratch by someone else using only the page |
| P7 | **React web UI** (§8). `WebUI/` with Parcel + React + TypeScript, `UI_SOURCE_PATH` in the PanicButton `features.cmake`, `.proxyrc.json` dev loop; the Mode, Device and Button tabs first against the existing REST, the old `index.html` removed; then Home, Sounds, Voice | Built by `raft build --docker` into `fs.bin` under 200 KB gzipped; loads over the access point on a phone; every control on the old page has a home on the new one |
| P8 | **Mode tree** (§4.2). `submode` / `variant` keys in the action files, the three sub-mode kinds, the selection state in NVS, shuffled random cycle, `modes/tree` and `modes/select`, the `fun` sub-mode, party as one variant file with `on` / `off`, HA scenes in `HomeLink`; migration from the SysType lists | Choosing a sub-mode or pinning a variant on the phone changes what the next press does within a second; Random plays every enabled variant once before repeating; a party variant switch while on runs the old variant's off first |
| P9 | **Speech output** (§6.5). Fixed phrases as pre-made clips per voice (`clips.py tts` batch from a phrase list), HTTP source in the stream reader so TTS plays without a flash write, the `/sd/tts` cache | A reply from HA starts playing within 1 s of the text arriving; the same phrase again plays with HA unplugged; no `tts.wav` writes to flash |
| P10 | **Wake word** (§6.6). Step 1: train the microWakeWord model in Colab and test it on a PC against recordings of the household saying it (and not saying it); step 2: `PanicButtonMic` (esp-tflite-micro + microfrontend, ESPHome's streaming model ported) fed from `PanicButtonMic`'s capture task, the model file in LittleFS, the earcon, `wakeAlways`, mute, the Voice tab controls; step 3 (only if step 1 or 2 disappoints): WakeNet9 "Hi, ESP" with a `model` partition. **Done 2026-12-08 with our own pipeline and runtime (§6.6 "as built"): detector in `PanicButtonMic/WakeWord.cpp`, training in `devdocs/tools/kws`, model in `FSImage/wake`, the Voice tab's switch/sensitivity/score, the ding; 8 of 10 words and 1 false wake in 4 min of everyday speech from the PC speaker. Not yet: mute by long press, the household's voices, the TV hour** | Saying the word from 2 m in a quiet room starts a request 9 times in 10; no false wake in an hour of TV; no wake from the device's own clips; internal RAM minimum stays above 40 KB; a retrained model is a file upload |
| P11 | **Changing modes by voice** (§14) and **voice without HA** (§6.7). Done 2026-12-05: the assistant service (`Cloud/assist`: Transcribe, the grammar, Bedrock, Polly; Lambda or `local_server.py`), the device's `assistUrl` / `assistKey`, the one-POST flow, intents into the mode engine, the webhook for homes without HA, `home/probe`, `sendFile`, the Voice tab. Deployed 2026-12-05 (`aws login` + `uv run --with "boto3[crt]" python deploy.py`). Model: Claude Haiku 4.5 through the `eu.` inference profile (a bare model id is refused on demand; Haiku 5.5 is not available to the account; the one-off Anthropic use case form submitted by API, all 2026-12-05). **2026-12-07:** the first real-speech test found two faults: the voice clips (`wish`, `pardon`, `tease`, `done`, `cantreach`, `battery`, `setup`) had never been made, so a press was silent (now Piper clips, committed), and the capture's level measure included the PDM mic's DC offset (noise floor ~730 counts, speech at a normal distance adds ~100), so nothing ever counted as speech. Fixed by a DC blocker in the capture (settled through the mic's warm-up blocks, or its own step inflates the floor), a floor minimum of 4 counts instead of 30 (the mic's PCM is small: a quiet room is 1-3 counts RMS, speech across a desk 15-60; `floorMin`), the floor as the quietest of the first blocks rather than their average (the prompt clip's tail is in the first ones), start/end ratios 3 and 1.5, and gain normalisation of the recording before it is sent (`gainTarget` 12000, at most x60), with floor, peak and level in `modes/status` for checking. Proved with the PC's speakers playing the question at the button: heard, answered, spoken, three runs out of three (2026-12-07). Moods added (§6.7). Left: a spoken test by Rob, keeping the TLS connection between the two calls | Every phrase in the §14.3 table changes the mode and is confirmed by the spoken name; "turn the party lights on" reaches the model unchanged; no wrong mode from 20 ordinary household requests; the grammar's phrase test passes (49 phrases, 2026-12-05) |

P7 comes before P8 because the tree is pointless without a way to pick from it, and the UI's first tabs need only
the REST that exists. P9 and P10 are independent of each other, and P10 step 1 (training) can start at any time
since it needs no firmware.

Suggested order as numbered; P2 and P3 can run in parallel with P1 after P0. P5 is the biggest and depends on the
HA side being set up (Assist pipeline, scripts), which can be done any time.

## 11. Risks and open questions

- **Which LEDs are under which word** is "I think" in the brief; a one-minute check with `setLed` (§4.4.1).
- **IR3 as the only press sensor.** It worked with the wall in place (2500 mV against 520-1280 mV), but it is an
  optical sensor behind a plunger with play, in a housing that may admit daylight. P1's 50-press test is the gate;
  the fallback is a tactile dome or Hall sensor on the next board, or the power button as the main
  button.
- **The audio reboot.** The board rebooted during `tune.py` when instruments were switched (PR #8). Every action
  here switches instruments and starts streams, so P0 must find it.
- **Flash.** The app is 2.06 MB; TLS with the certificate bundle, ADPCM, the three new components and the voice
  capture add perhaps 150-250 KB. The 2.5 MB slot of §5.2 leaves room, but no OTA remains possible and MicroPython
  stays the largest single item: if it is not used by any action it could be dropped from this SysType for another
  600 KB.
- **HA's speech-to-text.** Whisper on a Raspberry Pi takes several seconds for 5 s of audio; a faster host or HA
  Cloud gives 1-2 s. The reply time target (5 s) depends on this.
- **Cloudflare Access from a device** has not been tried; LAN is the primary path, and a Cloudflare service token
  is the only known way through Access without a browser.
- **Wi-Fi credentials** are in `SysTypes.json` for the test board; for the device they go in NVS through the page or
  the AP flow and must not be committed.
- **Wake word (2026-12-02).** microWakeWord calls itself an early release and its documented runtime is ESPHome,
  so the Raft port (`PanicButtonMic`) is new code with no reference behaviour to compare against except an ESPHome
  device; the README also warns that a usable custom model takes experimentation (the training sets, the
  cut-off, the window). Budget a few training rounds. False wakes from television speech are the usual complaint;
  the sensitivity setting and the TV test in P10 are the gate. The fallback (WakeNet9, "Hi, ESP") needs a `model`
  partition whose size is not in the docs read and must be checked against the model file first.
- **The web UI build adds `npm install` to every UI rebuild** and needs the network inside Docker; a flaky npm
  registry breaks a firmware build that has nothing to do with the UI. Mitigation: commit `package-lock.json`, and
  keep UI changes to their own builds.
- **Mode tree migration.** Owners of the current build have a `mode` in NVS; the new selection state must read it
  so a reflash does not silently change the behaviour of a device in use.

## 12. Implementation status (2026-11-28, updated 2026-12-03)

Everything below is written and builds as the `PanicButton` SysType (`raft build --docker -s PanicButton`), and has
been flashed to the button's board over USB (2026-11-28). **Seen working on the board:** all seven devices created;
the 14 action files load (a few seconds after boot, once the file system mounts); actions run through the
sequencer (`redalert`, `keepcalm`) with the synth and the words' patterns; the `modes`, `home` and `devman` REST
calls answer; hostname `panicbutton` (set with `friendlyname/panicbutton`); internal heap 54 KB free with 39 KB minimum
after `CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=4096`. **Fixed on the board:** the HomeLink task starved the idle task
(task watchdog) until it slept when idle; REST endpoint names must be single words; type records are captured at
setup, so `run` and `play` are numeric actions and names go through `devman/cmdjson`; IR1/IR2 saturate inside the
housing at 100 % emitter duty (now 15 %) and only IR3's flag counts as activity; the light device's `pressed` named
value now exists. **Plunger press confirmed** (Rob, later on 2026-11-28): presses register and the words respond;
the board joined Wi-Fi and the REST API answers over it. A burst of quick presses counted as a
double press and moved the mode to voice, where every press ran `cantreach` (HA not configured). Found and fixed:
the clip check ran before the action files had loaded and never again, so clip-only actions showed as available
with an empty clips folder (`_clipsChecked` is now reset after `loadActions`). Needs a rebuild and flash.

**Power-off on battery (2026-11-29).** A long press ran the shutdown sweep but the board came straight back when
the button was released. Diagnostics added to the power device (`rstReason`, `relatches` in `modes/status`) showed
no reboot: the board never lost power within 3 s of the latch dropping, and the "still running, latch on again"
fallback re-latched it (also on USB, where a software power-off left the board running). LDO_EN is pulled down by
R28 (2.2 MΩ), so the hold capacitor C15 keeps the regulator on for seconds. Firmware now re-latches only when USB is
present and otherwise stays dark and waits for the hold to decay (warning in the log after 10 s). Hold time measured
(board on battery, `devman/action?device=power&action=powerOff` over Wi-Fi, timing how long `modes/status` kept
answering): the latch drops 0.3 s after the command, the board still answered 3.7 s after it and was gone by 6.2 s, so
R28/C15 hold the regulator for roughly 4 s (3.4-5.9 s). The board is dark but alive for that long after a long press.
This is a cosmetic wait only: the bootloader hook (`bootloader_components/panicbutton_boot_hooks`) latches POWER_EN in
`bootloader_before_init`, tens of ms after power-on, so the hold only has to bridge the button release to that point.
If the wait is to be shortened, R28 of 1 MΩ gives about 1.8 s and 470k about 0.9 s (hold scales with R28; C15 is not
to be made smaller than the bootloader needs - keep the hold at 0.5 s or more so an older bootloader without the hook,
which latches in `app_main` a few hundred ms later, still works). A fresh press of the button during that dark wait
(a press that starts after the button has been seen released since the latch dropped) now latches POWER_EN again and
the board carries on as if just switched on, so a quick "off then on" never looks dead (build 15, flashed 2026-11-29;
the USB software power-off still re-latches after 3 s, confirmed). Still to try on the unit: long press on battery,
release, press again within the few seconds dark - the LEDs should come back.

**microSD bring-up on the modified board (2026-11-30).** DAT3 is now on GPIO1 (the PSRAM chip select is not on
that net: GPIO1 stayed high in 20000 samples while PSRAM was written). Firmware: `RAFT_ENABLE_SD` in
`features.cmake` (both the CMake variable and the environment variable, or SD support is compiled out silently and
the FileManager keys do nothing), `FileManager` SD keys in `SysTypes.json`, internal pull-ups on GPIO1/34/35 in
`main.cpp`, and a new `SDFreqKHz` key (added to the local RaftCore/RaftSysMods in `raftdevlibs`, not yet pushed).
First result, the same at 20 MHz, 4 MHz and 400 kHz: the card (SDHC/SDXC, OCR 0xc0ff8000) initialised, CRC on,
the CID, CSD, SCR and SSR register reads (8-64 bytes) all succeeded, and the first 512-byte block read (CMD17, block
0) was accepted with R1 0x00 but the card never sent the data token: MISO stayed 0xFF for the whole 1 s wait (seen
with R1/MISO diagnostics added to a project copy of ESP-IDF's `esp_driver_sdspi`, since removed). Register reads come
from the card's controller and a block read is the first NAND access, so this pointed at the card's supply or the
card. **It was the card**: a different one (SanDisk SU04G, 4 GB, FAT32) mounted first time at 400 kHz, a 64 KB random
file put with `raft fs put --fs sd` read back with the same SHA-256, and `{"device":"synth","play":"/sd/dadsarmy.wav"}`
played the clip from the card. The diagnostics (driver override, DAT3 net check, debug log levels) are removed and
`SDFreqKHz` is back to 20000: the card mounts at 20 MHz, the 64 KB round trip is 3.2 s up / 4.0 s down over Wi-Fi
(the HTTP transfer, not the card, sets that) and the clip plays from the card. CLI gotcha: `raft fs` takes `--fs sd` for the card and
treats a remote path starting `sd/` as the card too, so `raft fs put <ip> f sd/f` on the local FS lands in a `local/sd`
folder that only `raft fs delete -y <ip> local/sd/f` can remove. Retest script: `scratchpad/sd_retest.ps1` (resets
over Wi-Fi, captures the serial log).
Also noted: with the lid off IR3 reflects nothing and reads
0 mV, which the firmware treats as the plunger held (words red, long and set-up gestures); the saved calibration
range for IR3 is then 0-0 and must be cleared once the lid is back.

| Piece | Where | Built | Notes |
|-|-|-|-|
| `PanicButton` SysType | `systypes/PanicButton/` | yes | Hostname `panicbutton`, station + access point `PanicButton` (so the set-up page is reachable with no home Wi-Fi), 30 min idle-off, `criticalOffS` 60, LED segments `side` / `dont` / `panic` / `words`, the three new devices. Partition table: app 2.5 MB, file system 1.375 MB. The certificate bundle is the common-roots set. |
| Per-sensor thresholds | `PanicButtonLight` | yes | `pressThresh` / `releaseThresh` take a number or an array; actions `pressThreshCh`, `releaseThreshCh`. IR3 at 45 / 30 in the SysType. |
| LED segments and patterns | `PanicButtonLEDs`, `PanicButtonLEDPatterns.h` | yes | Any configured segment gets a pattern action of its name; a JSON command carries pattern parameters (`{"seg":"words","pattern":"Alternate","params":{...}}`, `rgb`, `off`); patterns `Alternate` (the two words in turn) and `Beat`; `pulse` (three flashes); the long press fills the words when there is no ring; `off` and `setAll` cover every segment but the side LED. |
| Clips | `PanicButtonSynth`, `ESP32Synth` | yes | WAV files in `/local/clips` on a reserved voice: actions `play` (a map of the clip names) and `stopClip`, attributes `clip` and `clipMs`; IMA ADPCM decoding added to the engine's stream reader (mono, blocks up to 2 KB; the ring buffer is now 4096 samples); `playClipPath` for the voice reply. |
| Mode engine | `components/PanicButtonModes` | yes (tree: P8, 2026-12-03) | Gestures from `light.pressed`; the selector (random or a sub-mode) and the tree of sub-modes built from the action files' `submode` keys (kinds one-shot / toggle / request from the files; `voice` built in); selection state in NVS (`mode`, the toggle variant on, pins, disabled variants, weights, cycle flags); random as a shuffled, weighted bag (each variant once before repeats; never the same twice running); per-sub-mode cycle-in-order or bag; pinning; REST `modes/tree` and `modes/select` (GET with `mode=`, `pin=<submode>:<variant>`, `en=`/`w=`/`cycle=`/`all=` with `v=`); the old `random` / `panic` config lists only seed weights and the panic order; white-only lights; low-battery and critical actions; the sequencer with `play`, `synth` (notes with glides, chords, repeat), `leds`, `home`, `wait`, `say`, `script`, `stopAll` steps; REST `modes/status` and `modes/actions` for the page. |
| Action files | `systypes/PanicButton/FSImage/actions/` | yes (41 files, 2026-12-03) | Every variant carries `submode`, `variant` (title) and optionally `ord` / `w`: panic (dive, klaxon, redalert, siren, keepcalm, divehorn, dolphin, subalarm, submarine), party (one toggle file `party` with `on` / `off`, replacing partyon / partyoff), fun (dadsarmy, dontpanic2, rickroll, rickroll_synth, sadtrombone and the Monty Python clips), cars (lightsout, f1car, v10, fernando, boxbox, hulkenberg, vanzini); roles battery, lowbatt, cantreach, setup. Lights white only. Originally: rickroll (clip) and rickroll_synth (chip-tune), dive, dadsarmy (clip), keepcalm, redalert, sadtrombone, siren, battery, lowbatt, partyon, partyoff, cantreach, setup. Actions that need a missing clip are left out of the lists. |
| Home Assistant link | `components/HomeLink` | yes | HTTP(S) on its own task, settings in NVS (token write-only), scripts by key, online poll, Cloudflare service token headers, REST for the page. |
| Voice assist | `components/PanicButtonVoice` | yes | Prompt, mic handover (`PanicButtonMic::suspend` / `resume`), capture to PSRAM with a noise-floor VAD, `/api/stt/<provider>`, `/api/conversation/process`, `/api/tts_get_url` + download to `/local/tts.wav` and play; tease on an error reply or by `teasePct`; words red while listening. Compiled in only with `PANICBUTTON_VOICE`. **2026-12-05:** two backends: the assistant service (§6.7: one POST to `/assist`, the intent to the mode engine, the reply from `/tts`) when `assistUrl` is set, else HA; `askFile` / `{"sendFile"}` to send a WAV from the file system instead of recording; result 8 = a command for the button was done; `heard` / `intent` in `modes/status`. Tested on the board against `local_server.py --mock` (2026-12-05). |
| Assistant service | `Cloud/assist` | yes, deployed 2026-12-05 (Lambda `panicbutton-assist`, eu-west-2; the board's send-a-file test ran against it: 4.5 s to the intent, 4 s more for the spoken reply) | `handler.py` (routes `/health`, `/assist`, `/tts`, `/webhook`; Transcribe streaming, `grammar.py`, Bedrock converse, Polly), `deploy.py` (boto3: role, Lambda, Function URL, device key), `local_server.py` (the same handler on any machine; `--mock` for firmware tests without AWS), `test_grammar.py` (49 phrases), `test_assist.py` (a client). `HomeLink` settings `assistUrl`, `assistKey`, `webhook`; `home/probe`; `homeReady()`; the webhook route for `callScript`. |
| Microphone | `PanicButtonMic` | yes (tested 2026-12-03) | Levels only (no audio path out, §6.3). `modes/status` carries a `mic` block (`on`, `spk`, `level`, `peak`, `clip`, `loadPct` and the wake word's values) for the page. |
| Power | `PanicButtonPower` | yes | Activity from the plunger (`light.pressed`) and the mode engine (`modes.busy`). |
| Web UI | `systypes/PanicButton/WebUI/` | yes (P7, 2026-12-02) | React 18 + TypeScript + Parcel 2, built by Raft's WebUI step (`UI_SOURCE_PATH` in the PanicButton `features.cmake`) into `fs.bin` as `index.html.gz` + one JS and one CSS bundle, 56 KB gzipped in all. Tabs: Mode (selector, running bar, press / next / stop, volume, the actions grouped by the panic, random and party lists with Try), Voice (state, ask / cancel, tease %, the HA pipeline names, a wake-word placeholder), Home (settings, scripts with the HA picker, tests), Sounds (the microphone live: level bars, pitch, centroid, octave bands, events, loud / clap settings and a speaker self-test, added 2026-12-03; clips on card and flash, music on the card with a start / end / fade tester, upload to any of the three folders, which now rescans the clip folders), Button (live reading, calibration, thresholds), Device (power, Wi-Fi join, firmware, restart, log). Polls `modes/status` once a second while visible. Replaces the plain `FSImage/index.html` (removed). Verified served gzipped by the board on build 32; layout checked on build 34 with `devdocs/tools/webui_shots.py` (Playwright driving the PC's Chrome at phone and desktop sizes: no overflow, no console errors); Mode tab rebuilt on 2026-12-03 for the tree: the selector shows every sub-mode with its on-count, each sub-mode card lists its variants with an on/off switch, weight, Only/All (pin) and Try (On/Off for party), plus In order / Shuffled and All on / All off; every change goes through `modes/select`. |
| Repo and build | `PanicButton/Firmware/` | yes | One SysType, `PanicButton`. No MicroPython in this build. |
| Dice mode | `PanicButtonModes` (`KIND_DICE`) | yes (2026-12-03) | A built-in sub-mode like voice: random never rolls the dice; the double press reaches it after voice (2026-12-12; until then it was chosen from the Mode tab or by voice only). A press (or the page's Roll, `{"roll":1}`) plays the `diceroll` clip (dice on wood, in flash; a chip-tune rattle if it is missing) while the words flicker, then for each die flashes the words its number of times while the number is spoken from the clips `one`..`six` (Piper speech in flash, committed; the last die after an `and`). Without the clips each die is counted out on the bell. How many dice (1-6) is `modes/select?dice=N`, kept in NVS; `modes/status` and `modes/tree` carry `dice: {n, last[]}` and the page shows the faces and the total. |
| Clip tool | `devdocs/tools/clips.py` | yes | `add` (trim, normalise, ADPCM), `tts` (from HA), `list`, `check`. Clips are git-ignored. |

**To check on the board first (P0 / P1):** which word each LED run sits under; 50 presses with no misses; the
double-press and long-press timings in the hand; the reboot seen during `tune.py` (PR #8) under the new actions;
the clips' levels against the synth's.

**Not done:** the HA side (the scripts `panicbutton_party_on` / `_off`, an Assist pipeline, Piper TTS); the clips
themselves (made on the owner's machine with `clips.py`); speaking the IP address (the `setup` action plays a
reminder clip instead); a privacy review of `PanicButtonVoice` by someone other than its author.

## 13. Revision of 2026-12-02: web UI, mode tree, speech in and out

**Why.** The brief's four modes were built as four lists in the SysType, chosen with a double press. In use that
is too blunt: which rave track, which panic joke, whether the voice teases, all need changing without a reflash and
by someone who is not holding the button. So the modes become a tree of sub-modes and variants (§4.2) chosen on a
web UI (§8) that is good enough to be the normal way of operating the device, which makes the Wi-Fi a requirement.
At the same time the voice side gains a local wake word (§6.6) and a local-first speech output path (§6.5).

**Flash.** The build as of 2026-12-02 (build 31) is 2.02 MB in a 2.5 MB app slot, with the file system image at
1.375 MB holding 250 KB (the clips moved to the card), and the table fills the 4 MB part. With microWakeWord the
model is a file in LittleFS, so **the partition table does not change**. The app slot takes the TFLite Micro
runtime and the feature frontend (a few hundred KB) within its 480 KB spare; `RaftMicroPy` leaves this SysType's
`RAFT_COMPONENTS` anyway (168 KB of flash in the link map, and it is disabled) to keep a margin. Only the WakeNet
fallback would need a `model` partition, in which case: app slot 2.25 MB, `fs` 768 KB, `model` the ~0.9 MB left,
with the model file's size checked first; OTA was already ruled out (§11).

**RAM.** microWakeWord's arena and feature buffers are some tens of KB in PSRAM; after the 2026-12-01 work the
device idles with 98 KB internal free (56 KB minimum) and 1.63 MB of PSRAM free, so it fits with room to spare,
and the internal minimum should stay above 40 KB (P10's gate). The web UI costs the device nothing at run time
beyond the web server's existing connections. The TTS cache is on the card.

**Decisions of this revision (confirmed by Rob, 2026-12-02):** the wake word is **a name and "Panic"**, trained with
microWakeWord, so the engine choice follows from the word; sub-modes `panic`, `party`, `fun`, `voice`; `random` as
a shuffled cycle rather than independent draws; voice variants excluded from random unless marked; wake word off
until enabled in the UI; polling rather than WebSocket in the UI; MicroPython dropped from the PanicButton build.


## 14. Changing modes by voice (plan of 2026-12-04)

**Implemented 2026-12-05, in the assistant service (§6.7).** The grammar of §14.3 is `Cloud/assist/grammar.py`
(with its phrase table test), run in the service on the text from speech-to-text, and the device acts on the intent it
returns (`PanicButtonModes::voiceIntent`); the confirmation is spoken by the service's TTS rather than pre-made clips, so no
`mode_*` clips were needed. Of the open points in §14.6: bare mode words are accepted in utterances of three words or
fewer; voice from other modes waits for the wake word; the spoken name is the confirmation; volume is not in. The rest of
this section is the plan as written.

Today the mode is chosen by the double press (random, then each sub-mode in turn) or from the web page. The aim
here is to say it instead: in the voice sub-mode, press and say "party mode"; later, with the wake word (§6.6),
the wake word and "car mode" from across the room. The device switches, says the mode's name, and the words settle into
that mode's idle pattern.

### 14.1 Where the words get understood: three options

| | A. On the device, from the speech-to-text result | B. In Home Assistant | C. On the device, no network |
|-|-|-|-|
| How | `PanicButtonVoice` already gets the heard text back from HA's STT (§6.1 step 3) before it asks HA's conversation agent. A small matcher in `PanicButtonModes` sees the text first; a mode command is acted on and confirmed with a clip, and HA's agent never sees it. Anything else goes on to HA as now. | HA custom sentences (`conversation:` intents) and an intent script that calls the device's `modes/select` REST (a `rest_command`). | A speech-command recogniser on the ESP32-S3: esp-sr MultiNet (English, custom phrases from phoneme strings) or one microWakeWord model per phrase listened for in the seconds after the wake word. |
| Needs | HA's STT set up (as every voice request does); nothing else in HA | HA YAML per device and the device reachable from HA; a copy of the mode list kept in HA | MultiNet: a `model` partition (about 1 MB plus the AFE's RAM: check esp-sr's model table) and so the flash re-plan of §13; per-phrase models: 7 x 50-150 KB in LittleFS and 7 detectors running at once |
| Latency | The STT round trip, as any request today (2-5 s with Whisper on a Pi; well under 1 s with a faster STT host) | STT plus HA's intent run plus the REST call back | Under a second |
| Works offline | No (the words go to STT) | No | Yes |
| Where the logic lives | Firmware, beside the page's `modes/select` | HA | Firmware |

**Decision proposed: A now, C later, B for free.** A is a few hundred lines, uses the text the device already
has, keeps every way of changing the mode (double press, page, voice) inside `PanicButtonModes`, works the same from a
press or from the wake word, and can be tested by typing phrases at the device. B needs no firmware at all: HA
automations can already call `modes/select?mode=party`, so it is documented in §7.1 as an extra, not built. C is
the right long-term answer for a device that should work with the house offline, but it needs the P10 engine work
and the flash re-plan; the matcher below takes a text string from anywhere, so a local recogniser can feed it later
without touching the mode logic.

### 14.2 The flow (option A)

1. A voice request starts as now: a press in the voice sub-mode, the Voice tab's Ask, or (P10) the wake word.
   Prompt, capture, STT (§6.1 steps 1-3) are unchanged; so is the privacy position of §6.3: the audio goes to the
   configured HA and nowhere else. For a mode command the *text* now stays on the device too.
2. `PanicButtonVoice` has the text. Before `sendConverse()` it calls a **heard handler** that `PanicButtonModes` registered
   at start (`setHeardHandler(std::function<bool(const String& text, String& replyClip)>)`; the cast from the
   `RaftDevice*` it holds is under `PANICBUTTON_VOICE`, which both components already require).
3. The handler normalises and matches the text (§14.3). Matched: it acts (select, next, toggle, dice), sets the
   reply clip, and returns true; `PanicButtonVoice` plays the clip (or the done jingle when the clip is missing) and
   finishes with a new result, `RESULT_LOCAL` ("did it on the device", 8 in the status), so the Voice tab and the
   log show what happened. Not matched: `sendConverse()` as now, and HA's agent handles the request.
4. The confirmation is the mode's **spoken name**: `mode_panic`, `mode_party`, `mode_fun`, `mode_cars`,
   `mode_voice`, `mode_dice`, `mode_random` ("Panic mode.", ... "Random."), made with Piper as the number clips were
   (`clips.py add` from Piper's WAV, `en_GB-cori-high`; the recipe is in the clips README) and committed to the
   public repo as our own output. About 7 x 12 KB; the flash file system has 900 KB free. Then the words take the
   mode's idle pattern through the existing `setSel()`, with its jingle off (the name replaces it). A missing
   clip falls back to the jingle.
5. Status and log: `voice.heard` (the last text) and `voice.intent` (`mode:party`, `next`, `party:on`, `dice:3`,
   `roll`, `query`, `none`) in `modes/status`; one log line, `voice: heard "party mode" -> mode party`.

### 14.3 What is understood (the grammar)

Normalise first: lower case, punctuation and extra spaces out, the leading name (`ASSIST_WAKE_NAME`), with or without "hey" or "panic",
dropped (press-to-talk users will say the name anyway; after the wake word it is not in the capture), "please"
and "the" dropped. Then match, in this order of precedence:

| Phrase shapes | Does | Says |
|-|-|-|
| `(switch | change | go | set) [to] <mode> [mode]`; `<mode> mode`; a bare `<mode>` when the whole text is 3 words or fewer | selects that sub-mode (or random) | the mode's name |
| `next [mode]` | as the double press (random, then each sub-mode in turn, dice included since 2026-12-12) | the new mode's name |
| `(what | which) mode` | nothing | the current mode's name |
| `party on`, `start [the] party`; `party off`, `stop [the] party` | the party toggle on / off (selects party first) | nothing extra: the party's own on / off sounds |
| `stop`, `[be] quiet`, `shush` | stops whatever is playing (as the long press) | nothing |
| `roll [the] dice`; `roll <one..six> dice`; `<one..six> dice` (or a digit) | selects dice; sets the count when given; rolls when "roll" is said | the roll itself (dice sound, then the numbers) |

`<mode>` is any sub-mode name from the tree, so a new sub-mode from an action file is understood by its name with
no code change, plus aliases from the modes device's config (`voiceAliases`), proposed as: panic: "emergency";
party: none; fun: "funny", "jokes", "silly"; cars: "car", "formula one", "f1", "racing", "grand prix"; voice:
"assistant", "wishes"; dice: "die", "roll"; random: "surprise me", "anything", "shuffle", "mix it up". Numbers as
words or digits ("two dice", "2 dice").

Everything else is **not** a mode command and goes to HA. The two rules that keep it that way: a mode word only
counts with a mode verb, the word "mode", or on its own in a short utterance; and HA's verbs ("turn", "play",
"dim", "open"...) never match here. So "turn the party lights on" and "play some car music" reach HA unchanged.
`voiceModes: 0` in the config (and a switch on the Voice tab) turns the grammar off altogether.

### 14.4 Code

- `components/PanicButtonModes/VoiceIntents.h/.cpp` (new): the matcher as a pure function, `Intent match(const char*
  text, const std::vector<std::string>& modeNames, const AliasTable&)`, on plain `std::string` so it compiles on
  the PC. `Intent` carries the kind (mode / next / query / party / stop / dice / none), the mode index, the dice
  count and whether to roll.
- `PanicButtonModes`: `voiceHeard(text, replyClip)` applies an `Intent`; registers itself with the voice device in
  `findDevices()`; `voiceAliases` and `voiceModes` from the config; `{"heard":"<text>"}` in `sendCmdJSON` injects
  text for tests and the page; `voice.heard` / `voice.intent` in `apiStatus`.
- `PanicButtonVoice`: the handler hook, called in `STATE_STT` on success before `sendConverse()`; `RESULT_LOCAL`; the
  reply clip then `finish()`. The §6.3 header comment gains one line: a recognised mode command is acted on from
  the text and not sent on to the conversation agent.
- Clips: the seven `mode_*` clips (above), listed in `clips.json` and the clips README's table.
- Web UI, Voice tab: a "Say a mode" card with the phrase table, the last heard text and what the device did, a
  "Try a phrase" text box (sends `heard`, no microphone involved), and the on / off switch. `api.ts` gains the
  two status fields.
- Docs: §6.6 "What happens on the word" gets one sentence (mode commands are handled on the device), §7.1 a line
  that HA automations can call `modes/select`, §12 the status row when done.

### 14.5 Testing

1. **Host test** for the matcher, like `PanicButtonMic/test`: a table of about forty phrases with the expected intent,
   half of them negatives that must fall through to HA ("turn the party lights on", "play some car music", "what's
   the weather", "panic stations" with no verb in a long sentence), run with `g++` on the PC.
2. **On the board without speaking:** `devman/cmdjson` with `{"device":"modes","heard":"car mode"}` for each row
   of the table, watching `modes/status` and the words; the clips play; the Try box on the page does the same.
3. **End to end with speech**, once this board has its HA pipeline set in the Home tab (it shows "not set up" at
   the moment): press in voice mode and say each phrase; then the negatives, which must reach HA and get its
   answer or the tease.
4. Acceptance as in P11 (§10).

### 14.6 Open points for Rob

1. **Bare mode words.** "party" on its own switching modes is convenient but means any short request with a mode
   word in it is taken as a mode change ("cars?"). Proposed: accept it when the utterance is 3 words or fewer.
2. **Voice from the other modes before P10.** Today a voice request needs the voice sub-mode (or the page). The
   wake word will remove that. An interim gesture (say, a triple press) for "listen" is possible but adds a gesture
   to learn; proposed: wait for P10.
3. **The confirmation.** Spoken name (proposed) or the existing bell jingle plus the pattern change only.
4. **Scope.** Volume ("louder", "quieter") and "say the IP address" would fit the same grammar for a few lines
   each; proposed: volume yes, in the same step.
