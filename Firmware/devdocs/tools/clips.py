#!/usr/bin/env python3
"""Make sound clips for the Lucy Panic Button (devdocs/panic-button-plan.md 5.3).

Clips are mono WAV files played by the synth device's "play" action; the firmware finds them by file name in its
clip folders (the SD card's /sd/clips first, then /local/clips in flash). Flash clips are IMA ADPCM (16 kHz, 4 bits
per sample, 1024-byte blocks: 8 KB/s) so they fit; files for the SD card can be 16-bit PCM (--pcm, 32 KB/s at 16 kHz).

    clips.py add <name> <source-file> [--start S] [--end S] [--rate 16000] [--gain dB] [--pcm] [--out DIR]
        Trim and convert a recording (any format ffmpeg reads). Loudness is normalised to -16 LUFS.
        --out writes to another folder (e.g. the SD card in a reader: F:/clips) instead of FSImage/clips.
    clips.py tracks <source-folder> <out-folder> [--rate 16000] [--adpcm]
        Convert every recording in a folder to full-length PCM WAVs named from the file names (lower case, letters,
        digits and dashes, no leading track number), for the SD card's music folder. A manifest tracks.json lists
        the names, seconds and sources. A full track also serves as a short hook: the play action takes
        {"play": "/sd/music/levels.wav", "start": 43.0, "end": 55.5} (seconds; "fade" too, default 0.4).
    clips.py rebuild <recipe.json> [--profile speaker|clean|restore] [--card-out DIR] [--flash-out DIR] [--only a,b]
        Every clip in the sounds repo's recipe from its source: 32 kHz 16-bit PCM for the card (flash clips too: the
        card's copy plays first), IMA ADPCM 16 kHz for flash. One fixed gain to -16 LUFS and a peak limiter, no
        level riding; the profile adds the speaker EQ and, for old speech, noise reduction (see PROFILES).
    clips.py tts <name> "<text>" --url http://homeassistant.local:8123 --token <token> [--engine tts.piper] [--lang en-GB]
        Make a clip from Home Assistant's text to speech (the prompts: wish, tease, done, pardon, cantreach, battery, setup).
    clips.py list
        The clips folder: name, seconds, bytes, format; and the total against the file system.
    clips.py check <file.wav>
        Say whether a WAV is one the firmware can play.

Needs ffmpeg on the PATH (or in the FFMPEG environment variable). Nothing here is committed: the clips folder is in
.gitignore.
"""
import argparse
import json
import os
import re
import struct
import subprocess
import sys
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
CLIPS_DIR = os.path.normpath(os.path.join(HERE, "..", "..", "systypes", "LucyPanic", "FSImage", "clips"))
FS_BYTES = 0x160000
BLOCK_BYTES = 1024          # IMA ADPCM block (2041 samples); the firmware's stream buffer holds 4096 samples


def run(cmd, **kw):
    print("  " + " ".join(cmd if isinstance(cmd, list) else [cmd]))
    return subprocess.run(cmd, check=True, **kw)


FFMPEG = os.environ.get("FFMPEG", "ffmpeg")

AUDIO_EXT = (".flac", ".mp3", ".wav", ".m4a", ".aac", ".ogg", ".opus", ".wma", ".aiff", ".aif")


def track_name(filename):
    """A clip name from a file name: no extension or leading track number, lower case, [a-z0-9-], at most 40 chars."""
    base = os.path.splitext(os.path.basename(filename))[0]
    base = re.sub(r"^\s*\d{1,3}\s*[-._ ]\s*", "", base)       # "01 Levels" / "01 - Levels" / "01. Levels"
    base = base.replace("&", " and ")
    base = re.sub(r"[^A-Za-z0-9]+", "-", base).strip("-").lower()
    return base[:40].strip("-") or "track"


