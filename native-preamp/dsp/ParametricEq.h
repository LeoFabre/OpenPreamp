// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// ParametricEq — the 4-band parametric EQ on the master bus (2026-11-30, Leo).
//
// Four full-range peaking bells (20 Hz..20 kHz, Q 0.3..10, -12..+12 dB), on the master bus
// after Moses: they colour the whole mix, between the Moses/FX/siren/sampler sum and the bus
// limiter. They used to be one bell inside each Moses band, its centre log-mapped inside that
// band's crossover span; on the real faceplate they are a module of their own, so they left the
// bands (MOSES_BAND*_EQ_* are deprecated: accepted, ignored).
//
// Same machinery as the 13-band MasterEq (PeakingEqBank): a band at 0 dB is out of the chain
// (bit-exact passthrough, no cost), enters warm and leaves through a 10 ms fade.
//
// Stability: the RBJ peaking form needs 0 < w0 < pi, so the centre is held below 0.46 * fs —
// a no-op at 44.1 and 48 kHz (0.46 * 44100 = 20286 Hz > 20 kHz), the rates we ship. The
// REQUESTED centre is kept, so a sample-rate change re-resolves it.
#include "MasterEq.h"
#include <algorithm>
#include <cmath>

class ParametricEq : public PeakingEqBank<4> {
public:
    static constexpr float kFreqMinHz = 20.f, kFreqMaxHz = 20000.f;
    static constexpr float kQMin = 0.3f, kQMax = 10.f;
    static constexpr float kGainMaxDb = 12.f;
    static constexpr float kNyquistShare = 0.46f;

    // Defaults: two octaves apart, Q 0.707, 0 dB — what InputCore's param defaults resolve to.
    ParametricEq() { for (int b = 0; b < kNumBands; ++b) { q_[b] = 0.70710678f; apply(b); } }

    void setSampleRate(float fs) {
        PeakingEqBank<4>::setSampleRate(fs);
        for (int b = 0; b < kNumBands; ++b) apply(b);
    }

    void setBandFreqHz(int b, float hz) {
        if (b < 0 || b >= kNumBands || !std::isfinite(hz)) return;
        reqHz_[b] = std::clamp(hz, kFreqMinHz, kFreqMaxHz);
        apply(b);
    }

    void setBandQ(int b, float q) {
        // Q = 0 would make alpha infinite and poison the biquad with NaN for good
        // (reset clears state, not coefficients): clamped, never trusted.
        if (b < 0 || b >= kNumBands || !std::isfinite(q)) return;
        q_[b] = std::clamp(q, kQMin, kQMax);
        apply(b);
    }

    void setBandGainDb(int b, float dB) {
        if (!std::isfinite(dB)) return;
        PeakingEqBank<4>::setBandGainDb(b, std::clamp(dB, -kGainMaxDb, kGainMaxDb));
    }

    // The centre the band actually runs at (after the Nyquist hold). Host tests.
    float bandHz(int b) const { return (b >= 0 && b < kNumBands) ? hz_[b] : 0.f; }

private:
    void apply(int b) {
        const float hz = std::min(reqHz_[b], kNyquistShare * fs_);
        setBandShape(b, hz, q_[b]);
    }

    float reqHz_[kNumBands] = {100.f, 400.f, 1600.f, 6400.f};
};
