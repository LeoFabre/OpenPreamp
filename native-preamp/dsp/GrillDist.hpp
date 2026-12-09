// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// GrillDist.hpp — the subroar's sub-focused distortion (SUBROAR_DRIVE / EMPHASIS / DIODE /
// FOLD / LPF_FREQ). Mono: the subroar bus is summed to mono before it.
//
// REWRITTEN FROM SCRATCH on 2026-10-29 (licensing checklist, step 8). The previous file carried
// the stage math of Hamburger's GRILL (Davit-G / Aviary Audio, AGPL) "verbatim", which no
// PolyForm Shield tree can ship. This one keeps the SIX CONTROLS, their ranges and their place in
// the chain — those are the interface the ParamId enum and the web UI depend on (AD-4) — and
// nothing else: the stage order, every curve and every constant below are this project's own,
// designed from the role ("a sub-focused grit that gets dirtier with Drive, fatter with Emphasis,
// harder with Diode, stranger with Fold") and tuned by ear in tools/audition/ab_grill.cpp.
//
// Chain (per sample, all float, no allocation, no libm transcendental on the hot path). The target,
// set by ear against the previous chain (2026-10-29, Leo): "bigger and fatter", not "more distorted".
// Measured, that means: energy moving from the sub (< 90 Hz) into the low-mids (90..250 Hz, the 2nd and
// 3rd harmonics of a sub), transients KEPT (the crest factor rises with Drive, it does not collapse),
// little above 250 Hz. tools/audition/ab_grill.cpp prints those numbers.
//   1. LPF        2-pole SVF low-pass at LpFreq (50..250 Hz), Butterworth. Sub focus FIRST.
//   2. Emphasis   first-order low shelf, +0..+16 dB below ~100 Hz: x + k * LP1(x). Weight.
//   3. Drive      pre-gain g = 1 + 7 d (d = Drive/100, up to x8) and a STRONG bias that follows the
//                 note's envelope (peak follower, 4 ms / 120 ms): u = g x + 1.0 d env. The offset makes
//                 the shaper below work asymmetrically — that is where the 2nd harmonic (the octave
//                 above the sub, 110 Hz under a 55 Hz note) comes from, and it is what "fat" is.
//   4. Fold       a SINE folder, blended in by Fold: (1-f) u + f sin(w u), w = pi (1 + 3 f). Skipped at 0.
//   5. Shaper     u sqrt(1+s^2) / sqrt(1 + s^2 u^2), s = 0.25 + 3 d: the smoothest odd saturator there is
//                 (harmonics fall off as fast as any; no corner, no flat top), linear at Drive 0 and a
//                 rounded square at full Drive. It rounds, it does not clip, so the transient survives.
//   6. Diode      a rational compressor u / (1 + k |u|), normalised so |u| = 1 stays 1, blended in by
//                 Diode (k = 4 dio^2): the rounded, sticky top a diode pair gives, with no exp().
//   7. Makeup     level follows Drive like a pedal: hotter at the default, backing off at the top so
//                 full Drive is "more" and not "louder": min(1, (g / 2.6)^-0.8). Tuned 2026-10-29 against the
//                 previous chain on tools/audition's demo (level / crest / low-mid share / >250 Hz):
//                 Drive 40  new +9.0 dB 1.73 17.5 % 2.4 %   old +8.0 dB 1.86 17.8 % 2.4 %
//                 Drive 70  new +5.2 dB 2.12 27.6 % 5.6 %   old +5.6 dB 2.25 29.6 % 5.8 %
//                 Drive 100 new -0.5 dB 3.57 43.5 % 15.7 %  old +0.4 dB 3.69 51.1 % 17.3 %
//   8. DC block   first-order high-pass at 3 Hz: the bias in step 3 is a DC offset by construction,
//                 and the downstream sum must not carry it. Removing the offset is also what makes
//                 the wave's quiet side swing further than its pushed side — the crest rises with Drive.
//                 Output is unity; SUBROAR_LEVEL and the verb send are applied downstream (InputCore).
//                 THIS STAGE HAS NO CEILING OF ITS OWN: at low Drive the shaper is nearly linear
//                 (that is what "clean at Drive 0" means), so Emphasis alone can push a full-scale
//                 square well past 1.0 here, exactly as the previous chain did. The box's absolute
//                 ceiling is the master clip stage downstream, not this file.
#include <cmath>
#include "Svf.hpp"

namespace subroar {

inline constexpr float kPi        = 3.14159265358979f;
inline constexpr float kEmphHz    = 100.f;   // emphasis shelf corner
inline constexpr float kEmphMaxDb = 16.f;    // emphasis range, 0..+16 dB
inline constexpr float kDcBlockHz = 3.f;   // low enough that a full-scale square tilts by ~15 %, not 30

// sin(x) for ANY x, wrapped to [-pi, pi] then a 7th-order odd polynomial (max error ~1e-4,
// inaudible under a sub-band folder; no libm on the hot path).
inline float fastSin(float x) noexcept {
    x -= 2.f * kPi * std::floor(x * (0.5f / kPi) + 0.5f);   // wrap to [-pi, pi)
    const float x2 = x * x;
    return x * (1.f + x2 * (-1.f / 6.f + x2 * (1.f / 120.f - x2 * (1.f / 5040.f))));
}

class GrillDist {
public:
    void setSampleRate(float fs) noexcept {
        fs_ = fs > 0.f ? fs : 48000.f;
        emph_.set(kEmphHz, fs_);
        updateLp();
        envAtk_ = std::exp(-1.f / (0.004f * fs_));   // 4 ms up
        envRel_ = std::exp(-1.f / (0.120f * fs_));   // 120 ms down
        const float n = std::tan(kPi * kDcBlockHz / fs_);
        const float inv = 1.f / (n + 1.f);
        hpB0_ = inv; hpB1_ = -inv; hpA1_ = (n - 1.f) * inv;
    }

