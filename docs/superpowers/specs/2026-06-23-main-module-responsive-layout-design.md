# Main Module — responsive layout pass

**Date:** 2026-06-23
**Status:** design (approved in brainstorming, pending written-spec review)
**Area:** `webapp/frontend` (submodule `nexus-web-ui`) — `src/components/PreampModules/MainModule/`

## Goal

Make the Main module layout ergonomic and faithful to the physical hardware layout
(left→right: 4 input columns, the 2 FX returns, the 4 Moses bands), while being usable
on tablet and phone. Hard rules:

- **Phones must never scroll horizontally.** Anywhere a row would overflow, it wraps or
  reflows instead.
- **Minimise vertical scroll**, but vertical scroll is acceptable on mobile (and expected
  in portrait, where we split into more rows).
- Mobile is assumed to be used **primarily in landscape**, but **portrait must remain
  usable** (more vertical splitting is fine there).

## Current state

`MainModuleContents.tsx` lays the module out with ad-hoc Tailwind flex utilities:

- Outer: `flex flex-col lg:flex-row` — column on small, row on `lg+`.
- Left block: `flex flex-wrap` of the 4 `InputControls` + a stacked FX-returns column
  (`FxReturnControls` ×2).
- Right block: `EqualizerContents` (13-band graphic EQ, rendered as 13 knobs) stacked
  **above** `MosesControls`.
- `MosesControls`: a horizontal row of 4 `MosesBandControls`, with vertical separators on
  `lg` and horizontal separators (stacked) below `lg`.

Problems this pass addresses:

- The breakpoint behaviour is inconsistent and per-component (e.g. `InputControls` flips
  knob direction with `flex-row-reverse lg:flex-col`; Moses swaps separator orientation),
  rather than one coherent layout map.
- `EqualizerContents` uses `overflow-x-auto` → **horizontal scroll on phones** (violates the
  hard rule).
- Moses as a single 4-wide row does not fit a tablet/phone width and has no 2×2 fallback.
- No defined tablet tier; `lg:flex-row` jumps straight from stacked to full-width row.

## Design

### Three responsive tiers

Zone order is always logical: **Inputs+FX → Moses → EQ13**. Tailwind default breakpoints
(`md`=768, `lg`=1024, `xl`=1280).

**① Desktop large (`xl`, ≥1280px) — full physical fidelity (≈ current arrangement)**

```
┌──────────────┬──────────────────────────┐
│ A  B  C  D   │  ▾ EQ 13-band (open)       │
│ knobs + FX   │──────────────────────────│
│              │  Moses: B1 | B2 | B3 | B4 │
│              │  (4-across, or 2×2 if the │
│              │   right column is narrow) │
└──────────────┴──────────────────────────┘
```

Left: the 4 input columns + the FX-returns column. Right column: EQ13 on top, Moses below.

**② Tablet / small laptop (`md`–`lg`, 768–1279px) — Moses drops below**

```
┌────────────────────────────┐
│ A  B  C  D  │  FXa / FXb     │   inputs + FX row
├────────────────────────────┤
│ Moses: B1|B2|B3|B4 (or 2×2) │   4-across when width allows, else 2×2
├────────────────────────────┤
│ ▾ EQ 13-band (open)         │   accordion, open by default
└────────────────────────────┘
```

**③ Mobile (`<md`, <768px) — stacked, never horizontal scroll**

```
┌──────────────────┐
│ A B C D  (+FX)   │  inputs wrap (flex-wrap) — 1 row landscape, 2 rows portrait
├──────────────────┤
│ Moses  B1  B2    │  2×2 grid
│        B3  B4    │
├──────────────────┤
│ ▸ EQ 13-band     │  accordion, CLOSED by default; knobs wrap to ≤2 rows when open
└──────────────────┘
```

### Layout mechanism

- **CSS Grid with `grid-template-areas`, reassigned per breakpoint**, drives the tier
  switching. The EQ13 and Moses are each **rendered once** and placed into named areas;
  no JS component-swapping, no duplicated DOM. Conceptual areas:
  - `xl`: columns `inputs fx eq` / `inputs fx moses` (inputs+fx span both rows; eq top-right,
    moses bottom-right).
  - `md–lg`: rows `inputs-fx` / `moses` / `eq`.
  - `<md`: rows `inputs` / `moses` / `eq` (single column).
