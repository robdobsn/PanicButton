# PanicButton firmware

Firmware for the Panic Button, built on the [Raft framework](https://github.com/robdobsn/RaftCore/wiki) for an
ESP32-S3-MINI-1 (N4R2: 4 MB flash, 2 MB PSRAM).

**The design rule: every capability is a Raft device.** Each device has a device type record that describes the
attributes it publishes and the actions it accepts. Every orchestrator uses those same published values and actions:
the raftjs dashboard and raftpy from outside, and the mode engine on the board.

## Devices

| Device | What | Implemented as |
|-|-|-|
| Synth (`synth`) | Synthesiser through I2S1 to a MAX98357A amp and speaker. Actions: `noteOn`, `noteOff`, `allOff`, `glide`, `glideMs`, `velocity`, `bend`, `vibrato`, `instrument`, `volume`. Publishes the notes that are sounding and their levels | Static device class [components/PanicButtonSynth](components/PanicButtonSynth), based on the ESP32Synth engine (MIT) |
| Power (`power`) | Power button (long press switches off; a fresh press in the few seconds the board runs dark on the hold capacitor switches it back on), USB present, charging, battery level and state, standby when idle on battery (Wi-Fi paused, the LEDs and mic off, the IR scan slowed to 50 ms; any activity wakes it, a tap included, the press of the big button also doing what it does; fully off after `standbyMin`, 8 hours, or at low battery; no light sleep, so USB stays usable). Actions: `powerOff`, `idleOffS`, `idleOffConnS`, `criticalOffS`, `standbyMin` (0: straight off as before), `standbyTest` (seconds of standby now, even on USB). Its debug JSON keeps the gauge's charge rate averaged awake and in standby (`ratePctH`) | Static device class [components/PanicButtonPower](components/PanicButtonPower), reading the analog front end [components/PanicButtonAnalog](components/PanicButtonAnalog) |
| Light (`light`) | The three IR finger sensors (IR1 and IR2 underneath at the rear, IR3 on top at the centre) and ambient light. Publishes `ir0`-`ir2` (reflected IR, mV), `prox0`-`prox2` (how close, 0-100), `pressed` (a bit per sensor) and `amb0`. IR3's reading falls when the thumb button is pressed (`fallsWhenPressed` in its config); the others rise as a finger nears. Actions: `pressThresh`, `releaseThresh`, `autoRange`, `lockRange`, `clearRange`, `rate`, `emitterDuty` (an emitter's brightness while pulsed, for a receiver that saturates) | Static device class [components/PanicButtonLight](components/PanicButtonLight), reading the analog front end |
| LEDs (`leds`) | 14 addressable LEDs: LED1-12 a clock face (LED1 at 12 o'clock by the USB connector), LED13 the centre, LED14 the side LED, which shows the power state. Actions: `brightness`, `off`, `setAll`, `setLed`, `ring` / `centre` / `side` (a pattern by name), `colour` | Static device class [components/PanicButtonLEDs](components/PanicButtonLEDs) on RaftCore's `LEDPixels`; it also switches the LED rail (GPIO41) |
| Microphone (`mic`) | Sound level and the **wake word detector**, a small keyword-spotting network run on the mic's own frames, its model a file (`/local/wake/wake_word.kws`). No audio leaves the device: only levels and the wake word's score and count come out. JSON commands `wake` (on/off, saved), `wakeSens` (0-100, 50 = the model's own threshold), `wakeReload`, `wakeTest` (replay a WAV from the file system through the detector; the scores land in `/local/wake_test.json`). Publishes `wake` (detections), `wakeScore`, `wakeOn`, `wakeLoaded`, `wakeUs` | Static device class [components/PanicButtonMic](components/PanicButtonMic); the detector is [WakeWord.cpp](components/PanicButtonMic/WakeWord.cpp), plain C++ with a host test in `test/` |
| IMU (`1_6a`, type `PanicButtonIMU`) and fuel gauge (`1_36`, type `MAX17048`) | Accelerometer and gyro in board-frame axes; battery voltage and charge | RaftI2C device type records ([devtypes/PanicButtonIMU.json](devtypes/PanicButtonIMU.json) and RaftCore's) |
| Modes (`modes`) | The panic button's mode engine: button gestures from the light device's `pressed` bit (press, double press for the next mode, whose name is spoken, long press stops, very long press runs `setup`; a press waits out the double-press window so a double press makes no sound of its own; `instantPress` makes one-shot modes and dice act on release instead), a **tree of sub-modes and variants** (one-shot: panic, fun, cars, and party, whose variants are the songs in the card's `/sd/party` - random leaves them out; built in: voice, which starts a request, and dice, which rolls and speaks 1-6 dice; a sub-mode may have a house scene, party's `party_on` / `party_off` scripts, switched on or off on the Mode tab and run as the first song starts and when the mode is left or stopped), the selector "random" or one sub-mode, and a sequencer that runs JSON action files from `/local/actions` (each file names its `submode`). Acts on the assistant's intents (a mode, next, party on/off, stop, the dice, the volume: levels 1-10 are tenths of the synth's setting) and, when the wake word is heard in the voice sub-mode (or in any mode with `wakeAlways` in its config), starts a voice request. REST `modes/status`, `modes/tree`, `modes/select` (`mode=`, `pin=`, `en=`, `dice=`, `scene=`), `modes/actions` | Static device class [components/PanicButtonModes](components/PanicButtonModes) |
| Voice (`voice`) | Press-to-talk voice assist: prompt, record, then either the assistant service in [../Cloud/assist](../Cloud/assist) (one POST: the text heard, a command for the button done on the device, a spoken reply) or Home Assistant's pipeline. **The one component that sends microphone audio off the device** (see its header). Actions: `ask`, `cancel`, `teasePct`; JSON `say`, `sendFile`, and `{"ask":1,"wake":1}` (a request that the wake word started: the `wakeClip` earcon, `ding`, instead of the spoken prompt). `{"recordFile":"/local/rec.wav","seconds":8}` writes the microphone raw to a file, the one way audio is ever stored, used only to hear what the button hears when training the wake word | Static device class [components/PanicButtonVoice](components/PanicButtonVoice), compiled in under `PANICBUTTON_VOICE` |
| Home and assistant link (`HomeLink` SysMod) | One HTTPS client on its own task (a connection is kept between requests to the same host for `keepAliveMs`, 15 s, so the reply's TTS skips the TLS handshake): home actions as Home Assistant scripts by name or as a POST to a webhook (a house without HA), the voice requests to the assistant service or HA, an online check. REST `home/settings`, `home/status`, `home/call`, `home/scripts`, `home/check`, `home/probe` | SysMod [components/HomeLink](components/HomeLink) |

The synth also plays **sound clips**: WAV files (16-bit PCM or IMA ADPCM, mono) through the `play` and `stopClip`
actions, on a voice reserved for them. Clips are found by name in `/sd/clips` (the microSD card) first and
`/local/clips` (flash) second, so the safety prompts live in flash and everything else on the card. `play` also
takes a full path (`/sd/music/track.wav`), and optional `start`, `end` and `fade` times in seconds play a part of a
file with a fade before the end point: `{"play": "/sd/music/levels-radio-edi.wav", "start": 43, "end": 55.5}`. So a
full track on the card doubles as a short hook. The same keys work in an action's `play` step.

**microSD (modified board only).** The v0.1 socket's DAT3/CS pin is the PSRAM chip select (GPIO26),
so the card cannot be used as built. On the board modified on 2026-11-30 that trace is cut and DAT3 is wired to
GPIO1 (test pad TP8). The PanicButton SysType then mounts a FAT32 card (not exFAT, so 32 GB or less) at `/sd` over SPI
(CLK 33, CMD/MOSI 34, DAT0/MISO 35, CS 1; `FileManager` keys `SDEnabled`, `SDCLK`, `SDMOSI`, `SDMISO`, `SDCS`,
`SDFreqKHz`). The board has no pull-ups on those lines, so `main.cpp` enables the chip's internal ones. The card is
mounted at boot only (insert it, then reset). Fill it in a PC card reader: `devdocs/tools/clips.py tracks <folder>
F:\music` converts a folder of recordings to full-length 16 kHz mono PCM WAVs named from the file names (about
2 MB a minute), and `clips.py add <name> <file> --out F:\clips` makes a single clip. Over Wi-Fi the `raft fs`
commands take `--fs sd` to work on the card
(`raft fs list --fs sd <ip>`, `raft fs put --fs sd <ip> track.wav music/track.wav`); a remote path starting
`sd/` is also taken as the card, so never name a local file that way. Play a clip from the card with
`devman/cmdjson?body={"device":"synth","play":"/sd/music/track.wav"}`.

## Building and flashing

```
raft build --docker -s PanicButton
raft flash -s PanicButton -p COM3
```

- **Hold the power button while flashing.** The board's 3.3 V regulator is kept on by `POWER_EN` (GPIO42). The
  firmware and a bootloader hook ([bootloader_components/panicbutton_boot_hooks](bootloader_components/panicbutton_boot_hooks))
  latch it on, but the chip's download mode doesn't run them.
- **Write the serial port in capitals** (`COM3`, not `com3`). Otherwise esptool can't find the USB device and falls
  back to a reset sequence that needs BOOT/RESET pressed.

## The PanicButton SysType

The SysType for the panic-button housing (7 LEDs under the words DON'T and PANIC, the IR3 plunger as the button, Wi-Fi
to Home Assistant). Plan and status: [devdocs/panic-button-plan.md](devdocs/panic-button-plan.md).

- Its own partition table ([systypes/PanicButton/partitions.csv](systypes/PanicButton/partitions.csv): a 2.5 MB app
  and a 1.375 MB file system for clips), file system image ([systypes/PanicButton/FSImage](systypes/PanicButton/FSImage):
  the action files, the clips folder, `wake/` for a wake word model), web UI ([systypes/PanicButton/WebUI](systypes/PanicButton/WebUI): a React +
  Parcel app that Raft's WebUI step builds inside the Docker container and gzips into the file system image; see its
  README for the Docker one-liner that builds it on its own) and config
  ([systypes/PanicButton/SysTypes.json](systypes/PanicButton/SysTypes.json): hostname `panicbutton`, standby after 30 minutes idle on
  battery and off after 8 hours of it, the `modes`, `voice` and `HomeLink` config, the LED segments `dont` / `panic` / `words`).
- The set-up page is at `http://panicbutton.local` once it is on the Wi-Fi, or on the button's own access point
  `PanicButton` (password `dontpanic`) at `http://192.168.4.1`. The hostname is the Raft friendly name: the SysType's
  default gives `panicbutton_xxxxxx` (the MAC's last six digits); set it once with the console command
  `friendlyname/panicbutton` (saved in NVS) for the bare name.
- **The wake word** (2026-12-08): a name and "Panic". No model is included, because the original is trained on the
  name of the person the button was made for; train one for your own name. Off on a fresh button; the Voice tab's *Wake word* card turns it on
  (saved), sets the sensitivity (50 is the model's own threshold; lower for fewer false wakes) and shows the live
  score. In the voice sub-mode, hearing the word plays the ding and opens the mic as a press would; `wakeAlways` in
  the `modes` config does that in every mode. Detection costs about two thirds of a core (one inference of 80 ms
  every 192 ms on its own low-priority task), so it shortens the battery run time. Measured from the PC speaker at
  the default sensitivity: 8 of 10 held-out-voice words, 1 false wake in 4 minutes of everyday speech, 7 in 4 minutes
  of near misses (the name with "Pan", a similar name with "panic"). The model (`/local/wake/wake_word.kws`, 34 KB) is
  trained on synthetic speech plus clips recorded through the button itself by [devdocs/tools/kws](devdocs/tools/kws)
  (its README has the pipeline and the numbers) and run by [components/PanicButtonMic/WakeWord.cpp](components/PanicButtonMic/WakeWord.cpp);
  a retrained one is uploaded with [devdocs/tools/upload_file.py](devdocs/tools/upload_file.py) and `{"device":"mic","wakeReload":1}`, no reflash.
- Clips are made with [devdocs/tools/clips.py](devdocs/tools/clips.py) and are not committed
  ([systypes/PanicButton/FSImage/clips/README.md](systypes/PanicButton/FSImage/clips/README.md)).
- **BLE is off** in this build (2026-12-01): BLE is compiled out
  ([sdkconfig.defaults](systypes/PanicButton/sdkconfig.defaults), `CONFIG_BT_ENABLED=n`) to give its internal RAM (BLE alone is 30-50 KB) to card streaming, HTTPS and the web server. The
  button is set up over Wi-Fi. Wi-Fi/lwIP, mDNS and mbedTLS allocate from PSRAM and the microSD FatFs uses 512-byte
  sectors for the same reason; the comments in sdkconfig.defaults say how to put BLE back.

## Configuration

[systypes/PanicButton/SysTypes.json](systypes/PanicButton/SysTypes.json):

- **`DevMan.Buses`:** I2C bus `I2CA` (SDA 18, SCL 17, 100 kHz).
- **`DevMan.Devices`:** the synth. Settings include:
  - pins and I2S port (I2S1, because the PDM microphone needs I2S0);
  - `sampleRate`, `voices`;
  - `maxVolume`, a hard cap for safe listening, and the start-up `volume`; with `saveVolume` (PanicButton) the last
    volume set is kept in NVS and used instead. The named value `volume` is the setting (%);
  - output buffering `outBufs` x `outBufFrames`, which sets the audio latency (32 ms by default);
  - `ampIdleOffMs`, after which the amp turns off when idle.

## Documentation

- [devdocs/panic-button-plan.md](devdocs/panic-button-plan.md): the plan for the button and the record of what was built: the sub-mode tree (panic, party, fun, cars, voice, dice), 30 minute
  auto-off, sound clips and the microSD card, the set-up web page at `panicbutton.local`, the Home Assistant link, the
  assistant service and the wake word.
- [../Cloud/assist/README.md](../Cloud/assist/README.md): the assistant service behind the voice mode (AWS Lambda
  or any machine): its API, moods, deployment and cost.
- [devdocs/tools/kws/README.md](devdocs/tools/kws/README.md): how the wake word model is made and checked, and how
  it performs.

---

## Raft project notes (from `raft new`)

The simplest way to build this application is to [use the raft command line interface](https://github.com/robdobsn/RaftCLI)

Follow the instructions to install the Raft CLI and then:

```
raft run
```

## Customising this app

A few things you will commonly want to change after the project is generated:

- **Raft library versions** (e.g. `RaftCore`, `RaftSysMods`, `RaftWebServer`, `RaftI2C`) — these default to the `main` branch. To pin a different branch, tag or commit, edit [`systypes/Common/features.cmake`](systypes/Common/features.cmake) and change the `@main` suffix on the relevant component name (for example `RaftCore@v1.2.3`).

- **Hardware and runtime settings** (e.g. I2C SDA/SCL pin numbers, BLE settings, WiFi AP credentials, enabled SysMods) — edit [`systypes/PanicButton/SysTypes.json`](systypes/PanicButton/SysTypes.json). I2C pins live under `DevMan.Buses.buslist` (the `sdaPin` / `sclPin` fields).

- **ESP-IDF version** — `set(ESP_IDF_VERSION "x.y.z")` in [`systypes/Common/features.cmake`](systypes/Common/features.cmake) sets the version used by `raft build` for every SysType, for both local and Docker builds. To build one SysType with a different version add the same line to [`systypes/PanicButton/features.cmake`](systypes/PanicButton/features.cmake) after the `include` of the Common file. For a local build the raft command line tool finds an installed ESP-IDF of that version, including ones installed with the [Espressif Installation Manager](https://docs.espressif.com/projects/idf-im-ui/en/latest/) (`eim install -i vx.y.z`). The `Dockerfile` takes the version as a build argument which `raft build` supplies from `features.cmake`; its default (set by `raft new` to match `features.cmake`) means it can also be built directly with `docker build`. Building with plain `idf.py`/CMake using a different ESP-IDF version is reported as an error. The ESP-IDF component manager's lock file is kept per SysType (`systypes/<SysType>/dependencies.lock`) so that SysTypes using different ESP-IDF versions or chips don't invalidate each other's - commit these files if you want repeatable builds.

- **Flash size, partition table, sdkconfig defaults** — see [`systypes/PanicButton/sdkconfig.defaults`](systypes/PanicButton/sdkconfig.defaults) and [`systypes/PanicButton/partitions.csv`](systypes/PanicButton/partitions.csv).

## Keep the Raft library versions in step

`RaftSysMods`, `RaftI2C` and `RaftWebServer` depend on features of `RaftCore`. In particular the concurrency-hardening changes merged to `main` in all four libraries in September 2026 must be used together: a version of one of these libraries that includes those changes will not build against a `RaftCore` that doesn't. The default `@main` takes care of this. If you pin versions in [`systypes/Common/features.cmake`](systypes/Common/features.cmake) then pin all of the libraries, and move them all forward together.

## Tasks and thread safety

Your SysMod's `setup()` and `loop()` functions, and any REST API endpoint handlers, run on the *main task*, which calls `loop()` on every SysMod in turn. Most of the Raft framework is owned by that task and is not protected by locks. This includes publishing and sending messages, the config object, network/WiFi control and LED patterns.

- On chips with more than one core the main task runs on the core chosen when the project was generated: core 1 if [`systypes/PanicButton/sdkconfig.defaults`](systypes/PanicButton/sdkconfig.defaults) contains `CONFIG_ESP_MAIN_TASK_AFFINITY_CPU1=y`, otherwise core 0. WiFi, BLE and other system tasks run on core 0, so on core 1 the main loop isn't held up by them - but it also runs truly in parallel with them, which makes the rules below matter more. A bus task configured with `"taskCore": 1` (e.g. I2C) shares core 1 with the main task and, having a higher priority, takes precedence over it.
- Don't call the framework from a task you create yourself. Pass the data to `loop()` using a `ThreadSafeQueue` or a `std::atomic` value and act on it there.
- Some callbacks are not made on the main task. Device data-change callbacks and poll-result callbacks for devices on a bus (such as I2C) run on the bus's worker task, possibly on the other core and at the same time as `loop()`. Keep them short, don't block in them, and hand the data over to `loop()` in the same way.
- If you see the error `... called from task other than main - NOT THREAD SAFE` in the log then a main-task-only function has been called from another task. This is a real bug in the calling code even if it appears to work. To find the caller, uncomment `add_compile_definitions(RAFT_MAIN_TASK_CHECK_ABORT)` in [`systypes/Common/features.cmake`](systypes/Common/features.cmake), which turns the error into an abort with a backtrace.
- [`systypes/PanicButton/sdkconfig.defaults`](systypes/PanicButton/sdkconfig.defaults) has a commented-out block of debug checks (assertions, lwIP thread-safety checking and heap poisoning) which is useful when tracking down crashes.

If `loop()` seems to stall, look for `loop sysMod <name> SLOW` warnings in the log, which name the SysMod that took too long. Console logging itself can block: on chips where the console uses the built-in USB Serial/JTAG peripheral, a log write waits for buffer space when no USB host is reading. `RAFT_LOGGER_USB_JTAG_WRITE_TIMEOUT_MS` in [`systypes/Common/features.cmake`](systypes/Common/features.cmake) limits that wait (log output is dropped instead).

Links to further information:

- [Raft command line documentation](https://github.com/robdobsn/RaftCLI)

- [Raft Framework documentation](https://github.com/robdobsn/RaftCore/wiki)
