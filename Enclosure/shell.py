"""
Panic Button - the printed shell: yellow lid, black base, speaker shelf and the
two backlit message inserts.

Outside it copies the original e-stop station (measured 2026-11-16):
71.77 mm square, lid 20.96 mm tall, base 36.42 mm tall, corner radius centred on
the four corner screws (58.5 mm pitch). Four M4 x 32 domed cross-head screws go
down through the lid corners into M4 heat-set inserts at the top of the base
corner columns. Printed TPU feet go under the base (sound exit for the
downward-facing speaker), so they add to the 57.38 mm body height.

Inside:
  lid   - button hole + 4 bosses for the guide plate (button_guide.py)
        - two light boxes, north and south of the button. Each has a pocket that
          thins the lid top to `skin_t`, so the window is invisible from the
          outside; the message insert sits in the pocket against the skin
        - 4 fins that press down on the PCB's top edge band (2 with side lips
          that locate the board east-west)
        - pockets over the base's 4 PCB tabs, and a 1.2 mm mic hole through
          the south wall (the SE tab's snorkel meets it)
        - a tongue below the split line that locates the lid in the base
  base  - corner columns with M4 heat-set inserts
        - the PCB hold: 4 bosses (on arms from the corner columns) with
          ledges under the board's corners; the pcb_tab_* parts screw onto them
        - USB-C slot + outside recess for the plug overmould (north wall)
        - floor grille; a locating rim round the speaker's metal rim (sideways
          support) and 3 bosses for the speaker clamp; the speaker sits
          face-down in a TPU seal (speaker_seal) inside the locating rim
        - underside: 4 corner recesses + peg holes for the printed feet, and the gift message
          in two arcs round the grille (reads correctly from below), filled
          flush with yellow (base_yellow: one two-colour print with the base)
        - a shallow recess for a 20 x 20 mm QR label on the east wall
  speaker_seal - TPU boot round the speaker rim: 1 mm ring under it + 1 mm
          wall round its edge (grips the rim by 0.1); replaces the foam gasket
  speaker_shelf - one part: a clamp ring screwed down onto the speaker rim
          with 3 M2.5 self-tappers (same as the guide plate), a drum wall
          round the speaker, and a flat shelf on top that the battery is
          stuck to. The screws are reached down 3 tubes from the shelf top,
          so the shelf goes in with the speaker. Prints shelf-down.
        - a recessed pocket in the floor (SW, next to the speaker) for a
          panel-mount power push button, wired across the PCB's own button
  pcb_tab_<se|sw|ne|nw> - corner tabs on the board's top edge band, each
          screwed down into a base boss (M2.5 x 8), so the base holds the
          board and the cabling can be done with the lid off. pcb_tab_se also
          carries the mic snorkel: the mic is bottom-ported through the PCB,
          so a groove under the tab picks up the port on the board's top face
          and leads it out past the board edge to the lid wall hole (1 mm foam
          ring between). Print top-down.
  ir_fence  - black wall glued to the PCB between IR TX and RX (centre LED
          footprint, not fitted); the target face closes it when pressed, so
          the IR reading drops to ~0. ir_fence_jig centres it for gluing.
  insert_<n|s> - message inserts styled like the "DON'T PANIC" sticker: red
          letters with a white (shows yellow through the lid) outline in a
          black mask, on a white diffuser. 3 aligned 3MFs per window
          (_black, _red, _white) for a multi-colour print; with 2 colours,
          print _red in white and let the LEDs set the colour.

Print orientation: lid face-down (window skins are the first layers, so the
top surface is the smooth bed side); base floor-down; speaker shelf shelf-down; PCB tabs
top-down; inserts
mask-up. None needs supports.

Coordinates: the lid frame (button_guide.py). Origin on the button axis at the
lid top, +Z up; USB-C north (+Y).

Run:  .venv/Scripts/python shell.py            (build, check, export every printed STL,
                                                incl. button_guide, stop_collar, ir_target)
      .venv/Scripts/python shell.py --render   (also PNG previews)
      .venv/Scripts/python shell.py --show     (whole assembly in the OCP viewer)
"""

from __future__ import annotations

import argparse
import math
from dataclasses import dataclass, field
from pathlib import Path

from build123d import (
    Align, Axis, Box, CenterArc, Circle, Compound, Cone, Cylinder, Face, GeomType, Kind, Plane,
    Polygon, Pos, Rectangle,
    RectangleRounded, RegularPolygon, Rot, Text, TextAlign, export_step, chamfer, extrude, fillet, mirror, offset,
)

from battery import BATTERIES
from mesh3mf import export_3mf
from button_guide import G, make_collar, make_guide, make_target
from speaker import SPEAKERS
from stackup import S, batt_footprint, pcb_ref

HERE = Path(__file__).resolve().parent
OUT = HERE / "output"
A_MIN = (Align.CENTER, Align.CENTER, Align.MIN)
A_MAX = (Align.CENTER, Align.CENTER, Align.MAX)


