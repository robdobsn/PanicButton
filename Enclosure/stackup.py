"""
Panic Button - stack-up / layout study (Stage 4). Places every reference part
in the measured 71.77 x 71.77 x 57.38 shell, prints a height budget and layout checks, and
checks for clashes.

The PCB is the real PanicButton STEP (button_pcb.py). The base and lid here are envelope
placeholders, not the final printed parts.

Coordinates: the lid frame from button_guide.py. Origin on the button axis at
the lid's top surface, +Z up, the inside of the box at -Z. The USB-C (the north
point of the PCB) faces +Y; the ESP32 antenna faces -Y ("south").

Run:  .venv/Scripts/python stackup.py [--battery 603450] [--speaker C]
                                      [--pressed] [--scan] [--render] [--show]
"""

from __future__ import annotations

import argparse
import math
from dataclasses import dataclass
from functools import lru_cache
from pathlib import Path

from build123d import Align, Box, Cylinder, Pos, Rot

from battery import BATTERIES, make_battery
from button_guide import G, button_parts, make_collar, make_guide, make_lid_stub, make_target
from button_pcb import COLORS as PCB_COLORS, bottom_depth_under, load_pcb
from speaker import SPEAKERS, make_speaker

HERE = Path(__file__).resolve().parent
OUT = HERE / "output"
A_MIN = (Align.CENTER, Align.CENTER, Align.MIN)


@lru_cache(maxsize=1)
def pcb_ref():
    return load_pcb()


@dataclass
class Stack:
    box_side: float = 71.77       # measured 2026-11-16 (lid; base assumed the same)
    lid_h: float = 20.96          # measured - lid top to the split line
    base_h: float = 36.42         # measured - split line to the bottom
    base_extra: float = 3.0       # DESIGN CHOICE - base made taller than the original for drop foam
    screw_pitch: float = 58.5     # measured - corner screw centres
    col_r: float = 5.0            # corner screw columns (base: heat-set inserts)
    wall: float = 2.5
    floor_t: float = 2.0
    foot_h: float = 2.5           # stick-on rubber feet: sound exit gap, outside the body
    gasket_t: float = 1.0         # foam gasket under the speaker rim (the cone sits over the grille recess)
    foam_t: float = 2.1           # magnet back to battery bottom: 0.5 gap (thin foam) + 1.6 shelf (shell.Shell)
    batt_pcb_clear: float = 1.5   # foam pad on the battery top, under the tallest PCB part (JST)
    usb_wall_gap: float = 0.0     # USB-C face to the inner wall face (0 = flush)
    antenna_metal_clear: float = 10.0  # wanted distance from the antenna to metal
    batt_offset_x: float = -8.0   # battery body centre (lid frame) - from --scan, clear of the columns
    batt_offset_y: float = 6.0    # 11 mm north of the antenna, south of the NW/NE columns
    batt_rot: float = 0.0         # 0 = length along X, 90 = along Y

    @property
    def box_h(self) -> float:      # body only, lid top to base bottom
        return self.lid_h + self.base_h + self.base_extra

    @property
    def split_z(self) -> float:
        return -self.lid_h

    @property
    def corner_r(self) -> float:   # outer corner radius, centred on the screw axis
        return self.box_side / 2 - self.screw_pitch / 2

    @property
    def columns(self) -> list[tuple[float, float]]:
        o = self.screw_pitch / 2
        return [(o, o), (-o, o), (o, -o), (-o, -o)]

    @property
    def inner(self) -> float:
        return self.box_side - 2 * self.wall

    @property
    def floor_top_z(self) -> float:
        return -self.box_h + self.floor_t

    @property
    def speaker_face_z(self) -> float:
        return self.floor_top_z + self.gasket_t

    @property
    def pcb_offset_y(self) -> float:
        """Move the board north until the USB-C face meets the wall."""
        return self.inner / 2 - self.usb_wall_gap - pcb_ref()[0].usb_face_y

    @property
    def pcb_top_z(self) -> float:
        # target (pressed) must clear the tallest part under it: the centre LED
        return (G.flange_z - G.target_t - G.travel - G.ir_gap_pressed
                - pcb_ref()[0].centre_top_h)

    @property
    def pcb_bottom_z(self) -> float:
        return self.pcb_top_z - pcb_ref()[0].t


