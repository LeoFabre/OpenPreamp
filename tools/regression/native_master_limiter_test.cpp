// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// native_master_limiter_test.cpp — master safety stage (FF limiter + soft clip).
//
// The native engine's final master stage is a zero-latency feed-forward limiter
// followed by a transparent-knee soft clip (absolute ceiling). Both are pure
// safety: transparent at normal level, brickwall at the ceiling. This test pins
// that contract on the standalone DSP class (no InputCore needed).
//
// Compile & run (from repo root):
//   c++ -std=c++17 -I native-preamp/dsp \
//       tools/regression/native_master_limiter_test.cpp -o /tmp/mltest && /tmp/mltest

#include "MasterLimiter.hpp"
#include <cstdio>
#include <cmath>
#include <cassert>
#include <algorithm>
#include <limits>

static constexpr float kFs    = 48000.f;
static constexpr unsigned BLK = 64;

// Default ceiling is 0 dBFS (1.0); allow a hair of slop for the asymptote.
static constexpr float kCeil  = 1.0f + 1e-3f;

static float maxAbs(const float* x, unsigned n) {
    float m = 0.f;
    for (unsigned i = 0; i < n; ++i) m = std::max(m, std::fabs(x[i]));
    return m;
}

static float dbToLin(float db) { return std::pow(10.f, db / 20.f); }

// Drive a sustained sine of given amplitude for several blocks so the envelope
// follower settles, then fill L/R with one final analysis block.
static void runSine(nx::MasterLimiter& lim, float amp, float* L, float* R) {
    unsigned phase = 0;
    for (int blk = 0; blk < 64; ++blk) {
        for (unsigned i = 0; i < BLK; ++i, ++phase)
            L[i] = R[i] = amp * std::sin(2.f * float(M_PI) * 220.f * float(phase) / kFs);
        lim.process(L, R, BLK);
    }
}