@dataclass
class Shell:
    # --- fasteners -------------------------------------------------------------
    screw_len: float = 32.0        # M4 x 32, head underside screw_sink below the lid top
    screw_head_d: float = 8.0      # measured
    screw_head_h: float = 3.1      # ESTIMATE - ISO 7045 M4 pan head
    screw_clear_d: float = 4.5
    screw_sink: float = 3.5        # head underside below the lid top (counterbore depth)
    cbore_d: float = 8.6           # head 8.0 + clearance
    pilot_skin: float = 1.5        # solid lid left above the guide-plate pilot holes
    insert_hole_d: float = 5.6     # CHECK against your inserts (M4 heat-set, typ. 5.6-5.7)
    insert_len: float = 8.1        # CHECK - typical M4 heat-set insert length
    tip_hole_d: float = 4.5        # below the insert, for the screw tip
    top_fillet: float = 1.0        # lid top edge
    bottom_fillet: float = 0.8     # base bottom edge
    # --- lid / base joint ------------------------------------------------------
    tongue_t: float = 1.6
    tongue_h: float = 5.0          # alignment skirt into the base
    tongue_clear: float = 0.2
    tongue_lead: float = 0.6       # stepped-in lead-in at the bottom of the skirt
    tongue_lead_h: float = 1.0
    tongue_join_h: float = 1.5     # band above the split joining the skirt to the wall
    # --- windows (lid frame, inner pocket = insert area) ------------------------
    # letters + outline are the lid's own first layers (multi-colour print,
    # face-down): red letters, clear outline, 3 x 0.2 layers; behind them a
    # letter-shaped cavity opens into the light well. Background solid yellow.
    face_t: float = 0.6
    box_wall: float = 1.2
    box_gap: float = 0.8           # light box bottom above the tallest top-side part (LEDs)
    # inner (button-side) edge y of each light box: (top part, LED level). The
    # south box jogs north at 45 deg below the guide plate so the populated
    # LEDs (LED1, LED2, LED12) sit fully inside; the north one (LED6-8) is
    # moved 1 mm south of the window for margin.
    # (south: was -16.4, -14.6 before the light tubes; widened by tube_grow)
    box_inner_y: dict = field(default_factory=lambda: {"north": (17.0, 17.0),
                                                       "south": (-15.45, -13.65)})
    # black light tubes glued into the wells: stop light leaking sideways into
    # the yellow lid and hold the word panels up in their pockets. The wall's
    # inner face is just inside the window edge (under the panel's black
    # border); a lip at the top rises into the pocket and presses the panel.
    tube_wall: float = 0.95
    tube_overlap: float = 0.15     # wall inner face inside the window edge
    tube_clear: float = 0.15       # tube to well, each side (slip fit + glue)
    tube_peg_clear: float = 0.3    # tube slot round each PCB peg
    tube_hold_len: float = 3.0     # south well: end stubs of the button-side wall (no full wall)
    tube_lip_w: float = 0.7       # lip reaches 0.85 in from the window edge (halo starts >= 0.95)
    windows: dict = field(default_factory=lambda: {
        # name: (x0, x1, y0, y1, text) - text centred at |y| 25.5, outside the head shadow
        "north": (-22.5, 22.5, 18.0, 31.0, "DON'T"),
        "south": (-22.5, 22.5, -31.0, -16.4, "PANIC"),
    })
    text_y: float = 25.5           # outside the head's shadow (head radius 20)
    text_h_max: float = 9.0
    font_path: str = "C:/Windows/Fonts/BRLNSDB.TTF"   # Berlin Sans FB Demi - close to the sticker
    outline_w: float = 0.9         # clear outline round the red letters (> 2 lines at 0.4 nozzle)
    text_margin: float = 0.8
    insert_clear: float = 0.15     # (text sizing margin, from the old separate panels)
    skin_t: float = 0.8            # pocket floor z = -(skin_t + mask_t + diffuser_t) = -2.4:
    diffuser_t: float = 0.6        #   the light tube's lip presses against it
    mask_t: float = 1.0
    # --- PCB mounting (PCB-frame y, so they follow the board) ---------------------
    fin_w: float = 2.0
    fin_x_in: float = 26.3         # fin inner end; clear of the ring LEDs (|x| <= 25)
    fins: tuple = ((1, -15.0, False), (-1, -15.0, False), (1, 8.0, True), (-1, 11.0, False))
    # west-edge notch in the board (PCB frame, from the STEP outline): the lid
    # key fills it and locates the board north-south (USB plug insertion)
    notch_x: float = -26.95        # notch bottom; board edge is -28.75 either side
    notch_y: tuple = (-9.15, 9.25)
    key_clear: float = 0.35          # (was 0.15) the base tabs now locate the board
    # (removed 2026-11-29) round lid pegs on the slanted SW / SE edges; kept
    # only because the printed south light tube is slotted round them
    sw_edge: tuple = ((-25.5, -18.58), (-9.69, -27.54))
    edge_tab_x: float = 24.0       # (as printed) the south light tube is notched to pass these
    edge_tab_d: float = 4.0        # was 3.0 (and hung off a 3 mm^2 corner of the light box)
    edge_tab_gap: float = 0.1
    lip_gap: float = 0.45            # (was 0.25)
    lip_t: float = 1.2
    lip_below: float = 0.8         # lip reaches this far below the board's bottom face
    # PCB held in the BASE (2026-11-29): 4 screwed corner tabs. Each base boss
    # hangs off the nearest corner column (the speaker shelf rules out posts
    # from the floor) and carries a ledge under the board's bottom face; a tab
    # on the board's top edge band is screwed down into it (M2.5 x 8). The SE
    # tab also carries the mic snorkel: the mic is bottom-ported through the
    # PCB, so its port opens on the board's TOP face.
    hold_pts: tuple = ((22.0, -26.8), (-25.62, -22.09), (22.0, 26.8), (-22.0, 26.8))   # lid frame
    hold_names: tuple = ("se", "sw", "ne", "nw")
    # boss arm anchor: nearest corner column, or the south wall (under the lid
    # skirt). SW: the only clear stretch of edge for a ledge is near the corner
    # (side-push button and an LED further along), over the power switch, so
    # its boss is shorter to keep the arm 2.5+ above the switch and its wires
    hold_anchor: tuple = ("col", "col", "col", "col")
    hold_boss_h: tuple = (7.6, 5.6, 7.6, 7.6)   # pilots go right through (M2.5 x 8 everywhere)
    hold_boss_r: float = 2.75
    hold_squeeze: float = 0.15        # boss top below the board's bottom face: the screw pre-loads the tab
    hold_arm_gap: float = 0.2         # arm top below the split line
    ledge_reach: float = 1.5          # ledge under the board, in from its edge
    ledge_len: float = 5.0            # along the edge
    ledge_t: float = 1.5
    tab_r: float = 3.2
    tab_top_z: float = -17.5          # 0.8 under the light tubes
    tab_reach: float = 1.8            # tab on the board's top face, in from its edge
    tab_len: float = 5.0
    tab_edge_gap: float = 0.1
    tab_head_d: float = 5.0           # M2.5 pan head counterbore
    tab_floor: float = 1.6            # tab under the head
    part_clear: float = 0.3           # ledges / tabs to board parts
    # mic snorkel: groove under the SE tab from the port to past the board edge,
    # a drop, then a channel to the lid's south wall (hole there). An O-ring
    # (~4 OD x 2 ID x 0.8) in a face groove on the outlet pad seals to the wall
    snork_w: float = 0.8              # channel width and height
    snork_wall: float = 0.8
    snork_dx: float = 0.18            # channel centre east of the port (away from LED1's corner)
    snork_z: float = -19.9            # outlet channel centre = lid hole, just above the split
    snork_gap: float = 0.3            # outlet face to the lid wall (was 0.8 with a foam ring)
    snork_pad: float = 5.6
    mic_hole_d: float = 1.2
    # O-ring groove: centred 0.3 below the hole so 0.55 of pad stays under the
    # tab top; the hole (r 0.6) still sits inside the ring's 2.0 ID
    oring_z: float = -20.2
    oring_island_d: float = 1.9       # groove inner dia: the ring's 2.0 ID sits over it
    oring_groove_od: float = 4.3      # for a ~4 OD ring
    oring_groove_depth: float = 0.35  # + gap 0.3 = 0.65: ~20% squeeze on a 0.8 section
    # the lid as printed (2026-12-02): its snorkel pocket was cut for the
    # original 4 mm pad with a 0.8 gap; keep it so the lid needn't be reprinted
    lid_pad_half: float = 2.4
    lid_pad_gap: float = 0.8
    # --- IR fence: black wall glued to the PCB between IR TX and RX, in the
    # unfitted centre LED's footprint. Released, light passes over it to the
    # white target and back; pressed, the target face closes it (reading ~0).
    fence_t: float = 1.2
    fence_half_len: float = 10.5      # along y about the IR pair; the ends stay under the 24 mm target
    fence_gap: float = 0.3            # fence top below the target face at full (stop collar) travel
    fence_foot_w: float = 2.4         # glue foot (clear of the empty LED pads at |x| > 1.95)
    fence_foot_h: float = 0.6
    jig_clear: float = 0.1            # jig channel / part pockets
    jig_roof: float = 1.0
    # --- USB-C ---------------------------------------------------------------------
    usb_slot_w: float = 9.6
    usb_slot_h: float = 3.8
    usb_recess_w: float = 12.5     # plug overmould
    usb_recess_h: float = 7.0
    usb_lip: float = 0.8           # wall left at the receptacle
    # --- speaker -----------------------------------------------------------------
    grille_r: float = 15.0
    grille_hole_d: float = 2.0
    grille_pitch: float = 3.4
    cone_recess_r: float = 18.0    # floor relief under the surround / dome
    cone_recess: float = 1.0
    spk_rim_gap: float = 1.0       # speaker rim to the locating rim, radial (room for the TPU seal wall; was 0.3)
    shelf_rim_gap: float = 0.3     # the gap the printed shelf was sized with (keeps the shelf unchanged)
    # TPU speaker seal (2026-12-01): replaces the foam gasket. A flat ring under
    # the rim (same thickness as the gasket) + a thin wall round the rim's edge,
    # printed a little undersize so it grips the speaker
    seal_wall: float = 1.0
    seal_grip: float = 0.1         # radial: printed ID = rim - 2 x this
    seal_r_in: float = 18.3        # clear of the floor's cone relief (r 18)
    seal_wall_h: float = 0.8       # wall above the rim's face: stops 0.2 under the shelf's foot ring (clamp_drop)
    spk_rim_w: float = 2.0         # locating rim wall
    spk_rim_below: float = 0.6     # locating rim top below the speaker rim top (clamp bears on the speaker)
    spk_tab_ang: float = 45.0      # terminal tab direction (as placed in stackup.place) - CHECK
    spk_tab_notch: float = 25.0    # clamp ring notch for the terminal card + lugs (23 wide)
    clamp_t: float = 2.0
    # the printed speaker rim sits ~2 mm below the ring (measured): a foot ring
    # under the clamp reaches down to it inside the base's locating rim, while
    # the screw ears stay on the boss tops so the screws keep their full bite
    clamp_drop: float = 2.0
    foot_clear: float = 0.3        # foot OD clear of the base locating rim
    clamp_id_clear: float = 1.0    # clamp ring ID = basket diameter + this
    clamp_screw_r: float = 25.5    # radius of the clamp screws
    clamp_angles: tuple = (0.0, 135.0, 270.0)   # clear of the tab (45) and the power button (225)
    clamp_ear_d: float = 7.0
    clamp_screw_clear: float = 2.9 # M2.5
    # feet: printed in TPU 95A (2026-12-02), on the screw axes. A peg presses
    # into a hole in the solid bottom of each corner column (+ a drop of CA).
    # 8.6 recesses: small enough for the SW one to clear the power-button pocket
    foot_d: float = 8.6
    foot_h: float = 3.0            # below the base's bottom face = the sound gap
    foot_clear: float = 0.15       # radial, foot boss in the recess
    foot_tip_d: float = 7.0        # contact face (tapers out to the recess size)
    foot_peg_d: float = 4.2        # 0.2 interference in the hole (TPU squeezes in)
    foot_peg_len: float = 4.0
    foot_hole_d: float = 4.0
    foot_hole_depth: float = 4.5   # above the recess floor
    foot_pts: tuple = ((29.25, 29.25), (-29.25, 29.25), (29.25, -29.25), (-29.25, -29.25))
    # gift message, debossed in the underside in two arcs round the grille.
    # (text, arc centre deg, baseline radius, tops outward) in the frame seen from
    # BELOW (u = -x, v = y), so it reads correctly when the box is turned over
    msg_lines: tuple = (("Happy Xmas Lucy,", 90.0, 22.5, True),
                        ("love Rob 2026 xx", 245.0, 26.5, False))
    msg_font_size: float = 7.0     # caps ~4.8 mm
    msg_depth: float = 0.6
    # QR label recess on the east wall (20 x 20 label)
    qr_side: float = 20.6
    qr_depth: float = 0.4
    # --- power button: panel-mount mini push button, recessed in the floor -------
    # From the supplier drawing (20.7 cap-to-body, 8.3 body, 6.5 tabs, cap 5.6 x 3.5,
    # thread ~6.7, nut 9.8 A/F); nut thickness and washer are ESTIMATE. The front
    # nut sits captive in a hex recess in the pocket ceiling, so the switch screws
    # into it from inside, then the rear nut clamps the panel.
    pb_xy: tuple = (-20.5, -20.5)  # SW, next to the speaker, near the PCB's own button
    pb_hole_d: float = 7.0         # 6.7 thread
    pb_nut_af: float = 9.8
    pb_nut_t: float = 2.0          # ESTIMATE
    pb_panel_t: float = 1.5        # ceiling left above the nut recess
    pb_cap_d: float = 5.6
    pb_cap_proud: float = 6.1      # cap top below the front nut's outer face:
                                   # 20.7 - 8.3 - washer 0.8 - rear nut 2 - panel 1.5 - front nut 2
    pb_body_d: float = 11.4        # rear nut across corners
    pb_body_len: float = 17.6      # panel to tab ends: rear nut 2 + washer 0.8 + 8.3 + 6.5
    pb_inset: float = 1.0          # cap top inside the bottom surface (feet add 3 more)
    pb_pocket_d: float = 13.0
    pb_cup_wall: float = 1.5
    foot_recess: float = 0.5
    # --- speaker shelf (clamp ring + drum + battery shelf) -------------------------
    shelf_t: float = 1.6
    shelf_gap: float = 0.5         # shelf underside above the magnet back (thin foam pad)
    shelf_margin: float = 1.0      # beyond the battery body + PCM
    shelf_edge_clear: float = 0.4  # to the base's inner wall
    drum_t: float = 2.0
    tower_od: float = 9.5          # screw access tubes
    tower_id: float = 6.0          # screwdriver + M2.5 pan head
    wire_win_h: float = 8.0        # opening in the drum over the speaker lugs

    # derived ------------------------------------------------------------------------
    @property
    def pcb_y(self) -> float:          # PCB frame -> lid frame
        return S.pcb_offset_y

    @property
    def usb_z(self) -> float:
        f = pcb_ref()[0]
        return S.pcb_bottom_z - f.usb_bottom / 2

    @property
    def pb_z(self) -> tuple[float, float]:
        """(pocket ceiling = nut outer face, top of the panel) z."""
        zp = -S.box_h + self.pb_inset + self.pb_cap_proud
        return zp, zp + self.pb_nut_t + self.pb_panel_t

    @property
    def pocket_top_z(self) -> float:       # yellow ceiling over the light tube lip
        return -(self.skin_t + self.mask_t + self.diffuser_t)

    @property
    def skirt_in(self) -> float:           # skirt / thickened wall inner face, from centre
        return S.inner / 2 - self.tongue_clear - self.tongue_t

    @property
    def tube_grow(self) -> float:          # well widened past the window (x sides)
        return self.tube_wall - self.tube_overlap + self.tube_clear

    @property
    def box_bottom_z(self) -> float:
        return S.pcb_top_z + pcb_ref()[0].top_h + self.box_gap


