# Larsen (acoustic-feedback) killer on inputs C and D — design

**Date:** 2026-07-22
**Status:** design (approved for spec)
**Scope:** story 2.2 of Epic 2 ("Master Sound Quality & Mic Feedback Safety"). Realizes PRD
**FR-16** and **resolves PRD Open Question #2** (adaptive notch vs gate vs hybrid).
**Depends on:** nothing new. Builds on the existing `Strip` / `InputCore` signal path, the
`moses::EnvelopeFollower` detector, `BiquadMulti`, the SPSC param queue, and the meter shm pipeline
(`2026-06-13-meter-shm-pipeline-design.md`).

## Context

A hot mic near the PA builds into a howl. Today nothing in the engine stops it; the operator pulls
the fader. This spec adds an automatic feedback suppressor on inputs **C and D** (the mic-prone
channels), which detects an emerging feedback tone and notches it out before it becomes a howl.

It lands in Epic 2 alongside story 2.3 (talkover), which targets the same two mic inputs and the
same "the mic versus everything else" concern.

### The answer to Open Question #2: a hybrid

OQ#2 asks: adaptive notch, gate, or hybrid? **Hybrid** — a filter-bank *detector* driving narrow
*parametric notches*, with the exact frequency measured between the two stages.

The three candidates were weighed as follows.

| Option | Verdict |
|---|---|
| **Filter-bank detection + measured narrow notch** (this design) | ✅ Detection runs always and stays cheap; the expensive precision step runs only on an already-suspect band. No FFT, therefore no per-block compute spike. Auditable: every cut has a frequency the operator can see. |
| Bare adaptive notch (LMS), gated by a broadband detector | ❌ Cheapest and self-tuning, but its convergence behaviour is a tuning rabbit hole, it can lock onto music, and it is **opaque** — there is no readable answer to "why did it cut there?". Disqualifying for a box that gets debugged during a set. |
| Gate / broadband gain reduction | ❌ Does not remove feedback, it removes the channel. Kills speech, which is the one thing the channel exists for. |
| FFT peak tracking (Sabine FBX style) | ❌ Not rejected on average cost but on **worst-block** cost: a 1024-point FFT landing in a single 16-frame block blows `maxUs`, which is the AD-19 gate. Spreading it across blocks recovers the budget at the price of the complexity this design avoids by measuring the period directly. |

### Decisions locked in (from brainstorming)

- **Automatic, live, set-and-forget.** Not a soundcheck tool. Notches place themselves during the
  set.
- **C/D are not assumed to be voice-only.** The operator explicitly refused to close that door, so a
  synth pad or a line source may arrive on these inputs. This forbids "a pure sustained sine is
  feedback" as a detection rule and forces the detector onto the *dynamic and spectral-context*
  signature instead.
- **Sensitivity is exposed, not hardwired**, and is a single control trading false positives against
  reaction time.
