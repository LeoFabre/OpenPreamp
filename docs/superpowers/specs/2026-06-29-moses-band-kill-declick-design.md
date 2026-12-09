# Moses band kill/solo de-click ramp

**Date:** 2026-06-29
**Status:** Design approved, pending spec review
**Scope:** `native-preamp/dsp/MultibandCompressor.hpp` (internal only)

## Problem

Toggling a Moses per-band **kill** (`MOSES_BAND1..4_KILL`) or **listen/solo**
produces an audible click/pop. In `MultibandCompressor::process` (mix stage,
step 3), each band is summed with a hard per-band factor `bandEnable[b] ∈ {0, 1}`:

```cpp
const bool enabled = !kill_[b] && !(anyListen && !listen_[b]);
bandEnable[b] = enabled ? 1.f : 0.f;
...
acc += bandEnable[b] * bandBuf_[b][s][c];
```

On toggle this factor jumps 1↔0 within a single sample — a step discontinuity in
the output, heard as a click. The kill and listen decisions share this same
`bandEnable` path, so both click.

## Fix

Replace the hard `bandEnable[b]` with a per-band **smoothed gain** that ramps
**linearly** toward its 0/1 target over a fixed **3 ms** wall-clock time. Linear
(not one-pole) so the gain reaches the target exactly — a one-pole is asymptotic
and never quite hits 0, leaving a residual leak on a killed band.

All changes are confined to `native-preamp/dsp/MultibandCompressor.hpp`. No
parameter IDs, public setters (`setBandKill`/`setBandListen`), `InputCore`
dispatch, or webapp code change.

### 1. New state

```cpp
static constexpr float kEnableRampMs = 3.f;   // de-click time, sample-rate-independent
std::array<float, kNumBands> enableGain_ {1.f, 1.f, 1.f, 1.f};  // persists across blocks
float enableStep_ = 0.f;                       // per-sample linear increment, derived from SR
```

### 2. Sample-rate independence (explicit requirement)

`enableStep_` is **always derived** from the active sample rate — never hardcoded.
It is computed in `prepare()`:

```cpp
enableStep_ = 1000.f / (kEnableRampMs * sampleRate_);
```

`prepare(sampleRate, …)` is the **only** sample-rate entry point in this class
(verified: no `setSampleRate()` exists; the envelope followers and splitter are
also re-prepared here). Any sample-rate change re-runs `prepare()`, so the ramp
stays a constant 3 ms wall-clock at every rate:

- 44.1 kHz → step ≈ 0.00756/sample (~132 samples)
- 48 kHz  → step ≈ 0.00694/sample (~144 samples)
- 96 kHz  → step ≈ 0.00347/sample (~288 samples)

### 3. Restructured mix loop

The current loop is channel-outer / sample-inner. The ramp must advance exactly
**once per sample** (advancing inside a channel loop would double-step it on
stereo), so the loop is reordered to sample-outer / channel-inner:

```cpp
// loop-invariant 0/1 targets (kill + listen), computed once per block as today
std::array<float, kNumBands> bandTarget;
for (int b = 0; b < kNumBands; ++b) {
    const bool enabled = !kill_[b] && !(anyListen && !listen_[b]);
    bandTarget[b] = enabled ? 1.f : 0.f;
}

for (std::size_t s = 0; s < n; ++s) {
    for (int b = 0; b < kNumBands; ++b) {       // advance ramp toward target, clamped
        const float g = enableGain_[b], t = bandTarget[b];
        enableGain_[b] = (g < t) ? std::min(g + enableStep_, t)
                                 : std::max(g - enableStep_, t);
    }
    for (std::size_t c = 0; c < numChannels_; ++c) {
        float acc = 0.f;
        for (int b = 0; b < kNumBands; ++b)
            acc += enableGain_[b] * bandBuf_[b][s][c];
        out[c][s] = acc;
    }
}
```

### 4. reset()

`reset()` snaps `enableGain_` back to `{1,1,1,1}` (transport reset / re-prepare
should not ramp from a stale value).

### 5. Metering (step 4)

The per-band output peak metering keeps using the **hard** `bandTarget[b]`
(the renamed `bandEnable`), so a killed/un-soloed band still meters 0 immediately.
VU exactness during the 3 ms toggle transient is irrelevant for ballistics, and
this preserves the existing "killed band → 0 meter" contract.

## Verification

- **Host A/B regression gate** (`tools/`, see *dsp-optim-test-pipeline*): with no
  toggle during the run, `enableGain_` stays pinned at its target, so the mix sum
  is bit-identical to the current hard-mask output. This must pass.
- **Cost:** 4 compares + 4 min/max + 4 stores per sample. Negligible. Per
  *mac-cannot-bench-neon-a53*, the meaningful perf check is the on-device underrun
  soak (`nexus-utils/bench-native.sh` + `soak-matrix.sh`), not the Mac.
- **Audible check:** toggle each band kill and solo on-device while audio plays —
  no click, switch still feels instantaneous.

## Out of scope

- No change to `MOSES_BYPASS` (whole-Moses bypass; ramped elsewhere/separately).
- No webapp, param-ID, or interface changes.
- Ramp shape fixed at linear 3 ms; not exposed as a parameter (YAGNI).
