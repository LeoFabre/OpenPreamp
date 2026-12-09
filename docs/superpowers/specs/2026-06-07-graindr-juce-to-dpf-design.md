# Graindr (JUCE) → DPF port — design spec

**Date:** 2026-06-07
**Author:** lfabre + Claude
**Status:** approved (brainstorming) — pending plan
**Source plugin:** `../Graindr` (`github.com/LeoFabre/Graindr`), a fork of JackWithOneEye's Graindr
**Target:** headless VST3 + LV2 for Bela (PocketBeagle2) inside Sushi, optional NanoVG UI for desktop debug
**Template:** `plugins/moses-dpf/` (canonical DPF port in this repo)

---

## 1. What Graindr is

A **dual granular pitch-shifter / time-stretcher / feedback-delay** effect. Stereo in / stereo
out. Each channel is processed independently by its own `PitchShifterContainer`, which holds two
`GranularPitchShifter` engines (PS1, PS2) plus a shared LFO and an envelope-detector that triggers
time-stretch grain restarts. PS1 and PS2 cross-feed each other and are mixed by balance controls,
then crossfaded against the dry signal by an equal-power (sin3dB) dry/wet mixer.

### Signal flow (per channel)

```
            ┌──────────────────────────────────────────────────────┐
  dry  ─────┤ (captured by DryWetMixer.pushDrySamples)               │
            │                                                        │
  x ───────►│ PitchShifterContainer:                                 │
            │   envelope detect (when stretching) → triggerStretch   │
            │   LFO → modulation_smpls (× maxModDepth)               │
            │                                                        │
            │   PS1.processOutputBuffers(mod, trig) → o1             │
            │   PS1.processPostDelay(o1, mod)       → p1             │
            │   PS2.processOutputBuffers(mod, trig) → o2             │
            │   PS2.processPostDelay(o2, mod)       → p2             │
            │                                                        │
            │   PS1.writeInput((1-b1)x + b1·o2, o1)  // cross-feed   │
            │   PS2.writeInput((1-b2)x + b2·o1, o2)                  │
            │                                                        │
            │   out = (1-bOut)·p1 + bOut·p2                          │
            └──────────────────────────────────────────────────────┘
  out ─────► DryWetMixer.mixWetSamples (sin3dB crossfade with dry)
```

### Inside one `GranularPitchShifter`

- **Input buffer** (circular, cubic-interp read) receives `x + shimmer·feedbackIn`.
- **Resampler** reads the input buffer at `pitchFactor` rate (cubic interpolation) to write grains of
  `currentInputSize = outputSize · pitchFactor` into the **output buffer**.
- **Two overlapping grain readers** (output1/output2, offset by one grain) apply a trapezoidal
  **window** (`texture` controls overlap width) and read forward or reversed depending on
  `playbackDir` (FORWARD / REVERSE / ALTERNATE). Time-**stretch** repeats grains via per-reader
  `stretchMultiplier`.
- Summed grains → optional **ANALOG** tone (`tanh` soft-clip + bandpass × 3.98 loop gain) →
  **shimmer hi-cut LPF** (`fdbkLpf`) → written to **modulation buffer**, read back with LFO
  fractional delay → output-buffers output.
- **Post-delay**: feedback delay line reads at `currentInputSize + mod`, optional ANALOG tone +
  HPF, sums `x + feedback·delayOut`, writes back.
- Feedback into the input buffer goes through an HPF (`fdbkHpf`).

---

## 2. Module decomposition (`dsp/`, inline-only `.hpp`)

Allocation happens in `prepare()`/`reset()`; `process()` is allocation-free. Each header is
self-contained and unit-testable without linking, mirroring `moses-dpf`.

| File | Ports from | Notes |
|---|---|---|
| `DspMath.hpp` | — | `gainToDb`, `dbToGain`, `clamp`/`jlimit`, `degreesToRadians`, `nextPowerOfTwo`, `cubicInterpolation` |
| `FastMath.hpp` | `juce::dsp::FastMathApproximations` | **Exact** Padé `sin` + `tan` polynomials copied from JUCE source. Required to hit the null-test target. |
| `SmoothedValue.hpp` | `juce::SmoothedValue<float, Linear>` + `Multiplicative` | Exact ramp semantics (`rampLength = round(secs·fs)`, per-step add for Linear / multiply for Multiplicative). Highest-risk fidelity item. |
| `CircularBuffer.hpp` | `Utils.h::CircularBuffer` | pow2 wrap-mask buffer; integer read, fractional cubic read, fractional linear read |
| `VASVFilter.hpp` | `VASVFilter.{h,cpp}` | `StaticVASVFilter` (fixed coeffs) + smoothed `VASVFilter` (TPT/Zavalishin SVF, LP/BP/HP/BS mix outputs, analog-Nyquist LPF match, optional gain comp + soft clip) |
| `EnvelopeDetector.hpp` | `EnvelopeDetector.{h,cpp}` | RMS/PEAK/MS analog-TC detector with attack/release hysteresis |
| `FastMathLFO.hpp` | `Utils.h::FastMathLFO`, `NormalisedPhase`, `polyBlep` | 6 waveforms (SIN/TRI/SAW/RMP/SQR/S&H); S&H uses a small deterministic LCG RNG (replaces `juce::Random`) |
| `GranularPitchShifter.hpp` | `GranularPitchShifter.{h,cpp}` | grain engine, resampler, windowing, stretch, reverse/alternate, feedback delay, shimmer, tone |
| `PitchShifterContainer.hpp` | `PitchShifterContainer.h` | dual-PS cross-feed routing + LFO + envelope-trigger orchestrator |
| `DryWetMixer.hpp` | `juce::dsp::DryWetMixer` (sin3dB rule) | equal-power dry/wet crossfade; latency-free (no internal delay needed here) |

