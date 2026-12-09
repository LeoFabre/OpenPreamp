// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// Larsen (acoustic-feedback) killer — POLICY layer (story 2.2, FR-16).
// Spec: docs/superpowers/specs/2026-07-22-larsen-feedback-killer-design.md
//
// Measurement lives in LarsenAnalysis.hpp. This header decides: when a band is
// confirmed as feedback, which notch takes it, how deep it goes, and when it
// is evicted. The operator's only controls are on/off and clearAll() -- there
// is no per-notch veto; see the deferred-work note (a frequency blacklist
// dragged in analysis-band masking and an unsolved detection dead zone, and
// was cut before it shipped).
//
// TWO DECISIONS THAT LOOK LIKE BUGS AND ARE NOT — read the spec before
// "fixing" either:
//
//  1. A NOTCH DOES NOT RELEASE WHEN THE FEEDBACK STOPS. It stopped *because*
//     of the notch. Releasing on "no more emergence" gives a guaranteed
//     oscillation: notch -> quiet -> release -> howl -> notch. Auto-release
//     exists, is time-based, and is OFF by default.
//
//  2. MONOTONIC GROWTH IS NOT A REQUIRED TEST. Feedback grows only until it
//     saturates the loop, so a howl that is already established is steady.
//     Requiring growth would blind the detector exactly on the panic case.
//
// Bit-transparent when idle by construction: the analysis bank sits on a tap
// and no notch is applied until one is allocated.
#include "LarsenAnalysis.hpp"
#include <cmath>
#include <cstdint>

namespace nx {

inline constexpr unsigned kLarsenNotches = 4;   // one meter slot holds 4+4 floats

// Max frames in one process()/processStereo() call. Mirrors InputCore::kMaxBlock (the engine caps a
// block there, and one call == one detector step); sizes the stereo mono-sum scratch. A static_assert
// in InputCore ties the two so this can never silently drift below the real block ceiling.
inline constexpr unsigned kLarsenMaxBlock = 128;

// Eviction guards (see allocate()).
inline constexpr float kEvictHoldSec  = 2.f;    // a slot cannot be re-evicted this soon
inline constexpr float kEvictMarginDb = 3.f;    // "near full depth" = within this of the max

class LarsenKiller {
public:
    struct Config {
        float sensitivity    = 0.5f;   // 0 = cautious, 1 = aggressive
        float maxDepthDb     = -18.f;  // -6 .. -36
        float notchQ         = 40.f;
        float autoReleaseSec = 0.f;    // 0 = never release (the default)
    };

    void setSampleRate(float fs) {
        fs_ = fs > 1000.f ? fs : 48000.f;
        an_.setSampleRate(fs_);
        fe_.setSampleRate(fs_);
        for (auto& n : notch_) n.bq.reset();
        reset();
        applyConfig();
    }

    void setConfig(const Config& c) { cfg_ = c; applyConfig(); }

    // Drops every notch. The operator's only control besides on/off.
    void clearAll() {
        for (auto& n : notch_) {
            n = Notch{};
            n.bq.reset();
        }
        an_.reset();
        fe_.reset();
        confBand_ = -1; confSamples_ = 0; confFreq_ = 0.f;
    }

    void reset() {
        clearAll();
        blockCount_ = 0;
    }

    // MONO entry point (inputs C/D). Behaviour is unchanged from story 2.2 — the body is now
    // sanitise -> apply-notches -> detectManage, the last two steps shared with processStereo().
    void process(float* io, uint32_t frames) {
        if (frames == 0) return;
        sanitise(io, frames);

        // Apply the notches currently in force. Nothing allocated -> nothing touched -> bit-exact.
        for (auto& n : notch_)
            if (n.active && n.curDb < -0.001f)
                n.bq.processBlock(io, io, frames);

        // Detect + manage the pool on the POST-notch signal (see detectManage()).
        detectManage(io, frames);
    }

