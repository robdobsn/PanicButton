#!/usr/bin/env python3
"""Upload WAV clips to the Panic Button over Wi-Fi, then have the synth rescan its clip folders.

    python devdocs/tools/upload_clips.py <folder-of-wavs> [--host panicbutton.local] [--dest sd/clips] [--only a,b]

Each file is POSTed to /api/fileupload as multipart form data with the file name "<dest>/<name>.wav" (the first
path element is the file system, "sd" or "local"). Files already on the device with the same size are skipped.
Afterwards the synth is told to rescan ({"device":"synth","rescan":1}) so the new clips play without a restart,
and the folder is listed back. Wi-Fi upload runs at roughly 20 KB/s, so 800 KB of clips takes about 40 s.
"""
import argparse
import json
import os
import sys
import urllib.parse
import urllib.request
import uuid


def get(host, path):
    with urllib.request.urlopen(f"http://{host}/api/{path}", timeout=15) as r:
        return json.loads(r.read().decode())


def listing(host, dest):
    try:
        return {f["name"]: f["size"] for f in get(host, f"filelist/{dest}/").get("files", [])}
    except Exception as e:  # noqa: BLE001
        print(f"  (could not list {dest}: {e})")
        return {}


def upload(host, dest, path):
    name = os.path.basename(path)
    with open(path, "rb") as f:
        data = f.read()
    boundary = "----panicbutton" + uuid.uuid4().hex
    body = (
        f"--{boundary}\r\nContent-Disposition: form-data; name=\"file\"; filename=\"{dest}/{name}\"\r\n"
        f"Content-Type: audio/wav\r\n\r\n"
    ).encode() + data + f"\r\n--{boundary}--\r\n".encode()
    req = urllib.request.Request(f"http://{host}/api/fileupload", data=body, method="POST",
                                 headers={"Content-Type": f"multipart/form-data; boundary={boundary}"})
    # the reply comes when the whole file is written: allow 5 KB/s, the slowest seen (a 1.2 MB clip timed out at 120 s)
    with urllib.request.urlopen(req, timeout=max(120, len(body) // 5000)) as r:
        return r.status, r.read().decode()[:120]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("folder")
    ap.add_argument("--host", default="panicbutton.local")
    ap.add_argument("--dest", default="sd/clips", help="sd/clips (the card), local/clips (flash) or sd/music")
    ap.add_argument("--only", help="comma-separated clip names")
    ap.add_argument("--force", action="store_true", help="upload even if a file of the same size is there")
    a = ap.parse_args()
    files = sorted(f for f in os.listdir(a.folder) if f.lower().endswith(".wav"))
    if a.only:
        wanted = {n.strip().lower() for n in a.only.split(",")}
        files = [f for f in files if f[:-4].lower() in wanted]
    if not files:
        sys.exit("no .wav files to upload")
    before = listing(a.host, a.dest)
    total = 0
    for f in files:
        path = os.path.join(a.folder, f)
        size = os.path.getsize(path)
        if not a.force and before.get(f) == size:
            print(f"{f:22} {size:7} already there")
            continue
        status, text = upload(a.host, a.dest, path)
        total += size
        print(f"{f:22} {size:7} HTTP {status} {text}")
    try:
        body = urllib.parse.quote(json.dumps({"device": "synth", "rescan": 1}))
        print("rescan:", get(a.host, f"devman/cmdjson?body={body}").get("rslt"))
    except Exception as e:  # noqa: BLE001
        print("rescan failed:", e)
    after = listing(a.host, a.dest)
    missing = [f for f in files if after.get(f) != os.path.getsize(os.path.join(a.folder, f))]
    print(f"{len(files) - len(missing)} of {len(files)} present in {a.dest} ({total} bytes sent)")
    if missing:
        print("NOT there or wrong size:", ", ".join(missing))
        sys.exit(1)


if __name__ == "__main__":
    main()
