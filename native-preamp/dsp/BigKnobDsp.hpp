// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// BigKnobDsp.hpp — BigKnob processing core, host-agnostic (no DPF).
// Single-instance filter with two modes:
//   Vintage HP — resonant high-shelf: leak-mix plateau + resonant 2-pole SVF,
//     plus a 3 kHz peaking-cut notch at the top step; inductor Color drive.
//   Combo LP/HP — DJM-style single-knob sweep, 2-pole, clean Q, Color as drive.
// Stereo, shared coefficients, optional Color stage.

#include "Svf.hpp"
#include "Color.hpp"
#include <cstdint>

#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#define BIGKNOB_NEON 1
#endif

namespace bigknob {

// The 10 unequally spaced cutoffs of the Altec 9069B (Hz).
constexpr int   kNumSteps = 10;
constexpr float kStepFreqs[kNumSteps] = {
    70.f, 100.f, 150.f, 250.f, 500.f, 1000.f, 2000.f, 3000.f, 5000.f, 7500.f
};

// Nearest step in the log-frequency domain. The nearest-in-log-distance test
// |log f - log f_i| < |log f - log f_{i+1}| is exactly f < sqrt(f_i*f_{i+1}),
// so we compare against precomputed geometric-mean boundaries — no libm, and
// the selected (discrete) step is identical to the log-argmin version.
inline float quantizeToStep(float freqHz) noexcept {
    // bounds[i] = sqrt(kStepFreqs[i] * kStepFreqs[i+1]); built once.
    struct Bounds {
        float b[kNumSteps - 1];
        Bounds() noexcept {
            for (int i = 0; i < kNumSteps - 1; ++i)
                b[i] = std::sqrt(kStepFreqs[i] * kStepFreqs[i + 1]);
        }
    };
    static const Bounds t;
    int i = 0;
    while (i < kNumSteps - 1 && freqHz >= t.b[i]) ++i;
    return kStepFreqs[i];
}

// reso 0..1 -> filter Q. Vintage screams (Q up to ~40 → ~+32 dB peak); Combo is
// tamer (Q up to 8 → ~+18 dB). Peak dB ≈ 20·log10(Q) at high Q.
inline float resoToQ(float reso, bool vintage) noexcept {
    // Vintage base bumped 80→160 (Q up to ~80): the leak-mix loses ~5 dB of peak
    // height to the dry mix, so the bare-SVF +32 dB target needs a higher Q here.
    return 0.5f * std::pow(vintage ? 160.0f : 16.0f, reso);
}

// Per-step Vintage data (§3.1/§3.3). floorDb = pre-cutoff plateau; notchDepthDb = the
// 3 kHz peaking-cut depth (0 = bit-exact bypass), only non-zero at the 7.5k step.
struct VintageStep { float floorDb; float notchDepthDb; };
// floorDb values are tuned so the sine-probe magnitude (measured at the test
// frequency, in the resonance's lower skirt) lands on the §3.1 targets — they
// are the effective leak, not the asymptotic DC plateau (the high-Q skirt and
// the 2-pole HP phase make the two differ by a few dB near the corner). The
// §3.1 shape (shallowest ~3 kHz, deepening at both ends) is preserved.
constexpr VintageStep kVintageStep[kNumSteps] = {
    {-8.0f, 0.f}, {-8.0f, 0.f}, {-8.0f, 0.f}, {-8.0f, 0.f}, {-8.0f, 0.f},
    {-7.0f, 0.f}, {-6.0f, 0.f}, {-4.5f, 0.f}, {-5.5f, 0.f}, {-12.0f, -12.f},
};
constexpr float kNotchFreqHz = 3000.f;
constexpr float kNotchQ      = 1.2f;

enum class FilterMode { VintageHP = 0, ComboLPHP = 1 };

struct BigKnobParams {
    FilterMode mode = FilterMode::VintageHP;
    float freqHz    = 70.0f;  // Vintage: quantized to kStepFreqs. (Combo uses `sweep`.)
    float sweep     = 0.5f;   // Combo only: 0=full LP, 0.5=neutral, 1=full HP.
    float reso      = 0.15f;  // 0..1
    float color     = 0.0f;   // 0..1, 0 = hard bypass of the Color stage
    float gainDb    = 0.0f;   // -12 .. +12
};

// Combo sweep (§5, DJM-referenced). Returns {lp, cutoffHz, active}. d = dead-zone half.
struct ComboSweep { bool lp; float cutoffHz; bool active; };
inline ComboSweep comboSweep(float s) noexcept {
    constexpr float d = 0.02f, loF = 80.f, lpHi = 10000.f, hpHi = 5000.f;
    if (s < 0.5f - d) {                              // LP: edge(10k) -> s=0 (80 Hz)
        const float t = s / (0.5f - d);              // 0..1, 1 at edge
        return { true, loF * std::pow(lpHi / loF, t), true };
    }
    if (s > 0.5f + d) {                              // HP: edge(80 Hz) -> s=1 (5k)
        const float t = (s - (0.5f + d)) / (0.5f - d);
        return { false, loF * std::pow(hpHi / loF, t), true };
    }
    return { false, loF, false };                    // dead-zone: inactive (flat)
}

class BigKnobDsp {
public:
    static constexpr uint32_t kCtrlFrames = 32;  // control slice = Bela chunk

