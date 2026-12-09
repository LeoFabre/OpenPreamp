# Talkover — sidechain ducking — design

**Date:** 2026-07-21
**Status:** design (approved for spec)
**Scope:** story 2.3 of Epic 2 ("Master Sound Quality & Mic Feedback Safety").
**Depends on:** nothing new. Builds on the existing `Strip` / `InputCore` signal path, the
`moses::EnvelopeFollower` detector, the SPSC param queue, and the meter shm pipeline
(`2026-06-13-meter-shm-pipeline-design.md`).

## Context

When a selecta talks over the music, the music has to get out of the way. Today the operator does
this by hand on the faders. This spec adds an automatic **talkover**: a configurable set of trigger
inputs (Y) ducks a configurable set of target inputs (X), with the selection and the dynamics
settings driven from the webapp.

It lands in Epic 2 rather than in an epic of its own because story 2.2 (the Larsen feedback killer)
already targets inputs C and D — the same mic inputs the talkover listens to, and the same
"the mic versus everything else" concern.

### Decisions locked in (from brainstorming)

- **One global rule**, not a per-input matrix and not N stacked rules. One set of triggers, one set
  of ducked sources, one set of dynamics settings. Covers the selecta case directly; one detector.
- **Eligible sources:** triggers are inputs **A–D only**. Ducked targets are **A–D plus the FX
  returns fxA/fxB** — a long reverb tail already in the return keeps sounding under the voice if
  only the strips duck, so the returns must be duckable independently.
- **Two selectable ducking laws** (`TALKOVER_MODE`): continuous sidechain compression (threshold +
  ratio) or fixed-depth broadcast talkover (threshold + depth). Both ship; the UI shows ratio or
  depth according to the mode.
- **Detector taps post-strip / post-fader.** Mic fader down means no talkover, and the fader
  doubles as the practical sensitivity control. Matches operator expectation and the existing
  meters.
- **Ducking gain is applied post-strip, before the bus sum**, and **before the strip meters are
  published** — so the existing slot 1–6 meters visibly dip while ducking. This is a deliberate
  amendment to the CLAUDE.md description of slots 1–6 ("what actually leaves each strip"): they now
  include an external modulation. Documented rather than silent.
- **No new meter slot.** The active indication rides in the already-present `flags` field of the
  ducked strips' slots.

## Architecture

A new header-only module, `native-preamp/dsp/TalkoverDucker.hpp`, with no Bela, shm, or network
dependency. Its contract:

- `setSampleRate(float fs)` — resets the envelope and recomputes coefficients.
- `setConfig(...)` — threshold, mode, ratio, depth, attack, release, hold. **Dynamics only.**
- `float computeGain(const float* mono, unsigned frames)` — advances the envelope over the block
  and returns **one linear gain scalar** (1.0 = no ducking).

The module does not know which sources it ducks, or that strips and FX returns exist. It receives a
mono bus and returns a gain. **The two selection masks live in `InputCore`, not in the ducker** —
`InputCore` owns the routing (which strips to sum into the trigger bus, which outputs to multiply,
and the self-exclusion rule), and the ducker owns only the dynamics. This boundary is what makes the module testable on the host with no
hardware, and reusable as-is by the JUCE desktop host (the separate, parked port effort) without a
line of change.

**Block-rate gain, not per-sample.** `computeGain` returns one scalar per block. At `-p16`
(0.33 ms) a per-block step is inaudible against attack/release times in the tens of ms, and it
avoids a per-sample smoother across six sources. **Known limit:** if attack is ever taken below
~2 ms, this needs an intra-block ramp. Not built now.

**Detector reuse.** The detector is `moses::EnvelopeFollower`, already used by the multiband
compressor. `TalkoverDucker` adds only what is its own: the hold, the gain law, and the masks.

## Parameters

18 new `ParamId`s, appended at the end of the enum before `_COUNT`. No existing ordinal moves.
AD-4 freezes these names and laws.

**Settings (8)**

