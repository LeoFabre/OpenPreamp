# Larsen killer on inputs A/B + graphical notch view — design

**Date:** 2026-07-24
**Status:** implemented, pending review
**Extends:** story 2.2 (Larsen feedback killer, currently C/D only). This is a 2.x follow-up.

## Two asks

1. **Inputs A and B enable-able on the Larsen killer** (today only the mono mic channels C/D).
2. **A graphical notch view** — a graphic-EQ-style scale + graph showing the held notches, one
   **colour per input** (A/B/C/D), alongside the existing read-only table.

## Decisions (from brainstorming)

- **Stereo handling (A/B are stereo):** MONO-SUM detection, notch applied to L **and** R. One killer
  instance per input, detecting on `0.5·(L+R)` (a room mode is mono — same frequency in both channels),
  applying each notch to both channels. Half the cost of per-channel, and acoustically correct.
- **Tuning stays SHARED** across all four inputs — one Sensitivity / Max Depth / Notch Q / Auto Release.
  Only two new params (the A/B enables); no new tuning params.
- **Graph + table**, not one or the other.
- **Frozen surface (AD-4) respected:** `LARSEN_A_ENABLED` / `LARSEN_B_ENABLED` are APPENDED at the end
  of the ParamId enum — no renumbering. Meter slots 15/16 are purely additive (no `MeterShm` change).

## DSP — simpler than first sketched: `BiquadMulti` already carries a stereo path

The design sketch assumed a second biquad bank for R. It is not needed: `nxstrip::BiquadMulti` already
has `processBlockPair(inL, inR, outL, outR, frames)` — the SAME coefficients (`b0/b1/b2/a1/a2`, set once
by `setPeakBW`) applied to two channels with dedicated double pair-state (`px_/py_`), reset together by
`reset()`. So one notch object notches both L and R via the pair path; **no extra `setPeakBW`, maxUs
bound (1 recompute/block) preserved.**

`LarsenKiller` gains:
- `float sum_[kLarsenMaxBlock]` scratch (kLarsenMaxBlock = 128, mirrors `InputCore::kMaxBlock`; the
  engine caps a block there, so one call == one detector step, same as mono).
- A private `detectManage(const float* io, frames)` = the existing steps 2–4 (analyse → stepDetector →
  stepDepths → ++blockCount), extracted so both entry points share it.
- `void processStereo(float* L, float* R, frames)`:
  1. sanitise L and R (non-finite → 0, as mono does),
  2. apply each active notch to **both** channels via `n.bq.processBlockPair(L,R,L,R,frames)`,
  3. build `sum_[i] = 0.5·(L[i]+R[i])` (post-notch),
  4. `detectManage(sum_, frames)`.

`process()` (mono, C/D) is unchanged behaviourally — refactored only to call the shared `detectManage`
and a shared `sanitise` helper, so **C/D stays bit-exact**. A stereo instance never touches the mono
scalar state (`x1..y2`) and a mono instance never touches the pair state — no cross-talk.

## InputCore wiring

- `larsenA_` / `larsenB_` (two more `LarsenKiller`), `larsenAOn_` / `larsenBOn_` bools.
- Tap **post-strip on the stereo A/B buffers**, in the same `strip → larsen → …` order as C/D:
  `if (larsenAOn_) larsenA_.processStereo(aL, aR, frames);` (same for B). Off ⇒ not called ⇒ bit-exact.
- `LARSEN_A_ENABLED` / `LARSEN_B_ENABLED` cases in `setParam`; `LARSEN_CLEAR` now clears all four pools;
  `larsenDirty_` config is applied to all four (shared tuning).
- **Meter slots 15 = larsen A, 16 = larsen B**, published with the same 4+4 layout (4 freqs Hz + 4
  depths dB) as slots 13/14; claimed like C/D. `meterWriterLarsen_` grows 2→4.
- Consistent with the C/D amendment: **slots 1/2 (inputs A/B) read post-Larsen** when enabled
  (bit-exact when off).

## Params / bridge / meters

- `Params.h`: append `LARSEN_A_ENABLED`, `LARSEN_B_ENABLED` before any `kNumParams` sentinel.
- Bridge `graph_model.rs`: mirror `Killer A` / `Killer B` on the `larsen` processor (beside C/D).
- Reader `meters.ts`: `METER_SLOT_LARSEN_A = 15`, `METER_SLOT_LARSEN_B = 16`.

## Webapp

- `LarsenSettings.tsx`: four channel toggles now (Input A/B/C/D); `larsenShared.ts` gains
  `Killer A` / `Killer B` and slot-15/16 addressing.
- **New notch graph component:** log-frequency X axis + dB Y scale, reusing the Crossover tab's
  graphic-EQ visual language. Reads slots 13–16, draws each active notch as a dip at its
  frequency/depth, **one colour per input** (reuse the app's per-input A–D colours if present, else
  four distinct accessible hues). Sits above the table.
- `LarsenNotchTable.tsx`: extended from 2 (C/D) to 4 inputs (A/B/C/D), below the graph.

## Testing / verification (measured, not inferred)

- `native_larsen_killer_test`: new **stereo-apply** case — feedback injected on L only is notched on
  BOTH L and R at the same frequency; detection fires on the sum; and a guard that the mono C/D path
  is byte-for-byte unchanged.
- `bench_larsen`: add a stereo-instance measurement on the A53 → real per-stereo-input cost.
- Meter-slot test: 15/16 claimed.
- UI: render the graph + 4-input table and screenshot (structural; live data when the stack runs).

## Non-goals

- No per-channel (L/R independent) detection — mono-sum by decision.
- No per-input tuning — shared by decision.
- No new `MeterShm` contract version — slots 15/16 are additive.
## Implementation notes (2026-07-24)

- `LarsenKiller::processStereo()` is implemented via `BiquadMulti::processBlockPair`, preserving the
  one-coefficient-recompute-per-block bound.
- `InputCore` now owns A/B Larsen instances, enable flags, shared config application, clear-all, and
  slots 15/16 publishing.
- `graph_model.rs` exposes `Killer A` / `Killer B` at Larsen param positions 7/8, keeping the original
  C/D/tuning/Clear positions stable.
- Frontend adds the A/B toggles, meter constants 15/16, a shared Larsen meter reader, a four-input
  notch graph, and a four-input table.
- Fresh verification: `build-tests.sh run-all` under qemu-aarch64 -> All tests passed;
  `cargo test graph_model` -> 72 passed; `npm run build` -> passed.