    void init(double sampleRate) noexcept {
        sr_    = float(sampleRate);
        aFreq_ = smoothAlpha(0.005f);   // ~5 ms — audible steps, no zipper
        aSlow_ = smoothAlpha(0.020f);   // ~20 ms — reso, color, gain
        aMix_  = smoothAlpha(0.010f);   // ~10 ms — Combo dead-zone flat<->filter
        reset();
    }

    void reset() noexcept {
        for (int ch = 0; ch < 2; ++ch) {
            svf_[ch].reset(); colorSt_[ch].reset();
            notch_[ch].reset();
        }
        recomputeTargets();
        // start smoothers on their targets: no sweep at activation.
        // mix_ target is mode-dependent: Vintage off = dry, Combo gated by dead-zone.
        mix_ = (p_.mode == FilterMode::VintageHP) ? (vintageOff_ ? 0.0f : 1.0f)
                                                  : (comboActive_ ? 1.0f : 0.0f);
        fcS_    = targetFc_;
        resoS_  = p_.reso;
        colorS_ = p_.color;
        gainS_  = targetGain_;
        updateCoeffs();
        // seed the settle-skip trackers so the first tick only rebuilds on motion.
        // modeApplied_ is seeded opposite to p_.mode so the first tick rebuilds.
        fcApplied_ = fcS_; resoApplied_ = resoS_; colorApplied_ = colorS_;
        gainApplied_ = gainS_;
        modeApplied_ = (p_.mode == FilterMode::VintageHP) ? FilterMode::ComboLPHP
                                                          : FilterMode::VintageHP;
    }

    // NOT thread-safe vs process(): plain struct copy, no atomics. Call from
    // the audio thread only (DPF delivers setParameterValue() there), or
    // ensure external synchronization.
    void setParams(const BigKnobParams& p) noexcept { p_ = p; recomputeTargets(); }

    void process(const float* inL, const float* inR,
                 float* outL, float* outR, uint32_t frames) noexcept {
        uint32_t done = 0;
        while (done < frames) {
            const uint32_t n = (frames - done < kCtrlFrames) ? (frames - done)
                                                             : kCtrlFrames;
            tickControls();
            const bool useColor = colorActive();
            processSlice(inL + done, inR + done, outL + done, outR + done, n, useColor);
            done += n;
        }
    }

    bool colorActive() const noexcept {
        return colorS_ > 1e-4f || p_.color > 0.0f;
    }

private:
    float smoothAlpha(float seconds) const noexcept {
        return 1.0f - std::exp(-float(kCtrlFrames) / (seconds * sr_));
    }
    static float dbToLin(float db) noexcept { return std::pow(10.0f, db * 0.05f); }

    // Targets depend only on params, not on time — compute them on param change
    // (rare), not every control tick. Keeps quantizeToStep / pow off the hot path.
    void recomputeTargets() noexcept {
        targetGain_ = dbToLin(p_.gainDb);
        if (p_.mode == FilterMode::VintageHP) {
            // Vintage: 11-position enum from the raw norm — 0 = OFF (filter bypassed),
            // 1..kNumSteps = the stepped cutoffs, evenly spaced across the knob.
            int sel = int(p_.sweep * float(kNumSteps) + 0.5f);   // round to 0..kNumSteps
            if (sel < 0) sel = 0;
            if (sel > kNumSteps) sel = kNumSteps;
            vintageOff_ = (sel == 0);
            const int si = vintageOff_ ? 0 : (sel - 1);
            targetFc_     = kStepFreqs[si];
            leak_         = dbToLin(kVintageStep[si].floorDb);
            notchDepthDb_ = vintageOff_ ? 0.0f : kVintageStep[si].notchDepthDb;
            if (notchDepthDb_ != 0.0f) notchC_.set(kNotchFreqHz, kNotchQ, notchDepthDb_, sr_);
        } else {
            const ComboSweep cs = comboSweep(p_.sweep);
            comboLp_     = cs.lp;
            comboActive_ = cs.active;
            targetFc_    = cs.cutoffHz;
            leak_        = 1.0f;          // no plateau in Combo
            notchDepthDb_= 0.0f;          // no notch in Combo
        }
    }

