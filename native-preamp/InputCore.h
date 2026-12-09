// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once

// Larsen killer feature flag: 0 = enables ignored (default), 1 = live. See the LARSEN_*_ENABLED cases.
#ifndef ENGINE_LARSEN
#define ENGINE_LARSEN 0
#endif
// InputCore — Phase 2, Task 5 + Phase 3, Task 1 + Phase 3, Task 1b.
// Owns 4 mono nxstrip::Strip instances (one per Nexus input channel), a
// moses::MultibandCompressor on the stereo dry bus, a subroar parallel
// branch (roarLp_ = LP+Sat, roarStrip_ = HP) that bypasses Moses and sums
// directly to master, a BigKnob punch filter that runs on the dry bus
// BEFORE Moses (input punch: filter_send → moses_return path), a MasterEq
// 13-band peaking EQ as the FINAL stage on the master bus, a
// siren::SirenEngine (first time-FX / generator) that sums into the master
// bus BEFORE MasterEq, a graindr::PitchShifterContainer (Graindr
// granular FX) that runs on a mono grain-send bus in parallel,
// summing into master L+R BEFORE MasterEq, a dubwize::DubwizeEngine
// (echo FX) that runs on a stereo echo-send bus, passes
// through an echoStrip_ (HP ~120 Hz), and sums into master L+R BEFORE MasterEq,
// a Freeverb reverb (revmodel — classic Jezar Schroeder reverb) that runs on
// a stereo verb-send bus through verbInStrip_ (HP+LP) → revmodel →
// verbOutStrip_ (HP) and sums into master L+R BEFORE MasterEq,
// an st::Sampler (SampleTower) that renders into a stereo sampler bus
// and sums into master L+R BEFORE MasterEq. Samples are loaded ISO to the
// SampleTower VST3 plugin: same config path ($HOME/SampleTower/samples_config.json),
// same dr_wav/dr_flac/dr_mp3/AIFF decoder (st::decodeAudioFile), same 11-slot sequence.
// loadSamples() is called from render.cpp setup() — NOT from process().
// process() is the single platform-agnostic entry point (Story 1.1: A/B stereo):
//   aL/aR, bL/bR = inputs A/B stereo; c, d = inputs C/D mono (gathered by caller)
//   out[0] = master L, out[1] = master R
//   (a mono-compat process(in[4]) overload forwards legacy / host-harness callers)
// Chain: 4 strips → (per-input send gains) fan-out →
//   slot5 (dry/moses) → [BigKnob punch] → Moses;
//   slot3 (subroar)   → roarLp_ + roarStrip_;
//   slot1 (echo)      → Dubwize → echoStrip_;
//   slot2 (grain)     → Graindr;
//   slot4 (verb)      → verbInStrip_ → revmodel → verbLfo_ (LFO bell, off by default) → verbOutStrip_;
//   slot6/7 (fxA/B)   → external stereo FX loop: send → hardware OUT, filtered
//                       hardware return → fxAStripL_/R_ (fxBStripL_/R_) → master;
//   slot8 (filter)    → BigKnob punch already handled via slot5 + filter slot
//   [echo+grain+verb returns] → summed UNFILTERED into master (fx_bigknob removed 2026-06);
//   Moses + subroar + fxmaster + Siren + SampleTower → MasterEq → out.
// render.cpp (Bela host) is the only place that calls audioRead/audioWrite.
//
// Phase 3 Task 1:  flat control surface (setParam) + RT-safe SPSC param queue.
// Phase 3 Task 1b: gain-controllable send fan-out (sendNorm_[4][8]) + 0%=-inf
//                  gain law. (fx_bigknob FX-master filter removed 2026-06.)
// Phase 3 Task 1c: Moses band makeup gains exposed as MOSES_BAND1..4_MAKEUP ParamIds,
//                  using the unified send_gain::normToLin law (norm 0=hard mute, 0.8333=0 dB).
// Phase 3 Task 1d: All remaining Moses controls plumbed:
//                  kill (MOSES_BAND1..4_KILL), crossovers (MOSES_XOVER_A/B/C,
//                  per-crossover setters with anti-clobber clamping),
//                  threshold/ratio/attack/release (MOSES_BAND1..4_THRESHOLD/RATIO/ATTACK/RELEASE).
// Phase 3 Task 3 (full-state snapshot + canonical defaults):
//   - paramNorm_[]: per-ParamId atomic float — records every setParam call so any
//     thread can read the current normalized value without touching the RT path.
//   - defaultNorm(): canonical default per ParamId (switch); applyDefaults()
//     loops calling setParam for each id (single application path → DSP +
//     snapshot are consistent by construction).  Moses comp = TRANSPARENT by default
//     (threshold norm 1.0 = 0 dB, ratio norm 0.0 = 1:1, makeup 0.8333 = 0 dB,
//     kill off, crossovers A=250/B=75/C=5000 Hz).
//   - snapshot(buf): serialises all _COUNT entries as 6-byte LE frames
//     {uint16 id, float32 norm} into the caller-supplied buffer.
// setParam(id, norm01) routes each normalized 0..1 value to the correct DSP
// setter with the right unit conversion.
// pushParam(msg) / drainParams(): lock-free SPSC ring, capacity kQueueCap.
// drainParams() is called at the TOP of process() — empty drain is ~free.

#include <cmath>
#include <atomic>
#include <cassert>
#include <cstring>
#include <cstdint>
#include "dsp/Strip.hpp"
#include "dsp/GrillDist.hpp"
#include "dsp/MultibandCompressor.hpp"
#include "dsp/BigKnobDsp.hpp"
#include "dsp/MasterEq.h"
#include "dsp/ParametricEq.h"
#include "dsp/NoiseGate.hpp"
#include "dsp/LfoBell.hpp"
#include "dsp/MasterLimiter.hpp"
#include "dsp/MeterShm.hpp"
// The siren: rendered inline by default (desktop, host tests), on its own core when the host builds
// with ENGINE_SIREN_OFFCORE (the Bela: siren/SirenLink.h explains why).
#ifdef ENGINE_SIREN_OFFCORE
#include "siren/SirenLink.h"
#else
#include "siren/SirenConfig.h"
#endif
#include "dsp/LarsenKiller.hpp"
#include "dsp/graindr/PitchShifterContainer.hpp"
#include "dsp/dubwize/DubwizeEngine.hpp"
#include "dsp/freeverb/revmodel.hpp"
#include "dsp/MonoPredelay.hpp"
#include "dsp/sampletower/Sampler.hpp"
#include "dsp/sampletower/HighPassChain.hpp"
#include "dsp/sampletower/SampleConfig.hpp"
#include "dsp/sampletower/AudioFile.hpp"
#include "dsp/sampletower/SamplerControl.hpp"
#include "Config.h"
#include "Params.h"

// ─────────────────────────────────────────────────────────────────────────────
// Send-gain law: norm 0..1 (Sushi multi_send convention) → linear gain.
//
// Sushi multi_send uses a linear param range of -60..+12 dB where
//   norm 0.0       → -60 dB  → linear ≈ 0.001  (but we force to 0.0)
//   norm 0.8333333 →   0 dB  → linear  = 1.0   (matches CLAUDE.md: "0 dB = norm 0.8333333")
//   norm 1.0       → +12 dB  → linear  ≈ 3.981
//
// Range check: -60 + (5/6)*72 = -60 + 60 = 0 dB ✓  (span = 72 dB)
//
// KEY invariant: norm exactly 0 → 0.0 linear (true mute, -inf dB). No floor.
// ─────────────────────────────────────────────────────────────────────────────
namespace send_gain {

static constexpr float kSendDbMin  = -60.f;
static constexpr float kSendDbSpan =  60.f;  // sends: -60..0 dB (norm 1.0 = 0 dB, no boost)
static constexpr float kBoostDbSpan = 72.f;  // makeup: -60..+12 dB (boost allowed)

// One-pole smoother time constant for send gains (~5 ms click suppression).
static constexpr float kSendSmoothSeconds = 0.005f;

// Compute the one-pole coefficient given sample rate.
inline float smoothCoeff(float fs) {
    return std::exp(-1.f / (kSendSmoothSeconds * fs));
}

// Send/level law: normalized → linear, hard mute at 0, CAPPED at 0 dB (norm 1.0).
// +12 dB headroom was removed — useless and risky for sends (user request).
inline float normToLin(float norm) {
    if (norm <= 0.f) return 0.f;
    const float db = kSendDbMin + norm * kSendDbSpan;
    return std::pow(10.f, db / 20.f);
}

// Makeup law: same hard mute at 0, but norm 0.8333 = 0 dB, norm 1.0 = +12 dB.
// Compressor makeup legitimately boosts, so it keeps the +12 dB span.
inline float normToLinBoost(float norm) {
    if (norm <= 0.f) return 0.f;
    const float db = kSendDbMin + norm * kBoostDbSpan;
    // NOTE (2026-07-20): story 1.4 briefly added a 1e-4 dB snap to exactly 1.0
    // HERE. Moved out — this function is SHARED, and MOSES_BAND1..4_MAKEUP call it
    // with the same 0.8333333 default, so the snap silently changed four
    // already-shipped ParamIds whose mapping AD-4 freezes for life. The snap now
    // lives in outStageGain() below, scoped to the two output gains that need it.
    return std::pow(10.f, db / 20.f);
}

// Output-stage gain law (Story 1.4). Identical to normToLinBoost EXCEPT that the
// canonical 0 dB point returns EXACTLY 1.0.
//
// Why the snap is needed: 0 dB sits at norm = 60/72 = 0.8333..., which is not
// representable in float, so the computed dB lands a hair off zero and pow()
// returns 0.99999972. That is -2.4e-6 dB — audibly nothing — but it means the
// output stage's DEFAULT configuration is not a true bypass, and AC4/AC13 require
// it to be provably bit-transparent. Multiplying a buffer by 0.99999972 is not a
// no-op; multiplying by 1.0f is.
//
// Why it is NOT in normToLinBoost: see the note above. Scoping it here is the
// whole point — the shared law keeps the mapping AD-4 froze for Moses makeup.
//
// Why the runtime glide ALSO needs a relative epsilon (it is not redundant): this
// snap fixes the TARGET; the glide has to actually reach it. A fixed 1e-7 snap
// band is below ulp(1.0f) = 1.192e-7, so a gain descending toward unity would
// stall one ulp above the target forever. Both are required.
inline float outStageGain(float norm) {
    const float db = kSendDbMin + norm * kBoostDbSpan;
    if (norm <= 0.f) return 0.f;                 // exact hard mute
    if (std::fabs(db) < 1e-4f) return 1.f;       // exact unity, band far below control resolution
    return std::pow(10.f, db / 20.f);
}

} // namespace send_gain

class InputCore {
public:
    void setSampleRate(float fs) {
        fs_ = fs;
        for (auto& s : strip_) s.setSampleRate(fs);
        fxAStripL_.setSampleRate(fs); fxAStripR_.setSampleRate(fs);
        fxBStripL_.setSampleRate(fs); fxBStripR_.setSampleRate(fs);
        // FX-return strips: HP+LP enabled, default cutoffs; only Freq+Gain exposed.
        // fxA/fxB have NO HP_ON/LP_ON ParamId (unlike echo/verb) — this hardcoded
        // arm is the ONLY place the Low/High cut filters get enabled, so it must
        // run on BOTH L and R or that channel's cuts silently never engage.
        fxAStripL_.setHpOn(true); fxAStripL_.setLpOn(true);
        fxAStripR_.setHpOn(true); fxAStripR_.setLpOn(true);
        fxBStripL_.setHpOn(true); fxBStripL_.setLpOn(true);
        fxBStripR_.setHpOn(true); fxBStripR_.setLpOn(true);
        // The two FX send protection stages (2026-07-20). Same prepare() as the bus.
        fxASendLim_.prepare(fs);
        fxBSendLim_.prepare(fs);
        // Output-stage gain glide (Story 1.4): precomputed here so
        // process() never calls std::exp on the audio thread. 10 ms — an output
        // fader is swept by hand, and a 5 ms ramp on a full-scale bus is audible
        // as a step on fast moves.
        outGainCoef_ = 1.f - std::exp(-1.f / (0.010f * fs));
        // The two per-output protection stages (rescoped 2026-07-20). Same device
        // and same prepare() as the bus limiter.
        masterOutLim_.prepare(fs);
        boothOutLim_.prepare(fs);
        // Sampler LowCut high-pass (per channel), fixed 12 dB/oct slope.
        samplerHpL_.setParams((double)fs, samplerLowCutHz_, 0);
        samplerHpR_.setParams((double)fs, samplerLowCutHz_, 0);
        // Larsen killer (story 2.2): setSampleRate() also does the (non-RT)
        // applyConfig(), so the two instances are coherent before the first block.
        larsenC_.setSampleRate(fs);
        larsenD_.setSampleRate(fs);
        larsenA_.setSampleRate(fs);
        for (auto& g : gate_) g.setSampleRate(fs);
        verbLfo_.setSampleRate(fs);
        larsenB_.setSampleRate(fs);
        moses_.prepare(fs, 2, kMaxBlock);
        // MOSES_BYPASS crossfade: an integer sample count (441 at 44.1 kHz), and no
        // fade at prepare — the mix starts where the bypass already is.
        mosesXfadeStep_ = 1.f / std::max(1.f, std::round(kMosesXfadeSeconds * fs));
        mosesBypassMix_ = mosesBypassTarget_;
        // Subroar phase alignment (see process()): one mono LR allpass biquad per
        // Moses crossover, on Moses' CLAMPED crossovers, re-synced on every change.
        for (auto& ap : roarAp_) { ap.prepare(fs, 1); ap.setType(moses::LinkwitzRileyFilter::Type::allpass); }
        syncRoarAllpass();
        valve_.setSampleRate(fs);
        bigknob_.init(double(fs));
        masterEq_.setSampleRate(fs);
        masterPeq_.setSampleRate(fs);
        masterLimiter_.prepare(fs);
        // No tweak reaches the siren any more: oversampling is fixed. adaptiveBudget stays off: on a slower
        // CPU it would tighten the budget into the clipping regime described at the include.
#ifndef ENGINE_SIREN_OFFCORE
        sirenParams_.oversample = nxsiren::kOversample;
        siren_.setParameters(sirenParams_);
        siren_.prepare((double)fs, (int)kMaxBlock);
#endif
        grainShifter_.reset(fs);
        dubwize_.prepare((double)fs, (int)kMaxBlock);
        dubPpA_.prepare((double)fs, (int)kMaxBlock);
        dubPpB_.prepare((double)fs, (int)kMaxBlock);
        echoStripL_.setSampleRate(fs); echoStripR_.setSampleRate(fs);
        verbInStrip_.setSampleRate(fs);
        verbOutStripL_.setSampleRate(fs); verbOutStripR_.setSampleRate(fs);
        vbPredelay_.reset(fs, 500.f);
        // revmodel is sample-rate-agnostic (tuned for 44.1/48 kHz; no init call needed)
        sampler_.setHostSampleRate((double) fs);
        sendSmoothCoeff_ = send_gain::smoothCoeff(fs);
        // Meter shm: map once at setup (non-RT), claim slot 0 (Moses).
        // Gracefully no-ops if /dev/shm is unavailable (no crash).
        if (!meterWriter_.isMapped()) {
            if (meterWriter_.map())
                meterWriter_.claim(0); // slot 0 = Moses (per CLAUDE.md meter map)
        }
        if (!meterWriterMaster_.isMapped()) {
            if (meterWriterMaster_.map())
                meterWriterMaster_.claim(7); // slot 7 = master limiter
        }
        if (!meterWriterSiren_.isMapped()) {
            if (meterWriterSiren_.map())
                meterWriterSiren_.claim(8); // slot 8 = siren LED level
        }
        // Output stage (Story 1.4): slot 9 = master out, slot 10 = booth out.
        // Both are POST gain and POST limiter/clip — what actually leaves the box.
        // Deliberately NOT slot 7: that one measures the bus (pre-gain), so a level
        // LED fed from it would not follow the output fader.
        if (!meterWriterMasterOut_.isMapped()) {
            if (meterWriterMasterOut_.map())
                meterWriterMasterOut_.claim(9);  // slot 9 = master out
        }
        if (!meterWriterBoothOut_.isMapped()) {
            if (meterWriterBoothOut_.map())
                meterWriterBoothOut_.claim(10);  // slot 10 = booth out
        }
        // FX sends (2026-07-20): slot 11 = fxA send, slot 12 = fxB send. Added with
        // the send limiters — the old "no meter on the FX send" rule rested on the
        // sends being protected by an always-on saturator instead of by the
        // operator. With a real limiter there, its gain reduction has to be visible.
        if (!meterWriterFxASend_.isMapped()) {
            if (meterWriterFxASend_.map())
                meterWriterFxASend_.claim(11);   // slot 11 = fxA send
        }
        if (!meterWriterFxBSend_.isMapped()) {
            if (meterWriterFxBSend_.map())
                meterWriterFxBSend_.claim(12);   // slot 12 = fxB send
        }
        // Gain-pot level meters: slots 1-4 = input strips A-D, 5 = fxA, 6 = fxB.
        for (int s = 0; s < 6; ++s) {
            if (!meterWriterStrip_[s].isMapped()) {
                if (meterWriterStrip_[s].map())
                    meterWriterStrip_[s].claim(1 + s);
            }
        }
        // Larsen killer notch state: slot 13 = C, 14 = D, 15 = A, 16 = B (A/B added 2026-07-24).
        // Layout matches slot 0 (Moses): values[0..3] = notch freq Hz (0 = free), values[4..7] =
        // depth dB (<= 0). No flags use. The s->slot->instance mapping must match the publish loop.
        for (int s = 0; s < 4; ++s) {
            if (!meterWriterLarsen_[s].isMapped()) {
                if (meterWriterLarsen_[s].map())
                    meterWriterLarsen_[s].claim(13 + s);
            }
        }
        // Noise gates (story 2.4): slot 26, values[0..3] = gate gain A-D (0..1, 1 = open),
        // values[4..7] = 1 if that gate is enabled, else 0 (its LED is then off).
        if (!meterWriterGate_.isMapped()) {
            if (meterWriterGate_.map())
                meterWriterGate_.claim(26);
        }
    }

    // ─────────────────────────────────────────────────────────────────────
    // Phase 3 Task 3: canonical default norms — ONE default per ParamId, served
    // by defaultNorm() (below). applyDefaults() drives setParam for every id from
    // it so the DSP state and the paramNorm_ snapshot are consistent by
    // construction. (Was a positional kDefaultNorm[] table; replaced by an
    // order-independent switch after a desync silently muted the output.)
    //
    // Derivation: each entry is the inverse of the corresponding param_conv
    // function evaluated at the DSP value the old applyDefaults set:
    //   norm = (dsp_value - range_min) / (range_max - range_min)
    //
    // Moses compressor defaults → TRANSPARENT (product-owner requirement):
    //   threshold norm 1.0  →  dB = -40 + 1.0*40 =  0 dB  (no compression)
    //   ratio     norm 0.0  →  ratio = 1 + 0.0*15 = 1:1   (unity ratio)
    //   makeup    norm 0.8333333 → 0 dB linear (send_gain::normToLin = 1.0)
    //   kill      norm 0.0  → off
    // These match the BandCompressor/MultibandCompressor constructor defaults
    // so the default sound is UNCHANGED.
    //
    // NXStrip constructor defaults (not set by old applyDefaults → preserved here):
    //   hpOn=false(0.0), hpFreq=80Hz→(80-10)/1990≈0.03518, hpQ=0.707→(0.707-0.3)/3.7≈0.11
    //   lpOn=false(0.0), lpFreq=8000Hz→(8000-20)/19980≈0.39940, lpQ=0.707→same≈0.11
    //   eqOn: applyDefaults sets true (norm 1.0); EQ gains 0 dB → norm 0.5 each
    //   gain 0 dB→(-60+n*84)→n=60/84≈0.71429; trim 0 dB→(-60+n*72)→n=60/72=0.83333
    //   satOn=false(0.0); satDrive=1→(1-1)/31=0.0; satWarmth=0→0.0
    // ─────────────────────────────────────────────────────────────────────

