// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// MasterLimiter — final master safety stage for the native engine.
//
// Two zero-latency stages, in order:
//   1. Feed-forward peak limiter (NO look-ahead): a linked-stereo peak detector
//      drives an EnvelopeFollower; gain = thr/env when env exceeds threshold.
//      Controls the *sustained* level (bass/reverb build-ups) musically. Its
//      finite attack deliberately lets the very first transient sample through —
//      that is what stage 2 is for.
//   2. Detail-preserving clip (absolute ceiling): transparent below the knee
//      (pure pass-through, no coloration), then a HARD-knee polynomial corner up
//      to the ceiling, applied sample-wise and stateless. This is the real
//      brickwall — it catches whatever the limiter's attack missed and guarantees
//      |out| <= ceiling.
//
// ── Why the curve is what it is (story 2.1, resolves PRD Open Question #3) ────
//
// The stage used to be  knee + (ceil-knee)*tanh((|x|-knee)/(ceil-knee)).  That
// starts bending AT the knee and only asymptotes to the ceiling, so EVERYTHING in
// the knee..ceiling window is compressed — including the body of a transient that
// merely pokes over the knee. The transient loses its shape long before it ever
// reaches the ceiling. That is the "mush" FR-15 is about.
//
// Detail-preserving therefore means a HARDER curve, not a softer one: a hard clip
// leaves the waveform exactly intact below the ceiling and truncates only the tip,
// which preserves transient shape maximally.
//
// The shaper F, odd, defined on a = |x| with k = knee_, c = ceil_, W = (6/5)(c-k):
//
//     a <= k      :  F = a                                  identity, bit-exact
//     k < a < k+W :  F = k + W*(t - t^6/6),   t = (a-k)/W    slope 1-t^5
//     a >= k+W    :  F = c                                   flat at the ceiling
//
// The slope law 1-t^5 is the point: it holds near unity well into the window and
// only then breaks to zero, where tanh starts bending immediately. W = (6/5)(c-k)
// is not free — it is forced by requiring F to reach exactly c with slope exactly
// 0, which is what makes the joins C1-continuous (a slope discontinuity here is a
// click). F is odd, so no DC is introduced.
//
// The exponent 5 was measured, not guessed — and RE-measured 2026-07-21 after the
// ADAA wrapper was removed, because both halves of the original argument had been
// measured through ADAA. Sweeping the slope law 1-t^n on the shipped sample-wise
// curve, AC1 onset-shape margin over tanh at the design regime (+1.2 dBFS):
//
//     n=3  +7.61 dB    n=5  +11.58 dB    n=7  +13.86 dB    n=10  +15.62 dB
//
// and alias energy, exact-bin sine at +4 dB drive, relative to n=5 (worst of three
// fundamentals, f0 = 1094 Hz; a bare hard clip is the asymptote at +5.42 dB):
//
//     n=3  -5.26 dB    n=5    0.00 dB    n=7   +2.07 dB    n=10   +3.45 dB
//
// So the honest statement is NOT "the margin saturates at n=5..7" — that was the
// pre-removal claim and it is false in the design regime, where the margin keeps
// climbing past n=25. What is true is that the ALIAS axis asymptotes toward a bare
// hard clip quickly while the margin axis does not: n=5 sits at a conservative point
// on a continuum, not at a knee. n=7 would be defensible on the numbers. It stays at
// 5 because moving it is a voicing change and voicing is settled by ear on real
// program material, not by these two columns.
//
// Side effect worth having: at +1.2 dBFS drive the stage delivers 0.995 where tanh
// delivered 0.941 — 0.53 dB of headroom that used to be thrown away.
//
// For reference, tanh aliases 13.55 dB LESS than n=5 at that fundamental. That is
// the real, accepted price of the harder curve, and it is why a still harder one is
// not obviously free.
//
// ── Why there is NO anti-aliasing here (corrected 2026-07-21) ─────────────────
//
// This stage originally shipped wrapped in first-order antiderivative anti-aliasing
// (ADAA-1), gated to the shaped region so the sub-knee path stayed bit-exact. That
// was measured and REMOVED, because the gate defeated the ADAA and then some:
//
//   ADAA-1 outputs the shaped signal at a half-sample group delay. The gated linear
//   path does not. So every knee crossing stepped between a delayed and an undelayed
//   output — two discontinuities per cycle, splattering the spectrum.
//
// Measured (tools/audition/alias_probe.cpp, same curve, ADAA on vs off, four
// fundamentals at +4 dB drive): the gated ADAA carried +12 to +16 dB MORE alias
// energy than the plain sample-wise curve. It was worse than no anti-aliasing at
// all. Ungating it does suppress aliasing properly (-7 to -11 dB), but the ADAA
// quotient over the linear region is (x[n]+x[n-1])/2 — a 2-point average, i.e. a
// lowpass on EVERYTHING, measured -0.31 dB at 6 kHz and -0.88 dB at 9.5 kHz even
// when nothing is clipping. That trades this stage's transparency away.
//
// So the sample-wise curve is not a compromise, it is the best of the three: least
// aliasing of any option that keeps transparency, cheapest, and stateless. Real
// anti-aliasing here needs oversampling, which the -p16 / 363 us budget cannot
// afford (4x on five instances x two channels). The clipper aliases; that is an
// accepted, documented property, not an oversight.
//
// If anyone re-adds ADAA: it is only correct if the linear region is delayed to
// match, and that must be MEASURED with alias_probe, not reasoned about. This
// exact mistake shipped once already, defended by a confident comment.
//
// The trade, stated openly because it is real: a harder curve preserves shape
// BELOW the ceiling and necessarily truncates harder ABOVE it. Measured on the
// shipped curve, the new shaper wins big at +1.2 dBFS drive (+11.58 dB), still wins
// at +2.3 dB (+5.11 dB), and still wins — barely — once the input is slammed 4 dB
// past full scale (+0.69 dB), where both curves are flat and the transient is gone
// either way. That regime is the limiter's job (stage 1), not the clip's. The
// regression test pins all three.
//
// (Those three figures were +6.04 / +2.90 / -0.20 dB while the ADAA wrapper was in
// place — the third was a LOSS. ADAA had been smearing the very onsets this stage
// exists to preserve. If you find the old numbers quoted anywhere, that artefact
// predates the 2026-07-21 removal.)
//
// Both stages default ON and are individually toggleable (webapp navbar). With
// both off this is a bit-exact pass-through. RT-safe: no alloc/lock/syscall;
// denormals are handled by the engine's FPCR.FZ (armed in render()).
//
// NOTE: five instances share this class (master bus, master out, booth out, fxA
// send, fxB send). Changing the curve here changes all five, deliberately — they
// are presented to the operator as one device and there is no per-instance shaper
// selector.
#include "EnvelopeFollower.hpp"
#include <cmath>

