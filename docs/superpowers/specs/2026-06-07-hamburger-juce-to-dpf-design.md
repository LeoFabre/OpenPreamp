# Hamburger (JUCE) → DPF Port — Design Spec

**Date:** 2026-06-07
**Source:** `~/hamburger` — *Hamburger* by Davit-G / Aviary Audio (JUCE/CLAP distortion plugin)
**Target:** Headless **VST3** for Bela (PocketBeagle2) inside Sushi, with an optional NanoVG desktop debug UI.
**Repo:** `LeoFabre/hamburger-dpf` → submodule `plugins/hamburger-dpf/` of `nexus-preamp`.
**Worktree:** `~/nexus-workdir/nexus-hamburger` (branch `hamburger-dpf-port`).

## Goal

Port the **full** Hamburger plugin — every distortion type, all dynamics modes, all noise
modules, pre-distortion, emphasis EQ, and oversampling — to a DPF plugin that runs headless on
Bela with a much smaller footprint than the JUCE/CLAP original, while preserving the parameter
set and the sonic character of the deterministic signal path.

## Decisions (locked during brainstorming)

| Topic | Decision |
|---|---|
| Scope | **Full plugin, all modules.** Faithful 1:1 structure (Approach A). |
| Output format | **VST3 only** (no LV2). |
| Oversampling | **Custom polyphase halfband FIR**, 1×/2×/4× (param is `AudioParameterInt 0..2`; JUCE's unused 8× instance dropped). Relaxed null-test. |
| SIMD modules | **ARM NEON intrinsics** via a thin `SimdF` 4-lane wrapper with an SSE/scalar fallback so host unit-tests + null-test still build and run. |
| UI | Headless on Bela (`HAS_UI=0`); minimal **NanoVG** debug UI gated behind `HAMBURGER_BUILD_UI` for desktop only. |
| Allpass variants | Consolidate the three (`AllPassChain`, `SVFAllPassChain`, `SIMDAllPassChain`) to the **one that is wired in** (`SVFAllPassChain`). |
| Noise / RNG modules | Stochastic — **statistical tests only**, excluded from null-test. Seeded xorshift RNG. |
| Presets / scope | **Dropped.** DPF auto-persists parameters; the lock-free scope FIFO only fed the original GUI. |
| Commits | **One single commit for the entire port** — no per-module TDD commits, no separate spec/plan commit. Squash spec, plan, port code, Sushi config, and submodule integration into one final commit. |
| Execution | Subagent-driven (one fresh subagent per task, review between tasks), TDD per module — but **no commit between tasks**. |

## Signal chain (reproduced verbatim from `PluginProcessor::processBlock`)

```
inputGain → pushDrySamples → [oversample UP]
  → emphasis.processBefore
  → dynamics (if compressionOn)
  → noiseDistortion (if noiseDistortionEnabled)
  → preDistortion (if preDistortionEnabled)
  → primaryDistortion (if primaryDistortionEnabled)
  → emphasis.processAfter
  → postClip (if postClipEnabled)
  → [oversample DOWN]
→ outputGain → dryWet.mixWetSamples
```

- Master bypass `hamburgerEnabled == false` ⇒ output passthrough (early return, like the original).
- Latency = oversampler latency, reported via `setLatency()`; dry path delay-compensated to match
  the wet path (the original sets `dryWetMixer.setWetLatency(...)`).
- `mix` is the dry/wet proportion (0..100 %, applied as `*0.01`).

## Architecture — Approach A (faithful 1:1 mirror)

Header-only, allocation-free-in-`process` modules under `dsp/` (allocations happen in `prepare()`),
orchestrated by a `HamburgerEngine` that reproduces the `processBlock` order. Each JUCE DSP class
maps to one module. The DPF facade is thin.

### Repo layout

```
hamburger-dpf/
├── dpf/                                  # git submodule DISTRHO/DPF
├── plugin/
│   ├── DistrhoPluginInfo.h
│   ├── HamburgerPlugin.{hpp,cpp}         # DPF facade
│   ├── HamburgerUI.{hpp,cpp}             # optional NanoVG UI (HAMBURGER_BUILD_UI)
│   ├── ParameterMetadata.hpp             # shared param id/range table (plugin + UI)
├── dsp/
│   ├── DspMath.hpp                       # gainToDb, dbToGain, sgn, clamp
│   ├── FastMath.hpp                      # bit-exact juce FastMathApproximations (tanh/tan/sin)
│   ├── SimdF.hpp                         # 4-lane float: NEON | SSE | scalar fallback
│   ├── Rng.hpp                           # seeded xorshift (replaces juce::Random)
│   ├── SmoothParam.hpp                   # 10 ms linear ramp (replaces juce::SmoothedValue)
│   ├── Biquad.hpp                        # TDF2 biquad
│   ├── ACoeffs.hpp                       # peak/shelf/HP/LP/BP coeff calc (verbatim)
│   ├── SVTPTFilter.hpp                   # state-variable TPT, LP/BP/HP triple-out
│   ├── Oversampler.hpp                   # polyphase halfband FIR, 1×/2×/4×
│   ├── HamburgerEngine.hpp               # orchestrator
│   ├── EmphasisFilter.hpp
│   ├── EnvelopeFollower.hpp
│   ├── dynamics/{Curves,Compressor,StereoComp,MBComp,MSComp,Dynamics}.hpp
│   ├── noise/{Sizzle,Erosion,Redux,Jeff,HarshGate,NoiseDistortions}.hpp
│   ├── predist/{AllPassChain,Grunge,PreDistortion}.hpp
│   ├── primary/{WaveShapers,Grill,Tube,PhaseDist,Rubidium,MatrixWaveshaper,PrimaryDistortion}.hpp
│   └── PostClip.hpp
├── test/
│   ├── CMakeLists.txt
│   ├── test_*.cpp                        # one per module + integration
│   └── fixtures/ (null-test input + harness)
├── CMakeLists.txt
├── README.md
└── .gitignore
```

## Module-by-module port plan

### Core math / infra
- **DspMath / FastMath** — `gainToDb = 20*log10(max(x,1e-9))`, `dbToGain = pow(10, 0.05*db)`.
  FastMath copies JUCE's polynomial `tanh`/`tan`/`sin` approximants bit-for-bit so the
  deterministic distortion path null-tests tightly.
- **SimdF** — `float4` with NEON backend (`#if defined(__ARM_NEON)`), SSE (`__SSE2__`), and a
  scalar struct fallback. Operators + `load/store/interleave/deinterleave`. Used by the allpass
  chain (and any other stereo-packed path).
- **Rng** — seeded xorshift128; seed once in `prepare()` deterministically.
- **SmoothParam** — linear ramp to target over 10 ms (`rampLen = 0.01 * fs`).

### Filters
- **Biquad** (TDF2) and **ACoeffs** — copy `makePeakFilter`/shelf/HP/LP/BP coefficient formulas
  verbatim (pure math, no JUCE deps). Bilinear/`omega/alpha` recipes.
- **SVTPTFilter** — state-variable TPT, returns `{LP, BP, HP}`. `g = tan(π fc/fs)`, `R2 = 1/Q`,
  `h = 1/(1 + R2 g + g²)`; the documented recursion. Replace `FastMathApproximations::tan` with
  `FastMath::tan`.

### Oversampler
- Custom polyphase **halfband FIR**, up/down, cascaded for 2× and 4×. RT-safe, fixed buffers
  allocated in `prepare()`, reports integer/fractional latency. Will **not** match JUCE's IIR
  halfband bit-for-bit — this is the source of the relaxed null-test target.

### Emphasis EQ
- `processBefore`: cascade of low + high peaking/shelf filters with **inverted** gain (pre-condition).
- `processAfter`: same topology, **positive** gain, plus the small DC compensation
  `(lowGain + highGain) * 0.133` from the original. Params smoothed.

### Dynamics (selector on `compressionType`: STEREO / OTT / MID-SIDE)
- **EnvelopeFollower** — 1st-order attack/release recursion, analog TC constant; optional log(RMS) out.
- **Curves** — soft-knee compressor / expander / upward-downward (OTT) gain functions (textbook;
  careful with `knee == 0`).
- **Compressor** — wraps follower + curve + makeup.
- **StereoComp** — single linked compressor across L/R + auto-gain compensation formula.
- **MBComp** — 3 bands via Linkwitz-Riley crossover @ 200 Hz / 3 kHz, independent comp, summed.
- **MSComp** — M/S encode, two compressors with tilt-offset thresholds, M/S decode.

### Noise (selector on `noiseDistortionType`: SIZZLE / EROSION / BIT / JEFF→HarshGate / SIZZLE_OG)
- **Sizzle** — envelope-shaped white noise (RNG) through a dynamic bandpass; `newSizzleV3` path.
- **Erosion** — RNG noise → bandpass → modulates a linear-interpolated delay line (warped delay).
- **Redux** — sample-hold downsample + bitcrush quantize + 4-cascade anti-alias LP + mix.
- **HarshGate** — cubic-threshold stereo gate (`thresh = amount³ * 3`) + mix. (Wired at index 3.)
- **Jeff** — sinusoidal phase mod; ported for completeness (also used as TUBE pre-stage).

### Pre-distortion (always-on chain when enabled)
- **AllPassChain** (consolidated `SVFAllPassChain`) — state-variable allpass cascade, up to 50
  stages, NEON-vectorized stereo via `SimdF`. Scalar/SSE fallback for host. Params: freq/Q/amount.
- **Grunge** — 1-tap feedback delay + DC-blocking HP (~24 Hz) + tanh saturation; feedback
  coefficient `fbAmt = -(amt*0.975)² + 2*amt`; tone maps to 0.5..61.5 Hz HP.

### Primary distortion (selector on `primaryDistortionType`: GRILL / TUBE / PHASE / RUBIDIUM / MATRIX)
- **WaveShapers** — sgn, atan/tanh/softclip waveshapers, soft-knee clipper, fast-tanh approximants.
- **GRILL** — chain: Fuzz (envelope×bias) → Cooked (foldback) → Diode waveshape → SoftClip → 8 Hz HP
  DC removal. Params: saturationAmount / diode / fold / grillBias.
- **TUBE** — Jeff pre-stage → 4-stage Class-A triode `Amp`/`Valve` model (grid conduction, lossy
  integrator DC tracking, low-shelf, Miller LP, output inversion). Params: tubeAmount / jeffAmount /
  tubeBias / tubeTone.
- **PHASE** — `PhaseDist`: pseudo-stereo split, weird-rectify blend, tanh waveshape, delay-line
  phase shift. Params: phaseAmount / phaseDistTone / phaseDistStereo / phaseRectify.
- **RUBIDIUM** — hysteresis state machine (allpass delta, dual delay-line hysteresis, rectified
  feedback, `atan(signal*delta)/delta` saturation, HP). **Highest-risk module** — ported verbatim
  with a debug-isolation pass if the null residual is bad. Params: rubidiumAmount / Mojo / Asym / Tone.
- **MATRIX** — 4 waveshapers (tanh / cursed-sin / shred fold / bounce fold) blended via cosine mix,
  driven by 9 matrix params, through 2 cascaded SVTPT filters; 3 Hz HP DC removal.

### Post-clip
- Soft-knee clipper: `x' = softClipperFunc(x * dbToGain(gain), threshold=1.0, knee = knob*0.5)`.
  Params: postClipGain / postClipKnee.

## DPF facade

- `DistrhoPluginInfo.h`: BRAND "Nexus", NAME "Hamburger", NUM_INPUTS/OUTPUTS = 2, IS_RT_SAFE = 1,
  WANT_PROGRAMS/STATE = 0, `DISTRHO_UI_USE_NANOVG = 1`, `DISTRHO_PLUGIN_HAS_UI` defaulted 0
  (CMake overrides to 1 when UI built).
- `HamburgerPlugin : Plugin` — `initParameter` for all ~70 params with correct ranges, defaults,
  and flags (`kParameterIsLogarithmic` for the exp freq ranges, `kParameterIsBoolean` for toggles,
  `kParameterIsInteger` for oversamplingFactor + choices). `getParameterValue`/`setParameterValue`
  bridge to an engine param array indexed by an `enum ParamId`. `activate()` calls
  `engine.prepare(getSampleRate(), bufferSize)`. `run()` calls `engine.process(inputs, outputs, frames)`.
- `ParameterMetadata.hpp` shares id/range info between plugin and UI (the UI base class can't call
  `getParameter()`).

## Testing strategy

- **Unit tests (host, CTest)**, one executable per module, plain C++17 + `EXPECT_NEAR`:
  - Filters: magnitude/phase at known frequencies; SVTPT triple-out invariants.
  - Oversampler: passband flatness, image rejection at fs/2.
  - Envelope: t63 within ±3 % on attack and release.
  - Compressor curves: above-threshold output matches `slope*(thr−in)` within 0.1 dB; unity below.
  - Waveshapers: known input→output points; oddness/monotonicity where applicable.
- **Stochastic modules** (Sizzle, Erosion, RNG paths): statistical assertions — bounded output,
  no NaN/Inf, expected RMS and spectral-centroid trends. **Not** null-tested.
- **Null-test vs JUCE original**: deterministic path only — **noise OFF, oversampling 1×**, default
  preset + one stress preset. Acceptance **≤ −60 dB peak** (relaxed from −80 dB due to the custom
  oversampler; documented). FastMath replicated bit-for-bit to keep distortion math aligned.
  If residual is bad, isolate one module at a time behind an uncommitted debug flag.
- NEON modules validated on host through the `SimdF` SSE/scalar fallback; spot-checked on Bela.

## Build & integration

- `CMakeLists.txt` per skill template, `TARGETS vst3` only. Options `HAMBURGER_BUILD_UI` (default ON
  for desktop; cross-build passes OFF) and `HAMBURGER_BUILD_TESTS`.
- Submodule `plugins/hamburger-dpf/` added to `nexus-preamp`; DPF added as sub-submodule with
  `--recursive` (pulls pugl — required even for VST3-less-UI builds when UI is ON).
- Cross-build ARM64 via `cross-build-dpf-plugin.sh` (note the hardcoded `MOSES_BUILD_UI` option-name
  issue in `build-dpf-plugin.sh` — patch it to take the option name, or name the option to match).
- `bela-project/sushi-config-hamburger.json` from the moses template (`type: vst3x`, `uid "Hamburger"`).
- Deploy with `deploy-plugin.sh Hamburger --config bela-project/sushi-config-hamburger.json`;
  measure Sushi RSS delta vs the JUCE build.

## Acceptance criteria

- All deterministic unit tests pass on host; stochastic statistical tests pass.
- Null-test residual ≤ −60 dB peak vs JUCE (noise off, 1×) for both presets, or documented reason.
- Headless VST3 (UI OFF) builds and loads in Sushi on Bela without errors.
- Footprint and Sushi RSS delta recorded vs the JUCE/CLAP original.

## Implementation phasing (the plan will expand each into TDD tasks)

1. Scaffold repo + DPF submodule + CMake + `DistrhoPluginInfo.h` + facade with all params (silent passthrough builds + loads).
2. Core infra: DspMath, FastMath, SimdF, Rng, SmoothParam, Biquad, ACoeffs, SVTPTFilter + tests.
3. Oversampler + tests.
4. Emphasis EQ + tests.
5. Dynamics (envelope → curves → compressor → stereo/MB/MS) + tests.
6. Noise modules + statistical tests.
7. Pre-distortion (allpass chain + grunge) + tests.
8. Primary distortion — one algorithm per task; **Rubidium last** (highest risk) + tests.
9. PostClip + full engine wiring (gain/mix/oversample/latency) + integration test.
10. Null-test vs JUCE, footprint + Bela deploy + RSS measurement.
11. Optional NanoVG debug UI.

**Single final commit** assembles all of the above (spec, plan, code, config, integration).

## Risks

- **Rubidium** — opaque hysteresis state machine; verbatim port may need numerical isolation.
- **Oversampler fidelity** — won't match JUCE bit-for-bit; the −60 dB relaxation absorbs this.
- **Real-time headroom on Bela** — full chain at 4× oversampling may exceed CPU budget; if so,
  document and recommend running at 1×/2× on Bela (no algorithmic change).