    // STEREO entry point (inputs A/B). Detection runs on the mono SUM 0.5*(L+R) -- a room mode is a
    // mono phenomenon at the SAME frequency in both channels -- and each notch is applied to BOTH L
    // and R via BiquadMulti's pair path (one coefficient set, dedicated per-channel state, so no
    // extra setPeakBW: the maxUs bound of one recompute per block is preserved). A stereo instance
    // uses only the biquads' PAIR state; a mono instance uses only their scalar state -- no cross-talk.
    void processStereo(float* L, float* R, uint32_t frames) {
        if (frames == 0) return;
        if (frames > kLarsenMaxBlock) frames = kLarsenMaxBlock;   // engine caps at kMaxBlock; defensive
        sanitise(L, frames);
        sanitise(R, frames);

        // Apply each active notch to BOTH channels (pair state, shared coefficients).
        for (auto& n : notch_)
            if (n.active && n.curDb < -0.001f)
                n.bq.processBlockPair(L, R, L, R, frames);

        // Detect on the POST-notch mono sum (same reason the mono tap is post-notch, below).
        for (uint32_t i = 0; i < frames; ++i) sum_[i] = 0.5f * (L[i] + R[i]);
        detectManage(sum_, frames);
    }

    unsigned activeCount() const {
        unsigned c = 0;
        for (const auto& n : notch_) if (n.active) ++c;
        return c;
    }
    float notchFreq(unsigned i) const {
        return i < kLarsenNotches && notch_[i].active ? notch_[i].freq : 0.f;
    }
    // The plain depth, always <= 0.
    float notchDepthDb(unsigned i) const {
        if (i >= kLarsenNotches || !notch_[i].active) return 0.f;
        return notch_[i].curDb;
    }

private:
    struct Notch {
        nxstrip::BiquadMulti bq;
        float freq     = 0.f;
        float curDb    = 0.f;   // <= 0
        float targetDb = 0.f;
        bool  active   = false;
        bool  moving   = false;
        bool  pendingCoef = false;  // depth/bandwidth changed, coefficients stale
        uint32_t idleBlocks = 0;
        uint32_t bornBlock  = 0;    // for the eviction hold-down
    };

    void applyConfig() {
        // Sensitivity moves E and the confirmation window TOGETHER: they trade
        // the same thing (false positives vs reaction time) and exposing them
        // separately would invite incoherent combinations.
        const float s = cfg_.sensitivity < 0.f ? 0.f : (cfg_.sensitivity > 1.f ? 1.f : cfg_.sensitivity);
        const float eDb    = 15.f - 7.f * s;             // 15 -> 8 dB
        const float confMs = 250.f - 170.f * s;          // 250 -> 80 ms
        threshLin_  = std::pow(10.f, eDb / 20.f);
        // Confirmation is accumulated in SAMPLES, not in occurrences. Each
        // estimator window is 8 cycles clamped to [20, 80] ms, so its length
        // depends on frequency; counting windows would make the confirmation
        // time frequency-dependent, and counting blocks would be flatly wrong
        // (confBlocks_ only advances once per window, not once per block).
        confSamplesNeeded_ = (uint32_t)(confMs * 0.001f * fs_);
        if (confSamplesNeeded_ < 1) confSamplesNeeded_ = 1;

        float q = cfg_.notchQ;
        if (q < 5.f)   q = 5.f;
        if (q > 200.f) q = 200.f;
        bwOct_ = (2.f / 0.69314718f) * std::asinh(1.f / (2.f * q));
        // Loop-invariant across coalesceTarget's candidates: hoisted out of it.
        halfBwRatio_ = std::pow(2.f, bwOct_ * 0.5f) - 1.f;

        maxDepthDb_ = cfg_.maxDepthDb;
        if (maxDepthDb_ > -1.f)  maxDepthDb_ = -1.f;
        if (maxDepthDb_ < -36.f) maxDepthDb_ = -36.f;

        // A config change must reach notches that have already SETTLED.
        // Without this, a settled notch keeps its old bandwidth forever and
        // never ramps toward a newly deeper maximum: notchQ and maxDepthDb
        // would appear to do nothing until the next confirmation.
        //
        // The recompute is REQUESTED, not performed -- pendingCoef is consumed
        // on the slot's round-robin turn, so changing the config still costs at
        // most one setPeakBW in any one block.
        for (auto& n : notch_) {
            if (!n.active) continue;
            n.pendingCoef = true;
            // Do not revive a notch that is deliberately on its way to 0 dB
            // (auto-released): those have targetDb == 0.
            if (n.targetDb < -0.001f) {
                n.targetDb = maxDepthDb_;
                n.moving   = true;
            }
        }
    }