# Processing for the button's small speaker (clips.py rebuild --profile): ffmpeg filters before the loudness gain.
# clean: none; speaker: cut the bass the speaker can't play (it only costs amp power and rattles) and lift the
# presence band; restore: speaker plus FFT noise reduction for speech. No compressor: many sources are already
# heavily companded. KEEP leaves the clip as it is (not rebuilt; a flash clip then plays from flash).
# Chosen by ear on the button (2026-12-13): speaker for speech (Dad's Army) and music (Rick Roll, much clearer);
# the sound effects (Submarine) and Dive kept their 16 kHz ADPCM versions (the recipe's "profile": "keep");
# restore's noise reduction did nothing audible for the better.
KEEP = None
SPEAKER = "highpass=f=150:p=2,highpass=f=150:p=2,equalizer=f=3000:t=q:w=1.2:g=3"
PROFILES = {
    "clean": {"speech": "", "music": "", "sfx": ""},
    "speaker": {"speech": SPEAKER, "music": SPEAKER, "sfx": KEEP},
    "restore": {"speech": "afftdn=nr=15:nf=-40:tn=1," + SPEAKER, "music": SPEAKER, "sfx": KEEP},
}
TARGET_LUFS = -16.0
MAX_PEAK_DB = -1.0          # the gain stops short of this true peak: quiet clips with loud peaks stay below target


def convert(src, dst, start=None, end=None, rate=16000, gain_db=0.0, pcm=False, chain=None):
    """ffmpeg: trim, mono, resample, normalise loudness, encode.

    chain None: one-pass loudnorm (its dynamic mode rides the gain, which pumps on companded recordings). chain a
    filter string ("" for none): processed at 48 kHz, measured, then one fixed gain towards TARGET_LUFS (no more
    than the peaks allow: a limiter flattened Submarine's sonar pings), a safety limiter that should not act and a
    dithered resample - nothing that moves the level over time."""
    trim = []
    if start is not None:
        trim += ["-ss", str(start)]
    if end is not None:
        trim += ["-to", str(end)]
    cmd = [FFMPEG, "-y", "-hide_banner", "-loglevel", "error"] + trim
    if chain is None:
        cmd += ["-i", src, "-ac", "1", "-ar", str(rate)]
        filters = ["loudnorm=I=-16:TP=-1.5:LRA=11"]
    else:
        pre = "aformat=channel_layouts=mono,aresample=48000" + ("," + chain if chain else "")
        r = subprocess.run([FFMPEG, "-hide_banner", "-nostats"] + trim + ["-i", src, "-af", pre + ",loudnorm=print_format=json",
                            "-f", "null", "-"], check=True, capture_output=True, text=True)
        m = json.loads(re.findall(r"\{[^{}]*\}", r.stderr)[-1])
        gain = min(TARGET_LUFS - float(m["input_i"]), MAX_PEAK_DB - float(m["input_tp"]))
        filters = [pre, f"volume={gain:.2f}dB", "alimiter=limit=0.89:attack=3:release=50:level=0",
                   f"aresample={rate}:dither_method=triangular"]
        cmd += ["-i", src, "-ac", "1"]
    if gain_db:
        filters.append(f"volume={gain_db}dB")
    cmd += ["-af", ",".join(filters)]
    if pcm:
        cmd += ["-c:a", "pcm_s16le"]
    else:
        cmd += ["-c:a", "adpcm_ima_wav", "-block_size", str(BLOCK_BYTES)]
    cmd += ["-fflags", "+bitexact", "-flags:a", "+bitexact", dst]
    run(cmd)