- **The operator can see which frequencies were treated** from the webapp — read-only. There is no
  per-notch disable. **Simplified 2026-07-22 (Leo):** the reference product for this feature is the
  Feedback Reducer on his XDJ-AZ, which is a single on/off switch. An earlier draft of this spec built
  four individually vetoable notches on the strength of one passing remark ("show them and let me
  disable them"); that requirement was never real, and it dragged in a frequency blacklist, band
  masking, 8 ParamIds and an unsolved detection dead zone. All removed. What survives is on/off,
  a sensitivity control, a "clear all" button, and a read-only display.
- **Four dynamic notches per channel**, displayed.
- **Tuning settings are shared between C and D**; only the enable is per channel. Deliberate YAGNI,
  recorded as reversible below.

## Architecture

A new header-only module, `native-preamp/dsp/LarsenKiller.hpp`, namespace `nx::` (as
`nx::MasterLimiter`), with no Bela, shm, or network dependency. Its contract:

```cpp
void setSampleRate(float fs);            // rebuilds the band bank, resets everything
void setConfig(const Config&);           // sensitivity, max depth, Q, auto-release
void clearAll();                         // drop every notch
void reset();

void process(float* io, uint32_t frames); // MONO, in-place

// read-only, for the meter publish
unsigned activeCount() const;
float    notchFreq(unsigned i) const;     // Hz, 0 = free slot
float    notchDepthDb(unsigned i) const;  // dB, always <= 0
```

It owns the analysis bank, the detector state machine and the notch pool. It does **not** know that
inputs C and D exist, what a `ParamId` is, or that a meter shm exists. Same boundary as
`TalkoverDucker`: the module does DSP, `InputCore` does routing and addressing.

**One instance per channel.** C and D are mono and are not summed — each mic has its own feedback
profile, its own room modes, and therefore its own pool.

### Placement in the chain

**Post-strip, before the send fan-out.** Three reasons:

- it sees the **post-fader** level, which is the actual loop gain — the quantity that decides whether
  the system howls;
- it is upstream of distribution, so one treatment protects the bus *and* both FX sends;
- it is the same insertion point as the talkover, keeping a single place in `InputCore` where "what
  leaves the strip" is defined.

**Ordering against story 2.3, which must be fixed now:** the Larsen killer runs **before** the
talkover detector.

```
strip → larsen → [talkover detector] → ducking gain → meter publish → send fan-out
```

Otherwise a building howl trips the talkover and ducks the music — the system would start obeying
the feedback. Story 2.3's spec describes its detector as tapping "post-strip"; this design inserts
between the strip and that tap, which does not change 2.3's contract but does fix an order that
2.3 left unstated.

**Accepted trade-off:** the strip's saturator is *upstream*, so if it is on it generates harmonics of
the feedback tone before the notch acts. Accepted: `satOn_` defaults to `false` on strips, and a
saturated mic channel has a more urgent problem. Recorded as a choice, not an oversight.

## The detector

### Analysis bank

24 band-pass filters, log-spaced at **1/4 octave from 150 Hz to 8.07 kHz**, each carrying **one**
fast (~10 ms) `moses::EnvelopeFollower`.

> **CORRECTED 2026-07-23, pre-merge review.** This section previously specified a fast *and* a slow
> (~200 ms) follower per band. The slow bank existed only to feed the growth accelerator below, which
> this story does not implement — so 24 slow followers per channel were ticked every block and read
> by nothing. They are removed. **Implementing the growth accelerator would require re-adding a slow
> follower per band** (and re-costing the always-on path, which is the module's dominant cost).

(24 bands at exactly 1/4 octave span 5.75 octaves: `150 × 2^(23/4) = 8072 Hz`. Starting at 125 Hz
would top out at 6727 Hz, which is why the low bound is 150 and not 125 — below 150 Hz it is rumble,
and mic HP filters usually cut there anyway.
1/4 was chosen over 1/3 because narrower analysis bands make a feedback tone stand further above its
spectral neighbourhood, which is precisely what the emergence test measures; and because 24 quarter-
octave bands from 150 Hz reach 8072 Hz, the intended top of the range, where 1/3-octave spacing from
125 Hz would top out at 6727 Hz. Detection resolution is not the limit on notch placement anyway —
the frequency is measured, not inferred from the band.)

**The bank is implemented SCALAR**, as 24 serial `BiquadMulti::process()` calls per block. Gathering
it into `SimdF` lanes (SoA, as `MultibandCompressor` does) is an **available future optimisation that
has not been done** — an earlier revision of this spec described it as shipped, and the on-device
soak that produced the numbers below measured the scalar loop.

**Envelopes run at block rate, not sample rate.** Each block produces one peak per band (24 × 16
abs/max), then one tick per follower. With a 10 ms time constant against a 0.36 ms block, the
temporal resolution is far more than sufficient, and this divides the follower cost by 16. Same
reasoning as the talkover's block-rate gain.

### The three tests — all must hold to arm a candidate

**1. Emergence.** The band's fast envelope exceeds the **mean of the four bands at offsets ±3 and
±4**, by ≥ `E` dB. This is the "narrowband" test.

> **CORRECTED 2026-07-22, by measurement.** This originally read "the 4 nearest neighbours, excluding
> itself" (offsets ±1, ±2). That is **structurally impossible to satisfy** and was caught when the
> test refused to pass. Quarter-octave band-passes overlap heavily: a pure tone at the centre of band
> *i* still reads only **6.5–7.4 dB down** in bands *i±1* and ~12 dB down in *i±2*. Averaging those
> in means the band is being compared largely against *its own filter skirt*, so a lone sine — the
> unambiguous positive case — peaked at **9.1–9.6 dB** of emergence and could never clear an 11 dB
> threshold. Measured at three points across the bank (252 Hz, 1009 Hz, 4800 Hz), reproducible to
> three decimals.
>
> Offsets ±3/±4 sample the actual spectral background: leakage there is ~15.5 dB and ~18.9 dB down,
> giving a lone tone roughly 17 dB of emergence — clearing 11 dB with real margin. The negative cases
> still hold, and for a reason worth stating: a harmonic series at 1/4-octave spacing puts the octave
> harmonic exactly 4 bands away, so a voice or a synth lands its own harmonic *in* the neighbourhood
> and correctly fails to emerge.
>
> Edge bands (i < 3 or i > 20) have neighbours on one side only and are judged on that side alone.
> Accepted: the mean is taken over however many valid offsets exist.

It is deliberately *relative to the local spectral neighbourhood* rather than an absolute threshold:
it behaves identically on a mic at −40 dBFS and at −6, and needs no calibration. Voice and synths
spread energy across a harmonic series and do not emerge from their own neighbourhood; a feedback
tone is alone in its band.

(Brainstorming first specified a *median* of the neighbourhood. Changed to a mean over the ±3/±4
offsets: skipping the near bands does the bulk of the robustness work — they carry the filter's own
skirt, which is what would poison the statistic — and a mean costs a fraction of a median computed
24 times per block.)

**2. Frequency stability.** The refined estimate (below) must stay within **±0.5 %** across the
confirmation window.

**This is the strongest discriminator of the three — and measurement showed it is doing more work
than this spec originally credited it with.** A chord (five simultaneous spread tones — i.e. music)
clears the *emergence* test at **10.33 dB**, which is **above** even the 8 dB aggressive threshold.
Emergence alone would therefore not reject it. What actually blocks it is this test: the estimator's
per-window frequency jitters past the ±0.5 % gate, so confirmation never accumulates. Dropping the
emergence threshold from 11.5 to 4.5 dB does not flip the outcome, which is how this was established.
Two independent guards, not one.

It is also what rescues the "synth on C/D" case
the operator refused to rule out. A held pad drifts: vibrato, chorus, LFO, tuning. A feedback tone is
nailed to a room mode and does not move. A *perfectly* stable and *perfectly* isolated synth note
would be a false positive; this is accepted, because such a signal is acoustically indistinguishable
from feedback and a commercial FBX would notch it too.

**3. Persistence.** Tests 1 and 2 must hold continuously for the confirmation window.

### Monotonic growth is NOT a hard test

Feedback grows only until it saturates the loop. If a howl is already established when the operator
switches the killer on — or after a gap in the programme — it is *steady*, not growing. Making growth
mandatory would create a blind spot exactly on the panic case.

Growth therefore enters as an **accelerator**: a band that is growing clears confirmation faster; a
band that is merely stable still clears it.

> **NOT IMPLEMENTED IN STORY 2.2** (decided 2026-07-22, Leo). The shipped detector uses emergence +
> stability + persistence only. That is the *conservative subset*: it never confirms faster than this
> section specifies, and the 270 ms budget above does not depend on the accelerator. It is recorded
> here rather than left implicit so that no document describes code that does not exist — the exact
> failure story 2.1 shipped, where a header comment defended an ADAA wrapper for a day after it was
> deleted. Add it only if a measured probe overruns the 500 ms target.
>
> **What adding it would cost (2026-07-23):** a slow (~200 ms) `moses::EnvelopeFollower` per band
> would have to be **re-added** to `Analysis`, doubling the follower bank. The first implementation
> shipped that slow bank speculatively and nothing ever read it; it has been removed. Whoever
> implements the accelerator adds it back *and* re-runs the AD-19 soak, because the analysis bank is
> the always-on dominant cost.

### Sensitivity

One control, moving `E` and the confirmation window together:

| `LARSEN_SENSITIVITY` | `E` | confirmation |
|---|---|---|
| cautious (0.0) | ~15 dB | ~250 ms |
| default (0.5) | ~11 dB | ~150 ms |
| aggressive (1.0) | ~8 dB | ~80 ms |

They are moved together because they trade the same thing — false positives against reaction time —
and exposing them separately would invite incoherent combinations.

### The 500 ms budget, costed

FR-16's testable target is ≥ 12 dB within ≤ 500 ms of onset. At default sensitivity:

| stage | time |
|---|---|
| emergence detected (fast envelope) | ~10–20 ms |
| confirmation | ~150 ms |
| frequency measurement | ~30 ms, up to ~53 ms at 150 Hz — **runs concurrently with confirmation and is absorbed by it** |
| progressive deepening −6 → −12 dB, at 3 dB/50 ms | ~100 ms |
| **total** | **~270 ms** |

~230 ms of margin. At the most cautious setting (250 ms confirmation) it rises to ~370 ms — still
inside the target, but that is the setting at which FR-16 becomes genuinely binding, and it is stated
here rather than discovered in test.

Note the two figures that must stay in step if either is tuned: the deepening rate and the depth at
confirmation jointly set the last row. Starting at −6 dB and rising 3 dB per 50 ms is what puts
−12 dB at 100 ms; a gentler ramp buys smoothness and spends the margin above.

## Frequency refinement

**Interpolated zero crossings** on the band-pass output of the flagged band. Rising crossings are
located to sub-sample precision by linear interpolation, and the period is
`(t_last − t_first) / (N − 1)`.

Precision derives from the window length **in samples**, not in cycles: endpoint error is on the
order of a tenth of a sample, giving ~0.05 % over a 30 ms window — **±0.5 Hz at 1 kHz**. Ample for a
Q = 40 notch (25 Hz wide at 1 kHz).

Enough cycles are still needed for the measurement to mean anything, and the bottom of the range
bites: at 150 Hz, 30 ms holds only 4.5 cycles. The window is therefore **adaptive — 8 cycles,
clamped to [20 ms, 80 ms]**. At 150 Hz it is 53 ms, which eats into the 500 ms budget as costed
above.

**Sanity guard:** if the measured frequency falls outside the band that raised the flag, the
candidate is rejected. This is the net against broadband noise producing a meaningless crossing rate.

## The notch pool

Notches are `BiquadMulti::setPeakBW(f, bw, −depthDb, fs)` — the primitive already exists; a
parametric notch is a bell at negative gain. Default Q = 40.

### Lifecycle

```
FREE → CANDIDATE → ACTIVE → (RELEASING) → FREE
```

Depth is **progressive**: −6 dB on confirmation, then ~3 dB per 50 ms while emergence persists,
capped at `LARSEN_MAX_DEPTH_DB` (default −18 dB).

### A notch does not release when the feedback stops

Once the notch works, emergence disappears — *because it was just suppressed*. Releasing on "no more
emergence" produces a guaranteed oscillation: notch → quiet → release → howl → notch.

**So by default a notch never releases while the module is enabled.** This is the behaviour of real
FBX units and it is what "set and forget" actually implies. Auto-release exists but is **off by
default**; when enabled, the cut fades out over ~1 s after T minutes without further deepening, and
if the howl returns it is re-caught.

### Coalescing, not accumulation

If a new candidate's frequency falls inside the bandwidth of an active notch, **that notch is
deepened** instead of a second being allocated. Without this, one tenacious tone consumes the whole
pool by itself. It is also what makes a 4-slot pool sufficient: four slots cover four distinct room
modes, not four visits from the same one.

### Eviction

Pool full and a new candidate confirmed → free **the shallowest** notch, which is the one doing the
least work.

### Coefficient recompute is gated

Recomputing a biquad costs transcendentals; doing it every block for 4 notches per instance (8 across
C and D) would be absurd.
Coefficients are recomputed **only while a depth is moving** (deepening ramp or release fade). A
steady active notch costs only its per-sample processing. This is the same "skip when the target has
not changed" convention as `SmoothParam::setTarget()`.

## Operator visibility and control

### What the operator sees, and what they can do

The display is **read-only**: four rows per channel showing the frequency and depth of each notch.
Its job is to make the box explicable — "why did the sound change?" has a visible answer — not to be
a control surface.

The only control is `LARSEN_CLEAR`, which drops every notch and lets the detector start over. That
covers the realistic failure ("it did something odd, reset it") without the machinery a per-notch
veto needs.

> **Why there is no per-notch disable.** An earlier draft had one, and it was expensive in a way that
> was not obvious until it was built. A veto cannot be a filter bypass — the detector would re-place
> the same notch within ~200 ms and the operator would be clicking against the machine — so it has to
> blacklist the *frequency*. But blacklisting also requires masking the analysis band and its
> neighbours, or the detector locks onto the vetoed tone forever and examines nothing else. The
> blacklist covers ±3 % while the mask blinds ~±12 %, so vetoing one frequency creates a detection
> dead zone four times wider than intended, and four vetoes blind half the bank. There is no clean
> setting of that trade — which is a strong signal the feature was not worth its cost.

### Metering

Two new slots — **13 = larsen C, 14 = larsen D** — using exactly the layout slot 0 (Moses) already
uses (4 values + 4 values):

| field | meaning |
|---|---|
| `values[0..3]` | notch frequency in Hz, `0` = free slot |
| `values[4..7]` | depth in dB (always ≤ 0) |

No `flags` use, and no `MeterShm` change of any kind — two additive slots reusing an existing layout.
(Two earlier drafts encoded a per-notch veto state here, first in the sign of the depth — which
carries no information, since a depth is always negative — then in the `flags` field. Both are moot:
there is no veto.)

Eight floats, precisely one slot, **no change to the `MeterShm` contract** — two additive slots.
Reader-side constants go in `webapp/frontend/src/lib/meters.ts` as `METER_SLOT_LARSEN_C` /
`METER_SLOT_LARSEN_D`, per AD-5.

This fixes the pool at **4 dynamic notches per channel**. Defensible given coalescing above; if it
proves tight in use, a second slot per channel is additive and breaks nothing.

## Parameters

7 new `ParamId`s, appended at the end of the enum before `_COUNT`. No existing ordinal moves. AD-4
freezes these names and laws.

| Param | Notes |
|---|---|
| `LARSEN_C_ENABLED`, `LARSEN_D_ENABLED` | Default **off**. A feature, not a protection: by default the engine behaves exactly as today. |
| `LARSEN_SENSITIVITY` | The single control above. Default 0.5. |
| `LARSEN_MAX_DEPTH_DB` | −6 … −36, default −18. |
| `LARSEN_NOTCH_Q` | Default 40. |
| `LARSEN_AUTO_RELEASE` | off / 30 s / 2 min / 10 min. Default **off**. |
| `LARSEN_CLEAR` | Momentary: drops every notch. |

(An earlier draft had 15, of which 8 were per-notch veto toggles. Removed with the veto — see above.)

**Shared tuning — a reversible YAGNI.** Sensitivity, max depth and Q are shared by C and D; only the
enable is per channel. This saves 4 ParamIds. If the two mics turn out to want different
sensitivities (a vocal in front of a wedge versus a booth mic), per-channel ids can be **appended**
later without renumbering — AD-4 permits that, it is merely inelegant to have `LARSEN_SENSITIVITY`
and `LARSEN_C_SENSITIVITY` coexist.

## Data flow in `InputCore::process()`

Per mic channel (C, D), after the strip and before the talkover tap:

1. The strip is processed as today (unchanged).
2. `larsenC_.process(cBuf, frames)` — in place.
3. `meterWriterLarsen_[0..1].publish(...)` from the read-only accessors.
4. Talkover detector tap, ducking gain, strip meter publish, send fan-out — all as story 2.3
   specifies.

With `LARSEN_{C,D}_ENABLED` off, step 2 is short-circuited by a test at the top of the block: no
analysis bank, no notches, strictly zero cost, and the engine falls back **bit-exact** on its current
behaviour.

**Threading.** `InputCore` already drains the SPSC queue and applies `setParam` on the audio thread
between blocks. The killer's config is therefore read and written by the same thread and needs no
synchronisation of its own. `setSampleRate` rebuilds the bank and is `setup()`-only.

## Error handling and edge cases

- **Bit-transparency when idle is a structural property, not a tolerance.** The analysis bank works
  on a *tap*; it is never in the audio path. Only active notches touch a sample. No feedback, no
  notch → output bit-identical to input. Same discipline as story 2.1's AC2, and tested the same way.
- **Worst-block cost is bounded explicitly**, because `maxUs` is the AD-19 gate and it measures the
  worst block, not the mean. Two hard caps: **at most one candidate refined per block per channel**,
  and **at most one notch's coefficients recomputed per block** (round-robin across the pool; a
  deepening ramp is therefore at worst 4 blocks — 1.3 ms — behind, which is inaudible against a
  50 ms/3 dB rate). Without them, a room ringing on five
  modes at once would produce a compute spike at precisely the wrong moment.

  **Stated precisely (corrected 2026-07-23):** the caps bound the *count* of coefficient
  recomputations, not to one transcendental call. The worst block, per channel, carries: the
  always-on analysis bank (24 band-passes × 16 samples + 24 follower ticks + the emergence test),
  **one** round-robin `setPeakBW()`, **and additionally** a `setBandpass()` when an estimator window
  starts that block — those are two different triggers and can coincide, so the worst block carries
  both, not one operation. `bandCentreHz()` itself is a **constexpr table lookup**, not `std::pow`,
  precisely so the estimator-start path adds no transcendental beyond `setBandpass`'s own.
- **Disabling a channel does NOT clear its notch pool.** `LARSEN_{C,D}_ENABLED` off short-circuits
  `process()` entirely (that is what makes "off costs nothing" true), so pool state is frozen rather
  than reset. Consequence: re-enabling re-applies the previously placed notches **instantly and at
  full depth**, while the read-only display showed nothing for the whole disabled period. Known and
  accepted, not a defect — clearing on disable would equally surprise an operator toggling the enable
  to A/B the killer and expecting their notches back. `LARSEN_CLEAR` is the explicit way to drop the
  pool.
- **Non-finite input.** The direct lesson of story 2.1: a NaN entering recursive state never leaves,
  and this module is *full* of recursive state (24 band-passes, 24 followers, and up to 4 notches per
  instance — 8 across the two channels). A
  non-finite input sample must not poison the bank. Guarded at the block boundary, and tested with
  real NaN/±inf inputs — story 2.1's review found a "NaN case" that only ever fed finite DC, so the
  test must actually feed the poison.
- **Denormals.** FPCR.FZ is armed on the audio thread (`render.cpp`), and 24 band-pass filters
  decaying to silence after a loud passage is exactly the shape that would otherwise stall. Host
  tests will show inflated timings after loud→silence; per the deferred-work note, this is expected
  off-device and not a defect.
- **`setSampleRate` at 0 or absurd values** — clamped; band centres above Nyquist/2 are disabled
  rather than folded.
- **`LARSEN_NOTCH_Q` at extremes** — clamped to a range where `setPeakBW` stays stable.
- **`LARSEN_CLEAR` with no notches active** is a no-op, not an error.

## Testing

**Host test** `tools/regression/native_larsen_killer_test.cpp`, self-contained pass/fail,
auto-enrolled in `tools/crossbuild/build-tests.sh run-all`.

*Positive — the FR-16 target itself.* A growing sine in a bed of noise at **150 Hz, 1 kHz, 3 kHz,
7 kHz**: assert **≥ 12 dB suppression within ≤ 500 ms** of onset. The 150 Hz case is the real test —
it is where the estimation window stretches to 53 ms.

*Negative — these decide whether the design is any good.* A held synth-like tone with ±1 % vibrato
must **not** be notched. A voice-like signal (harmonic stack, modulated F0, amplitude envelope) must
**not** be notched. A detector that passes the positives and fails the negatives is unusable, so
these carry equal weight in the gate.

*Behavioural.* Bit-transparency when idle; coalescing (a tenacious tone deepens one notch —
`activeCount() == 1`, not 4); `clearAll()` drops every notch and the detector starts over;
eviction (5 distinct tones → pool holds 4, the shallowest was dropped); NaN/±inf inputs; identical
behaviour at 44.1 and 48 kHz.

**On-device soak**, AD-19: `nexus-utils/bench-native-hot.sh` with the killer engaged on both
channels — 0 underruns, `maxUs < 363`, delta against the current baseline reported explicitly.

**This one is genuinely testable hot, and the spec requires it.** Stories 1.4 and 2.1 both left an
"extrapolation" on the record because driving the FX sends hot needed outboard gear patched in. Here
it is enough to inject a signal into C/D — a phone or a signal generator will do; **no acoustic loop
is needed** to make the detector work, since the detector responds to the signal's shape, not to its
provenance. No extrapolation this time.

## Out of scope

- **Fixed/soundcheck notches** (arm, ring out the room, freeze). This design is the dynamic half
  only. Adding a fixed bank later is additive.
- **Per-channel tuning params** — see the reversible YAGNI above.
- **Per-notch veto / disable** — removed 2026-07-22, see above. If it is ever wanted, it needs an
  answer to the dead-zone trade first.
- **More than 4 notches per channel** — additive later via a second meter slot.
- **Feedback suppression on A/B** — FR-16 scopes this to the mic-prone inputs.
- **Any change to the talkover design.** This spec fixes the *order* between the two stages; story
  2.3's own contract is untouched.
