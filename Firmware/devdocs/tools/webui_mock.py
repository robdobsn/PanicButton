"""A stand-in for the button, for working on the web UI and taking its screenshots without a device.

    python devdocs/tools/webui_mock.py [--port 8080]            then open http://localhost:8080
    uv run devdocs/tools/webui_shots.py --mock --out shots      screenshots, with this server started for you

Serves the built page (systypes/PanicButton/WebUI/dist: run `npm run build` there first) and answers the REST calls
it makes. The modes and actions are the real ones, read from FSImage/actions; the battery, Wi-Fi, microphone, file and
Home Assistant values are samples. Choosing a mode, the dice, the volume and the switches work; nothing plays.
Standard library only.
"""
import argparse
import functools
import http.server
import json
import pathlib
import random
import threading
import urllib.parse

SYSTYPE = pathlib.Path(__file__).resolve().parents[2] / "systypes" / "PanicButton"
DIST = SYSTYPE / "WebUI" / "dist"
ORDER = ["panic", "party", "fun", "cars", "voice", "dice"]
KINDS = {"voice": "request", "dice": "dice"}


class Button:
    """The state the page can change."""

    def __init__(self):
        self.lock = threading.Lock()
        self.mode, self.dice, self.last, self.volume, self.presses = "fun", 2, [3, 5], 60, 12
        self.actions = [json.loads(p.read_text(encoding="utf-8")) for p in sorted((SYSTYPE / "FSImage" / "actions").glob("*.json"))]
        self.subs = {}
        for name in ORDER:
            acts = sorted((a for a in self.actions if a.get("submode") == name), key=lambda a: (a.get("ord", 99), a["name"]))
            self.subs[name] = {"name": name, "kind": KINDS.get(name, "oneshot"), "cycle": 0, "pinned": "", "variants": [
                {"name": a["name"], "title": a.get("variant", a["name"]), "desc": a.get("desc", ""), "ok": 1, "en": 1, "w": a.get("w", 1)} for a in acts]}
        self.subs["party"].update(random=0, scene={"on": "", "off": "", "en": 0, "active": 0, "light": "light.party_light", "lightEn": 1,
                                                   "haScene": "scene.party", "haSceneEn": 0},
                                  variants=[{"name": f"song{i}", "title": f"Party song {i}", "desc": "", "ok": 1, "en": 1, "w": 1} for i in (1, 2, 3)])

    def tree(self):
        bag = sum(v["w"] for s in self.subs.values() if s.get("random") != 0 for v in s["variants"] if v["en"])
        return {"mode": self.mode, "on": "", "submodes": list(self.subs.values()), "random": {"n": bag}, "dice": {"n": self.dice, "last": self.last}}

    def select(self, q):
        v = q.get("v", "")
        if q.get("mode") in ("random", *self.subs):
            self.mode = q["mode"]
        if "dice" in q:
            self.dice = max(1, min(6, int(q["dice"])))
        for s in self.subs.values():
            for x in s["variants"]:
                if q.get("en") == x["name"] or q.get("all") == s["name"]:
                    x["en"] = int(v)
                if q.get("w") == x["name"]:
                    x["w"] = int(v)
            if q.get("cycle") == s["name"]:
                s["cycle"] = int(v)
            if q.get("pin", "").startswith(s["name"] + ":"):
                s["pinned"] = q["pin"].split(":", 1)[1]
            for key in ("lightEn", "haSceneEn", "light", "haScene"):
                if q.get(key) == s["name"]:
                    s["scene"][key] = int(v) if key.endswith("En") else v
        return self.tree()

    def roll(self):
        self.last = [random.randint(1, 6) for _ in range(self.dice)]

    def status(self):
        return {
            "mode": self.mode, "party": 0, "on": "", "scene": "", "busy": 0, "action": "", "gesture": 1, "pressed": 0,
            "presses": self.presses, "actionsRun": self.presses,
            "button": {"ir": 640, "prox": 4, "pressedBits": 0, "amb": 35},
            "power": {"usb": 0, "charging": 0, "battPct": 86, "battV": 4.02, "state": 0, "idleOffS": 1500, "rstReason": 1, "relatches": 0},
            "voice": {"present": 1, "busy": 0, "state": 0, "result": 8, "heard": "Party mode.", "intent": "mode:party"},
            "dice": {"n": self.dice, "last": self.last}, "volume": {"pct": self.volume, "capPct": 100, "underruns": 0},
            "mic": {"on": 1, "spk": 0, "level": 52, "peak": 61, "clip": 0, "loadPct": 7, "wake": 3, "wakeOn": 1, "wakeWanted": 1,
                    "wakeLoaded": 1, "wakeScore": 0.04, "wakeSens": 50, "wakeUs": 80000, "wakeMaxUs": 160000, "wakeAlways": 0},
            "home": {"present": 1, "configured": 1, "online": 1, "webhook": 0, "assist": 1, "ready": 1}, "clips": [], "clipPlaying": 0}

    def api(self, path, q):
        """The answer to GET /api/<path>, or None if this server doesn't know it."""
        if path == "modes/status":
            return self.status()
        if path == "modes/tree":
            return self.tree()
        if path == "modes/select":
            return self.select(q)
        if path == "modes/actions":
            return {"mode": self.mode, "party": 0, "actions": [
                {"name": a["name"], "desc": a.get("desc", ""), "ok": 1, "keep": 0, "submode": a.get("submode", "")} for a in self.actions]}
        if path == "devman/action":
            if q.get("action") == "volume":
                self.volume = int(q["v"])
            if q.get("action") == "nextMode":
                names = ["random", *self.subs]
                self.mode = names[(names.index(self.mode) + 1) % len(names)]
            if q.get("action") == "press":
                self.presses += 1
                if self.mode == "dice":
                    self.roll()
            return {}
        if path == "devman/cmdjson":
            if json.loads(q.get("body", "{}")).get("roll"):
                self.roll()
            return {}
        if path == "home/settings":
            return {"settings": {"url": "http://homeassistant.local:8123", "token": 1, "room": "living room", "lang": "en-GB", "assistKey": 1,
                                 "assistUrl": "https://example.lambda-url.eu-west-2.on.aws", "mood": "marvin"}}
        if path == "home/status":
            return {"online": 1, "configured": 1, "timeSet": 1, "reqs": 42, "fails": 0, "webhook": 0, "assist": 1, "probing": 0,
                    "lastProbe": "assistant service OK", "heapFree": 98 * 1024, "heapMin": 56 * 1024}
        if path == "home/scripts":
            return {"scripts": []}
        if path == "home/entities":
            return {"entities": [{"e": "light.party_light", "n": "Party light"}, {"e": "light.living_room", "n": "Living room"},
                                 {"e": "scene.party", "n": "Party"}], "ageS": 5}
        if path.startswith("filelist/"):
            folder = path.split("/", 1)[1]
            here = SYSTYPE / "FSImage" / "clips"
            names = sorted(here.glob("*.wav")) if folder == "local/clips" else []
            return {"fsName": folder.split("/")[0], "fsBase": "/" + folder, "folder": folder, "files": [{"name": p.name, "size": p.stat().st_size} for p in names]}
        if path == "sysmodinfo/NetMan":
            return {"hostname": "panicbutton", "wifiSTA": {"conn": 1, "SSID": "Home Wi-Fi", "IP": "192.168.1.50", "RSSI": -60}, "wifiAP": {"SSID": "PanicButton"}}
        if path == "v":
            return {"SystemName": "PanicButton", "SystemVersion": "sample"}
        return {} if path in ("home/check", "home/probe", "home/call") else None


class Handler(http.server.SimpleHTTPRequestHandler):
    def __init__(self, *args, button, **kw):
        self.button = button
        super().__init__(*args, directory=str(DIST), **kw)

    def do_GET(self):
        url = urllib.parse.urlsplit(self.path)
        if not url.path.startswith("/api/"):
            return super().do_GET()
        with self.button.lock:
            r = self.button.api(url.path[5:], dict(urllib.parse.parse_qsl(url.query, keep_blank_values=True)))
        if r is None:
            r = {"rslt": "fail", "error": f"not in the stand-in: {url.path}"}
        body = json.dumps({"rslt": "ok", **r}).encode()
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


def make_server(port):
    """The server, on this machine only (port 0 picks a free one)."""
    if not (DIST / "index.html").exists():
        raise SystemExit(f"no built page in {DIST}: run npm install and npm run build in {DIST.parent}")
    return http.server.ThreadingHTTPServer(("127.0.0.1", port), functools.partial(Handler, button=Button()))


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, default=8080)
    srv = make_server(ap.parse_args().port)
    print(f"http://localhost:{srv.server_address[1]}  (Ctrl+C to stop)")
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass
