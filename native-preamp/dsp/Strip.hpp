// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
#include "BiquadMulti.hpp"
#include <cstdint>
#include <cmath>

namespace nxstrip {

// Fixed 3-band EQ frequencies, matching sushi.brickworks.eq3band defaults
// (sushi/src/plugins/brickworks/eq3band_plugin.cpp: lowshelf_freq=125,
// peak_freq=1000, highshelf_freq=4000, all Q/bandwidth params default 1.0;
// the peak "Q" is bandwidth in octaves via bw_peak_set_bandwidth).
inline constexpr float kEqLowFreq   = 125.f;
inline constexpr float kEqMidFreq   = 1000.f;
inline constexpr float kEqHighFreq  = 4000.f;
inline constexpr float kEqShelfQ    = 1.0f;
inline constexpr float kEqPeakBwOct = 1.0f;

inline constexpr float kGainSmoothSeconds = 0.010f; // ~10 ms one-pole

inline constexpr float kThird     = 0.33333334f;
inline constexpr float kDcBlockHz = 10.f;          // DC blocker corner for the saturator

// Mono channel strip: input trim -> HP -> LP -> tube sat -> 3-band EQ -> gain.
// Bypassed sections are skipped entirely; their filter state is reset on
// (re-)enable to avoid stale-state thumps.
class Strip {
public:
    void setSampleRate(float fs) {
        fs_ = fs;
        smoothCoeff_ = std::exp(-1.f / (kGainSmoothSeconds * fs));
        satDcR_ = std::exp(-2.f * 3.14159265f * kDcBlockHz / fs);
        updateHp();
        updateLp();
        updateEq();
    }

    void reset() {
        hp_.reset();
        lp_.reset();
        eqLow_.reset();
        eqMid_.reset();
        eqHigh_.reset();
        satDcX1_ = 0.f;
        satDcY1_ = 0.f;
        satDcX1R_ = 0.f;
        satDcY1R_ = 0.f;
        gain_ = gainTarget_;
        trim_ = trimTarget_;
    }

    void setHpOn(bool on) {
        if (on && !hpOn_)
            hp_.reset();
        hpOn_ = on;
    }
    void setHpFreq(float f) { hpFreq_ = f; updateHp(); }
    void setHpQ(float q)    { hpQ_ = q;    updateHp(); }

    void setLpOn(bool on) {
        if (on && !lpOn_)
            lp_.reset();
        lpOn_ = on;
    }
    void setLpFreq(float f) { lpFreq_ = f; updateLp(); }
    void setLpQ(float q)    { lpQ_ = q;    updateLp(); }

    void setEqOn(bool on) {
        if (on && !eqOn_) {
            eqLow_.reset();
            eqMid_.reset();
            eqHigh_.reset();
        }
        eqOn_ = on;
    }
    void setEqLowGain(float dB)  { eqLowDb_ = dB;  updateEq(); }
    void setEqMidGain(float dB)  { eqMidDb_ = dB;  updateEq(); }
    void setEqHighGain(float dB) { eqHighDb_ = dB; updateEq(); }

    // --- Saturation (tube/valve voicing) ---------------------------------
    // Asymmetric cubic soft-clip: drive boosts into a clamped cubic shaper, a
    // small DC bias makes the +/- halves clip unevenly (the 2nd-harmonic "tube"
    // character), and a DC blocker removes the offset the bias introduces. No
    // internal make-up: the soft-clip bounds the peak (~0.667) while RMS rises
    // toward a square wave as you drive (fatter, not just louder); the strip's
    // Gain stage downstream sets the final level. Skipped when off.
    void setSatOn(bool on) {
        if (on && !satOn_) {
            satDcX1_ = 0.f; satDcY1_ = 0.f;
            satDcX1R_ = 0.f; satDcY1R_ = 0.f;
        }
        satOn_ = on;
    }
    void setSatDrive(float d) { satDrive_ = d < 1.f ? 1.f : d; }
    void setSatWarmth(float w) { // 0..1 -> asymmetry bias (even harmonics)
        satBias_ = (w < 0.f ? 0.f : (w > 1.f ? 1.f : w)) * 0.5f;
    }

    void setGainDb(float dB) { gainTarget_ = std::pow(10.f, dB / 20.f); }

    // Set gain directly as a linear multiplier (bypasses the dB conversion).
    // Norm 0 → gainTarget_ = 0.0f  → exact mute (-inf dB), no floor.
    // norm 0.8333 via send_gain::normToLin → 1.0f (0 dB), norm 1.0 → +12 dB.
    void setGainLin(float lin) { gainTarget_ = lin < 0.f ? 0.f : lin; }

