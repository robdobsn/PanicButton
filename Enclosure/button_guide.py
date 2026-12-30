"""
Panic Button - button guide (replaces the original black tube assembly) and
IR target disc (replaces the countersunk washer).

Printed parts:
  * button_guide - a rectangular mounting plate that screws to the underside
    of the yellow lid (long east-west, narrow north-south so the ring LEDs
    under the two windows, north and south of the button, stay uncovered), with a tube rising through the lid hole. The red cap's skirt
    slides over the tube. The spring sits on an internal ledge (the "inner
    tube" rim of the original). The plate's underside is the stop flange that
    the target disc catches on. The tube is thinned to 0.9 mm above the spring
    seat so it runs between the cap's skirt and inner ring. Prints plate-down
    with no supports.
  * ir_target    - a wide disc that the original screw passes through into the
    cap's hub. It retains the cap and gives the IR sensor a large flat matt
    reflector. Print it in white.
  * lid_test_plate - a small square of "lid" with the hole and 4 bosses, for
    test-fitting the guide before the real lid exists.

Coordinates (mm), "lid frame": origin on the button axis at the TOP (outer)
surface of the yellow lid. +Z up, out of the box. The inside of the box is -Z.

Run:  .venv/Scripts/python button_guide.py            (build, check, export)
      .venv/Scripts/python button_guide.py --render   (also PNG previews)
      .venv/Scripts/python button_guide.py --show     (OCP CAD Viewer in VS Code)
"""

from __future__ import annotations

import argparse
from dataclasses import dataclass
from pathlib import Path

from build123d import (
    Align, Axis, Box, Compound, Cone, Cylinder, Pos, RectangleRounded, Rot, chamfer,
    export_step, extrude,
)

from mesh3mf import export_3mf
from red_button import P as BTN, make_cap, make_screw, make_spring

HERE = Path(__file__).resolve().parent
OUT = HERE / "output"
A_MIN = (Align.CENTER, Align.CENTER, Align.MIN)


@dataclass
class Guide:
    # --- from the original black tube (measured 2026-11-15) ---------------
    tube_proud: float = 13.6      # measured - tube top above the lid face
    seat_below_top: float = 6.8   # measured - inner tube (spring seat) below the tube top
    seat_id: float = 19.2         # measured - inner tube ID
    flange_below_top: float = 23.0  # measured - washer stop flange below the tube top
    # --- printed guide -------------------------------------------------------
    tube_od: float = 27.4         # through the lid (sets the lid hole)
    tube_wall: float = 1.6
    # thin tip: runs in the 1.5 mm gap between the cap skirt (ID 28.22) and the
    # cap's inner ring (OD 25.22), centred -> 0.25 radial clearance each side
    tip_od: float = 27.72
    tip_wall: float = 1.0         # original ~1 mm
    tip_len: float = 8.5          # measured on the original - thin wall below the tube top
    # spring socket: the spring end sits in a counterbore in the solid tube, below
    # the groove the cap's inner ring travels in, so the spring's end spur can't
    # catch the ring; the spur sits in a radial slot
    spring_seat_drop: float = 3.0 # socket floor below the original seat height
    socket_d: float = 22.5        # spring OD 22.09 + clearance
    spur_slot_w: float = 2.2      # spur wire 1.24
    spur_slot_r: float = 13.3     # spur ~2 mm long -> tip at r ~13.05; leaves 0.4 wall
    spur_groove_r: float = 13.36  # matching groove down the inside of the tip (0.5 wall left)
    spur_ang: float = 0.0         # slot direction (turn the spring to match)
    # stop collar: loose black ring on the lid top round the tube (like the
    # original's 30 mm collar). The skirt end lands on it, so travel stops
    # before the IR target can reach the PCB (the spring no longer goes solid)
    collar_od: float = 30.0
    collar_id: float = 28.0       # passes over the 27.72 tip
    collar_chamfer: float = 0.6
    stop_travel: float = 4.0
    top_chamfer: float = 0.4      # lead-in for the skirt
    plate_w: float = 52.0         # east-west (X); the sides have room
    plate_d: float = 30.0         # north-south (Y); keeps clear of the window LEDs
    plate_t: float = 3.0
    plate_corner_r: float = 3.0
    flange_hole_d: float = 3.4    # screw (2.9) passes with 0.25 clearance: guides it sideways
    fix_x: float = 21.5           # fixing screws at (+-fix_x, +-fix_y)
    fix_y: float = 8.5
    fix_clear_d: float = 2.8      # M2.5 / #2 self-tapper clearance
    # --- lid (yellow) --------------------------------------------------------
    lid_t: float = 3.0            # DESIGN CHOICE - lid top wall thickness
    lid_hole_clear: float = 0.2   # radial clearance of the tube in the lid hole
    boss_d: float = 7.0
    boss_pilot_d: float = 2.2     # pilot hole for M2.5 self-tapper
    test_plate_side: float = 60.0
    # --- IR target -----------------------------------------------------------
    target_d: float = 24.0        # DESIGN CHOICE - wider than the 17 mm washer
    target_t: float = BTN.washer_t  # same thickness so the original screw still fits
    target_hole_d: float = 2.5    # pilot: the ST2.9 screw taps into the target so it moves with it
    # --- motion / sensing ------------------------------------------------------
    travel: float = 3.5           # ESTIMATE - press travel; MEASURE on the original
    ir_gap_pressed: float = 1.5   # DESIGN CHOICE - target to IR sensor when pressed
    ir_part_h: float = 0.8        # from OBJ - tallest top-side part near the IR pair

    # derived (lid frame) -----------------------------------------------------
    @property
    def tube_top_z(self) -> float:
        return self.tube_proud

    @property
    def seat_z(self) -> float:
        return self.tube_top_z - self.seat_below_top

    @property
    def spring_z(self) -> float:          # socket floor = spring bottom end
        return self.seat_z - self.spring_seat_drop

    @property
    def collar_h(self) -> float:          # lid top to the collar top
        return self.cap_z + BTN.skirt_end_z - self.stop_travel

    @property
    def flange_z(self) -> float:          # underside of the plate = stop face
        return self.tube_top_z - self.flange_below_top

    @property
    def plate_top_z(self) -> float:
        return self.flange_z + self.plate_t

    @property
    def boss_h(self) -> float:            # lid underside down to the plate top
        return -self.lid_t - self.plate_top_z

    @property
    def fix_points(self) -> list[tuple[float, float]]:
        return [(sx * self.fix_x, sy * self.fix_y) for sx in (1, -1) for sy in (1, -1)]

    @property
    def cap_z(self) -> float:
        """Lid-frame Z of the cap-frame origin (head underside) when released."""
        return self.flange_z - BTN.washer_top_z


