// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// Larsen feedback detector — MEASUREMENT layer (story 2.2, FR-16).
// Spec: docs/superpowers/specs/2026-07-22-larsen-feedback-killer-design.md
//
// This header measures and does not decide. It owns the 24-band 1/4-octave
// analysis bank, its block-rate envelopes, the emergence test and the
// interpolated zero-crossing frequency estimator. Notch policy lives in
// LarsenKiller.hpp.
//
// NOTHING here is in the audio path: analyse() reads its input and writes no
// output. That is what makes the killer bit-transparent when idle.
#include "BiquadMulti.hpp"
#include "EnvelopeFollower.hpp"
#include <cmath>
#include <cstdint>

namespace nx { namespace larsen {

inline constexpr int   kNumBands   = 24;
inline constexpr float kBandLoHz   = 150.f;
inline constexpr float kBandQ      = 5.764f;  // 1/4 octave
inline constexpr float kFastMs     = 10.f;

// Band centres: 150 * 2^(i/4), i = 0..23  ->  150 Hz .. 8072 Hz.
// 24 bands at 1/4 octave span 5.75 octaves; starting at 125 Hz would top out
// at 6727 Hz, which is why the low bound is 150.
//
// Tabulated rather than computed: this is called from the audio thread
// (FreqEstimator::start(), once per estimator window) and std::pow has no
// place there. The values are 150 * 2^(i/4) to float precision.
inline constexpr float kBandCentreHz[kNumBands] = {
     150.000000f,  178.381067f,  212.132034f,  252.269024f,
     300.000000f,  356.762135f,  424.264069f,  504.538049f,
     600.000000f,  713.524269f,  848.528137f, 1009.076097f,
    1200.000000f, 1427.048538f, 1697.056275f, 2018.152194f,
    2400.000000f, 2854.097076f, 3394.112550f, 4036.304389f,
    4800.000000f, 5708.194152f, 6788.225099f, 8072.608778f,
};

inline float bandCentreHz(int i) {
    if (i < 0) i = 0;
    if (i >= kNumBands) i = kNumBands - 1;
    return kBandCentreHz[i];
}

class Analysis {
public:
    void setSampleRate(float fs) {
        fs_ = fs > 1000.f ? fs : 48000.f;
        for (int i = 0; i < kNumBands; ++i) {
            const float fc = bandCentreHz(i);
            // A centre at or above Nyquist/2 is disabled rather than folded.
            bandActive_[i] = fc < fs_ * 0.45f;
            if (bandActive_[i])
                bp_[i].setBandpass(fc, kBandQ, fs_);
        }
        lastFrames_ = 0;   // forces the follower coefficients to be rebuilt
        reset();
    }

    void reset() {
        for (int i = 0; i < kNumBands; ++i) {
            bp_[i].reset();
            fast_[i].reset();
        }
    }

    // Advances the bank over one block. Reads `in`, writes nothing.
    void analyse(const float* in, uint32_t frames) {
        if (frames == 0) return;
        if (frames != lastFrames_) {
            // Followers tick ONCE per block, so their effective rate is
            // fs/frames. Rebuild only when the block size actually changes.
            const float blockRate = fs_ / (float)frames;
            for (int i = 0; i < kNumBands; ++i) {
                fast_[i].prepare(blockRate);
                fast_[i].setAttackTimeMs(kFastMs);
                fast_[i].setReleaseTimeMs(kFastMs);
            }
            lastFrames_ = frames;
        }

        // SCALAR, deliberately: 24 serial BiquadMulti::process() runs. This is
        // the shape that was soaked on-device (917 000 blocks, 0 underruns,
        // maxUs 295 < 363), so the measured budget describes this loop and not
        // an idealised one. Gathering the bank into SimdF lanes (SoA, as
        // MultibandCompressor does) is an AVAILABLE FUTURE OPTIMISATION — it
        // has not been done. Do not let a comment claim otherwise.
        for (int i = 0; i < kNumBands; ++i) {
            if (!bandActive_[i]) continue;
            float pk = 0.f;
            for (uint32_t n = 0; n < frames; ++n) {
                const float y = bp_[i].process(in[n]);
                const float a = y < 0.f ? -y : y;
                if (a > pk) pk = a;
            }
            fast_[i].tick(pk);
        }
    }

    float fastEnv(int band) const { return fast_[band].level(); }
    bool  bandActive(int band) const { return bandActive_[band]; }

