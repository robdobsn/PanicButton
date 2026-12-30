"""
Panic Button - PanicButton PCB reference model, loaded from the KiCad STEP export
(pcb_model/board.step). Not printed. The STEP is not in the repository: without it the
board can't be loaded, but the print files are ready made in output/.

The STEP takes ~9 s to import, so the labelled components are cached in
.cache/board.pkl and the cache is rebuilt whenever the STEP is newer.

Key features are found from the component labels (footprint names), so they
follow the board if the STEP is re-exported:
  * board          - "..._PCB" solid (1.51 mm, pointed-hexagon outline, no mounting holes)
  * ring/centre LEDs - WS2812B 5050 (top side); the centre LED defines the origin
  * IR TX          - LED0603 (top side, west of the centre LED)
  * IR RX          - PT19-21B phototransistor (top side, east of the centre LED)
  * USB-C          - bottom side, at the north point of the board
  * ESP32-S3-MINI  - bottom side, antenna at the south edge (overhangs ~1.25 mm)
  * power button   - side-push switch (KEY-SMD_L4_6...) on the south-west edge
  * battery conn   - JST-PH S2B-PH-SM4 (bottom side, tallest part, 5.5 mm)

Coordinates (mm), "PCB frame": origin at the centre of the centre LED, on the
board's TOP surface. +Z up (the LED side), USB-C towards +Y ("north"). The STEP
already has this orientation, so the frame is a translation of the STEP frame.
"""

from __future__ import annotations

import pickle
from dataclasses import dataclass, field
from pathlib import Path

from build123d import Compound, Pos, Vector, import_step

HERE = Path(__file__).resolve().parent
STEP = HERE / "pcb_model" / "board.step"
CACHE = HERE / ".cache" / "board.pkl"


def _load_components() -> list[tuple[str, Compound]]:
    if not STEP.exists():
        raise SystemExit(f"{STEP} not found: the board model is not in the repository (see README.md)")
    if CACHE.exists() and CACHE.stat().st_mtime > STEP.stat().st_mtime:
        return pickle.loads(CACHE.read_bytes())
    print(f"importing {STEP.name} (one-off, ~10 s)...")
    asm = import_step(str(STEP))
    # drop the colour objects (not picklable) by re-wrapping each component
    items = [(c.label, Compound(c.wrapped)) for c in asm.children]
    CACHE.parent.mkdir(exist_ok=True)
    CACHE.write_bytes(pickle.dumps(items))
    return items


@dataclass
class ButtonPCB:
    """Facts measured from the STEP, all in the PCB frame."""
    t: float = 0.0
    x_min: float = 0.0          # board outline extents
    x_max: float = 0.0
    y_min: float = 0.0
    y_max: float = 0.0
    usb_face_y: float = 0.0     # outer face of the USB-C shell
    usb_x: float = 0.0
    usb_bottom: float = 0.0     # below the board's bottom surface (positive mm)
    esp_y_min: float = 0.0      # antenna end of the module
    top_h: float = 0.0          # tallest top-side part above the top surface
    centre_top_h: float = 0.0   # tallest part within 6 mm of the origin (centre LED)
    bottom_h: float = 0.0       # tallest bottom-side part below the bottom surface
    ir_tx: tuple = (0.0, 0.0)
    ir_rx: tuple = (0.0, 0.0)
    ir_top_h: float = 0.0
    led_positions: list = field(default_factory=list)   # centre first, then the ring
    led_ring_r: float = 0.0
    power_button: tuple = (0.0, 0.0)


def _find(items, *keys):
    return [(lbl, s) for lbl, s in items if any(k in lbl for k in keys)]


