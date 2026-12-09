# Desktop audio verification harness — design

**Date:** 2026-07-23
**Status:** approved (Leo), implementing
**Motivation:** The desktop JUCE port's "FX loop audible via internal loopback" gate is a **manual
listen** (7.1 AC10, 7.3 audio proof) that blocks story after story and will keep recurring. It is a
**presence/routing** check — binary and measurable — so it should be automated. This harness removes
the ear from the *presence* and *regression* classes of check; **voicing stays manual, by design**
(memory `dsp-curves-settled-by-ear`).

## Scope

| Class | What it asks | Here? |
|-------|--------------|-------|
| 1 — Presence/routing | "Is the FX loop audible at all? right channels? loop closed?" | ✅ automated, PASS/FAIL |
| 2 — Regression | "Did this change alter the render unintentionally?" | ✅ automated, signature+tolerance |
| 3 — Voicing/quality | "Does it *sound good*?" | ❌ stays an ear A/B — out of scope, on purpose |

The tool proves the loop is **closed** and the render has not **drifted** past tolerance. It does
**not** judge taste. New voicing decisions still get an ear audition (`tools/audition/`).

## Architecture — one extracted seam, two consumers

Today the per-callback host work (sub-blocking to `kMaxBlock`, `gather`/`scatter`, mono-fold, clear)
lives **inside** `MainComponent::getNextAudioBlock` — uncompilable by any `native_*` harness (which is
exactly why the 7.3 loopback splice bug went uncaught). Extract it:

```
native-preamp/host/DesktopHostProcess.h      (NEW, header-only, platform-free, no JUCE)
  nxhost::kMaxDevCh = 32                       (moved here → single source of truth)
  void processDeviceBuffer(InputCore& core, Patchbay& pb,
                           float* const* devChans, int nCh, int numFrames,
                           int numInputs, int numOutputs) noexcept
```

`devChans[c]` is both the input read and the output write for channel `c` (duplex, in-place), exactly
like a real `juce::AudioBuffer`. The function is a **byte-for-byte lift** of the current sub-block loop.

Two consumers of the one seam:
- **`MainComponent::getNextAudioBlock`** becomes a thin adapter: extract channel base pointers from the
  JUCE buffer, call `processDeviceBuffer`. **Zero behaviour change in prod.** `MainComponent::kMaxDevCh`
  becomes an alias of `nxhost::kMaxDevCh` (selector limit + JSON validation keep their references).
- **`tools/regression/native_desktop_render_test.cpp`** drives `processDeviceBuffer` with the **real**
  `InputCore` + a `Patchbay`, synthetic device buffers, no JUCE/device. Auto-globs into
  `build-tests.sh run-all` (runs under qemu-aarch64 — the real NEON path).

`render.cpp` (Bela) is **untouched** — it never used the desktop patchbay/loopback; stays bit-exact
(7.1 AC2/AC3 preserved). The extraction also closes the host-routing coverage gap the 7.3 review flagged.

## Presence assertion (type 1) — single-variable control

Drive the **same** input burst through `processDeviceBuffer` twice, changing exactly one thing — the
loop closed vs open (memory `ab-tests-need-a-single-variable-control`):

- **WITH loop:** `ChannelMap::desktopStereoDefault()` (FX A/B send → `LOOP_A/B` → FX A/B return).
- **WITHOUT loop:** same map, FX-return inputs forced to `SrcKind::Silence` (loop broken).

Setup mirrors `native_fx_loop_test`: kill dry/moses sends (`SENDS_*_G5=0`), mute always-on generators
(`SAMPLER_GAIN=0`, `SIREN_VOLUME=0`), drive input A → FX A send (`SENDS_A_G6=1`), FX return strip at
`defaultNorm(FXA_STRIP_GAIN)` (0 dB). Broadband noise burst (the return-strip HP rejects DC). Warm
~6000 blocks so the slow send-gain smoother settles, then measure a steady-state window.

Asserts:
1. **WITH loop → master non-silent** (the FX loop is audible).
2. **WITHOUT loop → master silent** (proves it is the loop, not another path — the control).
3. Right device channels carry it; unrouted device outputs are zero.

Exact one-block latency stays pinned in `native_patchbay_test` (stub isolates the ring); through the
full engine, filter group delay confounds a sample-exact latency claim, so it is not re-derived here.

## Regression signature (type 2) — committed golden + tolerance

For a fixed deterministic vector (fixed input + WITH-loop map + fixed FX params), compute a compact
signature of the rendered master:

```
{ masterRmsL, masterRmsR, loopRms, centroidHz }
   loopRms   = rms(withMaster − withoutMaster)   // the loop's audible contribution
   centroidHz = spectral centroid of master L    // tonal-drift catcher
```

Compared to a committed golden with **tolerance** (`rms ±2 %`, `loopRms ±3 %`, `centroid ±3 %`).
Golden lives at `tools/regression/golden/desktop_render_golden.json` (lean, no WAV in the repo), read
at startup relative to CWD (= repo root under `build-tests.sh`; overridable via `NEXUS_GOLDEN_DIR`).
`NEXUS_BLESS=1` rewrites the golden on an intentional change. Golden is blessed on aarch64/qemu (the
gate target); tolerance absorbs x86↔NEON FP drift for local dev runs — the reason signature+tolerance
beats sample-exact (a one-ulp refactor must not force a re-listen).

## Test vectors (one file, auto-globbed)

| # | Vector | Proves | Class |
|---|--------|--------|-------|
| 1 | Burst → FX-routed input, 2-in/2-out, WITH vs WITHOUT loop | Loop audible + control silent | Presence |
| 2 | Fixed deterministic signal, WITH loop, FX params frozen | Signature vs golden | Regression |
| 3 | 1-output device | Mono-fold `0.5·(L+R)` present, R not dropped | Presence |
| 4 | 480-frame buffer (non-128-multiple) | No splice on the real host path | Presence |

## Process integration

The story "manual audio listen" gate for **routing/presence** stories becomes "`native_desktop_render_test`
green in `run-all`". Voicing gates keep their ear audition. Update the 7.1/7.3 gate notes accordingly.

## Non-goals (YAGNI)

- No virtual audio device (BlackHole/VB-Cable) — flaky, per-OS, out of `run-all`.
- No sample-exact WAV goldens — too brittle across arch/refactor.
- No quality/voicing judgement — an ear keeps that.