    // Returns the index of an active notch whose bandwidth already covers f.
    int coalesceTarget(float f) const {
        for (unsigned i = 0; i < kLarsenNotches; ++i) {
            if (!notch_[i].active) continue;
            // Bandwidth in Hz for bwOct octaves centred on the notch.
            const float half = notch_[i].freq * halfBwRatio_;
            if (std::fabs(f - notch_[i].freq) <= half * 2.f) return (int)i;
        }
        return -1;
    }

    // -1 = no slot available; the candidate is REFUSED rather than served by
    // sacrificing a notch that is still doing its job.
    int allocate(uint32_t frames) {
        for (unsigned i = 0; i < kLarsenNotches; ++i) {
            if (!notch_[i].active) return (int)i;
        }

        // Pool full. Evict the SHALLOWEST -- the one doing the least work --
        // but only under two guards, because eviction is violent: the outgoing
        // notch drops from its depth to nothing instantly and the incoming one
        // starts at -6 dB, so a mode that was held down by -18 dB returns
        // ~12 dB louder for ~100 ms. In a room with more modes than slots, an
        // unguarded rule does that forever.
        const uint32_t hold = (uint32_t)(kEvictHoldSec * fs_ / (float)frames);
        int   worst = -1;
        float shallowest = -1000.f;
        for (unsigned i = 0; i < kLarsenNotches; ++i) {
            const Notch& n = notch_[i];
            // Hold-down: a slot may not be re-evicted within kEvictHoldSec of
            // being placed. Without it two modes trade one slot indefinitely.
            if (blockCount_ - n.bornBlock < hold) continue;
            if (n.curDb > shallowest) { shallowest = n.curDb; worst = (int)i; }
        }
        // Hysteresis: if even the shallowest candidate is already at (or within
        // kEvictMarginDb of) full depth, every slot is working. Refuse the new
        // candidate instead of trading a proven notch for an unproven one.
        if (worst >= 0 && shallowest <= maxDepthDb_ + kEvictMarginDb) return -1;
        return worst;
    }

    // The estimator's `armed()` is AMBIGUOUS: false means EITHER "never
    // started" OR "started, ran its whole window and gave up because the band
    // held no tone". It never restarts itself. So this function must be read
    // as a total function over both meanings — and it is: every path that
    // leaves the estimator un-armed and un-ready falls through to the
    // emergent-band search below, which re-start()s it (or, if nothing is
    // emergent, simply retries on the next block). There is no state in which
    // the detector is left permanently idle with a live emergent band.
    // Steps shared by process() and processStereo(): measure what survived the notches, refine at
    // most one candidate, advance depths. The tap is POST-notch and that is load-bearing -- emergence
    // is a RELATIVE statistic, so a mode already killed must leave it or it masks the others (with 5
    // tones the best emergence is +10.3 dB, under threshold; measured post-notch the pool can fill).
    // With no notch allocated the apply step is a no-op, so post-notch == pre-notch and idle stays
    // bit-transparent.
    void detectManage(const float* io, uint32_t frames) {
        an_.analyse(io, frames);
        coefSpent_ = false;          // this block's single setPeakBW budget
        stepDetector(io, frames);    // refine at most ONE candidate (hard maxUs bound)
        stepDepths(frames);          // advance depths; recompute at most one notch's coefficients
        ++blockCount_;
    }