    // ─────────────────────────────────────────────────────────────────────
    // defaultNorm(): canonical per-parameter default (normalized 0..1).
    // Order-INDEPENDENT replacement for the old positional kDefaultNorm[] table.
    // A switch with NO `default:` makes -Wswitch flag any ParamId added without
    // a default — the exact desync that shifted the Moses block by 20 and muted
    // the dry output. Equivalence with the (now-removed) table was proven by a
    // compile-time static_assert during the refactor.
    // ─────────────────────────────────────────────────────────────────────
    static constexpr float defaultNorm(ParamId p) noexcept {
        using P = ParamId;
        switch (p) {
        case P::STRIP_A_HP_ON: return 0.f;
        case P::STRIP_A_HP_FREQ: return 0.03518f;
        case P::STRIP_A_HP_Q: return 0.11f;
        case P::STRIP_A_LP_ON: return 0.f;
        case P::STRIP_A_LP_FREQ: return 0.39940f;
        case P::STRIP_A_LP_Q: return 0.11f;
        case P::STRIP_A_EQ_ON: return 1.f;
        case P::STRIP_A_EQ_LOW: return 0.5f;
        case P::STRIP_A_EQ_MID: return 0.5f;
        case P::STRIP_A_EQ_HIGH: return 0.5f;
        case P::STRIP_A_GAIN: return 0.71429f;
        case P::STRIP_A_TRIM: return 0.83333f;
        case P::STRIP_A_SAT_ON: return 0.f;
        case P::STRIP_A_SAT_DRIVE: return 0.f;
        case P::STRIP_A_SAT_WARMTH: return 0.f;
        case P::STRIP_B_HP_ON: return 0.f;
        case P::STRIP_B_HP_FREQ: return 0.03518f;
        case P::STRIP_B_HP_Q: return 0.11f;
        case P::STRIP_B_LP_ON: return 0.f;
        case P::STRIP_B_LP_FREQ: return 0.39940f;
        case P::STRIP_B_LP_Q: return 0.11f;
        case P::STRIP_B_EQ_ON: return 1.f;
        case P::STRIP_B_EQ_LOW: return 0.5f;
        case P::STRIP_B_EQ_MID: return 0.5f;
        case P::STRIP_B_EQ_HIGH: return 0.5f;
        case P::STRIP_B_GAIN: return 0.71429f;
        case P::STRIP_B_TRIM: return 0.83333f;
        case P::STRIP_B_SAT_ON: return 0.f;
        case P::STRIP_B_SAT_DRIVE: return 0.f;
        case P::STRIP_B_SAT_WARMTH: return 0.f;
        case P::STRIP_C_HP_ON: return 0.f;
        case P::STRIP_C_HP_FREQ: return 0.03518f;
        case P::STRIP_C_HP_Q: return 0.11f;
        case P::STRIP_C_LP_ON: return 0.f;
        case P::STRIP_C_LP_FREQ: return 0.39940f;
        case P::STRIP_C_LP_Q: return 0.11f;
        case P::STRIP_C_EQ_ON: return 1.f;
        case P::STRIP_C_EQ_LOW: return 0.5f;
        case P::STRIP_C_EQ_MID: return 0.5f;
        case P::STRIP_C_EQ_HIGH: return 0.5f;
        case P::STRIP_C_GAIN: return 0.71429f;
        case P::STRIP_C_TRIM: return 0.83333f;
        case P::STRIP_C_SAT_ON: return 0.f;
        case P::STRIP_C_SAT_DRIVE: return 0.f;
        case P::STRIP_C_SAT_WARMTH: return 0.f;
        case P::STRIP_D_HP_ON: return 0.f;
        case P::STRIP_D_HP_FREQ: return 0.03518f;
        case P::STRIP_D_HP_Q: return 0.11f;
        case P::STRIP_D_LP_ON: return 0.f;
        case P::STRIP_D_LP_FREQ: return 0.39940f;
        case P::STRIP_D_LP_Q: return 0.11f;
        case P::STRIP_D_EQ_ON: return 1.f;
        case P::STRIP_D_EQ_LOW: return 0.5f;
        case P::STRIP_D_EQ_MID: return 0.5f;
        case P::STRIP_D_EQ_HIGH: return 0.5f;
        case P::STRIP_D_GAIN: return 0.71429f;
        case P::STRIP_D_TRIM: return 0.83333f;
        case P::STRIP_D_SAT_ON: return 0.f;
        case P::STRIP_D_SAT_DRIVE: return 0.f;
        case P::STRIP_D_SAT_WARMTH: return 0.f;
        case P::SENDS_A_G1: return 0.f;
        case P::SENDS_A_G2: return 0.f;
        case P::SENDS_A_G3: return 0.f;
        case P::SENDS_A_G4: return 0.f;
        case P::SENDS_A_G5: return 1.f;
        case P::SENDS_A_G6: return 0.f;
        case P::SENDS_A_G7: return 0.f;
        case P::SENDS_A_G8: return 0.f;
        case P::SENDS_B_G1: return 0.f;
        case P::SENDS_B_G2: return 0.f;
        case P::SENDS_B_G3: return 0.f;
        case P::SENDS_B_G4: return 0.f;
        case P::SENDS_B_G5: return 1.f;
        case P::SENDS_B_G6: return 0.f;
        case P::SENDS_B_G7: return 0.f;
        case P::SENDS_B_G8: return 0.f;
        case P::SENDS_C_G1: return 0.f;
        case P::SENDS_C_G2: return 0.f;
        case P::SENDS_C_G3: return 0.f;
        case P::SENDS_C_G4: return 0.f;
        case P::SENDS_C_G5: return 1.f;
        case P::SENDS_C_G6: return 0.f;
        case P::SENDS_C_G7: return 0.f;
        case P::SENDS_C_G8: return 0.f;
        case P::SENDS_D_G1: return 0.f;
        case P::SENDS_D_G2: return 0.f;
        case P::SENDS_D_G3: return 0.f;
        case P::SENDS_D_G4: return 0.f;
        case P::SENDS_D_G5: return 1.f;
        case P::SENDS_D_G6: return 0.f;
        case P::SENDS_D_G7: return 0.f;
        case P::SENDS_D_G8: return 0.f;
        // Subroar grill distortion: moderate drive, mid emphasis, some diode,
        // fold off, LPF mid (~150 Hz), Level 0 dB (send_gain norm 0.8333).
        case P::SUBROAR_DRIVE: return 0.4f;
        case P::SUBROAR_EMPHASIS: return 0.5f;
        case P::SUBROAR_DIODE: return 0.3f;
        case P::SUBROAR_FOLD: return 0.f;
        case P::SUBROAR_LPF_FREQ: return 0.5f;
        case P::SUBROAR_LEVEL: return 1.f;         // 0 dB overall (capped send law)
        case P::SUBROAR_MIX: return 0.f;          // 100% dry by default
        case P::BIGKNOB_MODE: return 0.f;
        case P::BIGKNOB_FREQ: return 0.5f;
        case P::BIGKNOB_QUANTIZE: return 1.f;
        case P::BIGKNOB_RESO: return 0.15f;
        case P::BIGKNOB_RESO_MODE: return 0.f;
        case P::BIGKNOB_COLOR: return 0.f;
        case P::BIGKNOB_GAIN: return 0.5f;
        case P::FX_BIGKNOB_MODE: return 0.f;
        case P::FX_BIGKNOB_FREQ: return 0.003012f;
        case P::FX_BIGKNOB_QUANTIZE: return 1.f;
        case P::FX_BIGKNOB_RESO: return 0.15f;
        case P::FX_BIGKNOB_RESO_MODE: return 0.f;
        case P::FX_BIGKNOB_COLOR: return 0.f;
        case P::FX_BIGKNOB_GAIN: return 0.5f;
        case P::ECHO_STRIP_HP_ON: return 1.f;
        case P::ECHO_STRIP_HP_FREQ: return 0.05528f;
        case P::ECHO_STRIP_HP_Q: return 0.10811f;
        case P::ECHO_STRIP_GAIN: return 0.71429f;
        case P::VERB_IN_HP_ON: return 1.f;
        case P::VERB_IN_HP_FREQ: return 0.03518f;
        case P::VERB_IN_HP_Q: return 0.10811f;
        case P::VERB_IN_LP_ON: return 1.f;
        case P::VERB_IN_LP_FREQ: return 0.39940f;
        case P::VERB_IN_LP_Q: return 0.10811f;
        case P::VERB_IN_GAIN: return 0.71429f;
        case P::VERB_OUT_HP_ON: return 1.f;
        case P::VERB_OUT_HP_FREQ: return 0.03518f;
        case P::VERB_OUT_HP_Q: return 0.10811f;
        // LP on, at 20 kHz (2026-11-30): it was off with nothing to turn it on, so the reverb's
        // High Cut knob did nothing. At 20 kHz it barely touches the top (like the FX return strips).
        case P::VERB_OUT_LP_ON: return 1.f;
        case P::VERB_OUT_LP_FREQ: return 1.f;
        case P::VERB_OUT_LP_Q: return 0.11f;
        case P::VERB_OUT_GAIN: return 0.71429f;
        case P::FXA_STRIP_GAIN: return 0.71429f;  // 0 dB (StripGain law)
        case P::FXB_STRIP_GAIN: return 0.71429f;  // 0 dB
        case P::REVERB_WET: return 1.f;
        case P::REVERB_DRY: return 0.f;
        case P::REVERB_ROOM_SIZE: return 0.7f;
        case P::REVERB_DAMP: return 0.5f;
        case P::MASTER_EQ_B0: return 0.5f;
        case P::MASTER_EQ_B1: return 0.5f;
        case P::MASTER_EQ_B2: return 0.5f;
        case P::MASTER_EQ_B3: return 0.5f;
        case P::MASTER_EQ_B4: return 0.5f;
        case P::MASTER_EQ_B5: return 0.5f;
        case P::MASTER_EQ_B6: return 0.5f;
        case P::MASTER_EQ_B7: return 0.5f;
        case P::MASTER_EQ_B8: return 0.5f;
        case P::MASTER_EQ_B9: return 0.5f;
        case P::MASTER_EQ_B10: return 0.5f;
        case P::MASTER_EQ_B11: return 0.5f;
        case P::MASTER_EQ_B12: return 0.5f;
        case P::SIREN_TONE: return 0.33333f;      // position 2 of 4
        case P::SIREN_MODE: return 0.f;
        case P::SIREN_SPEED: return 0.33333f;
        case P::SIREN_VOLUME: return 0.5f;        // same place in the mix as the old engine's -6 dB
        case P::SIREN_TONE_BTN: return 0.f;
        case P::SIREN_SIREN_BTN: return 0.f;
        case P::SIREN_TRIGGER: return 0.f;
        case P::SIREN_HOLD: return 0.f;
        // Deprecated (accepted, ignored): see Params.h.
        case P::SIREN_CHARGE: case P::SIREN_DISCHARGE: case P::SIREN_AMOUNT: case P::SIREN_DRIVE:
        case P::SIREN_OVERSAMPLE: case P::SIREN_MODEL: case P::SIREN_COLL_TAU: case P::SIREN_FALL_TAU:
            return 0.f;
        // Master safety stage: both enabled by default (protective ceiling).
        case P::MASTER_LIMITER_ENABLED: return 1.f;
        case P::MASTER_CLIP_ENABLED:    return 1.f;
        case P::MOSES_BYPASS:           return 0.f;  // Moses active by default
        case P::METER_TAP_PRE: return 0.f; // default: post-gain
        case P::MASTER_LIM_THRESHOLD:  return 0.916667f; // -1 dBFS
        case P::MASTER_LIM_ATTACK_MS:  return 0.090909f; // 1 ms
        case P::MASTER_LIM_RELEASE_MS: return 0.142857f; // 80 ms
        case P::MASTER_CLIP_KNEE:      return 0.75f;     // -3 dBFS
        case P::MASTER_CLIP_CEILING:   return 1.f;       // 0 dBFS
        case P::GRAINDR_DRYWET: return 1.f;
        case P::GRAINDR_PITCH_SHIFT: return 0.708333f; // +5 st  ((5+12)/24)
        case P::GRAINDR_FINE_TUNE: return 0.5f;
        case P::GRAINDR_GRAIN_SIZE: return 0.097959f;  // 25 ms (piecewise: (25-1)/245)
        case P::GRAINDR_TEXTURE: return 0.5f;
        case P::GRAINDR_STRETCH: return 0.f;
        case P::GRAINDR_FEEDBACK: return 0.f;
        case P::GRAINDR_SHIMMER: return 0.70f;         // 70%
        case P::GRAINDR_SHIMMER_HI_CUT: return 0.36306f;
        case P::GRAINDR_PLAYBACK_DIR: return 0.f;
        case P::GRAINDR_TONE_TYPE: return 1.f;         // Digital (ANALOG=0, DIGITAL=1)
        case P::GRAINDR_MOD_FREQ: return 0.04809f;
        case P::GRAINDR_MOD_DEPTH: return 0.f;
        case P::GRAINDR_MOD_WAVE: return 0.f;
        case P::GRAINDR_LOW_CUT: return 0.f;   // 20 Hz (transparent)
        case P::DUBWIZE_MIX: return 0.5f;
        case P::DUBWIZE_TIME: return 0.09955f;
        case P::DUBWIZE_FEEDBACK: return 0.5f;
        case P::DUBWIZE_TONE_TYPE: return 1.f;
        case P::DUBWIZE_TAPE_DRIVE: return 0.f;
        case P::DUBWIZE_TAPE_COMP: return 0.f;
        case P::DUBWIZE_TAPE_AGE: return 0.5f;
        case P::DUBWIZE_MOD_RATE: return 0.f;
        case P::DUBWIZE_MOD_DEPTH: return 0.f;
        case P::DUBWIZE_MOD_ENABLED: return 0.f;
        case P::DUBWIZE_NOISE_LEVEL: return 0.f;
        case P::DUBWIZE_NOISE_ENABLED: return 0.f;
        case P::DUBWIZE_TAPE_BIAS: return 0.5f;
        case P::DUBWIZE_MOD_WAVE: return 1.0f;
        case P::DUBWIZE_CROSS_FEED: return 0.f;
        case P::DUBWIZE_TIME2: return 0.04952f;
        case P::DUBWIZE_TIME_LINK: return 1.f;
        case P::DUBWIZE_HOLD: return 0.f;
        case P::DUBWIZE_DELAY_ENABLED: return 1.f;
        case P::DUBWIZE_BEAT_MULTIPLY: return 0.625f;
        case P::DUBWIZE_TAP_TEMPO_ENABLED: return 0.f;
        case P::DUBWIZE_TAP_TEMPO_BUTTON: return 0.f;
        case P::DUBWIZE_TAP_INTERVAL: return 0.24962f;
        case P::DUBWIZE_TAP_TIME_SNAPSHOT: return 0.04952f;
        case P::DUBWIZE_HIGHCUT_FREQ: return 1.f;
        case P::DUBWIZE_HIGHCUT_Q: return 0.f;
        case P::DUBWIZE_LOWCUT_FREQ: return 0.f;
        case P::DUBWIZE_LOWCUT_Q: return 0.f;
        case P::DUBWIZE_FILTER_ENABLED: return 1.f; // hardwired on (UI switch removed)
        case P::DUBWIZE_BIT_CRUSH: return 0.f;
        case P::DUBWIZE_STEREO_SPREAD: return 0.f;
        case P::DUBWIZE_EFFECTS_ROUTING: return 0.5f;
        case P::DUBWIZE_PING_PONG: return 0.0f;   // off par défaut (DEFAULT_PING_PONG_PCT)
        case P::MOSES_BAND1_MAKEUP: return 0.83333f;
        case P::MOSES_BAND2_MAKEUP: return 0.83333f;
        case P::MOSES_BAND3_MAKEUP: return 0.83333f;
        case P::MOSES_BAND4_MAKEUP: return 0.83333f;
        case P::MOSES_BAND1_KILL: return 0.f;
        case P::MOSES_BAND2_KILL: return 0.f;
        case P::MOSES_BAND3_KILL: return 0.f;
        case P::MOSES_BAND4_KILL: return 0.f;
        case P::MOSES_XOVER_A: return 0.01535f;
        case P::MOSES_XOVER_B: return 0.00367f;
        case P::MOSES_XOVER_C: return 0.33244f;
        case P::MOSES_BAND1_THRESHOLD: return 1.f;
        case P::MOSES_BAND2_THRESHOLD: return 1.f;
        case P::MOSES_BAND3_THRESHOLD: return 1.f;
        case P::MOSES_BAND4_THRESHOLD: return 1.f;
        case P::MOSES_BAND1_RATIO: return 0.f;
        case P::MOSES_BAND2_RATIO: return 0.f;
        case P::MOSES_BAND3_RATIO: return 0.f;
        case P::MOSES_BAND4_RATIO: return 0.f;
        case P::MOSES_BAND1_ATTACK: return 0.09548f;
        case P::MOSES_BAND2_ATTACK: return 0.09548f;
        case P::MOSES_BAND3_ATTACK: return 0.09548f;
        case P::MOSES_BAND4_ATTACK: return 0.09548f;
        case P::MOSES_BAND1_RELEASE: return 0.04459f;
        case P::MOSES_BAND2_RELEASE: return 0.04459f;
        case P::MOSES_BAND3_RELEASE: return 0.04459f;
        case P::MOSES_BAND4_RELEASE: return 0.04459f;
        // Bell EQ — DEPRECATED 2026-11-30 (moved to MASTER_PEQ_*), ignored. Old defaults kept.
        case P::MOSES_BAND1_EQ_FREQ: return 0.5f;
        case P::MOSES_BAND2_EQ_FREQ: return 0.5f;
        case P::MOSES_BAND3_EQ_FREQ: return 0.5f;
        case P::MOSES_BAND4_EQ_FREQ: return 0.5f;
        case P::MOSES_BAND1_EQ_GAIN: return 0.5f;
        case P::MOSES_BAND2_EQ_GAIN: return 0.5f;
        case P::MOSES_BAND3_EQ_GAIN: return 0.5f;
        case P::MOSES_BAND4_EQ_GAIN: return 0.5f;
        case P::MOSES_BAND1_EQ_Q: return 0.2445f;
        case P::MOSES_BAND2_EQ_Q: return 0.2445f;
        case P::MOSES_BAND3_EQ_Q: return 0.2445f;
        case P::MOSES_BAND4_EQ_Q: return 0.2445f;
        case P::FX_BIGKNOB_BYPASS: return 1.f;   // FX master filter bypassed by default
        // SampleTower
        case P::SAMPLER_SPEED:       return 0.47368f;  // 1.0x
        case P::SAMPLER_LOWCUT_FREQ: return 0.010204f; // 30 Hz
        case P::SAMPLER_GAIN:        return 1.f;        // 0 dB (capped send law)
        // FX A/B return strip HP/LP cutoffs
        case P::FXA_STRIP_HP_FREQ: return 0.03518f;     // ~80 Hz
        // 20 kHz (wide open). An external FX loop must be TRANSPARENT by default —
        // whoever wants a darker return pulls High cut down themselves. Was 0.39940
        // (~8 kHz), which quietly dulled every hardware unit patched into the loop
        // (story-1.3 code review, 2026-07-19). NB: fxA/fxB have no LP_ON ParamId
        // (unlike echo/verb), so the filter stays in circuit — at 20 kHz it is
        // effectively transparent over the audio band.
        case P::FXA_STRIP_LP_FREQ: return 1.0f;         // 20 kHz (wide open)
        case P::FXB_STRIP_HP_FREQ: return 0.03518f;
        case P::FXB_STRIP_LP_FREQ: return 1.0f;         // 20 kHz — see FXA above
        // DEPRECATED 2026-07-20 — accepted but ignored. Kept at 1.f so the value
        // on the wire is unchanged for any client still sending it. The real send
        // protection is FXA_SEND_* / FXB_SEND_* below.
        case P::FX_SEND_SAT_ON: return 1.f;
        // FX send protection (2026-07-20). Same device, same control set and the
        // SAME defaults as the bus and the output stages — the sends are the only
        // outputs with nothing else downstream, so they are protected by default.
        case P::FXA_SEND_LIM_ENABLED:
        case P::FXB_SEND_LIM_ENABLED:    return 1.f;        // ON
        case P::FXA_SEND_LIM_THRESHOLD:
        case P::FXB_SEND_LIM_THRESHOLD:  return 0.916667f;  // -1 dBFS
        case P::FXA_SEND_LIM_ATTACK_MS:
        case P::FXB_SEND_LIM_ATTACK_MS:  return 0.090909f;  // 1 ms
        case P::FXA_SEND_LIM_RELEASE_MS:
        case P::FXB_SEND_LIM_RELEASE_MS: return 0.142857f;  // 80 ms
        case P::FXA_SEND_CLIP_ENABLED:
        case P::FXB_SEND_CLIP_ENABLED:   return 1.f;        // ON
        case P::FXA_SEND_CLIP_KNEE:
        case P::FXB_SEND_CLIP_KNEE:      return 0.75f;      // -3 dBFS
        case P::FXA_SEND_CLIP_CEILING:
        case P::FXB_SEND_CLIP_CEILING:   return 1.f;        // 0 dBFS
        // Output stage (Story 1.4, rescoped 2026-07-20). 0.8333333 = 0 dB on the
        // normToLinBoost law — NOT 1.0, which is the top of the law (+12 dB).
        // A missing case here would ship a silently muted output or a silently
        // disabled protection stage, and because preset recall applies defaults
        // first then overlays keys (AD-12 replace semantics), it would stay that
        // way on every recall.
        case P::MASTER_GAIN:    return 0.8333333f;   // 0 dB
        case P::BOOTH_GAIN:     return 0.8333333f;   // 0 dB
        // Per-output limiter + soft clip. Values MIRROR the bus stage above
        // (MASTER_LIMITER_ENABLED / MASTER_LIM_* / MASTER_CLIP_*) so an untouched
        // box behaves identically at both stages.
        case P::MASTER_OUT_LIM_ENABLED:
        case P::BOOTH_OUT_LIM_ENABLED:    return 1.f;        // ON
        case P::MASTER_OUT_LIM_THRESHOLD:
        case P::BOOTH_OUT_LIM_THRESHOLD:  return 0.916667f;  // -1 dBFS
        case P::MASTER_OUT_LIM_ATTACK_MS:
        case P::BOOTH_OUT_LIM_ATTACK_MS:  return 0.090909f;  // 1 ms
        case P::MASTER_OUT_LIM_RELEASE_MS:
        case P::BOOTH_OUT_LIM_RELEASE_MS: return 0.142857f;  // 80 ms
        case P::MASTER_OUT_CLIP_ENABLED:
        case P::BOOTH_OUT_CLIP_ENABLED:   return 1.f;        // ON
        case P::MASTER_OUT_CLIP_KNEE:
        case P::BOOTH_OUT_CLIP_KNEE:      return 0.75f;      // -3 dBFS
        case P::MASTER_OUT_CLIP_CEILING:
        case P::BOOTH_OUT_CLIP_CEILING:   return 1.f;        // 0 dBFS
        // Reverb stereo width + predelay
        case P::REVERB_WIDTH: return 1.f;               // full width (freeverb default)
        case P::REVERB_PREDELAY: return 0.f;
        // Per-source FX sends (off) + grain return gain (0 dB)
        case P::SAMPLER_ECHO_SEND:  return 0.f;
        case P::SAMPLER_VERB_SEND:  return 0.f;
        case P::SAMPLER_GRAIN_SEND: return 0.f;
        case P::SIREN_ECHO_SEND:    return 0.f;
        case P::SIREN_VERB_SEND:    return 0.f;
        case P::SIREN_GRAIN_SEND:   return 0.f;
        case P::GRAIN_GAIN:         return 1.f;          // 0 dB (capped send law)
        // Larsen killer (story 2.2). OFF by default: a feature, not a
        // protection — by default the engine behaves exactly as today.
        case P::LARSEN_C_ENABLED:   return 0.f;
        case P::LARSEN_D_ENABLED:   return 0.f;
        case P::LARSEN_A_ENABLED:   return 0.f;          // A/B off by default too (2026-07-24)
        case P::LARSEN_B_ENABLED:   return 0.f;
        case P::LARSEN_SENSITIVITY: return 0.5f;         // 11.5 dB / 165 ms (SHARED across A/B/C/D)
        case P::LARSEN_MAX_DEPTH_DB:return 0.4f;         // -6 + 0.4*(-30) = -18 dB
        case P::LARSEN_NOTCH_Q:     return 0.30434783f;  // 5 + 0.30434783*115 = 40
        case P::LARSEN_AUTO_RELEASE:return 0.f;          // off
        case P::LARSEN_CLEAR:       return 0.f;          // momentary
        case P::DUBWIZE_DECIM_ENABLED: return 0.f;       // off: the pre-2026-09-24 sound
        case P::LED_BRIGHTNESS:     return 0.70711f;     // byte 128, the faceplate's former fixed level
        case P::LED_RAINBOW:        return 0.f;          // off, never persisted
        case P::LED_COLOR_GREEN:    return param_conv::ledColorNorm(param_conv::kLedGreen);
        case P::LED_COLOR_AMBER:    return param_conv::ledColorNorm(param_conv::kLedAmber);
        case P::LED_COLOR_RED:      return param_conv::ledColorNorm(param_conv::kLedRed);
        case P::LED_COLOR_GR:       return param_conv::ledColorNorm(param_conv::kLedGr);
        case P::LED_COLOR_CLIP:     return param_conv::ledColorNorm(param_conv::kLedClip);
        case P::LED_CLIP_MODE:      return 0.f;          // clip white off
        case P::LED_VU_MODE:        return 0.f;          // master stereo, the faceplate as built
        case P::SURFACE_IDLE_ENABLED: return 1.f;        // standby animation on
        case P::SURFACE_IDLE_DELAY: return 20.f / 2530.f; // 10 + 20 = 30 s
        case P::SURFACE_SEND_A_SLOT: return 5.f / 7.f;   // slot 6, fxA bus: the faceplate as printed
        case P::SURFACE_SEND_B_SLOT: return 6.f / 7.f;   // slot 7, fxB bus
        case P::SURFACE_BOOTH_INPUT: return 0.f;         // Booth pot on the booth level, as printed
        case P::SURFACE_BOOTH_SLOT:  return 2.f / 7.f;   // slot 3, roar (used once an input is chosen)
        // Master parametric EQ: 100 / 400 / 1600 / 6400 Hz (norm = log(hz/20)/log(1000)), 0 dB, Q 0.707.
        case P::MASTER_PEQ_B1_FREQ: return 0.232990f;
        case P::MASTER_PEQ_B2_FREQ: return 0.433677f;
        case P::MASTER_PEQ_B3_FREQ: return 0.634363f;
        case P::MASTER_PEQ_B4_FREQ: return 0.835050f;
        case P::MASTER_PEQ_B1_GAIN:
        case P::MASTER_PEQ_B2_GAIN:
        case P::MASTER_PEQ_B3_GAIN:
        case P::MASTER_PEQ_B4_GAIN: return 0.5f;
        case P::MASTER_PEQ_B1_Q:
        case P::MASTER_PEQ_B2_Q:
        case P::MASTER_PEQ_B3_Q:
        case P::MASTER_PEQ_B4_Q:    return 0.2445f;
        // Input noise gates: off, -50 dB, 80 dB range, 1 ms attack, 50 ms hold, 150 ms release.
        case P::GATE_A_ENABLED: case P::GATE_B_ENABLED:
        case P::GATE_C_ENABLED: case P::GATE_D_ENABLED:     return 0.f;
        case P::GATE_A_THRESHOLD: case P::GATE_B_THRESHOLD:
        case P::GATE_C_THRESHOLD: case P::GATE_D_THRESHOLD: return 0.375f;      // -50 dB
        case P::GATE_A_RANGE: case P::GATE_B_RANGE:
        case P::GATE_C_RANGE: case P::GATE_D_RANGE:         return 1.f;         // 80 dB
        case P::GATE_A_ATTACK: case P::GATE_B_ATTACK:
        case P::GATE_C_ATTACK: case P::GATE_D_ATTACK:       return 0.370512f;   // 1 ms = ln 10 / ln 500
        case P::GATE_A_HOLD: case P::GATE_B_HOLD:
        case P::GATE_C_HOLD: case P::GATE_D_HOLD:           return 0.1f;        // 50 ms
        case P::GATE_A_RELEASE: case P::GATE_B_RELEASE:
        case P::GATE_C_RELEASE: case P::GATE_D_RELEASE:     return 0.567690f;   // 150 ms = ln 30 / ln 400
        // Reverb LFO filter: off, 1 kHz, Q 2, +9 dB, 1 octave, 0.5 Hz.
        case P::VERB_LFO_ENABLED: return 0.f;
        case P::VERB_LFO_FREQ:    return 0.590272f;   // ln 20 / ln 160
        case P::VERB_LFO_RES:     return 0.462756f;   // ln 4 / ln 20
        case P::VERB_LFO_GAIN:    return 0.8f;
        case P::VERB_LFO_DEPTH:   return 0.25f;
        case P::VERB_LFO_RATE:    return 0.384311f;   // ln 10 / ln 400
        case P::PUNCH_ALL:        return 0.f;
        case P::_COUNT: break;
        }
        return 0.f; // unreachable for valid ids; satisfies -Wreturn-type
    }