namespace nx {

class MasterLimiter
{
public:
    // ── Curve constants, exposed so off-class replicas track the SHIPPED curve ────
    // The A/B and alias tools (alias_probe, ab_clipper, bench_master_limiter, the
    // detail-clipper / master-limiter regression tests) reproduce F outside this
    // class. They used to re-declare 0.7079458f and 6/5 by hand, so changing the
    // default here would silently desync their "same curve" control without failing
    // anything — the property the whole alias measurement rests on. Bind them to
    // these instead. (Deferred item, story-2.1 code review.)
    static constexpr float kDefaultThresholdLin = 0.8912509f; // -1 dBFS  10^(-1/20)
    static constexpr float kDefaultKneeLin      = 0.7079458f; // -3 dBFS  10^(-3/20)
    static constexpr float kDefaultCeilingLin   = 1.0f;       //  0 dBFS
    // Corner width as a multiple of (ceil-knee). Forced, not tunable (see softClip);
    // public so an off-class replica of F uses the exact same width.
    static constexpr float kCornerW = 6.f / 5.f;

    void prepare(float sampleRate) noexcept
    {
        env_.prepare(sampleRate);
        env_.setAttackTimeMs(1.0f);    // fast enough to ride peaks, slow enough to be clean
        env_.setReleaseTimeMs(80.0f);
        reset();
    }

    void reset() noexcept
    {
        env_.reset();
        grDb_ = 0.f; peakL_ = peakR_ = 0.f; clipAct_ = 0.f;
    }

    void setLimiterEnabled(bool on) noexcept { limOn_  = on; }
    void setClipEnabled(bool on)    noexcept { clipOn_ = on; }
    bool limiterEnabled() const noexcept { return limOn_; }
    bool clipEnabled()    const noexcept { return clipOn_; }

    // Non-finite guarded: a NaN/inf reaching knee_/ceil_ voids the absolute-ceiling
    // contract PERMANENTLY (fmin(y, NaN) returns NaN for every subsequent sample, and
    // no later valid value repairs it), so a bad value is dropped rather than stored.
    // Today the setters are fed only by the 0..1 conversion in Params.h, but AD-9's
    // MIDI producer will write them directly. (Deferred item, story-2.1 code review.)
    void setThresholdLin(float lin) noexcept { if (std::isfinite(lin)) thr_  = lin; }
    void setKneeLin(float lin)      noexcept { if (std::isfinite(lin)) knee_ = lin; }
    void setCeilingLin(float lin)   noexcept { if (std::isfinite(lin)) ceil_ = lin; }
    void setAttackMs(float ms)      noexcept { env_.setAttackTimeMs(ms);  }
    void setReleaseMs(float ms)     noexcept { env_.setReleaseTimeMs(ms); }

