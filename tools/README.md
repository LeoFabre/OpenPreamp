# nexus-preamp DSP tooling

**Status 2026-07-19 — the DPF fidelity A/B pipeline has been removed.** It A/B-ed the native DSP
against the DPF VST3 plugins under `plugins/`, and `plugins/` was deleted from the tree when Sushi/DPF
were dropped from the stack. The scripts had therefore been dead code ever since. Deleted:
`regression/{run_all,ab,render_ladder,render_wav}.sh`, `regression/render_*.cpp`, `render_main.hpp`,
`wav_io.hpp`, `bench/perf.sh`, and everything `hamburger` (its DSP never came across to the native
engine). Recover them from git history if a fidelity A/B against DPF is ever needed again — that
requires restoring `plugins/` first.

## The live gates

Two, and only two. Both are mandatory for any DSP or RT change (architecture spine, AD-19).

**1. Host regression — `tools/crossbuild/build-tests.sh run-all`**

Cross-compiles every `tools/regression/native_*.cpp` to aarch64 (clang-15) and runs them under
qemu, off-device. Use this instead of compiling on the Bela: `-O2` full-engine compiles OOM-thrash the
442 MB box.

```bash
tools/crossbuild/build-tests.sh run-all                     # the whole gate
tools/crossbuild/build-tests.sh tools/regression/native_fx_loop_test.cpp   # one test
```

These tests link the header-only DSP + freeverb + sampletower directly — no Bela core, no DPF. They
are the source of truth for engine behaviour. `native_fx_capture` / `native_fx_isolate` are manual
capture/analysis tools (they take CLI args), excluded from `run-all`.

`native_control_server_test` is **also excluded, for a different reason**: it hangs forever under
qemu-aarch64. Not a product bug — the same source is ALL PASS built natively on x86-64 Linux and ALL
PASS on Windows, so real aarch64 Linux (the Bela) is not implicated; it is qemu-user's socket/thread
emulation not reproducing `close()`-unblocks-`accept()`. **Run it on a desktop OS instead**, which is
what `tools/regression/win-tests/` exists for:

```bash
cmake -S tools/regression/win-tests -B tools/regression/win-tests/build -DCMAKE_BUILD_TYPE=Release
cmake --build tools/regression/win-tests/build --config Release
./tools/regression/win-tests/build/Release/native_control_server_test    # .exe on Windows
```

Worth knowing because it sorts FIRST: while it was in the loop (2026-07-28 → 2026-07-29) `run-all`
blocked on it rather than failing, so the gate produced no output at all.

**2. On-device soak — 0 underruns, non-negotiable**

```bash
ssh root@bela.local '~/nexus-utils/stop-native.sh'
# scp changed sources → make -C /root/Bela PROJECT=native-preamp
ssh root@bela.local '~/nexus-utils/start-native.sh'
# watch underrunCount / maxUs in /dev/shm/native-preamp.log
```

Budget at 44.1 kHz `-p16` is **363 µs**. Story 1.2 measured `maxUs = 268`. Never ship a non-zero
underrun rate. Bench on the A53, never on a Mac — on-device GCC does not auto-vectorize like clang/M1,
so host numbers mislead.

## What's left in here

- `common/harness_<plugin>.hpp` — uniform interface (`Engine`, `prepare`, `applyPreset`,
  `presetNames`, `render`) over moses / dubwize / graindr / sampletower / bigknob.
- `bench/bench_<plugin>.cpp` + `bench_main.hpp` + `bench_common.hpp` — the per-plugin timing drivers
  (`ns/sample`, `xRT`). **Repointable but not currently wired**: the harnesses include their DSP by
  bare name, and they are spread across three directories — only two sit directly in
  `native-preamp/dsp/`:
  | header | lives in |
  | --- | --- |
  | `BigKnobDsp.hpp`, `MultibandCompressor.hpp` | `native-preamp/dsp/` |
  | `PitchShifterContainer.hpp` | `native-preamp/dsp/graindr/` |
  | `DubwizeEngine.hpp` | `native-preamp/dsp/dubwize/` |
  | `Sampler.hpp` | `native-preamp/dsp/sampletower/` |

  So reviving them needs **four** `-I` paths, not one. (This list previously claimed all five were
  in `native-preamp/dsp/` — corrected by the story-1.3 code review, 2026-07-19.)
  Their old runner (`perf.sh`) was
  deleted because it did `git worktree` inside `plugins/`. If you need per-effect timings (e.g. to
  cost a new FX instance before committing to it), reviving this is a small job.
- `regression/native_*.cpp` — the live tests. `test_signal.hpp` (namespace `testsig`), `dump.hpp`,
  `float_compare.py`, `fx_spectral.py` support them.
- `crossbuild/` — the off-device aarch64 build (engine + host tests). See its README.
- `ab_listen.html` — standalone multitrack A/B listening page; feed it any two WAVs. Kept because it
  has no dependency on the deleted pipeline.
- `nexus-timings/`, `ctrl-send-test.py` — ad-hoc instrumentation.

## Lessons worth keeping from the retired pipeline

- **Per-function unit tests are not sufficient for stateful / feedback DSP.** The old pipeline caught a
  real −14 dB regression in a Dubwize tape-saturation optimization: a cached `biasedZero_` went stale
  between smoothing events and, subtracted into a 55 %-feedback loop, accumulated. The isolated unit
  test compared the clipper with static params and saw nothing; only the integration null-test caught
  it. Gate stateful changes end-to-end.
- **Null-test tolerances, calibrated back then:** bit-identical changes null at ~−999 dB;
  reciprocal-multiply / `pow→sqrt` inside IIR *coefficient* paths are not bit-equivalent (the rounding
  runs through the recursion) and land ~−85 dB; −60 dB is the practical "audibly equivalent" gate; a
  real regression is far louder.
- **Modulated feedback effects cannot be sample-exact null-tested** over a long render — the LFO moves
  the delay read pointer and the two outputs decorrelate. Disable modulation for a reliable LTI null.
- **You cannot vectorize across time.** Each engine's signal path is a serial feedback recurrence; the
  NEON wins are across independent *lanes* (bands / channels / voices / shifters).
