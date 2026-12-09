# DSP Optimization Test Pipeline — Design

**Date:** 2026-06-09
**Status:** Approved (design), pending implementation plan
**Context:** Supports the Tier 3–4 DSP optimization work on the five production
plugins (Moses, SampleTower, Dubwize, Graindr, Hamburger). Those tiers change
audio output (targeted `-ffast-math`, `fastTanh` and other approximations) and
chase NEON/Cortex-A53 CPU gains, so we need (a) a fast safety net that proves an
optimization did not change the engine output beyond a chosen tolerance, and
(b) a way to confirm an optimization actually speeds the engine up on the real
target.

## Goals

1. **Regression gate (host):** answer "did my change alter the engine's output
   beyond tolerance?" — fast, deterministic, no Docker, no JUCE, no external
   VST3 host. Runs on the dev Mac (x86, no NEON).
2. **Perf harness (target):** answer "did my change actually make the engine
   faster?" — cross-built for aarch64, run on the Bela, reports a before/after
   delta. Invoked manually when measuring.
3. The two are **decoupled**: the regression gate runs on every change; the perf
   harness runs on demand.

## Non-goals (YAGNI)

- No CPU/perf measurement on the host (x86 can't represent NEON A53 cost).
- No committed golden reference files — the gate always A/Bs a git ref against
  the working tree (no binary churn, zero maintenance).
- No GitHub Actions / CI wiring yet. Scripts exit with clean codes so they are
  CI-ready, but wiring is out of scope until requested.
- No replacement of the existing `null_test_vs_juce.sh` / `compare_wavs.py`
  (those validate DPF vs the *original* JUCE port; this pipeline validates
  DPF-vs-DPF across an optimization).

## Key constraints

- The Claude session environment has **no Docker and no Bela access**. The
  regression gate must therefore be runnable purely on host. The perf harness is
  authored here but executed by the user on their build machine.
- Each plugin is its own git submodule on branch `main`; the safe Tier-1/2 work
  currently lives on branch `opt/safe-cpu-wins` in each submodule.
- The DSP engines are **header-only** under `plugins/<p>/dsp/` and have a stable
  public API. This is what lets one harness source compile against two different
  git refs of the same plugin.

## Repository layout

All tooling lives in the **superproject** (`nexus-preamp/tools/`), not inside the
submodules, so it does not churn each plugin's history.

```
nexus-preamp/tools/
├── regression/
│   ├── test_signal.hpp        # shared deterministic generator (pink + log sweep, LCG seeded)
│   ├── float_compare.py       # peak/RMS residual in dBFS over float32 dumps; flags NaN/Inf
│   ├── render_moses.cpp       # one harness per plugin: build engine, apply named preset,
│   ├── render_dubwize.cpp     #   render the shared signal, dump raw float32 to a path.
│   ├── render_graindr.cpp     #   Includes engine headers via -I, so it compiles against
│   ├── render_sampletower.cpp #   any git ref of that plugin.
│   ├── render_hamburger.cpp
│   ├── ab.sh                  # A/B one plugin: baseline ref vs working tree
│   └── run_all.sh             # loop all 5 plugins + run their unit tests → summary table
└── bench/
    ├── bench_moses.cpp        # render N seconds in a tight loop, measure ns/sample + xRT
    ├── bench_dubwize.cpp
    ├── bench_graindr.cpp
    ├── bench_sampletower.cpp
    ├── bench_hamburger.cpp
    └── perf.sh                # cross-build (Docker aarch64) → scp bela.local → ssh run → delta
```

## Component 1 — Regression gate (host)

### Mechanism

A single `render_<plugin>.cpp` is compiled twice: once against the working-tree
headers, once against the headers of a temporary git worktree checked out at the
baseline ref. Both binaries render the identical deterministic signal+preset and
dump raw `float32`; the two dumps are compared.

```
ab.sh <plugin> [--ref main] [--threshold-db -120] [--preset all|<name>]
  1. git -C plugins/<plugin> worktree add /tmp/<plugin>-base <ref>
  2. clang++ -std=c++17 -O2 render_<plugin>.cpp -I plugins/<plugin>/dsp \
       -I plugins/<plugin>/plugin  -o /tmp/<plugin>-work
  3. clang++ -std=c++17 -O2 render_<plugin>.cpp -I /tmp/<plugin>-base/dsp \
       -I /tmp/<plugin>-base/plugin -o /tmp/<plugin>-base-bin
  4. for preset in <selected>:
        /tmp/<plugin>-base-bin --preset $preset /tmp/base.f32
        /tmp/<plugin>-work     --preset $preset /tmp/work.f32
        float_compare.py /tmp/base.f32 /tmp/work.f32 --threshold-db <thr>
  5. git -C plugins/<plugin> worktree remove --force /tmp/<plugin>-base
  6. exit non-zero if any preset exceeds threshold or working output is non-finite
```

### Deterministic signal (`test_signal.hpp`)

A header-only generator shared by all harnesses, modeled on the existing
`hamburger-dpf/test/test_render_offline.cpp` generator: an LCG-seeded
Paul-Kellet pink-noise source summed with a log sweep, fixed seed, fixed length
(~2 s @ 48 kHz), block size 256, stereo. Deterministic across runs and machines
(integer LCG, no platform RNG). Provides a fill-buffer API the harness drives
block by block.

### Per-plugin presets

Each `render_<plugin>.cpp` defines a small set of named presets selected via
`--preset`, chosen to exercise the hot paths the optimizations touch:

- **Dubwize:** `tape_analog` (tape tone + feedback), `bitmod` (BitMod engaged),
  `filters` (SVF cutoff/Q sweeping).
- **Graindr:** `analog` (ANALOG tone → tanh feedback path), `digital`.
- **Moses:** `all_bands_comp` (input level + thresholds set so all 4 bands
  compress simultaneously).
- **Hamburger:** one preset per primary mode — `grill`, `rubidium`, `tube`,
  `matrix`, `phase` — each with emphasis on; plus oversampling enabled.
- **SampleTower:** `multi_voice` (several voices at fractional pitch ratios
  through the cubic interpolator + HPF chain). Note: needs a deterministic
  in-memory sample buffer rather than a wav fixture, so the harness synthesizes
  a short test waveform into a voice instead of loading a file.

`--preset all` iterates every preset for that plugin.

### Comparator (`float_compare.py`)

Reads two raw `float32` dumps (same length expected), computes:
- **peak residual** = max |a−b|, reported in dBFS,
- **RMS residual** in dBFS,
- **NaN/Inf scan** on the *working-tree* dump (independent of the diff).

Exit 0 if peak residual ≤ `--threshold-db` AND no non-finite samples; else exit
1 with a readable report. Default threshold `-120 dB` (≈ ULP, for the
"numerically equivalent" tier); relaxed per-invocation (e.g. `-48`/`-60 dB`) for
approximation changes like `fastTanh`.

### `run_all.sh`

Loops all five plugins: for each, runs the existing standalone unit tests
(`clang++ -I dsp -I plugin -I test test/test_*.cpp`) and then `ab.sh <plugin>
--ref <baseline>`. Prints a one-line-per-plugin summary table (unit pass/fail,
worst-case peak residual dB per preset, overall PASS/FAIL) and returns non-zero
if anything failed. Threshold and ref are forwardable flags.

### API-drift handling

If the harness fails to compile against the baseline ref (engine public API
changed between ref and working tree), `ab.sh` reports
"cannot A/B against <ref>: engine API changed" and exits with a distinct code,
rather than a confusing compile dump.

## Component 2 — Perf harness (target)

### Mechanism

`bench_<plugin>.cpp` builds the engine, applies a preset (same preset names as
the regression harness), and renders ~10 s of the shared deterministic signal in
a tight block loop. It times the render loop with `CLOCK_MONOTONIC`, runs a few
repetitions, and reports the **median**:

- **ns/sample** (per output sample),
- **xRT** = audio-seconds rendered / wall-seconds elapsed (higher = faster).

### `perf.sh`

```
perf.sh <plugin> [--ref main] [--preset <name>] [--core <n>]
  → cross-build bench_<plugin>.cpp for aarch64 using the existing Docker
    toolchain (elk-crossbuild-bookworm, same flags as the plugins), for BOTH
    the working tree and a worktree at --ref
  → scp both binaries to root@bela.local:/tmp/
  → ssh: taskset -c <core> /tmp/bench_work ; /tmp/bench_base   (Sushi stopped)
  → parse and print: "<plugin> <preset>: <base xRT> → <work xRT>  (<+/-%>)"
```

Cross-build reuses the project's toolchain (`docker/toolchain-aarch64-elk.cmake`,
`-O3 -march=armv8-a -mtune=cortex-a53`) so the measured codegen matches the
shipped plugins. The bench is a plain executable (no DPF), built either with a
tiny dedicated CMake target or a direct `aarch64-linux-gnu-g++` invocation inside
the container. Default core: an isolated audio core with Sushi stopped, matching
the deploy conventions (kill Sushi first per the project's restart procedure).

## Typical Tier 3–4 workflow

```bash
# after writing an optimization (e.g. fastTanh in Dubwize):
tools/regression/ab.sh dubwize --threshold-db -48     # output within tolerance?
tools/bench/perf.sh    dubwize                         # actually faster on target?
```

For the bit-exact Tier-2 set already on `opt/safe-cpu-wins`, the same gate is
run at the default `-120 dB` threshold to confirm equivalence.

## Decisions (defaults, confirmed)

1. Tooling lives in the superproject `tools/`, not in the submodules.
2. Comparator in Python (mirrors `compare_wavs.py` style); dumps are raw
   `float32`, not 16-bit WAV (WAV is too lossy for ULP-level A/B).
3. Local-first with clean exit codes; CI-ready but not wired.
4. `perf.sh` auto-deploys to `bela.local` (consistent with existing deploy
   scripts); Sushi must be stopped during measurement.

## Risks / open points

- **Worktree + submodule:** `git worktree add` on a submodule works but the
  temp worktree must be removed even on failure (`trap` cleanup in `ab.sh`).
- **Determinism across machines:** the signal generator must use integer LCG and
  avoid any platform RNG or denormal-sensitive state so host and target agree on
  the *baseline-vs-work* delta (the gate only compares same-machine pairs, so
  cross-machine identity is not strictly required, but determinism per machine
  is).
- **fast-math on the harness itself:** the regression harness must be compiled
  *without* `-ffast-math` so the comparator's own arithmetic stays IEEE; only the
  engine-under-test carries the optimization flags.
- **SampleTower sample source:** synthesizing an in-memory test waveform avoids a
  wav-fixture dependency but must match what the voice expects (sample rate,
  channel count) — to be nailed down in the plan.
```