    // Input trim (pre-filter). Hard-mute snap at the parameter minimum:
    // -60 dB would still leave 10^(-60/20) = 1e-3 of the direct path, which
    // is audible on loud systems — and this is the crossfade end-stop for the
    // Roar Reverb knob, so it must be a true (exactly 0.0) mute.
    void setTrimDb(float dB) {
        trimTarget_ = dB <= kTrimMinDb + 1e-3f ? 0.f
                                               : std::pow(10.f, dB / 20.f);
    }

    static constexpr float kTrimMinDb = -60.f;

    void process(const float* in, float* out, uint32_t frames) {
        // Input trim pass (before the filters). Same one-pole smoothing and
        // converged-snap as the output gain. When converged at exactly unity
        // (the 0 dB default) the pass is skipped entirely, so the default
        // output stays bit-identical to the pre-trim pipeline at zero cost.
        const float* src = in;
        {
            float g = trim_;
            const float t = trimTarget_;
            if (std::fabs(g - t) < 1e-6f)
                g = t; // snap: with t == 0 this lands on a true hard mute
            if (g == t) {
                if (g != 1.f) {
                    for (uint32_t n = 0; n < frames; ++n)
                        out[n] = src[n] * g;
                    src = out;
                }
            } else {
                const float k = 1.f - smoothCoeff_;
                for (uint32_t n = 0; n < frames; ++n) {
                    g += k * (t - g);
                    out[n] = src[n] * g;
                }
                src = out;
            }
            trim_ = g;
        }

        // Filter pass: one chunk-level branch per section (instead of
        // per-sample flag tests); each biquad runs the whole chunk with its
        // state in registers. Arithmetic is bit-identical to the per-sample
        // chain. Safe for in == out.
        if (hpOn_) { hp_.processBlock(src, out, frames); src = out; }
        if (lpOn_) { lp_.processBlock(src, out, frames); src = out; }
        if (satOn_) { processSat(src, out, frames); src = out; }
        if (eqOn_) {
            eqLow_.processBlock(src, out, frames);
            eqMid_.processBlock(out, out, frames);
            eqHigh_.processBlock(out, out, frames);
            src = out;
        }

        // Gain pass. Snap when close enough: keeps the steady-state loop
        // denormal-free — and once converged the smoothing increment is
        // exactly +0, so it can be skipped without changing the output.
        float g = gain_;
        const float t = gainTarget_;
        if (std::fabs(g - t) < 1e-6f)
            g = t;
        if (g == t) {
            for (uint32_t n = 0; n < frames; ++n)
                out[n] = src[n] * g;
        } else {
            const float k = 1.f - smoothCoeff_;
            for (uint32_t n = 0; n < frames; ++n) {
                g += k * (t - g);
                out[n] = src[n] * g;
            }
        }
        gain_ = g;
    }

    // --- Stereo (2-channel) path --------------------------------------------
    // Processes L and R together. The EQ (and HP/LP) biquad chain runs as two
    // SIMD lanes via BiquadMulti::processBlockPair (the proven 2-lane NEON win);
    // trim/sat/gain are applied to both channels with the per-channel-identical
    // smoothing/coefficients. Numerically equivalent to two process() passes
    // (bit-identical on the scalar fallback; within FMA epsilon on the NEON
    // EQ path). Safe for inL == outL and inR == outR.
    void processPair(const float* inL, const float* inR,
                     float* outL, float* outR, uint32_t frames) {
        const float* srcL = inL;
        const float* srcR = inR;

        // Input trim (shared smoothed gain across both channels).
        {
            float g = trim_;
            const float t = trimTarget_;
            if (std::fabs(g - t) < 1e-6f)
                g = t;
            if (g == t) {
                if (g != 1.f) {
                    for (uint32_t n = 0; n < frames; ++n) {
                        outL[n] = srcL[n] * g;
                        outR[n] = srcR[n] * g;
                    }
                    srcL = outL; srcR = outR;
                }
            } else {
                const float k = 1.f - smoothCoeff_;
                for (uint32_t n = 0; n < frames; ++n) {
                    g += k * (t - g);
                    outL[n] = srcL[n] * g;
                    outR[n] = srcR[n] * g;
                }
                srcL = outL; srcR = outR;
            }
            trim_ = g;
        }

        if (hpOn_) { hp_.processBlockPair(srcL, srcR, outL, outR, frames); srcL = outL; srcR = outR; }
        if (lpOn_) { lp_.processBlockPair(srcL, srcR, outL, outR, frames); srcL = outL; srcR = outR; }
        if (satOn_) { processSatPair(srcL, srcR, outL, outR, frames); srcL = outL; srcR = outR; }
        if (eqOn_) {
            eqLow_.processBlockPair(srcL, srcR, outL, outR, frames);
            eqMid_.processBlockPair(outL, outR, outL, outR, frames);
            eqHigh_.processBlockPair(outL, outR, outL, outR, frames);
            srcL = outL; srcR = outR;
        }

        // Output gain (shared smoothed gain across both channels).
        float g = gain_;
        const float t = gainTarget_;
        if (std::fabs(g - t) < 1e-6f)
            g = t;
        if (g == t) {
            for (uint32_t n = 0; n < frames; ++n) {
                outL[n] = srcL[n] * g;
                outR[n] = srcR[n] * g;
            }
        } else {
            const float k = 1.f - smoothCoeff_;
            for (uint32_t n = 0; n < frames; ++n) {
                g += k * (t - g);
                outL[n] = srcL[n] * g;
                outR[n] = srcR[n] * g;
            }
        }
        gain_ = g;
    }

private:
    // Tube soft-clip, whole chunk. Safe for in == out (no inter-sample
    // dependency on the output; the DC blocker carries its own state).
    void processSat(const float* in, float* out, uint32_t frames) {
        const float drive = satDrive_, bias = satBias_;
        const float R = satDcR_;
        // DC the asymmetric bias bakes in, removed before the DC blocker so it
        // never has to ramp out a large offset on enable.
        const float cb = bias > 1.f ? 1.f : bias;
        const float biasShaped = cb - kThird * cb * cb * cb;
        float x1 = satDcX1_, y1 = satDcY1_;
        for (uint32_t n = 0; n < frames; ++n) {
            float a = in[n] * drive + bias;
            const float c = a < -1.f ? -1.f : (a > 1.f ? 1.f : a);
            const float s = (c - kThird * c * c * c) - biasShaped;
            const float y = s - x1 + R * y1;   // one-pole DC blocker
            x1 = s; y1 = y;
            out[n] = y;
        }
        satDcX1_ = x1; satDcY1_ = y1;
    }