    // Drive 0..100: pre-gain, envelope bias, corner knee and makeup, all from one number.
    void setDrive(float pct) noexcept {
        const float d = clampPct(pct) * 0.01f;
        gain_   = 1.f + 7.f * d;
        bias_   = 1.0f * d;
        const float s = 0.25f + 3.f * d;
        shapeS2_   = s * s;
        shapeNorm_ = std::sqrt(1.f + s * s);
        const float m = std::pow(gain_ / 2.6f, -0.8f);   // unity up to Drive ~23, then backing off
        makeup_ = m > 1.f ? 1.f : m;
    }
    // Emphasis 0..1 → +0..+14 dB low shelf.
    void setEmphasis(float a01) noexcept { emphK_ = dbToGain(clamp01(a01) * kEmphMaxDb) - 1.f; }
    // Diode 0..100 → how much of the rational compressor is blended in, and how hard it is.
    void setDiode(float pct) noexcept {
        const float dio = clampPct(pct) * 0.01f;
        dioMix_ = dio;
        dioK_   = 4.f * dio * dio;
        dioNorm_ = 1.f + dioK_;   // (1 + k) so that |u| = 1 maps to 1
    }
    // Fold 0..100 → blend into the sine folder and its frequency.
    void setFold(float pct) noexcept {
        fold_  = clampPct(pct) * 0.01f;
        foldW_ = kPi * (1.f + 3.f * fold_);
    }
    void setLpFreq(float hz) noexcept { lpHz_ = hz < 30.f ? 30.f : (hz > 300.f ? 300.f : hz); updateLp(); }

    void reset() noexcept { emphS_.reset(); lpS_.reset(); env_ = 0.f; hpS_ = 0.f; }

    void process(const float* in, float* out, unsigned n) noexcept {
        for (unsigned i = 0; i < n; ++i) {
            // 1. sub focus
            float hpJunk, x;
            lpS_.process(in[i], lpC_, hpJunk, x);
            // 2. emphasis shelf
            x += emphK_ * emphS_.lp(x, emph_);
            // 3. drive + envelope bias
            float u = x * gain_;
            const float a = u < 0.f ? -u : u;
            env_ = a > env_ ? a + envAtk_ * (env_ - a) : a + envRel_ * (env_ - a);
            u += bias_ * env_;
            // 4. sine folder
            if (fold_ > 0.f) u = (1.f - fold_) * u + fold_ * fastSin(foldW_ * u);
            // 5. smooth shaper, hardness s from Drive: linear at s -> 0 (Drive 0 is clean), a rounded
            //    square at s large. Normalised to unit slope at the origin.
            u = u * shapeNorm_ / std::sqrt(1.f + shapeS2_ * u * u);
            // 6. diode compressor
            if (dioMix_ > 0.f) {
                const float au = u < 0.f ? -u : u;
                const float dio = u * dioNorm_ / (1.f + dioK_ * au);
                u = (1.f - dioMix_) * u + dioMix_ * dio;
            }
            // 7. makeup
            u *= makeup_;
            // 8. DC block (TDF2)
            const float y = u * hpB0_ + hpS_;
            hpS_ = u * hpB1_ - y * hpA1_;
            out[i] = y;
        }
    }

private:
    static float clamp01(float v) noexcept { return v < 0.f ? 0.f : (v > 1.f ? 1.f : v); }
    static float clampPct(float v) noexcept { return v < 0.f ? 0.f : (v > 100.f ? 100.f : v); }
    static float dbToGain(float db) noexcept { return std::pow(10.f, db / 20.f); }
    void updateLp() noexcept { lpC_.set(lpHz_, 0.707f, fs_); }

    float fs_ = 48000.f;
    float gain_ = 1.f, bias_ = 0.f, makeup_ = 1.f, shapeS2_ = 0.0625f, shapeNorm_ = 1.0308f;
    float emphK_ = 0.f;
    float dioMix_ = 0.f, dioK_ = 0.f, dioNorm_ = 1.f;
    float fold_ = 0.f, foldW_ = kPi;
    float lpHz_ = 150.f;
    float envAtk_ = 0.99f, envRel_ = 0.999f, env_ = 0.f;
    float hpB0_ = 1.f, hpB1_ = 0.f, hpA1_ = 0.f, hpS_ = 0.f;

    bigknob::OnePoleCoeffs emph_;
    bigknob::OnePoleState  emphS_;
    bigknob::SvfCoeffs     lpC_;
    bigknob::SvfState      lpS_;
};

} // namespace subroar
