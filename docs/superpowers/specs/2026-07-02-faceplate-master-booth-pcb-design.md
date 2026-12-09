# Main-module faceplate — Master output bridge, Booth knob, PCB fixation holes

**Date:** 2026-07-02
**Scope:** additive layout changes to `hardware/main_module/faceplate/main_module_faceplate/main_module_faceplate.py`
**Status:** design approved, ready for implementation plan

## Goal

Add three things to the main-module faceplate, below the existing Moses band region:

1. A **Master output bridge**: one large level knob centred under Moses, flanked left/right by
   horizontal VU bars (stereo output metering).
2. A **Booth** knob in the lower-right, on the same horizontal line as the Master.
3. A parametric set of **PCB fixation holes** (M3), placed by the faceplate; the control PCB(s)
   will be routed later to match.

All coordinates use the existing script convention: millimetres, origin bottom-left, `y=0` at the
plate bottom, plate 480 × 176 × 2 mm. Everything derives from the `PARAMS` dict (single source of
truth) so the layout reflows on edit + re-run. The right-hand side of the plate is the vertical
budget in play (EQ row → Moses → new Master bridge); the left block (x < 200) is untouched.

## Constraints (established during brainstorming)

- **Plate height 176 mm is fixed** (enclosure). No vertical growth.
- **Controls must stay within the 400 mm box opening, x ∈ [40, 440].** Beyond x = 440 is the
  mounting ear (enclosure flange behind it) — no shaft clearance for a pot there. This bounds the
  Master bars, the Booth knob, and its LED.
- The Master VUs are **horizontal bars** (segment count = width, not height), which is what makes
  the whole thing fit without a heavy reflow — only Moses moves up slightly.

## 1. Master output bridge

### Knob
- New instanced cap definition **`Cap_Large`**, diameter **`master_cap_d = 22`** mm, appearance
  `Or - Poli` (same gold family as the Gain caps, but the largest cap on the plate → clear
  "this is the main level" hierarchy). Built once at local origin like the other caps.
- Centre: **`master_x ≈ 323`** (geometric centre of the Moses content span, x ∈ [210.8, 435.5]),
  **`master_y ≈ 22`**. Cap vertical extent ≈ y 11 … 33.
- Label **"Master"** below the knob (silkscreen, same label system).

### VU bars (stereo output metering)
- **Two bars per side**, stacked vertically, each a row of **20 segments**:
  - top bar = **level** (peak), bottom bar = **gain reduction**.
  - Left side = **L** channel, right side = **R** channel.
- Segment window: rotated relative to the Moses windows — **~2 mm wide (X) × ~6 mm tall (Y)**,
  **pitch 4 mm** along X. New params `master_vu_w`, `master_vu_h`, `master_vu_pitch`,
  `master_vu_count = 20`.
- Horizontal placement (with knob radius 11 + a ~4 mm gap to the innermost segment):
  - Left bars: x ∈ [231, 309] (inner end near the knob at ~308, extending outward/left).
  - Right bars: x ∈ [337, 415] (mirror). Both ≤ 440 ✓.
- Vertical placement: the two stacked bars sit at the knob's mid-height, within the cap extent —
  level bar centre y ≈ 26 (window 23–29), GR bar centre y ≈ 17 (window 14–20), ~3 mm gap. Params
  `master_vu_level_y`, `master_vu_gr_y`.
- **Fill = center-out**: silence near the knob, rising toward the outer edges. Colour grades from
  the centre outward: **green (near knob) → amber → red (outer end)**, on both the level and GR
  bars. Per-segment colour is a function of the segment's index counted **from the knob outward**:
  the outermost `master_vu_red_count` segments are red, the next `master_vu_amber_count` are amber,
  the rest (nearest the knob) green — the same red/amber/green split as Moses, just anchored at the
  outer end instead of the top.
