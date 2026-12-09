# tools/audition — listening A/Bs: the master clip stage, the subroar GRILL, and Moses

**GRILL (2026-10-29):** `tools/audition/render-grill.sh [file]` renders the subroar distortion at Drive
40 / 70 / 100 (`out-grill/`), RMS-matched like the clip A/B below; `GRILL_LEGACY=<private copy of the
pre-rewrite header>` adds the old chain for comparison (it is AGPL-derived and not in this tree).

**Moses (2026-11-17):** `tools/audition/render-moses.sh [OLD_REV] [NEW_REV]` (defaults `f2bbd35 HEAD`)
renders a synthetic dub loop through the real `InputCore` of two commits, exported with `git archive`, so
uncommitted edits never leak in. Scenarios: `MOSES_BYPASS` toggled every 2 s (clicks vs the 10 ms fade,
plain and compressing), the subroar at -6 and 0 dB with Moses active (allpass alignment), and two
references (direct only, subroar without Moses). One common post-gain per group, never loudness matching.
Output in `out-moses/`. Leo approved the A/B on 2026-11-17, including the leaner low-mids.

Manual tool, **not a gate**. `run-all` only globs `tools/regression/native_*.cpp`, and this
deliberately lives outside that namespace: it takes CLI args and produces WAVs, not a pass/fail
verdict.

## Run it

```bash
tools/audition/render-ab.sh <audio-file> [driveDb] [hpHz] [foldAmount]
tools/audition/render-ab.sh --demo                 # built-in drum-ish signal
tools/audition/render-ab.sh mix.wav 8 2500 1.0     # defaults shown
```

Any WAV/AIFF/FLAC/MP3 works (decoded by `st::decodeAudioFile`). A file from outside the repo is
copied into `tools/audition/in/` automatically, because the container only sees the tree.

Output lands in `tools/audition/out/`:

| file | what it is |
|---|---|
| `0_dry.wav` | the driven signal, unclipped — the reference |
| `1_tanh_old.wav` | the soft clip shipped until 2026-07-20 |
| `2_corner.wav` | story 2.1: `1 - t^5` hard-knee corner, the real `nx::MasterLimiter` |
| `3_hp_foldback.wav` | Au5's highpass foldback distortion |

## Why you can trust the comparison

A louder file wins every blind A/B, so loudness is removed before you hear anything:

1. every candidate gets the same input at the same drive;
2. each output is **RMS-matched** to the others;
3. **one common** post-gain is then applied to all four so the hottest peaks at −1 dBFS — common,
   not per-file, so the relative differences survive.

`0_dry` is included at the same RMS so you can hear what was done to the signal at all. Its peaks
are much higher than the others' — that is not a bug, that is what "unclipped" means, and it is why
the common gain leaves the clipped files around −11 dBFS peak. Turn up; do not re-normalise
individually or you throw the fairness away.

## What the three algorithms actually are

**`1_tanh_old`** — `knee + (ceil-knee)·tanh((|x|-knee)/(ceil-knee))`. Bends from the knee (−3 dBFS)
and only asymptotes to the ceiling, so the whole knee→ceiling window is compressed, including the
body of a transient that merely pokes over the knee. That is the "mush" FR-15 is about.

**`2_corner`** — identity up to the knee, then a corner with slope law `1 - t^5` reaching the
ceiling exactly, applied **sample-wise and stateless**. A *harder* curve preserves transient shape
below the ceiling. The peak tip above the ceiling is simply flat.

> **Renamed 2026-07-21 — this file was `2_adaa_corner`.** The `out-postADAA-{2,4,6}dB/` renders were
> renamed in place at the same time. Any older render you still have carries the old name on disk;
> it is the same algorithm either way, so they stay directly comparable. The old name was kept for a
> while precisely for that continuity, then dropped: a filename that misstates the algorithm costs
> more than a rename, and this is a directory people open months later.
>
> **There is no ADAA here.** The
> stage shipped 2026-07-20 wrapped in first-order antiderivative anti-aliasing gated to the shaped
> region; that was measured on 2026-07-21 and **removed**, because the gate made it carry 12–16 dB
> *more* alias energy than the plain curve (ADAA-1 outputs at a half-sample delay, the gated linear
> path does not, so every knee crossing was a discontinuity). The clipper therefore has **no**
> anti-aliasing, deliberately — see `native-preamp/dsp/MasterLimiter.hpp` for the full rule and
> `alias_probe.cpp` for the measurement.

**`3_hp_foldback`** — Au5's method:

```
clipped = hardClip(x, ceiling)
delta   = x - clipped          # exactly the peak tips the clipper removed
out     = clipped - amount * HP(delta)      # HP = 12 dB/oct Butterworth, ~2-3 kHz
```

Without the highpass this is `2T - x`: classic foldback, the peak folds back *down* instead of
flattening. With it, only the top end folds, so lows stay flat-clipped for loudness while the HF
transient detail is re-injected — "we just want to subtract the top end, that's where the detail is".

⚠️ **Foldback does not bound itself.** `2T - x` leaves `[-T, T]` as soon as `x > 3T`, so the
implementation ends with an explicit `hardClip`. Any production use of this as a *safety* stage needs
that clamp — it is not optional, and it is the reason this technique is not a drop-in replacement for
a stage whose contract is an absolute ceiling.

## Suggested listening

Transient detail only matters when you push, so sweep the drive rather than judging one setting:

```bash
for d in 3 6 9 12; do
  tools/audition/render-ab.sh mix.wav $d 2500 1.0
  mv tools/audition/out "tools/audition/out-${d}dB"
done
```

Then try `hpHz` at 1500 / 2500 / 5000 and `foldAmount` at 0.5 / 1.0 to see how much of the foldback
character you actually want.


## alias_probe — harmonics vs aliasing

`render-ab.sh` answers "which sounds better". It cannot answer "is that extra brightness real
harmonic content or folded garbage", because no broadband HF measurement can — and on real music
neither can crest factor or any other bulk statistic. That question needs a synthetic signal.

```bash
tools/audition/alias-probe.sh 4                       # drive in dB; default 2 4 6
python tools/audition/alias_analyse.py tools/audition/probe-4dB-b3793
PROBE_BIN=1493 tools/audition/alias-probe.sh 4        # sweep the fundamental too
```

The probe drives an **exact-bin** sine (fundamental placed on an FFT bin, N a power of two, bin
index odd) so every harmonic lands on its own bin with zero leakage, and harmonics above Nyquist
fold onto bins no genuine harmonic can occupy. Four branches are dumped as raw float32:

| branch | what it is |
|---|---|
| `hard` | plain hard clip at the ceiling — a DIFFERENT curve, context only |
| `naive` | the shipped curve, sample-wise, no wrapper — **the control** |
| `shipped` | whatever `nx::MasterLimiter` currently does |
| `nogate` | ADAA-1 applied unconditionally, for reference |

**Read `SHIPPED vs NAIVE`, not `SHIPPED vs HARD CLIP`.** Same curve, wrapper on vs off, is the only
comparison that attributes anything. Comparing against `hard` changes the curve and the wrapper at
once — that mistake is exactly how a broken ADAA-1 shipped in story 2.1 and survived a listening
test: the branch that sounded "more open" was a raw hard clipper with no anti-aliasing at all, and
the extra brightness everyone was chasing was its alias floor.
