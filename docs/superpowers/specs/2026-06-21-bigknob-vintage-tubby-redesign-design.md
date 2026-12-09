# BigKnob redesign — Vintage HP (King Tubby) + Combo LP/HP

**Date:** 2026-06-21
**Status:** Design — pending user review
**Scope:** Native engine DSP (`native-preamp/dsp/BigKnobDsp.hpp`), engine params
(`Params.h`, `InputCore.h`), bridge graph model (`graph_model.rs`), webapp module
(`BigKnobContents.tsx`) + input-punch controls, host DSP tests. **Single instance**:
the `bigknob` input-punch filter only — the `fx_bigknob` FX-master filter is **dropped
entirely** (see §2.1).

## 1. Intent

The BigKnob today is a clean, sweepable HP/LP (SVF TPT 2-pole + 1-pole = 18 dB/oct)
with a Vintage/Clean resonance-model toggle. We replace the control surface and the
Vintage behaviour with two distinct, musically-meaningful modes:

- **Vintage HP** — emulates King Tubby's passive HP filter: stepped cutoffs (forced),
  an attenuated **plateau** instead of a true cut, a strong **resonant peak** at the
  cutoff (up to ~+32 dB), an inductor-saturation **Color**, and a characteristic deep
  **notch** that appears only at the top step.
- **Combo LP/HP** — a DJ-mixer-style single-knob combo filter: one sweep knob goes
  full **LP** (0–50 %) → neutral (centre dead-zone) → full **HP** (50–100 %), free
  (un-stepped), clean Q, with **Color repurposed as a drive**.

The real Tubby unit is **HP only** — there is no Vintage LP. The clean LP capability
lives entirely in Combo mode.

## 2. Control surface change

Drop two controls; repurpose one. Final panel = **4 controls**:

| Control | Vintage HP | Combo LP/HP |
|---|---|---|
| **Frequency** | 10 forced steps (70…7500 Hz) | LP◄►HP sweep (free), centre dead-zone |
| **Resonance** | peak height, `Q = 0.5·160^reso` (→ +32 dB @ 100 % at the output) | normal Q, `Q = 0.5·16^reso` (→ ~+18 dB) |
| **Color** | inductor saturation, `drive = 1 + reso` (coupled to peak) | straight drive, `drive` = amount only |
| **Filter Mode** | — selects Vintage HP — | — selects Combo LP/HP — |
| **Out Gain** | ±12 dB | ±12 dB |

**Removed (user-facing):** `Mode` (HP/LP) and `Free/Step` switches. In Vintage, HP and
step are forced; in Combo, HP/LP and the cutoff are both derived from the single sweep
knob and the sweep is always free.

The `Reso Mode` switch (`Vintage`/`Clean`) is renamed **`Filter Mode`** with choices
**`Vintage HP`** (the unengaged/`0` state) / **`Combo LP/HP`** (engaged/`1`). It remains
a 2-choice toggle, so the existing `DualSwitch` component is reused unchanged.

The **Frequency** knob caption is mode-dependent in the UI: `Frequency` (Vintage) vs
`LP ◄ Sweep ► HP` (Combo).

> Naming note: the user refers to the Resonance knob as the "impédance" knob. We keep
> the label **Resonance** to avoid colliding with the dropped Impedance/Clean concept;
> flag at review if a rename to "Impédance" is wanted.

## 2.1 Single instance & routing — FX-master filter dropped

Today there are **two** `BigKnobDsp` instances at different graph points
(`InputCore.h:1102-1200`):
- `bigknob` — **input punch**, on the mono slot-8 punch bus (gated per input by
  `gain_8`), filtered → summed into the Moses dry bus, **pre-Moses**.
- `fx_bigknob` — **FX master**, on the stereo sum of the echo+grain+verb+fxA+fxB
  returns → master, in parallel.

**The FX-master filter is removed.** There is now **one** BigKnob instance — the input
punch filter — and **one** shared knob-set. Decision (confirmed): global filtering of
the FX nappe is not useful (YAGNI); the echo+grain+verb+fxA+fxB returns now sum to the
master **unfiltered** (`InputCore.h:1192-1197` becomes a plain pass-through sum).

The old **"FX master filter" switch** (a gRPC `SetProcessorBypassState` on `fx_bigknob`)
is **repurposed as a "Punch All" toggle**: a webapp macro that flips all four input
punch switches at once (`gain_8` ↔ `gain_5` on `sends_a..d`). No new engine param, no
routing mux, no exclusive-routing logic — the single filter only ever processes the
union of punched inputs. When no input is punched the filter bus is silent and the knobs
are inert (the existing behaviour).

