# /// script
# requires-python = ">=3.10"
# dependencies = ["playwright>=1.47"]
# ///
"""Screenshot the PanicButton web UI as a phone and as a desktop would see it, using the Chrome already on the PC.

    uv run devdocs/tools/webui_shots.py [--host panicbutton.local] [--out shots] [--tabs mode,voice,...]

For each tab it saves <out>/<width>-<tab>.png (full page), clicks each tab, reports horizontal overflow (the page wider than the
viewport, the usual phone-layout bug), and prints any console errors or uncaught exceptions. Playwright drives the
installed Chrome (channel "chrome"), so nothing is downloaded. Needs the board on the network, or --mock to use the
stand-in for it (webui_mock.py: the built page, the real actions and sample values).
"""
import argparse
import pathlib
import sys
import threading

from playwright.sync_api import sync_playwright

TABS = ["mode", "voice", "home", "sounds", "button", "device"]
# (name, viewport, device scale, mobile)
VIEWS = [
    ("phone", {"width": 390, "height": 844}, 2, True),     # iPhone 14 / 15 sized
    ("desk", {"width": 1280, "height": 900}, 1, False),
]


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--host", default="panicbutton.local")
    ap.add_argument("--out", default="shots")
    ap.add_argument("--tabs", default=",".join(TABS))
    ap.add_argument("--settle", type=float, default=2.5, help="seconds to wait after load for the polls to fill the page")
    ap.add_argument("--views", default="phone,desk")
    ap.add_argument("--mock", action="store_true", help="no board: serve the built page from webui_mock.py")
    a = ap.parse_args()
    out = pathlib.Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    tabs = [t for t in a.tabs.split(",") if t]
    views = [v for v in VIEWS if v[0] in a.views.split(",")]
    problems = 0
    chrome_args = []
    if a.mock:
        import webui_mock
        srv = webui_mock.make_server(0)
        threading.Thread(target=srv.serve_forever, daemon=True).start()
        # The button's own address in the page, answered by the stand-in
        chrome_args = [f"--host-resolver-rules=MAP {a.host}:80 127.0.0.1:{srv.server_address[1]}"]

    with sync_playwright() as p:
        browser = p.chromium.launch(channel="chrome", headless=True, args=chrome_args)
        for name, vp, scale, mobile in views:
            ctx = browser.new_context(viewport=vp, device_scale_factor=scale, is_mobile=mobile, has_touch=mobile)
            page = ctx.new_page()
            errors: list[str] = []
            page.on("console", lambda m: errors.append(f"console.{m.type}: {m.text}") if m.type in ("error", "warning") else None)
            page.on("pageerror", lambda e: errors.append(f"uncaught: {e}"))
            page.on("requestfailed", lambda r: errors.append(f"request failed: {r.url} {r.failure}"))
            page.on("response", lambda r: errors.append(f"HTTP {r.status}: {r.url}") if r.status >= 400 else None)
            page.goto(f"http://{a.host}/", wait_until="load", timeout=20000)
            page.wait_for_timeout(a.settle * 1000)
            for tab in tabs:
                errors.clear()
                # Click the tab as a person would (a hash change alone would not remount the app)
                page.click(f'nav.tabs button[aria-label="{tab.capitalize()}"]')
                page.wait_for_timeout(a.settle * 1000)
                over = page.evaluate("() => { const d = document.scrollingElement; return [d.scrollWidth, d.clientWidth]; }")
                wide = over[0] > over[1]
                # Which elements stick out past the right edge?
                culprits = page.evaluate(
                    """(w) => [...document.querySelectorAll('body *')]
                        .filter(e => e.getBoundingClientRect().right > w + 1 && e.offsetWidth > 0)
                        .slice(0, 8)
                        .map(e => `${e.tagName.toLowerCase()}${e.className && typeof e.className === 'string' ? '.' + e.className.split(' ').join('.') : ''} right=${Math.round(e.getBoundingClientRect().right)}`)""",
                    vp["width"],
                ) if wide else []
                f = out / f"{name}-{tab}.png"
                page.screenshot(path=str(f), full_page=True)
                h = page.evaluate("() => document.scrollingElement.scrollHeight")
                flag = f"OVERFLOW {over[0]}>{over[1]}" if wide else "fits"
                print(f"{name:5} {tab:7} {flag:18} height={h:5}  {f}")
                for c in culprits:
                    print(f"      sticks out: {c}")
                for e in errors:
                    print(f"      {e}")
                problems += int(wide) + len(errors)
            ctx.close()
        browser.close()
    print(f"{'no problems' if not problems else f'{problems} problem(s)'}")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
