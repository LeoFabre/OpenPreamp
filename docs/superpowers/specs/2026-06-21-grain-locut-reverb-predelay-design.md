# Grain delay low-cut + reverb predelay

**Date:** 2026-06-21
**Branches:** superproject `feat/grain-locut-reverb-predelay` (off master @7f05b25);
frontend submodule `feat/grain-reverb-ui-knobs` (off b34324c — the combined
BigKnob + v2-modules tip that carries the v2 Grain/Reverb module components).
**Worktree:** `~/src/nexus-preamp.grain-wt` (isolated from the
concurrent agents working the shared workdir and `feat/v2-modules`).

## Goal

Two independent DSP additions to the native engine, exposed through the bridge and webapp:

1. **Grain delay low-cut** — a high-pass filter on the grain delay output, placed
   immediately *before* the existing "High Cut" (the Shimmer Hi Cut low-pass).
2. **Reverb predelay** — a delay between the reverb send input and the Freeverb
   `revmodel`, so the wet tail starts later than the dry signal.

Both default to transparent (low-cut at 20 Hz, predelay at 0 ms) so existing patches
and full-state snapshots are behaviourally unchanged.

## Background — current signal paths

**Grain delay** (`native-preamp/dsp/graindr/GranularPitchShifter.hpp`): in
`processOutputBuffers()` the regenerated grain sum `sumOut` runs through an optional
analog soft-clip + bandpass, then `fdbkLpf.processSample(sumOut)` — a smoothed
`VASVFilter` in low-pass mode. That `fdbkLpf` is the webapp **"High Cut"** knob
(`GRAINDR_SHIMMER_HI_CUT`, 20–22000 Hz). The result feeds both the delay output and
the shimmer feedback, so it is effectively the module's output tone control.

**Reverb** (`native-preamp/InputCore.h`): the verb-send bus → `verbInStrip_` (HP+LP)
→ `verbInA` → `reverb_.processreplace(verbInA, verbInA, vL, vR, …)` → `verbOutStrip{L,R}_`.
`revmodel` is the classic Jezar Freeverb (8 combs + 4 allpasses per channel). The
reverb input is mono (`verbInA` used for both L and R).

Param value conversions live in `native-preamp/Params.h` (`namespace param_conv`,
`lerp`-based). The bridge mirrors them for display in
`webapp/backend/src/sushi_compat.rs` (`domain_to_value` / `format_domain`) keyed by
`DomainKind`, and declares processor params in `webapp/backend/src/graph_model.rs`.
The engine's `InputCore::defaultNorm()` switch is `-Wswitch`-protected — **every new
`ParamId` must get a case** or the build fails (this guard exists because a missing
default once desynced the param table to silent −54 dB; see the
`native-preamp-kdefaultnorm-positional` memory).

## Design

### 1. Grain delay low-cut

A second smoothed `VASVFilter` (`grainLoCut_`) in **high-pass mode** (`hpfMix = 1.0`,
all other mixes 0), inside `GranularPitchShifter`, applied to `sumOut` one line before
the existing `fdbkLpf`:

```cpp
sumOut = grainLoCut_.processSample(sumOut);   // NEW: low cut (high-pass)
sumOut = fdbkLpf.processSample(sumOut);        // existing: high cut (low-pass)
```

- **Member:** `VASVFilter grainLoCut_;` — reset in `reset()` (`grainLoCut_.reset(fs)`),
  initialized as HP via `setParameters(20.f, 0.707f, /*bpf*/0, /*bsf*/0, /*hpf*/1, /*lpf*/0)`.
- **Param threading:** add a `grainLoCut_Hz` argument to
  `GranularPitchShifter::setParameters(...)` and to
  `PitchShifterContainer::setPs1Parameters(...)`, set as
  `grainLoCut_.setParameters(grainLoCut_Hz, 0.707f, 0,0,1,0)` (same Q convention as the
  existing hi-cut).