int main() {
    int failures = 0;
    auto check = [&](bool ok, const char* what) {
        if (!ok) { std::printf("FAIL: %s\n", what); ++failures; }
        else      std::printf("ok:   %s\n", what);
    };

    // ── 1. Transparent at normal level ───────────────────────────────────
    // A -12 dBFS sine (amp 0.25) sits well below threshold: output must equal
    // input (no audible coloration) and gain reduction must be ~zero.
    {
        nx::MasterLimiter lim; lim.prepare(kFs);
        float L[BLK], R[BLK], inL[BLK];
        unsigned phase = 0;
        // settle
        for (int blk = 0; blk < 8; ++blk) {
            for (unsigned i = 0; i < BLK; ++i, ++phase)
                L[i] = R[i] = 0.25f * std::sin(2.f * float(M_PI) * 220.f * float(phase) / kFs);
            lim.process(L, R, BLK);
        }
        // measure one block: capture input, compare to output
        unsigned p0 = phase;
        for (unsigned i = 0; i < BLK; ++i, ++phase)
            inL[i] = 0.25f * std::sin(2.f * float(M_PI) * 220.f * float(p0 + i) / kFs);
        for (unsigned i = 0; i < BLK; ++i) L[i] = R[i] = inL[i];
        lim.process(L, R, BLK);
        float maxErr = 0.f;
        for (unsigned i = 0; i < BLK; ++i) maxErr = std::max(maxErr, std::fabs(L[i] - inL[i]));
        check(maxErr < 1e-4f, "transparent below threshold (|out-in| < 1e-4)");
        check(lim.gainReductionDb() < 0.1f, "no gain reduction at -12 dBFS");
    }

    // ── 2. Absolute ceiling on a hot signal (both stages on) ─────────────
    {
        nx::MasterLimiter lim; lim.prepare(kFs);
        float L[BLK], R[BLK];
        runSine(lim, 4.0f, L, R);
        const float m = maxAbs(L, BLK);
        check(std::isfinite(m), "hot output is finite");
        check(m <= kCeil, "hot output never exceeds ceiling (<= 0 dBFS)");
    }

    // ── 3. Limiter reports gain reduction on a hot sustained signal ──────
    {
        nx::MasterLimiter lim; lim.prepare(kFs);
        float L[BLK], R[BLK];
        runSine(lim, 1.5f, L, R);
        check(lim.gainReductionDb() > 0.5f, "limiter reports >0.5 dB GR when driven hot");
    }

    // ── 4. Both disabled → exact pass-through (no clipping at all) ────────
    {
        nx::MasterLimiter lim; lim.prepare(kFs);
        lim.setLimiterEnabled(false);
        lim.setClipEnabled(false);
        float L[BLK], R[BLK], inL[BLK];
        for (unsigned i = 0; i < BLK; ++i) inL[i] = L[i] = R[i] = 4.0f * std::sin(0.3f * i);
        lim.process(L, R, BLK);
        bool identical = true;
        for (unsigned i = 0; i < BLK; ++i) identical &= (L[i] == inL[i]);
        check(identical, "disabled → bit-identical pass-through (peaks unclamped)");
    }

    // ── 5. Soft clip alone still bounds the signal (limiter off) ─────────
    {
        nx::MasterLimiter lim; lim.prepare(kFs);
        lim.setLimiterEnabled(false);
        lim.setClipEnabled(true);
        float L[BLK], R[BLK];
        runSine(lim, 4.0f, L, R);
        check(maxAbs(L, BLK) <= kCeil, "soft clip alone caps at ceiling");
    }

    // ── 6. Ceiling setter lowers the brickwall ───────────────────────────────
    {
        nx::MasterLimiter lim; lim.prepare(kFs);
        lim.setCeilingLin(dbToLin(-6.f));      // ~0.501
        float L[BLK], R[BLK];
        runSine(lim, 4.0f, L, R);
        check(maxAbs(L, BLK) <= dbToLin(-6.f) + 1e-3f, "ceiling setter caps at -6 dBFS");
    }

    // ── 7. Lower threshold → more gain reduction ─────────────────────────
    {
        nx::MasterLimiter a; a.prepare(kFs);
        nx::MasterLimiter b; b.prepare(kFs);
        b.setThresholdLin(dbToLin(-12.f));     // far below default -1 dB
        float L[BLK], R[BLK];
        runSine(a, 1.2f, L, R); const float grA = a.gainReductionDb();
        runSine(b, 1.2f, L, R); const float grB = b.gainReductionDb();
        check(grB > grA + 1.f, "lower threshold yields more gain reduction");
    }

    // ── 8. knee >= ceiling is bounded (degenerate guard) ─────────────────
    {
        nx::MasterLimiter lim; lim.prepare(kFs);
        lim.setLimiterEnabled(false);          // isolate the clip stage
        lim.setKneeLin(1.0f);                  // 0 dBFS
        lim.setCeilingLin(dbToLin(-3.f));      // ~0.707, below the knee
        float L[BLK], R[BLK];
        runSine(lim, 4.0f, L, R);
        const float m = maxAbs(L, BLK);
        check(std::isfinite(m), "knee>=ceiling output finite");
        check(m <= dbToLin(-3.f) + 1e-3f, "knee>=ceiling clamps to ceiling");
    }

    // ── 9. Bit-EXACT identity below the knee, across the whole sub-knee range ─
    // "Transparent below the knee" is a product contract, not an approximation:
    // when the operator is not clipping, the box must not touch the signal at all.
    // The stage is stateless and sample-wise, so this now holds by construction —
    // but it is exactly the property that a future anti-aliasing scheme would
    // silently break (ADAA-1 shipped once and cost half a sample here), so it stays
    // pinned. Case 1 above catches it on a sine; this sweeps a ramp over every
    // level from -knee to +knee and demands EQUALITY, not a tolerance.
    {
        nx::MasterLimiter lim; lim.prepare(kFs);
        lim.setLimiterEnabled(false);          // isolate the clip stage
        lim.setClipEnabled(true);
        const float knee = nx::MasterLimiter::kDefaultKneeLin; // class default, -3 dBFS
        bool exact = true;
        float L[BLK], R[BLK], inL[BLK];
        const unsigned kSteps = 4096;
        for (unsigned base = 0; base < kSteps; base += BLK) {
            for (unsigned i = 0; i < BLK; ++i) {
                // full sweep -knee .. +knee, just inside the boundary
                const float u = float(base + i) / float(kSteps - 1);
                inL[i] = L[i] = R[i] = (2.f * u - 1.f) * (knee - 1e-6f);
            }
            lim.process(L, R, BLK);
            for (unsigned i = 0; i < BLK; ++i) exact &= (L[i] == inL[i]) && (R[i] == inL[i]);
        }
        check(exact, "below the knee the clip stage is bit-exact (no half-sample delay)");
    }

    // ── 10. Steady and near-steady input stays finite and bounded ────────────
    // This case was born guarding the ADAA-1 quotient (F1(x)-F1(xPrev))/(x-xPrev),
    // whose denominator vanishes on a steady signal and latches inf/NaN forever.
    // That quotient is gone (stage is stateless now), so the hazard is gone with
    // it — but the case is kept, and kept hostile: DC and sub-epsilon ramps are the
    // inputs that break any stateful or divide-based shaper, so this is the tripwire
    // that fires if one is ever reintroduced. Exercised above the knee at several
    // levels, including past the ceiling.
    {
        for (float dc : { 0.75f, 0.9f, 1.0f, 4.0f }) {
            nx::MasterLimiter lim; lim.prepare(kFs);
            lim.setLimiterEnabled(false);
            lim.setClipEnabled(true);
            float L[BLK], R[BLK];
            bool finite = true, bounded = true;
            for (int blk = 0; blk < 32; ++blk) {
                for (unsigned i = 0; i < BLK; ++i) L[i] = R[i] = dc;
                lim.process(L, R, BLK);
                for (unsigned i = 0; i < BLK; ++i) {
                    finite  &= std::isfinite(L[i]) && std::isfinite(R[i]);
                    bounded &= (std::fabs(L[i]) <= kCeil);
                }
            }
            char what[96];
            std::snprintf(what, sizeof what, "steady DC %.2f stays finite and bounded", dc);
            check(finite && bounded, what);
        }
        // A ramp so slow that every step lands under the epsilon, i.e. the
        // fallback path taken continuously rather than once.
        nx::MasterLimiter lim; lim.prepare(kFs);
        lim.setLimiterEnabled(false);
        lim.setClipEnabled(true);
        float L[BLK], R[BLK], x = 0.8f;
        bool ok = true;
        for (int blk = 0; blk < 64; ++blk) {
            for (unsigned i = 0; i < BLK; ++i, x += 1e-7f) L[i] = R[i] = x;
            lim.process(L, R, BLK);
            for (unsigned i = 0; i < BLK; ++i)
                ok &= std::isfinite(L[i]) && std::fabs(L[i]) <= kCeil;
        }
        check(ok, "sub-epsilon ramp stays finite and bounded");

        // NaN / inf ON THE INPUT. The case above was listed as the "NaN case" but
        // only ever fed finite DC — its isfinite() checks could fail if the CODE
        // manufactured a non-finite value, never if the SIGNAL carried one in. The
        // ceiling is an absolute contract, so it is worth knowing what a poisoned
        // buffer does: today the shaper happens to bound it, because the final
        // fmin(y, ceil_) returns ceil_ when y is NaN. That is incidental, so pin it.
        for (float bad : { std::numeric_limits<float>::quiet_NaN(),
                           std::numeric_limits<float>::infinity(),
                          -std::numeric_limits<float>::infinity() }) {
            nx::MasterLimiter lim2; lim2.prepare(kFs);
            lim2.setLimiterEnabled(false);
            lim2.setClipEnabled(true);
            float BL[BLK], BR[BLK];
            for (unsigned i = 0; i < BLK; ++i) BL[i] = BR[i] = bad;
            lim2.process(BL, BR, BLK);
            bool bounded2 = true;
            for (unsigned i = 0; i < BLK; ++i)
                bounded2 &= std::isfinite(BL[i]) && std::fabs(BL[i]) <= kCeil + 1e-6f;
            check(bounded2, std::isnan(bad) ? "NaN input is clamped to the ceiling, not propagated"
                                            : "infinite input is clamped to the ceiling");
        }
    }

    // ── 10b. The polynomial corner at a NON-DEFAULT knee/ceiling ─────────────
    // Every other case that moves the knee or ceiling puts the ceiling BELOW the
    // knee, which takes the degenerate hard-clamp branch and never reaches the
    // polynomial. So W = kCornerW * (ceil_ - knee_) was only ever exercised at the
    // compiled-in defaults. These pairs keep ceiling > knee so the corner actually
    // runs, and assert the two properties that define it: the ceiling holds, and the
    // sub-knee region is still bit-exact at the moved knee.
    {
        struct Pair { float kneeDb, ceilDb; };
        for (Pair p : { Pair{-12.f, -6.f}, Pair{-6.f, -2.f}, Pair{-24.f, -0.5f}, Pair{-1.f, -0.5f} }) {
            const float knee = dbToLin(p.kneeDb), ceil = dbToLin(p.ceilDb);
            nx::MasterLimiter lim; lim.prepare(kFs);
            lim.setLimiterEnabled(false);
            lim.setClipEnabled(true);
            lim.setKneeLin(knee);
            lim.setCeilingLin(ceil);

            // (a) ceiling holds when driven well past it
            float L[BLK], R[BLK];
            runSine(lim, 4.0f, L, R);
            const float m = maxAbs(L, BLK);
            char what[128];
            std::snprintf(what, sizeof what, "corner knee=%.0f dB ceil=%.1f dB: caps at ceiling",
                          p.kneeDb, p.ceilDb);
            check(std::isfinite(m) && m <= ceil + 1e-5f, what);

            // (b) still bit-exact below the moved knee
            nx::MasterLimiter lim2; lim2.prepare(kFs);
            lim2.setLimiterEnabled(false);
            lim2.setClipEnabled(true);
            lim2.setKneeLin(knee);
            lim2.setCeilingLin(ceil);
            float BL[BLK], BR[BLK], inB[BLK];
            bool exactB = true;
            for (unsigned i = 0; i < BLK; ++i) {
                const float u = float(i) / float(BLK - 1);
                inB[i] = BL[i] = BR[i] = (2.f * u - 1.f) * (knee - 1e-6f);
            }
            lim2.process(BL, BR, BLK);
            for (unsigned i = 0; i < BLK; ++i) exactB &= (BL[i] == inB[i]);
            std::snprintf(what, sizeof what, "corner knee=%.0f dB ceil=%.1f dB: bit-exact below knee",
                          p.kneeDb, p.ceilDb);
            check(exactB, what);
        }
    }

    // ── 11. No DC offset on a symmetric hot input ────────────────────────────
    // The shaper is odd by construction, so a symmetric input must come out with
    // zero mean. An asymmetric shaper is a classic hidden DC source; this pins it.
    // 375 Hz at 48 kHz is exactly 128 samples per period, so the analysis window
    // holds a whole number of cycles and the mean is meaningful.
    {
        nx::MasterLimiter lim; lim.prepare(kFs);
        lim.setLimiterEnabled(false);          // isolate the clip stage
        lim.setClipEnabled(true);
        float L[BLK], R[BLK];
        double sum = 0.0; unsigned cnt = 0, phase = 0;
        for (int blk = 0; blk < 64; ++blk) {   // 4096 samples = 32 whole periods
            for (unsigned i = 0; i < BLK; ++i, ++phase)
                L[i] = R[i] = 1.5f * std::sin(2.f * float(M_PI) * float(phase) / 128.f);
            lim.process(L, R, BLK);
            for (unsigned i = 0; i < BLK; ++i) { sum += L[i]; ++cnt; }
        }
        const double mean = sum / double(cnt);
        std::printf("      mean of hot symmetric output = %.3e\n", mean);
        check(std::fabs(mean) < 1e-4, "no DC offset introduced on a symmetric hot input");
    }

    // ── 12. High-frequency content must not droop ────────────────────────────
    // A sample-wise shaper has NO frequency-dependent behaviour: it is a memoryless
    // map, so a hot 15 kHz tone must be shaped exactly like a hot 220 Hz one. This
    // case exists because the stage briefly did not have that property — ADAA-1
    // returns the MEAN of the shaper over each inter-sample interval, an inherent
    // first-order-hold droop that deepened toward Nyquist (measured 0.824 / 0.734 /
    // 0.558 at 5 / 10 / 15 kHz, i.e. -3.4 dB at 15 kHz). It was tolerated then as
    // the price of anti-aliasing; it turned out the anti-aliasing was not working
    // anyway (see MasterLimiter.hpp). So the assertion is now tight and frequency-
    // INDEPENDENT: every frequency must land on the same RMS, within a hair.
    // Anything that reintroduces memory into this stage will fail here first.
    {
        // 220 Hz is the reference: far from Nyquist, where any droop is negligible.
        // Frequencies chosen so the analysis window holds whole-ish cycle counts;
        // the residual windowing error is well under the 1 % tolerance below.
        double ref = 0.0;
        bool haveRef = false;   // the reference must exist before it is divided by;
                                // relying on 220 Hz being first in the list makes a
                                // harmless-looking reorder a divide-by-zero.
        for (float freq : { 220.f, 5000.f, 10000.f, 15000.f }) {
            nx::MasterLimiter lim; lim.prepare(kFs);
            lim.setLimiterEnabled(false);       // isolate the clip stage
            lim.setClipEnabled(true);
            float L[BLK], R[BLK];
            double acc = 0.0; unsigned cnt = 0, phase = 0;
            for (int blk = 0; blk < 64; ++blk) {
                for (unsigned i = 0; i < BLK; ++i, ++phase)
                    L[i] = R[i] = 1.5f * std::sin(2.f * float(M_PI) * freq * float(phase) / kFs);
                lim.process(L, R, BLK);
                if (blk >= 8) for (unsigned i = 0; i < BLK; ++i) { acc += L[i]*L[i]; ++cnt; }
            }
            const double outRms = std::sqrt(acc / double(cnt));
            if (freq == 220.f) {
                ref = outRms; haveRef = true;
                std::printf("      %5.0f Hz hot sine -> out RMS %.4f (reference)\n", freq, outRms);
                continue;
            }
            check(haveRef && ref > 0.0, "220 Hz reference was measured before comparison");
            if (!haveRef || ref <= 0.0) break;
            const double devDb = 20.0 * std::log10(outRms / ref);
            std::printf("      %5.0f Hz hot sine -> out RMS %.4f  (%+.3f dB vs 220 Hz)\n",
                        freq, outRms, devDb);
            char what[128];
            std::snprintf(what, sizeof what,
                          "%.0f Hz shaped identically to 220 Hz (memoryless, |dev| < 0.1 dB)", freq);
            check(std::fabs(devDb) < 0.1, what);
        }
    }

    // ── 13. Clip bite (slot 7 values[3]) still reports meaningfully ──────────
    // Story 2.1 AC6: the bite is (|x| - |F(x)|)/|x|, so replacing the curve must
    // not flatten or invert it. It has to read ~0 below the knee and grow
    // monotonically as the shaper is worked harder.
    {
        float prev = -1.f; bool monotone = true;
        float biteBelowKnee = -1.f;
        for (float amp : { 0.5f, 0.8f, 1.0f, 1.5f, 3.0f }) {
            nx::MasterLimiter lim; lim.prepare(kFs);
            lim.setLimiterEnabled(false);      // isolate the clip stage
            lim.setClipEnabled(true);
            float L[BLK], R[BLK];
            runSine(lim, amp, L, R);
            const float bite = lim.clipActivity();
            std::printf("      amp %.1f -> clip bite %.4f\n", amp, bite);
            if (amp == 0.5f) biteBelowKnee = bite;   // 0.5 < knee 0.708
            else if (bite <= prev) monotone = false;
            prev = bite;
        }
        check(biteBelowKnee < 1e-6f, "clip bite reads ~0 below the knee");
        check(monotone, "clip bite grows monotonically as the shaper works harder");
    }

    // ── Non-finite guard on the curve setters (story-2.1 code review) ────
    // A NaN/inf reaching knee_/ceil_ voids the absolute-ceiling contract
    // permanently: fmin(y, NaN) returns NaN for every subsequent sample and no
    // later valid value repairs it. The setters must DROP a non-finite value and
    // keep the last good one; the getters expose the live points so this is
    // observable, and so off-class replicas track the shipped curve.
    {
        nx::MasterLimiter lim; lim.prepare(kFs);
        // Defaults are surfaced by the getters and equal the class constants.
        check(lim.kneeLin()    == nx::MasterLimiter::kDefaultKneeLin,    "getter: knee reads the class default");
        check(lim.ceilingLin() == nx::MasterLimiter::kDefaultCeilingLin, "getter: ceiling reads the class default");

        // A valid set moves the point; a following NaN/inf set is ignored.
        lim.setCeilingLin(dbToLin(-6.f));
        const float goodCeil = lim.ceilingLin();
        check(std::fabs(goodCeil - dbToLin(-6.f)) < 1e-6f, "setCeilingLin accepts a finite value");
        lim.setCeilingLin(std::nanf(""));
        check(lim.ceilingLin() == goodCeil, "setCeilingLin drops NaN, keeps last good value");
        lim.setCeilingLin(std::numeric_limits<float>::infinity());
        check(lim.ceilingLin() == goodCeil, "setCeilingLin drops +inf, keeps last good value");

        lim.setKneeLin(dbToLin(-9.f));
        const float goodKnee = lim.kneeLin();
        lim.setKneeLin(std::nanf(""));
        check(lim.kneeLin() == goodKnee, "setKneeLin drops NaN, keeps last good value");

        // And the ceiling contract still holds after the rejected pokes: drive hot,
        // output must stay finite and bounded (would be NaN if the guard were absent).
        lim.setLimiterEnabled(false); lim.setClipEnabled(true);
        float L[BLK], R[BLK];
        runSine(lim, 3.0f, L, R);
        check(std::isfinite(maxAbs(L, BLK)) && maxAbs(L, BLK) <= goodCeil + 1e-3f,
              "ceiling contract survives rejected NaN sets (output finite and bounded)");
    }

    std::printf(failures ? "\n%d FAILURE(S)\n" : "\nALL PASS\n", failures);
    return failures ? 1 : 0;
}
