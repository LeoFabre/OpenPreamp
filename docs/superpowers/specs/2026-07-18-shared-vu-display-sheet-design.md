# Shared VU-display sheet (hierarchical, referenced across projects)

**Date:** 2026-07-18
**Status:** Approved (design)
**Scope:** `hardware/main_module/pcb/` — `moses_band`, `vu_strip`, and `gen_daughter.py`

## Problem

`moses_band` and `vu_strip` each embed a 6×6 VU LED matrix (36 LEDs) generated
**inline** by `gen_daughter.py` (`vu_matrix` loop). The matrix is duplicated in
both boards: same 36 LEDs, same SEG/DIG multiplex wiring, emitted twice. There is
no single source of truth, and the matrix clutters the parent schematic.

Goal: factor the VU display into **one reusable hierarchical sheet** that both
boards reference, so the VU wiring lives in exactly one file.

## Electrical background

- The VU display is **36 LEDs** wired as a **6×6 multiplex**: rows = `SEG_A..F`
  (6 segment lines, **anodes**), columns = `DIG_0..5` (6 digit commons,
  **cathodes**). Driven by the mother's MAX7219 (scan-limit 6, duty 1/6).
- Constant current is set by the MAX7219's external RSET (on the mother) —
  **no per-LED resistor and no local power rail** on the daughter. Each LED is
  simply anode→`SEG_r`, cathode→`DIG_c`.
- Physically the display is **2 bars of 18 LEDs** (stereo). 2 × 18 = 36.
- The 12 lines (`SEG_A..F` + `DIG_0..5`) are exactly ribbon pins **1–12** of the
  board's IDC 2×10 connector (J1), per the mother lane plan
  (`ctrl_motherboard/README.md`).

## Decision

**One shared hierarchical sheet `vu_display.kicad_sch` holding the full 36-LED VU
(both bars), instantiated ×1 per board, referenced by relative path.**

Rejected alternatives:
- *1-bar sheet (18 LEDs) ×2*: makes the bar a first-class block but needs
  per-instance DIG remapping and cross-instance annotation for marginal benefit.
- *Nested vu_bar-in-vu_display*: deepest hierarchy, most bookkeeping, no real gain.
- *Copy the sheet file into each project*: forces the generator to keep two copies
  in sync; unnecessary because (see below) relative references work cleanly here.

## Architecture

### 1. Sub-sheet `vu_display.kicad_sch`

- **36 LEDs** (`D1..D36`, value `VU`), no resistors, no `+3V3`/`GND`.
- Laid out as the **6×6 grid** (rows = `SEG_A..F` anodes, cols = `DIG_0..5`
  cathodes) — the clearest electrical view of the multiplex. Each LED:
  anode → hierarchical label `SEG_<row>`, cathode → hierarchical label `DIG_<col>`.
- **12 hierarchical labels** = the sheet's pins: `SEG_A..F`, `DIG_0..5`.
- A **text note** documents the physical bar grouping:
  **bar A = `DIG_0/1/2`, bar B = `DIG_3/4/5`** (each bar = 3 digits × 6 segments =
  18 LEDs). The bar↔level mapping is a firmware convention; the schematic only
  needs 36 unique `(SEG, DIG)` pairs, which the grid provides.
- No `.kicad_pro` of its own — it is a sub-sheet, edited via a parent project.

### 2. Parent sheets (`moses_band`, `vu_strip`)

- The inline 36-LED loop is **removed**.
- Replaced by **one sheet symbol** `[vu_display]` exposing 12 sheet pins, each
  labelled with its net (`SEG_A..F`, `DIG_0..5`).
- Those nets reach connector J1 pins 1–12 **by name**, exactly as today (the
  connector stubs already carry `SEG_*`/`DIG_*` labels).
- Everything else is unchanged: pots, `moses_band` KILL toggle (SW1),
  `vu_strip` status LED (D37) stay in the parent.

### 3. Sharing mechanism (relative reference, no copy)

- `vu_display.kicad_sch` lives at **`hardware/main_module/pcb/_shared/vu_display.kicad_sch`**
  (sibling of the boards → clean relative path).
- Each parent references it via `../_shared/vu_display.kicad_sch` in the sheet
  symbol's `Sheetfile` property. **No copies.**
- This is KiCad's native cross-project sheet reuse: per-project instance data
  (annotation of `D1..D36`, page number) is stored **per project** inside the
  shared file — `(instances (project "moses_band" …) (project "vu_strip" …))`.
  Valid because this is a **monorepo** (the relative path is always resolvable)
  and fabrication consumes **gerbers**, not the schematic tree — so the
  "self-contained project" concern does not apply to a shared sub-sheet.

### 4. Generator (`gen_daughter.py`)

- Emit the canonical `_shared/vu_display.kicad_sch` **once** (fixed content:
  36 LEDs + 12 hier labels + bar note). Independent of which board is generated.
- For matrix boards, replace the `vu_matrix` inline loop with emission of the
  **sheet symbol + 12 sheet pins + net labels** and the hierarchical instance
  bookkeeping (sheet UUID, parent `sheet_instances` path, per-symbol instance
  paths for `D1..D36`).
- Non-matrix boards (`input_strip`, `fx_returns`, `eq_block`) are untouched.

## LED → multiplex mapping

| Bar   | Digits used | Segments | LEDs |
|-------|-------------|----------|------|
| Bar A | `DIG_0,1,2` | `SEG_A..F` | 18 |
| Bar B | `DIG_3,4,5` | `SEG_A..F` | 18 |

The grid instantiates all 36 `(SEG_r, DIG_c)` combinations; the table above is the
documented physical split. Level→LED ordering within a bar is firmware-defined.

## Validation / gate

1. `kicad-cli sch erc` clean on **both** full projects (parent + sub-sheet
   hierarchy). Residual `endpoint_off_grid` (LED pin geometry) and, if any,
   `power_pin_not_driven` are pre-existing/benign as on the other daughters.
2. **Open each project in KiCad** and confirm no annotation error and that
   `D1..D36` resolve per project (the instance-path risk below).
3. PDF render of the sub-sheet and each parent — no overlaps, matrix readable,
   connector still wired to `SEG_*`/`DIG_*`.
4. Netlist membership: the 12 VU nets on J1 pins 1–12 unchanged vs. the current
   inline version (no PCB exists yet, but keep the net contract stable).

## Risks

- **Hierarchical instance bookkeeping in raw s-expr**: sheet UUID,
  `sheet_instances`, and per-symbol instance paths must be well-formed or KiCad
  re-annotates on open. Low severity here (×1 instance per project) but the
  KiCad-open gate (step 2) is mandatory, not optional.
- **First open per project** may prompt KiCad to write the project-scoped instance
  block into the shared file; commit that result so the file is stable.

## Out of scope

- No PCB layout for the daughters (still pending; unaffected).
- No change to the mother, the MAX7219 chain, or the ribbon lane plan.
- No firmware / level-mapping work.