S = Stack()


def batt_footprint(s: Stack, b):
    """XY box (lid frame) of the cell + PCM + plug keep-out."""
    L, W = b.total_len + b.wire_len, b.w
    # the body is centred on the offset; the PCM and plug extend towards +length
    c_off = (b.pcm_len + b.wire_len) / 2
    if s.batt_rot % 180 == 0:
        cx, cy, dx, dy = s.batt_offset_x + c_off, s.batt_offset_y, L / 2, W / 2
    else:
        cx, cy, dx, dy = s.batt_offset_x, s.batt_offset_y + c_off, W / 2, L / 2
    return cx - dx, cx + dx, cy - dy, cy + dy


def battery_room(s: Stack, b, spk, with_label: bool = False):
    """(room, depth of the tallest PCB part over the battery[, its label])."""
    x0, x1, y0, y1 = batt_footprint(s, b)
    oy = s.pcb_offset_y
    # the board's parts are in the PCB frame (bottom surface at z = -t)
    depth, lbl = bottom_depth_under(pcb_ref()[1], x0, x1, y0 - oy, y1 - oy, -pcb_ref()[0].t,
                                    with_label=True)
    bat_z = s.speaker_face_z + spk.depth + s.foam_t
    room = (s.pcb_bottom_z - depth - s.batt_pcb_clear) - bat_z
    return (room, depth, lbl) if with_label else (room, depth)


def column_hit(s: Stack, b, margin: float = 0.3) -> bool:
    """Does the battery keep-out box run into a corner screw column?"""
    x0, x1, y0, y1 = batt_footprint(s, b)
    for cx, cy in s.columns:
        dx = max(x0 - cx, 0.0, cx - x1)
        dy = max(y0 - cy, 0.0, cy - y1)
        if math.hypot(dx, dy) < s.col_r + margin:
            return True
    return False


def antenna_dist(s: Stack, b, spk) -> float:
    f = pcb_ref()[0]
    ant_y = f.esp_y_min + s.pcb_offset_y              # south tip of the module
    ant_y_in = ant_y + 5.0                            # inner end of the antenna area
    ant_z = s.pcb_bottom_z - 2.5
    x0, x1, y0, y1 = batt_footprint(s, b)
    bat_top = s.speaker_face_z + spk.depth + s.foam_t + b.t
    dy = max(0.0, y0 - ant_y_in)
    return math.hypot(dy, max(0.0, ant_z - bat_top))


def make_base_envelope(s: Stack = S):
    bottom = -s.box_h
    top = -G.lid_t
    base = Pos(0, 0, bottom) * Box(s.box_side, s.box_side, top - bottom, align=A_MIN)
    base -= Pos(0, 0, bottom + s.floor_t) * Box(s.inner, s.inner, top - bottom, align=A_MIN)
    base.label = "base_envelope"
    return base


def place(battery_code: str, speaker_name: str, travel: float = 0.0, shell: bool = True):
    """All parts in the lid frame. shell=True uses the printed lid/base (shell.py),
    False the old envelope placeholders."""
    s = S
    spk_ref, bat_ref = SPEAKERS[speaker_name], BATTERIES[battery_code]
    spk = Pos(0, 0, s.speaker_face_z) * Rot(0, 0, 45) * make_speaker(spk_ref)
    bat_z = s.speaker_face_z + spk_ref.depth + s.foam_t
    bat = Pos(s.batt_offset_x, s.batt_offset_y, bat_z) * Rot(0, 0, s.batt_rot) * make_battery(bat_ref)
    cap, spring, screw = button_parts(G, travel)
    if shell:
        from shell import SHELL_COLORS, shell_parts
        parts = {k: (v, SHELL_COLORS[k]) for k, v in
                 shell_parts(battery=battery_code, speaker=speaker_name).items()}
    else:
        parts = {"base": (make_base_envelope(s), "#303030"),
                 "lid": (make_lid_stub(G, side=s.box_side), "#f2c719")}
    parts |= {
        "guide": (make_guide(G), "#1a1a1a"), "stop_collar": (make_collar(G), "#1a1a1a"),
        "cap": (cap, "#d91f1a"), "spring": (spring, "#c0c0c8"), "screw": (screw, "#9a9aa5"),
        "ir_target": (make_target(G, travel), "#f2f2f2"),
        "battery": (bat, "#3070c0"), "speaker": (spk, "#808080"),
    }
    loc = Pos(0, s.pcb_offset_y, s.pcb_top_z)
    for k, shape in pcb_ref()[1].items():
        parts[k] = (loc * shape, PCB_COLORS[k])
    return parts


