// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
#include <cmath>
#include <cstdint>

#if defined(__aarch64__) || defined(__ARM_NEON)
  #include <arm_neon.h>
#endif

namespace nxstrip {

// RBJ cookbook biquad with HP / LP / low-shelf / peak / high-shelf setters.
// Same TDF1 structure and style as eq13's BiquadPeakEQ.
class BiquadMulti {
public:
    void reset() {
        x1 = x2 = y1 = y2 = 0.f;
        resetPair();
    }

    void setHighpass(float fc, float Q, float fs) {
        float w0, sinw, cosw;
        omega(fc, fs, w0, sinw, cosw);
        const float alpha = sinw / (2.f * Q);

        const float b0 =  (1.f + cosw) * 0.5f;
        const float b1 = -(1.f + cosw);
        const float b2 =  (1.f + cosw) * 0.5f;
        const float a0 =   1.f + alpha;
        const float a1 =  -2.f * cosw;
        const float a2 =   1.f - alpha;
        store(b0, b1, b2, a0, a1, a2);
    }

    // RBJ constant-peak-gain band-pass: 0 dB at fc, zeros at DC and Nyquist.
    // Added for the Larsen analysis bank (story 2.2); Q 5.764 == 1/4 octave.
    void setBandpass(float fc, float Q, float fs) {
        float w0, sinw, cosw;
        omega(fc, fs, w0, sinw, cosw);
        const float alpha = sinw / (2.f * Q);

        const float b0 =  alpha;
        const float b1 =  0.f;
        const float b2 = -alpha;
        const float a0 =  1.f + alpha;
        const float a1 = -2.f * cosw;
        const float a2 =  1.f - alpha;
        store(b0, b1, b2, a0, a1, a2);
    }

    void setLowpass(float fc, float Q, float fs) {
        float w0, sinw, cosw;
        omega(fc, fs, w0, sinw, cosw);
        const float alpha = sinw / (2.f * Q);

        const float b0 = (1.f - cosw) * 0.5f;
        const float b1 =  1.f - cosw;
        const float b2 = (1.f - cosw) * 0.5f;
        const float a0 =  1.f + alpha;
        const float a1 = -2.f * cosw;
        const float a2 =  1.f - alpha;
        store(b0, b1, b2, a0, a1, a2);
    }

    void setLowShelf(float fc, float Q, float gainDb, float fs) {
        float w0, sinw, cosw;
        omega(fc, fs, w0, sinw, cosw);
        const float A     = std::pow(10.f, gainDb / 40.f);
        const float alpha = sinw / (2.f * Q);
        const float sqA2a = 2.f * std::sqrt(A) * alpha;

        const float b0 =       A * ((A + 1.f) - (A - 1.f) * cosw + sqA2a);
        const float b1 = 2.f * A * ((A - 1.f) - (A + 1.f) * cosw);
        const float b2 =       A * ((A + 1.f) - (A - 1.f) * cosw - sqA2a);
        const float a0 =            (A + 1.f) + (A - 1.f) * cosw + sqA2a;
        const float a1 =     -2.f * ((A - 1.f) + (A + 1.f) * cosw);
        const float a2 =            (A + 1.f) + (A - 1.f) * cosw - sqA2a;
        store(b0, b1, b2, a0, a1, a2);
    }

    void setHighShelf(float fc, float Q, float gainDb, float fs) {
        float w0, sinw, cosw;
        omega(fc, fs, w0, sinw, cosw);
        const float A     = std::pow(10.f, gainDb / 40.f);
        const float alpha = sinw / (2.f * Q);
        const float sqA2a = 2.f * std::sqrt(A) * alpha;

        const float b0 =        A * ((A + 1.f) + (A - 1.f) * cosw + sqA2a);
        const float b1 = -2.f * A * ((A - 1.f) + (A + 1.f) * cosw);
        const float b2 =        A * ((A + 1.f) + (A - 1.f) * cosw - sqA2a);
        const float a0 =             (A + 1.f) - (A - 1.f) * cosw + sqA2a;
        const float a1 =       2.f * ((A - 1.f) - (A + 1.f) * cosw);
        const float a2 =             (A + 1.f) - (A - 1.f) * cosw - sqA2a;
        store(b0, b1, b2, a0, a1, a2);
    }