    // ─────────────────────────────────────────────────────────────────────
    // applyDefaults(): single-source canonical default boot.
    // Drives setParam for every ParamId from defaultNorm() so that
    // DSP state + paramNorm_ snapshot are consistent from the first sample.
    // Post-loop:
    //   (1) Snap sendGain_ to match sendNorm_ (no ramp at startup).
    //   (2) Set Dubwize EffectsParams (no ParamId covers routing/fx; direct call).
    //   (3) Mute the reverb tail (clear allpass/comb state after setroomsize).
    // ─────────────────────────────────────────────────────────────────────
    void applyDefaults() {
        // Table-driven: apply every param through setParam so DSP + snapshot agree.
        // This now includes DUBWIZE_EFFECTS_ROUTING / DUBWIZE_FILTER_ENABLED /
        // DUBWIZE_BIT_CRUSH / DUBWIZE_STEREO_SPREAD via the new ParamIds,
        // so the direct setEffectsParameters() stub is no longer needed here.
        for (size_t i = 0; i < (size_t)ParamId::_COUNT; ++i)
            setParam(static_cast<ParamId>(i), defaultNorm(static_cast<ParamId>(i)));

        // Snap smoothed send gains to target (no ramp at startup).
        for (int inp = 0; inp < 4; ++inp)
            for (int slot = 0; slot < 8; ++slot)
                sendGain_[inp][slot] = send_gain::normToLin(sendNorm_[inp][slot]);

        // Snap the output-stage gains to target too (Story 1.4) — otherwise the
        // first ~10 ms after boot fades up from whatever the members were
        // initialised to. The two protection stages need no snap: their setters
        // apply immediately and they are level-dependent, not ramped.
        masterGain_ = masterGainTarget_;
        boothGain_  = boothGainTarget_;
        // Same for the MOSES_BYPASS crossfade: no 10 ms fade at boot.
        mosesBypassMix_ = mosesBypassTarget_;

        // Mute the Freeverb tail (clear allpass/comb state).
        reverb_.mute();
    }

