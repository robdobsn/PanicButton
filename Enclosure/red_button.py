"""
Panic Button - reference model of the red mushroom cap, return spring, and the
original retaining screw + countersunk washer (build123d).

These are REFERENCE parts (not printed). They are used for clearance checks and
to design the button guide (button_guide.py) around them.

Coordinates (mm), "cap frame": origin on the button axis at the UNDERSIDE of the
mushroom head. +Z up (towards the head top). The skirt, spring and screw hang
down into -Z. button_guide.py places this frame in the enclosure.

How the original works: the skirt slides OVER the black outer tube. The spring
sits between the cap's internal spokes and the rim of the inner tube. A
self-tapping screw passes up through a countersunk washer into the cap's hub.
The washer catches under a flange in the inner tube, so the cap cannot come off.
Inside the skirt there is also a concentric inner ring, 1.5 mm in from the
skirt; the top of the original tube is thinned to about 1 mm to run in that gap.

Measured values come from caliper photos (2026-11-15). Values marked
ESTIMATE are guesses; see devdocs/panic-button-design-plan.md for the list.

Run:  .venv/Scripts/python red_button.py              (build + export STEP/STL)
      .venv/Scripts/python red_button.py --render     (also PNG previews)
"""

from __future__ import annotations

import argparse
from dataclasses import dataclass
from pathlib import Path

from build123d import (
    Align, Axis, Box, Circle, Compound, Cone, Cylinder, Helix, Plane, Pos, Rot,
    export_step, fillet, sweep,
)

from mesh3mf import export_3mf

HERE = Path(__file__).resolve().parent
OUT = HERE / "output"

A_MIN = (Align.CENTER, Align.CENTER, Align.MIN)
A_MAX = (Align.CENTER, Align.CENTER, Align.MAX)


@dataclass
class RedButton:
    # --- mushroom head -----------------------------------------------------
    head_d: float = 40.0          # measured - outer diameter over the knurl
    head_h: float = 5.26          # measured - thickness of the knurled disc
    head_top_round: float = 1.5   # ESTIMATE - radius on the top outer edge
    knurl_count: int = 72         # ESTIMATE - number of grooves round the rim
    knurl_w: float = 0.8          # ESTIMATE - groove width
    knurl_depth: float = 0.5      # ESTIMATE - groove depth
    # --- skirt (cylinder under the head) -----------------------------------
    total_h: float = 19.04        # measured - head top to skirt open end
    skirt_od: float = 30.22       # measured
    skirt_wall: float = 1.0       # measured (2026-11-17)
    roof_t: float = 1.0           # ESTIMATE - thickness under the head inside the skirt
    ring_gap: float = 1.5         # measured - skirt inner face to the inner ring's outer face
    ring_wall: float = 1.0        # ESTIMATE
    ring_recess: float = 2.0      # ESTIMATE - skirt end to the inner ring's end (the guide's
                                  # 8.5 mm thin tip clears it at full travel for any value >= 0)
    # --- inside the skirt: hub + radial spokes -----------------------------
    spoke_count: int = 8          # ESTIMATE - count from photo
    spoke_w: float = 1.12         # ESTIMATE
    spoke_recess: float = 11.0    # ESTIMATE - skirt end to spring-seat face of the spokes.
    #                               Must be deep enough to clear the outer tube; MEASURE.
    hub_od: float = 8.0           # ESTIMATE
    hub_bottom_z: float = -12.0   # ESTIMATE - lowest point of the hub boss (cap frame)
    hub_hole_d: float = 2.4       # ESTIMATE - pilot hole for the self-tapping screw
    hub_hole_depth: float = 9.0   # ESTIMATE
    # --- spring -------------------------------------------------------------
    spring_wire_d: float = 1.24   # measured
    spring_od: float = 22.09      # measured
    overall_free_h: float = 41.16  # measured - head top to free spring end
    spring_coils: float = 6.0     # ESTIMATE - count from photo
    # --- screw + washer (original retainer) --------------------------------
    head_top_to_washer: float = 41.18  # measured - head top to washer outer face
    screw_len: float = 30.08      # measured - overall incl. countersunk head
    screw_head_d: float = 6.64    # measured
    screw_d: float = 2.9          # ESTIMATE - ST2.9 self-tapper
    washer_od: float = 17.00      # measured
    washer_t: float = 3.10        # measured
    washer_hole_d: float = 3.4    # ESTIMATE

    # derived ------------------------------------------------------------------
    @property
    def skirt_h(self) -> float:
        return self.total_h - self.head_h

    @property
    def skirt_id(self) -> float:
        return self.skirt_od - 2 * self.skirt_wall

    @property
    def skirt_end_z(self) -> float:
        return -self.skirt_h

    @property
    def spring_seat_z(self) -> float:
        """Face of the spokes that the spring sits against."""
        return self.skirt_end_z + self.spoke_recess

    @property
    def spring_free_len(self) -> float:
        free_end_z = self.head_h - self.overall_free_h
        return self.spring_seat_z - free_end_z

    @property
    def spring_solid_len(self) -> float:
        return (self.spring_coils + 2) * self.spring_wire_d  # +2 closed end turns

    @property
    def washer_bottom_z(self) -> float:
        return self.head_h - self.head_top_to_washer

    @property
    def washer_top_z(self) -> float:
        return self.washer_bottom_z + self.washer_t

    @property
    def screw_tip_z(self) -> float:
        return self.washer_bottom_z + self.screw_len


P = RedButton()