---

## 3. DPF facade & parameters

`GraindrPlugin` (DPF `Plugin`) holds `float paramValues_[kParamCount]` and an `enum ParamId`.
Processing is **per-channel**: `PitchShifterContainer container_[2]` (L/R). Channel 1 receives
`psModStereoPhase`; channel 0 receives phase 0 (verbatim from JUCE). `dsp_.prepare(getSampleRate())`
is called in `activate()` (NOT the constructor — `getSampleRate()` is invalid before `activate()`).

**28 parameters, all control (no output meters).** Defaults copied verbatim from JUCE
`ParameterReferences`.

| Group | Params | DPF type / flags |
|---|---|---|
| Routing | `dryWet` (0–1, def 0.5), `ps1InBalance` (0–1, def 0), `ps2InBalance` (0–1, def 0), `psBalance` (0–1, def 0.5) | float |
| PS1 & PS2 (×2) | `pitchShift` (−12..12 step 1, def 0), `fineTune` (−100..100, def 0), `grainSize` (1..1000 ms, def 50), `texture` (0..1, def 0.5), `stretch` (1..4 step 1, def 1), `feedback` (0..100 %, def 0), `shimmer` (0..100 %, def 0), `shimmerHiCut` (20..22000 Hz **logarithmic**, def 22000) | float; `pitchShift`/`stretch` integer-stepped |
| PS1 & PS2 choices (×2) | `playbackDir` (FORWARD/REVERSE/ALTERNATE, def FORWARD), `toneType` (ANALOG/DIGITAL, def DIGITAL) | int + `kParameterIsInteger` + scalePoints |
| Mod | `psModFreq` (0.02..10 Hz, def 0.02), `psModDepth` (0..100 %, def 0), `psModWave` (SIN/TRI/SAW/RMP/SQR/S&H, def SIN, int+scalePoints), `psModStereoPhase` (0..180°, def 0) | float / int |

- `kParameterIsLogarithmic` on `shimmerHiCut`. JUCE used a `NormalisableRange` skew of 0.25; that is
  a host-side display curve only. The null-test drives both plugins with identical **raw Hz**, so
  skew replication is not required for fidelity.
- **State:** DPF auto-saves parameters. No XML (`getStateInformation`/`setStateInformation` dropped).
- A `ParameterMetadata.hpp` shared between plugin and UI provides `rangeFor(paramId)` (the UI base
  class cannot call `getParameter()`).

---

## 4. Fidelity & null-test strategy

**Target: ≤ −80 dB peak residual** vs the JUCE original (documented fallback −60 dB if exact
`SmoothedValue` replication proves imperfect — allowed by the port skill with a stated reason).

**Determinism sources that must match exactly:**
1. `FastMath::sin`/`tan` — exact JUCE Padé polynomials. `tan` is used as `tan(π·fc/fs)`; at
   fc=22 kHz, fs=44.1 kHz the argument ≈1.567 rad < π/2, inside the approximation's valid range.
2. `SmoothedValue` Linear + Multiplicative — exact ramp length and per-step math. Grain sizing,
   pitch factor, and texture ride smoothed values; an off-by-one in ramp length desyncs grain
   boundaries and destroys the null.
3. `DryWetMixer` sin3dB equal-power crossfade.
4. Integer grain/stretch counters — already plain `int`, ported verbatim.

**S&H RNG:** `juce::Random` cannot bit-match. The S&H path is only reached when
`psModWave=S&H AND psModDepth>0`. Null-test presets use **`psModDepth=0`**, which forces LFO
output to 0 → `modulation_smpls=0` → the RNG path is never taken. The S&H-with-depth path is
verified by unit test for *plausibility* only (bounded output, no NaN), not by null.

**Null-test presets (both at `psModDepth=0`):**
1. **Default** — all JUCE defaults. Strict ≤ −80 dB.
2. **Stress** — PS1 pitch −12 + stretch 2, PS2 pitch +7 / fineTune +50 cents, feedback 50 %,
   shimmer 40 %, ANALOG tone, cross-feed balances non-zero. Deterministic; ≤ −80 dB.