    // ─────────────────────────────────────────────────────────────────────
    // Phase 3 Task 1: flat setParam control surface.
    // norm01 is the Sushi-normalized 0..1 value (same convention as
    // initial_state in nexus-preamp-mc.json).  Call from audio thread
    // (or drainParams — both are audio-thread-only).
    // ─────────────────────────────────────────────────────────────────────
    void setParam(ParamId id, float norm01) {
        using namespace param_conv;
        using P = ParamId;
        // Phase 3 Task 3: record normalized value for snapshot/query.
        // Relaxed store — the paramNorm_ array is read from the ControlServer
        // thread (also a non-RT thread) via snapshot(); no RT ordering needed.
        paramNorm_[(size_t)id].store(norm01, std::memory_order_relaxed);
        // helper: apply the same setter to all 4 input strips by index
        auto& sA = strip_[0]; auto& sB = strip_[1];
        auto& sC = strip_[2]; auto& sD = strip_[3];
        switch (id) {
        // ── Input strip A ────────────────────────────────────────────
        case P::STRIP_A_HP_ON:      sA.setHpOn(toBool(norm01));          break;
        case P::STRIP_A_HP_FREQ:    sA.setHpFreq(toHpFreq(norm01));      break;
        case P::STRIP_A_HP_Q:       sA.setHpQ(toHpQ(norm01));            break;
        case P::STRIP_A_LP_ON:      sA.setLpOn(toBool(norm01));          break;
        case P::STRIP_A_LP_FREQ:    sA.setLpFreq(toLpFreq(norm01));      break;
        case P::STRIP_A_LP_Q:       sA.setLpQ(toLpQ(norm01));            break;
        case P::STRIP_A_EQ_ON:      sA.setEqOn(toBool(norm01));          break;
        case P::STRIP_A_EQ_LOW:     sA.setEqLowGain(toEqGain(norm01));   break;
        case P::STRIP_A_EQ_MID:     sA.setEqMidGain(toEqGain(norm01));   break;
        case P::STRIP_A_EQ_HIGH:    sA.setEqHighGain(toEqGain(norm01));  break;
        case P::STRIP_A_GAIN:       sA.setGainLin(toStripGainLin(norm01)); break;
        case P::STRIP_A_TRIM:       sA.setTrimDb(toStripTrim(norm01));   break;
        case P::STRIP_A_SAT_ON:     sA.setSatOn(toBool(norm01));         break;
        case P::STRIP_A_SAT_DRIVE:  sA.setSatDrive(toSatDrive(norm01));  break;
        case P::STRIP_A_SAT_WARMTH: sA.setSatWarmth(toSatWarmth(norm01));break;
        // ── Input strip B ────────────────────────────────────────────
        case P::STRIP_B_HP_ON:      sB.setHpOn(toBool(norm01));          break;
        case P::STRIP_B_HP_FREQ:    sB.setHpFreq(toHpFreq(norm01));      break;
        case P::STRIP_B_HP_Q:       sB.setHpQ(toHpQ(norm01));            break;
        case P::STRIP_B_LP_ON:      sB.setLpOn(toBool(norm01));          break;
        case P::STRIP_B_LP_FREQ:    sB.setLpFreq(toLpFreq(norm01));      break;
        case P::STRIP_B_LP_Q:       sB.setLpQ(toLpQ(norm01));            break;
        case P::STRIP_B_EQ_ON:      sB.setEqOn(toBool(norm01));          break;
        case P::STRIP_B_EQ_LOW:     sB.setEqLowGain(toEqGain(norm01));   break;
        case P::STRIP_B_EQ_MID:     sB.setEqMidGain(toEqGain(norm01));   break;
        case P::STRIP_B_EQ_HIGH:    sB.setEqHighGain(toEqGain(norm01));  break;
        case P::STRIP_B_GAIN:       sB.setGainLin(toStripGainLin(norm01)); break;
        case P::STRIP_B_TRIM:       sB.setTrimDb(toStripTrim(norm01));   break;
        case P::STRIP_B_SAT_ON:     sB.setSatOn(toBool(norm01));         break;
        case P::STRIP_B_SAT_DRIVE:  sB.setSatDrive(toSatDrive(norm01));  break;
        case P::STRIP_B_SAT_WARMTH: sB.setSatWarmth(toSatWarmth(norm01));break;
        // ── Input strip C ────────────────────────────────────────────
        case P::STRIP_C_HP_ON:      sC.setHpOn(toBool(norm01));          break;
        case P::STRIP_C_HP_FREQ:    sC.setHpFreq(toHpFreq(norm01));      break;
        case P::STRIP_C_HP_Q:       sC.setHpQ(toHpQ(norm01));            break;
        case P::STRIP_C_LP_ON:      sC.setLpOn(toBool(norm01));          break;
        case P::STRIP_C_LP_FREQ:    sC.setLpFreq(toLpFreq(norm01));      break;
        case P::STRIP_C_LP_Q:       sC.setLpQ(toLpQ(norm01));            break;
        case P::STRIP_C_EQ_ON:      sC.setEqOn(toBool(norm01));          break;
        case P::STRIP_C_EQ_LOW:     sC.setEqLowGain(toEqGain(norm01));   break;
        case P::STRIP_C_EQ_MID:     sC.setEqMidGain(toEqGain(norm01));   break;
        case P::STRIP_C_EQ_HIGH:    sC.setEqHighGain(toEqGain(norm01));  break;
        case P::STRIP_C_GAIN:       sC.setGainLin(toStripGainLin(norm01)); break;
        case P::STRIP_C_TRIM:       sC.setTrimDb(toStripTrim(norm01));   break;
        case P::STRIP_C_SAT_ON:     sC.setSatOn(toBool(norm01));         break;
        case P::STRIP_C_SAT_DRIVE:  sC.setSatDrive(toSatDrive(norm01));  break;
        case P::STRIP_C_SAT_WARMTH: sC.setSatWarmth(toSatWarmth(norm01));break;
        // ── Input strip D ────────────────────────────────────────────
        case P::STRIP_D_HP_ON:      sD.setHpOn(toBool(norm01));          break;
        case P::STRIP_D_HP_FREQ:    sD.setHpFreq(toHpFreq(norm01));      break;
        case P::STRIP_D_HP_Q:       sD.setHpQ(toHpQ(norm01));            break;
        case P::STRIP_D_LP_ON:      sD.setLpOn(toBool(norm01));          break;
        case P::STRIP_D_LP_FREQ:    sD.setLpFreq(toLpFreq(norm01));      break;
        case P::STRIP_D_LP_Q:       sD.setLpQ(toLpQ(norm01));            break;
        case P::STRIP_D_EQ_ON:      sD.setEqOn(toBool(norm01));          break;
        case P::STRIP_D_EQ_LOW:     sD.setEqLowGain(toEqGain(norm01));   break;
        case P::STRIP_D_EQ_MID:     sD.setEqMidGain(toEqGain(norm01));   break;
        case P::STRIP_D_EQ_HIGH:    sD.setEqHighGain(toEqGain(norm01));  break;
        case P::STRIP_D_GAIN:       sD.setGainLin(toStripGainLin(norm01)); break;
        case P::STRIP_D_TRIM:       sD.setTrimDb(toStripTrim(norm01));   break;
        case P::STRIP_D_SAT_ON:     sD.setSatOn(toBool(norm01));         break;
        case P::STRIP_D_SAT_DRIVE:  sD.setSatDrive(toSatDrive(norm01));  break;
        case P::STRIP_D_SAT_WARMTH: sD.setSatWarmth(toSatWarmth(norm01));break;
        // ── Per-input sends — stored as norm targets; smoothed linear gains are
        // computed in process() one-pole toward the target every block.
        // Slot indexing: G1..G8 map to sendNorm_[inp][0..7].
        // 0.0 norm → linear 0.0 (true mute); 0.8333=0 dB per CLAUDE.md/config.
        case P::SENDS_A_G1: sendNorm_[0][0]=norm01; break;
        case P::SENDS_A_G2: sendNorm_[0][1]=norm01; break;
        case P::SENDS_A_G3: sendNorm_[0][2]=norm01; break;
        case P::SENDS_A_G4: sendNorm_[0][3]=norm01; break;
        case P::SENDS_A_G5: sendNorm_[0][4]=norm01; break;
        case P::SENDS_A_G6: sendNorm_[0][5]=norm01; break;
        case P::SENDS_A_G7: sendNorm_[0][6]=norm01; break;
        case P::SENDS_A_G8: sendNorm_[0][7]=norm01; break;

        case P::SENDS_B_G1: sendNorm_[1][0]=norm01; break;
        case P::SENDS_B_G2: sendNorm_[1][1]=norm01; break;
        case P::SENDS_B_G3: sendNorm_[1][2]=norm01; break;
        case P::SENDS_B_G4: sendNorm_[1][3]=norm01; break;
        case P::SENDS_B_G5: sendNorm_[1][4]=norm01; break;
        case P::SENDS_B_G6: sendNorm_[1][5]=norm01; break;
        case P::SENDS_B_G7: sendNorm_[1][6]=norm01; break;
        case P::SENDS_B_G8: sendNorm_[1][7]=norm01; break;

        case P::SENDS_C_G1: sendNorm_[2][0]=norm01; break;
        case P::SENDS_C_G2: sendNorm_[2][1]=norm01; break;
        case P::SENDS_C_G3: sendNorm_[2][2]=norm01; break;
        case P::SENDS_C_G4: sendNorm_[2][3]=norm01; break;
        case P::SENDS_C_G5: sendNorm_[2][4]=norm01; break;
        case P::SENDS_C_G6: sendNorm_[2][5]=norm01; break;
        case P::SENDS_C_G7: sendNorm_[2][6]=norm01; break;
        case P::SENDS_C_G8: sendNorm_[2][7]=norm01; break;

        case P::SENDS_D_G1: sendNorm_[3][0]=norm01; break;
        case P::SENDS_D_G2: sendNorm_[3][1]=norm01; break;
        case P::SENDS_D_G3: sendNorm_[3][2]=norm01; break;
        case P::SENDS_D_G4: sendNorm_[3][3]=norm01; break;
        case P::SENDS_D_G5: sendNorm_[3][4]=norm01; break;
        case P::SENDS_D_G6: sendNorm_[3][5]=norm01; break;
        case P::SENDS_D_G7: sendNorm_[3][6]=norm01; break;
        case P::SENDS_D_G8: sendNorm_[3][7]=norm01; break;
        // ── Subroar GRILL distortion (Hamburger algo, sub-focused) ───
        case P::SUBROAR_DRIVE:     valve_.setDrive(toGrillPct(norm01));       break;
        case P::SUBROAR_EMPHASIS:  valve_.setEmphasis(norm01);                break;
        case P::SUBROAR_DIODE:     valve_.setDiode(toGrillPct(norm01));       break;
        case P::SUBROAR_FOLD:      valve_.setFold(toGrillPct(norm01));        break;
        case P::SUBROAR_LPF_FREQ:  valve_.setLpFreq(toSubroarLpf(norm01));    break;
        case P::SUBROAR_LEVEL:     subroarLevel_ = send_gain::normToLin(norm01); updateSubroarMix(); break;
        case P::SUBROAR_MIX:       subroarMix_   = norm01;                       updateSubroarMix(); break;
        // ── BigKnob input punch ──────────────────────────────────────
        // Uses a cached param struct to avoid exposing per-field setters.
        case P::BIGKNOB_MODE:
        case P::BIGKNOB_FREQ:
        case P::BIGKNOB_QUANTIZE:
        case P::BIGKNOB_RESO:
        case P::BIGKNOB_RESO_MODE:
        case P::BIGKNOB_COLOR:
        case P::BIGKNOB_GAIN: {
            if (id == P::BIGKNOB_RESO_MODE)
                bkParams_.mode = toBool(norm01) ? bigknob::FilterMode::ComboLPHP
                                                : bigknob::FilterMode::VintageHP;
            if (id == P::BIGKNOB_FREQ) { bkParams_.freqHz = toBigKnobFreq(norm01);  // Vintage steps
                                         bkParams_.sweep  = norm01; }               // Combo sweep
            if (id == P::BIGKNOB_RESO)  bkParams_.reso   = norm01;
            if (id == P::BIGKNOB_COLOR) bkParams_.color  = norm01;
            if (id == P::BIGKNOB_GAIN)  bkParams_.gainDb = toBigKnobGain(norm01);
            // BIGKNOB_MODE / BIGKNOB_QUANTIZE: deprecated, ignored (mode forces HP+step).
            bigknob_.setParams(bkParams_);
            break;
        }
        // ── BigKnob FX master (removed 2026-06) ──────────────────────
        // fx_bigknob instance dropped; FX returns sum to master unfiltered.
        // Enum entries kept reserved (avoid renumbering); handled as no-ops.
        case P::FX_BIGKNOB_MODE:
        case P::FX_BIGKNOB_FREQ:
        case P::FX_BIGKNOB_QUANTIZE:
        case P::FX_BIGKNOB_RESO:
        case P::FX_BIGKNOB_RESO_MODE:
        case P::FX_BIGKNOB_COLOR:
        case P::FX_BIGKNOB_GAIN:
        case P::FX_BIGKNOB_BYPASS: break;  // fx_bigknob removed (reserved/ignored)
        // ── Echo strip ───────────────────────────────────────────────
        case P::ECHO_STRIP_HP_ON:   echoStripL_.setHpOn(toBool(norm01)); echoStripR_.setHpOn(toBool(norm01)); break;
        case P::ECHO_STRIP_HP_FREQ: echoStripL_.setHpFreq(toHpFreq(norm01)); echoStripR_.setHpFreq(toHpFreq(norm01)); break;
        case P::ECHO_STRIP_HP_Q:    echoStripL_.setHpQ(toHpQ(norm01)); echoStripR_.setHpQ(toHpQ(norm01)); break;
        case P::ECHO_STRIP_GAIN:    echoStripL_.setGainLin(toStripGainLin(norm01)); echoStripR_.setGainLin(toStripGainLin(norm01)); break;
        // ── Verb in strip ────────────────────────────────────────────
        case P::VERB_IN_HP_ON:      verbInStrip_.setHpOn(toBool(norm01));      break;
        case P::VERB_IN_HP_FREQ:    verbInStrip_.setHpFreq(toHpFreq(norm01));  break;
        case P::VERB_IN_HP_Q:       verbInStrip_.setHpQ(toHpQ(norm01));        break;
        case P::VERB_IN_LP_ON:      verbInStrip_.setLpOn(toBool(norm01));      break;
        case P::VERB_IN_LP_FREQ:    verbInStrip_.setLpFreq(toLpFreq(norm01));  break;
        case P::VERB_IN_LP_Q:       verbInStrip_.setLpQ(toLpQ(norm01));        break;
        case P::VERB_IN_GAIN:       verbInStrip_.setGainLin(toStripGainLin(norm01));break;
        // ── Verb out strip ───────────────────────────────────────────
        case P::VERB_OUT_HP_ON:     verbOutStripL_.setHpOn(toBool(norm01)); verbOutStripR_.setHpOn(toBool(norm01)); break;
        case P::VERB_OUT_HP_FREQ:   verbOutStripL_.setHpFreq(toHpFreq(norm01)); verbOutStripR_.setHpFreq(toHpFreq(norm01)); break;
        case P::VERB_OUT_HP_Q:      verbOutStripL_.setHpQ(toHpQ(norm01)); verbOutStripR_.setHpQ(toHpQ(norm01)); break;
        case P::VERB_OUT_LP_ON:     verbOutStripL_.setLpOn(toBool(norm01)); verbOutStripR_.setLpOn(toBool(norm01)); break;
        case P::VERB_OUT_LP_FREQ:   verbOutStripL_.setLpFreq(toLpFreq(norm01)); verbOutStripR_.setLpFreq(toLpFreq(norm01)); break;
        case P::VERB_OUT_LP_Q:      verbOutStripL_.setLpQ(toLpQ(norm01)); verbOutStripR_.setLpQ(toLpQ(norm01)); break;
        case P::VERB_OUT_GAIN:      verbOutStripL_.setGainLin(toStripGainLin(norm01)); verbOutStripR_.setGainLin(toStripGainLin(norm01));break;
        // ── FX A/B return strips (HP/LP/Gain on the external stereo returns) ──
        // Story 1.2: implemented as L/R Strip pairs; one param set drives both
        // channels (mirrors ECHO_STRIP_* / VERB_OUT_*). Gain/HP Freq/LP Freq only.
        case P::FXA_STRIP_GAIN:    fxAStripL_.setGainLin(toStripGainLin(norm01)); fxAStripR_.setGainLin(toStripGainLin(norm01)); break;
        case P::FXA_STRIP_HP_FREQ: fxAStripL_.setHpFreq(toHpFreq(norm01));        fxAStripR_.setHpFreq(toHpFreq(norm01));        break;
        case P::FXA_STRIP_LP_FREQ: fxAStripL_.setLpFreq(toLpFreq(norm01));        fxAStripR_.setLpFreq(toLpFreq(norm01));        break;
        case P::FXB_STRIP_GAIN:    fxBStripL_.setGainLin(toStripGainLin(norm01)); fxBStripR_.setGainLin(toStripGainLin(norm01)); break;
        case P::FXB_STRIP_HP_FREQ: fxBStripL_.setHpFreq(toHpFreq(norm01));        fxBStripR_.setHpFreq(toHpFreq(norm01));        break;
        case P::FXB_STRIP_LP_FREQ: fxBStripL_.setLpFreq(toLpFreq(norm01));        fxBStripR_.setLpFreq(toLpFreq(norm01));        break;
        // DEPRECATED 2026-07-20 — accepted and IGNORED (AD-4: the id shipped, so
        // the name and ordinal are frozen). Send protection is FXA/FXB_SEND_* now.
        case P::FX_SEND_SAT_ON:    break;
        // FX send protection (2026-07-20). No glide needed — a knee-gated device is
        // transparent below its threshold, so toggling it at a quiet moment cannot
        // step the waveform. That is exactly what the static shaper it replaces
        // could not do, and why that one needed a ramp.
        case P::FXA_SEND_LIM_ENABLED:    fxASendLim_.setLimiterEnabled(toBool(norm01)); break;
        case P::FXA_SEND_LIM_THRESHOLD:  fxASendLim_.setThresholdLin(toMasterLimThreshLin(norm01)); break;
        case P::FXA_SEND_LIM_ATTACK_MS:  fxASendLim_.setAttackMs(toMasterLimAttackMs(norm01)); break;
        case P::FXA_SEND_LIM_RELEASE_MS: fxASendLim_.setReleaseMs(toMasterLimReleaseMs(norm01)); break;
        case P::FXA_SEND_CLIP_ENABLED:   fxASendLim_.setClipEnabled(toBool(norm01)); break;
        case P::FXA_SEND_CLIP_KNEE:      fxASendLim_.setKneeLin(toMasterClipKneeLin(norm01)); break;
        case P::FXA_SEND_CLIP_CEILING:   fxASendLim_.setCeilingLin(toMasterClipCeilLin(norm01)); break;
        case P::FXB_SEND_LIM_ENABLED:    fxBSendLim_.setLimiterEnabled(toBool(norm01)); break;
        case P::FXB_SEND_LIM_THRESHOLD:  fxBSendLim_.setThresholdLin(toMasterLimThreshLin(norm01)); break;
        case P::FXB_SEND_LIM_ATTACK_MS:  fxBSendLim_.setAttackMs(toMasterLimAttackMs(norm01)); break;
        case P::FXB_SEND_LIM_RELEASE_MS: fxBSendLim_.setReleaseMs(toMasterLimReleaseMs(norm01)); break;
        case P::FXB_SEND_CLIP_ENABLED:   fxBSendLim_.setClipEnabled(toBool(norm01)); break;
        case P::FXB_SEND_CLIP_KNEE:      fxBSendLim_.setKneeLin(toMasterClipKneeLin(norm01)); break;
        case P::FXB_SEND_CLIP_CEILING:   fxBSendLim_.setCeilingLin(toMasterClipCeilLin(norm01)); break;
        // ── Larsen feedback killer (story 2.2) ──────────────────────────────
        // Enable is per channel and is a plain bool: when it is false process()
        // does not call the killer at all, so OFF costs literally nothing.
        // Feature flag (Leo, 2026-12-07): it notches held musical notes, so it ships switched OFF at build time.
        // Without -DENGINE_LARSEN=1 the enables are accepted and ignored (a preset cannot turn it on).
        case P::LARSEN_C_ENABLED: larsenCOn_ = ENGINE_LARSEN && toBool(norm01); break;
        case P::LARSEN_D_ENABLED: larsenDOn_ = ENGINE_LARSEN && toBool(norm01); break;
        case P::LARSEN_A_ENABLED: larsenAOn_ = ENGINE_LARSEN && toBool(norm01); break;   // stereo (2026-07-24)
        case P::LARSEN_B_ENABLED: larsenBOn_ = ENGINE_LARSEN && toBool(norm01); break;
        // Dirty-flag: setConfig() -> applyConfig() calls pow()/asinh() and
        // setParam runs on the audio thread. Same idiom as sirenDirty_ /
        // bkParams_ — accumulate here, recompute ONCE per block in process(),
        // not three times because three params moved in the same block.
        case P::LARSEN_SENSITIVITY:
            larsenCfg_.sensitivity = norm01; larsenDirty_ = true; break;
        case P::LARSEN_MAX_DEPTH_DB:
            larsenCfg_.maxDepthDb = toLarsenDepthDb(norm01); larsenDirty_ = true; break;
        case P::LARSEN_NOTCH_Q:
            larsenCfg_.notchQ = toLarsenQ(norm01); larsenDirty_ = true; break;
        case P::LARSEN_AUTO_RELEASE:
            larsenCfg_.autoReleaseSec = toLarsenAutoReleaseSec(norm01); larsenDirty_ = true; break;
        // Momentary: clearAll() only walks 4 notch structs + resets the analysis
        // state — no allocation, no transcendentals. Safe on the audio thread.
        // WRITE-ONLY TRIGGER — MUST NOT BE PERSISTED by any future preset format.
        // Rising-edge latched, not level-triggered: a preset that stored this at
        // 1.0 would otherwise produce a genuine false->true transition on every
        // recall (this same setParam(1.0) call an operator makes to fire it live)
        // and wipe the notch pool each time the preset loads. A preset schema
        // must exclude this id, or force it to 0 on save/load.
        case P::LARSEN_CLEAR: {
            const bool now = toBool(norm01);
            if (now && !larsenClearPrev_) {
                larsenC_.clearAll(); larsenD_.clearAll();
                larsenA_.clearAll(); larsenB_.clearAll();   // CLEAR drops all four pools
            }
            larsenClearPrev_ = now;
            break;
        }
        // ── Output stage: Master + Booth (Story 1.4, rescoped 2026-07-20) ────
        // Gains store a TARGET only — process() glides toward it on the audio
        // thread, because a gain step is a discontinuity at level.
        //
        // Non-finite guarded at the write, not just in ControlServer: a NaN reaching
        // the target LATCHES the glide (`g += (gTgt-g)*coef` stays NaN, the snap never
        // fires, and no later valid setParam repairs it), silencing a hardware output
        // permanently. AD-9's MIDI producer will call setParam() directly, past the
        // bridge's own guard. Drop the bad value; keep the last good target.
        case P::MASTER_GAIN: { const float g = send_gain::outStageGain(norm01);
                               if (std::isfinite(g)) masterGainTarget_ = g; } break;
        case P::BOOTH_GAIN:  { const float g = send_gain::outStageGain(norm01);
                               if (std::isfinite(g)) boothGainTarget_  = g; } break;
        // Limiter + soft clip need no glide: both stages are level-dependent and
        // transparent below their threshold/knee, so toggling one at a quiet moment
        // is inaudible — unlike a static waveshaper, which is why the withdrawn
        // saturator needed one. Same setters the bus stage uses.
        case P::MASTER_OUT_LIM_ENABLED:    masterOutLim_.setLimiterEnabled(toBool(norm01)); break;
        case P::MASTER_OUT_LIM_THRESHOLD:  masterOutLim_.setThresholdLin(toMasterLimThreshLin(norm01)); break;
        case P::MASTER_OUT_LIM_ATTACK_MS:  masterOutLim_.setAttackMs(toMasterLimAttackMs(norm01)); break;
        case P::MASTER_OUT_LIM_RELEASE_MS: masterOutLim_.setReleaseMs(toMasterLimReleaseMs(norm01)); break;
        case P::MASTER_OUT_CLIP_ENABLED:   masterOutLim_.setClipEnabled(toBool(norm01)); break;
        case P::MASTER_OUT_CLIP_KNEE:      masterOutLim_.setKneeLin(toMasterClipKneeLin(norm01)); break;
        case P::MASTER_OUT_CLIP_CEILING:   masterOutLim_.setCeilingLin(toMasterClipCeilLin(norm01)); break;
        case P::BOOTH_OUT_LIM_ENABLED:     boothOutLim_.setLimiterEnabled(toBool(norm01)); break;
        case P::BOOTH_OUT_LIM_THRESHOLD:   boothOutLim_.setThresholdLin(toMasterLimThreshLin(norm01)); break;
        case P::BOOTH_OUT_LIM_ATTACK_MS:   boothOutLim_.setAttackMs(toMasterLimAttackMs(norm01)); break;
        case P::BOOTH_OUT_LIM_RELEASE_MS:  boothOutLim_.setReleaseMs(toMasterLimReleaseMs(norm01)); break;
        case P::BOOTH_OUT_CLIP_ENABLED:    boothOutLim_.setClipEnabled(toBool(norm01)); break;
        case P::BOOTH_OUT_CLIP_KNEE:       boothOutLim_.setKneeLin(toMasterClipKneeLin(norm01)); break;
        case P::BOOTH_OUT_CLIP_CEILING:    boothOutLim_.setCeilingLin(toMasterClipCeilLin(norm01)); break;
        // ── SampleTower controls ─────────────────────────────────────
        case P::SAMPLER_SPEED:       sampler_.setSpeedAll(toSamplerSpeed(norm01)); break;
        case P::SAMPLER_LOWCUT_FREQ: samplerLowCutHz_ = toSamplerLowCutHz(norm01);
            samplerHpL_.setParams((double)fs_, samplerLowCutHz_, 0);
            samplerHpR_.setParams((double)fs_, samplerLowCutHz_, 0); break;
        case P::SAMPLER_GAIN:        samplerGain_ = send_gain::normToLin(norm01); break;
        // ── Reverb stereo width + predelay (freeverb) ───────────────
        case P::REVERB_WIDTH:     reverb_.setwidth(toFreeverb(norm01));         break;
        case P::REVERB_PREDELAY:  vbPredelay_.setDelayMs(param_conv::toReverbPredelayMs(norm01)); break;
        // ── Per-source FX sends + grain return gain (capped send law) ─
        case P::SAMPLER_ECHO_SEND:  samplerEchoG_  = send_gain::normToLin(norm01); break;
        case P::SAMPLER_VERB_SEND:  samplerVerbG_  = send_gain::normToLin(norm01); break;
        case P::SAMPLER_GRAIN_SEND: samplerGrainG_ = send_gain::normToLin(norm01); break;
        case P::SIREN_ECHO_SEND:    sirenEchoG_    = send_gain::normToLin(norm01); break;
        case P::SIREN_VERB_SEND:    sirenVerbG_    = send_gain::normToLin(norm01); break;
        case P::SIREN_GRAIN_SEND:   sirenGrainG_   = send_gain::normToLin(norm01); break;
        case P::GRAIN_GAIN:         grainGain_     = send_gain::normToLin(norm01); break;
        // ── Freeverb ─────────────────────────────────────────────────
        case P::REVERB_WET:       reverb_.setwet(toFreeverb(norm01));      break;
        case P::REVERB_DRY:       reverb_.setdry(toFreeverb(norm01));      break;
        case P::REVERB_ROOM_SIZE: reverb_.setroomsize(toFreeverb(norm01)); break;
        case P::REVERB_DAMP:      reverb_.setdamp(toFreeverb(norm01));     break;
        // ── Master EQ ────────────────────────────────────────────────
        case P::MASTER_EQ_B0:  masterEq_.setBandGainDb( 0, toEq13GainDb(norm01)); break;
        case P::MASTER_EQ_B1:  masterEq_.setBandGainDb( 1, toEq13GainDb(norm01)); break;
        case P::MASTER_EQ_B2:  masterEq_.setBandGainDb( 2, toEq13GainDb(norm01)); break;
        case P::MASTER_EQ_B3:  masterEq_.setBandGainDb( 3, toEq13GainDb(norm01)); break;
        case P::MASTER_EQ_B4:  masterEq_.setBandGainDb( 4, toEq13GainDb(norm01)); break;
        case P::MASTER_EQ_B5:  masterEq_.setBandGainDb( 5, toEq13GainDb(norm01)); break;
        case P::MASTER_EQ_B6:  masterEq_.setBandGainDb( 6, toEq13GainDb(norm01)); break;
        case P::MASTER_EQ_B7:  masterEq_.setBandGainDb( 7, toEq13GainDb(norm01)); break;
        case P::MASTER_EQ_B8:  masterEq_.setBandGainDb( 8, toEq13GainDb(norm01)); break;
        case P::MASTER_EQ_B9:  masterEq_.setBandGainDb( 9, toEq13GainDb(norm01)); break;
        case P::MASTER_EQ_B10: masterEq_.setBandGainDb(10, toEq13GainDb(norm01)); break;
        case P::MASTER_EQ_B11: masterEq_.setBandGainDb(11, toEq13GainDb(norm01)); break;
        case P::MASTER_EQ_B12: masterEq_.setBandGainDb(12, toEq13GainDb(norm01)); break;
        // ── Siren ────────────────────────────────────────────────────
        // All siren params are accumulated into sirenParams_ and pushed at once.
        case P::SIREN_TONE:      sirenParams_.tone        = toInt(norm01,0.f,3.f); sirenDirty_=true; break;
        case P::SIREN_MODE:      sirenParams_.mode        = toInt(norm01,0.f,3.f); sirenDirty_=true; break;
        case P::SIREN_SPEED:     sirenParams_.speed       = toInt(norm01,0.f,3.f); sirenDirty_=true; break;
        case P::SIREN_VOLUME:    sirenParams_.volume      = norm01;                 sirenDirty_=true; break;
        case P::SIREN_TONE_BTN:  sirenParams_.toneBtn     = toBool(norm01);         sirenDirty_=true; break;
        case P::SIREN_SIREN_BTN: sirenParams_.sirenBtn    = toBool(norm01);         sirenDirty_=true; break;
        case P::SIREN_TRIGGER:   sirenParams_.trigBtn     = toBool(norm01);         sirenDirty_=true; break;
        case P::SIREN_HOLD:      sirenParams_.power       = toBool(norm01);         sirenDirty_=true; break;
        // Deprecated 2026-11-04 with the old engine: accepted, ignored, ordinals kept.
        case P::SIREN_CHARGE: case P::SIREN_DISCHARGE: case P::SIREN_AMOUNT: case P::SIREN_DRIVE:
        case P::SIREN_OVERSAMPLE: case P::SIREN_MODEL: case P::SIREN_COLL_TAU: case P::SIREN_FALL_TAU:
            break;
        // ── Master safety stage toggles ──────────────────────────────
        case P::MASTER_LIMITER_ENABLED: masterLimiter_.setLimiterEnabled(toBool(norm01)); break;
        case P::MASTER_CLIP_ENABLED:    masterLimiter_.setClipEnabled(toBool(norm01));    break;
        // Target only: process() walks mosesBypassMix_ toward it (10 ms crossfade).
        case P::MOSES_BYPASS:           mosesBypassTarget_ = toBool(norm01) ? 1.f : 0.f; break;
        case P::METER_TAP_PRE: meterTapPre_ = toBool(norm01); break;
        case P::MASTER_LIM_THRESHOLD:  masterLimiter_.setThresholdLin(toMasterLimThreshLin(norm01)); break;
        case P::MASTER_LIM_ATTACK_MS:  masterLimiter_.setAttackMs(toMasterLimAttackMs(norm01));      break;
        case P::MASTER_LIM_RELEASE_MS: masterLimiter_.setReleaseMs(toMasterLimReleaseMs(norm01));    break;
        case P::MASTER_CLIP_KNEE:      masterLimiter_.setKneeLin(toMasterClipKneeLin(norm01));       break;
        case P::MASTER_CLIP_CEILING:   masterLimiter_.setCeilingLin(toMasterClipCeilLin(norm01));    break;
        // ── Graindr ──────────────────────────────────────────────────
        // setPs1Parameters(grainSize_ms, pitchShift, fineTune, texture, stretch,
        //                  feedback, shimmer, shimmerHiCut, direction, toneType)
        // We accumulate into grainParams_ and push all at once when any field changes.
        case P::GRAINDR_DRYWET:       grainWet_ = norm01;  break;
        case P::GRAINDR_PITCH_SHIFT:  grainP_.pitchShift = toGrainPitch(norm01);   grainDirty_=true; break;
        case P::GRAINDR_FINE_TUNE:    grainP_.fineTune   = toGrainFine(norm01);    grainDirty_=true; break;
        case P::GRAINDR_GRAIN_SIZE:   grainP_.grainSize  = toGrainSize(norm01);    grainDirty_=true; break;
        case P::GRAINDR_TEXTURE:      grainP_.texture    = norm01;                 grainDirty_=true; break;
        case P::GRAINDR_STRETCH:      grainP_.stretch    = toGrainStretch(norm01); grainDirty_=true; break;
        case P::GRAINDR_FEEDBACK:     grainP_.feedback   = toGrainFeedback(norm01);grainDirty_=true; break;
        case P::GRAINDR_SHIMMER:      grainP_.shimmer    = toGrainShimmer(norm01); grainDirty_=true; break;
        case P::GRAINDR_SHIMMER_HI_CUT: grainP_.shimmerHiCut = toGrainHiCut(norm01); grainDirty_=true; break;
        case P::GRAINDR_PLAYBACK_DIR: grainP_.dir = (graindr::PlaybackDirection)toInt(norm01,0.f,2.f); grainDirty_=true; break;
        case P::GRAINDR_TONE_TYPE:    grainP_.tone = (graindr::ToneType)toInt(norm01,0.f,1.f); grainDirty_=true; break;
        case P::GRAINDR_MOD_FREQ:     grainP_.modFreq = toGrainModFreq(norm01); grainModDirty_=true; break;
        case P::GRAINDR_MOD_DEPTH:    grainP_.modDepth = toGrainModDepth(norm01); grainModDirty_=true; break;
        case P::GRAINDR_MOD_WAVE:     grainP_.modWave = (graindr::FastMathLFO::LFOWave)toInt(norm01,0.f,5.f); grainModDirty_=true; break;
        case P::GRAINDR_LOW_CUT:      grainP_.loCut = toGrainLowCut(norm01); grainDirty_=true; break;
        // ── Dubwize ──────────────────────────────────────────────────
        // Accumulate into dubDP_ / dubEP_ and push via setDelayParameters.
        case P::DUBWIZE_MIX:          // DryWet — stored, but native engine does not yet
                                      // have a per-Dubwize wet-level stage; no-op for now.
                                      dubNorm_.mix = norm01 * 100.f; break;
        case P::DUBWIZE_TIME:         dubTimeMs_ = toDubwizeTime(norm01); dubNorm_.time=norm01; recomputeDubTime(); break;
        case P::DUBWIZE_FEEDBACK:     dubDP_.feedback_pct= toDubwizeFeedback(norm01); dubDirty_=true; break;
        case P::DUBWIZE_TONE_TYPE:    dubDP_.toneType    = (dubwize::DubwizeEngine::ToneType)toInt(norm01,0.f,1.f); dubDirty_=true; break;
        case P::DUBWIZE_TAPE_DRIVE:   dubDP_.tapeDrive   = toDubwizeTapeDrive(norm01); dubDirty_=true; break;
        case P::DUBWIZE_TAPE_COMP:    dubDP_.tapeComp_pct= toDubwizeTapeComp(norm01); dubDirty_=true; break;
        case P::DUBWIZE_TAPE_AGE:     dubDP_.tapeAge_pct = toDubwizeTapeAge(norm01); dubDirty_=true; break;
        case P::DUBWIZE_MOD_RATE:     dubDP_.modRate_Hz  = toDubwizeModRate(norm01); dubDirty_=true; break;
        case P::DUBWIZE_MOD_DEPTH:    dubDP_.modDepth_pct= toDubwizeModDepth(norm01); dubDirty_=true; break;
        case P::DUBWIZE_MOD_ENABLED:  dubDP_.modEnabled  = toBool(norm01); dubDirty_=true; break;
        case P::DUBWIZE_NOISE_LEVEL:  dubDP_.noiseLevel_dB = toDubwizeNoiseLevel(norm01); dubDirty_=true; break;
        case P::DUBWIZE_NOISE_ENABLED:dubDP_.noiseEnabled  = toBool(norm01); dubDirty_=true; break;
        // ── Dubwize Echo parity L1 — DelayParams additions ──────────────
        case P::DUBWIZE_TAPE_BIAS:    dubDP_.tapeBias    = toDubwizeTapeBias(norm01);  dubDirty_=true; break;
        case P::DUBWIZE_MOD_WAVE:     dubDP_.modWave     = (dubwize::FastMathLfo::LFOWave)toDubwizeModWave(norm01); dubDirty_=true; break;
        case P::DUBWIZE_CROSS_FEED:   dubDP_.crossFeed_pct = toDubwizeCrossFeed(norm01); dubDirty_=true; break;
        case P::DUBWIZE_TIME2:        dubTime2Ms_ = toDubwizeTime(norm01); recomputeDubTime(); break;
        case P::DUBWIZE_TIME_LINK:    dubDP_.timeLink    = toBool(norm01); dubDirty_=true; break;
        case P::DUBWIZE_HOLD:         dubDP_.hold        = toBool(norm01); dubDirty_=true; break;
        // DUBWIZE_DELAY_ENABLED: DSP-backed — gates dubwize_.process() in the audio path.
        // norm≥0.5 → enabled (process); <0.5 → bypass (pass-through, echo bus stays dry).
        case P::DUBWIZE_DELAY_ENABLED: dubDelayEnabled_ = toBool(norm01); break;
        // ── Tap tempo: the front measures tap intervals (JUCE TapTempoHandler
        // parity) and writes Tap Interval / Snapshot / Enabled; the engine
        // derives the effective delay time (beatMult * tapInterval + drift, or
        // time * beatMult when tap is off). The Button itself is front-only. ──
        case P::DUBWIZE_BEAT_MULTIPLY:     dubBeatMult_   = beatFactor(norm01);        recomputeDubTime(); break;
        case P::DUBWIZE_TAP_TEMPO_ENABLED: dubTapEnabled_ = toBool(norm01);            recomputeDubTime(); break;
        case P::DUBWIZE_TAP_INTERVAL:      dubTapIntervalMs_ = toDubwizeTime(norm01);  recomputeDubTime(); break;
        case P::DUBWIZE_TAP_TIME_SNAPSHOT: dubTapSnapshotMs_ = toDubwizeTime(norm01);  recomputeDubTime(); break;
        case P::DUBWIZE_TAP_TEMPO_BUTTON:  break; // front-only (drives the tap measurement)
        // ── Dubwize Echo parity L1 — EffectsParams additions ────────────
        case P::DUBWIZE_HIGHCUT_FREQ:    dubEP_.lpfCutoff_Hz = toDubwizeLpfHz(norm01);  dubEPDirty_=true; break;
        case P::DUBWIZE_HIGHCUT_Q:       dubEP_.lpfQ_lin     = toDubwizeFilterQ(norm01); dubEPDirty_=true; break;
        case P::DUBWIZE_LOWCUT_FREQ:     dubEP_.hpfCutoff_Hz = toDubwizeHpfHz(norm01);  dubEPDirty_=true; break;
        case P::DUBWIZE_LOWCUT_Q:        dubEP_.hpfQ_lin     = toDubwizeFilterQ(norm01); dubEPDirty_=true; break;
        case P::DUBWIZE_FILTER_ENABLED:  dubEP_.filterEnabled = toBool(norm01); dubEPDirty_=true; break;
        case P::DUBWIZE_BIT_CRUSH:       dubEP_.bcDepth_lin  = toDubwizeBitCrush(norm01); dubEPDirty_=true; break;
        case P::DUBWIZE_STEREO_SPREAD:   dubEP_.decimStereoSpread_lin = toDubwizeStereoSpread(norm01); dubEPDirty_=true; break;
        case P::DUBWIZE_DECIM_ENABLED:   dubEP_.decimEnabled = toBool(norm01); dubEPDirty_=true; break;
        case P::DUBWIZE_EFFECTS_ROUTING: dubEP_.routing = (dubwize::DubwizeEngine::EffectsRouting)toDubwizeRouting(norm01); dubEPDirty_=true; break;
        case P::SURFACE_IDLE_ENABLED:
        case P::SURFACE_IDLE_DELAY:
        case P::SURFACE_SEND_A_SLOT:
        case P::SURFACE_SEND_B_SLOT:
        case P::SURFACE_BOOTH_INPUT:
        case P::SURFACE_BOOTH_SLOT: break;   // device settings: only paramNorm_ keeps them, SurfaceLink reads them
        case P::DUBWIZE_PING_PONG: dubPpValue_ = norm01; break;   // 0..1 blend weight; no dirty
        // ── Moses band makeup gains (0%=hard mute, 83.33%=0 dB, 100%=+12 dB) ─
        // Uses the same unified send_gain::normToLin law: norm 0 → 0.0 exact (hard mute),
        // norm 0.8333 → 1.0 (0 dB), norm 1.0 → +12 dB. Passed as linear to setBandMakeupLin
        // so that norm==0 results in exactly 0.0 (no dB-floor representation needed).
        case P::MOSES_BAND1_MAKEUP: moses_.setBandMakeupLin(0, send_gain::normToLinBoost(norm01)); break;
        case P::MOSES_BAND2_MAKEUP: moses_.setBandMakeupLin(1, send_gain::normToLinBoost(norm01)); break;
        case P::MOSES_BAND3_MAKEUP: moses_.setBandMakeupLin(2, send_gain::normToLinBoost(norm01)); break;
        case P::MOSES_BAND4_MAKEUP: moses_.setBandMakeupLin(3, send_gain::normToLinBoost(norm01)); break;
        // ── Moses band kill toggles ────────────────────────────────────────
        // norm >= 0.5 → kill (silence) that band; < 0.5 → pass.
        case P::MOSES_BAND1_KILL: moses_.setBandKill(0, toBool(norm01)); break;
        case P::MOSES_BAND2_KILL: moses_.setBandKill(1, toBool(norm01)); break;
        case P::MOSES_BAND3_KILL: moses_.setBandKill(2, toBool(norm01)); break;
        case P::MOSES_BAND4_KILL: moses_.setBandKill(3, toBool(norm01)); break;
        // ── Moses crossover frequencies ────────────────────────────────────
        // Linear 20..15000 Hz over 0..1 (CrossoverGrid: DOMAIN_MIN=20, DOMAIN_MAX=15000).
        // Uses per-crossover setters so each call clamps against the current stored
        // other two values (anti-clobber: two callers editing different crossovers
        // are independent; no stale snapshot of the pair they didn't change).
        // The subroar's phase-alignment allpasses follow (syncRoarAllpass).
        case P::MOSES_XOVER_A: moses_.setCrossoverA(toMosesXoverHz(norm01)); syncRoarAllpass(); break;
        case P::MOSES_XOVER_B: moses_.setCrossoverB(toMosesXoverHz(norm01)); syncRoarAllpass(); break;
        case P::MOSES_XOVER_C: moses_.setCrossoverC(toMosesXoverHz(norm01)); syncRoarAllpass(); break;
        // ── Moses per-band compressor params ──────────────────────────────
        // Threshold: -40..0 dB; Ratio: 1..16 :1; Attack: 0.5..100 ms; Release: 1..1100 ms
        // (ranges from MosesPlugin.cpp initParameter — mirrors webapp normalization).
        case P::MOSES_BAND1_THRESHOLD: moses_.setBandThresholdDb(0, toMosesThreshDb(norm01)); break;
        case P::MOSES_BAND2_THRESHOLD: moses_.setBandThresholdDb(1, toMosesThreshDb(norm01)); break;
        case P::MOSES_BAND3_THRESHOLD: moses_.setBandThresholdDb(2, toMosesThreshDb(norm01)); break;
        case P::MOSES_BAND4_THRESHOLD: moses_.setBandThresholdDb(3, toMosesThreshDb(norm01)); break;

        case P::MOSES_BAND1_RATIO: moses_.setBandRatio(0, toMosesRatio(norm01)); break;
        case P::MOSES_BAND2_RATIO: moses_.setBandRatio(1, toMosesRatio(norm01)); break;
        case P::MOSES_BAND3_RATIO: moses_.setBandRatio(2, toMosesRatio(norm01)); break;
        case P::MOSES_BAND4_RATIO: moses_.setBandRatio(3, toMosesRatio(norm01)); break;

        case P::MOSES_BAND1_ATTACK: moses_.setBandAttackMs(0, toMosesAttackMs(norm01)); break;
        case P::MOSES_BAND2_ATTACK: moses_.setBandAttackMs(1, toMosesAttackMs(norm01)); break;
        case P::MOSES_BAND3_ATTACK: moses_.setBandAttackMs(2, toMosesAttackMs(norm01)); break;
        case P::MOSES_BAND4_ATTACK: moses_.setBandAttackMs(3, toMosesAttackMs(norm01)); break;

        case P::MOSES_BAND1_RELEASE: moses_.setBandReleaseMs(0, toMosesReleaseMs(norm01)); break;
        case P::MOSES_BAND2_RELEASE: moses_.setBandReleaseMs(1, toMosesReleaseMs(norm01)); break;
        case P::MOSES_BAND3_RELEASE: moses_.setBandReleaseMs(2, toMosesReleaseMs(norm01)); break;
        case P::MOSES_BAND4_RELEASE: moses_.setBandReleaseMs(3, toMosesReleaseMs(norm01)); break;

        // Moses bell EQ — DEPRECATED 2026-11-30, accepted and IGNORED (AD-4: the ids
        // shipped). The four bells are the master-bus parametric EQ now (MASTER_PEQ_*).
        case P::MOSES_BAND1_EQ_FREQ: case P::MOSES_BAND2_EQ_FREQ:
        case P::MOSES_BAND3_EQ_FREQ: case P::MOSES_BAND4_EQ_FREQ:
        case P::MOSES_BAND1_EQ_GAIN: case P::MOSES_BAND2_EQ_GAIN:
        case P::MOSES_BAND3_EQ_GAIN: case P::MOSES_BAND4_EQ_GAIN:
        case P::MOSES_BAND1_EQ_Q:    case P::MOSES_BAND2_EQ_Q:
        case P::MOSES_BAND3_EQ_Q:    case P::MOSES_BAND4_EQ_Q: break;

        // Master-bus 4-band parametric EQ (2026-11-30).
        case P::MASTER_PEQ_B1_FREQ: masterPeq_.setBandFreqHz(0, toPeqFreqHz(norm01)); break;
        case P::MASTER_PEQ_B2_FREQ: masterPeq_.setBandFreqHz(1, toPeqFreqHz(norm01)); break;
        case P::MASTER_PEQ_B3_FREQ: masterPeq_.setBandFreqHz(2, toPeqFreqHz(norm01)); break;
        case P::MASTER_PEQ_B4_FREQ: masterPeq_.setBandFreqHz(3, toPeqFreqHz(norm01)); break;
        case P::MASTER_PEQ_B1_GAIN: masterPeq_.setBandGainDb(0, toPeqGainDb(norm01)); break;
        case P::MASTER_PEQ_B2_GAIN: masterPeq_.setBandGainDb(1, toPeqGainDb(norm01)); break;
        case P::MASTER_PEQ_B3_GAIN: masterPeq_.setBandGainDb(2, toPeqGainDb(norm01)); break;
        case P::MASTER_PEQ_B4_GAIN: masterPeq_.setBandGainDb(3, toPeqGainDb(norm01)); break;
        case P::MASTER_PEQ_B1_Q:    masterPeq_.setBandQ(0, toPeqQ(norm01)); break;
        case P::MASTER_PEQ_B2_Q:    masterPeq_.setBandQ(1, toPeqQ(norm01)); break;
        case P::MASTER_PEQ_B3_Q:    masterPeq_.setBandQ(2, toPeqQ(norm01)); break;
        case P::MASTER_PEQ_B4_Q:    masterPeq_.setBandQ(3, toPeqQ(norm01)); break;

        // Input noise gates (story 2.4).
        case P::GATE_A_ENABLED: {
            const bool on = toBool(norm01);
            if (on && !gateOn_[0]) gate_[0].reset();   // re-enable: starts open, closes by its release
            gateOn_[0] = on;
            break;
        }
        case P::GATE_A_THRESHOLD: gate_[0].setThresholdDb(toGateThresholdDb(norm01)); break;
        case P::GATE_A_RANGE:     gate_[0].setRangeDb(toGateRangeDb(norm01));         break;
        case P::GATE_A_ATTACK:    gate_[0].setAttackMs(toGateAttackMs(norm01));       break;
        case P::GATE_A_HOLD:      gate_[0].setHoldMs(toGateHoldMs(norm01));           break;
        case P::GATE_A_RELEASE:   gate_[0].setReleaseMs(toGateReleaseMs(norm01));     break;
        case P::GATE_B_ENABLED: {
            const bool on = toBool(norm01);
            if (on && !gateOn_[1]) gate_[1].reset();   // re-enable: starts open, closes by its release
            gateOn_[1] = on;
            break;
        }
        case P::GATE_B_THRESHOLD: gate_[1].setThresholdDb(toGateThresholdDb(norm01)); break;
        case P::GATE_B_RANGE:     gate_[1].setRangeDb(toGateRangeDb(norm01));         break;
        case P::GATE_B_ATTACK:    gate_[1].setAttackMs(toGateAttackMs(norm01));       break;
        case P::GATE_B_HOLD:      gate_[1].setHoldMs(toGateHoldMs(norm01));           break;
        case P::GATE_B_RELEASE:   gate_[1].setReleaseMs(toGateReleaseMs(norm01));     break;
        case P::GATE_C_ENABLED: {
            const bool on = toBool(norm01);
            if (on && !gateOn_[2]) gate_[2].reset();   // re-enable: starts open, closes by its release
            gateOn_[2] = on;
            break;
        }
        case P::GATE_C_THRESHOLD: gate_[2].setThresholdDb(toGateThresholdDb(norm01)); break;
        case P::GATE_C_RANGE:     gate_[2].setRangeDb(toGateRangeDb(norm01));         break;
        case P::GATE_C_ATTACK:    gate_[2].setAttackMs(toGateAttackMs(norm01));       break;
        case P::GATE_C_HOLD:      gate_[2].setHoldMs(toGateHoldMs(norm01));           break;
        case P::GATE_C_RELEASE:   gate_[2].setReleaseMs(toGateReleaseMs(norm01));     break;
        case P::GATE_D_ENABLED: {
            const bool on = toBool(norm01);
            if (on && !gateOn_[3]) gate_[3].reset();   // re-enable: starts open, closes by its release
            gateOn_[3] = on;
            break;
        }
        case P::GATE_D_THRESHOLD: gate_[3].setThresholdDb(toGateThresholdDb(norm01)); break;
        case P::GATE_D_RANGE:     gate_[3].setRangeDb(toGateRangeDb(norm01));         break;
        case P::GATE_D_ATTACK:    gate_[3].setAttackMs(toGateAttackMs(norm01));       break;
        case P::GATE_D_HOLD:      gate_[3].setHoldMs(toGateHoldMs(norm01));           break;
        // ── Reverb LFO filter ────────────────────────────────────────
        case P::VERB_LFO_ENABLED: verbLfo_.setEnabled(toBool(norm01));                  break;
        case P::VERB_LFO_FREQ:    verbLfo_.setCentreHz(param_conv::toVerbLfoFreqHz(norm01)); break;
        case P::VERB_LFO_RES:     verbLfo_.setQ(param_conv::toVerbLfoQ(norm01));         break;
        case P::VERB_LFO_GAIN:    verbLfo_.setGainDb(param_conv::toVerbLfoGainDb(norm01)); break;
        case P::VERB_LFO_DEPTH:   verbLfo_.setDepthOct(param_conv::toVerbLfoDepthOct(norm01)); break;
        case P::VERB_LFO_RATE:    verbLfo_.setRateHz(param_conv::toVerbLfoRateHz(norm01)); break;
        case P::PUNCH_ALL:        punchAll_ = toBool(norm01);                           break;
        case P::GATE_D_RELEASE:   gate_[3].setReleaseMs(toGateReleaseMs(norm01));     break;

        default: break;
        }
        // Flush accumulated struct params
#ifdef ENGINE_SIREN_OFFCORE
        if (sirenDirty_) { sirenLink_.setControl(sirenParams_); sirenDirty_ = false; }
#else
        if (sirenDirty_) { siren_.setParameters(sirenParams_); sirenDirty_ = false; }
#endif
        if (grainDirty_ || grainModDirty_) {
            if (grainDirty_)
                grainShifter_.setPs1Parameters(grainP_.grainSize, grainP_.pitchShift,
                    grainP_.fineTune, grainP_.texture, grainP_.stretch,
                    grainP_.feedback, grainP_.shimmer, grainP_.shimmerHiCut,
                    grainP_.loCut, grainP_.dir, grainP_.tone);
            if (grainModDirty_)
                grainShifter_.setModParams(grainP_.modFreq, grainP_.modDepth,
                    grainP_.modWave, 0.f);
            grainDirty_ = false; grainModDirty_ = false;
        }
        if (dubDirty_) {
            dubwize_.setDelayParameters(dubDP_);
            // Ping-pong A : time1, cf=100 %, timeLink=true (les 2 canaux sur time1).
            auto ppA = dubDP_; ppA.crossFeed_pct = 100.f; ppA.timeLink = true;
            dubPpA_.setDelayParameters(ppA);
            // Ping-pong B : time2, cf=100 %, timeLink=true (les 2 canaux sur time2).
            auto ppB = dubDP_; ppB.crossFeed_pct = 100.f; ppB.timeLink = true;
            ppB.time_ms = dubDP_.time2_ms;
            dubPpB_.setDelayParameters(ppB);
            dubDirty_ = false;
        }
        if (dubEPDirty_) {
            dubwize_.setEffectsParameters(dubEP_);
            dubPpA_.setEffectsParameters(dubEP_);
            dubPpB_.setEffectsParameters(dubEP_);
            dubEPDirty_ = false;
        }
    }

