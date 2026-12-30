"""
Panic Button - reference model of a 1S LiPo pouch cell (build123d). Not printed.

LiPo model numbers encode the size as TTWWLL: "523450" = 5.2 x 34 x 50 mm,
"103450" = 10 x 34 x 50 mm. Capacities below are typical, not guaranteed;
check the real cell (the PKCell page lists LP803860 as "10x34x50" and as both
2000 and 2500 mAh, so measure whatever arrives).

Coordinates (mm), "battery frame": origin at the centre of the cell's BOTTOM
face. Length runs along X, width along Y, thickness along +Z. The protection
board (PCM) and wires are at the +X end.
"""

from __future__ import annotations

from dataclasses import dataclass

from build123d import Align, Box, Pos, fillet, Axis

A_MIN = (Align.CENTER, Align.CENTER, Align.MIN)


@dataclass
class Battery:
    code: str
    mah: int
    t: float                 # thickness
    w: float                 # width
    l: float                 # length of the pouch body
    pcm_len: float = 3.0     # ESTIMATE - folded protection board beyond L (often included in L)
    wire_len: float = 12.0   # keep-out for the wires + JST-PH plug beyond the PCM
    plug_w: float = 6.0      # JST-PH 2-pin housing ~6 x 4.5
    plug_h: float = 4.5
    swell: float = 0.5       # extra room to leave in a cradle (each face)

    @property
    def total_len(self) -> float:
        return self.l + self.pcm_len


BATTERIES = {
    "523450": Battery("523450", 1000, 5.2, 34, 50),
    "603450": Battery("603450", 1200, 6.0, 34, 50),
    "803450": Battery("803450", 1500, 8.0, 34, 50),
    "103450": Battery("103450", 2000, 10.0, 34, 50),
    "503562": Battery("503562", 1200, 5.0, 35, 62),
}


def make_battery(b: Battery, with_keepout: bool = True):
    body = Box(b.l, b.w, b.t, align=A_MIN)
    body = fillet(body.edges().filter_by(Axis.X), min(1.0, b.t / 2.5))
    pcm = Pos(b.l / 2, 0, 0) * Box(b.pcm_len, b.w - 2, b.t,
                                   align=(Align.MIN, Align.CENTER, Align.MIN))
    cell = body + pcm
    if with_keepout:
        plug = Pos(b.l / 2 + b.pcm_len, 0, (b.t - b.plug_h) / 2 if b.t > b.plug_h else 0) * Box(
            b.wire_len, b.plug_w, b.plug_h, align=(Align.MIN, Align.CENTER, Align.MIN))
        cell += plug
    cell.label = f"lipo_{b.code}"
    return cell


if __name__ == "__main__":
    for b in BATTERIES.values():
        bb = make_battery(b).bounding_box()
        print(f"{b.code} {b.mah:5d} mAh: {bb.size.X:.1f} x {bb.size.Y:.1f} x {bb.size.Z:.1f}"
              " (incl. PCM + plug keep-out)")