## 3. Vintage HP — target response (from measurement)

Mode HP, resonance knob at max. Magnitude relative to passband (0 dB above cutoff).

### 3.1 Plateau floor (pre-cutoff attenuation) per step — **non-monotonic**

| Step (Hz) | 70 | 100 | 150 | 250 | 500 | 1k | 2k | 3k | 5k | 7.5k |
|---|---|---|---|---|---|---|---|---|---|---|
| Floor (dB) | −10.5 | −10.5 | −10.5 | −10.5 | −10.5 | −9.5 | −8 | −5 | −11 | −18 |

Attenuation is **shallowest (~−5 dB) at 3 kHz** and deepens at both ends. This is a
data table, not a formula — the valley at 3 kHz makes a closed-form fit unreliable.

> **Implementation note (accepted deviation, 2026-06-21):** the leak-mix topology (§4)
> is not a phase-clean shelf — below the corner the 2-pole HP is ~180° out of phase with
> the dry path and partially cancels it, scooping ~5–10 dB in the transition region. The
> shipped `kVintageStep.floorDb` values are therefore **calibrated to the sine-probe
> measurement frequencies** (they reproduce the table above at those points), not the
> asymptotic DC plateau, so the response **between** points scoops rather than sitting
> flat. Accepted for now (tests green); **flagged for on-device A/B (Task 12)** — revisit
> with a true high-shelf + resonant-peak topology only if the scoop is audible.

### 3.2 Resonant peak

- Sits at the **cutoff (corner) frequency** for every step.
- Height driven by the **Resonance knob**, uniform across steps:
  - 0 % → flat (no peak)
  - 50 % → **+13–15 dB**
  - 100 % → **+32 dB** (near self-oscillation — the Tubby "scream")
- Mapping (shipped): `Q = 0.5·160^reso`. The bare-SVF peak is `≈20·log10(Q)`, but the
  leak-mix (§4) dilutes it ~5–6 dB, so the base was raised from 80 to **160** to land the
  **output** peak at +32 dB @ reso=1.0 (`Q≈80` bare). At reso=0.5, `Q≈6.3` → ~+13–15 dB
  at the output. (Combo keeps the un-diluted `0.5·16^reso`.)

### 3.3 Notch — **top step (7.5k) only**

At the 7.5k step: floor −18 dB, a **dip to −30 dB at ~3 kHz**, then rising to the
+13 dB peak at ~7 kHz. No notch at any other step (5k and below = plateau → peak only).

Modelled as a notch biquad at ~3 kHz whose depth comes from a per-step table
(0 dB everywhere except 7.5k, where it carves ~12 dB below the −18 floor).

## 4. Vintage HP — DSP architecture (Approach A)

Resonant **high-shelf** (not a high-pass), built from the existing blocks plus a leak
mix and one notch:

1. **Resonant corner** — reuse the SVF (`Svf.hpp`) in HP at the (quantized) step
   frequency, with `Q = 0.5·160^reso` (base raised from 80 to offset leak-mix dilution).
   This produces the peak at the corner.
2. **Plateau (leak mix)** — `out = leak·in + (1 − leak)·hp`, with
   `leak = 10^(floor_dB / 20)` from the §3.1 table. At DC → `leak·in` (the plateau);
   well above corner → `in` (0 dB passband). The SVF's resonance survives the mix as
   the peak.
3. **Notch** — a notch biquad at ~3 kHz in series, depth from a per-step table (0 except
   at 7.5k). Add a `NotchCoeffs`/`NotchState` to `Svf.hpp` (or a small RBJ notch biquad),
   bypassed (bit-exact) when depth == 0 so only the 7.5k step pays for it.
4. **Color** — unchanged stage (`Color.hpp`), `drive = 1 + reso` (already implemented).
5. **Out Gain** — unchanged (`±12 dB`).

Per-step data lives in a `kVintageStep[kNumSteps]` table:
`{ float floorDb; float notchDepthDb; }` (10 entries; `notchFreqHz` constant ~3 kHz).
`leak` and notch coeffs are recomputed only on step change (kept off the hot path,
mirroring the existing `recomputeTargets()` pattern).

The third (1-pole) pole that currently makes 18 dB/oct is **not needed** for Vintage
(the response is now a shelf — the SVF HP 2-pole carries the resonant corner, the leak
sets the floor) **nor for Combo** (§5 uses the 2-pole at 12 dB/oct to match the DJM). So
the 1-pole path (`opHp_`/`opLp_`/`OnePoleCoeffs`) and the HP↔LP 3rd-pole crossfade can be
**removed entirely** from `BigKnobDsp`, simplifying the per-sample loop and the NEON path.

