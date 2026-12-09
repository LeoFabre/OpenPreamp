# DubwizeEcho (JUCE) → DPF port — design

**Date:** 2026-06-07
**Source:** `../DubwizeEcho` (Dubplex Dubwize Echo, JUCE C++20, React/WebView2 UI), itself derived from
*StrangeReturns* by JackWithOneEye (Apache-2.0).
**Target:** `nexus-preamp/plugins/dubwize-echo-dpf/` — headless VST3 + LV2 for Bela (PocketBeagle2) inside Sushi,
with an optional desktop NanoVG debug UI.

---

## 1. Goals & scope

Faithful **1:1** port of the full DSP feature set and parameter surface. Nothing is dropped from the audio path.

The only things that change are host/UI-coupled mechanisms that have no meaning on a headless target:

- The **React/WebView2 UI is dropped entirely.** A separate, optional NanoVG debug UI is built only when
  `DUBWIZE_BUILD_UI=ON` (OFF by default). When built, it exposes **all** control parameters, matching the original.
- **Tap-tempo and host-BPM-sync are kept** — tap-tempo is a **primary live feature**, driven by a physical button on
  the user's control surface. In practice that button is a **MIDI CC sending 0 (released) / 1 (pressed)**, mapped onto
  the `tapTempoButton` boolean parameter inside Sushi (a MIDI **note** mapping is an acceptable alternative). The plugin
  itself needs no MIDI input for this — Sushi performs the CC→parameter routing — so `DISTRHO_PLUGIN_WANT_MIDI_INPUT`
  stays `0` by default (flip to `1` only if we later choose to consume raw MIDI notes inside the plugin).
- What changes vs JUCE: the parameter *write-back to the host* (the `juce::MessageManager::callAsync` that pushed
  `tapInterval` / `tapTempoEnabled` / `hostSyncInterval` back into the ValueTree) is removed. The tap/sync state is held
  **internally and authoritatively** (an internal `tapEnabled` / `hostSyncDisabled` latch, seeded from the input
  parameters and then updated by the tap state machine); the derived intervals are surfaced as DPF **output
  parameters** so a host/UI can still display them.
- **Timing source:** the JUCE handler timestamps taps with `juce::Time::getMillisecondCounterHiRes()` (wall clock). On
  the headless Bela target this is replaced by a **monotonic audio-frame counter** (`framesProcessed / fs * 1000` ms):
  RT-safe (no clock syscall in the audio path), host-agnostic, and locked to audio time. Button edges are observed at
  block boundaries; the resulting quantisation (≈ one block, e.g. 1.3 ms @ 64 frames / 48 kHz) is negligible for tap
  intervals.

### Non-goals
- No React frontend, no WebView, no binary-data GUI zip.
- No AU / Standalone targets (VST3 + LV2 only).
- No bit-exact reproduction of the random noise streams (see §6.4).

---

## 2. Repository & integration

- New GitHub repo `LeoFabre/dubwize-echo-dpf` (private), added as a submodule at
  `nexus-preamp/plugins/dubwize-echo-dpf/`. **Repo creation is an outward-facing action and will be done only after
  explicit user confirmation during implementation.**