| Param | Notes |
|---|---|
| `TALKOVER_ENABLED` | Default **off**. A feature, not a protection: by default the engine behaves exactly as today. |
| `TALKOVER_MODE` | 0 = continuous sidechain compression, 1 = fixed-depth broadcast. |
| `TALKOVER_THRESHOLD` | Trigger threshold. |
| `TALKOVER_RATIO` | Active in mode 0. |
| `TALKOVER_DEPTH` | Fixed reduction in dB, active in mode 1. |
| `TALKOVER_ATTACK_MS` | |
| `TALKOVER_RELEASE_MS` | |
| `TALKOVER_HOLD_MS` | Holds the reduction through short gaps between words. Without it the music pumps at the rhythm of the speech — the classic failure of a home-made talkover. |

**Selection (10 toggles)**

- Triggers: `TALKOVER_TRIG_A`, `_B`, `_C`, `_D`
- Ducked: `TALKOVER_DUCK_A`, `_B`, `_C`, `_D`, `_FXA`, `_FXB`

Ten booleans rather than a bitmask packed into a float: values stay normalized 0..1 per the
sushi_rpc convention, each box is a real toggle in the UI, and Epic 3's presets pick them up with no
special handling.

**Self-exclusion.** A source ticked on both sides never ducks itself — the selecta's mic cannot cut
itself. Enforced **in the engine**, not merely greyed out in the UI, because config can arrive over
gRPC without passing through the webapp.

## Data flow in `InputCore::process()`

After strip and FX-return processing, before the bus sum:

1. Strips A–D and the FX returns are processed as today (unchanged).
2. The outputs of the **trigger-ticked** strips are summed to mono into a member scratch buffer
   (no allocation; sized to `kMaxBlock` like the existing buffers).
3. `ducker_.computeGain(...)` returns the block scalar.
4. The scalar multiplies the outputs of the **duck-ticked** sources, self-exclusion applied.
5. **Then** `meterWriterStrip_[0..5].publish(...)` — so the meters show the ducked signal.
6. Bus sum; everything downstream is unchanged.

With `TALKOVER_ENABLED` off, steps 2–4 are short-circuited by a test at the top of the block: no
detector, no multiply, strictly zero cost, and the engine falls back **bit-exact** on its current
behaviour.

**Threading.** `InputCore` already drains an SPSC queue and applies `setParam` **on the audio
thread** between blocks. The ducker's config is therefore read and written by the same thread and
needs no synchronisation of its own.

## Metering and UI feedback

No new slot and no shm header version bump. A `kFlagTalkoverDucked` bit is set in the existing
`flags` field of **each ducked strip's slot** (1–6). The field is already present and already zero,
so current readers ignore the bit.

This is richer than the single global flag originally asked for, at the same cost: the UI knows
*which* sources are being ducked, and the global "TALKOVER" indicator is an OR of those bits on the
reader side. Combined with post-ducking metering, the strip bars give the amount and the indicators
give the identity.

## Error handling and edge cases

- **`recompute()` calls `exp()`.** `setAttackTimeMs` / `setReleaseTimeMs` recompute exponential
  coefficients and are reached from `setParam` on the audio thread. Rare (only on a real knob
  change), but follow the pattern already in `InputCore` (`sirenDirty_`, `bkParams_`): mark dirty,
  recompute once at the top of the block, not three times if three params moved.
- **No trigger ticked, or no source ticked as ducked:** a valid config that makes the stage inert,
  not an error. Short-circuited like `ENABLED` off.
- **Total self-exclusion** (same sources on both sides): silent no-op, no warning.
- **Attack / release / hold at zero:** clamped to a non-zero minimum. `attackMs_` of 0 makes
  `exp(-1/0)` diverge.
- **Non-finite input.** This is the direct lesson of story 2.1's `kAdaaEps`: a NaN entering a
  recursive state never leaves. `level_` is persistent state, so a NaN arriving on the trigger bus
  would **latch the ducking forever**. The module checks the mono sum for finiteness before feeding
  the envelope and substitutes zero otherwise. Non-negotiable.