**Headroom:** the +32 dB peak is intentional and can clip downstream. No automatic gain
compensation — the musician manages level with **Out Gain**, and Color's soft-clip
naturally tames extreme peaks. Add a finite-guard/clamp only as a safety net (the
existing `healStates()` covers NaN/Inf).

**NEON / RT:** keep the stereo 2-lane structure and the settle-skip / bit-exact-bypass
discipline. The notch (when active) and the leak mix add a few ops per sample only on
the 7.5k step / when Vintage is engaged. Bench on-device per
`device-underrun-soak-harness` before shipping.

## 5. Combo LP/HP — DSP architecture (mostly reuse)

Essentially today's clean filter behind a single sweep knob:

Ranges match the **real Pioneer DJM channel filter**. Pioneer does not publish exact
cutoff specs; the de-facto reference is Xfer's **DJMFilter** (an explicit DJM-900
emulation). Community/measured figures from it, adopted here:

- **Single sweep** from the Frequency knob value `s ∈ [0,1]`, **logarithmic** law,
  flat at centre:
  - `s ∈ [0, 0.5 − d)` → **LP**, cutoff swept high→low as `s` decreases: ~10 kHz at the
    dead-zone edge down to **~80 Hz** at `s=0` (fully left).
  - `s ∈ [0.5 − d, 0.5 + d]` → **dead-zone**: flat / effectively bypassed (`d` ≈ 0.02,
    i.e. ~48–52 %).
  - `s ∈ (0.5 + d, 1]` → **HP**, cutoff swept low→high as `s` increases: ~80 Hz at the
    dead-zone edge up to **~5 kHz** at `s=1` (fully right).
- **Slope:** the DJM filter is ~**12 dB/oct resonant** (2-pole), not 18. Use the SVF
  2-pole HP/LP directly and **skip the 1-pole** for Combo — closer to the DJM and
  simpler (the 1-pole is then unused by both modes; remove it once Vintage no longer
  needs it either).
- **Resonance:** clean Q, `Q = 0.5·16^reso` (current map; tamer than Vintage).
- **Color:** straight drive — same stage, `drive` = amount only (no `1+reso` coupling).
  The real DJM filter has a resonance + drive character, so this is faithful.
- **No plateau, no notch** — Combo is the transparent filter.

> Adopted from the DJMFilter reference: LP floor **~80 Hz**, HP ceiling **~5 kHz**, log
> law, centre dead-zone ~48–52 %, **12 dB/oct** resonant. Confirm at review whether to
> match a specific DJM model (e.g. 900NXS2 vs V10) if exact figures differ.

## 6. Parameter / plumbing changes

### 6.1 Engine — `Params.h` / `InputCore.h`
- **Drop the `fx_bigknob` instance**: remove `fxBigknob_` (field, `init()`, the
  `process()`/bypass block at `InputCore.h:1188-1197`) — the FX returns sum to master
  unfiltered. Remove `FX_BIGKNOB_BYPASS` and the `fxBigknobBypass_` state.
- **`FX_BIGKNOB_*` params** (`MODE/FREQ/QUANTIZE/RESO/RESO_MODE/COLOR/GAIN`): the instance
  is gone, so they are dead. **Keep the enum slots reserved/ignored** (do not renumber)
  to avoid shifting every later `ParamId` and forcing a lockstep change of the bridge
  `E::` mirror (see `native-preamp-kdefaultnorm-positional`); mark them deprecated and
  stop handling them. (Optional later cleanup: remove them + the bridge mirror together,
  verified via `GetFullState` per `w5-getfullstate-batch-rpc`.)
- Repurpose `BIGKNOB_RESO_MODE` → **filter-mode selector** (`0 = Vintage HP`,
  `1 = Combo LP/HP`). Update the `InputCore.h` mapping (`bkParams_.impedance` etc.) to
  set the mode and derive `lp`/`step`/sweep internally.
- `BIGKNOB_MODE` and `BIGKNOB_QUANTIZE` become **reserved/ignored** (same enum-stability
  reasoning): the engine forces `step=true` in Vintage and derives HP/LP + cutoff from
  the sweep in Combo. Add `defaultNorm()` cases as needed (the `-Wswitch` guard).
- Extend `BigKnobParams` with `enum class FilterMode { VintageHP, ComboLPHP }` and a
  `float sweep` (Combo); drop reliance on `lp`/`step` as user params.