    // ─────────────────────────────────────────────────────────────────────
    // SPSC lock-free param queue (Phase 3 Task 1).
    // kQueueCap must be a power of two.
    // pushParam: producer side (non-RT thread, e.g. future socket listener).
    // drainParams: consumer side (audio thread, called at top of process()).
    // Both are wait-free (single CAS-free path) and alloc/lock free.
    // C++11/14-clean: std::atomic with acquire/release.
    // ─────────────────────────────────────────────────────────────────────
    static const unsigned kQueueCap = 1024;

    bool pushParam(ParamMsg msg) noexcept {
        const unsigned head = qHead_.load(std::memory_order_relaxed);
        const unsigned next = (head + 1u) & (kQueueCap - 1u);
        if (next == qTail_.load(std::memory_order_acquire))
            return false; // full
        qBuf_[head] = msg;
        qHead_.store(next, std::memory_order_release);
        return true;
    }

    void drainParams() noexcept {
        unsigned tail = qTail_.load(std::memory_order_relaxed);
        while (tail != qHead_.load(std::memory_order_acquire)) {
            const ParamMsg& m = qBuf_[tail];
            setParam(static_cast<ParamId>(m.id), m.v);
            tail = (tail + 1u) & (kQueueCap - 1u);
        }
        qTail_.store(tail, std::memory_order_release);

        // The control surface's own queue (AD-3 / AD-9: one SPSC per producer), drained second.
        unsigned sTail = sqTail_.load(std::memory_order_relaxed);
        while (sTail != sqHead_.load(std::memory_order_acquire)) {
            const ParamMsg& m = sqBuf_[sTail];
            setParam(static_cast<ParamId>(m.id), m.v);
            sTail = (sTail + 1u) & (kSurfaceQueueCap - 1u);
        }
        sqTail_.store(sTail, std::memory_order_release);
    }

    // pushParamSurface: producer side of the surface queue. SurfaceLink's thread is its ONLY producer;
    // ControlServer stays the only producer of pushParam. Validates here what ControlServer validates
    // before pushParam (id range, non-finite, clamp), because this path has no socket layer in front.
    static const unsigned kSurfaceQueueCap = 256;

    bool pushParamSurface(ParamMsg msg) noexcept {
        if (msg.id >= (unsigned)ParamId::_COUNT || !std::isfinite(msg.v)) return false;
        msg.v = msg.v < 0.f ? 0.f : (msg.v > 1.f ? 1.f : msg.v);
        const unsigned head = sqHead_.load(std::memory_order_relaxed);
        const unsigned next = (head + 1u) & (kSurfaceQueueCap - 1u);
        if (next == sqTail_.load(std::memory_order_acquire))
            return false; // full
        sqBuf_[head] = msg;
        sqHead_.store(next, std::memory_order_release);
        return true;
    }

    // Current normalized value of one param, from any non-RT thread (relaxed atomic, like snapshot()).
    float paramNorm(ParamId id) const noexcept {
        return paramNorm_[(size_t)id].load(std::memory_order_relaxed);
    }