SH = Shell()


# --- helpers ------------------------------------------------------------------------
def _rrect_prism(side, r, z0, z1):
    return Pos(0, 0, z0) * extrude(RectangleRounded(side, side, r), z1 - z0)


def _box(x0, x1, y0, y1, z0, z1):
    return Pos((x0 + x1) / 2, (y0 + y1) / 2, z0) * Box(x1 - x0, y1 - y0, z1 - z0, align=A_MIN)


def _cyl(x, y, r, z0, z1):
    return Pos(x, y, z0) * Cylinder(r, z1 - z0, align=A_MIN)


def _profile_xz(pts, width, y=0.0):
    """Polygon in the XZ plane (x, z points), extruded symmetrically along Y."""
    return Pos(0, y, 0) * extrude(Plane.XZ * Polygon(*pts, align=None), width / 2, both=True)


def _usb_cut(sh: Shell):
    """USB-C slot + outside recess through the north wall (applied to lid and base)."""
    half_in, half_out = S.inner / 2, S.box_side / 2
    x, z = pcb_ref()[0].usb_x, sh.usb_z
    slot = Pos(x, half_in - 0.01, z) * Rot(-90, 0, 0) * extrude(
        RectangleRounded(sh.usb_slot_w, sh.usb_slot_h, sh.usb_slot_h / 2 - 0.01),
        half_out - half_in + 1.01)
    rec = Pos(x, half_in + sh.usb_lip, z) * Rot(-90, 0, 0) * extrude(
        RectangleRounded(sh.usb_recess_w, sh.usb_recess_h, 2.5),
        half_out - half_in - sh.usb_lip + 1.0)
    return slot + rec


def _profile_yz(pts, x0, x1):
    """Polygon in the YZ plane ((y, z) points), extruded along X from x0 to x1."""
    face = Plane.YZ * Polygon(*pts, align=None)
    return Pos(x0, 0, 0) * extrude(face, x1 - x0, dir=(1, 0, 0))   # +X whatever the winding


def _well_prof(sh: Shell, name: str, e: float, far: float, ztop: float, zbot: float,
               e_top: float | None = None):
    """(y, z) outline of a light well: button-side edge (with the 45 deg jog
    under the guide plate) grown by e towards the button, out to y = far.
    e_top (default e) is the growth beside the guide plate, above the jog."""
    sgn = 1 if sh.windows[name][2] > 0 else -1
    yt, yb = sh.box_inner_y[name]
    e_top = e if e_top is None else e_top
    ya, yc = yt - sgn * e_top, yb - sgn * e
    zj0 = G.flange_z - 0.2                     # jog starts just under the guide plate
    zj1 = zj0 - abs(yc - ya)                   # 45 deg
    return [(far, ztop), (ya, ztop), (ya, zj0), (yc, zj1), (yc, zbot), (far, zbot)]


def make_light_tube(sh: Shell, name: str):
    """Black tube lining a light well, from the lid underside down to the
    well bottom, with a lip that rises into the pocket under the panel."""
    x0, x1, y0, y1, _ = sh.windows[name]
    sgn = 1 if y0 > 0 else -1
    g, c, t = sh.tube_grow, sh.tube_clear, sh.tube_wall
    far_out = sgn * (sh.skirt_in - c)          # must pass the skirt when slid in from below
    far_in = (y1 if sgn > 0 else y0) - sgn * sh.tube_overlap
    zb, zt = sh.box_bottom_z, -G.lid_t
    tube = _profile_yz(_well_prof(sh, name, -c, far_out, zt, zb), x0 - g + c, x1 + g - c)
    tube -= _profile_yz(_well_prof(sh, name, -c - t, far_in, zt + 1, zb - 1),
                        x0 - g + c + t, x1 + g - c - t)
    # lip into the pocket, up to the panel's underside
    z_panel = -sh.skin_t - sh.mask_t - sh.diffuser_t
    o, lw = sh.tube_overlap, sh.tube_lip_w
    tube += (_box(x0 + o, x1 - o, y0 + o, y1 - o, zt - 0.01, z_panel)
             - _box(x0 + o + lw, x1 - o - lw, y0 + o + lw, y1 - o - lw, zt - 1, 0))
    # slots for the PCB pegs, which the tube slides up past
    for px, py, _, _ in _edge_tabs(sh):
        tube -= _cyl(px, py, sh.edge_tab_d / 2 + sh.tube_peg_clear, zb - 1, 1)
    tube.label = f"light_tube_{name}"
    return tube


def _edge_tabs(sh: Shell):
    """(x, y, nx, ny) lid-frame centres of the round tabs on the SW / SE edges."""
    (ax, ay), (bx, by) = sh.sw_edge
    dx, dy = bx - ax, by - ay
    L = math.hypot(dx, dy)
    nx, ny = dy / L, -dx / L                  # outward (south-west) normal
    if nx * (ax + bx) / 2 + ny * (ay + by) / 2 < 0:
        nx, ny = -nx, -ny
    x = -sh.edge_tab_x
    y = ay + (x - ax) * dy / dx               # point on the edge
    off = sh.edge_tab_d / 2 + sh.edge_tab_gap
    cx, cy = x + nx * off, y + ny * off + sh.pcb_y
    return [(cx, cy, nx, ny), (-cx, cy, -nx, ny)]


def _hull(pts):
    pts = sorted(set((round(x, 4), round(y, 4)) for x, y in pts))

    def half(seq):
        h = []
        for q in seq:
            while len(h) >= 2 and ((h[-1][0] - h[-2][0]) * (q[1] - h[-2][1])
                                   - (h[-1][1] - h[-2][1]) * (q[0] - h[-2][0])) <= 0:
                h.pop()
            h.append(q)
        return h[:-1]
    return half(pts) + half(pts[::-1])


def _plan_prism(pts, z0, z1):
    return Pos(0, 0, z0) * extrude(Polygon(*pts, align=None), z1 - z0)


_OUTLINE = {}


def _board_outline():
    """Board outline (outer wire only) as a Face at z = 0, lid frame XY."""
    if "f" not in _OUTLINE:
        loc = Pos(0, S.pcb_offset_y, S.pcb_top_z)
        top = (loc * pcb_ref()[1]["board"]).faces().sort_by(Axis.Z)[-1]
        _OUTLINE["f"] = Pos(0, 0, -S.pcb_top_z) * Face(top.outer_wire())
    return _OUTLINE["f"]


def _edge_foot(x: float, y: float):
    """Nearest point on the board outline to (x, y), and the outward unit normal."""
    w = _board_outline().outer_wire()
    best = min(((math.hypot(q.X - x, q.Y - y), q.X, q.Y) for q in (w @ (i / 3000) for i in range(3000))))
    d, fx, fy = best
    return fx, fy, (x - fx) / d, (y - fy) / d