G = Guide()


def make_guide(g: Guide = G):
    tube_id = g.tube_od - 2 * g.tube_wall
    plate = Pos(0, 0, g.flange_z) * extrude(
        RectangleRounded(g.plate_w, g.plate_d, g.plate_corner_r), g.plate_t)
    # thick tube from the plate up to the thin tip (the tip is a little wider,
    # centred in the cap's skirt/inner-ring gap; all of it is above the lid)
    tip_z = g.tube_top_z - g.tip_len
    lower = Pos(0, 0, g.plate_top_z) * Cylinder(
        g.tube_od / 2, tip_z - g.plate_top_z, align=A_MIN)
    upper = Pos(0, 0, tip_z) * Cylinder(g.tip_od / 2, g.tip_len, align=A_MIN)
    upper = chamfer(upper.edges().group_by(Axis.Z)[-1], g.top_chamfer)
    body = plate + lower + upper
    # bores: thin tip, spring socket, seat ID down to the plate, flange hole
    tip_id = g.tip_od - 2 * g.tip_wall
    body -= Pos(0, 0, tip_z) * Cylinder(tip_id / 2, g.tip_len + 1, align=A_MIN)
    body -= Pos(0, 0, g.spring_z) * Cylinder(g.socket_d / 2, tip_z - g.spring_z + 0.01,
                                             align=A_MIN)
    body -= Pos(0, 0, g.plate_top_z) * Cylinder(
        g.seat_id / 2, g.spring_z - g.plate_top_z + 0.01, align=A_MIN)
    # spur slot in the socket + groove down the tip's inside so the spur can pass
    slot = Pos(0, 0, g.spring_z) * Box(g.spur_slot_r, g.spur_slot_w, tip_z - g.spring_z + 0.01,
                                        align=(Align.MIN, Align.CENTER, Align.MIN))
    groove = Pos(0, 0, tip_z - 0.01) * Box(g.spur_groove_r, g.spur_slot_w, g.tip_len + 1,
                                           align=(Align.MIN, Align.CENTER, Align.MIN))
    body -= Rot(0, 0, g.spur_ang) * (slot + groove)
    body -= Pos(0, 0, g.flange_z) * Cylinder(g.flange_hole_d / 2, g.plate_t, align=A_MIN)
    # fixing holes
    for x, y in g.fix_points:
        body -= Pos(x, y, g.flange_z) * Cylinder(g.fix_clear_d / 2, g.plate_t, align=A_MIN)
    body.label = "button_guide"
    return body