def wav_info(path):
    """Format tag, channels, rate, bits, block align, samples per block, data bytes, seconds."""
    with open(path, "rb") as f:
        data = f.read()
    if data[:4] != b"RIFF" or data[8:12] != b"WAVE":
        raise ValueError("not a WAV file")
    pos = 12
    fmt = None
    data_len = 0
    while pos + 8 <= len(data):
        cid = data[pos:pos + 4]
        clen = struct.unpack("<I", data[pos + 4:pos + 8])[0]
        body = data[pos + 8:pos + 8 + clen]
        if cid == b"fmt ":
            tag, ch, rate, _brate, balign, bits = struct.unpack("<HHIIHH", body[:16])
            spb = struct.unpack("<H", body[18:20])[0] if (tag == 0x11 and len(body) >= 20) else 0
            fmt = dict(tag=tag, channels=ch, rate=rate, bits=bits, blockAlign=balign, samplesPerBlock=spb)
        elif cid == b"data":
            data_len = clen
        pos += 8 + clen + (clen & 1)
    if not fmt:
        raise ValueError("no fmt chunk")
    if fmt["tag"] == 0x11:
        samples = (data_len // fmt["blockAlign"]) * fmt["samplesPerBlock"] if fmt["blockAlign"] else 0
    else:
        samples = data_len // max(1, (fmt["bits"] // 8) * fmt["channels"])
    fmt["dataBytes"] = data_len
    fmt["seconds"] = samples / fmt["rate"] if fmt["rate"] else 0
    fmt["fileBytes"] = len(data)
    return fmt


def check(path, quiet=False):
    info = wav_info(path)
    problems = []
    if info["tag"] not in (1, 0x11):
        problems.append(f"format {info['tag']:#x} (needs PCM 1 or IMA ADPCM 0x11)")
    if info["tag"] == 0x11:
        if info["channels"] != 1:
            problems.append("ADPCM must be mono")
        if info["blockAlign"] > 2048 or info["samplesPerBlock"] + 1 >= 2048:
            problems.append(f"ADPCM block too big ({info['blockAlign']} bytes, {info['samplesPerBlock']} samples)")
    elif info["bits"] not in (8, 16, 24, 32):
        problems.append(f"{info['bits']}-bit PCM")
    if info["rate"] > 32000:
        problems.append(f"{info['rate']} Hz is above the synth's 32 kHz")
    if not quiet:
        kind = "IMA ADPCM" if info["tag"] == 0x11 else f"PCM {info['bits']}-bit"
        print(f"{os.path.basename(path)}: {kind}, {info['channels']} ch, {info['rate']} Hz, {info['seconds']:.1f} s, {info['fileBytes']} bytes")
        for p in problems:
            print("  PROBLEM: " + p)
    return not problems


def cmd_add(args):
    out_dir = args.out or CLIPS_DIR
    os.makedirs(out_dir, exist_ok=True)
    dst = os.path.join(out_dir, args.name + ".wav")
    convert(args.source, dst, args.start, args.end, args.rate, args.gain, args.pcm)
    check(dst)
    update_manifest(args.name, out_dir=out_dir, source=os.path.basename(args.source), start=args.start, end=args.end)


def cmd_tracks(args):
    """Every recording in a folder (recursively) to a full-length WAV in the out folder."""
    srcs = []
    for root, _dirs, files in os.walk(args.source_folder):
        for fn in sorted(files):
            if fn.lower().endswith(AUDIO_EXT):
                srcs.append(os.path.join(root, fn))
    if not srcs:
        sys.exit("no recordings in " + args.source_folder)
    os.makedirs(args.out_folder, exist_ok=True)
    names = {}
    for src in srcs:
        name = track_name(src)
        n, base = 2, name
        while name in names:
            name = f"{base}-{n}"
            n += 1
        names[name] = src
    total = 0
    for name, src in names.items():
        dst = os.path.join(args.out_folder, name + ".wav")
        if os.path.exists(dst) and not args.force:
            print(f"{name}.wav exists (use --force to redo)")
        else:
            print(f"{name}.wav <- {os.path.basename(src)}")
            convert(src, dst, None, None, args.rate, 0.0, not args.adpcm)
        check(dst)
        total += os.path.getsize(dst)
        update_manifest(name, out_dir=args.out_folder, manifest="tracks.json", source=os.path.relpath(src, args.source_folder))
    print(f"{len(names)} tracks, {total / (1024 * 1024):.0f} MB in {args.out_folder}")


def cmd_rebuild(args):
    """Every clip in a recipe (the sounds repo's recipe.json) from its source: 16-bit PCM for the card (all of them,
    so the card's copy of a flash clip is the one that plays) and IMA ADPCM for flash. The recipe's "party" songs
    (whole tracks, a source path may be absolute) go to --party-out with tracks.json (their titles for the page)."""
    with open(args.recipe) as f:
        recipe = json.load(f)
    clips = dict(recipe.get("clips", {}))
    for name, c in recipe.get("party", {}).items():
        clips[name] = dict(c, where="party", kind=c.get("kind", "music"))
    src_dir = args.sources or os.path.join(os.path.dirname(os.path.abspath(args.recipe)), "sources")
    only = set(args.only.split(",")) if args.only else None
    for name, c in clips.items():
        if only and name not in only:
            continue
        chain = KEEP if c.get("profile") == "keep" else PROFILES[args.profile][c.get("kind", "speech")]
        if chain is KEEP:
            print(f"{name}: kept as it is")
            continue
        # A short fade in, and a fade out over the recipe's "fade" seconds before the cut (a clip from mid-song)
        if c.get("fade") and c.get("end") is not None:
            length = c["end"] - (c.get("start") or 0.0)
            chain = ",".join(f for f in (chain, "afade=t=in:d=0.02", f"afade=t=out:st={length - c['fade']:.2f}:d={c['fade']}") if f)
        src = os.path.join(src_dir, c["source"])
        fields = dict(source=os.path.basename(c["source"]), start=c.get("start"), end=c.get("end"), profile=args.profile)
        print(f"{name} ({c.get('kind')}, {c['where']})")
        if c["where"] == "party":
            if args.party_out:
                os.makedirs(args.party_out, exist_ok=True)
                convert(src, os.path.join(args.party_out, name + ".wav"), None, None, args.rate, 0.0, True, chain)
                update_manifest(name, out_dir=args.party_out, manifest="tracks.json", title=c.get("title", name), **fields)
            continue
        if args.card_out:
            os.makedirs(args.card_out, exist_ok=True)
            convert(src, os.path.join(args.card_out, name + ".wav"), c.get("start"), c.get("end"), args.rate, 0.0, True, chain)
            update_manifest(name, out_dir=args.card_out, **fields)
        if args.flash_out and c["where"] == "flash":
            os.makedirs(args.flash_out, exist_ok=True)
            convert(src, os.path.join(args.flash_out, name + ".wav"), c.get("start"), c.get("end"), 16000, 0.0, False, chain)
            check(os.path.join(args.flash_out, name + ".wav"))
            update_manifest(name, out_dir=args.flash_out, **fields)


def cmd_tts(args):
    """Home Assistant: POST /api/tts_get_url for a WAV, download it, convert."""
    os.makedirs(CLIPS_DIR, exist_ok=True)
    body = json.dumps({
        "engine_id": args.engine, "message": args.text, "language": args.lang,
        "options": {"preferred_format": "wav", "preferred_sample_rate": 16000, "preferred_sample_channels": 1, "preferred_sample_bytes": 2},
    }).encode()
    headers = {"Authorization": "Bearer " + args.token, "Content-Type": "application/json"}
    if args.cf_id and args.cf_secret:
        headers["CF-Access-Client-Id"] = args.cf_id
        headers["CF-Access-Client-Secret"] = args.cf_secret
    req = urllib.request.Request(args.url.rstrip("/") + "/api/tts_get_url", data=body, headers=headers, method="POST")
    with urllib.request.urlopen(req, timeout=30) as resp:
        info = json.loads(resp.read().decode())
    url = info.get("url") or (args.url.rstrip("/") + info["path"])
    print("  TTS at " + url)
    req = urllib.request.Request(url, headers={k: v for k, v in headers.items() if k != "Content-Type"})
    tmp = os.path.join(CLIPS_DIR, args.name + ".tts.tmp")
    with urllib.request.urlopen(req, timeout=30) as resp, open(tmp, "wb") as f:
        f.write(resp.read())
    dst = os.path.join(CLIPS_DIR, args.name + ".wav")
    try:
        convert(tmp, dst, rate=args.rate, pcm=args.pcm)
    finally:
        os.remove(tmp)
    check(dst)
    update_manifest(args.name, source="tts: " + args.text)


def update_manifest(name, out_dir=None, manifest="clips.json", **fields):
    """clips.json (or tracks.json) in the output folder: name -> seconds, bytes and how the clip was made."""
    out_dir = out_dir or CLIPS_DIR
    path = os.path.join(out_dir, manifest)
    manifest_data = {}
    if os.path.exists(path):
        with open(path) as f:
            manifest_data = json.load(f)
    info = wav_info(os.path.join(out_dir, name + ".wav"))
    manifest_data[name] = {"seconds": round(info["seconds"], 2), "bytes": info["fileBytes"], **{k: v for k, v in fields.items() if v is not None}}
    with open(path, "w") as f:
        json.dump(manifest_data, f, indent=2, sort_keys=True)
    print("  manifest " + path)


def cmd_list(args):
    if not os.path.isdir(CLIPS_DIR):
        print("no clips folder " + CLIPS_DIR)
        return
    total = 0
    for fn in sorted(os.listdir(CLIPS_DIR)):
        if fn.endswith(".wav"):
            p = os.path.join(CLIPS_DIR, fn)
            check(p)
            total += os.path.getsize(p)
    print(f"total {total} bytes of {FS_BYTES} in the file system ({100 * total / FS_BYTES:.0f}%; the page and actions take about 70 KB)")


def cmd_check(args):
    ok = check(args.file)
    sys.exit(0 if ok else 1)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    a = sub.add_parser("add", help="trim and convert a recording")
    a.add_argument("name")
    a.add_argument("source")
    a.add_argument("--start", type=float)
    a.add_argument("--end", type=float)
    a.add_argument("--rate", type=int, default=16000)
    a.add_argument("--gain", type=float, default=0.0)
    a.add_argument("--pcm", action="store_true", help="16-bit PCM instead of ADPCM (4 times the size)")
    a.add_argument("--out", help="output folder (default FSImage/clips; e.g. F:\\clips for the SD card in a reader)")
    a.set_defaults(fn=cmd_add)
    k = sub.add_parser("tracks", help="full-length PCM WAVs of every recording in a folder (for the SD card)")
    k.add_argument("source_folder")
    k.add_argument("out_folder")
    k.add_argument("--rate", type=int, default=16000)
    k.add_argument("--adpcm", action="store_true", help="IMA ADPCM instead of 16-bit PCM")
    k.add_argument("--force", action="store_true", help="redo tracks that already exist")
    k.set_defaults(fn=cmd_tracks)
    r = sub.add_parser("rebuild", help="every clip in a recipe from its source, with processing for the speaker")
    r.add_argument("recipe", help="recipe.json (in the sounds repo, next to sources/)")
    r.add_argument("--profile", choices=sorted(PROFILES), default="speaker")
    r.add_argument("--card-out", help="folder for the card's 16-bit PCM clips (then upload_clips.py)")
    r.add_argument("--flash-out", help="folder for the flash clips, IMA ADPCM 16 kHz (e.g. FSImage/clips)")
    r.add_argument("--party-out", help="folder for the party songs (the card's /sd/party), 16-bit PCM with tracks.json")
    r.add_argument("--rate", type=int, default=32000, help="card clips' rate (32000, the synth's own, needs no resampling)")
    r.add_argument("--sources", help="the source recordings (default: sources/ next to the recipe)")
    r.add_argument("--only", help="comma-separated clip names")
    r.set_defaults(fn=cmd_rebuild)
    t = sub.add_parser("tts", help="a clip from Home Assistant's text to speech")
    t.add_argument("name")
    t.add_argument("text")
    t.add_argument("--url", required=True)
    t.add_argument("--token", required=True)
    t.add_argument("--engine", default="tts.piper")
    t.add_argument("--lang", default="en-GB")
    t.add_argument("--rate", type=int, default=16000)
    t.add_argument("--pcm", action="store_true")
    t.add_argument("--cf-id")
    t.add_argument("--cf-secret")
    t.set_defaults(fn=cmd_tts)
    l = sub.add_parser("list", help="the clips folder")
    l.set_defaults(fn=cmd_list)
    c = sub.add_parser("check", help="is this WAV playable by the firmware")
    c.add_argument("file")
    c.set_defaults(fn=cmd_check)
    args = ap.parse_args()
    args.fn(args)


if __name__ == "__main__":
    main()
