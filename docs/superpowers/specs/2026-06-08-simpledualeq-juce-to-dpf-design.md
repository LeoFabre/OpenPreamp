# SimpleDualParametricEq (JUCE) → DPF port — design spec

**Date:** 2026-06-08
**Source plugin:** `../juce-SimpleDualParametricEq` (`github.com/LeoFabre/juce-SimpleDualParametricEq`)
**Target:** headless VST3 + LV2 for Bela (PocketBeagle2) in Sushi, optional NanoVG UI for desktop debug
**Template:** `plugins/moses-dpf/` and the just-completed `plugins/graindr-dpf/`

---

## 1. What it is

Two **RBJ peak/bell** EQ filters in series, stereo in / stereo out. Each filter has
frequency, gain (dB), Q, and an on/off switch. 8 parameters total. No parameter smoothing in
the original — coefficients are recomputed per processing block from closed-form RBJ math, so a
bit-faithful null-test is trivially reachable.

### JUCE original (reference behavior)

- `juce::dsp::ProcessorDuplicator<IIR::Filter<float>, IIR::Coefficients<float>>` per band (one
  shared coefficient set, per-channel filter state).
- `updateFilters()` runs every block: for each band, if ON set
  `*state = *makePeakFilter(getSampleRate(), freq, Q, decibelsToGain(gainDb))`; if OFF call
  `filter.reset()` (clears state) and skip processing.
- `processBlock`: `if (eq1On) eq1Filter.process(ctx); if (eq2On) eq2Filter.process(ctx);` — EQ1
  then EQ2 in series.

## 2. Module decomposition (`dsp/`, inline-only `.hpp`, `namespace sdeq`)

| File | Responsibility |
|---|---|
| `DspMath.hpp` | `dbToGain` (= `pow(10, dB/20)`), `clampf`, `kPi` |
| `Biquad.hpp` | One biquad, Transposed-Direct-Form-II. `setPeak(fs, freq, Q, gainLinear)` replicates `juce::dsp::IIR::Coefficients<float>::makePeakFilter` **exactly**; `processSample(x)`; `reset()`. Per-instance state (s1,s2). |
| `ParametricEq.hpp` | 2 bands × 2 channels of `Biquad` (shared coeffs per band, independent per-channel state). `setBand(idx, freq, gainDb, Q, on)`, `prepare(fs)`, `process(in,out,frames,ch)`. OFF band → passthrough + `reset()` (mirrors JUCE). EQ1→EQ2 series. |

### Exact peak-filter math (from `juce_dsp` `ArrayCoefficients<float>::makePeakFilter`)

```
A     = max(0, sqrt(gainLinear))
omega = 2*pi*max(freq, 2.0) / fs            // float
alpha = sin(omega) / (Q * 2)
c2    = -2 * cos(omega)
raw   = { 1+alpha*A, c2, 1-alpha*A,  1+alpha/A, c2, 1-alpha/A }   // {b0,b1,b2,a0,a1,a2}
```
Normalize by `a0` → store `{b0/a0, b1/a0, b2/a0, a1/a0, a2/a0}`. TDF-II per sample (JUCE form):
```
y  = b0n*x + s1
s1 = b1n*x - a1n*y + s2
s2 = b2n*x - a2n*y
```
All in `float` (JUCE `NumericType = float`). `gainLinear = dbToGain(gainDb)`.

## 3. DPF facade & parameters (8, all control)

`SimpleDualEqPlugin` holds `sdeq::ParametricEq eq_;` `float paramValues_[8]`. Coeffs pushed on param
change and in `activate()` (`getSampleRate()` valid only from `activate()`).

| Param | Range / default | Flags |
|---|---|---|
| `EQ1_FREQ` | 20–20000 Hz, def 1000 | logarithmic |
| `EQ1_GAIN` | −24..+24 dB, def 0 | — |
| `EQ1_Q` | 0.1..10, def 1 | — |
| `EQ1_ON` | 0/1, def 1 | boolean |
| `EQ2_FREQ` | 20–20000 Hz, def 5000 | logarithmic |
| `EQ2_GAIN` | −24..+24 dB, def 0 | — |
| `EQ2_Q` | 0.1..10, def 1 | — |
| `EQ2_ON` | 0/1, def 1 | boolean |

Defaults verbatim from JUCE `AudioProcessorValueTreeState` layout. State auto-saved by DPF (no XML).
The JUCE `logRange` skew is a host-display curve; the null-test drives identical **raw Hz**, so skew
replication is not required.

## 4. Fidelity & null-test

Closed-form, no smoothing, no RNG → exact replication of `makePeakFilter` in float yields a
near-perfect null. **Target ≤ −80 dB peak** vs the JUCE original.

- **Default preset** — factory defaults (both bands on, gain 0 → effectively flat).
- **Stress preset** — EQ1 200 Hz +12 dB Q2, EQ2 6 kHz −9 dB Q0.7, both on.

Harness mirrors graindr-dpf (`fixtures/generate_input.py`, `compare_wavs.py`,
`null_test_vs_juce.sh`). Per-module unit tests catch errors first.

## 5. Tests (TDD)

- `Biquad`: at gain 0 → flat unity (any freq); +12 dB peak → magnitude ≈ +12 dB at fc, ≈ 0 dB an
  octave away on both sides; symmetric cut; coefficient `a0`-normalization sanity.
- `ParametricEq`: OFF band → bit-exact passthrough; series of two bands = product of magnitudes;
  no NaN; per-channel independence.
- Offline integration (DSP-only): finite, non-silent output for a 2-band setting.

## 6. Repo, build, integration

```
simpledualeq-dpf/
├── dpf/                          # submodule DISTRHO/DPF (+ recursive pugl)
├── plugin/  DistrhoPluginInfo.h, SimpleDualEqPlugin.{hpp,cpp}, SimpleDualEqUI.{hpp,cpp}, ParameterMetadata.hpp
├── dsp/     DspMath.hpp, Biquad.hpp, ParametricEq.hpp
├── test/    unit tests + null-test harness
├── CMakeLists.txt                # SIMPLEDUALEQ_BUILD_UI / SIMPLEDUALEQ_BUILD_TESTS
└── README.md
```

- New repo `LeoFabre/simpledualeq-dpf`, submodule under `plugins/simpledualeq-dpf/`.
- `DistrhoPluginInfo.h`: BRAND "Nexus", NAME "SimpleDualEq", URI/CLAP `fr.nexus.simpledualeq`,
  2 in / 2 out, RT-safe, `DISTRHO_UI_USE_NANOVG 1`, `HAS_UI` pushed by CMake.
- **No build-script change needed**: master's `cross-build-dpf-plugin.sh` already auto-detects the
  `option(SIMPLEDUALEQ_BUILD_UI` name from CMakeLists.
- Optional minimal NanoVG UI (8 controls), gated by `SIMPLEDUALEQ_BUILD_UI`.
- `bela-project/sushi-config-simpledualeq.json`; `deploy-plugin.sh SimpleDualEq`.

## 7. Acceptance

- Unit tests pass on host.
- Null ≤ −80 dB vs JUCE on both presets (or documented −60 dB).
- Headless VST3 (UI=OFF) < 1 MB.
- Cross-built ARM64 VST3 loads in Sushi on Bela (env-gated execution).
- RSS delta documented vs JUCE (env-gated execution).

## 8. Out of scope

- Replicating the JUCE GUI exactly (NanoVG UI is a minimal debug aid).
- Replicating the `logRange` display skew (display-only).
- Per-sample coefficient smoothing (the original has none).
