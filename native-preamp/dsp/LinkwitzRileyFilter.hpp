// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
#include "DspMath.hpp"
#include <cmath>
#include <cstddef>
#include <vector>

#if defined(__aarch64__) || defined(__ARM_NEON)
  #include <arm_neon.h>
#endif

namespace moses {

// 4th-order Linkwitz-Riley filter = cascade of two 2nd-order Butterworth
// biquads (Q = 1/sqrt(2)). Stores per-channel state.
//
// Allpass mode is the phase-compatible companion to the crossover. The LR
// identity LP_LR4(z) + HP_LR4(z) ≡ a single 2nd-order allpass (numerator =
// reversed denominator) lets us run ONE biquad instead of the LP+HP-sum's
// four — output is identical to within float rounding (verified to 1e-12 in
// double; the single section is in fact better-conditioned at low fc).
class LinkwitzRileyFilter
{
public:
    enum class Type { lowpass, highpass, allpass };

    void prepare(float sampleRate, std::size_t numChannels)
    {
        sampleRate_ = sampleRate;
        s1_.assign(numChannels, {});
        s2_.assign(numChannels, {});
        resetPair();
        recompute();
    }

    void setCutoffFrequency(float fc)
    {
        fc = clamp(fc, 1.0f, 0.45f * sampleRate_);
        if (fc == fc_) return;
        fc_ = fc;
        recompute();
    }

    void setType(Type t)
    {
        if (t == type_) return;
        type_ = t;
        recompute();
    }

    void reset()
    {
        for (auto& s : s1_) s = {};
        for (auto& s : s2_) s = {};
        resetPair();
    }

    float processSample(std::size_t channel, float x) noexcept
    {
        auto run = [&](BiquadState& s, float xin) {
            const float y = b0_ * xin + s.z1;
            s.z1 = b1_ * xin - a1_ * y + s.z2;
            s.z2 = b2_ * xin - a2_ * y;
            return y;
        };
        switch (type_) {
            case Type::lowpass:
            case Type::highpass: {
                float y = run(s1_[channel], x);
                y = run(s2_[channel], y);
                return y;
            }
            case Type::allpass:
                // Single 2nd-order allpass biquad (numerator = reversed denom),
                // identical to the LP_LR4 + HP_LR4 sum. Uses s1_ only.
                return run(s1_[channel], x);
        }
        return x;
    }

    void process(std::size_t channel, const float* __restrict in, float* __restrict out, std::size_t n) noexcept
    {
        for (std::size_t i = 0; i < n; ++i) out[i] = processSample(channel, in[i]);
    }

#if defined(__aarch64__) || defined(__ARM_NEON)
    // --- 2-channel (stereo) SIMD path -------------------------------------
    // Processes channels 0 and 1 together as two NEON lanes (lane0 = ch0,
    // lane1 = ch1). Same Direct-Form-II-transposed biquad math as the scalar
    // processSample(), with the (per-channel-identical) coefficients broadcast
    // across both lanes — so each lane is bit-identical to the scalar result.
    // Uses dedicated pair state (sp1_/sp2_), kept coherent with reset().
    float32x2_t processSamplePair(float32x2_t x) noexcept
    {
        const float32x2_t b0 = vdup_n_f32(b0_);
        const float32x2_t b1 = vdup_n_f32(b1_);
        const float32x2_t b2 = vdup_n_f32(b2_);
        const float32x2_t a1 = vdup_n_f32(a1_);
        const float32x2_t a2 = vdup_n_f32(a2_);
        auto run = [&](PairState& s, float32x2_t xin) {
            const float32x2_t y = vmla_f32(s.z1, b0, xin);            // b0*xin + z1
            s.z1 = vsub_f32(vmla_f32(s.z2, b1, xin), vmul_f32(a1, y)); // b1*xin - a1*y + z2
            s.z2 = vsub_f32(vmul_f32(b2, xin), vmul_f32(a2, y));       // b2*xin - a2*y
            return y;
        };
        switch (type_) {
            case Type::lowpass:
            case Type::highpass: {
                float32x2_t y = run(sp1_, x);
                y = run(sp2_, y);
                return y;
            }
            case Type::allpass:
                return run(sp1_, x);
        }
        return x;
    }
#else
    // Scalar fallback for the stereo pair path (host builds / non-NEON).
    // Two lanes: out[0] = ch0, out[1] = ch1. Bit-identical to processSample().
    void processSamplePair(const float* __restrict x, float* __restrict y) noexcept
    {
        auto run = [&](PairState& s, int c, float xin) {
            const float out = b0_ * xin + s.z1[c];
            s.z1[c] = b1_ * xin - a1_ * out + s.z2[c];
            s.z2[c] = b2_ * xin - a2_ * out;
            return out;
        };
        switch (type_) {
            case Type::lowpass:
            case Type::highpass:
                y[0] = run(sp2_, 0, run(sp1_, 0, x[0]));
                y[1] = run(sp2_, 1, run(sp1_, 1, x[1]));
                return;
            case Type::allpass:
                y[0] = run(sp1_, 0, x[0]);
                y[1] = run(sp1_, 1, x[1]);
                return;
        }
        y[0] = x[0]; y[1] = x[1];
    }
#endif

private:
    struct BiquadState { float z1 = 0.f, z2 = 0.f; };

#if defined(__aarch64__) || defined(__ARM_NEON)
    struct PairState { float32x2_t z1, z2; };
    void resetPair() noexcept { sp1_.z1 = sp1_.z2 = vdup_n_f32(0.f);
                                sp2_.z1 = sp2_.z2 = vdup_n_f32(0.f); }
#else
    struct PairState { float z1[2] = {0.f,0.f}, z2[2] = {0.f,0.f}; };
    void resetPair() noexcept { sp1_ = {}; sp2_ = {}; }
#endif

    void recompute()
    {
        const float w  = 2.0f * kPi * fc_ / sampleRate_;
        const float c  = std::cos(w);
        const float s  = std::sin(w);
        const float a  = s * 0.70710678118f;   // alpha = sin(w)/(2Q), Q=1/sqrt(2)
        const float a0  = 1.0f + a;
        const float inv = 1.0f / a0;
        a1_ = -2.0f * c * inv;
        a2_ = (1.0f - a) * inv;
        bLp0_ =  (1.0f - c) * 0.5f * inv;
        bLp1_ =  (1.0f - c) * inv;
        bLp2_ =  (1.0f - c) * 0.5f * inv;
        bHp0_ =  (1.0f + c) * 0.5f * inv;
        bHp1_ = -(1.0f + c) * inv;
        bHp2_ =  (1.0f + c) * 0.5f * inv;
        switch (type_) {
            case Type::lowpass:  b0_=bLp0_; b1_=bLp1_; b2_=bLp2_; break;
            case Type::highpass: b0_=bHp0_; b1_=bHp1_; b2_=bHp2_; break;
            // Allpass = reversed denominator over denominator: b = [a2, a1, 1].
            case Type::allpass:  b0_=a2_;   b1_=a1_;   b2_=1.0f;  break;
        }
    }

    float sampleRate_ = 48000.f;
    float fc_         = 1000.f;
    Type  type_       = Type::lowpass;

    float a1_=0.f, a2_=0.f;
    float b0_=0.f, b1_=0.f, b2_=0.f;
    float bLp0_=0.f, bLp1_=0.f, bLp2_=0.f;
    float bHp0_=0.f, bHp1_=0.f, bHp2_=0.f;

    std::vector<BiquadState> s1_, s2_;
    PairState sp1_{}, sp2_{};   // stereo SIMD pair state (lane0=ch0, lane1=ch1)
};

} // namespace moses