- DPF added as a sub-submodule (`dpf/`), initialised with `git submodule update --init --recursive` (pulls
  `pugl-upstream` — required for the OpenGL/NanoVG UI build; see gotcha #1 in the skill).
- Cross-build via `nexus-preamp/cross-build-dpf-plugin.sh`. Because that script currently hardcodes the CMake option
  `MOSES_BUILD_UI`, we will **refactor `docker/scripts/build-dpf-plugin.sh` to accept the option name as an argument**
  (the skill flags this as the right one-time fix when porting the second plugin). The wrapper derives
  `<PLUGIN>_BUILD_UI` from the plugin dir.
- Sushi config `bela-project/sushi-config-dubwize.json` (copied from the Moses template), deployed via
  `deploy-plugin.sh`.

---

## 3. Repo layout

```
dubwize-echo-dpf/
├── dpf/                              # submodule DISTRHO/DPF
├── dsp/                              # pure C++17, header-only, zero external dep
│   ├── DspMath.hpp                   # gainToDb, dbToGain, clamp, nextPowerOfTwo, fastTan, fastSin
│   ├── SmoothedValue.hpp             # Linear + Multiplicative smoothers
│   ├── CircularBuffer.hpp            # fractional delay line (cubic Hermite + linear)
│   ├── SvfFilter.hpp                 # StaticSvf + Svf (smoothed) — VA state-variable filter
│   ├── Lfo.hpp                       # sin/tri LFO + polyBLEP + NormalisedPhase
│   ├── NoiseGenerator.hpp            # White / Brownian / Pink + internal RNG
│   ├── DcBlocker.hpp
│   ├── BitMod.hpp                    # floating-point XOR / AND / OR
│   ├── TapeStage.hpp                 # softClipper, tapeCompressor, age→fc/Q (pure fns)
│   ├── TapTempo.hpp                  # tap-tempo + host-sync state machine
│   └── DubwizeEngine.hpp             # orchestrator (one delay voice)
├── plugin/
│   ├── DistrhoPluginInfo.h
│   ├── ParameterMetadata.hpp         # shared param ranges/choices (plugin ↔ UI)
│   ├── DubwizePlugin.{hpp,cpp}       # DPF facade
│   └── DubwizeUI.{hpp,cpp}           # optional NanoVG UI (all controls), DUBWIZE_BUILD_UI gated
├── test/
│   ├── CMakeLists.txt
│   ├── test_*.cpp                    # one per DSP module + integration
│   ├── fixtures/generate_input.py
│   ├── null_test_vs_juce.sh
│   └── compare_wavs.py
├── CMakeLists.txt
├── README.md
└── .gitignore
```

Headers are inline-only `.hpp` (no `.cpp` for DSP). Allocations happen in `prepare()`/`activate()`; `process()` is
allocation-free.

---

## 4. DSP modules

Each module is a self-contained header with its own unit test. The table maps each to its JUCE origin and the
contract it must satisfy.

| Module | Responsibility | JUCE origin | Key contract |
|---|---|---|---|
| `DspMath.hpp` | math helpers + **bit-for-bit replicas** of `FastMathApproximations::tan` and `::sin` | `juce_dsp` | `fastTan(x)`/`fastSin(x)` reproduce JUCE's Padé/polynomial coefficients exactly |
| `SmoothedValue.hpp` | `SmoothedValueLinear`, `SmoothedValueMultiplicative` | `juce::SmoothedValue` | `reset(fs, sec)`, `setTargetValue`, `getNextValue`, `getCurrentValue`, `getTargetValue`, `isSmoothing` — same ramp math |
| `CircularBuffer.hpp` | power-of-two ring buffer, fractional read (cubic Hermite default, linear opt) | `ProcessorUtils.h` | `createCircularBuffer(len)`, `writeBuffer`, `readBuffer(int)`, `readBuffer(float,bool)` |
| `SvfFilter.hpp` | VA state-variable filter; `StaticSvf` (instant coeffs) + `Svf` (smoothed fc/q/mix) | `VASVFilter` | LP/HP/BP/BS mix outputs, optional gain-comp & soft-clip, `matchAnalogNyquistLPF` |
| `Lfo.hpp` | `FastMathLfo` sin/tri, unipolar/bipolar, depth; `NormalisedPhase`; `polyBlep` | `FastMathLFO` | `setParams(freq,depth,wave,polarity)`, `getNextSample(phaseShift)` |
| `NoiseGenerator.hpp` | White / Brownian (leaky-integrated, buffered, normalised) / Pink (Voss-McCartney 7-coeff) | `NoiseGenerator` | `reset(fs)`, `nextValue()`; internal RNG, deterministic given a seed |
| `DcBlocker.hpp` | 1-pole DC blocker (coeff 0.995) | identical | `processSample`, `reset(fs)` |
| `BitMod.hpp` | floating-point bitwise XOR/AND/OR via `frexp`/`pow` mantissa ops | identical | `getOpFunc(op)` returns `float(float,float)` |
| `TapeStage.hpp` | `softClipper(x,drive,bias)`, `tapeCompressor(x,compPct)`, `ageToCenterFreq`, `ageToQ` | extracted from `DelayProcessor` | pure functions, no state |
| `TapTempo.hpp` | tap-button edge/long-press detection, tap averaging (8-tap history, 3 s timeout, 500 ms long-press = disable), host-BPM tracking, `computeEffectiveTime` | `TapTempoHandler` | clock = monotonic audio-frame counter (ms), **not** wall clock; host BPM from DPF `TimePosition`; internal authoritative tap/sync latches; **no host write-back** |
| `DubwizeEngine.hpp` | one delay voice: delay+mod read, noise inject + ducking sidechain, tape stage, delay HPF, feedback+crossfeed write, routable effects block (phase/bitcrush/decim/filters/bitmod/DC), 3 routing modes | `DelayProcessor` | `prepare(fs, maxBlock)`, `setDelayParameters`, `setEffectsParameters`, `process`, `processInputEffects`, `processNoiseOnly` — operates on `float* const* , int nCh, int nFrames` |

### 4.1 JUCE → DPF type mapping
- `juce::AudioBuffer<float>` → `float* const*` + frame/channel counts (DPF gives these in `run()`).
- `juce::SmoothedValue<…,Linear/Multiplicative>` → `SmoothedValue.hpp` reimpl.
- `juce::dsp::FastMathApproximations::tan/sin` → `DspMath::fastTan/fastSin` (exact replica).
- `juce::Decibels::gainToDecibels/decibelsToGain` → `DspMath::gainToDb/dbToGain`.
- `juce::Random` → internal `Rng` in `NoiseGenerator.hpp`.
- `juce::nextPowerOfTwo`, `jmax/jmin/jlimit`, `MathConstants` → `DspMath.hpp` helpers.
- `getState/setStateInformation` (XML) → removed; DPF auto-saves parameters.
- `JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR` → `DISTRHO_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR` (or plain).

---

## 5. DPF facade (`DubwizePlugin`)

Mirrors `PluginProcessor::processBlock` orchestration:

1. Snapshot dry buffer when `mix < 100 %`.
2. Advance the audio-frame clock by `nFrames`, run the tap-tempo / host-sync state machine (button edges from
   `tapTempoButton`, BPM from DPF `TimePosition`), update the internal tap/sync latches, then compute `effectiveTime`
   and `effectiveTime2` (with `beatMultiply`). `tapTempoButton` is expected to be driven by a control-surface button
   via a Sushi CC→parameter mapping (CC 0/1).
3. Push `DelayParams` + `EffectsParams` into the three engine instances:
   - `engine_` (normal), `ppA_` (time1, crossFeed=100 %, timeLink), `ppB_` (time2, crossFeed=100 %, timeLink).
4. Routing `INPUT` → `engine_.processInputEffects(buffer)` first.
5. `delayEnabled == false` → `engine_.processNoiseOnly(buffer)`, then dry/wet + `tanh` limiter, return.
6. Else: build ping-pong inputs (mono `(L+R)/2` on L, R silent), run all three engines, blend
   `(1-pp)*normal + pp*0.5*(ppA+ppB)`.
7. Dry/wet blend + final `tanh` limiter.

Parameter changes are diffed against a `requiresUpdate` flag (set on any `setParameterValue`), matching the JUCE
`valueTreePropertyChanged` behaviour.

### 5.1 Parameters

**~45 control parameters** (input), identical ranges/defaults/choices to `ParameterLayout.cpp`, grouped as in the
original: Delay (mix, time, feedback, toneType, tapeDrive, tapeComp, tapeAge, tapeBias, effectsRouting, beatMultiply,
pingPong, crossFeed, hold, time2, timeLink, delayEnabled), Tempo (tapTempoEnabled, tapTempoButton, hostSyncEnabled),
Modulation (modRate, modDepth, modWave, modEnabled), Noise (noiseLevel, noiseType, noiseDucking, noiseEnabled), Phase
(flipPhase), BitCrush (bcDepth), Decimator (decimReduction, decimStereoSpread, decimEnabled), HPF/LowCut (hpfCutoff,
hpfQ, hpfPosition), LPF/HighCut (lpfCutoff, lpfQ, lpfPosition), Filter options (filterGainComp, filterSoftClip,
filterEnabled), BitMod (bmLevel, bmOperation, bmOperands, bmEnabled).

**Output parameters** (`kParameterIsOutput`, read-only): `tapInterval`, `tapTimeSnapshot`, `hostSyncInterval` — the
values the JUCE version wrote back to the host for the tempo LED. Booleans get `kParameterIsBoolean`; choices get
`kParameterIsInteger` + enumeration values.

**Skew note (known minor divergence):** JUCE `NormalisableRange` skew (time/time2 0.5; tapeDrive 0.35; bcDepth 0.15;
decimReduction/cutoffs 0.25) only affects the *normalised→value* knob mapping, not the DSP. We approximate it with
`kParameterIsLogarithmic` where it helps the UI/host feel, but the DSP receives true engineering units, so **skew does
not affect the null-test** (which drives actual values).

### 5.2 `ParameterMetadata.hpp`
Shared header holding each parameter's id enum, symbol, name, range, default, and choice strings. The UI cannot call
`getParameter()` (DPF `UI` base lacks `Parameter` metadata — skill gotcha #4), so both `DubwizePlugin` and `DubwizeUI`
read ranges/choices from this single source.

---

## 6. Testing strategy

### 6.1 Unit tests (TDD, plain C++ + CTest, zero external dep)
One executable per module with concrete numerical assertions (`EXPECT_NEAR`). TDD order per module: register test →
write failing test → confirm it fails for the right reason → implement → pass → commit.

- **`fastTan`/`fastSin`:** match `juce::dsp::FastMathApproximations` reference values (hardcoded golden samples across
  the valid input range) to ≤ 1e-6.
- **SmoothedValue:** linear ramp reaches target in `fs*sec` steps; multiplicative ramp geometric; `isSmoothing`
  toggles correctly.
- **CircularBuffer:** integer read returns exact written sample; fractional read of a known ramp matches Hermite
  formula; wrap-around correct at power-of-two boundary.
- **SvfFilter:** LP magnitude ≈ 0 dB in passband, < −40 dB an octave above fc; HP symmetric; BP peak at fc; gain-comp
  reduces resonant peak; matches `StaticVASVFilter` reference output for a fixed coeff set.
- **Lfo:** sin/tri period correct; unipolar in [0, depth]; bipolar in [−depth/2, +depth/2]; polyBLEP continuity.
- **NoiseGenerator:** white mean ≈ 0 / bounded; pink spectral slope ≈ −3 dB/oct (coarse); brownian bounded by
  normalisation; output finite (no NaN).
- **TapeStage:** softClipper unity when drive≈0; monotonic; bounded; tapeCompressor unity below threshold, ratio
  applied above; age→fc decreasing, age→Q decreasing.
- **BitMod:** XOR/AND/OR against hand-computed mantissa examples; `None` is pass-through.
- **TapTempo:** with taps fed at known frame-clock timestamps, N taps → averaged interval; >3 s gap resets history;
  long-press (>500 ms held) disables; host BPM → interval = 60000/bpm. Test drives the frame clock directly (no wall
  clock), making it deterministic.
- **DubwizeEngine (integration):** unity impulse → first echo at `time` samples with amplitude ≈ feedback;
  `delayEnabled=false` + noise off → near-silence; no NaN across a noise-input block in every routing mode.

### 6.2 Null-test vs JUCE original
- Fixtures: `generate_input.py` (pink noise + log sweep, 10 s stereo 48 kHz, pure stdlib).
- Harness: `null_test_vs_juce.sh` (carla-single by default), `compare_wavs.py` reports peak/RMS dB.
- **Config:** `noiseEnabled = false` for every null-test preset (the noise path is non-deterministic — §6.4). All
  other features exercised: default preset + a tape/feedback stress preset + a bitcrush/decim/bitmod preset + a
  filter-sweep preset.
- **Acceptance: ≤ −80 dB peak residual** (fast-math replicated bit-for-bit makes this attainable). Relaxable to
  −60 dB per-preset only with a documented numerical reason.
- Isolation aid: per-module debug taps behind a compile flag (never committed).

### 6.3 Acceptance criteria (port "done")
- All DSP unit tests pass on host.
- Null-test residual ≤ −80 dB peak (noise off), or documented relaxation.
- Headless VST3 (UI=OFF) < 1 MB on host.
- Cross-built ARM64 VST3 loads in Sushi on Bela without errors.
- Sushi RSS delta with dubwize-echo-dpf < 50 % of the delta the JUCE build would impose (or documented actual ratio).

### 6.4 Noise determinism (explicit limitation)
`juce::Random` is non-deterministic-seeded and is **not** replicated bit-for-bit. Our `NoiseGenerator` reproduces the
*algorithms* (white uniform, leaky-integrated brownian with 0.95 pole + normalisation, 7-coefficient pink) so the noise
is statistically/perceptually equivalent, but individual samples differ. Therefore the noise path is **excluded from
the null-test** and validated only by its statistical unit tests.

---

## 7. Optional NanoVG UI (`DubwizeUI`, `DUBWIZE_BUILD_UI=ON`)

Desktop-only debug UI exposing **all** control parameters (matching the original's surface), laid out as a labelled
knob/toggle/selector grid grouped by section (Delay, Tempo, Mod, Noise, Effects, Filters, BitMod). Reads ranges/choices
from `ParameterMetadata.hpp`. Requires `DISTRHO_UI_USE_NANOVG 1` and `DISTRHO_PLUGIN_HAS_UI=1` pushed via CMake
(skill gotchas #2, #3). Not built for Bela.

---

## 8. Build configuration

`CMakeLists.txt` follows the skill template: `DUBWIZE_BUILD_UI` (default ON for desktop, passed OFF by the cross-build
wrapper), `DUBWIZE_BUILD_TESTS` (default ON). `dpf_add_plugin(Dubwize TARGETS vst3 lv2 …)` with UI sources +
`DISTRHO_PLUGIN_HAS_UI=1` only when UI is enabled. `DistrhoPluginInfo.h`: brand "Nexus", name "Dubwize",
URI/CLAP id under `fr.nexus.dubwize`, 2 in / 2 out, RT-safe, `DISTRHO_UI_USE_NANOVG 1`.

---

## 9. Known risks / watch-items (from skill gotchas)
1. `git submodule update --init --recursive` after adding `dpf/` (else `pugl/pugl.h` not found).
2. `setType()`-style coeff staleness — our SVF recomputes coeffs on every param change (`calcCoeffs`), preserved.
3. Anti-overlap / mutated-local bugs — N/A here (no Linkwitz-Riley), but the noise-ducking sidechain reuses
   pre-modification `inputSidechain` exactly as the original; replicate operand order carefully in `applyEffects`
   (dry/preFx/postFx operands).
4. `getSampleRate()` only valid from `activate()` — engines `prepare()` called there, not in ctor.
5. Fast-math `tan` degrades near Nyquist exactly as JUCE's does — replicating it keeps behaviour identical (a feature,
   not a bug, for the null-test).
```