def _edge_band(fx: float, fy: float, reach: float, length: float):
    """Board area within `reach` of its edge and length/2 of (fx, fy) (Face, z = 0)."""
    b = _board_outline()
    return (b - offset(b, -reach, kind=Kind.INTERSECTION)) & (Pos(fx, fy) * Circle(length / 2))


def _pts_of(shape, n: int = 24):
    return [(q.X, q.Y) for e in shape.edges() for q in (e @ (i / n) for i in range(n + 1))]


def _circle_pts(x, y, r, n=32):
    return [(x + r * math.cos(2 * math.pi * i / n), y + r * math.sin(2 * math.pi * i / n)) for i in range(n)]


def _part_boxes(key: str):
    """Bounding boxes of the board's top or bottom parts (lid frame)."""
    loc = Pos(0, S.pcb_offset_y, S.pcb_top_z)
    return [s.bounding_box() for s in (loc * pcb_ref()[1][key]).solids()]


def _cut_parts(shape, key: str, c: float):
    """Remove the board parts (bounding boxes grown by c) from shape."""
    sb = shape.bounding_box()
    for b in _part_boxes(key):
        if b.max.X + c > sb.min.X and b.min.X - c < sb.max.X and b.max.Y + c > sb.min.Y and b.min.Y - c < sb.max.Y:
            shape -= _box(b.min.X - c, b.max.X + c, b.min.Y - c, b.max.Y + c, b.min.Z - c, b.max.Z + c)
    return shape


def _mic_port():
    """Centre (x, y) of the mic's sound hole through the board, lid frame."""
    import button_pcb
    pcb_ref()
    loc = Pos(0, S.pcb_offset_y, S.pcb_top_z)
    mic = (loc * [s for lbl, s in button_pcb._BOTTOM_ITEMS if "MIC" in lbl][0]).bounding_box()
    for e in (loc * pcb_ref()[1]["board"]).edges():
        if e.geom_type == GeomType.CIRCLE and e.radius < 0.3:
            c = e.arc_center
            if mic.min.X < c.X < mic.max.X and mic.min.Y < c.Y < mic.max.Y:
                return c.X, c.Y
    raise RuntimeError("mic port hole not found in the board")


def _snorkel_dims(sh: Shell):
    mx, my = _mic_port()
    w, t = sh.snork_w, sh.snork_wall
    xc = mx + sh.snork_dx
    xa, xb = xc - w / 2 - t, xc + w / 2 + t
    # drop just outside the board: the SE edge rises eastwards, so test its west side
    edge = (_board_outline() & (Pos(xa + 0.005, my - 20) * Rectangle(0.01, 40))).bounding_box().min.Y
    return dict(mx=mx, my=my, xc=xc, xa=xa, xb=xb, ydrop=edge - 0.3,
                yout=-(sh.skirt_in - sh.snork_gap), zc=sh.snork_z)


def _snorkel(sh: Shell):
    """(body, channel) of the mic snorkel, lid frame."""
    d = _snorkel_dims(sh)
    w, t, z0 = sh.snork_w, sh.snork_wall, S.pcb_top_z
    xa, xb, xc, yd, yo, zc, my = d["xa"], d["xb"], d["xc"], d["ydrop"], d["yout"], d["zc"], d["my"]
    hp = sh.snork_pad / 2
    body = (_box(xa, xb, yd - w - t, my + 0.3 + t, z0, sh.tab_top_z)             # over the board
            + _box(xa, xb, yo, yd, zc - w / 2 - t, sh.tab_top_z)                # out to the wall
            + _box(xc - hp, xc + hp, yo, yo + 1.2, sh.oring_z - hp, sh.tab_top_z))   # O-ring pad
    # (all tops flush with the tab top: the tab prints top-down without support)
    ch = (_box(xc - w / 2, xc + w / 2, yd - w, my + 0.3, z0 - 1, z0 + w)        # groove over the port
          + _box(xc - w / 2, xc + w / 2, yd - w, yd, zc - w / 2, z0 + w)        # drop
          + _box(xc - w / 2, xc + w / 2, yo - 1, yd, zc - w / 2, zc + w / 2))   # to the outlet
    # O-ring face groove round the outlet
    gd = sh.oring_groove_depth
    ring = (Cylinder(sh.oring_groove_od / 2, gd + 0.01, align=A_MIN)
            - Cylinder(sh.oring_island_d / 2, gd + 0.01, align=A_MIN))
    ch += Pos(xc, yo - 0.01, sh.oring_z) * Rot(-90, 0, 0) * ring
    return body, ch


def _tab_plan(sh: Shell, i: int):
    """Lid-frame outline of hold tab i: screw circle + the edge band it presses
    (+ the snorkel's footprint over the board for the SE tab)."""
    px, py = sh.hold_pts[i]
    fx, fy, _, _ = _edge_foot(px, py)
    pts = _circle_pts(px, py, sh.tab_r) + _pts_of(_edge_band(fx, fy, sh.tab_reach, sh.tab_len))
    if sh.hold_names[i] == "se":
        d = _snorkel_dims(sh)
        pts += [(d["xa"], d["my"] + 0.3 + sh.snork_wall), (d["xb"], d["my"] + 0.3 + sh.snork_wall),
                (d["xa"], d["ydrop"]), (d["xb"], d["ydrop"])]
    return _hull(pts)


def make_hold_tab(sh: Shell = SH, i: int = 0):
    """Corner tab: sits on the board's top edge band and is screwed down into
    the base boss beside it (M2.5 x 8 self-tapper; the boss top is
    hold_squeeze lower, so tightening pre-loads the board onto the ledge).
    Prints top-down (flat top on the bed)."""
    s = S
    px, py = sh.hold_pts[i]
    tab = _plan_prism(_tab_plan(sh, i), s.pcb_bottom_z, sh.tab_top_z)
    ch = None
    if sh.hold_names[i] == "se":
        body, ch = _snorkel(sh)
        tab += body
    # step over the board edge: inside the outline (+gap) only above its top face
    grown = offset(_board_outline(), sh.tab_edge_gap, kind=Kind.INTERSECTION)
    tab -= Pos(0, 0, s.pcb_bottom_z - 5) * extrude(grown, s.pcb_top_z - s.pcb_bottom_z + 5)
    tab = _cut_parts(tab, "top_parts", 0.15)
    if ch is not None:
        tab -= ch
    tab -= _cyl(px, py, sh.clamp_screw_clear / 2, s.pcb_bottom_z - 1, sh.tab_top_z + 1)
    tab -= _cyl(px, py, sh.tab_head_d / 2, s.pcb_bottom_z + sh.tab_floor, sh.tab_top_z + 1)
    tab.label = f"pcb_tab_{sh.hold_names[i]}"
    return tab


def _hold_supports(sh: Shell, battery: str = "603450", speaker: str = "C"):
    """Base side of the PCB hold: per corner a boss on an arm from the nearest
    corner column (45 deg underside, stays above the speaker shelf) and a
    ledge under the board's bottom face."""
    s = S
    split, r = s.split_z, sh.hold_boss_r
    ztop = s.pcb_bottom_z - sh.hold_squeeze
    zt = ztop - sh.ledge_t + 0.01
    zsk = split - sh.tongue_h - 0.4               # under the lid skirt
    yw, yk = -(s.inner / 2 + 0.5), -(sh.skirt_in - 0.3)
    out, holes = None, []
    for (px, py), anchor, bh in zip(sh.hold_pts, sh.hold_anchor, sh.hold_boss_h):
        zbot = ztop - bh
        fx, fy, _, _ = _edge_foot(px, py)
        if anchor == "col":
            cx, cy = min(s.columns, key=lambda c: math.hypot(c[0] - px, c[1] - py))
            dd = math.hypot(px - cx, py - cy)
            ux, uy = (px - cx) / dd, (py - cy) / dd
            L = dd + r
            pl = Plane(origin=(cx, cy, 0), x_dir=(ux, uy, 0), z_dir=(uy, -ux, 0))
            arm = extrude(pl * Polygon((0, split - sh.hold_arm_gap), (L, split - sh.hold_arm_gap),
                                       (L, zbot), (0, zbot - L), align=None), r, both=True)
            # a second 45 deg arm from the column out under the ledge, so the
            # bridge beyond the boss prints floor-up without support
            lf = math.hypot(fx - cx, fy - cy) + sh.ledge_reach
            vx, vy = (fx - cx) / (lf - sh.ledge_reach), (fy - cy) / (lf - sh.ledge_reach)
            pl2 = Plane(origin=(cx, cy, 0), x_dir=(vx, vy, 0), z_dir=(vy, -vx, 0))
            arm2 = extrude(pl2 * Polygon((0, zt), (lf, zt), (0, zt - lf), align=None),
                           sh.ledge_len / 2, both=True)
        else:
            # from the south wall, under the skirt, then rising at 45 deg
            Lw, sk = py + r - yw, yk - yw
            pl = Plane(origin=(px, yw, 0), x_dir=(0, 1, 0), z_dir=(1, 0, 0))
            arm = extrude(pl * Polygon((0, zsk), (Lw, zsk), (Lw, zbot), (0, zbot - Lw), align=None),
                          r, both=True)
            lf = fy + sh.ledge_reach - yw
            pl2 = Plane(origin=(fx, yw, 0), x_dir=(0, 1, 0), z_dir=(1, 0, 0))
            arm2 = extrude(pl2 * Polygon((0, zsk), (sk, zsk), (sk + zt - zsk, zt), (lf, zt),
                                         (0, zt - lf), align=None), sh.ledge_len / 2, both=True)
        band = _edge_band(fx, fy, sh.ledge_reach, sh.ledge_len)
        bpts = _hull(_circle_pts(px, py, r) + _pts_of(band))
        # (0.05 larger than the ledge, so their walls don't leave sliver faces)
        bridge = Pos(0, 0, ztop - sh.ledge_t) * extrude(
            offset(Polygon(*bpts, align=None), 0.05, kind=Kind.INTERSECTION), sh.ledge_t) + arm2
        ledge = Pos(0, 0, ztop - 0.01) * extrude(band, sh.hold_squeeze + 0.01)
        sup = arm + _cyl(px, py, r, zbot, ztop) + _cut_parts(bridge + ledge, "bottom_parts", sh.part_clear)
        out = sup if out is None else out + sup
        holes.append(_cyl(px, py, G.boss_pilot_d / 2, zbot - 1, ztop + 1))
    for h in holes:
        out -= h
    # clear of the power switch (2.5 over its solder tabs for the wires, 1.5
    # round it so it can be turned in) and 1.5 over the swollen battery
    px, py = sh.pb_xy
    out -= _cyl(px, py, sh.pb_body_d / 2 + 1.5, -S.box_h, sh.pb_z[1] + sh.pb_body_len + 2.5)
    b, spk = BATTERIES[battery], SPEAKERS[speaker]
    bx0, bx1, by0, by1 = batt_footprint(s, b)
    bat_top = s.speaker_face_z + spk.depth + s.foam_t + b.t + b.swell
    out -= _box(bx0 - 1, bx1 + 1, by0 - 1, by1 + 1, -S.box_h, bat_top + 1.5)
    return out