    // Current curve points, so a replica reads the live values instead of guessing.
    float thresholdLin() const noexcept { return thr_; }
    float kneeLin()      const noexcept { return knee_; }
    float ceilingLin()   const noexcept { return ceil_; }

    // Process a stereo block in place.
    void process(float* L, float* R, unsigned n) noexcept
    {
        float pL = 0.f, pR = 0.f, minG = 1.f, maxClip = 0.f;
        for (unsigned i = 0; i < n; ++i)
        {
            float l = L[i], r = R[i];

            // ── Stage 1: feed-forward limiter (linked stereo) ────────────
            if (limOn_)
            {
                const float det = std::fmax(std::fabs(l), std::fabs(r));
                const float env = env_.tick(det);
                if (env > thr_)
                {
                    const float g = thr_ / env;     // env > thr_ > 0
                    l *= g; r *= g;
                    if (g < minG) minG = g;
                }
            }

            // ── Stage 2: detail-preserving clip ceiling ──────────────────
            if (clipOn_)
            {
                const float cl = softClip(l), cr = softClip(r);
                const float al = std::fabs(l), ar = std::fabs(r);
                if (al > 1e-6f) maxClip = std::fmax(maxClip, (al - std::fabs(cl)) / al);
                if (ar > 1e-6f) maxClip = std::fmax(maxClip, (ar - std::fabs(cr)) / ar);
                l = cl; r = cr;
            }

            L[i] = l; R[i] = r;
            pL = std::fmax(pL, std::fabs(l));
            pR = std::fmax(pR, std::fabs(r));
        }
        peakL_   = pL;
        peakR_   = pR;
        grDb_    = (minG < 1.f) ? -20.f * std::log10(minG) : 0.f; // magnitude, >= 0
        clipAct_ = maxClip;
    }

    // Meter readouts (slot 7): GR magnitude in dB (>= 0), post-stage peaks,
    // and clip "bite" 0..1 (relative amplitude the clip pulled down).
    float gainReductionDb() const noexcept { return grDb_; }
    float peakL()           const noexcept { return peakL_; }
    float peakR()           const noexcept { return peakR_; }
    float clipActivity()    const noexcept { return clipAct_; }

private:
    // The clip stage: F applied sample-wise. Bit-exact below the knee by
    // construction — there is no branch to gate, because there is no state.
    float softClip(float x) const noexcept
    {
        const float a = std::fabs(x);

        // The transparent region ends at the LOWER of knee and ceiling. Both are
        // independently settable, so the operator can put the ceiling below the
        // knee; keying transparency off knee_ alone would then pass signal straight
        // through above the ceiling. (native_master_limiter_test cases 6 and 8.)
        if (a <= std::fmin(knee_, ceil_)) return x;   // transparent, bit-exact

        if (ceil_ - knee_ <= 1e-6f)               // knee >= ceiling: degenerate → hard clamp
            return std::copysign(std::fmin(a, ceil_), x);

        const float W = kCornerW * (ceil_ - knee_);
        if (a >= knee_ + W) return std::copysign(ceil_, x);
        const float t  = (a - knee_) / W;
        const float t2 = t * t;
        const float t6 = t2 * t2 * t2;
        // F reaches ceil_ EXACTLY at t=1 (unlike tanh, which only approached it),
        // so float rounding in the polynomial can land an ulp over. The ceiling is
        // an absolute contract (native_output_stage_test AC6 asserts it with zero
        // tolerance), so it is clamped rather than the assertion loosened.
        const float y = knee_ + W * (t - t6 * (1.f / 6.f));
        return std::copysign(std::fmin(y, ceil_), x);
    }

    moses::EnvelopeFollower env_;
    float thr_   = kDefaultThresholdLin; // limiter threshold, -1 dBFS
    float knee_  = kDefaultKneeLin;      // soft-clip knee,    -3 dBFS
    float ceil_  = kDefaultCeilingLin;   // absolute ceiling,   0 dBFS
    float grDb_  = 0.f;
    float peakL_ = 0.f, peakR_ = 0.f, clipAct_ = 0.f;
    bool  limOn_  = true;
    bool  clipOn_ = true;
};

} // namespace nx
