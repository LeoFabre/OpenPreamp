# Native Preamp — Phase 1 Result

**Date:** 2026-06-17
**Branch:** `tooling/bela-rt-diagnostics`
**Plan:** `docs/superpowers/plans/2026-06-17-native-preamp-phase1.md`

## What was built
The full **dry-critical graph**, added one stage at a time and re-soaked at p16 after each
(add-and-measure). All DSP reused from the existing plugins (vendored header-only into
`native-preamp/dsp/`): NXStrip strips, Moses `MultibandCompressor`, BigKnob `BigKnobDsp`,
and the EQ13 13-band master EQ (extracted from `eq13-dpf` into `dsp/MasterEq.h`).

Graph in `render()` (block-chained through stack buffers, all on the Bela RT thread):
```
inputs a/b/c/d → 4 NXStrip EQ → dry sum
  + BigKnob punch (folded into dry)        → Moses multiband → mosL/R
  subroar branch: dry sum → NXStrip LP+Sat → NXStrip HP → roar
  master = mos + roar → MasterEq (13-band) → out
```
(FX sends echo/grain/verb are Phase 2.)

## Per-stage soak results (150 s each @ 44100 Hz, Bela `underrunCount`)

| Stage added | commit | p16 underruns/s | p32 underruns/s |
|---|---|---|---|
| Phase 0: 4 input strips | a85334a | 0.000 | 0.000 |
| + Moses multiband (heaviest) | 1aaf5b6 | **0.000** | 0.000 |
| + subroar sat (LP+Sat → HP) | 4743b55 | **0.000** | 0.000 |
| + BigKnob punch | cdab556 | **0.000** | 0.000 |
| + EQ13 master (13-band) — **full dry graph** | e7afcb2 | **0.000** | 0.000 |

Reference: sushi (full graph, master+Moses-SIMD) at p32 ≈ **1.2/s**, and **cannot run below p32**.

## Verdict: **GO** to Phase 2

The entire dry-critical chain — including Moses (the single heaviest processor, which the
reference native dub-preamp doesn't even have) and the 13-band master EQ — runs with **zero
underruns at p16 (0.33 ms budget)**. Every incremental add stayed at 0/s; no stage moved the
needle. The native lean architecture has large headroom for the dry path at half the smallest
block size sushi can run.

## Phase 2 = the real remaining risk
Phase 2 adds the **time-based FX**: Dubwize echo, Freeverb reverb, Graindr granular,
SampleTower sampler, Siren. These carry **large delay/reverb/sample buffers** that are big by
nature and DRAM-resident — this is where shared-cache/bus pressure on the AM62 could finally
appear (it exists in sushi too, and is orthogonal to native-vs-sushi). The add-and-measure
discipline continues: add each FX, re-soak at p16, and if/when underruns appear, the culprit
stage and its buffer access pattern are pinpointed. The dry path is proven; the FX load is the
open question.

## Next: Phase 2 plan
Write `docs/superpowers/plans/2026-06-17-native-preamp-phase2.md` — vendor + integrate the FX
DSP (Dubwize/Freeverb/Graindr/SampleTower/Siren), wire the send/return fan-out as float math,
add each FX one at a time, re-soak at p16 after each. The sampler (SampleTower) and reverb are
the heaviest-memory candidates — add them last and watch the cache pressure.