    // Stereo tube soft-clip. Each lane is bit-identical to processSat(); the
    // shaper is a scalar nonlinearity so it stays per-sample, but both channels
    // are handled in one pass to match the stereo chain. Safe for in == out.
    void processSatPair(const float* inL, const float* inR,
                        float* outL, float* outR, uint32_t frames) {
        const float drive = satDrive_, bias = satBias_;
        const float R = satDcR_;
        const float cb = bias > 1.f ? 1.f : bias;
        const float biasShaped = cb - kThird * cb * cb * cb;
        float xL = satDcX1_,  yL = satDcY1_;
        float xR = satDcX1R_, yR = satDcY1R_;
        for (uint32_t n = 0; n < frames; ++n) {
            float aL = inL[n] * drive + bias;
            const float cL = aL < -1.f ? -1.f : (aL > 1.f ? 1.f : aL);
            const float sL = (cL - kThird * cL * cL * cL) - biasShaped;
            const float oL = sL - xL + R * yL;
            xL = sL; yL = oL; outL[n] = oL;

            float aR = inR[n] * drive + bias;
            const float cR = aR < -1.f ? -1.f : (aR > 1.f ? 1.f : aR);
            const float sR = (cR - kThird * cR * cR * cR) - biasShaped;
            const float oR = sR - xR + R * yR;
            xR = sR; yR = oR; outR[n] = oR;
        }
        satDcX1_ = xL; satDcY1_ = yL;
        satDcX1R_ = xR; satDcY1R_ = yR;
    }

    void updateHp() { hp_.setHighpass(hpFreq_, hpQ_, fs_); }
    void updateLp() { lp_.setLowpass(lpFreq_, lpQ_, fs_); }
    void updateEq() {
        eqLow_.setLowShelf(kEqLowFreq, kEqShelfQ, eqLowDb_, fs_);
        eqMid_.setPeakBW(kEqMidFreq, kEqPeakBwOct, eqMidDb_, fs_);
        eqHigh_.setHighShelf(kEqHighFreq, kEqShelfQ, eqHighDb_, fs_);
    }

    BiquadMulti hp_, lp_, eqLow_, eqMid_, eqHigh_;

    float fs_ = 48000.f;
    bool  hpOn_ = false, lpOn_ = false, eqOn_ = false, satOn_ = false;
    float hpFreq_ = 80.f,    hpQ_ = 0.707f;
    float lpFreq_ = 8000.f,  lpQ_ = 0.707f;
    float eqLowDb_ = 0.f, eqMidDb_ = 0.f, eqHighDb_ = 0.f;

    // Saturator state. Bias 0 + drive 1 -> the shaper is an odd cubic soft-clip;
    // raising warmth biases it asymmetric for even-harmonic (tube) coloration.
    float satDrive_ = 1.f, satBias_ = 0.f;
    float satDcR_ = 0.9987f, satDcX1_ = 0.f, satDcY1_ = 0.f;
    float satDcX1R_ = 0.f, satDcY1R_ = 0.f;   // right-channel DC blocker (stereo path)

    float gain_ = 1.f, gainTarget_ = 1.f;
    float trim_ = 1.f, trimTarget_ = 1.f;
    float smoothCoeff_ = 0.998f;
};

} // namespace nxstrip
