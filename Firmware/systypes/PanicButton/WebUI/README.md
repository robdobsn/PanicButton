# Panic Button web UI

The page served by the device at `http://panicbutton.local` (or `http://192.168.4.1` on its own access point).
React 18 + TypeScript, bundled by Parcel 2, built into the file system image by Raft's WebUI step
(`set(UI_SOURCE_PATH "../PanicButton/WebUI")` in `../features.cmake`): `raft build --docker` runs `npm install`
and `npm run build` inside the build container, gzips the `dist/` output and copies the top-level `.html`, `.js`
and `.css` files over `../FSImage` into `fs.bin`. Plan: `devdocs/panic-button-plan.md` section 8.

Rules that come from the build step: everything must be a top-level file (no subfolders, no images or fonts;
icons are inline SVG), no CDN links (the page must load over the access point with no internet), and the bundle
should stay under 200 KB gzipped so it loads quickly over that access point.

## Developing without flashing

Node is not installed on the Windows PC; it is in the `raftbuilder` Docker image, so from the project root:

```
docker run --rm -v "${PWD}:/project" -w /project/systypes/PanicButton/WebUI raftbuilder:idf-6.1 bash -lc "npm install && npm run typecheck && npm run build"
```

With Node on the machine, `npm start` runs Parcel's dev server on port 1234 and `.proxyrc.json` forwards `/api`
to the live board, so the UI can be edited in a desktop browser against the real device.

With no board at all, `python devdocs/tools/webui_mock.py` (from the `Firmware` folder) serves the built page and stands in for
the button on port 8080: the real modes and actions, sample values for the rest.

A change under `src/` triggers the WebUI step on the next `raft build`; a change to `package.json` needs
`touch CMakeLists.txt` first (CMake only watches `src/`). The build script empties `dist/` first because Parcel
never does: without that, every content-hashed bundle ever built stays in `dist/`, Raft copies them all into the
file system image, and the image grows by the bundle size (about 56 KB) on every rebuild. Raft's GenWebUI.py does
the same clean since RaftCore PR "GenWebUI: empty the bundler output folder" (2026-12-03); the script here keeps it
so that `npm run build` on its own is clean too.

## Checking the layout without a phone

`devdocs/tools/webui_shots.py` drives the Chrome already installed on the PC (headless, through Playwright) at a
phone viewport (390 x 844, 2x) and a desktop one, clicks through every tab on the live board, saves full-page
screenshots, and reports horizontal overflow, console errors, uncaught exceptions and failed requests. `uv` fetches
Playwright into a cached environment on the first run; nothing else is installed. From the project root:

```
uv run devdocs/tools/webui_shots.py --host panicbutton.local --out shots
uv run devdocs/tools/webui_shots.py --mock --out shots      # no board: the built page and webui_mock.py
```

Plain `chrome --headless --screenshot` is not enough on Windows: Chrome will not open a window narrower than about
500 px, so a "phone" capture is really a 500 px layout cropped to the requested width.

## Talking to the device

All through the REST API at `/api/...` (see `src/api.ts`): `modes/status` (polled once a second while the tab is
visible), `modes/actions`, `devman/action` and `devman/cmdjson` for commands, `home/...` for the Home Assistant
link, `filelist/...`, `fileupload`, `sysmodinfo/NetMan`, `v`, `w/<ssid>/<pw>`, `reset`.
