# Sound clips

WAV files played by the synth device's `play` command (`devman/cmdjson?body={"device":"synth","play":"<name>"}`; the `play` action, `devman/action?device=synth&action=play&v=<n>`, takes the clip number), by the
mode engine's `play` steps and by the voice component. The name is the file name without `.wav`. The firmware looks
in two folders, the microSD card's `/sd/clips` first and this folder (flash, `/local/clips`) second, and the first
folder with the name wins.

**What goes where:** the clips that must play without the card, the safety prompts (`battery`, `cantreach`, `setup`)
and the voice prompts, belong here in flash. Music and the fun clips go on the card: `/sd/clips` for clips and
`/sd/music` for full tracks (made with `clips.py tracks`). A full track also serves as a hook: a `play` step or
command with `start`, `end` and optionally `fade` (seconds) plays only that part, fading out before the end.

**Party songs:** whole songs in the card's `/sd/party`, each one a selection in party mode (a press plays one from a shuffled list; random never plays them). The mode engine reads the folder at start-up, titles from its `tracks.json`. Made from the sounds repo's `recipe.json` (its `party` list, FLACs bought on Qobuz in the Music folder): `clips.py rebuild <recipe.json> --party-out <folder>` (32 kHz 16-bit PCM, about 12 MB a song), then copy the folder to the card in a card reader as `party` - over Wi-Fi (`upload_clips.py --dest sd/party`) 200 MB takes hours, and over serial (`raft fs put serial:COM20 ... --fs sd`) it runs at about 1 KB/s.

**Format:** mono, 16 kHz (8 kHz for speech is fine), 16-bit PCM or **IMA ADPCM** (4 bits per sample, 8 KB/s at
16 kHz, so about 2.5 minutes fit in the 1.3 MB file system; on the card PCM is fine, 32 KB/s). Make them with
[devdocs/tools/clips.py](../../../../devdocs/tools/clips.py):

```
python devdocs/tools/clips.py add rickroll "Never Gonna Give You Up.mp3" --start 43.0 --end 55.5
python devdocs/tools/clips.py add rickroll "Never Gonna Give You Up.mp3" --start 43.0 --end 55.5 --pcm --out F:\clips
python devdocs/tools/clips.py tracks "%USERPROFILE%\Downloads\PartyMusicExtracted" F:\music
python devdocs/tools/clips.py tts wish "Your wish is my command" --url http://homeassistant.local:8123 --token ...
python devdocs/tools/clips.py list
python devdocs/tools/upload_clips.py <folder-of-wavs> --host panicbutton.local --dest sd/clips   # over Wi-Fi, then a synth rescan
```

**Only `README.md`, the manifest, the spoken numbers and the voice prompts are committed.** The other clips are ignored by git
(`.gitignore`): recordings of commercial music and broadcasts are fine on this one-off personal device but must not
go into a product build or a public repository. They are kept in the private repo `robdobsn/PanicButtonSounds` (its `install.py` copies them back into this tree and `SDCard/clips`). Speech we make ourselves is fine to commit: `one` to `six`, `and` and the voice prompts (`wish`, `tease`, `done`,
`pardon`, `cantreach`, `battery`, `setup`; 2026-12-07) and the mode names (`mode_random` .. `mode_dice`; 2026-12-12)
were made with Piper on the PC (voice `en_GB-cori-high`, `python -m piper -m en_GB-cori-high -f six.wav -- six`,
then `clips.py add six six.wav`; "and" needs a full stop, `"and."`, or Piper stretches it to six seconds). `wish`, `tease`,
`pardon` and `cantreach` were remade on 2026-12-24 with Amazon Polly's Arthur, the voice of the default mood's replies.

| Clip | Used by | Source |
|-|-|-|
| `rickroll` | action `rickroll` | Rick Astley, Never Gonna Give You Up (chorus, 10-15 s) |
| `dive` | action `dive` | "Dive! Dive! Dive!" (any submarine film) |
| `dadsarmy` | action `dadsarmy` | Dad's Army, Corporal Jones: "Don't panic! Don't panic!" |
| `wish` | voice assist prompt | Amazon Polly (Arthur): "Your wish is my command." (committed) |
| `tease` | voice assist, request not understood or not possible | Amazon Polly (Arthur): "Nah, only teasing." (committed) |
| `done` | voice assist, done (when TTS is off) | Piper: "Done." (committed) |
| `pardon` | voice assist, nothing heard | Amazon Polly (Arthur): "Pardon?" (committed) |
| `cantreach` | anything that needs Home Assistant when it is unreachable | Amazon Polly (Arthur): "Sorry, I can't get through right now." (committed) |
| `battery` | critical battery, before switching off | Piper: "I need charging." (committed) |
| `partyon`, `partyoff` | party mode | A rave stab; "Party's over" |
| `klaxon`, `divehorn`, `dolphin`, `subalarm`, `submarine` | panic variants (in flash: they must work without the card) | Submarine klaxon, dive horn, USS Dolphin alarm, a submersion alarm (8 s), inside a diving submarine (10 s) |
| fun clips (on the card, `/sd/clips`) | fun variants | dontpanic2, knightsni, sirrobin (12 s), runaway, ni, pythonfart, messiah, messagesir, notdead, complaint, fartdirection, deathawaits, bringdead, perfectfart, looney, favcolour, prayformercy, thatisnasty, loveofmylife: Monty Python, Dad's Army and others |
| cars clips (on the card) | cars variants | lightsout, f1car (8 s), v10, fernando (10 s), boxbox, hulkenberg, vanzini (10 s): Formula One |
| `setup` | very long press | Piper: "Set me up at panic button dot local." (committed) |
| `diceroll` | dice mode, before the numbers (in flash; without it the engine plays a chip-tune rattle) | freesound: dice roll on wood (1.4 s) |
| `one` .. `six`, `and` | dice mode (the mode engine speaks each die: "three ... and five") | Piper `en_GB-cori-high`, committed |
| `mode_random`, `mode_panic`, `mode_party`, `mode_fun`, `mode_cars`, `mode_voice`, `mode_dice` | the double press: the new mode's name is spoken ("Panic mode.", "Car mode."). A mode without its `mode_<name>` clip gets the old jingle and flash count | Piper `en_GB-cori-high`, committed |

A missing clip is skipped: the actions still play their synth parts, and the voice component falls back to its
jingles.