    // ─────────────────────────────────────────────────────────────────────
    // Phase 3 Task 3: full-state snapshot (safe to call from non-RT thread).
    //
    // Serialises all _COUNT param entries as 6-byte LE frames into buf:
    //   bytes [0..1] = uint16_t id (little-endian, 0.._COUNT-1 in order)
    //   bytes [2..5] = float32  norm (IEEE-754 LE, current normalized value)
    //
    // Wire format for the dump response (ControlServer prepends this with a
    // 2-byte count so the reader knows how many frames follow):
    //   [uint16_t count LE][count × {uint16_t id LE, float32 norm LE}]
    //   Total response bytes = 2 + _COUNT * 6 = 2 + kSnapshotBytes.
    //   (Deliberately no literal: _COUNT grows with every param added, so a number
    //   written down here is a number that goes stale. It said 239 while the engine
    //   shipped 251, and ControlServer.h's copy said 221.)
    //
    // Reads are relaxed-atomic (no synchronisation needed — paramNorm_ entries
    // are only written from setParam, which runs on the audio thread or during
    // applyDefaults before the RT loop starts; the snapshot reader is on the
    // ControlServer thread).  The snapshot is a consistent point-in-time view
    // at the granularity of each 6-byte frame (individual atomics).
    //
    // Caller must provide a buffer of at least kSnapshotBytes bytes.
    // ─────────────────────────────────────────────────────────────────────
    static constexpr unsigned kParamCount    = (unsigned)ParamId::_COUNT;
    static constexpr unsigned kSnapshotBytes = kParamCount * 6u;

    void snapshot(uint8_t* buf) const noexcept {
        for (unsigned i = 0; i < kParamCount; ++i) {
            const uint16_t id  = (uint16_t)i;
            const float    val = paramNorm_[i].load(std::memory_order_relaxed);
            // Write uint16_t id, little-endian.
            buf[i * 6 + 0] = (uint8_t)(id & 0xFFu);
            buf[i * 6 + 1] = (uint8_t)(id >> 8u);
            // Write float32 val, IEEE-754 little-endian.
            // std::memcpy is the portable aliasing-safe way on C++14.
            std::memcpy(buf + i * 6 + 2, &val, sizeof(float));
        }
    }

    // ─────────────────────────────────────────────────────────────────────
    // defaultsSnapshot: serialize canonical DEFAULTS (defaultNorm()) into buf.
    // Identical wire format to snapshot() but reads the compile-time defaultNorm()
    // switch instead of live paramNorm_ atomics.  RT-safe: pure constexpr lookup.
    // Responds to ControlServer request id == 0xFFFE.
    //
    // Wire format (same as 0xFFFF/snapshot response):
    //   [uint16_t count LE][count x {uint16_t id LE, float32 defaultNorm LE}]
    //   count = kParamCount; total framed = 2 + kSnapshotBytes.
    //
    // Caller must provide a buffer of at least kSnapshotBytes bytes.
    // ─────────────────────────────────────────────────────────────────────
    static void defaultsSnapshot(uint8_t* buf) noexcept {
        for (unsigned i = 0; i < kParamCount; ++i) {
            const uint16_t id  = (uint16_t)i;
            const float    val = defaultNorm(static_cast<ParamId>(i));
            buf[i * 6 + 0] = (uint8_t)(id & 0xFFu);
            buf[i * 6 + 1] = (uint8_t)(id >> 8u);
            std::memcpy(buf + i * 6 + 2, &val, sizeof(float));
        }
    }

    // Load samples at setup-time (non-RT). Delegates to SamplerControl, which
    // decodes each slot and records the loaded paths for later live diffing.
    // Call from setup(), NOT process().
    void loadSamples() {
        samplerCtl_.loadInitial(sampler_, st::defaultConfigPath());
        int loaded = 0;
        for (int i = 0; i < st::Sampler::kNumSlots; ++i)
            if (sampler_.voice(i).isLoaded()) ++loaded;
        slotsLoaded_ = loaded;
    }

    int slotsLoaded() const { return slotsLoaded_; }

    // Host/test affordance: directly trigger a sampler note (bypasses MIDI stack).
    // Safe to call from setup() before process() starts.  Not for use in process().
    void debugNoteOn(int note) noexcept { sampler_.noteOn(note); }

    // Producer entry points for the ControlServer socket thread (non-RT).
    void pushNoteOn(int note)  noexcept { samplerCtl_.pushNoteOn(note); }
    void pushNoteOff(int note) noexcept { samplerCtl_.pushNoteOff(note); }
    void reloadSamplesFromConfig() noexcept { samplerCtl_.reloadFromConfig(st::defaultConfigPath()); }

    // Per-slot decode-failure bitmask for the 0xFFFA status query (bit i set =>
    // slot i has a configured path the engine could not decode). Const + thread-safe.
    uint16_t samplerDecodeFailedMask() const noexcept { return samplerCtl_.decodeFailedMask(); }

    // Direct access to strip i (0..3) for block-based processing.
    nxstrip::Strip& strip(int i) { return strip_[i]; }

    static constexpr unsigned kMaxBlock = 128;

    // Mono-compatibility entry (host regression harnesses / legacy callers):
    // in[0..3] = A,B,C,D as MONO. Forwards to the stereo entry with A/B duplicated
    // to both channels — bit-identical to the pre-stereo dry bus (which was mono,
    // duplicated L=R). NOT used by render.cpp.
    void process(const float* const* in, float* const* out, unsigned frames) {
        process(in[0], in[0], in[1], in[1], in[2], in[3], out, frames);
    }

    // Compat overload (Story 1.1 stereo signature): no external FX loop — silent
    // returns, no send-out sink. Forwards to the full Story-1.2 entry point so the
    // host regression harnesses (tools/regression/native_*) and the setup() warmup
    // loop keep compiling and behaving exactly as before (FX loop contributes
    // silence when nothing is patched / no send-out is captured).
    void process(const float* aL, const float* aR,
                 const float* bL, const float* bR,
                 const float* c,  const float* d,
                 float* const* out, unsigned frames) {
        float zero[kMaxBlock] = {0.f};   // shared read-only silence for all 4 returns
        process(aL, aR, bL, bR, c, d, out,
                zero, zero, zero, zero,               // silent FX A/B returns
                nullptr, nullptr, nullptr, nullptr,   // no send-out sink
                nullptr, nullptr, nullptr, nullptr,   // no output-stage sink (Story 1.4)
                frames);
    }

    // Compat overload (Story 1.2 signature): FX loops wired, but no output stage.
    // Every pre-1.4 caller — the ~30 tools/regression/native_* harnesses — lands
    // here. Semantics are preserved exactly: with no output sink requested the
    // stage is skipped and `out` still carries the full program, just as it did
    // when `out` WAS the master output. `out` is the BUS now, and the bus is what
    // those harnesses have always been measuring.
    void process(const float* aL, const float* aR,
                 const float* bL, const float* bR,
                 const float* c,  const float* d,
                 float* const* out,
                 const float* fxARetL, const float* fxARetR,
                 const float* fxBRetL, const float* fxBRetR,
                 float* fxASendL, float* fxASendR,
                 float* fxBSendL, float* fxBSendR,
                 unsigned frames) {
        process(aL, aR, bL, bR, c, d, out,
                fxARetL, fxARetR, fxBRetL, fxBRetR,
                fxASendL, fxASendR, fxBSendL, fxBSendR,
                nullptr, nullptr, nullptr, nullptr,   // no output-stage sink
                frames);
    }