def _fence_pts(sh: Shell, c: float = 0.0):
    """(x, z) profile of the IR fence (grown by c at the sides for the jig channel)."""
    z0 = S.pcb_top_z
    top = G.flange_z - G.target_t - G.stop_travel - sh.fence_gap
    w, fw = sh.fence_t / 2 + c, sh.fence_foot_w / 2 + c
    zf = z0 + sh.fence_foot_h
    zc = zf + (fw - w)                       # 45 deg from the foot to the wall
    return [(-fw, z0), (fw, z0), (fw, zf), (w, zc), (w, top), (-w, top), (-w, zc), (-fw, zf)]


def make_ir_fence(sh: Shell = SH):
    """Black fence between the IR pair (print upright, foot down; black PETG/PLA)."""
    f = _profile_xz(_fence_pts(sh), 2 * sh.fence_half_len, sh.pcb_y)
    f.label = "ir_fence"
    return f


def _ir_area_parts(sh: Shell, x: float, y: float):
    """Fitted top-side parts within |x|, |y - IR line| (the centre LED is not fitted)."""
    loc = Pos(0, sh.pcb_y, S.pcb_top_z)
    out = []
    for s in (loc * pcb_ref()[1]["top_parts"]).solids():
        c = s.bounding_box().center()
        if math.hypot(c.X, c.Y - sh.pcb_y) < 1.0:
            continue                         # centre LED (not fitted)
        bb = s.bounding_box()
        if bb.max.X > -x and bb.min.X < x and bb.max.Y > sh.pcb_y - y and bb.min.Y < sh.pcb_y + y:
            out.append(s)
    return out


def make_fence_jig(sh: Shell = SH, half_x: float = 7.0, half_y: float = 3.5):
    """Gluing jig: a saddle that holds the fence in a channel and locates on
    the IR TX / RX and the two resistors beside them through pockets in its
    underside. Put glue on the fence foot, push the fence up into the channel,
    lower the jig onto the board, let the glue set, lift the jig off.
    Prints top-down (channel and pockets open upwards)."""
    z0, c = S.pcb_top_z, sh.jig_clear
    top = _fence_pts(sh)[4][1]
    jig = _box(-half_x, half_x, sh.pcb_y - half_y, sh.pcb_y + half_y, z0, top + sh.jig_roof)
    jig -= _profile_xz([(x, z if z > z0 else z0 - 1) for x, z in _fence_pts(sh, c)],
                       2 * half_y + 2, sh.pcb_y)
    for s in _ir_area_parts(sh, half_x, half_y):
        bb = s.bounding_box()
        jig -= _box(bb.min.X - c, bb.max.X + c, bb.min.Y - c, bb.max.Y + c, z0 - 1, bb.max.Z + 0.2)
    jig.label = "ir_fence_jig"
    return jig


# --- lid ---------------------------------------------------------------------------
def make_lid(sh: Shell = SH):
    s, f = S, pcb_ref()[0]
    split, half_in = s.split_z, s.inner / 2
    lid = _rrect_prism(s.box_side, s.corner_r, split, 0.0)
    lid = fillet(lid.edges().group_by(Axis.Z)[-1], sh.top_fillet)
    lid -= _rrect_prism(s.inner, s.corner_r - s.wall, split - 1, -G.lid_t)
    for x, y in s.columns:
        lid += _cyl(x, y, s.col_r, split, -G.lid_t + 0.01)

    # light boxes, before the button hole so nothing refills it
    zb = sh.box_bottom_z
    w, g = sh.box_wall, sh.tube_grow
    for name, (x0, x1, y0, y1, _) in sh.windows.items():
        far = (1 if y0 > 0 else -1) * (half_in + 0.1)
        # button-side wall beside the guide plate: only if it can be printable
        # (south: no room, the black tube is the wall there)
        room = abs(sh.box_inner_y[name][0]) - (G.plate_d / 2 + 0.2)
        e_top = w if room >= w else (room if room >= 0.8 else 0.0)
        box = _well_prof(sh, name, w, far, -G.lid_t + 0.01, zb, e_top)
        if e_top >= w:
            lid += _profile_yz(box, x0 - g - w, x1 + g + w)
        else:
            # no full button-side wall (it would start in mid-air under the
            # guide plate): side walls + a short stub at each end that holds the
            # black tube's corners; the guide plate stops it above the stubs
            ln = sh.tube_hold_len
            lid += _profile_yz(box, x0 - g - w, x0 - g + ln)
            lid += _profile_yz(box, x1 + g - ln, x1 + g + w)
        lid -= _profile_yz(_well_prof(sh, name, 0, far, -G.lid_t, zb - 1), x0 - g, x1 + g)
        # shallow pocket for the light tube's lip; the yellow above it is solid
        # except the letter-shaped light path cut in make_face's caller below
        lid -= _box(x0, x1, y0, y1, -G.lid_t - 0.01, sh.pocket_top_z)

    # letters + outline: cut through the lid top (the face layers are the
    # separate red / clear bodies; behind them the cavity carries the light)
    for name in sh.windows:
        lid -= _outline_prism(sh, name, sh.pocket_top_z - 0.01, 0.01)

    # guide plate bosses (as in button_guide.make_lid_stub)
    for x, y in G.fix_points:
        lid += Pos(x, y, -G.lid_t) * Cylinder(G.boss_d / 2, G.boss_h, align=A_MAX)
        lid -= _cyl(x, y, G.boss_pilot_d / 2, -G.lid_t - G.boss_h, -sh.pilot_skin)  # blind
    lid -= _cyl(0, 0, G.tube_od / 2 + G.lid_hole_clear, -30, 5)

    # PCB fins (press on the top edge band) and side lips
    edge = {1: f.x_max, -1: f.x_min}
    for sgn, py, lip in sh.fins:
        y = py + sh.pcb_y
        xa, xb = sorted((sgn * sh.fin_x_in, sgn * (half_in + 0.1)))
        lid += _box(xa, xb, y - sh.fin_w / 2, y + sh.fin_w / 2, s.pcb_top_z, -G.lid_t + 0.01)
        if lip:
            la = edge[sgn] + sgn * sh.lip_gap
            xa, xb = sorted((la, la + sgn * sh.lip_t))
            # solid from the lip out to the (thickened) wall / skirt, not a thin plate
            xa, xb = sorted((la, sgn * (half_in - sh.tongue_clear - 0.1)))
            lid += _box(xa, xb, y - sh.fin_w / 2, y + sh.fin_w / 2,
                        s.pcb_bottom_z - sh.lip_below, s.pcb_top_z + 0.01)
            # bridge from the lip back to the wall above the board
            xa, xb = sorted((la, sgn * (half_in + 0.1)))
            lid += _box(xa, xb, y - sh.fin_w / 2, y + sh.fin_w / 2, s.pcb_top_z, s.pcb_top_z + 1)

    # key in the board's west-edge notch: lid underside down past the board
    kz0 = s.pcb_bottom_z - sh.lip_below
    kx0 = -(half_in - sh.tongue_clear)
    lid += _box(kx0, sh.notch_x - sh.key_clear,
                sh.notch_y[0] + sh.key_clear + sh.pcb_y, sh.notch_y[1] - sh.key_clear + sh.pcb_y,
                kz0, -G.lid_t + 0.01)

    # alignment skirt below the split line, with a stepped lead-in at the bottom
    a = s.inner - 2 * sh.tongue_clear
    r0 = s.corner_r - s.wall
    zt0, zl = split - sh.tongue_h, split - sh.tongue_h + sh.tongue_lead_h
    tongue = (_rrect_prism(a, r0, zl, split + 0.01)
              + _rrect_prism(a - 2 * sh.tongue_lead, r0 - sh.tongue_lead, zt0, zl + 0.01)
              # band above the split line joining the skirt to the lid wall
              + _rrect_prism(s.inner + 0.2, r0 + 0.1, split, split + sh.tongue_join_h)
              - _rrect_prism(a - 2 * sh.tongue_t, r0 - sh.tongue_t, zt0 - 1,
                             split + sh.tongue_join_h + 1))
    cut0 = zt0 - 1
    for x, y in s.columns:
        tongue -= _cyl(x, y, s.col_r + 0.3, cut0, split + 1)
    tongue -= _box(-sh.usb_recess_w / 2 - 1, sh.usb_recess_w / 2 + 1, 0, half_in + 5,
                   cut0, split + sh.tongue_join_h + 0.1)
    lid += tongue

    # thickened lower walls: inner face flush with the skirt's inner face, so
    # nothing overhangs when printed face-down; a 45 deg slope up to the plain
    # wall just under the light wells
    ti, ri = a - 2 * sh.tongue_t, r0 - sh.tongue_t
    zc = zb - (s.inner - ti) / 2
    thick = (_rrect_prism(s.inner + 0.2, r0 + 0.1, split, zb)
             - _rrect_prism(ti, ri, split - 1, zc + 0.01)
             - Pos(0, 0, zc) * extrude(RectangleRounded(ti, ti, ri), zb - zc + 0.01, taper=-45))
    thick -= _box(-sh.usb_recess_w / 2 - 1, sh.usb_recess_w / 2 + 1, 0, half_in + 5,
                  split - 1, zb + 1)
    lid += thick

    # clearance over the base's PCB tabs, and the mic hole through the south wall
    for i in range(len(sh.hold_pts)):
        pk = offset(Polygon(*_tab_plan(sh, i), align=None), 0.4, kind=Kind.INTERSECTION)
        lid -= Pos(0, 0, split - 0.01) * extrude(pk, sh.tab_top_z + 0.4 - split)
    d = _snorkel_dims(sh)
    hp, yl = sh.lid_pad_half, -(sh.skirt_in - sh.lid_pad_gap)
    lid -= _box(d["xa"] - 0.4, d["xb"] + 0.4, yl - 0.01, d["ydrop"] + 0.4, split - 1, sh.tab_top_z + 0.4)
    lid -= _box(d["xc"] - hp, d["xc"] + hp, yl - 0.01, yl + 1.6, d["zc"] - hp, sh.tab_top_z + 0.4)
    lid -= Pos(d["xc"], yl + 0.5, d["zc"]) * Rot(90, 0, 0) * Cylinder(
        sh.mic_hole_d / 2, S.box_side / 2 + 1 + yl + 0.5, align=A_MIN)

    # screw holes and the USB notch
    for x, y in s.columns:
        lid -= _cyl(x, y, sh.screw_clear_d / 2, split - 5, 1)
        lid -= _cyl(x, y, sh.cbore_d / 2, -sh.screw_sink, 1)
    lid -= _usb_cut(sh)
    lid.label = "lid"
    return lid