    void tickControls() noexcept {
        fcS_   += aFreq_ * (targetFc_ - fcS_);
        resoS_ += aSlow_ * (p_.reso - resoS_);
        gainS_ += aSlow_ * (targetGain_ - gainS_);
        colorS_ += aSlow_ * (p_.color - colorS_);
        // Unified dry/wet gate: clickless dry<->wet crossfade for BOTH modes
        // (Vintage OFF and Combo dead-zone). NOT a coeff — kept out of the
        // settle-skip rebuild predicate below.
        const float mixTarget = (p_.mode == FilterMode::VintageHP)
                                    ? (vintageOff_ ? 0.0f : 1.0f)
                                    : (comboActive_ ? 1.0f : 0.0f);
        mix_ += aMix_ * (mixTarget - mix_);
        if (p_.color <= 0.0f && colorS_ < 1e-4f && colorS_ != 0.0f) {
            colorS_ = 0.0f;                       // snap to true bypass
            colorSt_[0].reset();                  // drop stale DC-blocker state so
            colorSt_[1].reset();                  // reactivation starts clean
        }
        // Settle-skip: the coefficients are a pure function of these inputs, so
        // when none moved this tick the rebuilt coeffs would be bit-identical —
        // skip the 2×tan + pow entirely (the common at-rest case).
        if (fcS_ != fcApplied_ || resoS_ != resoApplied_ || colorS_ != colorApplied_
            || gainS_ != gainApplied_ || p_.mode != modeApplied_) {
            updateCoeffs();
            fcApplied_ = fcS_; resoApplied_ = resoS_; colorApplied_ = colorS_;
            gainApplied_ = gainS_; modeApplied_ = p_.mode;
        }
        healStates();
    }

    void updateCoeffs() noexcept {
        const bool vintage = (p_.mode == FilterMode::VintageHP);
        float fc = fcS_;
        const float q = resoToQ(resoS_, vintage);
        const float fcMax = 0.45f * sr_;
        if (fc > fcMax) fc = fcMax;
        svfC_.set(fc, q, sr_);
        // Color drive: Vintage couples to the resonant peak (1+reso); Combo = straight.
        const float drive = vintage ? (1.0f + resoS_) : 1.0f;
        colorC_.set(colorS_, drive, sr_);
        outGain_ = gainS_;
    }

    void healStates() noexcept {
        for (int ch = 0; ch < 2; ++ch) {
            if (!(svf_[ch].finite() && colorSt_[ch].finite() &&
                  notch_[ch].finite())) {
                svf_[ch].reset(); colorSt_[ch].reset();
                notch_[ch].reset();
            }
        }
    }

