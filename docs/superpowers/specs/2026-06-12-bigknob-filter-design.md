# BigKnob — King Tubby style HP/LP filter (DPF) — Design

**Date**: 2026-06-12
**Repo**: `github.com/LeoFabre/bigknob-dpf`, submodule `plugins/bigknob-dpf`
**Brand**: Dubplex — **Target**: VST3 only, headless in sushi on Bela, NanoVG UI for desktop dev

## What

A stepped high-pass/low-pass filter modeled after the **Altec 9069B** — the passive
LC filter installed in King Tubby's MCI console ("the Big Knob"). The real unit:
10 unequally spaced cutoffs (70, 100, 150, 250, 500, 1k, 2k, 3k, 5k, 7.5k Hz),
passive inductor T-network, 18 dB/oct, HP only. Our LP mode is a mirror extension
using the same step table.

## Parameters (host order)

| # | Symbol      | Name       | Range                | Default | Notes |
|---|-------------|------------|----------------------|---------|-------|
| 0 | `mode`      | Mode       | HP / LP (switch)     | HP      | LP = mirror extension (not on the real unit) |
| 1 | `freq`      | Frequency  | 40 Hz – 10 kHz, log  | 70 Hz   | quantized to the Altec table in Step mode |
| 2 | `quantize`  | Free/Step  | Free / Step (switch) | Step    | Step = 70, 100, 150, 250, 500, 1k, 2k, 3k, 5k, 7.5k |
| 3 | `reso`      | Resonance  | 0 – 100 %            | 15 %    | meaning depends on `reso_mode` |
| 4 | `reso_mode` | Reso Mode  | Impedance / Clean    | Impedance | see below |
| 5 | `color`     | Color      | 0 – 100 %            | 0 %     | inductor-style saturation; **exact bypass at 0 %** |
| 6 | `gain`      | Out Gain   | −12 … +12 dB         | 0 dB    | makeup for passive insertion loss |

- **Step transitions**: fast-smoothed jump (~5 ms on the cutoff coefficient) — audible
  plateaus (the Tubby effect) without switch clicks. No "thump" mode.
- **Reso Mode**:
  - *Clean*: reso maps to SVF Q only. Neutral, predictable gain staging.
  - *Impedance*: models the passive load-impedance knob — reso maps to Q **plus**
    level attenuation when damped (up to ~−1.5 dB), slight corner shift (±5 %),
    and the Color stage drive scales with the resonant peak. All side effects are
    coefficient-level (control rate), zero per-sample cost.

## DSP (per channel; stereo 2in/2out, shared coefficients, per-channel state)

```
in ─▶ SVF TPT (Zavalishin, 2-pole) ─▶ one-pole TPT ─▶ Color (optional) ─▶ out gain ─▶ out
        │ HP and LP outputs            │ HP or LP
        └── mode selects output ───────┘  (same cutoff → 18 dB/oct total)
```

- **Topology**: TPT state-variable filter + TPT one-pole in series. Chosen over a
  feedback-ladder cascade (option A) and a state-space LC model (option C) for:
  unconditional stability under cutoff jumps (critical for Step mode), native
  resonance, free simultaneous HP/LP outputs, ~15 mul/sample/channel.
- **Phase**: minimum-phase IIR, matches the analog prototype's ~270° rotation
  around cutoff — the "phasey" sweep character comes free; comb effects appear
  naturally when blended with dry paths in the nexus graph.
- **Color**: pre-gain → asymmetric cubic waveshaper (no tanh) → compensated
  post-gain. Bit-exact bypass at 0 % (stage skipped entirely).
- **Smoothing**: cutoff `g` one-pole ~5 ms; reso/color ~20 ms; HP↔LP and
  Free/Step switches use a short crossfade to avoid structure-change clicks.
- **Optimization rules** (same as other nexus plugins): coefficients recomputed
  per block only when dirty; no allocations/locks in `run()`; FTZ/denormal
  handling; `DISTRHO_PLUGIN_IS_RT_SAFE 1`; no MIDI input (avoids the 2080
  ghost CC params); no state, no programs.

## Repo structure

Same skeleton as `dpf-simple-lfo-filter`:

```
bigknob-dpf/
  dpf/                      # submodule
  CMakeLists.txt            # dpf_add_plugin(BigKnob TARGETS vst3 UI_TYPE opengl ...)
  plugins/BigKnob/
    DistrhoPluginInfo.h     # Dubplex / BigKnob, 2in/2out, RT-safe, NanoVG UI
    ParamInfo.h             # ParamDescriptor table (symbol/name/min/max/def/log)
    BigKnobPlugin.cpp       # DSP
    Svf.hpp                 # TPT SVF + one-pole
    Color.hpp               # waveshaper stage
    BigKnobUI.cpp           # NanoVG UI (desktop dev only; sushi loads headless)
  tests/test_dsp.cpp
```

## Tests (native x86, no host needed)

- 18 dB/oct slope verified by swept sine (HP and LP)
- Step mode lands exactly on the 10 Altec frequencies
- Stability: max reso + brutal cutoff jumps (no NaN/inf, bounded output)
- Color 0 % is bit-exact vs filter-only path
- No denormals after silence tails
- Offline reference render kept for A/B regression after optimization passes

## Out of scope (follow-ups)

- Graph placement in the sushi configs (per-input? master?) — decided at
  integration time, then webapp module + cross-build/deploy via the usual
  VPS pipeline.