# --- base --------------------------------------------------------------------------
def _clamp_points(sh: Shell):
    return [(sh.clamp_screw_r * math.cos(math.radians(a)),
             sh.clamp_screw_r * math.sin(math.radians(a))) for a in sh.clamp_angles]


def _spk_rim_top(spk) -> float:
    return S.speaker_face_z + spk.flange_t


def _message(sh: Shell):
    """The debossing tool for the underside message: each line on an arc,
    laid out as seen from below, then mirrored into the model frame."""
    bot, fs = -S.box_h, sh.msg_font_size
    tool = None
    for txt, centre, r, outward in sh.msg_lines:
        w = Text(txt, fs, font_path=sh.font_path).bounding_box().size.X
        span = math.degrees(w / r) * 1.06          # the glyphs spread a little on the arc
        if outward:   # clockwise over the top: tops point outward
            path = CenterArc((0, 0), r, centre + span / 2, -span)
        else:         # anticlockwise under the bottom: tops point inward
            path = CenterArc((0, 0), r, centre - span / 2, span)
        t = Text(txt, fs, font_path=sh.font_path, path=path,
                 text_align=(TextAlign.LEFT, TextAlign.BOTTOM))
        # mirror the 2D glyphs (not the solid) and repair them: a few of this
        # font's outlines ("pp", "y") are invalid faces that wreck the boolean
        for g in mirror(t, Plane.YZ).faces():
            g = g.fix()
            if g.normal_at().Z < 0:
                g = -g
            glyph = Pos(0, 0, bot - 1) * extrude(g, 1 + sh.msg_depth)
            tool = glyph if tool is None else tool + glyph
    return tool


def make_base_lettering(sh: Shell = SH):
    """Yellow fill for the underside message, flush with the bottom face: load it
    with base.3mf as one multi-colour object (like the lid's red/clear parts)."""
    bot = -S.box_h
    part = _message(sh) & _box(-50, 50, -50, 50, bot, bot + sh.msg_depth)
    part.label = "base_yellow"
    return part


def make_base(sh: Shell = SH, speaker: str = "C"):
    s = S
    spk = SPEAKERS[speaker]
    split, half_in, bot = s.split_z, s.inner / 2, -s.box_h
    base = _rrect_prism(s.box_side, s.corner_r, bot, split)
    base = fillet(base.edges().group_by(Axis.Z)[0], sh.bottom_fillet)
    base -= _rrect_prism(s.inner, s.corner_r - s.wall, s.floor_top_z, split + 1)

    for x, y in s.columns:
        base += _cyl(x, y, s.col_r, s.floor_top_z - 0.01, split)

    # speaker: locating rim, clamp-ring bosses, grille, cone relief
    r_in = spk.frame_d / 2 + sh.spk_rim_gap
    z_rim = _spk_rim_top(spk)
    base += (_cyl(0, 0, r_in + sh.spk_rim_w, s.floor_top_z - 0.01, z_rim - sh.spk_rim_below)
             - _cyl(0, 0, r_in, s.floor_top_z, z_rim + 1))
    for x, y in _clamp_points(sh):
        boss = _cyl(x, y, sh.clamp_ear_d / 2, s.floor_top_z - 0.01, z_rim)
        boss -= _cyl(0, 0, r_in, s.floor_top_z, z_rim + 1)
        base += boss
        base -= _cyl(x, y, G.boss_pilot_d / 2, s.floor_top_z, z_rim + 1)
    base -= _cyl(0, 0, sh.cone_recess_r, s.floor_top_z - sh.cone_recess, s.floor_top_z + 0.01)
    p = sh.grille_pitch
    n = int(sh.grille_r / p) + 1
    for i in range(-n, n + 1):
        for j in range(-n, n + 1):
            x, y = (i + 0.5 * (j % 2)) * p, j * p * math.sqrt(3) / 2
            if math.hypot(x, y) <= sh.grille_r:
                base -= _cyl(x, y, sh.grille_hole_d / 2, bot - 1, s.floor_top_z + 1)

    # PCB hold: bosses + ledges on arms from the corner columns (before the
    # column holes and the button pocket are cut through them)
    base += _hold_supports(sh, speaker=speaker)

    # power button pocket: cup from the floor, hex nut recess, thread hole
    px, py = sh.pb_xy
    zp, zc = sh.pb_z
    base += _cyl(px, py, sh.pb_pocket_d / 2 + sh.pb_cup_wall, bot + 0.5, zc)
    base -= _cyl(px, py, sh.pb_pocket_d / 2, bot - 1, zp)
    nut_r = (sh.pb_nut_af + 0.3) / 2 / math.cos(math.radians(30))
    base -= Pos(px, py, zp - 0.01) * extrude(RegularPolygon(nut_r, 6), sh.pb_nut_t + 0.01)
    base -= _cyl(px, py, sh.pb_hole_d / 2, zp, zc + 1)

    # inserts, screw tip holes
    for x, y in s.columns:
        base -= _cyl(x, y, sh.insert_hole_d / 2, split - sh.insert_len, split + 1)
        base -= _cyl(x, y, sh.tip_hole_d / 2, -sh.screw_sink - sh.screw_len - 1.5, split)
    # underside: feet recesses and the message; QR label recess on the east wall
    for x, y in sh.foot_pts:
        base -= _cyl(x, y, sh.foot_d / 2, bot - 1, bot + sh.foot_recess)
        base -= _cyl(x, y, sh.foot_hole_d / 2, bot, bot + sh.foot_recess + sh.foot_hole_depth)
    base -= _message(sh)
    h, q = s.box_side / 2, sh.qr_side / 2
    zq = (bot + sh.bottom_fillet + split) / 2
    base -= _box(h - sh.qr_depth, h + 1, -q, q, zq - q, zq + q)
    base -= _usb_cut(sh)
    base.label = "base"
    return base


# --- (battery tray replaced by the speaker shelf, see make_shelf) ------------------------------------------------------------------
# --- message inserts ---------------------------------------------------------------
def _text_scale(sh: Shell) -> float:
    """One font scale for all windows: as big as fits the narrowest window."""
    k = 1e9
    for x0, x1, y0, y1, text in sh.windows.values():
        bb = Text(text, 10, font_path=sh.font_path).bounding_box()
        room = (x1 - x0) - 2 * (sh.insert_clear + sh.outline_w + sh.text_margin)
        k = min(k, room / bb.size.X, sh.text_h_max / bb.size.Y)
    return k