    // Peak EQ with bandwidth in octaves (matches brickworks bw_peak_set_bandwidth
    // convention used by sushi.brickworks.eq3band).
    void setPeakBW(float fc, float bwOctaves, float gainDb, float fs) {
        float w0, sinw, cosw;
        omega(fc, fs, w0, sinw, cosw);
        const float A     = std::pow(10.f, gainDb / 40.f);
        const float alpha = sinw * std::sinh(0.34657359f /* ln(2)/2 */
                                             * bwOctaves * w0 / sinw);

        const float b0 =  1.f + alpha * A;
        const float b1 = -2.f * cosw;
        const float b2 =  1.f - alpha * A;
        const float a0 =  1.f + alpha / A;
        const float a1 = -2.f * cosw;
        const float a2 =  1.f - alpha / A;
        store(b0, b1, b2, a0, a1, a2);
    }

    float process(float x) {
        const double y = (double)b0 * x + (double)b1 * x1 + (double)b2 * x2
                         - (double)a1 * y1 - (double)a2 * y2;
        x2 = x1; x1 = (double)x;
        y2 = y1; y1 = y;
        return (float)y;
    }

    // Block variant: identical arithmetic to process(), with the state held in
    // locals so the compiler keeps it in registers across the loop. Safe for
    // in == out (each out[n] is written after in[n] is read).
    void processBlock(const float* in, float* out, uint32_t frames) {
        double lx1 = x1, lx2 = x2, ly1 = y1, ly2 = y2;
        const double db0 = b0, db1 = b1, db2 = b2, da1 = a1, da2 = a2;
        for (uint32_t n = 0; n < frames; ++n) {
            const double x = in[n];
            const double y = db0 * x + db1 * lx1 + db2 * lx2 - da1 * ly1 - da2 * ly2;
            lx2 = lx1; lx1 = x;
            ly2 = ly1; ly1 = y;
            out[n] = (float)y;
        }
        x1 = lx1; x2 = lx2; y1 = ly1; y2 = ly2;
    }