def make_cap(p: RedButton = P):
    # head disc with rounded top edge
    head = Cylinder(p.head_d / 2, p.head_h, align=A_MIN)
    head = fillet(head.edges().group_by(Axis.Z)[-1], p.head_top_round)

    # knurl grooves round the rim (stop short of the rounded top)
    groove = Box(p.knurl_depth * 2, p.knurl_w, p.head_h - p.head_top_round, align=A_MIN)
    head -= Compound([
        Rot(0, 0, i * 360 / p.knurl_count) * Pos(p.head_d / 2, 0, 0) * groove
        for i in range(p.knurl_count)
    ])

    # skirt: tube, closed at the head end
    skirt = Cylinder(p.skirt_od / 2, p.skirt_h, align=A_MAX)
    skirt -= Pos(0, 0, p.skirt_end_z) * Cylinder(
        p.skirt_id / 2, p.skirt_h - p.roof_t, align=A_MIN)

    # spokes from the spring-seat face up to the roof; hub boss lower still
    roof_z = -p.roof_t
    spoke_h = roof_z - p.spring_seat_z
    spoke = Pos(0, 0, p.spring_seat_z) * Box(
        p.skirt_id / 2 + 0.2, p.spoke_w, spoke_h,
        align=(Align.MIN, Align.CENTER, Align.MIN))
    spokes = Compound([Rot(0, 0, i * 360 / p.spoke_count) * spoke
                       for i in range(p.spoke_count)])
    hub = Pos(0, 0, p.hub_bottom_z) * Cylinder(
        p.hub_od / 2, roof_z - p.hub_bottom_z, align=A_MIN)
    wheel = hub + spokes
    wheel -= Pos(0, 0, p.hub_bottom_z) * Cylinder(
        p.hub_hole_d / 2, p.hub_hole_depth, align=A_MIN)

    # inner ring, concentric with the skirt (the guide tube's tip runs in the gap)
    ring_od = p.skirt_id - 2 * p.ring_gap
    ring_z0 = p.skirt_end_z + p.ring_recess
    ring = Pos(0, 0, ring_z0) * Cylinder(ring_od / 2, roof_z - ring_z0, align=A_MIN)
    ring -= Pos(0, 0, ring_z0 - 1) * Cylinder(
        ring_od / 2 - p.ring_wall, roof_z - ring_z0 + 2, align=A_MIN)

    cap = head + skirt + wheel + ring
    cap.label = "red_cap"
    return cap


def make_spring(p: RedButton = P, length: float | None = None):
    """Spring hanging down from the spoke seat. `length` = current length."""
    length = p.spring_free_len if length is None else length
    r_mean = (p.spring_od - p.spring_wire_d) / 2
    h = length - p.spring_wire_d
    path = Helix(h / p.spring_coils, h, r_mean)
    profile = Plane(origin=path @ 0, z_dir=path % 0) * Circle(p.spring_wire_d / 2)
    spring = sweep(profile, path, is_frenet=True)
    # the helix runs +Z from 0; flip it so it hangs down from the seat
    spring = Pos(0, 0, p.spring_seat_z - p.spring_wire_d / 2) * Rot(180, 0, 0) * spring
    spring.label = "spring"
    return spring


def make_screw(p: RedButton = P):
    """Countersunk self-tapper, head flush with the washer's bottom face."""
    csk_h = (p.screw_head_d - p.screw_d) / 2      # 90 degree countersink
    head = Cone(p.screw_head_d / 2, p.screw_d / 2, csk_h, align=A_MIN)
    shank = Pos(0, 0, csk_h) * Cylinder(p.screw_d / 2, p.screw_len - csk_h, align=A_MIN)
    screw = Pos(0, 0, p.washer_bottom_z) * (head + shank)
    screw.label = "screw"
    return screw


def make_washer(p: RedButton = P):
    """Original countersunk washer (countersink on the bottom face)."""
    w = Cylinder(p.washer_od / 2, p.washer_t, align=A_MIN)
    w -= Cylinder(p.washer_hole_d / 2, p.washer_t, align=A_MIN)
    csk_h = (p.screw_head_d - p.washer_hole_d) / 2
    w -= Cone(p.screw_head_d / 2, p.washer_hole_d / 2, csk_h, align=A_MIN)
    w = Pos(0, 0, p.washer_bottom_z) * w
    w.label = "washer"
    return w


def report(p: RedButton = P):
    print(f"cap     : head d {p.head_d}, skirt OD/ID {p.skirt_od}/{p.skirt_id:.2f}, "
          f"skirt end z {p.skirt_end_z:.2f}, spring seat z {p.spring_seat_z:.2f}")
    print(f"spring  : free length {p.spring_free_len:.2f}, solid ~{p.spring_solid_len:.2f}")
    print(f"retainer: washer z {p.washer_bottom_z:.2f}..{p.washer_top_z:.2f}, "
          f"screw tip z {p.screw_tip_z:.2f} "
          f"(engagement in hub {p.screw_tip_z - p.hub_bottom_z:.2f})")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--render", action="store_true")
    a = ap.parse_args()

    cap, spring = make_cap(), make_spring()
    screw, washer = make_screw(), make_washer()
    report()

    OUT.mkdir(exist_ok=True)
    export_step(Compound([cap, spring, screw, washer], label="red_button"),
                str(OUT / "red_button.step"))
    export_3mf(cap, str(OUT / "red_cap.3mf"))
    print(f"exported to {OUT}")

    if a.render:
        from render import render_views
        render_views([(cap, (0.85, 0.12, 0.10)), (spring, (0.75, 0.75, 0.78))],
                     OUT / "red_button.png", title="Red button cap + free spring")


if __name__ == "__main__":
    main()