def _letters(sh: Shell, text: str, ty: float):
    """Letter faces scaled and centred at (0, ty), lid-frame XY."""
    t = Text(text, 10 * _text_scale(sh), font_path=sh.font_path)
    c = t.bounding_box().center()
    return Pos(-c.X, ty - c.Y) * t


def _grow(faces, d: float, n: int = 16):
    """Outward offset of glyph faces. OCC's 2D offset fails on some font
    curves; those glyphs fall back to a union of copies moved round a circle
    (a close approximation at this size)."""
    out = []
    for f in faces:
        try:
            out.append(offset(f, d, kind=Kind.ARC))
        except RuntimeError:
            g = f
            for i in range(n):
                a = 2 * math.pi * i / n
                g = g + Pos(d * math.cos(a), d * math.sin(a)) * f
            out.append(g)
    r = out[0]
    for g in out[1:]:
        r = r + g
    return r


def _outline_prism(sh: Shell, name: str, z0: float, z1: float):
    """Letters grown by the outline width, extruded from z0 to z1 (lid frame)."""
    _, _, y0, _, text = sh.windows[name]
    ty = sh.text_y if y0 > 0 else -sh.text_y
    return Pos(0, 0, z0) * extrude(_grow(_letters(sh, text, ty).faces(), sh.outline_w), z1 - z0)


def make_face(sh: Shell):
    """{red, clear}: the lid's own face layers in the letter areas (both
    windows), printed with the lid as one multi-colour object."""
    red, clear = [], []
    for name, (_, _, y0, _, text) in sh.windows.items():
        ty = sh.text_y if y0 > 0 else -sh.text_y
        r = Pos(0, 0, -sh.face_t) * extrude(_letters(sh, text, ty), sh.face_t)
        red.append(r)
        clear.append(_outline_prism(sh, name, -sh.face_t, 0.0) - r)
    out = {"red": Compound(red), "clear": Compound(clear)}
    for k, v in out.items():
        v.label = f"lid_{k}"
    return out


def make_speaker_seal(sh: Shell = SH, speaker: str = "C"):
    """TPU boot round the speaker rim: flat ring under the rim + a wall round its
    edge, inside the base's locating rim. Print flat, ring down."""
    s, spk = S, SPEAKERS[speaker]
    z0, zf = s.floor_top_z, s.speaker_face_z
    ri = spk.frame_d / 2 - sh.seal_grip
    ro = ri + sh.seal_wall
    part = _cyl(0, 0, ro, z0, zf + sh.seal_wall_h) - _cyl(0, 0, ri, z0 - 1, zf + sh.seal_wall_h + 1)
    part += _cyl(0, 0, ro, z0, zf) - _cyl(0, 0, sh.seal_r_in, z0 - 1, zf + 1)
    part.label = "speaker_seal"
    return part


def make_shelf(sh: Shell = SH, battery: str = "603450", speaker: str = "C"):
    """Clamp ring on the speaker rim + drum wall + flat battery shelf, one part.
    Screwed to the base's 3 clamp bosses through tubes open at the shelf top."""
    s, spk, b = S, SPEAKERS[speaker], BATTERIES[battery]
    z0 = _spk_rim_top(spk)
    z_mag = s.speaker_face_z + spk.depth
    zs0 = z_mag + sh.shelf_gap
    zs1 = zs0 + sh.shelf_t
    r_out = spk.frame_d / 2 + sh.shelf_rim_gap + sh.spk_rim_w
    r_id = spk.basket_top_d / 2 + sh.clamp_id_clear / 2
    px, py = sh.pb_xy
    pb_cup_r = sh.pb_pocket_d / 2 + sh.pb_cup_wall + 0.3
    pb_body_r = sh.pb_body_d / 2 + 0.6

    # clamp ring + drum
    part = _cyl(0, 0, r_out, z0, z0 + sh.clamp_t)
    part += _cyl(0, 0, r_out, z0, zs0 + 0.01) - _cyl(0, 0, r_out - sh.drum_t, z0 - 1, zs0 + 1)
    # foot ring down onto the speaker rim, inside the base's locating rim
    r_foot = spk.frame_d / 2 + sh.shelf_rim_gap - sh.foot_clear
    z_foot = z0 - sh.clamp_drop
    part += _cyl(0, 0, r_foot, z_foot, z0 + 0.01)

    # shelf: battery body + PCM with margin, plus the drum top
    x0, _, y0, y1 = batt_footprint(s, b)
    x1 = x0 + b.l + b.pcm_len
    m, lim = sh.shelf_margin, s.inner / 2 - sh.shelf_edge_clear
    sx0, sx1 = max(x0 - m, -lim), min(x1 + m, lim)
    sy0, sy1 = max(y0 - m, -lim), min(y1 + m, lim)
    part += _box(sx0, sx1, sy0, sy1, zs0, zs1) + _cyl(0, 0, r_out, zs0, zs1)

    # screw towers: a tube from the ring up to the shelf top, closed at the
    # bottom by the ring "ear" with the screw clearance hole
    for x, y in _clamp_points(sh):
        part += _cyl(x, y, sh.tower_od / 2, z0, zs1)
    for x, y in _clamp_points(sh):
        part -= _cyl(x, y, sh.tower_id / 2, z0 + sh.clamp_t, zs1 + 1)
        part -= _cyl(x, y, sh.clamp_screw_clear / 2, z0 - 1, z0 + sh.clamp_t + 1)

    # speaker basket clearance, lug/wire opening, column + power-button clearance
    part -= _cyl(0, 0, r_id, z_foot - 1, zs0)
    part -= Pos(0, 0, z_foot - 1) * Rot(0, 0, sh.spk_tab_ang) * Box(
        r_out + 5, sh.spk_tab_notch, sh.wire_win_h + sh.clamp_drop + 1,
        align=(Align.MIN, Align.CENTER, Align.MIN))
    for x, y in s.columns:
        part -= _cyl(x, y, s.col_r + 0.5, z0 - 1, zs1 + 1)
    part -= _cyl(px, py, pb_cup_r, z0 - 1, sh.pb_z[1] + 0.5)
    part -= _cyl(px, py, pb_body_r, z0 - 1, zs1 + 1)
    part.label = "speaker_shelf"
    return part


def make_foot(sh: Shell = SH, x: float = 0.0, y: float = 0.0):
    """TPU 95A foot: a boss into the base's recess, a tapered body to the table,
    and a peg pressed into the column above (print 4, contact face down)."""
    bot, rec = -S.box_h, sh.foot_recess
    rb, rt, h = sh.foot_d / 2 - sh.foot_clear, sh.foot_tip_d / 2, sh.foot_h
    foot = _cyl(0, 0, rb, bot, bot + rec - 0.05)                             # boss in the recess
    foot += Pos(0, 0, bot - h) * Cone(rt, rb, h, align=A_MIN)                # body, tapers out upward
    foot = fillet(foot.edges().group_by(Axis.Z)[0], 0.6)                      # soft bottom edge
    zp = bot + rec - 0.05
    peg = _cyl(0, 0, sh.foot_peg_d / 2, zp, zp + sh.foot_peg_len)
    peg = chamfer(peg.edges().group_by(Axis.Z)[-1], 0.5)                     # lead-in
    foot += peg
    foot = Pos(x, y, 0) * foot
    foot.label = "foot"
    return foot


def make_power_button(sh: Shell = SH):
    """Reference model of the panel-mount push button, as fitted."""
    px, py = sh.pb_xy
    zp, zc = sh.pb_z
    bot = -S.box_h
    cap = _cyl(px, py, sh.pb_cap_d / 2, bot + sh.pb_inset, zp - 0.01)
    nut = Pos(px, py, zp) * extrude(
        RegularPolygon(sh.pb_nut_af / 2 / math.cos(math.radians(30)), 6), sh.pb_nut_t)
    thread = _cyl(px, py, sh.pb_hole_d / 2 - 0.2, zp, zc)
    body = _cyl(px, py, sh.pb_body_d / 2, zc, zc + sh.pb_body_len)
    pb = cap + nut + thread + body
    pb.label = "power_button_switch"
    return pb


def make_window_test(sh: Shell = SH, skins=(0.6, 0.8, 1.0)):
    """Lid-thickness coupon with one full-size north window pocket per skin."""
    x0, x1, y0, y1, _ = sh.windows["north"]
    w, h = x1 - x0, y1 - y0
    gap = 4.0
    tot_h = len(skins) * (h + gap) + gap
    plate = _box(-w / 2 - gap, w / 2 + gap, 0, tot_h, 0, G.lid_t)   # face-down: z=0 is the outside
    for i, sk in enumerate(skins):
        yc = gap + i * (h + gap)
        plate -= _box(-w / 2, w / 2, yc, yc + h, sk, G.lid_t + 1)
        # notch count on the edge = skin index (1, 2, 3 notches)
        for k in range(i + 1):
            plate -= _box(w / 2 + gap - 1.2, w / 2 + gap + 1, yc + 1 + 2 * k, yc + 2 + 2 * k, -1, G.lid_t + 1)
    plate.label = "window_test"
    return plate


