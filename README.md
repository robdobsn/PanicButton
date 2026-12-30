# The Lucy Panic Button

A battery-powered "panic button" that looks like a standard 22 mm emergency-stop station: a yellow lid, a black
base and a red mushroom button. Pressing it lights a hidden DON'T PANIC message, plays sounds, rolls dice, drives
home automation, and answers questions when spoken to, through a press or the wake word "Lucy Panic". Inside is a
custom ESP32-S3 board, a LiPo cell and a 40 mm speaker; the only port is USB-C.

| Folder | What |
|-|-|
| [Firmware](Firmware) | The firmware, on the [Raft framework](https://github.com/robdobsn/RaftCore/wiki): the devices (speaker and synth, microphone with the wake word detector, LEDs, IR button, power), the mode engine, the voice assist, the Home Assistant link and the React set-up page served by the button. Its [README](Firmware/README.md) is the place to start; [devdocs/panic-button-plan.md](Firmware/devdocs/panic-button-plan.md) is the plan and the record of what was built |
| [Cloud/assist](Cloud/assist) | The assistant service behind the voice mode: one Python file that runs as an AWS Lambda or on any machine, so the button needs no home automation system to listen, understand and answer. [README](Cloud/assist/README.md) |
| [Enclosure](Enclosure) | The printed enclosure in Python + build123d: the shell (lid, base, light tubes, message inserts), the button guide, the reference models of the board, cell, speaker and red cap, and a stack-up study. `output/` holds the 3MF print files and renders. The scripts load a STEP model of the board (`pcb_model/board.step`) that is not included, so they need one to run; the print files don't |
| [devdocs/panic-button-design-plan.md](devdocs/panic-button-design-plan.md) | The mechanical design plan: measurements of the original e-stop station, the architecture, stages and decisions |

**Privacy.** The microphone's samples never leave the board except for one voice request at a time, after the
owner pressed the button or said the wake word and heard the prompt, to the assistant service or Home Assistant
URL the owner configured, with the message lit red for the whole capture. The wake word is detected on the
device. The firmware's component headers (`PanicButtonMic.h`, `PanicButtonVoice.h`) state the rules and must be reviewed with
any change.

**Sounds.** The recordings of commercial music and broadcasts that the one-off device plays are not in this
repository (see [Firmware/systypes/LucyPanic/FSImage/clips/README.md](Firmware/systypes/LucyPanic/FSImage/clips/README.md));
the speech made with Piper, the earcon and the wake word model are.

**Licence.** [MIT](LICENSE). The synthesiser engine is a modified copy of ESP32Synth, also MIT, with its own
[licence](Firmware/components/PanicButtonSynth/LICENSE-ESP32Synth).


**Licence.** [MIT](LICENSE). The synthesiser engine is a modified copy of ESP32Synth, also MIT, with its own
[licence](Firmware/components/PanicButtonSynth/LICENSE-ESP32Synth).