    inline float tickSample(int ch, float in, bool useColor) noexcept {
        float hp, lp;
        svf_[ch].process(in, svfC_, hp, lp);
        float wet;
        if (p_.mode == FilterMode::VintageHP) {
            // Resonant high-shelf: plateau leak + resonant HP; then the 3 kHz dip.
            wet = leak_ * in + (1.0f - leak_) * hp;
            if (notchDepthDb_ != 0.0f) wet = notch_[ch].process(wet, notchC_);
        } else {                                   // Combo LP/HP
            wet = comboLp_ ? lp : hp;
        }
        if (useColor) wet = colorSt_[ch].process(wet, colorC_);
        wet *= outGain_;
        return in + mix_ * (wet - in);             // mix_ smoothed: 0 = dry bypass, 1 = wet
    }

#if BIGKNOB_NEON
    // 2-lane stereo: lanes {0=L, 1=R} share coefficients and run as independent
    // recurrences. Op order mirrors the scalar tickSample EXACTLY (plain mul/add,
    // no vfma) so the contraction behaviour matches the scalar TU and the two
    // paths agree to host float tolerance (bit-exact on Bela GCC, no -ffast-math).
    void processSlice(const float* inL, const float* inR,
                      float* outL, float* outR, uint32_t n, bool useColor) noexcept {
        // Load per-channel states into lanes 0=L, 1=R.
        float s_ic1[2] = { svf_[0].ic1, svf_[1].ic1 };
        float s_ic2[2] = { svf_[0].ic2, svf_[1].ic2 };
        float s_nz1[2] = { notch_[0].z1, notch_[1].z1 };
        float s_nz2[2] = { notch_[0].z2, notch_[1].z2 };
        float s_dcX[2] = { colorSt_[0].dcX, colorSt_[1].dcX };
        float s_dcY[2] = { colorSt_[0].dcY, colorSt_[1].dcY };
        float32x2_t ic1 = vld1_f32(s_ic1), ic2 = vld1_f32(s_ic2);
        float32x2_t nz1 = vld1_f32(s_nz1), nz2 = vld1_f32(s_nz2);
        float32x2_t dcX = vld1_f32(s_dcX), dcY = vld1_f32(s_dcY);

        // SVF coeffs (shared, scalar broadcast to both lanes).
        const float a1 = svfC_.a1, a2 = svfC_.a2, a3 = svfC_.a3, k = svfC_.k;
        const float og = outGain_;

        // mode/notch/comboLp are slice-invariant; the per-sample branches below
        // are well-predicted. (Not hoisted — a 32-sample slice doesn't justify
        // templating the loop body.)
        const bool vintage   = (p_.mode == FilterMode::VintageHP);
        const bool useNotch  = vintage && (notchDepthDb_ != 0.0f);
        const float leak     = leak_;
        const float oneMinusLeak = 1.0f - leak_;          // matches scalar (1.0f - leak_)
        const bool comboLp   = comboLp_;
        const float mix      = mix_;                      // unified dry/wet crossfade
        // notch coeffs
        const float nb0 = notchC_.b0, nb1 = notchC_.b1, nb2 = notchC_.b2;
        const float na1 = notchC_.a1, na2 = notchC_.a2;
        // color coeffs
        const float pre = colorC_.pre, bias = colorC_.bias;
        const float dcR = colorC_.dcR, post = colorC_.post;
        const float32x2_t one  = vdup_n_f32(1.0f), neg1 = vdup_n_f32(-1.0f);
        const float third = 1.0f / 3.0f;
        // colorCubic(bias) via the SAME op sequence as the per-sample cubic, so
        // the two cancel exactly at silence (matches scalar ColorState::process).
        const float32x2_t biasV = vdup_n_f32(bias);
        const float32x2_t bc    = vminnm_f32(one, vmaxnm_f32(neg1, biasV));
        const float32x2_t biasOut = vsub_f32(bc, vmul_n_f32(vmul_f32(vmul_f32(bc, bc), bc), third));

        for (uint32_t i = 0; i < n; ++i) {
            float32x2_t in = { inL[i], inR[i] };
            // --- SVF (TPT), op-for-op with SvfState::process ---
            float32x2_t v3 = vsub_f32(in, ic2);                         // in - ic2
            float32x2_t v1 = vadd_f32(vmul_n_f32(ic1, a1), vmul_n_f32(v3, a2));            // a1*ic1 + a2*v3
            float32x2_t v2 = vadd_f32(vadd_f32(ic2, vmul_n_f32(ic1, a2)), vmul_n_f32(v3, a3)); // ic2 + a2*ic1 + a3*v3
            ic1 = vsub_f32(vmul_n_f32(v1, 2.0f), ic1);                  // 2*v1 - ic1
            ic2 = vsub_f32(vmul_n_f32(v2, 2.0f), ic2);                  // 2*v2 - ic2
            float32x2_t hp = vsub_f32(vsub_f32(in, vmul_n_f32(v1, k)), v2); // in - k*v1 - v2
            float32x2_t lp = v2;

            float32x2_t wet;
            if (vintage) {
                // wet = leak*in + (1-leak)*hp
                wet = vadd_f32(vmul_n_f32(in, leak), vmul_n_f32(hp, oneMinusLeak));
                if (useNotch) {
                    // transposed DF-II, op-for-op with PeakState::process:
                    // yo = b0*x + z1; z1 = b1*x - a1*yo + z2; z2 = b2*x - a2*yo
                    float32x2_t x = wet;
                    float32x2_t yo = vadd_f32(vmul_n_f32(x, nb0), nz1);
                    nz1 = vadd_f32(vsub_f32(vmul_n_f32(x, nb1), vmul_n_f32(yo, na1)), nz2);
                    nz2 = vsub_f32(vmul_n_f32(x, nb2), vmul_n_f32(yo, na2));
                    wet = yo;
                }
            } else {                                   // Combo LP/HP
                wet = comboLp ? lp : hp;
            }

            if (useColor) {
                // shaped = colorCubic(wet*pre + bias) - colorCubic(bias)
                float32x2_t xx = vadd_f32(vmul_n_f32(wet, pre), biasV);
                float32x2_t xc = vminnm_f32(one, vmaxnm_f32(neg1, xx));
                float32x2_t cube = vmul_n_f32(vmul_f32(vmul_f32(xc, xc), xc), third);
                float32x2_t shaped = vsub_f32(vsub_f32(xc, cube), biasOut);
                // wet = shaped - dcX + dcR*dcY  (DC blocker)
                float32x2_t yc = vadd_f32(vsub_f32(shaped, dcX), vmul_n_f32(dcY, dcR));
                dcX = shaped; dcY = yc;
                wet = vmul_n_f32(yc, post);
            }
            // wet *= outGain_; then y = in + mix*(wet - in)
            wet = vmul_n_f32(wet, og);
            float32x2_t y = vadd_f32(in, vmul_n_f32(vsub_f32(wet, in), mix));
            vst1_lane_f32(&outL[i], y, 0);
            vst1_lane_f32(&outR[i], y, 1);
        }

        // Store states back.
        vst1_f32(s_ic1, ic1); vst1_f32(s_ic2, ic2);
        vst1_f32(s_nz1, nz1); vst1_f32(s_nz2, nz2);
        vst1_f32(s_dcX, dcX); vst1_f32(s_dcY, dcY);
        svf_[0].ic1 = s_ic1[0]; svf_[1].ic1 = s_ic1[1];
        svf_[0].ic2 = s_ic2[0]; svf_[1].ic2 = s_ic2[1];
        notch_[0].z1 = s_nz1[0]; notch_[1].z1 = s_nz1[1];
        notch_[0].z2 = s_nz2[0]; notch_[1].z2 = s_nz2[1];
        colorSt_[0].dcX = s_dcX[0]; colorSt_[1].dcX = s_dcX[1];
        colorSt_[0].dcY = s_dcY[0]; colorSt_[1].dcY = s_dcY[1];
    }
#else
    void processSlice(const float* inL, const float* inR,
                      float* outL, float* outR, uint32_t n, bool useColor) noexcept {
        for (uint32_t i = 0; i < n; ++i) {
            outL[i] = tickSample(0, inL[i], useColor);
            outR[i] = tickSample(1, inR[i], useColor);
        }
    }
#endif