def make_screw(sh: Shell = SH):
    head = Cylinder(sh.screw_head_d / 2, sh.screw_head_h, align=A_MIN)
    head = fillet(head.edges().group_by(Axis.Z)[-1], sh.screw_head_h * 0.8)
    return head + Cylinder(2.0, sh.screw_len, align=A_MAX)


def screws(sh: Shell = SH):
    return Compound([Pos(x, y, -sh.screw_sink) * make_screw(sh) for x, y in S.columns],
                    label="m4_screws")


def shell_parts(sh: Shell = SH, battery: str = "603450", speaker: str = "C"):
    parts = {"lid": make_lid(sh), "base": make_base(sh, speaker),
             "speaker_shelf": make_shelf(sh, battery, speaker), "screws": screws(sh),
             "power_button_switch": make_power_button(sh),
             "ir_fence": make_ir_fence(sh), "base_yellow": make_base_lettering(sh),
             "speaker_seal": make_speaker_seal(sh, speaker),
             "feet": Compound([make_foot(sh, x, y) for x, y in sh.foot_pts], label="feet")}
    for i, n in enumerate(sh.hold_names):
        parts[f"pcb_tab_{n}"] = make_hold_tab(sh, i)
    for k, v in make_face(sh).items():
        parts[f"lid_{k}"] = v
    for n in sh.windows:
        parts[f"light_tube_{n}"] = make_light_tube(sh, n)
    return parts


INSERT_COLORS = {"red": "#c8202a", "clear": "#dcecf0"}
SHELL_COLORS = {"lid": "#f2c719", "base": "#202020", "speaker_shelf": "#606060",
                "screws": "#b0b0b8", "power_button_switch": "#c03030",
                "light_tube_north": "#151515", "light_tube_south": "#151515",
                "ir_fence": "#0c0c0c", "base_yellow": "#f2c719", "speaker_seal": "#3a3a46", "feet": "#151515"} | {f"pcb_tab_{n}": "#2a2a2a" for n in SH.hold_names} | {
    f"lid_{k}": c for k, c in INSERT_COLORS.items()}
INSERT_KEYS = [f"lid_{k}" for k in INSERT_COLORS]       # lid face colours (one multi-colour print)
TUBE_KEYS = ["light_tube_north", "light_tube_south"]
TAB_KEYS = [f"pcb_tab_{n}" for n in SH.hold_names]


# --- checks ------------------------------------------------------------------------
def report(sh: Shell = SH):
    s = S
    print("--- shell ---")
    print(f"outside {s.box_side:.2f} square, corner r {s.corner_r:.2f} on the screw axes "
          f"(pitch {s.screw_pitch}), lid {s.lid_h} + base {s.base_h} + {s.base_extra} = {s.box_h:.2f} "
          f"(+ rubber feet)")
    split = s.split_z
    lid_grip = s.lid_h - sh.screw_sink
    print(f"M4 x {sh.screw_len:.0f}: head sunk {sh.screw_sink} in a {sh.cbore_d} counterbore, "
          f"{lid_grip:.2f} through the lid, then {sh.screw_len - lid_grip:.2f} into the base "
          f"(insert {sh.insert_len} from z {split:.2f} to {split - sh.insert_len:.2f}, "
          f"tip at {-sh.screw_sink - sh.screw_len:.2f})")
    zp, zc = sh.pb_z
    print(f"power button: pocket {sh.pb_pocket_d} to z {zp:.2f}, panel top {zc:.2f}, "
          f"tabs end {zc + sh.pb_body_len:.2f}")
    print(f"window skin {sh.skin_t} mm; light boxes from the lid underside to z {sh.box_bottom_z:.2f} "
          f"({sh.box_gap} above the tallest top-side part)")
    print(f"USB-C slot centre z {sh.usb_z:.2f} (split line {split:.2f}); "
          f"PCB top {s.pcb_top_z:.2f}, bottom {s.pcb_bottom_z:.2f}")


def clashes(parts, sh: Shell = SH):
    pairs = [
        ("lid", "base"), ("lid", "board"), ("lid", "top_parts"), ("lid", "bottom_parts"),
        ("lid", "guide"), ("lid", "cap"), ("lid", "usb_c"), ("lid", "stop_collar"),
        ("stop_collar", "cap"), ("stop_collar", "guide"),
        ("base", "board"), ("base", "bottom_parts"), ("base", "usb_c"), ("base", "speaker"),
        ("base", "battery"), ("base", "speaker_shelf"),
        ("speaker_shelf", "speaker"), ("speaker_shelf", "battery"),
        ("speaker_shelf", "power_button_switch"), ("speaker_shelf", "bottom_parts"),
        ("speaker_shelf", "board"),
        *[(k, "lid") for k in INSERT_KEYS],
        *[(t, o) for t in TUBE_KEYS for o in ("lid", "board", "top_parts", "guide", "cap",
                                               "spring", "screw", *INSERT_KEYS)],
        *[(k, o) for k in TAB_KEYS for o in ("lid", "base", "board", "bottom_parts", "top_parts",
                                             "usb_c", "battery", "speaker_shelf", "ir_fence",
                                             "power_button_switch", "screws", *TUBE_KEYS)],
        *[("ir_fence", o) for o in ("board", "top_parts", "lid", "ir_target", "screw", "guide",
                                    "cap", "spring")],
        ("power_button_switch", "base"), ("base_yellow", "base"),
        ("speaker_seal", "base"), ("speaker_seal", "speaker_shelf"),
        ("speaker_seal", "power_button_switch"),
        ("power_button_switch", "speaker"), ("power_button_switch", "bottom_parts"),
        ("power_button_switch", "battery"),
        ("screws", "lid"), ("screws", "base"),
        ("guide", "top_parts"), ("battery", "bottom_parts"),
    ]
    bad = False
    for a, b in pairs:
        if a not in parts or b not in parts:
            continue
        pa, pb = parts[a][0], parts[b][0]
        if (a, b) == ("ir_fence", "top_parts"):
            # the centre LED isn't fitted: the fence stands in its footprint
            pb = Compound([x for x in pb.solids()
                           if math.hypot(x.center().X, x.center().Y - sh.pcb_y) > 1.0])
        if (a, b) == ("speaker_shelf", "speaker"):
            # the real rim sits clamp_drop below the modelled one (measured on the print)
            pb = Pos(0, 0, -sh.clamp_drop - 0.05) * pb
        inter = pa & pb
        v = inter.volume if inter else 0.0
        if v > 0.05:
            bad = True
            print(f"  CLASH {a}/{b}: {v:.2f} mm^3")
    print("clash check:", "problems found" if bad else "no clashes")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--battery", default="603450", choices=BATTERIES)
    ap.add_argument("--speaker", default="C", choices=SPEAKERS)
    ap.add_argument("--render", action="store_true")
    ap.add_argument("--show", action="store_true")
    ap.add_argument("--pressed", action="store_true")
    a = ap.parse_args()

    from stackup import place
    report()
    parts = place(a.battery, a.speaker, G.travel if a.pressed else 0.0, shell=True)
    clashes(parts)

    OUT.mkdir(exist_ok=True)
    for k in ("lid", "base", "base_yellow", "speaker_seal", "speaker_shelf", "ir_fence", *TAB_KEYS, *INSERT_KEYS, *TUBE_KEYS):
        export_3mf(parts[k][0], str(OUT / f"{k}.3mf"))
    # printed button parts too, so one run refreshes every 3MF (their own frame, as button_guide.py)
    export_3mf(make_guide(), str(OUT / "button_guide.3mf"))
    export_3mf(make_collar(), str(OUT / "stop_collar.3mf"))
    export_3mf(make_target(), str(OUT / "ir_target.3mf"))
    export_3mf(make_fence_jig(), str(OUT / "ir_fence_jig.3mf"))
    export_3mf(Pos(0, 0, S.box_h + SH.foot_h) * make_foot(), str(OUT / "foot.3mf"))   # print 4, face down
    export_step(Compound([p for p, _ in parts.values()], label="panic_button"),
                str(OUT / "panic_button_assembly.step"))
    print(f"exported to {OUT}")

    if a.render:
        from render import render_views
        skip = {"top_parts", "bottom_parts", "spring"}
        items = [(shape, tuple(int(c[i:i + 2], 16) / 255 for i in (1, 3, 5)))
                 for k, (shape, c) in parts.items() if k not in skip]
        render_views(items, OUT / "shell.png", title="Shell assembly")
        lid_only = [(parts[k][0], tuple(int(parts[k][1][i:i + 2], 16) / 255 for i in (1, 3, 5)))
                    for k in ("lid", *INSERT_KEYS, *TUBE_KEYS)]
        render_views(lid_only, OUT / "shell_lid.png", title="Lid with message inserts")
        base_only = [(parts[k][0], tuple(int(parts[k][1][i:i + 2], 16) / 255 for i in (1, 3, 5)))
                     for k in ("base", "speaker_shelf", "power_button_switch")]
        render_views(base_only, OUT / "shell_base.png", title="Base and speaker shelf")
    if a.show:
        from ocp_vscode import show
        try:
            show(*[p[0] for p in parts.values()], names=list(parts),
                 colors=[p[1] for p in parts.values()],
                 alphas=[0.5 if k in ("lid", "base") else 1.0 for k in parts])
        except Exception as e:  # noqa: BLE001
            print(f"Could not reach the OCP CAD Viewer ({e}). Open it in VS Code first.")


if __name__ == "__main__":
    main()