def budget(battery_code: str, speaker_name: str):
    s, spk, bat = S, SPEAKERS[speaker_name], BATTERIES[battery_code]
    f = pcb_ref()[0]
    bat_z = s.speaker_face_z + spk.depth + s.foam_t
    room, depth, limiter = battery_room(s, bat, spk, with_label=True)
    rows = [
        ("lid top", 0.0),
        ("guide plate underside (stop)", G.flange_z),
        ("IR target underside, pressed", G.flange_z - G.target_t - G.travel),
        ("centre LED top", s.pcb_top_z + f.centre_top_h),
        ("IR TX/RX top", s.pcb_top_z + f.ir_top_h),
        ("PCB top surface", s.pcb_top_z),
        ("PCB bottom surface", s.pcb_bottom_z),
        (f"tallest part over the battery: {limiter} ({depth:.2f})", s.pcb_bottom_z - depth),
        ("tallest bottom part anywhere (JST-PH)", s.pcb_bottom_z - f.bottom_h),
        (f"battery bottom ({speaker_name} + foam)", bat_z),
        (f"speaker {speaker_name} back (magnet)", s.speaker_face_z + spk.depth),
        ("speaker flange face", s.speaker_face_z),
        ("floor top", s.floor_top_z),
        ("body bottom (rubber feet below this)", -s.box_h),
    ]
    print(f"--- height budget (lid frame), speaker {speaker_name}, battery {battery_code} "
          f"at ({s.batt_offset_x}, {s.batt_offset_y}) rot {s.batt_rot} ---")
    for name, z in rows:
        print(f"  {z:7.2f}  {name}")
    print(f"room for the battery: {room:.2f} mm")
    print("battery options at this position (extra box height needed, 0 = fits):")
    for b in BATTERIES.values():
        r, _ = battery_room(s, b, spk)
        need = max(0.0, b.t + b.swell - r)
        print(f"  {b.code} {b.mah:5d} mAh  t {b.t:4.1f}  -> "
              f"{'fits' if need == 0 else f'+{need:.1f} mm'}")


def scan(battery_code: str, speaker_name: str):
    """Try battery positions; report room and antenna distance."""
    s, spk, b = Stack(), SPEAKERS[speaker_name], BATTERIES[battery_code]
    half = s.inner / 2
    print(f"--- battery position scan ({battery_code}, speaker {speaker_name}) ---")
    print("   rot     x      y    room  antenna  ")
    best = None
    for rot in (0, 90):
        s.batt_rot = rot
        for ox in range(-12, 13, 2):
            for oy in range(-16, 17, 2):
                s.batt_offset_x, s.batt_offset_y = ox, oy
                x0, x1, y0, y1 = batt_footprint(s, b)
                if x0 < -half or x1 > half or y0 < -half or y1 > half or column_hit(s, b):
                    continue
                room, _ = battery_room(s, b, spk)
                ant = antenna_dist(s, b, spk)
                ok = ant >= s.antenna_metal_clear
                key = (ok, room)
                if best is None or key > best[0]:
                    best = (key, rot, ox, oy, room, ant)
    if best:
        _, rot, ox, oy, room, ant = best
        print(f"best: rot {rot}, offset ({ox}, {oy}), room {room:.2f}, antenna {ant:.1f}")
    return best