def load_pcb():
    """Return (facts, parts) with every shape moved into the PCB frame.

    parts = {"board", "top_parts", "bottom_parts", "usb_c", "esp32", "leds",
             "ir_tx", "ir_rx", "power_button", "battery_conn"}
    """
    items = _load_components()
    board_raw = _find(items, "_PCB")[0][1]
    bb_board = board_raw.bounding_box(optimal=False)
    leds_raw = [s for _, s in _find(items, "WS2812")]
    # the centre LED is the one nearest the average position of all of them
    avg = sum((s.bounding_box(optimal=False).center() for s in leds_raw), Vector()) / len(leds_raw)
    centre = min(leds_raw, key=lambda s: (s.bounding_box(optimal=False).center() - avg).length)
    c = centre.bounding_box(optimal=False).center()
    move = Pos(-c.X, -c.Y, -bb_board.max.Z)

    items = [(lbl, move * s) for lbl, s in items]
    board = move * board_raw
    bb = board.bounding_box(optimal=False)
    top_z, bot_z = bb.max.Z, bb.min.Z
    comps = [(lbl, s) for lbl, s in items if not lbl.endswith("_PCB")]
    for lbl, s in comps:
        s.label = lbl
    top = [(lbl, s) for lbl, s in comps if s.bounding_box(optimal=False).center().Z > top_z / 2]
    bottom = [(lbl, s) for lbl, s in comps if s.bounding_box(optimal=False).center().Z <= top_z / 2]

    _BOTTOM_ITEMS[:] = bottom
    _BOX_CACHE.clear()

    def one(*keys):
        return _find(comps, *keys)[0][1]

    usb, esp = one("USB-C"), one("ESP32")
    ir_tx, ir_rx = one("LED0603"), one("PT19")
    pwr, batt = one("KEY-SMD_L4_6"), one("S2B-PH")
    leds = [s for lbl, s in top if "WS2812" in lbl]
    led_pts = sorted(((round(s.bounding_box(optimal=False).center().X, 2),
                       round(s.bounding_box(optimal=False).center().Y, 2)) for s in leds),
                     key=lambda p: p[0] ** 2 + p[1] ** 2)
    ring_r = sum((x * x + y * y) ** 0.5 for x, y in led_pts[1:]) / max(1, len(led_pts) - 1)

    f = ButtonPCB(
        t=top_z - bot_z,
        x_min=bb.min.X, x_max=bb.max.X, y_min=bb.min.Y, y_max=bb.max.Y,
        usb_face_y=usb.bounding_box(optimal=False).max.Y,
        usb_x=usb.bounding_box(optimal=False).center().X,
        usb_bottom=bot_z - usb.bounding_box(optimal=False).min.Z,
        esp_y_min=esp.bounding_box(optimal=False).min.Y,
        top_h=max(s.bounding_box(optimal=False).max.Z for _, s in top) - top_z,
        centre_top_h=max(s.bounding_box(optimal=False).max.Z for _, s in top
                         if abs(s.bounding_box(optimal=False).center().X) < 6
                         and abs(s.bounding_box(optimal=False).center().Y) < 6) - top_z,
        bottom_h=bot_z - min(s.bounding_box(optimal=False).min.Z for _, s in bottom),
        ir_tx=tuple(round(v, 2) for v in tuple(ir_tx.bounding_box(optimal=False).center())[:2]),
        ir_rx=tuple(round(v, 2) for v in tuple(ir_rx.bounding_box(optimal=False).center())[:2]),
        ir_top_h=max(ir_tx.bounding_box(optimal=False).max.Z, ir_rx.bounding_box(optimal=False).max.Z) - top_z,
        led_positions=led_pts, led_ring_r=ring_r,
        power_button=tuple(round(v, 2) for v in tuple(pwr.bounding_box(optimal=False).center())[:2]),
    )
    parts = {
        "board": board,
        "top_parts": Compound([s for _, s in top]),
        "bottom_parts": Compound([s for _, s in bottom]),
        "usb_c": usb, "esp32": esp, "leds": Compound(leds),
        "ir_tx": ir_tx, "ir_rx": ir_rx, "power_button": pwr, "battery_conn": batt,
    }
    for k, v in parts.items():
        v.label = k
    return f, parts


_BOX_CACHE: dict = {}
_BOTTOM_ITEMS: list = []   # (label, shape) of the bottom-side parts, PCB frame


def _bottom_boxes(parts, board_bottom_z: float):
    """(label, x0, x1, y0, y1, depth) per bottom-side part. The fast bounding box
    is used for the small parts; anything deeper than 1.5 mm gets an exact box."""
    key = id(parts["bottom_parts"])
    if key not in _BOX_CACHE:
        rows = []
        for lbl, s in _BOTTOM_ITEMS:
            b = s.bounding_box(optimal=False)
            if board_bottom_z - b.min.Z > 1.5:
                b = s.bounding_box()
            rows.append((lbl, b.min.X, b.max.X, b.min.Y, b.max.Y, board_bottom_z - b.min.Z))
        _BOX_CACHE[key] = rows
    return _BOX_CACHE[key]


def bottom_depth_under(parts, x0, x1, y0, y1, board_bottom_z: float,
                       with_label: bool = False):
    """Depth of the tallest bottom-side part whose footprint overlaps the XY box
    [x0..x1] x [y0..y1] (all in the same frame as `parts`)."""
    d, lbl = 0.0, ""
    for name, bx0, bx1, by0, by1, depth in _bottom_boxes(parts, board_bottom_z):
        if bx1 > x0 and bx0 < x1 and by1 > y0 and by0 < y1 and depth > d:
            d, lbl = depth, name
    return (d, lbl) if with_label else d


COLORS = {"board": "#1f6f3f", "top_parts": "#e8e8e8", "bottom_parts": "#a0a0a0",
          "usb_c": "#c8c8c8", "esp32": "#d0d0d0", "leds": "#ffffff", "ir_tx": "#5030a0",
          "ir_rx": "#101010", "power_button": "#e04040", "battery_conn": "#f0f0f0"}


if __name__ == "__main__":
    f, _ = load_pcb()
    print(f"board: t {f.t:.2f}, x {f.x_min:.2f}..{f.x_max:.2f} ({f.x_max - f.x_min:.2f}), "
          f"y {f.y_min:.2f}..{f.y_max:.2f} ({f.y_max - f.y_min:.2f})")
    print(f"USB-C: x {f.usb_x:.2f}, face y {f.usb_face_y:.2f}, {f.usb_bottom:.2f} below the board")
    print(f"ESP32 antenna end y {f.esp_y_min:.2f}")
    print(f"tallest top part {f.top_h:.2f} (centre {f.centre_top_h:.2f}, IR {f.ir_top_h:.2f}); "
          f"tallest bottom part {f.bottom_h:.2f}")
    print(f"IR TX {f.ir_tx}, RX {f.ir_rx}; power button {f.power_button}")
    print(f"LEDs: ring radius {f.led_ring_r:.2f}; {f.led_positions}")