- **Data source (meter reader, not faceplate geometry):** shm **slot 7** (master limiter) already
  carries `values[1] = peak L`, `values[2] = peak R`, `values[0] = GR dB`. The master limiter GR is
  a single (stereo-linked) value → both GR bars display the same signal (they mirror). No engine or
  shm change is required for the geometry work; wiring the LEDs to these fields is downstream
  (LED assembly / webapp), out of scope for the faceplate CAD.

### VU mockup / assembly
- Reuse the Moses approach: individual rectangular LEDs + an egg-crate light baffle, but in
  **horizontal** orientation. The faceplate itself only needs the window cutouts; the LED + baffle
  mockup is optional (gated like the existing `vu_assembly` / `build_mockups`). Baffle screw-lug
  and PCB-gap params carry over.

## 2. Booth

- New pot placement: **`booth_x ≈ 426`**, **`booth_y = master_y` (≈ 22)** — same horizontal line as
  the Master. `Cap_Medium` (Ø15, gold), right edge ≈ 433 < 440 ✓.
- **LED Ø5** at the knob's lower-right, reusing the Gain-LED offsets (`gain_led_dx = +9`,
  `gain_led_dy = -9`) → ≈ (435, 13), right edge ≈ 437 < 440 ✓, appearance red translucent dome.
- Label **"Booth"** below the knob.
- Booth left edge ≈ 418 vs the right Master bar end ≈ 415 → ~3 mm clearance ✓.

## 3. Moses reflow

- New param **`moses_y_shift ≈ +14`** mm, added to every Moses y coordinate in the `moses_bands`
  layout function (pots `m_y_rel/atk/rat/thr`, `m_makeup_y`, `m_toggle_y`, and `vu_y0`).
- Checks: Moses top after shift ≈ 135 mm (pot caps ≈ 135) < EQ cap bottom (146.5) ✓; Moses bottom
  (makeup) → ≈ 46.5 mm, clearing the Master bridge top (≈ 33) with room for the Moses "Gain" label ✓.
- Tunable during `fast_iter` layout passes; final value picked visually.

## 4. PCB fixation holes

- New params **`pcb_mount_holes`** (list of `{x, y}`) and **`pcb_mount_hole_d = 3.2`** (M3
  clearance). Cut as plain circles through the plate in the holes sketch.
- Default seed positions in the clearly-empty regions (to be finalized against the routed PCB):
  - top margin strip (y ≈ 169, above all controls, below plate top 176) at a few x,
  - the vertical corridor at x ≈ 190 (between the Returns column ~176 and EQ/Moses start ~208).
- The **mechanism** (param list + Ø + cut) is the deliverable; the exact positions are placeholders
  refined when the control PCB is routed. The faceplate imposes the pattern; the PCB matches it.

## Files touched

- `hardware/main_module/faceplate/main_module_faceplate/main_module_faceplate.py` — PARAMS additions; a
  `Cap_Large` builder (or generalise `build_cap_component`); a horizontal-VU window generator +
  optional horizontal baffle/LED mockup; extend `moses_bands` with `moses_y_shift`; a `master_bridge`
  + `booth` layout function feeding the existing holes/labels/mockups pipeline; PCB-hole cutting.
- `hardware/main_module/faceplate/README.md` — document the Master bridge, Booth, `moses_y_shift`, and PCB-hole
  params in the layout table / inventory.

## Out of scope

- Wiring the Master/Booth VU LEDs to the shm meter fields (LED driver PCB + webapp reader).
- Routing the control PCB(s) (this spec only fixes the faceplate-side hole pattern).
- Any engine/shm/meters contract change (slot 7 already exposes the needed fields).

## Open items (tune, don't block)

- Exact `master_x` centring (Moses geometric centre 323 vs midpoint of band centres 329.6).
- `moses_y_shift` magnitude (±2 mm) once labels are rendered.
- Master cap colour if a distinct-from-Gain accent is wanted later.
- Final PCB hole positions/count (await PCB).