    // Platform-agnostic entry point (Story 1.1: A/B STEREO, C/D MONO; Story 1.2:
    // external stereo FX loops A/B; Story 1.4: the two output stages).
    //   aL/aR = input_a stereo, bL/bR = input_b stereo, c = input_c, d = input_d
    //   (all gathered by the caller). out[0] = master L, out[1] = master R.
    //   fxARetL/R, fxBRetL/R = the FX A/B hardware STEREO returns (from IN 6/7,
    //     IN 8/9) — fed through the return strips into master.
    //   fxASendL/R, fxBSendL/R = OUTPUTS: the FX A/B stereo send buses the caller
    //     writes to hardware (OUT 6/7, OUT 8/9). May be null (compat/warmup).
    //   masterOutL/R, boothOutL/R = OUTPUTS (Story 1.4): the two hardware output
    //     stages. `out` is now an internal BUS (post MasterEq, post MasterLimiter);
    //     each of these is bus -> own gain -> own limiter + soft clip. Both members
    //     of a pair must be non-null together. May be null, in which
    //     case that stage is skipped entirely and `out` still carries the bus — which
    //     is what every host regression harness and the setup() warmup rely on.
    // A/B carry their true stereo image on the dry/Moses AND FX-send paths (Leo's
    // D2 — FX loops are stereo now); C/D fold to centre. The FX send LEAVES the box
    // and the filtered hardware RETURN re-enters — no internal loopback.
    void process(const float* aL, const float* aR,
                 const float* bL, const float* bR,
                 const float* c,  const float* d,
                 float* const* out,
                 const float* fxARetL, const float* fxARetR,
                 const float* fxBRetL, const float* fxBRetR,
                 float* fxASendL, float* fxASendR,
                 float* fxBSendL, float* fxBSendR,
                 float* masterOutL, float* masterOutR,
                 float* boothOutL,  float* boothOutR,
                 unsigned frames) {
        // All internal buffers below are fixed [kMaxBlock] stack arrays indexed by
        // `frames`; a caller passing more than kMaxBlock would overflow them. The
        // assert documents the contract and fires in host/test builds, but it is a
        // no-op on the device (`-DNDEBUG`, bela-flags.mk), so it is NOT a runtime
        // guard there. Clamp as well, so an out-of-contract block truncates instead
        // of smashing the stack on the shipped binary. Unreachable at `-p16` (16
        // frames); this is repo-wide hardening for any future `-p>128` run or a host
        // harness calling wider. (Deferred item, story 1.1/1.2/1.3 code review.)
        assert(frames <= kMaxBlock);
        if (frames > kMaxBlock) frames = kMaxBlock;
        drainParams(); // Phase 3: drain queued param changes before processing
        samplerCtl_.drain(sampler_); // apply queued notes / reloads (RT-safe)

        // ── Step the send-gain smoothers once per block (not per sample).
        // One-pole toward target: avoids zipper noise on fader moves.
        // At norm==0 the target is exactly 0.0, so smoother converges to hard mute.
        {
            const float k = 1.f - sendSmoothCoeff_;
            for (int inp = 0; inp < 4; ++inp) {
                for (int slot = 0; slot < 8; ++slot) {
                    float tgt = send_gain::normToLin(sendNorm_[inp][slot]);
                    // Punch All OVERRIDES the per-input punch: the dry (slot 5) level moves
                    // onto the punch bus (slot 8), so the input level is unchanged, and the
                    // stored per-input targets are left alone for when it goes off. The
                    // smoother makes the flip clickless, like the per-input switch.
                    if (punchAll_) {
                        if (slot == 4) tgt = 0.f;
                        else if (slot == 7) tgt += send_gain::normToLin(sendNorm_[inp][4]);
                    }
                    float g = sendGain_[inp][slot];
                    g += k * (tgt - g);
                    // Snap to target once close enough (avoids denormal + hard-mute exact 0).
                    if (std::fabs(g - tgt) < 1e-7f) g = tgt;
                    sendGain_[inp][slot] = g;
                }
            }
        }

        // ── Run each input strip ─────────────────────────────────────────────
        // A/B stereo via Strip::processPair (one param set per input, shared
        // smoothed trim/gain + 2-lane biquad chain — bit-identical to two mono
        // process() passes on the scalar path). C/D stay on the mono process().
        float oaL[kMaxBlock], oaR[kMaxBlock], obL[kMaxBlock], obR[kMaxBlock];
        float oc[kMaxBlock], od[kMaxBlock];
        // Noise gates (story 2.4) BEFORE the strips, on the raw inputs. A gate that is off is not
        // called and its strip reads the input itself: bit-exact with the pre-gate engine.
        const float *inAL = aL, *inAR = aR, *inBL = bL, *inBR = bR, *inC = c, *inD = d;
        float gAL[kMaxBlock], gAR[kMaxBlock], gBL[kMaxBlock], gBR[kMaxBlock], gC[kMaxBlock], gD[kMaxBlock];
        if (gateOn_[0]) { gate_[0].process(aL, aR, gAL, gAR, frames); inAL = gAL; inAR = gAR; }
        if (gateOn_[1]) { gate_[1].process(bL, bR, gBL, gBR, frames); inBL = gBL; inBR = gBR; }
        if (gateOn_[2]) { gate_[2].process(c, nullptr, gC, nullptr, frames); inC = gC; }
        if (gateOn_[3]) { gate_[3].process(d, nullptr, gD, nullptr, frames); inD = gD; }
        strip_[0].processPair(inAL, inAR, oaL, oaR, frames);
        strip_[1].processPair(inBL, inBR, obL, obR, frames);
        strip_[2].process(inC, oc, frames);
        strip_[3].process(inD, od, frames);

        // ── Larsen feedback killer on C/D (story 2.2) ────────────────────────
        // CHAIN ORDER IS LOAD-BEARING, in both directions:
        //  - AFTER the strip, so the detector sees the post-fader signal — the
        //    real loop gain. Pre-fader it would chase modes that are not in the
        //    room's loop, and miss the ones that are.
        //  - BEFORE anything a talkover story adds downstream. A building howl
        //    must NEVER reach a talkover detector: the system would duck the
        //    music in obedience to the feedback.
        // Flush the config ONCE per block: setConfig() -> applyConfig() calls
        // pow()/asinh(), and setParam runs on the audio thread (sirenDirty_ idiom).
        // Gated on at least one channel being enabled: while both are off there is
        // no reader for the config, so paying 2x pow()+asinh() would undercut the
        // "OFF costs nothing" claim above. This is safe only because larsenDirty_
        // is sticky — it is left true here whenever we skip the flush, so it stays
        // set across every OFF block until a block where a channel is on, and the
        // config is applied THEN, before that block's process() call below.
        if (larsenDirty_ && (larsenCOn_ || larsenDOn_ || larsenAOn_ || larsenBOn_)) {
            larsenC_.setConfig(larsenCfg_);
            larsenD_.setConfig(larsenCfg_);
            larsenA_.setConfig(larsenCfg_);   // shared tuning across all four
            larsenB_.setConfig(larsenCfg_);
            larsenDirty_ = false;
        }
        // Disabled -> the killer is not called AT ALL. Not an internal early
        // return: strictly zero cost, and oc/od are bit-exact on today's engine.
        //
        // Disabling does NOT clear the notch pool, deliberately. Re-enabling
        // therefore re-applies the previously placed notches instantly, at
        // their full depth, while the UI showed nothing for the whole disabled
        // period. That asymmetry is known and accepted: clearing on disable
        // would equally surprise an operator who toggles the enable to A/B the
        // killer and expects to get their notches back. LARSEN_CLEAR is the
        // explicit way to drop the pool.
        if (larsenCOn_) larsenC_.process(oc, frames);
        if (larsenDOn_) larsenD_.process(od, frames);
        // A/B are STEREO: one killer per input, detecting on the mono sum and notching BOTH L and R
        // (processStereo). In place on oaL/oaR, obL/obR — so, like C/D, the sends AND meter slots 1/2
        // downstream read the post-Larsen signal when enabled, and are bit-exact when off (not called).
        if (larsenAOn_) larsenA_.processStereo(oaL, oaR, frames);
        if (larsenBOn_) larsenB_.processStereo(obL, obR, frames);

        // ── Render siren + sampler EARLY so their per-source FX sends can feed
        // the echo/verb/grain buses (post-gain / post-fader sends). Their dry
        // contribution is summed into master later. ──────────────────────────
        float sirL[kMaxBlock], sirR[kMaxBlock];
        { float* sbuf[2] = { sirL, sirR }; std::fill(sirL,sirL+frames,0.f); std::fill(sirR,sirR+frames,0.f);
#ifdef ENGINE_SIREN_OFFCORE
          sirenLink_.read(sirL, frames); std::copy(sirL, sirL + frames, sirR); (void)sbuf;
#else
          siren_.process(sbuf, 2, (int)frames);
#endif
        }
        float spL[kMaxBlock], spR[kMaxBlock];
        std::fill(spL,spL+frames,0.f); std::fill(spR,spR+frames,0.f);
        sampler_.render(spL, spR, frames);
        samplerHpL_.process(spL, frames); samplerHpR_.process(spR, frames);
        { const float sg = samplerGain_; for (unsigned i=0;i<frames;++i){ spL[i]*=sg; spR[i]*=sg; } }

        // ── Build per-destination send buses (gain-weighted sums) ────────────
        // Slot layout (0-indexed array, matching ParamId SENDS_x_G(slot+1)):
        //   [0]=echo_return, [1]=grain_return, [2]=roar_return(subroar),
        //   [3]=verb_return, [4]=dry/moses, [5]=fxA, [6]=fxB, [7]=filter
        // A/B stereo strip signals: L→dry L, R→dry R. C/D mono → both (centre).
        // STEREO buses: dry/Moses, FX A/B sends, echo and filter/punch — every
        // destination whose processor genuinely handles two channels (Story 1.3).
        // MONO buses: grain, verb, subroar — intentional, see the comments at each
        // declaration below. They are fed by a real 0.5*(L+R) SUM, not the left
        // channel alone (that was the pre-1.3 bug: a hard-right source vanished).
        const float* stripL[4] = { oaL, obL, oc, od };   // L (A/B) / mono (C/D)
        const float* stripR[4] = { oaR, obR, oc, od };   // R (A/B) / centre (C/D)

        float dryBusL[kMaxBlock], dryBusR[kMaxBlock];
        // MONO by DSP convention: the subroar valve stage is a single-channel
        // saturator and its output is summed identically into both master
        // channels. Intentional (Story 1.3, AC 7) — not a stereo collapse to fix.
        float roarBus[kMaxBlock];
        float filterBusL[kMaxBlock], filterBusR[kMaxBlock];
        float echoBusL[kMaxBlock], echoBusR[kMaxBlock];
        // MONO by construction: PitchShifterContainer::processBlock(float*, int) is
        // single-channel (per-channel grain sequencer / LFO / envelope state, no
        // channel parameter), so calling it twice per block would cross-feed. Stereo
        // would require a SECOND instance — a doubling of the most expensive
        // per-sample FX to obtain two decorrelated grain streams, i.e. a width
        // effect, not image preservation. Intentional (Story 1.3, D3).
        float grainBus[kMaxBlock];
        // MONO by construction: Freeverb's revmodel::processreplace SUMS its two
        // inputs on its first line (input = (*inputL + *inputR) * gain,
        // dsp/freeverb/revmodel.cpp:74-81) — its stereo is the L/R comb/allpass
        // tuning offset, not the input. Feeding it true L/R cannot preserve the
        // input image. Intentional (Story 1.3, D1).
        float verbBus[kMaxBlock];
        // FX A/B send buses are STEREO now (external loop → hardware OUT).
        float fxABusL[kMaxBlock], fxABusR[kMaxBlock];
        float fxBBusL[kMaxBlock], fxBBusR[kMaxBlock];
        for (unsigned i = 0; i < frames; ++i) {
            dryBusL[i]    = 0.f;
            dryBusR[i]    = 0.f;
            roarBus[i]    = 0.f;
            filterBusL[i] = 0.f;
            filterBusR[i] = 0.f;
            echoBusL[i]   = 0.f;
            echoBusR[i]   = 0.f;
            grainBus[i]  = 0.f;
            verbBus[i]   = 0.f;
            fxABusL[i]   = 0.f;
            fxABusR[i]   = 0.f;
            fxBBusL[i]   = 0.f;
            fxBBusR[i]   = 0.f;
        }
        for (int inp = 0; inp < 4; ++inp) {
            const float gDry    = sendGain_[inp][4]; // slot5 = dry/moses
            const float gRoar   = sendGain_[inp][2]; // slot3 = subroar
            const float gEcho   = sendGain_[inp][0]; // slot1 = echo
            const float gGrain  = sendGain_[inp][1]; // slot2 = grain
            const float gVerb   = sendGain_[inp][3]; // slot4 = verb
            const float gFxA    = sendGain_[inp][5]; // slot6 = fxA return
            const float gFxB    = sendGain_[inp][6]; // slot7 = fxB return
            const float gFilter = sendGain_[inp][7]; // slot8 = filter/punch (BigKnob input punch)
            for (unsigned i = 0; i < frames; ++i) {
                const float sL = stripL[inp][i];       // L (A/B) / mono (C/D)
                const float sR = stripR[inp][i];       // R (A/B) / centre (C/D)
                // Mono sum (NOT L-only): a hard-panned source must not vanish from
                // the mono sends. The 0.5 keeps a mono/centred source (L == R)
                // numerically identical to the pre-1.3 behaviour — same convention
                // as the siren/sampler feeds below.
                const float sm = 0.5f * (sL + sR);      // mono feed for the mono sends
                dryBusL[i]    += sL * gDry;            // slot5 dry/moses = STEREO
                dryBusR[i]    += sR * gDry;
                roarBus[i]    += sm * gRoar;           // grain/verb/subroar stay MONO (see decls)
                filterBusL[i] += sL * gFilter;         // slot8 filter/punch = STEREO (BigKnob is 2-ch)
                filterBusR[i] += sR * gFilter;
                echoBusL[i]   += sL * gEcho;           // slot1 echo = STEREO (Dubwize is 2-ch)
                echoBusR[i]   += sR * gEcho;
                grainBus[i]   += sm * gGrain;
                verbBus[i]    += sm * gVerb;
                fxABusL[i]   += sL * gFxA;             // slot6 FX A send = STEREO (external loop)
                fxABusR[i]   += sR * gFxA;
                fxBBusL[i]   += sL * gFxB;             // slot7 FX B send = STEREO (external loop)
                fxBBusR[i]   += sR * gFxB;
            }
        }
        // FX A/B send buses are complete (no siren/sampler feed) — emit them to the
        // caller's send-out sinks so render.cpp writes them to hardware (OUT 6/7,
        // 8/9). External loop: the send LEAVES the box here and only the hardware
        // return re-enters below. Sinks may be null (compat/warmup — no capture).
        // Protection on the way out (2026-07-20, replacing the story-1.3 saturator).
        // These four channels bypass the master limiter AND the bus soft-clip
        // entirely — a raw sum of 4 inputs at 0 dB send trivially exceeds 1.0 and
        // would hard-clip at the codec. They are the ONLY outputs of the box with
        // nothing else downstream, so they carry their own nx::MasterLimiter.
        //
        // Why not the old param_conv::fxSendSat: it has no threshold, so it coloured
        // at every level (-0.97 dB at 0.5, -2.58 dB at 0.9) to buy a ceiling only
        // needed near full scale. This is the same tanh family, gated by a knee:
        // BIT-transparent below it, bounded above it. FX_SEND_SAT_ON is now a no-op.
        {
            auto emit = [&](float* dL, float* dR, const float* sL, const float* sR,
                            nx::MasterLimiter& lim, nxmeter::MeterShmWriter& mw) {
                // Sink is a PAIR: the limiter is linked-stereo and needs both.
                if (!dL || !dR) return;              // not requested (compat/warmup)
                for (unsigned i = 0; i < frames; ++i) { dL[i] = sL[i]; dR[i] = sR[i]; }
                lim.process(dL, dR, frames);
                if (mw.isOpen()) {
                    // Slots 11/12. values[2] = GR dB, same meaning as slots 7/9/10.
                    const float mv[3] = { lim.peakL(), lim.peakR(), lim.gainReductionDb() };
                    mw.publish(mv, 3);
                }
            };
            emit(fxASendL, fxASendR, fxABusL, fxABusR, fxASendLim_, meterWriterFxASend_);
            emit(fxBSendL, fxBSendR, fxBBusL, fxBBusR, fxBSendLim_, meterWriterFxBSend_);
        }

        // Per-source FX sends: siren + sampler feed the echo/grain/verb buses
        // (post-gain). Send gains default 0 (off). Both are stereo sources, so they
        // feed the STEREO echo bus per channel; their grain/verb feeds stay
        // mono-summed because those buses are mono (see the declarations above).
        // One send gain drives both channels — same pattern as the return strips.
        for (unsigned i = 0; i < frames; ++i) {
            const float sir = (sirL[i] + sirR[i]) * 0.5f;
            const float smp = (spL[i]  + spR[i])  * 0.5f;
            echoBusL[i] += sirL[i] * sirenEchoG_ + spL[i] * samplerEchoG_;
            echoBusR[i] += sirR[i] * sirenEchoG_ + spR[i] * samplerEchoG_;
            grainBus[i] += sir * sirenGrainG_ + smp * samplerGrainG_;
            verbBus[i]  += sir * sirenVerbG_  + smp * samplerVerbG_;
        }

        // ── Slot5 (dry/moses) + slot8 (BigKnob punch) → Moses ────────────────
        float dryL[kMaxBlock], dryR[kMaxBlock];
        // True A/B stereo on the dry/Moses path (was: dryBus mono, duplicated L=R).
        for (unsigned i = 0; i < frames; ++i) { dryL[i] = dryBusL[i]; dryR[i] = dryBusR[i]; }
        // Input punch: the BigKnob filters ONLY the slot-8 punch bus (gated by
        // each input's gain_8 send) and sums into the Moses dry bus. When no
        // input is punched (all gain_8 = 0) the filter bus is silent, so the
        // BigKnob has no effect — turning its knobs can't alter the dry signal.
        // The punch bus is STEREO: BigKnob is a genuine 2-channel processor, so a
        // punched hard-panned input keeps its side into the Moses dry bus.
        float punchL[kMaxBlock], punchR[kMaxBlock];
        bigknob_.process(filterBusL, filterBusR, punchL, punchR, frames);
        for (unsigned i=0;i<frames;++i){ dryL[i]+=punchL[i]; dryR[i]+=punchR[i]; }
        float mosL[kMaxBlock], mosR[kMaxBlock];
        const float* in2[2]  = { dryL, dryR };
        float*       out2[2] = { mosL, mosR };
        // Moses ALWAYS runs, bypassed or not, so its state stays warm for the toggle.
        moses_.process(in2, out2, frames);
        // MOSES_BYPASS crossfade. Moses is an allpass at unity, not the dry signal: at
        // 60 Hz the default crossovers rotate the phase by ~170 deg, so a hard switch
        // jumps the waveform by up to twice its amplitude — a click. mosesBypassMix_
        // (0 = Moses, 1 = dry) walks linearly to its 0/1 target in 10 ms (equal-gain:
        // the two are the same signal up to phase, so equal-power would bump).
        // Settled at 0 or 1 the output is BIT-EXACT the old hard switch (pure Moses
        // output, or a plain dry copy) and costs exactly what it did: the multiply
        // only runs during the fade.
        // The subroar below follows the SAME positions: xfadeX[] records them while
        // the fade runs (mosesFading), the settled position covers the rest.
        float xfadeX[kMaxBlock];
        bool mosesFading = false;
        {
            float x = mosesBypassMix_;
            const float tgt = mosesBypassTarget_;
            if (x == tgt) {
                if (tgt != 0.f)
                    for (unsigned i = 0; i < frames; ++i) { mosL[i] = dryL[i]; mosR[i] = dryR[i]; }
            } else {
                const float step = mosesXfadeStep_;
                for (unsigned i = 0; i < frames; ++i) {
                    // Half-step snap: the fade lands on the target after exactly
                    // round(10 ms * fs) samples, whatever the float accumulation
                    // drift — then holds (x == tgt moves neither way) for the rest
                    // of the block; the fast path takes over from the next one.
                    if (x < tgt)      { x += step; if (x >= 1.f - 0.5f * step) x = 1.f; }
                    else if (x > tgt) { x -= step; if (x <= 0.5f * step)       x = 0.f; }
                    // (1-x)*m + x*d, not m + x*(d-m): exact at both ends of the ramp.
                    const float k = 1.f - x;
                    mosL[i] = k * mosL[i] + x * dryL[i];
                    mosR[i] = k * mosR[i] + x * dryR[i];
                    xfadeX[i] = x;
                }
                mosesBypassMix_ = x;
                mosesFading = true;
            }
        }

        // ── Meter shm: publish Moses 4-band levels to slot 0 ─────────────────
        // values[0..3] = per-band peak (max of L/R channels), measured post-
        // compression AND post-band-EQ (bandOutputLevel() reads the band buffer
        // after the bell runs) — i.e. what actually leaves each band.
        // values[4..7] = per-band gain reduction MAGNITUDE in dB (>= 0),
        // unchanged: measured in the gain computer, upstream of the bell.
        // bandGainReductionDb() returns the signed gain change (<= 0), so we
        // negate it here: the webapp meter contract (meters.ts / BandMeters)
        // expects a positive reduction amount and ignores anything <= 0.
        // RT-safe: relaxed atomic stores only (no alloc/lock/syscall).
        if (meterWriter_.isOpen()) {
            float mv[8];
            for (int b = 0; b < moses::kNumBands; ++b) {
                const float pkL = moses_.bandOutputLevel(b, 0);
                const float pkR = moses_.bandOutputLevel(b, 1);
                mv[b]     = pkL > pkR ? pkL : pkR;   // values[0..3]: peak per band
                mv[4 + b] = -moses_.bandGainReductionDb(b); // values[4..7]: GR magnitude dB (>= 0)
            }
            meterWriter_.publish(mv, 8);
        }

        // ── Slot3 (subroar): valve tube distortion, bypasses Moses ───────────
        float roarB[kMaxBlock];
        valve_.process(roarBus, roarB, frames);

        // Phase alignment with Moses. Moses' recombined 4-band tree is, at unity,
        // AP(xoA) * AP(xoB) * AP(xoC): low = LP_A.AP_C.(LP_B+HP_B), high =
        // HP_A.AP_B.(LP_C+HP_C), and LR4 LP+HP = AP, so low+high = AP_A.AP_B.AP_C.
        // The subroar sums with Moses on the master, so an UNROTATED subroar beat
        // against Moses' rotated bass (measured up to -35 dB at 80 Hz with the slot3
        // send at -6 dB). The same three allpasses here make subroar + Moses sum
        // exactly as subroar + dry did. AFTER the valve on purpose: the saturator
        // keeps the input it had (its envelope bias and shaper are waveform-
        // sensitive), and the alignment is then exact for the fundamental.
        // Bypassed, Moses outputs dry, so the subroar must be unrotated too: same
        // crossfade position as Moses, the allpasses kept running (warm) in both
        // states, bit-exact fast paths at 0 (rotated) and 1 (roarB untouched).
        // Cost: 3 mono biquads per sample, always; +2 mul/sample during the fade.
        float roarRot[kMaxBlock];
        for (unsigned i = 0; i < frames; ++i)
            roarRot[i] = roarAp_[2].processSample(0, roarAp_[1].processSample(0,
                           roarAp_[0].processSample(0, roarB[i])));
        const float* roarM = roarRot;                     // what reaches the master
        if (mosesFading) {
            for (unsigned i = 0; i < frames; ++i) {
                const float x = xfadeX[i];
                roarRot[i] = (1.f - x) * roarRot[i] + x * roarB[i];
            }
        } else if (mosesBypassMix_ != 0.f) {
            roarM = roarB;                                // bypassed: unrotated, as before
        }

        // ── Master bus init: Moses + subroar (dry valve at SUBROAR_LEVEL) ──────
        // The saturated subroar (roarB) is unity from the valve; here we apply
        // the dry master gain, and below we also feed it into the common verb
        // bus at SUBROAR_VERB_SEND so the Reverb knob actually reverberates the
        // distorted subs (both taps see the same pre-gain signal — independent).
        float* outL = out[0]; float* outR = out[1];
        const float dryG = subroarDryGain_, verbG = subroarVerbGain_;
        for (unsigned i=0;i<frames;++i){ outL[i]=mosL[i]+roarM[i]*dryG; outR[i]=mosR[i]+roarM[i]*dryG; }
        // The verb feed keeps the UNROTATED roarB: Freeverb decorrelates its input
        // anyway, so a phase rotation there is inaudible, and this leaves the
        // reverb send exactly as it was, independent of MOSES_BYPASS.
        if (verbG > 0.f)
            for (unsigned i=0;i<frames;++i) verbBus[i] += roarB[i] * verbG;

        // ── FX buses (echo + grain + verb + fxA/B) → summed unfiltered → master ───
        // Graindr: mono grain-send bus, pitch-shifted, wet mix via grainWet_.
        float grain[kMaxBlock];
        for (unsigned i=0;i<frames;++i) grain[i] = grainBus[i];
        grainShifter_.processBlock(grain, (int)frames);
        const float gw = grainWet_ * grainGain_; // wet mix × grain return output gain
        for (unsigned i=0;i<frames;++i) grain[i] *= gw;

        // Dubwize echo: stereo echo-send bus → in-place delay → echoStrip_ (HP).
        // DUBWIZE_DELAY_ENABLED=false: skip processing (pass-through — echo bus
        // carries the dry sum; no delay output). Enabled by default.
        float* echoBuf[2] = { echoBusL, echoBusR };
        if (dubDelayEnabled_) {
            // Mono-sum de l'input dry (AVANT que dubwize_ mute le buffer in place) — iso JUCE.
            for (unsigned i = 0; i < frames; ++i) {
                const float m = 0.5f * (echoBusL[i] + echoBusR[i]);
                dubPpAL_[i] = m; dubPpAR_[i] = 0.f;
                dubPpBL_[i] = m; dubPpBR_[i] = 0.f;
            }
            dubwize_.process(echoBuf, 2, (int)frames);          // normal, in place
            float* ppA[2] = { dubPpAL_, dubPpAR_ }; dubPpA_.process(ppA, 2, (int)frames);
            float* ppB[2] = { dubPpBL_, dubPpBR_ }; dubPpB_.process(ppB, 2, (int)frames);
            const float pp = dubPpValue_;
            if (pp > 0.f) {
                const float keep = 1.f - pp, half = pp * 0.5f;
                for (unsigned i = 0; i < frames; ++i) {
                    echoBusL[i] = keep * echoBusL[i] + half * (dubPpAL_[i] + dubPpBL_[i]);
                    echoBusR[i] = keep * echoBusR[i] + half * (dubPpAR_[i] + dubPpBR_[i]);
                }
            }
        }
        // Ear-protection safety clip, mirroring DubwizePlugin::run() stage 13.
        // NOT a level fix — it only soft-clips near 0 dBFS to stop a runaway echo
        // bus (high feedback + the double-stereo crossfeed) from blasting the
        // output. The +9.8 dB echo-vs-dry buildup at fb 100% is loop physics
        // (identical in the ported VST), not something tanh corrects.
        for (unsigned i = 0; i < frames; ++i) { echoBusL[i] = std::tanh(echoBusL[i]); echoBusR[i] = std::tanh(echoBusR[i]); }
        float echoLA[kMaxBlock], echoRA[kMaxBlock];
        echoStripL_.process(echoBusL, echoLA, frames);
        echoStripR_.process(echoBusR, echoRA, frames);

        // Freeverb reverb: mono verb-send → verbInStrip_ → predelay → revmodel → verbOutStrip_.
        float verbInA[kMaxBlock];
        verbInStrip_.process(verbBus, verbInA, frames);
        for (unsigned i = 0; i < frames; ++i) verbInA[i] = vbPredelay_.processSample(verbInA[i]);
        float vL[kMaxBlock], vR[kMaxBlock];
        // Same buffer on both inputs ON PURPOSE: processreplace sums inputL+inputR
        // on its first line (revmodel.cpp:74-81), so passing two different buffers
        // would NOT produce a stereo reverb — it would just sum them. Freeverb's
        // stereo lives in its L/R comb/allpass tuning offset, never in its input.
        // CONSEQUENCE, so nobody "fixes" it: passing verbInA twice means revmodel
        // sees 2*verbInA on its input line. That doubling is pre-existing and is
        // baked into the reverb's calibrated wet level — feeding it (verbInA, zeros)
        // instead would halve the reverb send by 6 dB, not "correct" anything.
        reverb_.processreplace(verbInA, verbInA, vL, vR, (long)frames, 1);
        // LFO filter on the reverb return (off = not called, bit-exact).
        if (verbLfo_.active()) verbLfo_.process(vL, vR, vL, vR, frames);
        float vLA[kMaxBlock], vRA[kMaxBlock];
        verbOutStripL_.process(vL, vLA, frames);
        verbOutStripR_.process(vR, vRA, frames);

        // FX A/B return strips (HP/LP/Gain) — STEREO, fed by the EXTERNAL hardware
        // returns (IN 6/7, IN 8/9), NOT the internal send buses. One param set per
        // loop drives both L and R (mirrors echoStripL_/R_). With nothing patched,
        // the returns are silent → this path contributes silence (correct external
        // loop behaviour; the old internal loopback is gone).
        float fxALA[kMaxBlock], fxARA[kMaxBlock];
        float fxBLA[kMaxBlock], fxBRA[kMaxBlock];
        fxAStripL_.process(fxARetL, fxALA, frames);
        fxAStripR_.process(fxARetR, fxARA, frames);
        fxBStripL_.process(fxBRetL, fxBLA, frames);
        fxBStripR_.process(fxBRetR, fxBRA, frames);

        // ── Gain-pot level meters → shm slots 1-6 (CLAUDE.md meter contract).
        // pre  = raw input peak  (the buffer fed to each Strip::process)
        // post = strip output peak (after EQ + gain). We publish a single peak
        // (max over L/R) into values[0]/[1]. Read-only over the buffers
        // -> audio output unchanged; cheap max over the block -> RT-safe.
        {
            auto blockPeak = [frames](const float* x) noexcept {
                float m = 0.f;
                for (uint32_t i = 0; i < frames; ++i) {
                    const float a = std::fabs(x[i]);
                    if (a > m) m = a;
                }
                return m;
            };
            // A/B are stereo: report max(|L|,|R|) so a hard-panned source isn't
            // invisible on its input meter. C/D are mono (same buf L/R). fxA/fxB are
            // now STEREO too: pre = the hardware RETURN inputs, post = the per-channel
            // return-strip outputs — so a patched loop shows level, unpatched reads 0.
            const float* preL[6]  = { aL, bL, c, d, fxARetL, fxBRetL };
            const float* preR[6]  = { aR, bR, c, d, fxARetR, fxBRetR };
            const float* postL[6] = { oaL, obL, oc, od, fxALA, fxBLA };
            const float* postR[6] = { oaR, obR, oc, od, fxARA, fxBRA };
            const float* const* srcL = meterTapPre_ ? preL : postL;
            const float* const* srcR = meterTapPre_ ? preR : postR;
            for (int s = 0; s < 6; ++s) {
                const float pl = blockPeak(srcL[s]);
                const float pr = blockPeak(srcR[s]);
                const float p  = pr > pl ? pr : pl;
                meterWriterStrip_[s].publish(p, p);
            }
        }

        // Slots 13/14/15/16 — Larsen C/D/A/B. Layout matches slot 0 (Moses): four
        // values then four values. values[0..3] = notch frequency in Hz
        // (0 = free slot); values[4..7] = depth dB (always <= 0). The order here
        // MUST match the claim loop (s -> slot 13+s): C=13, D=14, A=15, B=16.
        {
            const nx::LarsenKiller* lk[4] = { &larsenC_, &larsenD_, &larsenA_, &larsenB_ };
            for (int s = 0; s < 4; ++s) {
                float v[8];
                for (unsigned i = 0; i < nx::kLarsenNotches; ++i) {
                    v[i]     = lk[s]->notchFreq(i);
                    v[4 + i] = lk[s]->notchDepthDb(i);
                }
                meterWriterLarsen_[s].publish(v, 8);
            }
        }
        // Gate LEDs (slot 26): gain 0..1 per input, then the enables.
        {
            float v[8];
            for (int s = 0; s < 4; ++s) {
                v[s]     = gateOn_[s] ? gate_[s].gain() : 1.f;
                v[4 + s] = gateOn_[s] ? 1.f : 0.f;
            }
            meterWriterGate_.publish(v, 8);
        }

        // FX master sum (echo + grain + verb + fxA + fxB) — fed to the master
        // bus UNFILTERED (fx_bigknob instance removed 2026-06). The fxA/fxB returns
        // are now stereo (per-channel strip outputs).
        float fxmL[kMaxBlock], fxmR[kMaxBlock];
        for (unsigned i=0;i<frames;++i){
            fxmL[i] = echoLA[i] + grain[i] + vLA[i] + fxALA[i] + fxBLA[i];
            fxmR[i] = echoRA[i] + grain[i] + vRA[i] + fxARA[i] + fxBRA[i];
        }
        float* fxbL = fxmL;
        float* fxbR = fxmR;

        // Sum FX master into the main master bus.
        for (unsigned i=0;i<frames;++i){ outL[i]+=fxbL[i]; outR[i]+=fxbR[i]; }

        // ── Siren + sampler dry contribution into master (rendered early; their
        // FX sends already fed the echo/verb/grain buses above). ──────────────
        for (unsigned i=0;i<frames;++i){
            outL[i] += sirL[i] + spL[i];
            outR[i] += sirR[i] + spR[i];
        }

        // ── Parametric EQ (4 bells) then MasterEq (13 bands): the stereo master bus ──
        // After Moses and every return/source summed above, before the bus limiter.
        // Both are linear, so their order does not change the sound; a flat band of
        // either is out of the chain (bit-exact passthrough).
        masterPeq_.process(outL, outR, frames);
        masterEq_.process(outL, outR, frames);

        // ── Master safety stage: FF limiter + soft-clip ceiling (LAST) ───────
        // Runs after every source/return has summed through MasterEq, so it
        // sees the true master peak. Zero added latency. Publishes gain
        // reduction + post peaks + clip bite to meter slot 7.
        masterLimiter_.process(outL, outR, frames);
        if (meterWriterMaster_.isOpen()) {
            const float mv[4] = {
                masterLimiter_.gainReductionDb(), // values[0]: GR magnitude dB (>= 0)
                masterLimiter_.peakL(),           // values[1]: post-clip peak L
                masterLimiter_.peakR(),           // values[2]: post-clip peak R
                masterLimiter_.clipActivity(),    // values[3]: clip bite 0..1
            };
            meterWriterMaster_.publish(mv, 4);
        }

        // ── Output stage: Master + Booth (Story 1.4) ─────────────────────────
        // From here on outL/outR are an internal BUS. Both stages READ them and
        // never write them — that read-only property is what keeps the two outputs
        // independent, and it is asserted by native_output_stage_test.
        //
        // Each stage is `bus -> gain -> limiter + soft clip`. The protection is a
        // second/third nx::MasterLimiter — the SAME device the bus uses — placed
        // DOWNSTREAM of the gain. That position is the whole point: the bus limiter
        // sits upstream of a gain that boosts to +12 dB, so pushing an output fader
        // walks straight past it and nothing protects the codec.
        //
        // (Until 2026-07-20 this was a static x/sqrt(1+x^2) saturator. It had no
        // knee and no detector, so it shaped the program at EVERY level — -2.58 dB
        // at 0.9 — rather than only in the boost region as its own comment claimed.)
        //
        // Slots 9/10 publish what actually LEAVES the box (post-gain, post-limiter).
        // Slot 7 above is the BUS stage and is deliberately pre-gain — a level LED
        // fed from slot 7 would not follow the output fader.
        {
            auto stage = [&](float* dL, float* dR,
                             float& g, const float gTgt,
                             nx::MasterLimiter& lim,
                             nxmeter::MeterShmWriter& mw) {
                // The sink is a PAIR: both or neither. A half-wired stage would
                // leave one channel uninitialised on its way to the DAC, and would
                // publish a peak for a signal that was never delivered. The limiter
                // is linked-stereo and needs both channels regardless.
                if (!dL || !dR) {
                    // Keep the glide state consistent even when the stage is
                    // skipped (compat overloads, setup() warmup), so a later live
                    // block does not ramp from a stale value.
                    g = gTgt;
                    return;
                }
                for (unsigned i = 0; i < frames; ++i) {
                    g += (gTgt - g) * outGainCoef_;
                    // RELATIVE snap. A fixed 1e-7 is below ulp(1.0f) = 1.192e-7, so
                    // a gain descending toward a target >= 1.0 would stall one ulp
                    // above it forever and unity would never be bit-exact after a
                    // fader move. Scaling by the target fixes that; the max(1.f, .)
                    // keeps the absolute floor tight enough near zero to still give
                    // an EXACT hard mute at norm 0 and to avoid denormals (FTZ is
                    // NOT armed in the x86 host tests).
                    if (std::fabs(g - gTgt) < 1e-6f * std::max(1.f, gTgt)) g = gTgt;
                    dL[i] = outL[i] * g;
                    dR[i] = outR[i] * g;
                }
                // Protection, DOWNSTREAM of the gain — in place on the sink, so the
                // bus (outL/outR) is never written. This is what makes the two
                // outputs independent, and what AC4's bit-exactness asserts.
                lim.process(dL, dR, frames);
                if (mw.isOpen()) {
                    // values[2] = gain reduction dB, the SAME meaning as slot 7's
                    // values[0]. All three stages report GR identically.
                    const float mv[3] = { lim.peakL(), lim.peakR(), lim.gainReductionDb() };
                    mw.publish(mv, 3);
                }
            };
            stage(masterOutL, masterOutR, masterGain_, masterGainTarget_,
                  masterOutLim_, meterWriterMasterOut_);
            stage(boothOutL,  boothOutR,  boothGain_,  boothGainTarget_,
                  boothOutLim_,  meterWriterBoothOut_);
        }

        // ── Meter shm: publish siren panel-LED brightness to slot 8 ──────────
        // values[0] = siren_.ledLevel() (0..1, follows the switched rail: lit
        // whenever the siren is powered). Siren was already processed this block (above), so
        // ledLevel() is current. RT-safe relaxed store.
        if (meterWriterSiren_.isOpen()) {
#ifdef ENGINE_SIREN_OFFCORE
            const float mv[1] = { sirenLink_.led() };
#else
            const float mv[1] = { siren_.ledLevel() };
#endif
            meterWriterSiren_.publish(mv, 1);
        }
    }