### 6.2 Bridge — `graph_model.rs`
- On the `bigknob` proc: **remove** the `"Mode"` (`p_dk(0,…)`) and `"Free/Step"`
  (`p_dk(2,…)`) rows; **rename** `"Reso Mode"` → `"Filter Mode"` (still
  `DomainKind::Bool`, engine_id unchanged: `BIGKNOB_RESO_MODE`); keep `Frequency`,
  `Resonance`, `Color`, `Out Gain`. Re-index `localId`s as needed (engine_id is explicit
  per row, so mapping stays correct).
- **Remove the `fx_bigknob` processor** (`graph_model.rs:725-733`) and drop it from the
  `fxmaster` track wiring (`:810`) — the track may collapse if `fx_bigknob` was its only
  processor. Remove the `fx_bigknob_*` model unit tests (e.g. `fx_bigknob_out_gain_engine_id`).
- The **"Punch All"** macro needs no bridge change: it drives the existing per-input
  `sends_<x>.gain_8`/`gain_5` addresses the input-punch switches already use.
- Update remaining model unit tests.

### 6.3 Webapp — `BigKnobContents.tsx`
- Remove the `Mode` (HP/LP) and `Sweep` (Free/Step) `DualSwitch`es.
- Rename the `Reso Mode` switch → **Filter Mode**: `label='Vintage HP'`,
  `labelEngaged='Combo LP/HP'`, `parameterName='Filter Mode'`.
- Make the `Frequency` `DualKnob` caption mode-dependent (`Frequency` vs
  `LP ◄ Sweep ► HP`) by reading the current Filter Mode value.
- Check for any other references to the `Mode` / `Free/Step` / `Reso Mode` addresses
  (e.g. `ModuleInputs`, presets) and migrate them.
- **Replace the old "FX master filter" switch** (which called `SetProcessorBypassState`
  on `fx_bigknob`) with a **"Punch All"** toggle: on → set all four inputs'
  `sends_<x>.gain_8` (punch) and clear `gain_5` (dry); off → restore the per-input punch
  state. Lives with the input-punch switches (`ModuleInputs`), not in the BigKnob module.
- **Redeploy the SPA** (`./deploy-webapp.sh`) — bridge-only deploy serves a stale bundle
  (`spa-redeploy-after-frontend-changes`).

### 6.4 DPF reference plugin (`plugins/bigknob-dpf/`)
Reference-only (sushi is out of the stack). Updating it for A/B parity is **optional**;
the native engine is the source of truth. If updated, mirror `BigKnobDsp.hpp` and
`ParamInfo.h`.

## 7. Testing

Host-side DSP regression + perf (per `dsp-optim-test-pipeline`), extended for Vintage:

- **Magnitude-response test** (sine-sweep or FFT probe) asserting, per step, the §3.1
  floor (±~1 dB), the §3.2 peak height at `reso = {0, 0.5, 1.0}`, and the §3.3 notch at
  the 7.5k step (and its **absence** at 5k and below).
- **Combo test**: LP below centre, HP above, flat in the dead-zone; monotonic cutoff
  sweep; resonance bounded.
- **Bit-exact-bypass**: notch contributes nothing when `notchDepthDb == 0`; Color exact
  bypass at `color == 0` (already covered) preserved.
- **NEON vs scalar** parity for the new paths (the project's existing discipline).
- **FX-returns regression**: with `fx_bigknob` removed, assert the echo+grain+verb+fxA+fxB
  sum reaches the master **unfiltered** (bit-identical to bypass-on today).
- **Punch All**: toggling it engages/clears all four input punches; the single filter
  processes their union; silent + inert when nothing is punched.
- **On-device soak**: `nexus-utils/bench.sh` + `soak-matrix.sh`, 0 underruns
  (`never-accept-live-glitch`, `device-underrun-soak-harness`).

## 8. Open items to confirm at review

1. Combo ranges **resolved**: DJM-referenced (LP floor ~80 Hz, HP ceiling ~5 kHz, log,
   12 dB/oct, dead-zone ~48–52 %). Open only if matching a specific DJM model.
2. Combo resonance ceiling (proposed: current `0.5·16^reso`, ~+18 dB).
3. Resonance knob label — keep `Resonance` or rename `Impédance` (§2 note).
4. Notch exact centre frequency at the 7.5k step (proposed ~3 kHz) and whether the peak
   should sit exactly at 7500 Hz or at the measured ~7 kHz.
5. Whether to update the DPF reference plugin for A/B parity (§6.4).
6. FX-master filter **dropped** (resolved, §2.1) — FX returns now sum unfiltered, and the
   old master switch becomes "Punch All".