def make_collar(g: Guide = G):
    """Travel-stop collar, sitting on the lid top round the guide tube."""
    c = Cylinder(g.collar_od / 2, g.collar_h, align=A_MIN)
    c = chamfer(c.edges().group_by(Axis.Z)[-1], g.collar_chamfer)
    c -= Cylinder(g.collar_id / 2, g.collar_h, align=A_MIN)
    c.label = "stop_collar"
    return c


def make_target(g: Guide = G, travel: float = 0.0):
    """IR target disc, top face against the flange (released) minus travel."""
    t = Cylinder(g.target_d / 2, g.target_t, align=A_MIN)
    t -= Cylinder(g.target_hole_d / 2, g.target_t, align=A_MIN)   # pilot, screw taps in
    csk_h = (BTN.screw_head_d - BTN.screw_d) / 2
    t -= Cone(BTN.screw_head_d / 2, BTN.screw_d / 2, csk_h, align=A_MIN)
    t = Pos(0, 0, g.flange_z - g.target_t - travel) * t
    t.label = "ir_target"
    return t


def make_lid_stub(g: Guide = G, side: float | None = None):
    """Square of lid with the tube hole and 4 fixing bosses (test print / render)."""
    side = side or g.test_plate_side
    lid = Box(side, side, g.lid_t, align=(Align.CENTER, Align.CENTER, Align.MAX))
    for x, y in g.fix_points:
        boss = Pos(x, y, -g.lid_t) * Cylinder(
            g.boss_d / 2, g.boss_h, align=(Align.CENTER, Align.CENTER, Align.MAX))
        lid += boss
        lid -= Pos(x, y, -g.lid_t - g.boss_h) * Cylinder(
            g.boss_pilot_d / 2, g.boss_h + g.lid_t - 1.5, align=A_MIN)  # blind, 1.5 skin
    lid -= Cylinder(g.tube_od / 2 + g.lid_hole_clear, 20,
                    align=(Align.CENTER, Align.CENTER, Align.CENTER))
    lid.label = "lid_stub"
    return lid


def button_parts(g: Guide = G, travel: float = 0.0):
    """Cap, spring and screw placed in the lid frame (pressed by `travel`)."""
    z = g.cap_z - travel
    seat_cap = BTN.spring_seat_z + z          # spring seat on the cap (lid frame)
    spring_len = seat_cap - g.spring_z
    return (Pos(0, 0, z) * make_cap(),
            Pos(0, 0, z) * make_spring(length=spring_len),
            Pos(0, 0, z) * make_screw())


def budget(g: Guide = G):
    z = g.cap_z
    spoke_face = BTN.spring_seat_z + z
    installed = spoke_face - g.spring_z
    limits = {
        "spring solid": installed - BTN.spring_solid_len,
        "spokes hit tube top": spoke_face - g.tube_top_z,
        "skirt end hits stop collar": (BTN.skirt_end_z + z) - g.collar_h,
        "hub hits spring seat ledge": (BTN.hub_bottom_z + z) - g.spring_z
        if BTN.hub_od > g.seat_id else float("inf"),
    }
    target_bottom = g.flange_z - g.target_t
    print("--- geometry (lid frame, z=0 is the lid top surface) ---")
    print(f"head underside z {z:.2f}  head top z {z + BTN.head_h:.2f}  "
          f"(listing says ~31 above lid)")
    print(f"tube top z {g.tube_top_z:.2f}, spring socket floor z {g.spring_z:.2f}, "
          f"flange/plate underside z {g.flange_z:.2f}, plate top z {g.plate_top_z:.2f}")
    print(f"lid boss height below lid {g.boss_h:.2f} (lid t {g.lid_t})")
    print(f"spring: free {BTN.spring_free_len:.2f}, installed {installed:.2f}, "
          f"pressed {installed - g.travel:.2f}, solid ~{BTN.spring_solid_len:.2f}")
    print("--- travel limits (mm available before contact) ---")
    for k, v in limits.items():
        print(f"  {k:28s} {v:6.2f}")
    max_t = min(limits.values())
    flag = "OK" if g.travel <= max_t else "TOO MUCH - reduce travel or re-measure"
    print(f"design travel {g.travel:.2f} vs max {max_t:.2f}: {flag}")
    pressed_bottom = target_bottom - g.travel
    sensor_top = pressed_bottom - g.ir_gap_pressed
    print(f"stop collar {g.collar_h:.2f} tall: travel stops at {max_t:.2f}; target then "
          f"{g.ir_gap_pressed - (max_t - g.travel):.2f} above the IR parts")
    print("--- sensing ---")
    print(f"target underside: released z {target_bottom:.2f}, pressed z {pressed_bottom:.2f}")
    print(f"IR sensor face at z {sensor_top:.2f} -> PCB top surface at "
          f"z ~{sensor_top - g.ir_part_h:.2f} (i.e. {-(sensor_top - g.ir_part_h) - g.lid_t:.2f}"
          f" below the lid underside)")