    // Single-sample hook used by the host parity test (processes a 1-sample
    // block through strip 0 — bit-identical to strip(0).process() with N=1).
    float processStrip0(float x) {
        float out;
        strip_[0].process(&x, &out, 1);
        return out;
    }

    // MOSES_BYPASS crossfade position (0 = Moses, 1 = dry), read by the host test.
    // (native_moses_bypass_xfade_test checks it lands on exactly 0.f / 1.f.)
    float mosesBypassMix() const noexcept { return mosesBypassMix_; }

private:
    nxstrip::Strip strip_[4];
    moses::MultibandCompressor moses_;
    // MOSES_BYPASS (A/B against the dry bus), crossfaded: setParam writes the 0/1
    // target, process() walks the mix toward it by mosesXfadeStep_ per sample.
    // Snapped to the target (no fade) by setSampleRate() and applyDefaults().
    static constexpr float kMosesXfadeSeconds = 0.010f;
    float mosesBypassTarget_ = 0.f;           // 0 = Moses, 1 = bypassed (dry)
    float mosesBypassMix_    = 0.f;           // current crossfade position, same sense
    float mosesXfadeStep_    = 1.f / 441.f;   // = 1 / round(10 ms * fs), set in setSampleRate()
    // Subroar phase alignment with Moses: allpasses at xoB, xoA, xoC (mono).
    moses::LinkwitzRileyFilter roarAp_[3];
    // Called wherever Moses' crossovers move (setParam MOSES_XOVER_*, prepare).
    // Reads Moses' stored values, i.e. AFTER its B < A < C anti-overlap clamp.
    // setCutoffFrequency() early-outs when unchanged.
    void syncRoarAllpass() noexcept {
        roarAp_[0].setCutoffFrequency(moses_.crossoverFreqB());
        roarAp_[1].setCutoffFrequency(moses_.crossoverFreqA());
        roarAp_[2].setCutoffFrequency(moses_.crossoverFreqC());
    }
    // Subroar parallel branch: LP+Sat extraction → HP trim (bypasses Moses).
    subroar::GrillDist valve_; // subroar GRILL distortion (Drive/Emphasis/Diode/Fold/LPF)
    // Equal-power dry/wet: dry (valve -> master) and wet (valve -> common verb
    // bus) gains are derived from Level (overall) + Mix (0=dry .. 1=wet).
    float subroarLevel_    = 1.f;  // SUBROAR_LEVEL overall gain
    float subroarMix_      = 0.f;  // SUBROAR_MIX 0..1
    float subroarDryGain_  = 1.f;  // = level * cos(mix*pi/2)
    float subroarVerbGain_ = 0.f;  // = level * sin(mix*pi/2)
    void updateSubroarMix() noexcept {
        const float a = subroarMix_ * 1.57079633f;
        subroarDryGain_  = subroarLevel_ * std::cos(a);
        subroarVerbGain_ = subroarLevel_ * std::sin(a);
    }
    // Input punch filter: BigKnob on dry bus (filter_send → moses_return), pre-Moses.
    bigknob::BigKnobDsp bigknob_;
    // (fx_bigknob FX-master filter removed 2026-06; FX returns sum unfiltered.)
    float fs_ = 48000.f;
    // FX A/B return strips (HP/LP/Gain). ONE Strip instance PER channel (L/R),
    // mirroring echoStripL_/R_: one param set drives both, processed per-channel.
    // The external stereo returns (IN 6/7, IN 8/9) feed these — Story 1.2.
    nxstrip::Strip fxAStripL_, fxAStripR_, fxBStripL_, fxBStripR_;
    // FX send protection (2026-07-20, replacing the story-1.3 saturator). The sends
    // bypass the master limiter AND the bus soft clip, so these are the only thing
    // standing between a hot send sum and codec hard-clipping on OUT 6-9. Same
    // device, control set and defaults as the bus and the two output stages.
    // A and B are independent: they feed different outboard gear.
    nx::MasterLimiter fxASendLim_, fxBSendLim_;

    // ── Output stage: Master + Booth (Story 1.4, rescoped 2026-07-20) ─────────
    // The post-limiter program is a BUS; these two stages tap it read-only, each
    // `gain -> limiter + soft clip -> hardware`. *Target_ is written by setParam
    // (control thread), the un-suffixed value is ramped in process() (audio thread).
    // Defaults are the 0 dB / protection-ON state so a core that never receives a
    // param behaves like the shipped default.
    float masterGainTarget_ = 1.f, masterGain_ = 1.f;   // linear, 1.0 = 0 dB
    float boothGainTarget_  = 1.f, boothGain_  = 1.f;
    float outGainCoef_      = 1.f;   // per-sample glide coeff (gains), setSampleRate()
    // Per-output protection. Same device as the bus masterLimiter_, but DOWNSTREAM
    // of the output gain — the bus one is upstream of a +12 dB boost and is
    // therefore defeated by it. Their defaults (see the class) already match
    // defaultNorm(), so a core that never receives a param is still protected.
    nx::MasterLimiter masterOutLim_, boothOutLim_;
    st::HighPassChain samplerHpL_, samplerHpR_; // SampleTower LowCut (per channel)
    float samplerGain_ = 1.f;              // SampleTower output gain (linear)
    float samplerLowCutHz_ = 30.f;         // SampleTower LowCut cutoff
    // Per-source FX send gains (siren/sampler → echo/verb/grain), default 0 (off).
    float sirenEchoG_ = 0.f, sirenVerbG_ = 0.f, sirenGrainG_ = 0.f;
    float samplerEchoG_ = 0.f, samplerVerbG_ = 0.f, samplerGrainG_ = 0.f;
    float grainGain_ = 1.f;                // grain return output gain (linear)
    // Master 13-band peaking EQ: FINAL stage on the stereo bus. Default flat (all bands 0 dB).
    MasterEq masterEq_;
    ParametricEq masterPeq_;    // the 4-band parametric EQ module (MASTER_PEQ_*)
    // Master safety stage: zero-latency FF limiter + soft-clip ceiling, runs
    // AFTER MasterEq (the very last thing before out[]). Both stages default ON;
    // toggled from the webapp via MASTER_LIMITER_ENABLED / MASTER_CLIP_ENABLED.
    nx::MasterLimiter masterLimiter_;
    // Siren generator (phase 2 task 1): idle by default (power=false), sums into master pre-EQ.
#ifdef ENGINE_SIREN_OFFCORE
    nxsiren::SirenLink sirenLink_;
public:
    nxsiren::SirenLink& sirenLink() { return sirenLink_; }
private:
#else
    siren::SirenEngine siren_;
#endif
    // Graindr granular FX (phase 2 task 2): mono grain-send, sums into master L+R pre-EQ.
    graindr::PitchShifterContainer grainShifter_;
    // Dubwize echo FX (phase 2 task 3): stereo echo-send (dry sum), sums into master L+R pre-EQ.
    dubwize::DubwizeEngine dubwize_;
    // Ping-pong (double stereo echo, iso JUCE 3-engines) : deux engines parallèles
    // alimentés en mono (L=somme, R=0), cf=100 %, timeLink=true ; ppA=time1, ppB=time2.
    dubwize::DubwizeEngine dubPpA_;
    dubwize::DubwizeEngine dubPpB_;
    float dubPpAL_[kMaxBlock], dubPpAR_[kMaxBlock];
    float dubPpBL_[kMaxBlock], dubPpBR_[kMaxBlock];
    // Echo strip: HP ~120 Hz on the dubwize return bus. ONE Strip instance PER
    // channel — a single mono Strip processed as .process(L) then .process(R)
    // shares its biquad recurrence state across the two (decorrelated) channels,
    // injecting a per-block discontinuity that generates HF harmonics + a
    // block-rate IMD ladder (the "bit-crush in the highs" on the wet returns).
    nxstrip::Strip echoStripL_, echoStripR_;
    // Freeverb reverb (phase 2 task 4): stereo verb-send (dry sum) → verbInStrip_ → revmodel → verbOutStrip{L,R}_, sums into master L+R pre-EQ.
    // revmodel is the classic Jezar Schroeder reverb (8 combs + 4 allpasses per channel, ~44.1/48 kHz tuned).
    nxstrip::Strip verbInStrip_;   // HP ~80 Hz + LP ~8000 Hz on verb send (mono — single channel, no sharing)
    revmodel       reverb_;        // Freeverb revmodel (wet=1, dry=0, room=0.7, damp=0.5)
    nxdsp::MonoPredelay vbPredelay_; // predelay on the verb-send input, pre-Freeverb
    nx::LfoBell verbLfo_;            // LFO-swept bell on the reverb return, before verbOutStrip
    nxstrip::Strip verbOutStripL_, verbOutStripR_;  // HP ~80 Hz on reverb return — one per channel (see echoStrip note)
    // SampleTower sampler (phase 2 task 5): 11-slot polyphonic sampler, ISO to the DPF VST3.
    // Sample memory is resident after loadSamples(); render() is fully lock-free.
    st::Sampler    sampler_;
    st::SamplerControl samplerCtl_;
    int            slotsLoaded_ = 0;

    // ── Phase 3 Task 1b: per-input send gains ────────────────────────────────
    // sendNorm_[input][slot] — normalized 0..1 targets (set via setParam, SENDS_x_Gy).
    // sendGain_[input][slot] — smoothed linear gains (one-pole toward normToLin(target)).
    // Slot 0-indexed: 0=echo,1=grain,2=roar,3=verb,4=dry/moses,5=fxA,6=fxB,7=filter.
    // Default: only slot4 (dry/moses) = 0.8333 (0 dB), rest = 0.0 (mute).
    float sendNorm_[4][8] = {};   // zero-init (C++11/14 guaranteed)
    float sendGain_[4][8] = {};   // zero-init; applyDefaults() sets correct initials
    float sendSmoothCoeff_ = 0.f; // set by setSampleRate()
    bool  punchAll_ = false;      // PUNCH_ALL: override every input onto the punch bus

    // ── Phase 3 Task 1: setParam accumulated state ────────────────────────
    // BigKnob cached param structs (BigKnobDsp::setParams takes the whole struct).
    bigknob::BigKnobParams bkParams_;    // input bigknob_

    // Siren: accumulate into struct, push atomically via setParameters().
#ifdef ENGINE_SIREN_OFFCORE
    nxsiren::SirenControl sirenParams_;
#else
    siren::SirenEngine::Params sirenParams_;
#endif
    bool sirenDirty_ = false;

    // Graindr: accumulate into a local pod, push via setPs1Parameters().
    struct GrainPState {
        float grainSize  = 50.f;
        float pitchShift = 0.f;
        float fineTune   = 0.f;
        float texture    = 0.5f;
        float stretch    = 1.f;
        float feedback   = 0.f;
        float shimmer    = 0.f;
        float shimmerHiCut = 8000.f;
        float loCut = 20.f;       // grain output low cut (HP) Hz
        graindr::PlaybackDirection dir  = graindr::PlaybackDirection::FORWARD;
        graindr::ToneType          tone = graindr::ToneType::DIGITAL;
        float modFreq  = 0.5f;
        float modDepth = 0.f;
        graindr::FastMathLFO::LFOWave modWave = graindr::FastMathLFO::SIN;
    } grainP_;
    bool  grainDirty_    = false;
    bool  grainModDirty_ = false;
    float grainWet_      = 1.0f; // GRAINDR_DRYWET: scale grain output (1.0 = full wet, default)

    // Dubwize: accumulate into DelayParams + EffectsParams structs.
    dubwize::DubwizeEngine::DelayParams  dubDP_;
    // dubEP_: initialized with prod-safe defaults (same as the old applyDefaults stub).
    // decimEnabled=false, filterEnabled=false, bmEnabled=false keeps the default sound
    // unchanged (matches the original direct setEffectsParameters() call).
    // DUBWIZE_FILTER_ENABLED, DUBWIZE_BIT_CRUSH, DUBWIZE_STEREO_SPREAD, DUBWIZE_EFFECTS_ROUTING
    // and DUBWIZE_DECIM_ENABLED (2026-09-24) are the only EP fields with ParamIds — applyDefaults() drives them via defaultNorm().
    dubwize::DubwizeEngine::EffectsParams dubEP_ = [](){
        dubwize::DubwizeEngine::EffectsParams ep;
        ep.routing      = dubwize::DubwizeEngine::EffectsRouting::Wet;
        ep.decimEnabled = false;
        ep.filterEnabled= false;
        ep.bmEnabled    = false;
        return ep;
    }();
    struct DubNorm { float time = 0.1f; float mix = 50.f; } dubNorm_;
    bool dubDirty_   = false;
    bool dubEPDirty_ = false;
    // Tap-tempo / beat-multiply state. The front measures tap intervals (JUCE
    // TapTempoHandler parity) and pushes Tap Interval / Snapshot / Enabled; the
    // engine derives dubDP_.time_ms from time, beat multiply and tap state.
    float dubTimeMs_        = 200.f;
    float dubTime2Ms_ = param_conv::toDubwizeTime(0.04952f);   // raw time2 (≈100 ms, = défaut norm DUBWIZE_TIME2)
    float dubTapIntervalMs_ = 500.f;
    float dubTapSnapshotMs_ = 200.f;
    float dubBeatMult_      = 1.f;
    bool  dubTapEnabled_    = false;
    float dubPpValue_ = 0.f;   // ping-pong blend weight 0..1 (read per-block)
    static float beatFactor(float norm) noexcept {
        static constexpr float f[9] = {0.25f, 1.f/3.f, 0.5f, 2.f/3.f, 0.75f, 1.f, 1.25f, 4.f/3.f, 1.5f};
        int i = (int) (norm * 8.f + 0.5f); i = i < 0 ? 0 : (i > 8 ? 8 : i); return f[i];
    }
    void recomputeDubTime() noexcept {
        float t = dubTapEnabled_
            ? dubBeatMult_ * dubTapIntervalMs_ + (dubTimeMs_ - dubTapSnapshotMs_)
            : dubTimeMs_ * dubBeatMult_;
        t = t < 1.f ? 1.f : (t > 2000.f ? 2000.f : t);
        dubDP_.time_ms = t;
        // time2 suit beatMultiply (comme JUCE effectiveTime2 = time2Raw × beatMult) ;
        // le tap-tempo n'affecte QUE time1.
        float t2 = dubTime2Ms_ * dubBeatMult_;
        dubDP_.time2_ms = t2 < 1.f ? 1.f : (t2 > 2000.f ? 2000.f : t2);
        dubDirty_ = true;
    }
    // DUBWIZE_DELAY_ENABLED: gates dubwize_.process() in process().
    // Default true (Delay Enabled = on, DEFAULT_DELAY_ENABLED = true).
    bool dubDelayEnabled_ = true;

    // ── Phase 3 Task 3: per-param normalized value snapshot ──────────────
    // Written from setParam (audio thread or applyDefaults); read from
    // ControlServer thread via snapshot().  Relaxed atomics — no RT ordering.
    std::atomic<float> paramNorm_[kParamCount];

    // ── Phase 3 Task 1: SPSC param queue ─────────────────────────────────
    ParamMsg          qBuf_[kQueueCap];
    std::atomic<unsigned> qHead_ /*write idx*/ { 0 };
    std::atomic<unsigned> qTail_ /*read  idx*/ { 0 };
    // Surface queue: same structure, its own producer (SurfaceLink).
    ParamMsg          sqBuf_[kSurfaceQueueCap];
    std::atomic<unsigned> sqHead_ { 0 };
    std::atomic<unsigned> sqTail_ { 0 };

    // ── Meter shm writer (Moses slot 0) ──────────────────────────────────
    // Mapped once in setSampleRate() (non-RT); publish() is RT-safe
    // (relaxed atomic stores, no alloc/lock/syscall on the audio path).
    // Degrades gracefully to no-op if /dev/shm/nexus-meters is unavailable.
    nxmeter::MeterShmWriter meterWriter_;
    // ── Meter shm writer (master limiter slot 7) ─────────────────────────
    // Second writer on the SAME segment, claiming slot 7 (single-writer-per-
    // slot is preserved: slot 0 = Moses, slot 7 = master limiter). Publishes
    // values[0]=GR magnitude dB, [1]=peak L, [2]=peak R, [3]=clip bite 0..1.
    nxmeter::MeterShmWriter meterWriterMaster_;
    // ── Meter shm writer (siren LED slot 8) ──────────────────────────────
    // Third writer on the SAME segment, claiming slot 8. Publishes the NJD
    // siren's panel-LED brightness (values[0] = siren_.ledLevel(), 0..1). The
    // board has no LED driver, so it follows the switched rail, not the sweep.
    nxmeter::MeterShmWriter meterWriterSiren_;
    nxmeter::MeterShmWriter meterWriterStrip_[6]; // slots 1-6: inputs A-D, fxA, fxB

    // ── Larsen feedback killer, one per input (story 2.2; A/B added 2026-07-24) ──
    // C and D are MONO mic channels; each gets its own pool (they are not summed —
    // separate mics, separate room modes). A and B are STEREO: each is one killer
    // detecting on the mono sum 0.5*(L+R) and notching both L and R (processStereo).
    // The CONFIG is shared across all four (one set of tuning ParamIds); only the
    // enable is per input. static_assert ties the killer's stereo scratch to kMaxBlock.
    static_assert(nx::kLarsenMaxBlock >= kMaxBlock,
                  "LarsenKiller::sum_ scratch (kLarsenMaxBlock) must cover the engine block ceiling");
    nx::LarsenKiller         larsenC_, larsenD_, larsenA_, larsenB_;
    nx::LarsenKiller::Config larsenCfg_;
    bool                     larsenDirty_ = false;
    bool                     larsenCOn_ = false, larsenDOn_ = false;
    bool                     larsenAOn_ = false, larsenBOn_ = false;
    nx::NoiseGate            gate_[4];                 // input noise gates A-D (story 2.4)
    bool                     gateOn_[4] = {};           // off by default: not called at all
    nxmeter::MeterShmWriter  meterWriterGate_;          // slot 26: gate LEDs
    bool                     larsenClearPrev_ = false; // rising-edge latch, see LARSEN_CLEAR
    // Story 1.4 output stage. values[0]=peak L, [1]=peak R, [2]=gain reduction dB
    // (same meaning as slot 7's values[0]), all measured POST gain and POST
    // limiter/clip — unlike slot 7, which is the bus and is PRE output gain.
    nxmeter::MeterShmWriter meterWriterMasterOut_; // slot 9  = master out
    nxmeter::MeterShmWriter meterWriterBoothOut_;  // slot 10 = booth out
    // FX SEND meters (2026-07-20). Distinct from slots 5/6, which meter the RETURN.
    // values[0]=peak L, [1]=peak R, [2]=GR dB, post-limiter — what leaves on OUT 6-9.
    nxmeter::MeterShmWriter meterWriterFxASend_;   // slot 11 = fxA send
    nxmeter::MeterShmWriter meterWriterFxBSend_;   // slot 12 = fxB send
    // Larsen killer notch state (story 2.2): slots 13-16 = C, D, A, B. Same
    // 4+4 layout as slot 0 (Moses); no flags use, no MeterShm contract change.
    nxmeter::MeterShmWriter meterWriterLarsen_[4]; // slots 13-16: larsen C, D, A, B
    bool meterTapPre_ = false;                    // false = post-gain (default)
};

// Faceplate LED defaults (2026-11-14). The bridge relies on these exact numbers: it compares the dumped
// default (0xFFFE) with the saved surface.json value, and 0.70711 -> byte 128 = the firmware's old fixed level.
static_assert(InputCore::defaultNorm(ParamId::LED_BRIGHTNESS) == 0.70711f, "LED_BRIGHTNESS default");
static_assert(InputCore::defaultNorm(ParamId::LED_RAINBOW) == 0.f, "LED_RAINBOW default: off");
// Palette defaults: the bridge's graph_model.rs repeats these to the digit (0x00FF00 / 2^24 etc.).
static_assert(InputCore::defaultNorm(ParamId::LED_COLOR_GREEN) == 65280.f / 16777216.f, "green default");
static_assert(InputCore::defaultNorm(ParamId::LED_COLOR_CLIP) == 16777215.f / 16777216.f, "clip default");
static_assert(InputCore::defaultNorm(ParamId::LED_CLIP_MODE) == 0.f, "clip mode default: off");
