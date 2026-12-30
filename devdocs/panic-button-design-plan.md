# Panic Button – Design Plan

A self-contained, battery-powered "panic button" (a fun prop). It looks like a standard 22 mm emergency-stop station: a yellow lid, a black base and a red mushroom button. When pressed it lights a hidden "DON'T PANIC" message, plays sounds and can trigger home automation. It has no external wiring; the only port is USB-C for charging and programming.

- **Keep:** the red mushroom operator from the existing e-stop station.
- **Replace:** the yellow lid and black base, 3D printed.
- **Electronics:** PanicButton PCB (ESP32-S3-MINI based), LiPo cell, 40 mm speaker.
- **CAD:** Python + build123d (previously used successfully), viewed with `ocp_vscode`.

---

## 1. Reference information

### 1.1 Existing e-stop station (from listing images)

| Item | Value | Notes |
|---|---|---|
| Body footprint | 72 × 72 mm (2.83"); **measured 71.77** | Square. Keep the same footprint. |
| Body height (lid + base) | 58 mm (2.29"); **measured lid 20.96 + base 36.42 = 57.38** | Split line 20.96 below the lid top. See §2.7. |
| Button protrusion above lid | 31 mm (1.22") | Mushroom head + collar. |
| Mushroom head diameter | ~40 mm (est.) | **Measure.** |
| Mounting hole | 22 mm standard (typically Ø22.3 mm) | Check for an anti-rotation key notch. |
| Cable gland | Pg13.5 / M20 on one side | Not needed. The USB-C port could go in the same position. |
| Base mounting holes | 2 × Ø4.2 mm, 59 × 39 mm pattern | Optional; could keep them for wall mounting. |
| Lid fixing | 4 × corner screws from the top face | Keep this look. |
| Front-face label recesses | Rectangular recesses above and below the button | **Natural place for the "DON'T PANIC" windows.** |

> **Important:** e-stop operators usually **latch** (push to lock, twist or pull to release). Decide whether that is wanted: "pressed until reset" could be a feature. Otherwise the latch needs to be defeated or a momentary mushroom operator bought. See the open questions.

### 1.1a Red button – measured (2026-11-15)

The removable part is **only a moulded cap and a coil spring**; there is no separate 22 mm metal operator body. So the new lid must provide the guide bore, the spring seat and a way to retain the cap.

| Item | Value | Status |
|---|---|---|
| Head diameter (over the knurl) | 40.0 | measured |
| Head thickness (knurled disc) | 5.26 | measured |
| Cap height (head top to skirt end) | 19.04 | measured |
| Skirt OD | 30.22 | measured |
| Skirt wall | 1.12 | measured (assumed from photo 11) |
| Skirt ID (derived) | 27.98 | derived |
| Hub + radial spokes inside the skirt | ~8 spokes, central hole | **count and measure:** spoke count, recess from the skirt end, hub OD, hole Ø |
| Spring wire | 1.24 | measured |
| Spring OD | 22.09 | measured |
| Head top to free spring end | 41.16 | measured |
| Spring free length (derived) | ~24.1 | depends on the spoke recess estimate (2 mm) |
| Spring turns, pressed length | ~6, ~12 | **estimate** |
| Twist arrows on the head top | cosmetic | not modelled |

Model: [Enclosure/red_button.py](../Enclosure/red_button.py). Exports go to `Enclosure/output/` (`red_button.step`, `red_cap.3mf`, `red_button.png`). Origin is on the axis at the underside of the head, +Z up.

**Original retention (measured):** a countersunk self-tapper (30.08 overall, head Ø6.64) goes up through a countersunk washer (Ø17.0 × 3.10) into the cap hub. The black tube (OD 27.54, ~1 mm wall + ridges, 13.6 mm proud of the yellow face) is clipped and glued into the yellow plate. The skirt slides **over** this tube. An inner tube (ID 19.2) starts 6.8 mm below the tube top, and the spring rests on its rim. The washer stops under a flange ~23 mm below the tube top. From these figures, the released head underside sits **23.4 mm above the lid face** (head top at 28.7).

### 1.1b Button guide (replaces the black tube) – [Enclosure/button_guide.py](../Enclosure/button_guide.py)

- **A separate printed part**, so the yellow lid can print face-down and flat. It is a 52 × 30 × 3 mm plate (long east–west, narrow north–south so the window LEDs stay uncovered) under the lid, held by 4 × M2.5 self-tappers at (±21.5, ±8.5) into 3.4 mm bosses on the lid underside, with a tube rising through the lid hole. It prints plate-down with no supports.
- **Tube:** OD 27.4 through the lid. The plate underside is the stop flange. Its screw hole is now **Ø3.4** (it was Ø6), so it guides the ST2.9 screw and stops the cap moving sideways (2026-11-17).
- **IR target (2026-11-17):** the screw hole is a **Ø2.5 pilot**, so the screw taps into the target and carries it both ways. Before, the target only followed the screw head down under gravity. The countersink is unchanged. Screw it fully into the target first (head seated), then up into the cap hub.
- **Spring socket (2026-11-17):** the spring's end has a ~2 mm radial spur, which caught the cap's inner ring in the last mm of travel. The spring now sits **3 mm lower**, at z 3.8, in a Ø22.5 × 1.3 deep socket in the solid tube, below the groove the ring travels in. A 2.2 mm radial slot (out to r 13.3) takes the spur, and a matching groove runs down the inside of the thin tip so the spur can pass. Turn the spring so the spur drops into the slot. The old inner seat tube is gone. Installed length rises from 13.8 to 16.8, so **the button is a little lighter to press**.
- **Stop collar (2026-11-17):** with the lower seat, the spring no longer goes solid before the target could reach the PCB (about 5 mm of travel). A loose black ring (`stop_collar.3mf`, Ø30 / Ø28, 5.64 tall, chamfered top), like the original's 30 mm collar, sits on the lid round the tube. The skirt lands on it at **4.0 mm travel**, which leaves the target 1.0 mm above the IR parts. The ring is trapped by the cap above, and it is separate because a Ø30 tube could not pass up through the lid hole.
- **Thin tip (fixed 2026-11-17):** the cap has a concentric **inner ring** inside the skirt. The skirt wall is 1.0 (ID 28.22), and the gap to the inner ring is 1.5, so the ring OD is about 25.2. The first guide's 1.6 mm wall could not enter that gap. Like the original, the top **8.5 mm** of the tube is now a **1.0 mm wall (OD 27.72, ID 25.72)**, centred in the gap with 0.25 clearance each side. Inside it, a separate inner tube (OD 22.4, ID 19.2) rises to the spring seat, 6.8 below the top. The cap's inner ring runs between the two. The cap clears the guide at rest, at 3.5 mm travel and at the 3.92 mm spring-solid limit. The ring's depth from the skirt end is an estimate (2.0); the 8.5 mm tip covers any value.
- **IR target:** a Ø24 × 3.1 white disc with a countersink, replacing the washer and reusing the original screw.
- **Lid frame** (z = 0 at the lid top face): plate underside at −9.4. The target underside is at **−12.5 released and −16.0 pressed** (3.5 mm travel). With a 1.5 mm gap, **the PCB top surface lands at about z = −18.3**, which is 15.3 mm below a 3 mm lid's underside. This fixes the top of the stack-up in §2.2.
- The script prints a travel budget, and a clash check runs for both the released and pressed states.
- Outputs: `button_guide.3mf`, `ir_target.3mf`, `lid_test_plate.3mf` (60 mm square with hole and bosses, for a fit test), `button_assembly.step`, and the `button_assy_*.png` previews.

**Still to measure:** the depth from the skirt end to the spring-seat face of the spokes (estimated at 11 mm), the hub boss's lowest point (−12), the spoke count, the spring turn count, and the **press travel on the original**. With the estimates, the spring goes solid at about 3.9 mm of travel.

### 1.2 PanicButton PCB (from an OBJ export of the board)

The OBJ is an EasyEDA export. **1 unit = 10 mil = 0.254 mm.** The values below come from bounding boxes of the mesh, grouped by material.

| Item | OBJ units | mm | Notes |
|---|---|---|---|
| Board outline X × Y | 225.4 × 231.2 | **57.3 × 58.7** | Hexagonal / chamfered. The drawing shows 57.5 mm across. |
| Board centre (OBJ coords) | (4019.9, −3484.6) | – | Use this as the origin when importing. |
| Board thickness (Z 0→10) | 10 | 2.54 | Looks like an export artefact. Probably 1.6 mm. **Measure.** |
| **Side A** (+Z) tallest part | +3.2 | **~0.8 mm** | Sparse: a ~12 × 1.8 mm cluster about 2 mm from the centre (probably the **IR TX/RX pair**), a small part ~13 mm towards the USB edge, and the top of the USB-C shell. |
| **Side B** (−Z) tallest part | −21.7 | **~5.5 mm** | Dense: ESP32-S3-MINI module, connectors, a ~10.5 × 10.6 mm tall part, etc. |
| USB-C receptacle | x 4002.9–4038.0 | 8.9 mm wide | **Mid-mount** in the notch at the "north" edge (max Y). Centred on the board X centre. Protrudes ~0.6 mm beyond the board edge. Spans Z −3.3 to +0.9 mm relative to the board faces. |
| ESP32-S3-MINI module | 60.6 × 80.7 | 15.4 × 20.5 mm | Side B, at the "south" edge (min Y). The **antenna overhangs the board edge by ~1.4 mm**. |
| Edge LEDs (LED14–17) | – | – | They look like **reverse-mount LEDs** on side B, shining through edge cut-outs to side A (inferred from the drawing; confirm). |

**Working assumption:** side A is the "top" (it carries the IR pair and the LED light exits), and side B faces down towards the battery. Confirm this, and confirm whether there are other LEDs (e.g. addressable LEDs) on side A.

Recommendation: ask for a **STEP export** from EasyEDA as well. It imports into build123d as real solids (`import_step`), which is far better than a mesh for fit checks. If only the OBJ is available, convert it to STL with `trimesh`, scaling by 0.254 and re-centring. Use it as a visual reference only, and model a simple solid envelope (outline + keep-out blocks) for the boolean work.

### 1.3 Speaker options (40 mm, ~5 W)

| Option | Frame Ø | Depth | Magnet Ø | Mounting |
|---|---|---|---|---|
| A (image 4) | 40 mm | 20 mm | – | Tag ears; no screw holes visible |
| B (image 5) | 40.5 ± 0.4 mm | 18 ± 0.5 mm | 22 ± 0.5 mm | Frame flange 2.7 ± 0.3 mm thick |

Neither has screw holes in the frame. Instead of screwing through the speaker, **clamp the flange**: either a printed retaining ring held by 3 self-tapping screws into bosses on the floor, or snap/twist-lock tabs. Put a thin foam or rubber gasket under the flange so the speaker seals to the floor; this matters for bass from a 40 mm driver.

Check the impedance (4 Ω vs 8 Ω) against the PanicButton amplifier. From a single 3.7 V cell, a bridged class-D amp gives roughly 1.5–3 W into 4 Ω, so "5 W" is the speaker's rating, not what it will receive.

### 1.4 LiPo battery

PKCell 1S LiPo, 500–2000 mAh. Typical sizes (confirm with the chosen part):

| Capacity | Example size (T × W × L) |
|---|---|
| 1000 mAh | ~5 × 34 × 50 mm (523450) or ~8 × 30 × 48 mm |
| 2000 mAh | ~8 × 40 × 60 mm or ~10 × 34 × 60 mm |

Requirements: a protection PCB on the cell, a JST-PH 2.0 (or whatever PanicButton needs) connector with **the correct polarity**, and a cradle with a little swell allowance (~0.5–1 mm) without sharp edges.

---

## 2. Architecture

### 2.1 Vertical stack (base up)

```
        ┌───────────── red mushroom (31 mm above lid) ─────────────┐
 ═══════╧═══ yellow lid top face (22 mm hole, label windows) ═══════╧════
        │  button operator body + plunger                           │
        │  plunger "foot" / IR target ◄── IR gap ──►                │
        │  light baffles / diffuser chambers under each window      │
  ──────┴─ PanicButton PCB, side A up (IR pair, LED exits) ──────────────┴──
           side B components (≤ 5.5 mm)
  ────── PCB supports / ledge / clips ─────────────────────────────────
           LiPo cell in cradle
  ────── foam pad (1–3 mm) ────────────────────────────────────────────
           40 mm speaker, cone facing DOWN, flange clamped to floor
 ═══════ floor with grille ═══════════════════════════════════════════
           feet (3–5 mm) so sound can escape from under the box
```

### 2.2 Height budget (fill in from measurements)

| Layer | Estimate (mm) | Status |
|---|---|---|
| Feet / sound gap | 3–5 | design choice |
| Floor | 2 | design choice |
| Speaker (incl. flange) | 18–20 | known |
| Foam | 1–3 | design choice |
| Battery | 5–10 | depends on cell |
| Battery-to-PCB clearance + side B parts | 5.5 + 1 | known (from OBJ) |
| PCB | 1.6 | measure |
| Side A parts + IR gap to plunger foot | 0.8 + 2–5 | needs testing |
| Operator body below the lid face | **?** | **measure** |
| Lid top wall | 2–3 | design choice |
| **Total (target ≈ 58 mm)** | **~41–55 + operator** | |

The operator body under the panel (contact block removed) is the big unknown. The total may only fit 58 mm if the battery sits **beside** the speaker magnet rather than above it, or with a thin cell. **Do the layout study (Stage 4) before modelling the base in detail.** Feet can also be hidden inside a recessed floor so the 58 mm look is kept.

### 2.2a First stack-up result (2026-11-15) – [Enclosure/stackup.py](../Enclosure/stackup.py)

The parts are modelled in [speaker.py](../Enclosure/speaker.py) (options A and B) and [battery.py](../Enclosure/battery.py) (sizes 523450, 603450, 803450, 103450 and 503562). The PCB is still a placeholder outline with a solid 5.5 mm keep-out underneath. In the lid frame, with the original **58 mm height**, 3 mm feet, a 2 mm floor, a 1.5 mm speaker gasket and 1.5 mm foam:

| z (mm) | |
|---|---|
| 0 | lid top |
| −9.4 | guide plate underside |
| −18.3 | PCB top surface |
| −25.4 | bottom of the PCB underside keep-out |
| −32.0 | battery bottom (on the foam on the speaker-B magnet) |
| −51.5 | speaker flange face |
| −58.0 | feet bottom |

- **The room for the battery is 6.1 mm.** A 523450 (1000 mAh, 5.2 mm) or 503562 (1200 mAh, 5.0 mm) fits within 58 mm. A 1500 mAh cell (8 mm) needs about 2.4 mm more height, and a 2000 mAh cell (10 mm) about 4.4 mm. Speaker A is 2 mm deeper than B, which takes 2 mm of that room.
- The 5.5 mm keep-out is conservative. Only a few underside parts are that tall, so the real KiCad model may free up a few mm over part of the battery.
- **Plan view:** the PCB's north edge plus the USB-C ends at 33.45 against a wall at 33.50, so the 3.5 mm offset only just works. The cell plus protection board plus plug is 65 mm long in a 67 mm cavity; the 503562 (77 mm) needs to run diagonally or have its plug bent back.
- Run `.venv/Scripts/python stackup.py --battery 803450 --speaker A --show` to try other combinations.

### 2.2b PanicButton from the KiCad STEP (2026-11-16) – [Enclosure/button_pcb.py](../Enclosure/button_pcb.py)

Source: `Enclosure/pcb_model/board.step`. The labelled components are cached in `Enclosure/.cache/board.pkl`, which rebuilds when the STEP changes. Key parts are found by their footprint names, so the positions follow the board if it is re-exported. **PCB frame:** origin at the centre of the centre LED, on the top surface, with the USB towards +Y.

- **Outline:** 57.55 mm across the east and west flats; 58.95 mm north to south, **pointed north and south** with the corners rounded off (not a regular hexagon); **1.51 mm thick**; **no mounting holes**. The west edge has a 1.8 mm notch (y 10.8–29.2 in STEP coordinates) at the FPC connector.
- **USB-C:** bottom side, at the **north point** (x ≈ 0.1), 0.61 mm proud of the edge, 3.35 mm deep.
- **ESP32-S3-MINI:** bottom side, at the south. The antenna end overhangs the south edge by about 1.25 mm.
- **Top side:** 13 × **WS2812B 5050** (1.69 mm tall). Twelve are on a **22.5 mm radius at 30° steps** from +X, with one at the centre. **IR TX** (0603 LED) at (−3.8, 0) and **IR RX** (PT19-21B) at (+3.8, 0), 0.91 mm tall. **The centre LED, not the IR pair, sets the target gap.**
- **Bottom side, tallest parts:** JST-PH battery connector 5.59 mm (north-east), 4-pin connector 4.35 mm (west edge), PicoBlade 2-pin 3.54 mm (south-west; probably the speaker, next to a QFN-16 amp, likely a MAX98357), USB-C 3.35, microSD (push-push) 2.74, two tactile buttons 2.58, ESP32 2.5. Everything else is 2 mm or less.
- **Power button:** a side-push switch on the **south-west sloping edge**, pushed outward along about −120°. In the lid frame it is at about (−13.1, −21.7). It needs an internal pusher or lever (to be decided).

Results from `stackup.py` (`--scan` searches battery positions):
- **Board position:** with the USB flush with the wall the board is **1.48 mm north** of the button axis. Clearance to the walls is 4.75 mm east, 4.70 mm west and 6.2 mm south (antenna).
- **PCB top surface at z = −19.19.** The pressed target clears the centre LED by 1.5 mm.
- **Battery:** only the 5.59 mm JST-PH limits it. Every position at least 10 mm from the antenna overlaps the JST. Choice: a **523450 at (−7, +16), north, 21.8 mm from the antenna**. This needs the speaker gasket and the foam **reduced to 1.0 mm each** to fit in 58 mm (6.22 mm room against 5.7 needed). The battery only overlaps the edge of the magnet, so **the base needs a battery shelf/cradle**. The southern positions give up to 7.3 mm of room but are only 3.6–4.9 mm from the antenna.
- **IR:** the pair is within 5.1 mm of the axis, so the 24 mm target covers it.
- **Guide plate vs LEDs (resolved 2026-11-16):** the LEDs only light the two windows north and south of the button, so the plate is now a 52 × 30 mm rectangle. The 6 window LEDs (60–120° and 240–300°) are clear: the nearest LED edge is 3.5 mm outside the plate on the north side and 0.5 mm on the south. The south side is tighter because the board sits 1.48 mm north. The 6 east/west LEDs are under the plate and are not needed. The south margin is small, but light heading for the window goes up and outward, away from the plate.
- **Windows vs LEDs:** north LEDs at y ≈ 21–24 and south LEDs at y ≈ −18 to −21. The head covers r < 20, so the LEDs are **almost symmetric** about the head, and windows both above and below the button (as on the original) are now realistic.

### 2.2c Printed shell (2026-11-16) – [Enclosure/shell.py](../Enclosure/shell.py)

Measured on the original: lid 71.77 square × 20.96 tall, base 36.42 tall, corner screws at 58.5 mm pitch. The corner radius is centred on the screw axes, so it is 71.77/2 − 58.5/2 = **6.63 mm** (the photos suggested about 6).

- **Fixing:** 4 × M4 × 32 domed cross-head screws (head Ø8), with the heads **sunk 3.5 mm into the top surface** in Ø8.6 counterbores. Each passes through a Ø4.5 hole in a lid corner column and into an **M4 heat-set insert (hole Ø5.6, 8.1 long; check against the actual inserts)** at the top of a base corner column. That gives 14.5 mm of screw below the split line: 8.1 in the insert, and the tip ends at z −35.5.
- **Guide-plate screw holes:** blind pilot holes in the lid bosses that stop 1.5 mm below the top, so nothing shows on the top surface. Use M2.5 self-tappers no longer than about 7.5 mm (3 mm plate + 4.9 mm hole).
- **Joint (2026-11-17):** a **5 mm deep, 1.6 mm thick alignment skirt** on the lid, below the split line, fits inside the base wall with 0.2 mm clearance. The bottom 1 mm is stepped in by 0.6 as a lead-in. It is notched at the corner columns and the USB-C opening (the PCB-bracket notches went with the brackets, 2026-11-29). The base is unchanged. A 1.5 mm band just above the split line joins the skirt to the lid wall (the first version left it 0.2 mm clear of the wall, as loose segments).
- **Thick lower walls (2026-11-17):** below the light wells the lid walls are 1.8 mm thicker on the inside, flush with the skirt's inner face, so the skirt no longer hangs off a ledge when printed face-down (no supports). A 45° slope at the top of the thickening (just under the wells) joins it to the plain wall. Notched at the USB-C opening. Print with ~20% infill.
- **East PCB side lip:** now solid from the lip out to the wall (was a 1.2 mm plate).
- **PCB pegs (2026-11-17):** the two round pegs on the slanted south-west and south-east board edges are Ø4 (were Ø3, held by only about 3 mm² where they overlapped the light-box wall). A 45° cone over each peg's top avoids an overhang. Each is braced by a 2.4 mm web running straight out behind it (away from the board) into the corner screw column, from 0.3 mm above the split line up to the lid's underside.
- **Feet (2026-12-02): printed in TPU 95A** (`foot.3mf`, print 4, contact face down, black). Each foot is a Ø8.3 × 0.45 boss in the base's Ø8.6 × 0.5 recess, a body tapering from Ø8.3 to a Ø7 contact face (0.6 fillet), **3 mm below the base**, and a Ø4.2 × 4 peg (0.5 lead-in chamfer) pressed into a Ø4.0 × 4.5 hole in the solid bottom of each corner column. That's 0.2 interference; add a drop of CA for good measure. The feet sit on the four screw axes (±29.25); the SW one clears the power-button pocket by 1.6 mm.
  - **Sound gap:** 3 mm (2026-12-03; first drawn at 5). The escape area round the sides (~4 × 72 × 3 ≈ 860 mm²) is still about 4× the grille's open area (~220 mm²), so the gap isn't the acoustic limit on a hard surface. More height only helps on soft surfaces such as a tablecloth; raise `foot_h` if that matters.
  - **If the base is already printed without peg holes:** drill Ø4.0 × 4.5 deep at the centre of each recess.
  - History: Ø12.7 Bumpons didn't fit the SW corner beside the button pocket; the Ø8 × 3 stick-on feet on hand were too small and clear. The body keeps the original 57.38 mm.
- **Underside message (2026-11-29):** "Happy Xmas Lucy, / love Rob 2026 xx" inlaid 0.6 deep in yellow (`base_yellow.3mf`, flush with the bottom face, the lid's yellow; load it with `base.3mf` as one two-colour object, like the lid's red/clear parts) in Berlin Sans FB Demi (7 pt, caps ~4.8 mm), in two arcs round the grille: the top line with letter tops outward, the bottom line with tops inward, so both read upright from below with north up. It stays outside the cone relief (r ≥ 21.4, floor 1.4 left over it) and 1.7 mm clear of the button pocket. A few of the font's glyph outlines are invalid faces, so each glyph is repaired (`Face.fix`) before the cut.
- **QR label (2026-11-29):** a 20.6 square, 0.4 deep recess centred on the east wall (z −50.6 to −30.0) for a 20 × 20 mm label. It leaves 2.1 mm of wall.
  - This frees 2.4 mm compared with the 58 mm envelope that included feet. **The base is 3 mm taller than the original (39.42, body 60.38)**, so there is room for drop foam. Working up from the floor: a 1 mm gasket under the speaker rim, the measured speaker (21 deep), a 0.5 mm foam pad on the magnet, the 1.6 mm speaker shelf, the battery (stuck to the shelf), then a 1.5 mm foam pad between the battery and the PCB's JST. That leaves **6.5 mm for the battery**: a 603450 (6.0) fits, with its 0.5 mm swelling allowance. The limit is still the 5.59 mm JST-PH, which every battery position overlaps.
- **Windows:** two light boxes run from the lid underside down to **0.8 mm above the LEDs**. Only six LEDs are fitted: **LED6, LED7, LED8** under "DON'T" and **LED1, LED2, LED12** under "PANIC". At LED level each of them is fully inside its box, at least 0.8 mm from a wall.
- **Light tubes (2026-11-17):** a black printed tube (`light_tube_north.3mf`, `light_tube_south.3mf`) is glued into each well to stop light leaking sideways into the yellow lid.
  - The wells are 0.95 mm wider each side than the window (south well's button side moved 0.95 mm towards the button). The tube wall is 0.95 mm: its inner face is 0.15 mm inside the window edge, under the panel's black border.
  - The tubes slide up into the wells from below, so nothing may stick out further into the opening than the skirt. The outer end of each tube is a 0.6 mm wall, 0.15 mm inside the skirt's inner face, with an air gap behind it to the case wall. The south tube has a slot (0.3 mm clearance) at each PCB peg; the tube wall there is 0.4 mm. The lid is unchanged; the first tubes reached the case wall and could not pass the skirt or pegs (2026-11-18).
  - A 0.7 mm lip at the top rises 0.6 mm into the shallow pocket and presses against the yellow ceiling at z −2.4 (it used to hold the separate word panel; still useful to locate the tube).
  - The south well has no full yellow button-side wall: beside the guide plate it would be 0.25 mm thick, and below the plate it would start in mid-air. Only a 3 mm stub at each end, joined to the side walls, holds the tube's corners below the plate; above them the guide plate stops the tube (0.6 mm gap). The tube itself is the wall there.
  - Fit: 0.15 mm clearance a side, fixed with a dab of glue. Print lip-down; the south tube's jog is a 45° overhang.
  - **North:** window x ±22.5, y 18–31, text "DON'T". The box's inner wall is moved 1 mm south of the window (interior from y 17).
  - **South:** window y −16.4 to −31, text "PANIC". Above the guide plate the inner wall stays at y −16.4. Just under the plate it **jogs north at 45° to y −14.6**, so LED2 and LED12 (which reach y −15.4) are inside the box. Previously the wall ran over them, and the board could not sit flat. The 45° jog prints without supports.
  - The four unfitted ring LEDs and the centre LED are not considered.
  - The lid top over each window is **solid yellow** down to z −2.4, except a letter-shaped light path (letters + outline) that runs from the face layers back into the well. Light shows only through the letters and outline, so the tube edges no longer show.
- **Lettering in the lid face (2026-11-18):** the separate word panels are gone. The letters are the lid's own face, printed with it as one multi-colour object, face-down. Same style as before: **Berlin Sans FB Demi** (BRLNSDB.TTF), 9 mm tall, about 37 mm wide, centred at |y| = 25.5.
  - **Face layers (0.6 mm = 3 × 0.2 mm, `face_t`):** red letters (`lid_red.3mf`) and a 0.9 mm **clear** outline (`lid_clear.3mf`), flush with the lid top. Visible all the time; the LEDs flash light through them from behind.
  - **Files:** `lid.3mf` (yellow), `lid_red.3mf`, `lid_clear.3mf`, aligned, loaded as one multi-part object. The letter counters (D, O, P…) are small yellow islands in `lid.3mf`; they sit on the face layers and fuse to them.
  - Use 2 layers (`face_t` 0.4) for more light, at the cost of a less solid red when unlit.
- **Power button:** a panel-mount mini push button in the base floor at (−20.5, −20.5), the SW corner next to the speaker. It is close to the PCB's own side-push button, and its wires are soldered across that button's pads.
  - **Pocket:** Ø13, with the red cap 1 mm inside the bottom surface. The 3 mm printed feet add more clearance, so it can't be pressed by the table.
  - **Fixing:** the front nut sits captive in a hex recess in the pocket ceiling, and the switch is screwed into it from inside, then the rear nut is tightened.
  - **Dimensions from the supplier drawing:** cap Ø5.6 × 3.5, thread about 6.7 (Ø7.0 hole), nut 9.8 A/F, 20.7 from cap top to body bottom, body 8.3 plus 6.5 tabs. Nut thickness (2) and washer (0.8) are estimates. The cap stands 6.1 below the front nut, and the tabs end 17.6 above the panel top (z −29.2).
  - The bottom-side tactile switches and the microSD slot are not needed.
- **PCB mounting (no holes in the board):**
  - **Lid fins:** four fins press on the board's top edge band, which has no top-side parts beyond the LEDs at |x| > 26.3. They sit at PCB y −15 (both sides), +8 (east, with a side lip) and +11 (west, past the notch). The old west lip at +8 was inside the notch and never touched the board.
  - **Notch key (2026-11-17):** the board's west edge has a notch, 1.8 deep (x −28.75 → −26.95) and running from PCB y −9.15 to +9.25. A lid key fills it with 0.15 clearance all round, from the lid underside to 0.8 below the board. It **locates the board north–south**, so pushing a USB-C plug in can't slide it, and also locates it west.
  - **PCB held in the base (2026-11-29).** The board is now fixed to the base, so all the cabling (speaker, battery, power switch) can be done with the lid off. This replaces the lid's antenna-end clamp (`pcb_clamp`, its lid bosses and top stops are gone) and the lid's two south-edge pegs and webs.
    - **Base bosses:** four bosses, one beside each corner of the board, at (±22, −26.8) SE/NE/NW mirror and (−25.62, −22.09) SW. They can't stand on the floor (the speaker shelf covers it at z −34.3), so each hangs off the nearest corner column on an arm with a 45° underside (prints floor-up without support).
      - Each boss has a Ø2.2 pilot right through. Boss tops are 0.15 below the board's bottom face (`hold_squeeze`), so tightening the screw pre-loads the board onto the ledge.
      - A ledge on each boss reaches 1.5 mm under the board edge (4–6 mm² each), cut clear of all bottom-side parts by 0.3.
      - **SW** sits near the corner because that's the only clear stretch of edge (the side-push button and an LED are further along). Its boss is 5.6 tall (others 7.6), and the supports keep 2.5 mm over the power switch's solder tabs and 1.5 mm round it, so the switch can still be turned in.
      - Supports keep 1.0 mm over the battery (1.5 over its swelling allowance) and 1.1 mm from the speaker shelf.
    - **Tabs:** `pcb_tab_se/sw/ne/nw.3mf`, one per corner, each fixed with an **M2.5 × 8 self-tapper** (head in a Ø5 counterbore, 1.6 mm of tab under it).
      - Each tab sits on the board's top edge band (about 8 mm², 1.8 mm in from the edge), steps down past the edge (0.1 gap, which also locates the board) and onto the boss.
      - Tops at z −17.5, 0.8 under the light tubes. Clear of all top-side parts (0.15 from LED1's corner at the SE).
      - Print top-down (flat top on the bed); the only bridges are the counterbore floors and the snorkel's channel roof.
    - **Mic snorkel (SE tab):** the MMICT5837 mic is on the board's underside at (13.7, −21.5), but it is **bottom-ported**: its sound hole is a Ø0.375 hole through the PCB that opens on the board's **top** face at (14.27, −21.14), under the south light well.
      - A 0.8 × 0.8 groove under the SE tab sits over the port, sealed by the tab pressing on the solder mask. It runs south past the board edge, drops to z −19.9, and runs to the lid's south wall.
      - **O-ring seal (2026-12-01, replaced the foam ring):** the outlet pad (5.6 square) has a face groove for an O-ring of about 4 OD × 2 ID × 0.8: Ø1.9 island (the ring's ID sits over it), Ø4.3 OD, 0.35 deep. It's a tab-only change, so the printed lid stays as it is (2026-12-02). The groove is centred 0.3 below the lid hole (z −20.2): the Ø1.2 hole still sits inside the ring's ID, and 0.55 of pad is left under the tab top. The pad face stops 0.3 short of the lid's inner wall, so the ring is squeezed to 0.65 (~20%) when the lid goes on. The lid locates to ±0.2, which gives roughly 0–45% squeeze. Fit the ring into the groove (a dab of grease holds it) before fitting the lid.
        - If the measured gap on the print differs from the model (0.3), change `snork_gap`. To squeeze harder, deepen the groove (`oring_groove_depth`).
        - **Fitted 2026-12-03:** works as modelled; no change needed.
      - **Lid change:** a Ø1.2 hole through the south wall at x 14.45, z −19.9 (just above the split line, below the light well). The lid's snorkel pocket is still the one cut for the original 4 mm pad (`lid_pad_half`, `lid_pad_gap`); the bigger pad clears it by at least 0.2.
      - The tube is about 13 mm long, so expect a resonance around 5–6 kHz. If the seal round the port leaks, add a thin foam gasket with a hole under the tab, or a ring of silicone.
    - **Lid:** clearance pockets (0.4) over the four tabs and the snorkel; the west notch key clearance goes from 0.15 to 0.35 and the east side lip gap from 0.25 to 0.45, so the lid's locators don't fight the base's. The fins still press on the top edge band when the lid is on. The printed light tubes are unchanged (the south tube's peg slots are just unused).
    - **Assembly order:** base: speaker, shelf, battery, power switch → board in, onto the four ledges → 4 tabs + screws → cabling → lid on (light tubes and lettering already in the lid).
    - **Checks:** no clashes released or pressed; mic channel clear from port to the lid hole; every part a single solid and meshes cleanly.
  - **Base brackets:** removed (2026-11-29). The two 45° brackets under the east/west edge band were slightly too short to touch the board and aren't needed with the 4-corner hold; their lid notches went too.
  - **North end:** the USB-C shell rests in its wall slot and is trapped between the lid and base halves of the slot when the case is screwed together.
  - All contacts are nominal zero-gap. Expect to adjust by ±0.2 after the first print.
- **USB-C:** a 9.6 × 3.8 slot, plus a 12.5 × 7 outside recess for the plug overmould, leaving 0.8 mm of wall at the receptacle. It is centred at z −22.37, across the split line, so it is half in the lid and half in the base.
- **Speaker (measured, option C, 30 g):** metal rim Ø40 × 3, basket Ø36 × 10, magnet/coil Ø23 × 8, 21 overall. It sits face-down in a **TPU seal** (`speaker_seal.3mf`, 2026-12-01), which replaced the 1 mm foam gasket. The solder lugs are on an 18 mm card on the side of the basket, 23 mm wide over the lugs as supplied (about 20 if bent in), and assumed at 45°.
  - **TPU seal (2026-12-01):** one TPU part (95A) that seals the rim to the floor and grips it. It has a flat 1 mm ring under the rim (r 18.3–20.9, clear of the cone relief, same thickness as the old gasket, so nothing else moves) and a 1 mm wall round the rim's edge, 0.8 mm tall above the rim face. The wall is printed 0.1 mm undersize (ID 39.8) so it grips the speaker, and it stops 0.2 under the shelf's foot ring. Print it flat, ring down, then push the speaker into it before dropping both into the locating rim.
    - **Fitted 2026-12-03:** the speaker sits well in the TPU seal with the shelf as printed; no change needed. Background: the old foam compressed and the real rim sat about 2 mm lower than modelled (`clamp_drop`). TPU hardly compresses, so if the speaker now sits higher, the shelf won't bottom on its bosses. If so, reduce `clamp_drop` (reprint the shelf) or thin the seal ring.
  - **Sideways:** a 2 mm locating rim in the floor surrounds the seal with 0.1 mm clearance (ID 42.0, was 40.6 before the seal) and stands 0.6 mm below the rim's modelled top. The shelf keeps its original size (`shelf_rim_gap` 0.3).
  - **Axially, plus the battery: one printed `speaker_shelf.3mf`**, replacing the separate clamp ring and battery tray (2026-11-17).
    - A 2 mm clamp ring (ID 37) sits on the boss tops. A foot ring (OD 40.0, ID 37, `clamp_drop` 2 mm) hangs below it, inside the base's locating rim, and presses on the speaker rim. On the first print the real rim was about 2 mm below the ring. The screw ears stay on the boss tops so the self-tappers keep their full depth (2026-11-17).
    - A 2 mm drum wall round the speaker rises to a flat 1.6 mm shelf. The shelf covers the battery body and PCM with 1 mm margin, plus the drum top, and the battery is stuck to it.
    - It is held by 3 M2.5 × 6 self-tappers into the base's floor bosses at r 25.5, at 0°, 135° and 270°. Each screw is reached down a Ø6 tube from the shelf top, so the shelf is fitted with the speaker, before the battery. The NW tube ends under the battery.
    - There is a 25 × 8 mm opening in the drum and ring for the speaker lugs (NE, 45°). The wires come out there and up past the shelf's east edge, beside the battery plug.
    - There are clearances for the corner columns and the power-button cup and switch body. Load path in a drop: battery → shelf → drum → ring → speaker rim → TPU seal → floor.
  - **Why not snap hooks:** hooks short enough to fit here (about 4 mm) would strain PLA about 9% while being fitted, so they would likely crack. Their 0.8 mm catches would also be all that held 30 g in a drop.
  - There is a Ø30 hex grille (Ø2 holes) and a 1 mm relief under the cone.
- **Battery:** default is now a **603450 (1200 mAh)**. The cell is at (−8, +6), 13.4 mm from the antenna and clear of the corner columns. It is stuck to the flat top of the speaker shelf (double-sided tape), with a 1.5 mm foam pad on top under the JST. The first drop-in tray was dropped: the legs were spindly and the magnet hole broke through the rim.
- **Print orientation:** lid face-down, base floor-down, speaker shelf shelf-down (towers and drum grow upward), guide plate-down, PCB tabs top-down, IR fence upright on its foot, fence jig top-down. The lid is one multi-colour print (yellow, red, clear), face on the bed. The base is a two-colour print (black, yellow lettering in the first 0.6 mm on the bed). None needs supports.

### 2.3 USB-C access: off-centre board vs extension

Inner cavity ≈ 72 − 2 × 2.5 mm walls ≈ **67 mm**. The board is 58.7 mm in Y.

**Option 1: offset the board (recommended).** Push the board north until the USB-C is flush with the inner wall. The offset is ≈ 33.5 − 29.35 − 0.6 ≈ **3.5–4 mm**. Thin the wall locally (≤ 1.2 mm) in a pocket around the port so a plug's overmould (~12.5 × 7 mm) can seat fully. The IR pair then sits ~4 mm off the button axis, so the plunger needs an **offset foot/flag** (a printed cap that clips onto the plunger and reaches over the IR pair). The cap also gives a consistent, matte-white reflective target at a controlled distance.

**Option 2: extension cable.** A short right-angle USB-C panel-mount extension keeps the board centred. Downsides: cable volume in a tight box, another part, and some extensions do not pass data, which would break flashing. This is the fallback if the offset causes other clashes.

The board orientation can also be rotated in 60°/90° steps if a different wall suits the port better, e.g. putting the port where the cable gland was.

### 2.4 Button sensing (IR, no switch)

- Remove the contact block. The plunger end at the bottom of the operator moves down a few mm (stroke **to be measured**) when pressed.
- The IR pair measures reflectance. The plunger foot should be **white/matte** and move from "far" (released) to "near" (pressed). Model the foot so the pressed position is ~1–2 mm above the pair.
- A **light shield** (printed black shroud) around the IR pair stops LED light and ambient light reaching the receiver.
- Use a test jig (Stage 6) to log raw IR readings against plunger position before freezing the geometry.
- **Investigation (2026-11-19): the white target can't be detected reliably.**
  - **Firmware finding:** the target and screw head moving about 6 mm (released to pressed) gives too small a change in the IR reading.
  - **Model:** a Monte-Carlo ray trace (diffuse, multi-bounce, Lambertian TX/RX). The scene is the IR pair, the two 0.8 mm resistors beside them, the board, and the Ø24 target with its screw head. The centre WS2812 is treated as **not fitted**, as only LED1/2/6/7/8/12 are.
  - **Cause:** TX and RX are 7.6 mm apart. A flat diffuse target gives the strongest reading about **3.4 mm above the IR parts**, and the reading falls off on both sides. Pressed (1.9 mm) and released (5.9 mm) sit either side of that peak, so they read within about **10%** of each other. No change of target colour or height fixes this. (If the centre LED were fitted, it would shadow every path when pressed.)
  - **Options modelled** (fraction of TX power reaching RX, released → pressed):

    | Option | Released | Pressed | Contrast |
    |---|---|---|---|
    | Current white target | 3.1e-3 | 3.4e-3 | 1.1× (brighter when pressed) |
    | White cup on the target, enclosing TX + RX | 5.0e-3 | 8.7e-3 | 1.7× brighter |
    | Black hood on the target over RX (walls to 0.3 above the PCB) | 2.7e-3 | 1.2e-4 | ~23× darker |
    | Black hood on the target over TX | 2.3e-3 | ~3e-6 | very large (the model ignores sideways emission from the 0603) |
    | **Fixed black fence on the PCB between TX and RX** (x = 0, 1.2 thick, ±10 long, top 0.3 below the pressed target face) | 2.4e-3 | ~2e-6 | **>1000× darker** (26× with a 0.5 gap) |

  - **The hoods can't be fitted as one part:** RX's inner edge is only 0.08 mm outside the screw head's radius (Ø6.64). A hood's inner wall would therefore sit in the head's path when the screw goes in, so a hood would have to be a separate clip-on piece.
  - **Recommended: the fence.**
    - It uses the empty centre-LED footprint and the screw head doesn't affect it.
    - Released: light passes over the fence to the white target and back.
    - Pressed: the target face closes the top of the fence, so the reading drops to near zero in any lighting.
    - It needs no moving parts and no change to the button. Glue it to the solder mask with black CA or silicone so no light leaks under it.
    - The model ignores light carried inside the FR4, so the real contrast will be lower, but it should still be large.
  - **Firmware:** sample TX-on minus TX-off (rejects ambient and WS2812 light). Calibrate the released level at boot. Treat "pressed" as below about 30% of it.
- **IR fence (2026-11-19), built:** `ir_fence.3mf` + `ir_fence_jig.3mf` (shell.py `make_ir_fence`, `make_fence_jig`).
  - **Fence:** 1.2 thick, 21 long (PCB y −10.5 to +10.5, centred on the IR line), with a 2.4 × 0.6 glue foot and a 45° step up to the wall. It stands on the PCB at x = 0, in the unfitted centre LED's footprint, clear of its pads.
  - **Height:** the top is at z −16.8, 2.39 above the board. That's 0.3 below the target face at full (stop collar) travel and 4.3 below it when released. Both ends stay under the Ø24 target (radius 11.88).
  - **Modelled contrast:** about 1300× darker when pressed with the 0.3 gap. A 0.5 gap gives 24×; a 0.1 gap is far larger still. The fence height is `fence_gap`.
  - **Measure first:** the height assumes the stop collar stops the target 2.69 above the board (4.0 mm travel). Measure the real pressed gap before gluing and adjust `fence_gap` if it differs.
  - **Print:** black, upright on the foot, so the gluing face is the smooth bed side.
  - **Jig:** a 14 × 7 saddle that sits on the board over the IR area. Pockets in its underside (0.1 clearance) fit over IR TX, IR RX and the two resistors beside them. A channel (0.1 clearance) holds the fence centred.
    - Put black CA or silicone on the fence foot, push the fence up into the channel and lower the jig onto the board.
    - Let the glue set, then lift the jig straight off.
    - Print the jig top-down.
  - **Checks:** no clashes with the target, screw, guide, lid, board or fitted parts, released or pressed. The fence is in the assembly STEP.

### 2.5 Hidden message windows

- Use the two label positions on the lid face, above and below the mushroom. Each has room for roughly **40–50 × 10–14 mm** of usable area (measure).
- "Hidden until lit" approaches, in order of preference:
  1. **Thin-skin multi-material:** yellow lid, with the letters printed as a 0.4–0.6 mm yellow skin backed by white/natural PETG letter inserts. The letters are invisible when off and glow when backlit. Needs a multi-material printer or a pause/filament swap.
  2. **Stencil + diffuser:** letters cut through the lid, with a translucent smoked or frosted window behind them. Simpler, but the letters stay visible.
  3. **Smoked acrylic window + printed stencil mask** behind it: the classic "black-out" sign look.
- Under each window, a **light chamber** (white inside, black outside walls) carries the light from the PCB LEDs up to the lid face. Add a diffuser sheet so the LEDs don't show as hotspots. Its walls also act as baffles between windows and shield the IR pair.
- Confirm which LEDs sit under which window (LED positions are near the chamfered edges).

### 2.6 RF and acoustic considerations

- The ESP32-S3 antenna (south edge) must not be next to the speaker magnet, metal screws or the battery. Keep metal at least 10 mm away; plastic walls are fine.
- Sound exits through the floor grille. Feet or a raised rim create the exit gap. Check the sound with the box on a table versus held in the hand.
- A sealed rear volume behind the speaker (the box interior) is good. Avoid large holes elsewhere so it doesn't act as an open baffle.

---

## 3. Behaviours (firmware, for later)

Brief list, to be planned in a separate firmware doc:

- Light "DON'T PANIC" (fade in/pulse) on press.
- Sounds: party song, submarine "dive dive dive" klaxon, alarm, random selection, mode cycling. Storage could be flash/LittleFS or SD if the PanicButton has a card slot ("CARD1" on the drawing; confirm what it is).
- Home automation: Home Assistant (MQTT or ESPHome API), or direct Hue/WLED calls. Lights off, flash, or scene change.
- Long-press, double-press or latch/twist-release could select modes.
- Power: deep sleep with periodic IR polling vs a wake source. Battery-life budget, low-battery warning, charge indication.

---

## 4. CAD approach

- **build123d** (Python), with parameters in one module so measurements only change in one place.
- Suggested layout under `Enclosure/`:
  ```
  Enclosure/
    params.py          # every measured dimension and tolerance
    refs/              # imported/reference models (PCB, speaker, operator)
    parts/             # one module per printed part
      lid.py  base.py  plunger_foot.py  light_guide.py  speaker_ring.py
    tests/             # small fit-test coupons
    assembly.py        # positions everything; section views; clash checks
    export/            # 3MF / STEP outputs
  ```
- Model **reference parts** (non-printed) first. Use them for clearance checks (`intersect` → volume > 0 means a clash) and section views.
- Fit tolerances in `params.py`, e.g. `FIT_CLEARANCE = 0.2`, `HOLE_CLEARANCE = 0.3`. Tune them with test coupons for the actual printer.
- Exports: 3MF for printing (STL dropped 2026-12-03; [mesh3mf.py](../Enclosure/mesh3mf.py) sets the mesh tolerance), plus STEP of the full assembly for review.

---

## 5. Stages

Each stage ends with something checkable: a render, a section view, or a small test print.

### Stage 0 – Measure and set up
- Measure everything in the "Information needed" list (§6). Photograph the operator with the contact block removed.
- Create the folder layout and `params.py`. Set up the `ocp_vscode` viewer.
- **Output:** `params.py` filled in; the questions in §6 answered.

### Stage 1 – Red button operator (reference model)
- Model the mushroom head, the collar above the panel, the threaded/clamp body below the panel, the anti-rotation key, the plunger and its stroke (released and pressed states).
- **Status (2026-11-15):** first version done as [Enclosure/red_button.py](../Enclosure/red_button.py), covering the cap and spring. The button turned out to be just a cap and spring, so the next step is a **guide-bore coupon** instead of a panel-hole coupon. That is a printed sleeve (ID ≈ 30.6 mm, to try 30.4/30.6/30.8) with a spring seat and a retention stem into the hub hole, to check sliding fit, travel and feel.

### Stage 2 – PanicButton PCB reference
- Import the OBJ (or a STEP if one can be had), scale ×0.254, centre and orient side A up.
- Model a simple **envelope solid**: board outline, side B keep-out (5.5 mm), USB-C body and plug keep-out, antenna keep-out, and marked positions of the IR pair and LEDs.
- Decide how the board is held: it seems to have no mounting holes (confirm). If so, use an edge ledge + clips, or clamp it between base standoffs and the light-guide frame.
- **Output:** `Enclosure/button_pcb.py`, plus an overlay render against the drawing to check it matches.

### Stage 3 – Speaker and battery references
- Model the speaker (chosen option, envelope + flange) and the chosen battery with its connector/lead exit.
- **Output:** `refs/speaker.py`, `refs/battery.py`.

### Stage 4 – Layout / stack-up study (key decision point)
- Assemble all references inside a 72 × 72 × 58 mm envelope. Choose:
  - the USB strategy (offset vs extension) and board rotation;
  - battery above the speaker vs beside it;
  - the lid/base split height;
  - whether 58 mm can be kept, or whether a slightly taller base is acceptable.
- **Output:** section views (XZ, YZ) with the height budget filled in. Record the decisions in this doc.

### Stage 5 – Base (black)
- Walls, floor with speaker grille, speaker clamp ring + bosses, battery cradle, PCB ledge/clips, USB-C port pocket with a thinned wall, 4 corner bosses for the lid screws (heat-set inserts or self-tappers), feet/sound gap, optional wall-mount holes.
- **Test prints:** a speaker-fit coupon (floor section + ring), and a USB port coupon (wall section + PCB ledge) to check the plug seats fully.
- **Output:** `parts/base.py`, `parts/speaker_ring.py`.

### Stage 6 – Plunger foot and IR test jig
- Make a clip-on foot for the plunger that reaches over the IR pair (with the offset from Stage 4), plus an IR light shroud.
- Print a quick **jig** that holds the operator above the bare PCB at the real height. Log raw IR readings for released and pressed at several gaps and foot colours.
- **Output:** `parts/plunger_foot.py` with the gap fixed from data. A small firmware sketch reading the IR sensor.

### Stage 7 – Lid (yellow)
- Top face with the 22 mm hole + key, the original styling (edge chamfers/fillets, corner screw counterbores), label-window apertures, and a lip/tongue that locates into the base. Optionally a groove for a gasket.
- **Output:** `parts/lid.py`. Test-print the full lid in draft quality to check the button fit and screw alignment with the base.

### Stage 8 – Light guides and the hidden message
- Light chambers/baffles from the PCB up to each window, a diffuser, and the stencil/insert for the "DON'T PANIC" text (multi-material if possible).
- **Test print:** a window coupon with 2–3 skin thicknesses (0.4 / 0.6 / 0.8 mm) and both text approaches, lit by the real board, to pick the best "invisible when off" result.
- **Output:** `parts/light_guide.py`, `parts/message_insert.py`.

### Stage 9 – Integration
- Full assembly clash check, cable routing (battery and speaker leads), print orientation and supports, fastener list (screw sizes/lengths, inserts), foam sizes.
- Assembly instructions, plus a photo of the first full build.
- **Output:** `assembly.py`, exported print files, BOM.

### Stage 10 – Firmware behaviours
- Separate document/plan (see §3).

---

## 6. Information needed / open questions

### Measurements (calipers)
1. Yellow lid height vs black base height, and wall thicknesses of the original station.
2. Mushroom head diameter and height. Collar diameter and height above the panel.
3. Operator body below the panel: depth with the contact block removed, maximum diameter, clamp/fixing mechanism, and the panel thickness range it accepts.
4. Plunger: end diameter and shape, rest position, **stroke**, and whether it is accessible with the contact block removed.
5. Anti-rotation key: present? Size and position.
6. Label recess sizes and positions on the original lid.
7. PanicButton: real board thickness, mounting holes (if any), exact IR pair position, and the LED positions and type.
8. The chosen speaker's actual dimensions (A vs B) and the chosen battery's actual dimensions and connector.

### Decisions
9. Keep the e-stop latching (twist to release), or make it momentary?
10. USB-C: offset board (preferred) or extension cable? Which wall should the port be on?
11. Keep the exact 58 mm height, or allow a taller base?
12. Battery: 1000 mAh vs 2000 mAh (space vs runtime).
13. Message approach: thin-skin multi-material vs stencil + diffuser vs smoked window. Does the printer support multi-material?
14. Print materials: PETG vs PLA (lid in yellow, base in black; inner light chambers in white).
15. Fixings: heat-set inserts (M3) vs self-tapping screws. Keep the decorative corner screws on the lid?

### PanicButton capabilities (please confirm)
16. Which side is "top" (assumed: side A, with the IR pair)? What do the LEDs look like: addressable RGB? How many, and where?
17. Is there an on-board audio amplifier? Its power and supported load impedance.
18. LiPo charger on board? Charge current, battery connector type and polarity.
19. What is "CARD1": a micro-SD slot (for audio files)?
20. Is a STEP export of the PCB available?

---

## 7. Decisions log

| Date | Decision | Reason |
|---|---|---|
| 2026-11-15 | Reuse the red operator; reprint the lid and base | Keep the authentic look; need room for the electronics |
| 2026-11-15 | build123d for CAD | Prior success with it |
| 2026-11-16 | Guide plate 52 × 30 rectangle | Keeps the 6 window LEDs uncovered |
| 2026-11-16 | Shell copies the measured original (71.77 sq, 20.96 + 36.42), M4 × 32 into heat-set inserts | User spec |
| 2026-11-16 | Rubber feet outside the 57.38 body; battery on a drop-in tray at (−8, +6) | Room for a 1200–1500 mAh cell; clear of the columns and antenna |
| 2026-11-16 | Windows = 0.8 mm lid skin + 3-colour insert (Berlin Sans FB Demi, red letters, white outline, black mask) | Invisible until lit; looks like the sticker |
| 2026-11-16 | Power button: panel-mount push button recessed in the base floor, wired across the PCB button | Pressed once to wake; can't be pressed by accident |
| 2026-11-16 | Default battery 603450 (1200 mAh) | User choice |
| 2026-11-17 | Button: target tapped onto the screw, Ø3.4 screw guide hole, spring dropped 3 mm into a socket with a spur slot, separate Ø30 stop collar (4.0 mm travel) | Target only moved by gravity; sideways play; spring spur caught the cap's inner ring |
| 2026-11-17 | PCB: lid key in the west notch + 2 tabs on the slanted south edges; 5 mm lid alignment skirt; light boxes moved off the fitted LEDs (south box jogs at 45°), 0.8 mm above them; yellow face over the insert's black background | Board slid under USB insertion; the old west lip missed the board; lid only aligned by screws; walls ran over LED2/LED12; black visible through the skin |
| 2026-11-17 | Guide tip thinned to 1.0 mm for the top 8.5 mm (as the original), with a separate inner spring-seat tube | Cap has an inner ring 1.5 mm inside the skirt |
| 2026-12-03 | First full assembly: base, feet, TPU speaker seal and O-ring mic tab all fit as modelled | Printed and assembled; slicer auto-repaired the small mesh defects in the lettered parts |
| 2026-12-03 | Print files exported as 3MF instead of STL, meshed at 0.01 mm / 0.2 rad | About 10× smaller (3MF shares vertices and is zipped; the STL tolerance of 0.001 mm was far finer than printable) |
| 2026-12-03 | Printed feet reduced from 5 mm to 3 mm tall | Used on hard surfaces; 3 mm still gives ~4× the grille's open area round the sides |
| 2026-12-02 | Printed TPU 95A feet, 5 mm tall, pegged into holes in the corner columns | Stick-on feet on hand were too small and clear (black looks better); a taller sound gap helps on soft surfaces |
| 2026-12-01 | TPU speaker seal (1 mm ring under the rim + 1 mm gripping wall) replaces the foam gasket; locating rim widened to ID 42; shelf unchanged | Seal and hold the speaker; one printed part instead of cut foam |
| 2026-11-29 | Base: Ø8 × 3 feet on the four screw axes (Ø12.7 Bumpons would not fit the SW corner beside the button pocket), gift message debossed in arcs on the underside, QR label recess on the east wall, PCB side brackets removed | Feet on hand; personalisation; brackets were too short to work and redundant with the corner hold |
| 2026-12-01 | Mic outlet sealed with an O-ring (~4 × 2 × 0.8) in a face groove on the snorkel pad (groove 0.3 below the hole); pad 0.3 from the lid wall; tab-only change, lid unchanged | Foam ring was fiddly and the gap was uncertain; an O-ring gives a repeatable seal. The lid was already printed |
| 2026-11-29 | PCB held in the base: 4 corner bosses on arms from the columns + screwed top tabs; SE tab carries the mic snorkel to a Ø1.2 lid hole; lid clamp, pegs and webs removed | Cabling is all in the base, so assembly was awkward with the board in the lid; mic (bottom-ported through the PCB) was sealed inside the light well |
| 2026-11-19 | IR fence glued to the PCB between TX and RX (+ gluing jig); target closes it when pressed | Flat target gave ~10% change: pressed and released sit either side of the 3.4 mm reflectance peak |
| 2026-11-19 | Screwed antenna-end PCB clamp: lid bosses + top stops over the board's south corners, one bridge clamp with 2 × M2.5 × 8; pegs end above the board bottom | Lid should hold the board by itself; the USB-C only clamps the north end once the base is on |
| 2026-11-18 | Lettering moved into the lid face: red letters + clear outline as the first 3 layers of a multi-colour lid print; background solid yellow; word panels and window test dropped | LEDs too dim through skin + panel layers, uneven light round the letters; tubes off-centre to the letters |
| 2026-11-18 | Light tubes' outer wall cut back inside the skirt, slots for the PCB pegs; lid unchanged; insertion path checked | Tubes could not be pushed past the skirt and pegs; avoid a lid reprint |
| 2026-11-17 | Lid lower walls thickened to the skirt's inner face; east PCB lip solid to the wall; cones over the pegs | Lid needed supports (skirt ledge); the lip was a thin plate |
| 2026-11-17 | PCB pegs Ø4 with webs to the corner columns; skirt joined to the lid wall | Pegs were weak; the skirt segments were not attached |
| 2026-11-17 | Black light tubes glued into widened light wells; tube lip holds the word panels | Light leaked sideways through the yellow well walls; panels were loose |
| 2026-11-17 | 2 mm foot ring under the shelf's clamp ring; ears/screw depth unchanged; button travel confirmed OK | The printed shelf didn't reach the speaker rim; lowering the whole ring would shorten the screw bite |
| 2026-11-17 | Battery tray + clamp ring replaced by one speaker shelf (clamp ring + drum + flat shelf); base unchanged | Tray legs were spindly; magnet hole broke through; flat top is easy to print and stick to |
| 2026-11-16 | Speaker C (measured, 21 deep) held by a floor locating rim + screwed clamp ring instead of snap hooks; base +3 mm (60.38 body) for 1 mm gasket and 1.5 mm battery pads | Drop strength; user accepts a taller unit |
| 2026-11-16 | Screw heads sunk 3.5 mm in counterbores; guide pilot holes blind with 1.5 mm left | User choice |
| | | |
