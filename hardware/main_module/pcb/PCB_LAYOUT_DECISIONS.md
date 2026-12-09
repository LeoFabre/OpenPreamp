# Daughter-board PCB layout — decisions (eq_block proof, 2026-07-18)

Generator: `hardware/common/kicad/tools/gen_daughter_pcb.py` (pcbnew-based). Currently
wired up for `eq_block` only; `BOARDS` dict is designed so the other 4 daughters
(input_strip, fx_returns, moses_band, vu_strip) are added as config entries later,
without changing `build_board()` itself.

## Frame → KiCad mapping (Y-flip)

Faceplate frame: millimetres, origin = plate bottom-left, **+y UP**. `pcb_zones(PARAMS)`
(in `main_module_faceplate.py`) returns each board's envelope as a global-frame bbox
`(name, x0, y0, x1, y1)`. Zone-local coordinates are `lx = gx - x0`, `ly = gy - y0`.

KiCad's PCB plane is **+y DOWN**. The board's Edge.Cuts is a rectangle with corners
`(0,0), (w,0), (w,h), (0,h)` where `w = x1-x0`, `h = y1-y0`. Every placed point is
Y-flipped: **`kx = lx`, `ky = h - ly`**.

Worked example — RV2 (the middle EQ pot, "40Hz" in `eq_row()`):
- Global (from `eq_row(PARAMS)`): `(227.30, 154.00)`.
- Zone `EQ 31-50` bbox (from `pcb_zones(PARAMS)`): `(201.80, 142.50, 252.80, 160.50)`
  → `w=51.0, h=18.0`.
- Zone-local: `lx = 227.30-201.80 = 25.50`, `ly = 154.00-142.50 = 11.50`.
- KiCad: `kx = 25.50`, `ky = 18.0 - 11.50 = 6.50`.
- Verified in the emitted board: RV2's two `MP` mounting pads sit at `(20.75, 6.5)`
  and `(30.25, 6.5)` mm — their midpoint `(25.5, 6.5)` is exactly the target above.

The connector (J1) pose comes from `connector_fit_search.solve(fp, PARAMS)['EQ 31-50']`,
which returns `(deg, cx, cy, w, h)` in the **global** frame — `cx,cy` is the centre of
its courtyard-sized fit box, not a footprint anchor. Same zone-local + Y-flip recipe
applies: global `(208.80, 145.80)` → zone-local `(7.00, 3.30)` → KiCad `(7.00, 14.70)`.
This matches the recon map's stated eq_block connector pose (angle 0°, local (7.00, 3.30)).

## Front/Back convention

Pots → **F.Cu** (faceplate-facing). Connector (J1, JST-PH 1x05) → **B.Cu** (rear),
placed via `footprint.SetLayerAndFlip(pcbnew.B_Cu)`, which mirrors the footprint about
its own anchor while keeping the anchor's board position fixed — physically correct
for a back-mounted part (verified: J1's pin 1, originally the leftmost pad, becomes the
rightmost pad post-flip, and its silkscreen reference reads mirrored, exactly as a
BOM/pick-and-place back-side part should).

**pcbnew gotcha**: `SetLayerAndFlip()` segfaults if the footprint hasn't been
`board.Add()`-ed yet. Always add to the board before flipping (and, more generally,
before any operation that touches board-level state).

## Footprint anchor ≠ physical reference point

`fp.SetPosition()` moves the footprint's *anchor* (KiCad's authored origin — usually
pad 1), which is **not** the point the faceplate's `(x,y)` actually denotes:

- **Pot** (`Potentiometer_Alps_RK09L_Single_Vertical`): pad 1 sits at the footprint's
  local `(0,0)`, but the shaft/bushing (an `F.Fab` circle, and the geometric centre of
  the two `MP` mounting pads) is offset **(7.5, 2.5) mm** from it. The faceplate's
  `(x,y)` for a pot is the shaft (panel-hole) position, not pad 1.
- **Connector** (JST-PH 1x05): pad 1 is again the anchor, offset **(4.0, 0.55) mm**
  from the courtyard's geometric centre — the point `connector_fit_search` actually
  solved for.

`gen_daughter_pcb.py`'s `place_footprint()` corrects for this generically: it applies
rotation + optional back flip *first*, then measures the offset from the anchor to
either the `F/B.Fab` circle centre (`ref_point='shaft'`, used for pots) or the
`F/B.CrtYd` bounding-box centre (`ref_point='courtyard'`, used for the connector), and
solves for the anchor position that lands the *reference feature* — not the anchor —
on the target `(kx, ky)`. Skipping this (i.e. `SetPosition(kx,ky)` directly) was tried
first and pushes the 3rd EQ pot's footprint ~6mm past the board's right edge — a real
bug, not a rounding nuance, because pad 1 has zero relation to the shaft position.