    // Replace non-finite samples with 0 at the block boundary. This module is almost entirely
    // recursive state -- 24 band-pass filters, 48 envelope followers, up to 4 notch biquads -- and a
    // single NaN/+-inf latched into ANY of them poisons it permanently (no decay path back to finite),
    // a dead channel until restart. Zero is the only guaranteed-safe replacement (clamping to a large
    // finite value still rings the filters hard). Once per block, untouched when already finite.
    static void sanitise(float* io, uint32_t frames) {
        for (uint32_t i = 0; i < frames; ++i)
            if (!std::isfinite(io[i])) io[i] = 0.f;
    }

    void stepDetector(const float* io, uint32_t frames) {
        if (fe_.armed() && !fe_.ready()) {
            fe_.feed(io, frames);
            // feed() may have (a) filled a window and found a tone -> ready,
            // (b) filled a window and given up -> !armed && !ready, or
            // (c) not yet filled the window -> still armed. Only (a) proceeds;
            // (b) falls through to the re-start path on the NEXT block.
            if (!fe_.ready()) return;
        }

        if (fe_.ready()) {
            const float f = fe_.frequencyHz();
            // Sanity: the measured tone must sit inside the band that flagged.
            const float seed = fe_.seedHz();
            const bool inBand = f > seed * 0.85f && f < seed * 1.18f;
            if (!inBand) { fe_.reset(); confBand_ = -1; confSamples_ = 0; return; }

            // Frequency stability across the confirmation window (+-0.5 %).
            if (confFreq_ > 0.f && std::fabs(f - confFreq_) > confFreq_ * 0.005f) {
                confSamples_ = 0;          // it moved: not a room mode
            }
            confFreq_ = f;
            confSamples_ += fe_.windowSamples();

            if (confSamples_ >= confSamplesNeeded_) {
                const int co = coalesceTarget(f);
                if (co >= 0) {
                    notch_[co].targetDb = maxDepthDb_;
                    notch_[co].moving   = true;
                    notch_[co].idleBlocks = 0;
                } else {
                    const int idx = allocate(frames);
                    if (idx >= 0) {
                        Notch& n = notch_[idx];
                        n = Notch{};
                        n.freq     = f;
                        n.active   = true;
                        n.curDb    = -6.f;      // depth at confirmation
                        n.targetDb = maxDepthDb_;
                        n.moving   = true;
                        n.bornBlock = blockCount_;
                        n.bq.reset();
                        // A new notch must be correct from its FIRST sample, so
                        // this recompute is immediate rather than deferred to
                        // the round-robin. It spends this block's single
                        // setPeakBW budget; stepDepths then skips its own.
                        n.bq.setPeakBW(n.freq, bwOct_, n.curDb, fs_);
                        n.pendingCoef = false;
                        coefSpent_ = true;
                    }
                }
                confSamples_ = 0;
                confFreq_    = 0.f;
            }
            // reset() clears armed_ as well as ready_; the estimator is
            // deliberately left for the emergent-band search to re-start, so
            // that a notch that has just been placed does not keep measuring
            // the band it has already dealt with.
            //
            // confBand_ is KEPT. Clearing it here would make the re-start path
            // below see `band != confBand_` on EVERY window and zero
            // confSamples_ every time, so confirmation could never accumulate
            // past a single window and no notch would ever be allocated.
            // confBand_ is the identity of the run being confirmed; only a
            // move to a DIFFERENT band, or an abandoned measurement, breaks it.
            fe_.reset();
            return;
        }

        // Idle: look for something to refine. This is also the ONLY recovery
        // path from the "gave up on a bad window" meaning of !armed().
        const int band = an_.emergentBand(threshLin_);
        if (band < 0) { confBand_ = -1; confSamples_ = 0; confFreq_ = 0.f; return; }
        if (band != confBand_) { confBand_ = band; confSamples_ = 0; confFreq_ = 0.f; }
        fe_.start(larsen::bandCentreHz(band));
        fe_.feed(io, frames);
    }