- **Range / default:** 20 Hz – 2 kHz, default **20 Hz** (transparent). Q fixed at
  0.707 (Butterworth), matching the hi-cut.

`VASVFilter::processSample` is one biquad-equivalent SVF step per sample — the same cost
as the existing `fdbkLpf`, on the mono grain bus only. Negligible RT impact, but it
will be confirmed by the device soak (see Verification).

### 2. Reverb predelay

A mono predelay applied to `verbInA` between `verbInStrip_` and `reverb_.processreplace`
in `InputCore.h`. Implemented as a fixed-size circular buffer member of `InputCore`
(not inside `revmodel`, keeping the public-domain Freeverb code untouched and the
predelay reusable/independent):

- **Buffer:** `float vbPredelayBuf_[kVbPredelayMax];` where
  `kVbPredelayMax = ceil(0.5 s * 48000) + 1 = 24001` (~94 KB — acceptable; RAM is
  borderline but this is one mono buffer). Sized for the max rate the engine runs (48 kHz).
- **State:** write index `vbPredelayWrite_`, and a smoothed delay length in samples
  (reuse the engine's existing smoothing idiom; target = `predelayMs * fs / 1000`).
- **`reset()`:** zero the whole buffer and the write index (mirrors `revmodel::mute()`
  — no startup garbage), recompute max samples from `fs`.
- **Per-block, before `processreplace`:** for each frame, push `verbInA[i]` into the
  ring and read back the delayed sample at the (smoothed, clamped) delay offset, writing
  it back into `verbInA[i]` in place. At delay 0 the read returns the just-written
  sample → bit-identical to today.
- **Range / default:** 0 – 500 ms, default **0 ms**.

Delay-length smoothing avoids zipper/pitch artifacts when the knob moves; a simple
linear ramp on the read offset is sufficient (the reverb tail masks minor interpolation
error). Read uses integer-sample delay with no fractional interpolation at first cut;
if knob sweeps audibly click, escalate to linear interpolation — noted as a follow-up,
not required for v1 since predelay is normally set-and-forget.

### 3. Param plumbing (all layers, kept in sync)

**`native-preamp/Params.h`:**
- Enum: add `GRAINDR_LOW_CUT` (after `GRAINDR_MOD_WAVE`, end of grain block) and
  `REVERB_PREDELAY` (after `REVERB_DAMP`/`REVERB_WIDTH`, reverb block).
- `param_conv`: `inline float toGrainLowCut(float n){ return lerp(n, 20.f, 2000.f); }`
  and `inline float toReverbPredelayMs(float n){ return lerp(n, 0.f, 500.f); }`.

**`native-preamp/InputCore.h`:**
- `defaultNorm()`: `case P::GRAINDR_LOW_CUT: return 0.f;` (→ 20 Hz) and
  `case P::REVERB_PREDELAY: return 0.f;` (→ 0 ms).
- `set()` handler: `case P::GRAINDR_LOW_CUT: grainP_.loCut = toGrainLowCut(norm01);
  grainDirty_ = true; break;` and
  `case P::REVERB_PREDELAY: vbPredelayTargetSmpls_ = toReverbPredelayMs(norm01) * fs_ * 0.001f; break;`
- Add `loCut` to the grain param struct and pass it through the
  `setPs1Parameters(...)` call in the `grainDirty_` flush.
- Add the predelay members, `reset()` zeroing, and the per-block in-place predelay
  loop before `reverb_.processreplace`.

**`webapp/backend/src/graph_model.rs`:**
- `Graindr` proc: `p_dk(14, "Grain Lo Cut", "Hz", 0.0, E::GRAINDR_LOW_CUT, DomainKind::GrainLowCutHz)`.
- `reverb_processor` proc: `p_dk(5, "predelay", "ms", 0.0, E::REVERB_PREDELAY, DomainKind::ReverbPredelayMs)`.
- New `DomainKind` variants `GrainLowCutHz` and `ReverbPredelayMs`.

**`webapp/backend/src/sushi_compat.rs`:**
- `domain_to_value`: `GrainLowCutHz => lerp(norm, 20.0, 2000.0)`,
  `ReverbPredelayMs => lerp(norm, 0.0, 500.0)` (mirror the engine exactly).
- `format_domain`: matching arms (Hz / ms display).

**Engine-id codegen (no manual bridge edit):** the bridge's `engine_id` module (`E::…`)
is **generated at build time** by `webapp/backend/build.rs`, which parses the
`enum class ParamId` in `native-preamp/Params.h` (`cargo:rerun-if-changed`). Adding the
two enum entries to `Params.h` therefore makes `E::GRAINDR_LOW_CUT` and
`E::REVERB_PREDELAY` exist automatically — `graph_model.rs` just references them. Because
the bridge cross-builds on the VPS from an rsync'd workdir (`vps-nexus-preamp-not-a-clone`
memory), the **updated `Params.h` must reach the VPS before the bridge build**, or the
codegen emits stale ids.

