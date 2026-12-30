"""Upload one file to the button's file system (any type; upload_clips.py is for clip sets).

    python devdocs/tools/upload_file.py <local file> <dest path on the device> [--host panicbutton.local]

e.g. python devdocs/tools/upload_file.py wake_word.kws local/wake/wake_word.kws --host panicbutton.local
The dest path is "<fs>/<folder>/<name>" (fs: local or sd). Files are fetched back from http://<host>/files/<dest path>.
"""
import argparse
import os
import sys
import urllib.request
import uuid


def upload(host, dest, path):
    with open(path, "rb") as f:
        data = f.read()
    boundary = "----panicbutton" + uuid.uuid4().hex
    body = (
        f"--{boundary}\r\nContent-Disposition: form-data; name=\"file\"; filename=\"{dest}\"\r\n"
        f"Content-Type: application/octet-stream\r\n\r\n"
    ).encode() + data + f"\r\n--{boundary}--\r\n".encode()
    req = urllib.request.Request(f"http://{host}/api/fileupload", data=body, method="POST",
                                 headers={"Content-Type": f"multipart/form-data; boundary={boundary}"})
    with urllib.request.urlopen(req, timeout=120) as r:
        return r.status, r.read().decode()[:160], len(data)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("file")
    ap.add_argument("dest")
    ap.add_argument("--host", default="panicbutton.local")
    args = ap.parse_args()
    if not os.path.isfile(args.file):
        sys.exit(f"no such file {args.file}")
    status, text, n = upload(args.host, args.dest.strip("/"), args.file)
    print(f"{args.dest}: {n} bytes, HTTP {status} {text}")


if __name__ == "__main__":
    main()