def clashes(g: Guide = G):
    guide, lid, collar = make_guide(g), make_lid_stub(g), make_collar(g)
    bad = False
    for name, travel in (("released", 0.0), ("pressed", g.travel), ("at stop", g.stop_travel)):
        cap, spring, screw = button_parts(g, travel)
        target = make_target(g, travel)
        pairs = [("cap/guide", cap, guide), ("cap/lid", cap, lid), ("cap/collar", cap, collar),
                 ("collar/guide", collar, guide), ("collar/lid", collar, lid),
                 ("screw/guide", screw, guide), ("target/guide", target, guide),
                 ("guide/lid", guide, lid), ("spring/guide", spring, guide)]
        for pname, a, b in pairs:
            inter = a & b
            v = inter.volume if inter else 0.0
            tol = 0.5 if pname == "spring/guide" else 0.01  # spring rests on the seat
            if v > tol:
                bad = True
                print(f"  CLASH {name:8s} {pname:14s} {v:.2f} mm^3")
    print("clash check:", "problems found" if bad else "no clashes")


def show_in_viewer(g: Guide = G):
    """Released assembly plus a pressed copy offset in X, in the OCP viewer."""
    from ocp_vscode import show

    guide, lid = make_guide(g), make_lid_stub(g)
    objs, names, cols = [], [], []
    for state, travel, dx in (("released", 0.0, 0.0), ("pressed", g.travel, 70.0)):
        cap, spring, screw = button_parts(g, travel)
        for name, shape, col in (
            ("cap", cap, "#d91f1a"), ("spring", spring, "#c0c0c8"),
            ("screw", screw, "#9a9aa5"), ("guide", guide, "#262626"),
            ("ir_target", make_target(g, travel), "#f2f2f2"),
            ("stop_collar", make_collar(g), "#262626"), ("lid_stub", lid, "#f2c719"),
        ):
            objs.append(Pos(dx, 0, 0) * shape)
            names.append(f"{state}/{name}")
            cols.append(col)
    try:
        show(*objs, names=names, colors=cols)
    except Exception as e:  # noqa: BLE001
        print(f"Could not reach the OCP CAD Viewer ({e}).\n"
              "Open it in VS Code first: install the 'OCP CAD Viewer' extension, then\n"
              "Ctrl+Shift+P -> 'OCP CAD Viewer: Open viewer', and run this again.")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--render", action="store_true")
    ap.add_argument("--show", action="store_true",
                    help="send to the OCP CAD Viewer (VS Code extension)")
    a = ap.parse_args()

    if a.show:
        show_in_viewer()
        return

    budget()
    clashes()

    guide, target, lid, collar = make_guide(), make_target(), make_lid_stub(), make_collar()
    OUT.mkdir(exist_ok=True)
    export_3mf(guide, str(OUT / "button_guide.3mf"))
    export_3mf(collar, str(OUT / "stop_collar.3mf"))
    export_3mf(target, str(OUT / "ir_target.3mf"))
    export_3mf(lid, str(OUT / "lid_test_plate.3mf"))
    cap, spring, screw = button_parts()
    export_step(Compound([guide, target, lid, collar, cap, spring, screw], label="button_assy"),
                str(OUT / "button_assembly.step"))
    print(f"exported to {OUT}")

    if a.render:
        from render import render_views
        for name, travel in (("released", 0.0), ("pressed", G.travel)):
            cap, spring, screw = button_parts(G, travel)
            items = [(cap, (0.85, 0.12, 0.10)), (spring, (0.75, 0.75, 0.78)),
                     (screw, (0.6, 0.6, 0.65)), (guide, (0.15, 0.15, 0.15)),
                     (make_target(G, travel), (0.95, 0.95, 0.95)),
                     (collar, (0.2, 0.2, 0.2)), (lid, (0.95, 0.78, 0.10))]
            render_views(items, OUT / f"button_assy_{name}.png",
                         title=f"Button guide assembly - {name}")


if __name__ == "__main__":
    main()