**Frontend submodule (`feat/grain-reverb-ui-knobs`):**
- `GrainDelayContents.tsx`: add a `ParameterKnob` labelled **"Low Cut"**, theme `stone`,
  `processorName={GRAIN_PROC_NAME}`, `parameterName={'Grain Lo Cut'}`, placed
  immediately before the existing "High Cut" knob.
- `ReverbContents.tsx`: add a `ParameterKnob` labelled **"Predelay"**, theme `stone`,
  `processorName={REVERB_PROC_NAME}`, `parameterName={'predelay'}`, placed near the
  start of the reverb knob row (before Damping, conceptually pre-reverb).

### Ordering / compatibility note

Appending the new enum ids at the **end of their respective blocks** is required so the
positional relationship with the bridge's engine-id enum and any persisted full-state
snapshots stays stable. The bridge param index (`14` for Graindr, `5` for reverb) is the
processor-local param position and must match the order the engine reports params in
GetFullState — verify against the existing `graph_model.rs` unit tests
(`reverb_processor_room_size_engine_id`-style) and add equivalents for the two new params.

## Verification

1. **Host A/B regression gate** (`tools/`, see `dsp-optim-test-pipeline` memory): confirm
   the grain path is **bit-identical** to baseline when Low Cut = 20 Hz (default) — the
   new HP at 20 Hz should be near-transparent; document any tiny delta and confirm it is
   the expected 20 Hz HP response, not a wiring bug. Confirm the reverb path is
   bit-identical at predelay = 0 ms.
2. **Audible checks** (host harness or device): low-cut sweep removes lows from the grain
   wet without affecting the dry; predelay sweep opens a clear gap before the reverb tail.
3. **Device build + underrun soak** (`nexus-utils/bench.sh` + `soak-matrix.sh`, per
   `device-underrun-soak-harness` memory): the native engine must stay **0 underruns** at
   `-p16` with the new filters/buffer active. Non-negotiable (`never-accept-live-glitch`).
4. **Bridge GetFullState**: the two new params appear with correct engine ids, defaults,
   and domain display (verify the cross-built binary from the VPS volume, not a stale host
   `target/` — see `vps-bridge-binary-in-volume` memory).
5. **SPA redeploy**: rebuild + deploy the SPA after the frontend change
   (`spa-redeploy-after-frontend-changes` memory) — a stale bundle silently breaks refresh.

## Out of scope

- Fractional-sample interpolation on the predelay read (follow-up only if sweeps click).
- Per-channel (stereo) predelay — reverb input is mono by design.
- Resonance/Q control on the grain low-cut (fixed Butterworth, like the hi-cut).
- Merging the branches back / cross-branch coordination with the other agents — handled
  separately at finish time (`bigknob-redesign-branch-tangle` memory: re-ask the user
  before disentangling/merging).