    // --- 2-channel (stereo) SIMD path ----------------------------------------
    // Processes channels 0/1 (lane0 = L, lane1 = R) through the SAME TDF1 biquad
    // math as processBlock(), in DOUBLE precision to match the mono scalar path
    // (float pair state reintroduced the low-cutoff quantization grain double was
    // chosen to kill). NEON path is fused double FMA (>= the mono path's accuracy);
    // the scalar fallback is bit-identical to two scalar processBlock() passes.
    // Uses dedicated double pair state (px1_/px2_/py1_/py2_), kept coherent by reset().
    // Safe for inL == outL and inR == outR (each output written after its input read).
#if defined(__aarch64__) || defined(__ARM_NEON)
    void processBlockPair(const float* __restrict inL, const float* __restrict inR,
                          float* __restrict outL, float* __restrict outR,
                          uint32_t frames) {
        const float64x2_t vb0 = vdupq_n_f64((double)b0);
        const float64x2_t vb1 = vdupq_n_f64((double)b1);
        const float64x2_t vb2 = vdupq_n_f64((double)b2);
        const float64x2_t va1 = vdupq_n_f64((double)a1);
        const float64x2_t va2 = vdupq_n_f64((double)a2);
        float64x2_t lx1 = vld1q_f64(px1_), lx2 = vld1q_f64(px2_);
        float64x2_t ly1 = vld1q_f64(py1_), ly2 = vld1q_f64(py2_);
        for (uint32_t n = 0; n < frames; ++n) {
            const float64x2_t x = { (double)inL[n], (double)inR[n] };
            // y = b0*x + b1*x1 + b2*x2 - a1*y1 - a2*y2  (fused double)
            float64x2_t y = vmulq_f64(vb0, x);
            y = vfmaq_f64(y, vb1, lx1);
            y = vfmaq_f64(y, vb2, lx2);
            y = vfmsq_f64(y, va1, ly1);
            y = vfmsq_f64(y, va2, ly2);
            lx2 = lx1; lx1 = x;
            ly2 = ly1; ly1 = y;
            outL[n] = (float)vgetq_lane_f64(y, 0);
            outR[n] = (float)vgetq_lane_f64(y, 1);
        }
        vst1q_f64(px1_, lx1); vst1q_f64(px2_, lx2);
        vst1q_f64(py1_, ly1); vst1q_f64(py2_, ly2);
    }
#else
    // Scalar fallback (host builds / non-NEON): two lanes in DOUBLE, bit-identical
    // to two scalar processBlock() passes.
    void processBlockPair(const float* inL, const float* inR,
                          float* outL, float* outR, uint32_t frames) {
        double lx1[2] = { px1_[0], px1_[1] }, lx2[2] = { px2_[0], px2_[1] };
        double ly1[2] = { py1_[0], py1_[1] }, ly2[2] = { py2_[0], py2_[1] };
        const double db0 = b0, db1 = b1, db2 = b2, da1 = a1, da2 = a2;
        for (uint32_t n = 0; n < frames; ++n) {
            const double xL = inL[n], xR = inR[n];
            const double yL = db0 * xL + db1 * lx1[0] + db2 * lx2[0] - da1 * ly1[0] - da2 * ly2[0];
            const double yR = db0 * xR + db1 * lx1[1] + db2 * lx2[1] - da1 * ly1[1] - da2 * ly2[1];
            lx2[0] = lx1[0]; lx1[0] = xL; ly2[0] = ly1[0]; ly1[0] = yL;
            lx2[1] = lx1[1]; lx1[1] = xR; ly2[1] = ly1[1]; ly1[1] = yR;
            outL[n] = (float)yL; outR[n] = (float)yR;
        }
        px1_[0] = lx1[0]; px1_[1] = lx1[1]; px2_[0] = lx2[0]; px2_[1] = lx2[1];
        py1_[0] = ly1[0]; py1_[1] = ly1[1]; py2_[0] = ly2[0]; py2_[1] = ly2[1];
    }
#endif

private:
    static void omega(float fc, float fs, float& w0, float& sinw, float& cosw) {
        w0   = 2.f * 3.14159265358979f * fc / fs;
        sinw = std::sin(w0);
        cosw = std::cos(w0);
    }

    void store(float b0_, float b1_, float b2_, float a0_, float a1_, float a2_) {
        const float inv = 1.f / a0_;
        b0 = b0_ * inv;
        b1 = b1_ * inv;
        b2 = b2_ * inv;
        a1 = a1_ * inv;
        a2 = a2_ * inv;
    }

    float b0 = 1.f, b1 = 0.f, b2 = 0.f;
    float a1 = 0.f, a2 = 0.f;
    // Scalar-path state in DOUBLE precision: Direct-Form-1 with float state has a
    // rising quantization-noise floor at low cutoff (near-unit-circle poles,
    // a1≈-2/a2≈1 → catastrophic cancellation) — audible as grain on quiet reverb/
    // delay feedback tails when the send HP is set low. Double state + double
    // accumulation kills it. (The pair path below now uses matching DOUBLE state.)
    double x1 = 0.0, x2 = 0.0, y1 = 0.0, y2 = 0.0;

    // Dedicated DOUBLE-precision state for the 2-lane stereo (pair) path — matches
    // the mono scalar state above (float pair state reintroduced the low-cutoff
    // quantization grain). lane0 = L, lane1 = R. Portable double[2]; the NEON path
    // loads/stores it via vld1q_f64 / vst1q_f64.
    double px1_[2]{}, px2_[2]{}, py1_[2]{}, py2_[2]{};
    void resetPair() { px1_[0]=px1_[1]=px2_[0]=px2_[1]=0.0;
                       py1_[0]=py1_[1]=py2_[0]=py2_[1]=0.0; }
};

} // namespace nxstrip