- **Mode change while ducking:** the target gain changes at once but passes through the envelope, so
  the in-flight release smooths it. No step.
- **`setSampleRate`:** forces `reset()` and a coefficient recompute.

The cross-cutting principle: the talkover must never be able to **strand** the audio at a reduced
level. Every piece of persistent state has a path back to 1.0.

## Testing

**Host tests** — `tools/regression/native_talkover_test.cpp`, built off-device via
`tools/crossbuild/`. Never compiled on the Bela, and never dropped into the Bela project directory,
where `make` would link its `main()` into the engine.

1. **Bypass bit-exactness** — `ENABLED` off: output strictly identical to the no-ducker path. This
  is the test that protects the four delivered epics.
2. No trigger ticked → gain constant at 1.0.
3. Ratio mode: gain law verified at several levels above threshold.
4. Fixed-depth mode: reaches exactly the requested reduction in steady state.
5. **Hold**: a gap shorter than the hold does not let the gain recover — pins the anti-pumping
  behaviour.
6. Self-exclusion: a source ticked on both sides is not attenuated.
7. **NaN anti-latch**: inject a NaN on the trigger bus, verify the gain returns to 1.0 after it
  passes. The test that would have caught the `kAdaaEps` bug class.
8. Attack and release times within tolerance.
9. Meter flags: ducked slots carry the bit, others do not.

**On-device verification** — a hot soak with the talkover **actually engaged**, not over a silent
bus. This is the explicit lesson of story 1.4, whose 07-19 soak measured the floor rather than the
worst case. Criteria: 0 underruns, `maxUs` under the 363 µs budget, and **underruns attributed by
timestamp, never by counter delta** — reading the log perturbs the measurement.

## Control surface — bridge and webapp

The talkover is configured entirely from the webapp, so the feature is not done at the engine
boundary.

**Bridge** (`webapp/backend/src/graph_model.rs`): the 18 params are mirrored with lowercase wire ids
(`talkover_enabled`, `talkover_trig_a`, `talkover_duck_fxa`, …), **in the same order as the engine
enum**. Ordinal drift between the engine and the mirror sends every talkover value to the wrong
parameter. Values stay normalized 0..1.

**Webapp** (`webapp/frontend`, a git submodule — changes need their own commit plus a parent pointer
commit): a settings panel following the `OutputStageSettings.tsx` pattern. The mode selector shows
the **depth** control or the **ratio** control depending on `talkover_mode`; the hidden one keeps its
value, and hiding a control must never write to it. A trigger row of four checkboxes, a target row of
six. A source ticked as a trigger appears greyed in the target row with a tooltip — **presentation
only**, since the engine enforces self-exclusion whatever the UI sends.

The TALKOVER indicator lights on an OR of `kFlagTalkoverDucked` across slots 1–6; the individual bits
drive per-source indication. `METER_FLAG_TALKOVER_DUCKED = 1 << 1` is exported from
`webapp/frontend/src/lib/meters.ts`.

## BMAD artefacts to update

- A new FR in the PRD covering the talkover.
- Story 2.3 in `_bmad-output/planning-artifacts/epics.md`.
- The `2-3-*` entry in `_bmad-output/implementation-artifacts/sprint-status.yaml`.
- A CLAUDE.md amendment: slots 1–6 are now measured **post-ducking**, and the
  `kFlagTalkoverDucked` bit is documented alongside the slot map.

## Out of scope

- The **JUCE desktop port** (running the audio backend in a cross-platform JUCE app, with a
  platform-agnostic DSP library and a context-aware webapp). Raised in the same session, parked as
  its own epic, to be decomposed in a dedicated brainstorming session. The talkover's module
  boundary is deliberately shaped so it needs no rework when that port happens.
- Per-source ducking depth, stacked talkover rules, and a dedicated meter slot — all considered and
  rejected above.