- **Moses 4-vs-2×2** uses a responsive grid keyed off the **available width of its container**
  (it's full-width in tier ②, but a constrained right column in tier ①). Prefer a Tailwind 4
  **container query** (`@container`) on the Moses wrapper so it picks 4-across vs 2×2 from its
  own width, not the viewport — this is what makes "4 when possible, 2×2 otherwise" work in
  both the wide tablet row and the narrower xl right column. Fallback if container queries
  prove awkward: viewport breakpoints (`grid-cols-2 [≈900px]:grid-cols-4`). The 4↔2×2
  threshold is tuned by eye during implementation.
- The current Moses **separators** (vertical on `lg`, horizontal below) are removed; in a 2×2
  grid they're unmanageable. Replaced with grid `gap` + a subtle per-band border/background so
  bands stay visually distinct in both 4-across and 2×2.

### Per-zone behaviour

- **InputControls** — each input is a vertical column: Gain (top), High/Mid/Low EQ, FX A/FX B
  sends (bottom). Drop the `flex-row-reverse lg:flex-col` knob-direction flip; columns stay
  vertical at every tier. On mobile the 4 inputs + FX-returns column live in a `flex-wrap`
  row: one row in landscape, wrapping to 2 rows in portrait. Never overflows horizontally.
- **FxReturnControls** — unchanged internally (Gain + Low cut + High cut). It participates in
  the inputs `flex-wrap` as a fifth column on mobile/tablet; sits in the `fx` grid area on xl.
- **MosesControls** — becomes a responsive grid (4-across / 2×2) per above. Each band keeps its
  `BandLevelMeter` (already gated by `settingsStore.metersEnabled`).
- **EqualizerContents** — replace `overflow-x-auto` with **`flex-wrap`** so the 13 knobs wrap
  to at most ~2 rows on narrow widths (zero horizontal scroll). Centered on wider widths.

### EQ accordion open-state

The EQ13 is wrapped in an accordion (Radix `Accordion`, already used by `NexusModule`).
Default open-state depends on breakpoint:

- `<md` (mobile): **closed** by default.
- `≥md` (tablet, desktop): **open** by default.

Radix sets `defaultValue` at mount, so this needs a tiny piece of JS: a single
**`useMediaQuery('(min-width: 768px)')`** (from `usehooks-ts`, already a dependency) computes
the initial open value. This is the only JS in the layout; everything else is CSS/Tailwind.
User can still toggle it manually at any tier.

## Components touched

- `MainModule/MainModuleContents.tsx` — rewritten as the CSS-Grid tier layout + EQ accordion
  wrapper with the `useMediaQuery` default-open hook.
- `MainModule/MosesControls.tsx` — row → responsive grid (4 / 2×2); remove separators, add
  per-band visual separation.
- `MainModule/InputControls.tsx` — drop the knob-direction flip; ensure it's a stable vertical
  column at all tiers.
- `EqualizerModule/EqualizerContents.tsx` — `overflow-x-auto` → `flex-wrap` (≤2 rows).
- `MainModule/FxReturnControls.tsx` — likely only minor class tweaks for the grid/wrap fit.

No backend, proto, engine, or store changes. Pure frontend/layout.

## Non-goals / out of scope

- No change to which controls exist, their params, themes, sizes, or wiring.
- No change to Moses metering data path or the settings menu.
- No new modules; the 13-band EQ stays in the Main module (not relocated).
- No redesign of the knob component or the `NexusModule` card/accordion shell.

## Verification

Manual, against the device via `vite dev` (HMR) — resize the browser / use devtools device
emulation across the three tiers and both orientations:

1. **xl ≥1280**: inputs+FX left, EQ13 top-right, Moses bottom-right (4-across or 2×2 by right-
   column width). Matches current arrangement.
2. **md–lg**: inputs+FX row, Moses row (4-across when wide enough, else 2×2), EQ13 accordion
   open below.
3. **<md landscape (e.g. 740×360)**: single column; inputs in one wrapped row; Moses 2×2; EQ13
   accordion closed; **no horizontal scrollbar**.
4. **<md portrait (e.g. 390×740)**: inputs wrap to 2 rows; Moses 2×2; EQ13 closed; when opened,
   EQ knobs wrap to ≤2 rows; **no horizontal scrollbar**.
5. EQ accordion: closed by default <md, open by default ≥md; manual toggle works everywhere.
6. Build passes (`tsc -b`), no new console errors.
