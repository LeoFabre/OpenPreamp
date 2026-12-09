# Native Preamp — Phase 0 Result

**Date:** 2026-06-17
**Branch:** `tooling/bela-rt-diagnostics`
**Plan:** `docs/superpowers/plans/2026-06-17-native-preamp-phase0.md`

## What was built
A standalone native Bela project (`native-preamp/`), built on-device with Bela's own
toolchain (`make -C /root/Bela PROJECT=native-preamp`, g++, links libbela — no Docker,
no sushi, no VST3). Flat `render()` loop: read 4 physical inputs → 4 reused
`nxstrip::Strip` EQ instances (block-based, EQ-flat 0 dB, vendored from
`plugins/nxstrip-dpf/dsp/`) → sum to stereo master. Instrumented to report Bela's
cumulative `context->underrunCount`. Host parity test proves the reused Strip wiring is
bit-identical to the reference (maxErr = 0).

**Scope:** strips-only. No Moses, no subroar/filter, no time-FX, no gRPC — those are Phases 1-4.

## Measurements (each soak 150 s @ 44100 Hz, underruns read from Bela's counter)

| Config | Period | underruns/s |
|---|---|---|
| **native-preamp** | **p16 (0.36 ms)** | **0.000** (3 reps + independent 90 s = 0/0/0/0) |
| native-preamp | p32 (0.73 ms) | 0.000 (3 reps) |
| sushi (full graph, current best: master + Moses SIMD) | p32 | ~1.2 /s |
| sushi | p16 | N/A — sushi chunk-32 build cannot run below p32 |

p16 confirmed genuinely engaged: Bela reports `period size 16` / `audioFrames: 16`;
block counter advanced at ~2733–2756 blocks/s (= 44100/16), i.e. not floored.

## Verdict: **GO** to Phase 1

The Bela native audio path sustains the input-strip DSP at **p16 with zero underruns**,
at half the smallest block size sushi can even run, over repeated 150 s soaks. This
validates the cache-resident/native premise: the underrun problem is sushi's large,
scattered, DRAM-bound working set — not the raw DSP compute (which is tiny). A lean
native binary with a small cache-resident working set dodges the AM62 memory-bus stall
episodes entirely.

## Important caveat for Phase 1
Phase 0 is the **lightest** load (4 EQ strips only). Phase 1 adds the real weight:
Moses (the single heaviest processor), subroar sat, BigKnob punch, master EQ, and the
per-input send fan-out. The p16 headroom **must be re-measured** as each is added — the
add-and-measure discipline pinpoints exactly which DSP, if any, threatens p16. But the
two things Phase 0 set out to prove are proven: (1) the Bela-native runtime sustains p16,
and (2) the reused DSP integrates correctly and cheaply.

## Next: Phase 1 plan
Write `docs/superpowers/plans/2026-06-17-native-preamp-phase1.md` — add Moses + dry graph
(parallel send fan-out as plain float math) + master EQ, re-measure at p16. Note the
NXStrip/Moses DSP is **block-based** (`process(in, out, frames)`), so the chain is
block-chained through small stack buffers (still cache-resident — the working set, not
the per-sample-vs-block pattern, is what matters).