**Fixtures & harness** (mirroring moses-dpf):
- `test/fixtures/generate_input.py` — pure-stdlib pink noise + log sweep, 10 s stereo 48 kHz.
- `test/null_test_vs_juce.sh` — render through both via `carla-single` (adapt if another offline
  VST3 host is available).
- `test/compare_wavs.py` — reports peak/RMS dB, exits non-zero if peak > threshold.

**Per-module unit tests** (plain C++ + CTest, `EXPECT_NEAR`), catch errors before integration:
- `VASVFilter`: LP/HP/BP magnitude at fc and far from fc; BS notch depth.
- `EnvelopeDetector`: step-response t63 = time constant ±3 % on attack & release; RMS vs peak mode.
- `FastMathLFO`: each waveform's shape at known phases; polyBLEP continuity; bipolar/unipolar scale;
  S&H bounded.
- `FastMath`: `sin`/`tan` match a reference table to < 1e−4 over valid range.
- `SmoothedValue`: Linear reaches target in exactly `N` steps; Multiplicative ratio per step.
- `CircularBuffer`: integer/linear/cubic reads against analytic values; pow2 wrap.
- `GranularPitchShifter`: unity pitch (factor 1, texture 0) passes a delayed copy; pitch-up grain
  ratio; no NaN under feedback.
- `PitchShifterContainer`: stereo phase offset; finite output; envelope-trigger fires on transient.

---

## 5. Repo layout, build & integration

```
graindr-dpf/
├── dpf/                          # submodule DISTRHO/DPF (+ recursive pugl-upstream)
├── plugin/
│   ├── DistrhoPluginInfo.h
│   ├── GraindrPlugin.{hpp,cpp}
│   ├── GraindrUI.{hpp,cpp}       # GRAINDR_BUILD_UI gated
│   └── ParameterMetadata.hpp
├── dsp/                          # the 10 headers from §2
├── test/                         # unit tests + null-test harness
├── CMakeLists.txt                # GRAINDR_BUILD_UI / GRAINDR_BUILD_TESTS options
├── README.md
└── .gitignore
```

- **New repo:** `LeoFabre/graindr-dpf` (private), added as submodule under `plugins/graindr-dpf/`.
- **`DistrhoPluginInfo.h`:** `BRAND "Nexus"`, `NAME "Graindr"`, `URI`/`CLAP_ID` `fr.nexus.graindr`,
  2 in / 2 out, `IS_RT_SAFE 1`, `DISTRHO_UI_USE_NANOVG 1`, `HAS_UI` defaulted 0 in header and
  **pushed to 1 via CMake** when UI is enabled.
- **UI:** optional minimal NanoVG knob/readout UI, gated behind `GRAINDR_BUILD_UI` (OFF for Bela
  builds). Hardcodes parameter ranges via `ParameterMetadata.hpp`.
- **Build-script refactor (one-time, this port):** `cross-build-dpf-plugin.sh` /
  `docker/scripts/build-dpf-plugin.sh` currently hardcode `MOSES_BUILD_UI`. Refactor to derive
  `<PLUGIN>_BUILD_UI` from the plugin directory name so it is generic. This also unblocks the
  later SimpleDualParametricEq port.
- **Sushi config:** `bela-project/sushi-config-graindr.json` (copy moses template, uid `Graindr`).
- **Deploy:** `./deploy-plugin.sh Graindr --config bela-project/sushi-config-graindr.json`.
- **RSS measurement:** `ssh root@bela.local 'grep -E "VmRSS|VmSize" /proc/$(pidof sushi)/status'`
  before/after load.

### Build sequence (TDD, one module per commit)

`DspMath` → `FastMath` → `SmoothedValue` → `CircularBuffer` → `VASVFilter` → `EnvelopeDetector`
→ `FastMathLFO` → `GranularPitchShifter` → `PitchShifterContainer` → `DryWetMixer` → DPF facade
→ null-test harness → optional NanoVG UI → build-script refactor + cross-build → deploy + RSS.

---

## 6. Acceptance criteria

- All DSP unit tests pass on the host.
- Null-test residual ≤ −80 dB peak vs JUCE on both presets (or documented −60 dB relaxation).
- Headless VST3 (UI=OFF) < 1 MB on the host.
- Cross-built ARM64 VST3 loads in Sushi on Bela without errors.
- Sushi RSS delta with Graindr < 50 % of the delta with the JUCE/Elk version (or documented ratio).

## 7. Out of scope / non-goals

- Bit-matching the `juce::Random` S&H sequence (verified for plausibility only).
- Replicating the JUCE GUI look exactly — the NanoVG UI is a minimal debug aid.
- Replicating the `NormalisableRange` display skew on `shimmerHiCut` (display-only, not DSP).
- MIDI tap-tempo or any feature not present in the JUCE original.
