"""
Panic Button - reference model of the 40 mm speaker (build123d). Not printed.

Coordinates (mm), "speaker frame": origin on the axis at the FRONT face of the
mounting flange (the face that will sit on the floor gasket). The cone and
surround face -Z (they protrude slightly below the flange face); the basket and
magnet go +Z. Placing it in the base needs only a translation, because the cone
faces down.

"C" is the speaker actually chosen (measured). Earlier candidates (see
devdocs/panic-button-design-plan.md section 1.3):
  "B" - dimensioned listing: frame 40.5, depth 18, magnet 22, flange 2.7
  "A" - frame 40, depth 20 (other values assumed the same as B)
"""

from __future__ import annotations

from dataclasses import dataclass, replace

from build123d import Align, Axis, Box, Cone, Cylinder, Pos, Rot, fillet

A_MIN = (Align.CENTER, Align.CENTER, Align.MIN)
A_MAX = (Align.CENTER, Align.CENTER, Align.MAX)


@dataclass
class Speaker:
    name: str = "B"
    frame_d: float = 40.5          # listing B (+/-0.4)
    depth: float = 18.0            # listing B - flange front face to magnet back
    flange_t: float = 2.7          # listing B
    magnet_d: float = 22.0         # listing B
    magnet_h: float = 8.0          # ESTIMATE
    surround_d: float = 35.0       # ESTIMATE - outer diameter of the rubber surround
    front_protrusion: float = 1.0  # ESTIMATE - surround/dome proud of the flange face
    basket_top_d: float = 34.0     # ESTIMATE - basket diameter just behind the flange
    basket_bot_d: float = 26.0     # ESTIMATE - basket diameter at the magnet
    tab_w: float = 12.0            # ESTIMATE - terminal strip width
    tab_r_out: float = 21.5        # ESTIMATE - solder tags + blobs, radius from the axis
    tab_h: float = 4.0             # ESTIMATE - height of the terminal strip behind the flange
    impedance: str = "4 ohm?"      # check

    @property
    def basket_h(self) -> float:
        return self.depth - self.flange_t - self.magnet_h


SPEAKER_B = Speaker()
SPEAKER_A = replace(SPEAKER_B, name="A", frame_d=40.0, depth=20.0)
# measured 2026-11-16 on the speaker actually chosen (30 g): metal rim 40 x 3,
# basket 36 x 10, magnet/coil 23 x 8, 21 overall (so nothing proud of the rim face)
SPEAKER_C = replace(SPEAKER_B, name="C", frame_d=40.0, depth=21.0, flange_t=3.0,
                    magnet_d=23.0, magnet_h=8.0, basket_top_d=36.0, basket_bot_d=36.0,
                    front_protrusion=0.0,
                    # solder lugs on an 18 mm card at the side; 23 wide over the lugs
                    # as supplied (about 20 if bent in), radial reach ESTIMATE
                    tab_w=23.0, tab_r_out=21.5)
SPEAKERS = {"C": SPEAKER_C, "A": SPEAKER_A, "B": SPEAKER_B}


def make_speaker(s: Speaker = SPEAKER_B):
    flange = Cylinder(s.frame_d / 2, s.flange_t, align=A_MIN)
    front = None
    if s.front_protrusion > 0:
        front = Cylinder(s.surround_d / 2, s.front_protrusion, align=A_MAX)
        front = fillet(front.edges().group_by(Axis.Z)[0], s.front_protrusion * 0.9)
    if s.basket_top_d == s.basket_bot_d:
        basket = Pos(0, 0, s.flange_t) * Cylinder(s.basket_top_d / 2, s.basket_h, align=A_MIN)
    else:
        basket = Pos(0, 0, s.flange_t) * Cone(
            s.basket_top_d / 2, s.basket_bot_d / 2, s.basket_h, align=A_MIN)
    magnet = Pos(0, 0, s.depth - s.magnet_h) * Cylinder(s.magnet_d / 2, s.magnet_h, align=A_MIN)
    tabs = Pos(0, 0, s.flange_t) * Box(
        s.tab_r_out, s.tab_w, s.tab_h, align=(Align.MIN, Align.CENTER, Align.MIN))
    spk = flange + basket + magnet + tabs  # tabs point along +X
    if front is not None:
        spk += front
    spk.label = f"speaker_{s.name}"
    return spk


if __name__ == "__main__":
    for s in SPEAKERS.values():
        bb = make_speaker(s).bounding_box()
        print(f"speaker {s.name}: dia {bb.size.X:.1f} x {bb.size.Y:.1f}, "
              f"z {bb.min.Z:.1f}..{bb.max.Z:.1f}")
