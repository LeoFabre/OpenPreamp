// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// MasterEq — Phase 1, Task 4.
// 13-band peaking EQ extracted from the eq13-dpf plugin,
// plugin/Eq13Plugin.{hpp,cpp} (no longer in this tree — see git history).
// Band frequencies and Q match the production EQ13 plugin exactly.
// Default: all bands 0 dB → unity passthrough (flat).
//
// NEUTRAL BANDS ARE SKIPPED (2026-11-16). A 0 dB peaking biquad is an identity only
// on paper: in float b0 != 1 by an ulp and the poles of the low bands sit at radius
// ~0.999 (31-80 Hz, Q = 2), so the "identity" amplifies its own rounding noise to
// ~1e-3 of a low sine — and the flat EQ ran all 26 biquads for that. A band within
// kNeutralDb of 0 dB (the same deadband as Moses' per-band bells) is now out of the
// chain: a flat EQ is a bit-exact passthrough, and a chain whose bands never cross
// the deadband is bit-identical to the old always-on code (each filter still sees
// the same input sequence; the loop is band-outer now, decided once per block).
// Transitions, chosen by measurement (tools/regression/native_master_eq_skip_test):
//   - ENTRY (neutral -> active): warm start. While out, the band tracks the last two
//     samples at its input; on entry its DF1 history is loaded as an identity would
//     have it (primeIdentity), so it behaves like a filter that ran at 0 dB all
//     along and just got new coefficients. A zero-state entry left a 0.098
//     error vs an always-on band (+12 dB, music-like); the warm start, < 2e-3 (the
//     reference's own neutral-band noise). Its step is the reference's: no fade needed.
//   - EXIT (active -> neutral): a 10 ms linear fade from the band (already on its
//     new ~0 dB coefficients, ringing down) to its input, then out. An instant skip
//     jumped 0.59 on a -6 dBFS 40 Hz sine leaving +12 dB at 31 Hz (program step
//     0.0057); the fade keeps the step at the program's own. Same idiom as the
//     MOSES_BYPASS crossfade in InputCore.
#include "Eq13Biquad.hpp"   // eq13::BiquadPeakEQ
#include <cmath>
#include <cstdint>

// PeakingEqBank<N> — N peaking bands in series with the skip / warm-entry / fade-out
// machinery above. Each band's centre and Q are settable: MasterEq fixes them once (the
// EQ13 grid), ParametricEq (ParametricEq.h, 2026-11-30) drives them from knobs. Moving
// a band's centre or Q only rewrites its coefficients, exactly like a gain move.
template <int N>
class PeakingEqBank {
public:
    static constexpr int kNumBands = N;
    // Deadband, as Moses' old per-band bells had it: the param laws give EXACTLY 0 dB at
    // norm 0.5 (the default), but a dragged knob lands on arbitrary floats around it;
    // +/-0.01 dB (+/-0.0115 % gain) is inaudible.
    static constexpr float kNeutralDb = 0.01f;
    static constexpr float kFadeSeconds = 0.010f;

    void setSampleRate(float fs) {
        fs_ = fs;
        fadeStep_ = 1.f / std::fmax(1.f, std::round(kFadeSeconds * fs));
        updateAll();
    }

    void setBandGainDb(int b, float dB) {
        if (b < 0 || b >= kNumBands) return;
        gainDb_[b] = dB;
        updateBand(b);
        const bool active = std::fabs(dB) > kNeutralDb;   // NaN -> neutral
        if (active) {
            if (!inChain_[b]) {
                // Warm entry from the input history recorded while the band was out.
                for (int c = 0; c < 2; ++c) bands_[c][b].primeIdentity(hist_[c][b][0], hist_[c][b][1]);
                inChain_[b] = true;
                fade_[b] = 0.f;
            }
            fadeTgt_[b] = 0.f;                // (re)enter, or reverse a fade-out
        } else if (inChain_[b]) {
            fadeTgt_[b] = 1.f;                // fade out, then leave the chain
        }
    }