    BigKnobParams p_;
    float sr_    = 48000.0f;
    float aFreq_ = 1.0f, aSlow_ = 1.0f, aMix_ = 1.0f;
    float fcS_ = 70.0f, resoS_ = 0.15f, colorS_ = 0.0f, gainS_ = 1.0f;
    float outGain_ = 1.0f;
    float targetFc_ = 70.0f, targetGain_ = 1.0f;
    // settle-skip trackers: last smoother values that coeffs were built from
    float fcApplied_ = 1e30f, resoApplied_ = 1e30f, colorApplied_ = 1e30f, gainApplied_ = 1e30f;
    FilterMode modeApplied_ = FilterMode::ComboLPHP;

    // Vintage: plateau leak (dry mix) and the 3 kHz peaking-cut notch.
    float leak_ = 1.0f;            // 10^(floorDb/20); 1 = no plateau
    float notchDepthDb_ = 0.0f;    // 0 = notch bypassed (bit-exact)
    PeakCoeffs notchC_;
    PeakState  notch_[2];
    // Vintage OFF (sweep=0): true pass-through (filter/Color/gain all bypassed).
    bool vintageOff_ = false;
    // Combo selection (derived from sweep).
    bool comboLp_ = false, comboActive_ = false;
    // Unified dry/wet crossfade for BOTH modes: 0 = dry bypass, 1 = full wet.
    // Used by Vintage OFF and the Combo dead-zone alike (clickless).
    float mix_ = 0.0f;

    SvfCoeffs     svfC_;
    ColorCoeffs   colorC_;
    SvfState      svf_[2];
    ColorState    colorSt_[2];
};

} // namespace bigknob