    void stepDepths(uint32_t frames) {
        // 3 dB per 50 ms -> reaches -12 dB from -6 dB in 100 ms.
        const float dbPerBlock = 3.f * ((float)frames / fs_) / 0.050f;
        // HARD maxUs BOUND (spec): at most ONE setPeakBW per block, PERIOD.
        // setPeakBW costs transcendentals and maxUs is the AD-19 gate -- it
        // measures the WORST block, not the mean, so a room ringing on four
        // modes at once must not spike.
        //
        // WORST CASE, exactly one: either stepDetector allocated (immediate
        // recompute, coefSpent_ set, and the round-robin below is skipped) or
        // it did not (the round-robin runs). Never both.
        //
        // A notch that needs new coefficients -- ramping, settling, or hit by a
        // setConfig -- sets pendingCoef and waits its turn. That is at worst
        // kLarsenNotches blocks (1.3 ms at -p16), the same tolerance the depth
        // ramp already accepts against its 50 ms / 3 dB rate. A SETTLED notch
        // KEEPS pendingCoef until it is served, so its final depth is never
        // left unapplied -- it is only ever late.
        //
        // The earlier form recomputed whenever `!n.moving`, which let every
        // settling notch escape the round-robin: the worst case was 4 settling
        // recomputes plus the allocation's, i.e. 5 in one block.
        for (auto& n : notch_) {
            if (!n.active) continue;
            if (!n.moving) {
                if (cfg_.autoReleaseSec > 0.f) {
                    ++n.idleBlocks;
                    const uint32_t lim = (uint32_t)(cfg_.autoReleaseSec * fs_ / (float)frames);
                    if (n.idleBlocks > lim) { n.targetDb = 0.f; n.moving = true; }
                }
                continue;
            }
            const float d = n.targetDb - n.curDb;
            if (std::fabs(d) <= dbPerBlock) {
                n.curDb  = n.targetDb;
                n.moving = false;
                if (n.curDb >= -0.001f) {
                    // Fully released: the slot goes back to the pool.
                    n.bq.reset(); n = Notch{};
                    continue;
                }
            } else {
                n.curDb += d > 0.f ? dbPerBlock : -dbPerBlock;
            }
            n.pendingCoef = true;
        }

        if (!coefSpent_) {
            Notch& r = notch_[(unsigned)(blockCount_ % kLarsenNotches)];
            if (r.active && r.pendingCoef) {
                r.bq.setPeakBW(r.freq, bwOct_, r.curDb, fs_);
                r.pendingCoef = false;
            }
        }
    }

    larsen::Analysis      an_;
    larsen::FreqEstimator fe_;
    Notch  notch_[kLarsenNotches];
    Config cfg_;
    float  sum_[kLarsenMaxBlock] {};   // stereo mono-sum scratch (processStereo only); unused for C/D

    float    fs_ = 48000.f;
    float    threshLin_ = 3.548f;      // 11 dB
    float    bwOct_ = 0.0361f;         // Q 40
    float    halfBwRatio_ = 0.0126f;   // 2^(bwOct/2) - 1, hoisted out of coalesceTarget
    float    maxDepthDb_ = -18.f;
    bool     coefSpent_ = false;
    int      confBand_ = -1;
    uint32_t confSamples_ = 0, confSamplesNeeded_ = 7200;   // 150 ms @ 48 kHz
    float    confFreq_ = 0.f;
    uint32_t blockCount_ = 0;
};

} // namespace nx