    // Centre (Hz) and Q of band b. Cold path; the caller keeps both in range.
    void setBandShape(int b, float hz, float q) {
        if (b < 0 || b >= kNumBands) return;
        hz_[b] = hz;
        q_[b]  = q;
        updateBand(b);
    }

    // True when the band currently runs (active, or fading out). Host tests.
    bool bandInChain(int b) const { return b >= 0 && b < kNumBands && inChain_[b]; }

    void process(float* L, float* R, uint32_t n) {
        if (n == 0) return;
        float* io[2] = { L, R };
        for (int b = 0; b < kNumBands; ++b) {
            if (!inChain_[b]) {               // skipped: identity, bit-exact
                for (int c = 0; c < 2; ++c) recordHist(c, b, io[c], n);
                continue;
            }
            const float tgt = fadeTgt_[b];
            if (fade_[b] == tgt) {            // settled in the chain (tgt is 0 here)
                for (int c = 0; c < 2; ++c) {
                    auto& f = bands_[c][b];
                    float* x = io[c];
                    for (uint32_t i = 0; i < n; ++i) x[i] = f.process(x[i]);
                }
                continue;
            }
            // Fading: k = dry share, walked per sample, same position for L and R.
            float k = 0.f;
            for (int c = 0; c < 2; ++c) {
                auto& f = bands_[c][b];
                float* x = io[c];
                k = fade_[b];
                for (uint32_t i = 0; i < n; ++i) {
                    if (k < tgt)      { k += fadeStep_; if (k >= 1.f - 0.5f * fadeStep_) k = 1.f; }
                    else if (k > tgt) { k -= fadeStep_; if (k <= 0.5f * fadeStep_)       k = 0.f; }
                    const float in = x[i];
                    x[i] = (1.f - k) * f.process(in) + k * in;
                }
            }
            fade_[b] = k;
            if (k == 1.f) {                   // faded out: leave the chain
                inChain_[b] = false;
                // Its input history for a later warm entry: the filter's own x1/x2
                // are exactly the last two samples it was fed.
                for (int c = 0; c < 2; ++c) bands_[c][b].lastInputs(hist_[c][b][0], hist_[c][b][1]);
            }
        }
    }

protected:   // ParametricEq reads fs_ and keeps q_ / hz_ (via setBandShape)
    void updateBand(int b) {
        bands_[0][b].setCoeffs(hz_[b], q_[b], gainDb_[b], fs_);
        bands_[1][b].setCoeffs(hz_[b], q_[b], gainDb_[b], fs_);
    }

    void updateAll() {
        for (int b = 0; b < kNumBands; ++b) updateBand(b);
    }

    // Last two samples at a skipped band's input (x[n-1], x[n-2]): per block, not
    // per sample. A skipped band passes its input through, so this buffer IS it.
    void recordHist(int c, int b, const float* x, uint32_t n) {
        float* h = hist_[c][b];
        if (n >= 2) { h[0] = x[n - 1]; h[1] = x[n - 2]; }
        else        { h[1] = h[0];     h[0] = x[0]; }
    }

    float fs_ = 48000.f;
    float fadeStep_ = 1.f / 480.f;
    float gainDb_[kNumBands] = {0};
    float hz_[kNumBands] = {};                // set by the derived class's constructor
    float q_[kNumBands]  = {};
    bool  inChain_[kNumBands] = {};           // all neutral at construction
    float fade_[kNumBands]    = {};           // 0 = band, 1 = its input (dry)
    float fadeTgt_[kNumBands] = {};
    float hist_[2][kNumBands][2] = {};
    eq13::BiquadPeakEQ bands_[2][kNumBands];
};

class MasterEq : public PeakingEqBank<13> {
public:
    // Frequencies and Q from Eq13Plugin.hpp (kBandFreqs[], kQ = 2.0f).
    static constexpr float kBandFreqs[kNumBands] = {
        31.f, 40.f, 50.f, 63.f, 80.f, 125.f, 250.f,
        500.f, 1000.f, 2000.f, 4000.f, 8000.f, 16000.f
    };
    static constexpr float kQ = 2.0f;

    MasterEq() { for (int b = 0; b < kNumBands; ++b) setBandShape(b, kBandFreqs[b], kQ); }
};