def layout_checks(battery_code: str, speaker_name: str):
    s, bat, spk = S, BATTERIES[battery_code], SPEAKERS[speaker_name]
    f = pcb_ref()[0]
    oy = s.pcb_offset_y
    half_in = s.inner / 2
    print("--- plan-view checks ---")
    print(f"PCB offset north (USB flush with the inner wall): {oy:.2f}")
    print(f"PCB clearance to the walls: east {half_in - f.x_max:.2f}, west {half_in + f.x_min:.2f}, "
          f"south (ESP antenna) {half_in + f.esp_y_min + oy:.2f}")
    ir_far = max(math.hypot(abs(x) + 0.8, abs(y + oy) + 0.8) for x, y in (f.ir_tx, f.ir_rx))
    print(f"IR pair furthest point {ir_far:.2f} from the button axis vs target radius "
          f"{G.target_d / 2:.2f} -> {'covered' if ir_far < G.target_d / 2 else 'NOT covered'}")
    hx, hy = G.plate_w / 2, G.plate_d / 2
    ring = f.led_positions[1:]
    shaded = [p for p in ring if abs(p[0]) < hx + 2.5 and abs(p[1] + oy) < hy + 2.5]
    print(f"ring LEDs (5x5) under the {G.plate_w:.0f}x{G.plate_d:.0f} guide plate: "
          f"{len(shaded)} of {len(ring)}; ring radius {f.led_ring_r:.2f} about (0, {oy:.2f})")
    # window LEDs: the ones more than 45 deg from the east-west axis
    win = [p for p in ring if abs(p[1]) > abs(p[0])]
    for side, sgn in (("north", 1), ("south", -1)):
        ls = [p for p in win if sgn * p[1] > 0]
        gap = min(sgn * (p[1] + oy) - 2.5 - hy for p in ls)
        print(f"  {side} window LEDs: {len(ls)}, nearest LED edge {gap:.2f} outside the plate edge "
              f"{'OK' if gap > 0 else 'COVERED'}")
    px, py = f.power_button
    print(f"power button (side-push, SW edge) at ({px:.2f}, {py + oy:.2f}) in the lid frame")
    print(f"battery vs corner screw columns: {'CLASH' if column_hit(s, bat) else 'clear'}")
    ant = antenna_dist(s, bat, spk)
    print(f"antenna to battery: ~{ant:.1f} mm "
          f"({'OK' if ant >= s.antenna_metal_clear else 'closer than wanted'}, "
          f"want {s.antenna_metal_clear:.0f})")


def clashes(parts):
    checks = [("speaker", "base"), ("speaker", "battery"), ("battery", "base"),
              ("battery", "bottom_parts"), ("battery", "board"),
              ("board", "base"), ("bottom_parts", "base"), ("top_parts", "base"),
              ("ir_target", "board"), ("ir_target", "top_parts"),
              ("guide", "board"), ("guide", "top_parts"), ("guide", "lid"), ("cap", "lid")]
    bad = False
    for a, b in checks:
        inter = parts[a][0] & parts[b][0]
        v = inter.volume if inter else 0.0
        if v > 0.01:
            bad = True
            print(f"  CLASH {a}/{b}: {v:.1f} mm^3")
    print("clash check:", "problems found" if bad else "no clashes")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--battery", default="603450", choices=BATTERIES)
    ap.add_argument("--speaker", default="C", choices=SPEAKERS)
    ap.add_argument("--scan", action="store_true", help="search battery positions first")
    ap.add_argument("--render", action="store_true")
    ap.add_argument("--show", action="store_true")
    ap.add_argument("--pressed", action="store_true")
    a = ap.parse_args()

    if a.scan:
        best = scan(a.battery, a.speaker)
        if best:
            _, S.batt_rot, S.batt_offset_x, S.batt_offset_y, _, _ = best
    budget(a.battery, a.speaker)
    layout_checks(a.battery, a.speaker)
    parts = place(a.battery, a.speaker, G.travel if a.pressed else 0.0, shell=a.show)
    clashes(parts)

    if a.render:
        from render import render_views
        skip = {"top_parts", "bottom_parts"}  # too detailed for matplotlib
        items = [(shape, tuple(int(c[i:i + 2], 16) / 255 for i in (1, 3, 5)))
                 for k, (shape, c) in parts.items() if k not in skip]
        OUT.mkdir(exist_ok=True)
        render_views(items, OUT / "stackup.png",
                     title=f"Stack-up: speaker {a.speaker}, LiPo {a.battery}")
    if a.show:
        from ocp_vscode import show
        try:
            show(*[p[0] for p in parts.values()], names=list(parts),
                 colors=[p[1] for p in parts.values()],
                 alphas=[0.3 if k in ("base", "lid") else 1.0 for k in parts])
        except Exception as e:  # noqa: BLE001
            print(f"Could not reach the OCP CAD Viewer ({e}). Open it in VS Code first.")


if __name__ == "__main__":
    main()
