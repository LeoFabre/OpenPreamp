// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// nx::LfoBell: the reverb's LFO filter (2026-11-30, Leo). A bell (peaking) filter on the reverb
// return, whose centre an LFO sweeps up and down. It sits right after Freeverb, before the
// return strip. It brings back the "reverb_autofilter" of the sushi era (a JUCE plug-in then),
// rewritten here. The sweep is in OCTAVES around the centre, not in Hz, so it sounds the same
// at 200 Hz and at 4 kHz.
//
// OFF by default. Once off and faded out, InputCore stops calling process(), so the path is
// bit-exact and costs nothing. Turning it on or off never clicks: the bell gain glides
// (kGlideMs) from 0 dB to its setting or back, and only at 0 dB does the filter leave the path.
// The gain knob glides the same way.
//
// Cost: the coefficients (one sin, one cos, one pow) are recomputed once per kChunk samples,
// not per sample. kChunk is one -p16 block on the Bela, so a 10 Hz LFO is ~3 kHz control rate,
// far above what the ear can tell from a per-sample sweep. The filter itself is one
// transposed direct-form II biquad per channel.

#include <algorithm>
#include <cmath>

namespace nx {

class LfoBell {
public:
    static constexpr unsigned kChunk = 16;
    static constexpr float kGlideMs = 20.f;

    void setSampleRate(float fs) {
        fs_ = std::max(1000.f, fs);
        glide_ = std::exp(-float(kChunk) / (kGlideMs * 0.001f * fs_));
        setRateHz(rateHz_);
    }
    void setEnabled(bool on)       { enabled_ = on; }
    void setCentreHz(float hz)     { if (std::isfinite(hz)) centreHz_ = std::clamp(hz, 20.f, 20000.f); }
    void setQ(float q)             { if (std::isfinite(q))  q_ = std::clamp(q, 0.1f, 20.f); }
    void setGainDb(float db)       { if (std::isfinite(db)) gainDb_ = std::clamp(db, -24.f, 24.f); }
    void setDepthOct(float oct)    { if (std::isfinite(oct)) depthOct_ = std::clamp(oct, 0.f, 6.f); }
    void setRateHz(float hz) {
        if (!std::isfinite(hz)) return;
        rateHz_ = std::clamp(hz, 0.f, 50.f);
        phaseInc_ = 2.f * kPi * rateHz_ * float(kChunk) / fs_;
    }

    // True while the filter is (still) in the path: on, or off but not yet glided back to 0 dB.
    bool active() const { return enabled_ || std::fabs(curDb_) > kSilentDb; }

    void reset() { z1L_ = z2L_ = z1R_ = z2R_ = 0.f; curDb_ = 0.f; phase_ = 0.f; left_ = 0; }

    // Stereo, in place allowed. Call only while active().
    void process(const float* inL, const float* inR, float* outL, float* outR, unsigned n) {
        for (unsigned i = 0; i < n; ++i) {
            if (left_ == 0) { nextChunk(); left_ = kChunk; }
            --left_;
            const float xl = inL[i], xr = inR[i];
            const float yl = b0_ * xl + z1L_;
            z1L_ = b1_ * xl - a1_ * yl + z2L_;
            z2L_ = b2_ * xl - a2_ * yl;
            const float yr = b0_ * xr + z1R_;
            z1R_ = b1_ * xr - a1_ * yr + z2R_;
            z2R_ = b2_ * xr - a2_ * yr;
            outL[i] = yl; outR[i] = yr;
        }
        // Back in the bypass: forget the state, so the next enable starts clean.
        if (!active()) reset();
    }

    float centreNowHz() const { return nowHz_; }   // for tests

private:
    static constexpr float kPi = 3.14159265358979f;
    static constexpr float kSilentDb = 0.01f;

    void nextChunk() {
        const float target = enabled_ ? gainDb_ : 0.f;
        curDb_ = target + (curDb_ - target) * glide_;
        if (!enabled_ && std::fabs(curDb_) <= kSilentDb) curDb_ = 0.f;

        const float lfo = std::sin(phase_);
        phase_ += phaseInc_;
        if (phase_ >= 2.f * kPi) phase_ -= 2.f * kPi;

        nowHz_ = std::clamp(centreHz_ * std::exp2(depthOct_ * lfo), 20.f, 0.45f * fs_);
        // RBJ peaking EQ.
        const float A = std::pow(10.f, curDb_ / 40.f);
        const float w = 2.f * kPi * nowHz_ / fs_;
        const float alpha = std::sin(w) / (2.f * q_);
        const float c = std::cos(w);
        const float a0 = 1.f + alpha / A;
        b0_ = (1.f + alpha * A) / a0;
        b1_ = -2.f * c / a0;
        b2_ = (1.f - alpha * A) / a0;
        a1_ = b1_;
        a2_ = (1.f - alpha / A) / a0;
    }

    float fs_ = 48000.f, glide_ = 0.f;
    bool enabled_ = false;
    float centreHz_ = 1000.f, q_ = 2.f, gainDb_ = 9.f, depthOct_ = 1.f, rateHz_ = 0.5f;
    float phase_ = 0.f, phaseInc_ = 0.f, curDb_ = 0.f, nowHz_ = 1000.f;
    unsigned left_ = 0;
    float b0_ = 1.f, b1_ = 0.f, b2_ = 0.f, a1_ = 0.f, a2_ = 0.f;
    float z1L_ = 0.f, z2L_ = 0.f, z1R_ = 0.f, z2R_ = 0.f;
};

} // namespace nx