## Pot rotation: RV1 override

RK09L_Single_Vertical's courtyard (13.8 × 14.05mm) is **asymmetric** around the shaft:
8.675mm on the pin-row side, 5.125mm on the far side (its 2.5mm-pitch pin row is offset
7.5mm from the shaft). A 90° rotation from the as-authored orientation makes the
*pot-to-pot* (X) axis symmetric (±7.025mm), which comfortably clears the 19mm pitch —
this is RV2/RV3's rotation, and matches `connector_fit_search.py`'s own documented
"pots horizontal everywhere" convention (used for its simplified pad-field obstacle
model).

RV1 sits directly above J1 (both near the board's left edge). Pot pads here are
**plated through-holes** — they physically pierce the board, so an F.Cu pot and a
B.Cu connector directly below it are a real collision risk (confirmed empirically: a
first attempt with RV1 also at +90° produced 32 DRC violations — `pth_inside_courtyard`,
`hole_to_hole`, `solder_mask_bridge` — a real hole/pad conflict, *not* a benign
front/back non-issue). RV1 is rotated **-90°** instead of +90°: same X-symmetry
(clears the connector's X-span), but its *narrow* (5.125mm) lobe points down toward
J1 instead of the wide one, clearing it with ~0.3mm to spare. The cost: RV1's wide
lobe now points up, past the board's top edge by ~1mm (its 3 signal pads land at
`y = -1.0mm`, i.e. 1mm of clearance rather than -1mm — meaning the copper is over the
edge line, not off it, but closer than the 0.5mm design-rule default expects).

**Residual DRC (7 violations, all edge-clearance)**: 3× `copper_edge_clearance` (RV1
pads 1-3, 0.1mm actual vs 0.5mm rule), 2× `copper_edge_clearance` (RV1 + RV3 mounting
pads, 0.25mm actual), 2× `silk_edge_clearance` warnings (RV1 silkscreen clipped).
**No courtyard overlaps, no PTH conflicts, no malformed-board/footprint-load errors** —
the two gates the task explicitly requires are clean. These are all "too close to the
board edge for the generic 0.5mm clearance rule", not off-board/impossible-to-fabricate
placements. Follow-up options (not done here — this is a placement-only proof): relax
the project's edge-clearance rule slightly for this small board, or widen
`eq_conn_extend_down`/`cap_small_d` in the faceplate's EQ zone sizing to give RV1 a
hair more headroom now that the real RK09L footprint (not the faceplate's simplified
13mm-cap-diameter model) is in play.

## DNP note (2-band EQ builds)

`eq_block` is reused across all 5 EQ zones; the 3-pot layout (RV1/RV2/RV3) is
canonical. 2-band EQ groups (`EQ 2k-4k`, `EQ 8k-16k` — 2 pots each per
`pcb_zones()`'s `splits = [3,3,3,2,2]`) DNP the 3rd pot (RV3) when populated from this
same generator/BOM later; the footprint pad and silkscreen stay on the board (a single
reusable PCB), only the part is not stuffed.

## Nets

**Not imported.** This is a placement-only deliverable (Edge.Cuts + footprints at the
correct position/layer/rotation/reference). Run KiCad's *Update PCB from Schematic*
against `eq_block.kicad_sch` (written by `gen_daughter.py`) to wire pads to
`POT_EQ_1/2/3`, `+3V3`, `GND` nets next.

---

# All 5 daughter boards — status + items to arbitrate (2026-07-18)

Generator `gen_daughter_pcb.py` now builds all 5 reusable daughter PCBs (placement-only:
Edge.Cuts + footprints at faceplate-derived positions, correct layer/rotation/reference).
**Convention applied everywhere: pots + LEDs + toggle on F.Cu (front, faceplate side),
ribbon connector on B.Cu (back).** Coordinates derived from `main_module_faceplate.py`
(`pcb_zones()` + layout fns) and `connector_fit_search.py` — no hardcoded positions.

| board | outline (mm) | components | connector |
|---|---|---|---|
| eq_block | 51.0 × 18.0 | 3 pots (RV3 DNP on 2-band) | JST-PH 1×5, 0°, B.Cu |
| input_strip | 24.0 × 146.0 | 6 pots + gain LED D1 | IDC 2×5, 90°, B.Cu |
| fx_returns | 24.0 × 67.8 | 3 pots + status LED D1 | IDC 2×4, 0°, B.Cu |
| moses_band | 52.0 × 94.61 | 5 pots + toggle SW1 + 36 VU LEDs + 2×M2 | IDC 2×10, 90°, B.Cu |
| vu_strip | 96.0 × 31.0 | 1 pot + status LED D37 + 36 VU LEDs + 2×M2 | IDC 2×10, B.Cu |

## DRC status (all 5): zero real physical conflicts
No `pth_inside_courtyard`, `hole_to_hole`, `solder_mask_bridge`, or malformed-courtyard on
ANY board. Remaining violations are all clearance-only and documented below.

## Items to arbitrate (all stem from the faceplate/schematic using simplified footprint models)

1. **Edge-clearance** (copper/silk 0.1–0.25 mm from the board edge, rule = 0.5 mm): eq_block 7,
   moses_band 13, others 1–5. The faceplate zone bboxes were sized with a simplified 13 mm
   round-cap keepout; the real `RK09L_Single_Vertical` courtyard (13.8 × 14.05 mm, asymmetric)
   is a hair bigger, so a pot near an edge grazes it. **Manufacturable** (JLCPCB etc. accept
   ≥0.2 mm). Fix options: (a) accept + relax the project edge rule to ~0.2 mm, or (b) grow the
   affected zones a hair in `main_module_faceplate.py` (changes the physical panel).

2. **LED ↔ pot courtyard graze (~0.36 mm)** on the 3 boards with a status/gain LED next to a pot
   (input_strip D1↔RV1, fx_returns D1↔RV1, vu_strip D37↔RV1). The faceplate fixes the LED 8 mm
   from the pot shaft; RK09L (5.125 mm reach) + LED_D5.0mm (±3.235 mm) need ~8.36 mm. Not fixable
   by rotation (verified). The LED is at its faceplate-mandated position, so this is a **panel
   decision**: widen `gain_led_dx/dy` in `main_module_faceplate.py` (affects all zones using
   `gain_leds()`), or accept the 0.36 mm THT-body graze (hand-assembled, likely fine).

3. **VU LED footprint — needs a schematic fix.** `gen_daughter.py` assigns `LED_THT:LED_D5.0mm`
   to EVERY LED, but the VU matrix is on a **4 mm pitch** — a 5 mm body cannot fit. The PCBs use
   `LED_THT:LED_D1.8mm_W3.3mm_H2.4mm` for the 36 VU LEDs (D3.0mm overlaps 0.42 mm at 4 mm;
   D1.8mm clears). **Follow-up: change the VU-LED footprint default in `gen_daughter.py`** (status/
   gain LEDs stay D5.0mm — they have room). Until then the schematic and PCB disagree on the VU LED
   footprint (harmless for placement, matters for BOM / update-from-schematic).

## Per-board placement notes
- **Pot rotations to dodge the B.Cu connector's through-holes** (F.Cu pot pins are PTH, pierce the
  board): eq_block RV1 −90°; fx_returns RV2 −90° / RV3 +90°; moses_band RV5 +90°. Each verified as
  the orientation that clears a real `pth_inside_courtyard` conflict (the alternatives were worse).
- **vu_strip specifics:** VU LEDs rotated 90° (row layout vs moses's column layout — the D1.8mm
  courtyard is rectangular); connector needed a +90° `connector_angle_offset` (the IDC-2×10 native
  long axis vs `connector_fit_search`'s box model for the Master/Booth zones).
- **VU LED ref → (SEG,DIG) mapping** (D1..D36, `n = SEG*6 + DIG + 1`): level bar = DIG 0/1/2,
  gain-reduction bar = DIG 3/4/5; within a bar index i: `DIG_local = i//6`, `SEG = i%6`. Intra-bar
  direction is a **firmware-orderable assumption** — one-line flip if firmware expects the other order.
- **Silk** on the 36 VU LEDs is hidden (ref+value) on both matrix boards — at 4 mm pitch the text
  was an unreadable overlapping mass (moses_band silk_overlap 34 → 0).
- **Mounting holes:** moses_band + vu_strip carry their 2 baffle-screw M2 holes (`MountingHole_2.2mm_M2`).
- **Toggle SW1** (moses_band) uses `nexus:Toggle_NKK_MN11`, drawn for the **NKK MN11B2B1W03** (03 straight
  PC terminals, M12 B1 bushing without flange) from the NKK Series M datasheet: NKK terminals 2 (on the
  bushing axis) and 3 on a 4.7 mm pitch, 1.8 mm holes. The solder-lug MN11B2B3W01 does NOT fit: its
  flange + O-ring + body stack 12.9 mm against the 10 mm PCB-to-faceplate gap.

## Nets
All 5 are **placement-only** — no nets imported. Open each in KiCad and run
*Tools → Update PCB from Schematic* to wire the pads to the `POT_*`/`SEG_*`/`DIG_*`/`+3V3`/`GND`
nets from the matching `<board>.kicad_sch`. Ratsnest/routing is the next step.