    // Index of the most emergent band, or -1 if none clears threshLin.
    // Emergence = fast envelope vs the MEAN of the 4 nearest neighbours,
    // EXCLUDING the band itself (the peak would poison its own statistic).
    // Compared in the linear domain: threshLin is 10^(E/20), converted once
    // by the caller on a config change, never per block.
    int emergentBand(float threshLin) const {
        int   best     = -1;
        float bestRatio = threshLin;
        for (int i = 0; i < kNumBands; ++i) {
            if (!bandActive_[i]) continue;
            float sum = 0.f;
            int   cnt = 0;
            // Offsets +-3 and +-4 ONLY. The adjacent bands are NOT background:
            // quarter-octave band-passes overlap so heavily that a pure tone
            // at band i still reads 6.5-7.4 dB down at i+-1 and ~12 dB down at
            // i+-2. Including them compares the band against its own filter
            // skirt, which caps a lone sine's emergence at ~9.5 dB -- below
            // the 11 dB default threshold, i.e. structurally unsatisfiable.
            // Measured 2026-07-22 at 252 / 1200 / 4800 Hz. At +-3/+-4 the
            // leakage is ~15.5-16 / ~18.8 dB down, giving ~17 dB of emergence.
            static const int kOffsets[4] = { -4, -3, 3, 4 };
            for (int oi = 0; oi < 4; ++oi) {
                const int d = kOffsets[oi];
                const int j = i + d;
                if (j < 0 || j >= kNumBands || !bandActive_[j]) continue;
                sum += fast_[j].level();
                ++cnt;
            }
            if (cnt == 0) continue;
            const float mean = sum / (float)cnt;
            // A silent neighbourhood is not evidence of feedback; it is
            // silence. Require a real floor before believing the ratio.
            if (mean < 1e-6f) continue;
            const float ratio = fast_[i].level() / mean;
            if (ratio > bestRatio) { bestRatio = ratio; best = i; }
        }
        return best;
    }

private:
    nxstrip::BiquadMulti     bp_[kNumBands];
    moses::EnvelopeFollower  fast_[kNumBands];
    bool     bandActive_[kNumBands] = {};
    float    fs_ = 48000.f;
    uint32_t lastFrames_ = 0;
};

// Measures the exact frequency of the dominant tone in one band, by timing
// interpolated rising zero crossings of that band's band-pass output.
//
// Precision comes from the window length in SAMPLES, not in cycles: each
// endpoint is located to ~0.1 sample, so a 30 ms window at 48 kHz gives
// ~0.007 %. Enough cycles are still needed for the measurement to mean
// anything, hence the adaptive window (8 cycles, clamped to [20, 80] ms):
// at 150 Hz, 30 ms would hold only 4.5 cycles.
class FreqEstimator {
public:
    void setSampleRate(float fs) { fs_ = fs > 1000.f ? fs : 48000.f; reset(); }

    void reset() {
        bp_.reset();
        armed_ = false; ready_ = false;
        prev_ = 0.f; idx_ = 0; count_ = 0;
        tFirst_ = 0.0; tLast_ = 0.0; freq_ = 0.f; seed_ = 0.f;
    }

    // Retune to a band centre and begin a fresh measurement.
    void start(float bandCentreHz) {
        reset();
        seed_ = bandCentreHz;
        bp_.setBandpass(bandCentreHz, kBandQ, fs_);
        // 8 cycles at the seed, clamped to [20 ms, 80 ms].
        float winS = 8.f / bandCentreHz;
        if (winS < 0.020f) winS = 0.020f;
        if (winS > 0.080f) winS = 0.080f;
        winSamples_ = (uint32_t)(winS * fs_);
        armed_ = true;
    }

    void feed(const float* in, uint32_t frames) {
        if (!armed_ || ready_) return;
        for (uint32_t n = 0; n < frames; ++n) {
            const float y = bp_.process(in[n]);
            // Rising crossing, located to sub-sample precision by linear
            // interpolation between the bracketing samples.
            if (prev_ < 0.f && y >= 0.f) {
                const float denom = y - prev_;
                const float frac  = denom > 1e-20f ? (-prev_ / denom) : 0.f;
                const double t    = (double)idx_ - 1.0 + (double)frac;
                if (count_ == 0) tFirst_ = t;
                else             tLast_  = t;
                ++count_;
            }
            prev_ = y;
            ++idx_;
            if (idx_ >= winSamples_) {
                // Need at least 3 crossings for a 2-interval span.
                if (count_ >= 3) {
                    const double period = (tLast_ - tFirst_) / (double)(count_ - 1);
                    if (period > 1e-9) {
                        freq_  = (float)((double)fs_ / period);
                        ready_ = true;
                    }
                }
                if (!ready_) { armed_ = false; }  // not a tone; caller re-starts
                return;
            }
        }
    }

    bool  ready() const       { return ready_; }
    bool  armed() const       { return armed_; }
    uint32_t windowSamples() const { return winSamples_; }
    float frequencyHz() const { return freq_; }
    float seedHz() const      { return seed_; }

private:
    nxstrip::BiquadMulti bp_;
    float    fs_ = 48000.f;
    float    prev_ = 0.f, freq_ = 0.f, seed_ = 0.f;
    uint32_t idx_ = 0, count_ = 0, winSamples_ = 1440;
    double   tFirst_ = 0.0, tLast_ = 0.0;
    bool     armed_ = false, ready_ = false;
};

}} // namespace nx::larsen
