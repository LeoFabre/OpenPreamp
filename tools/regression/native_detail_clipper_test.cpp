// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// native_detail_clipper_test.cpp — story 2.1, AC1: the master clip stage must
// preserve transient DETAIL where the old tanh soft clip mushed it.
//
// What this proves, and why it is set up the way it is:
//
//   The OLD shaper was  knee + (ceil-knee)*tanh((|x|-knee)/(ceil-knee)) — it starts
//   bending AT the knee, so the whole body of a transient that only just pokes over
//   the knee gets squashed long before it reaches the ceiling. That is the mush.
//
//   The NEW shaper is harder: identity up to the knee, then a degree-6 corner (the
//   slope law is 1 - t^5, so F itself carries t^6) whose
//   slope stays near 1 well into the knee->ceiling window before breaking to the
//   ceiling. It is applied sample-wise and stateless; the aliasing that hardness
//   buys is an accepted, documented property (see MasterLimiter.hpp for why the
//   ADAA-1 wrapper that originally shipped here was measured and removed).
//
//   The comparison is only meaningful at MATCHED loudness and MATCHED peak ceiling:
//     - matched ceiling: both shapers are run with the SAME ceil_ (0 dBFS), and both
//       bound |out| <= ceil by construction, so the peak ceiling is identical.
//     - matched loudness: matched PER ONSET WINDOW, by the least-squares gain fit
//       inside onsetShapeErr() — see the comment there. There is deliberately no
//       full-signal RMS normalisation: the assertion below is a per-window shape
//       metric, so a global gain would neither help nor be used.
//
//   (An earlier version of this comment claimed each output was normalised by its
//   own full-signal RMS "before any error is measured". No such normalisation ever
//   existed. It was written to describe an AC1b residual check that compared the two
//   shapers' raw outputs — an unmatched comparison, which task T3 of the story itself
//   says proves nothing. That check has been withdrawn rather than repaired; see the
//   note where it used to run.)
//
//   The reference tanh shaper is reproduced INLINE here on purpose: the DSP header
//   must not carry a dead softClipLegacy() around forever just to be a test fixture.
//
// Compile & run (from repo root):
//   c++ -std=c++17 -I native-preamp/dsp \
//       tools/regression/native_detail_clipper_test.cpp -o /tmp/dctest && /tmp/dctest

#include "MasterLimiter.hpp"
#include <cstdio>
#include <cmath>
#include <vector>
#include <algorithm>

static constexpr float    kFs  = 48000.f;
static constexpr unsigned BLK  = 64;
static constexpr unsigned N    = 16384;      // 256 blocks
static constexpr float    kKnee = nx::MasterLimiter::kDefaultKneeLin;    // -3 dBFS (class default)
static constexpr float    kCeil = nx::MasterLimiter::kDefaultCeilingLin; //  0 dBFS (class default)

// Onsets every 4096 samples; the burst is sharp (tau = 60 samples) so the tight
// onset window is dominated by the transient and the sustained window is clean.
static constexpr unsigned kOnsetPeriod = 4096;
static constexpr unsigned kOnsetWin    = 64;    // "the onset" = first 64 samples
static constexpr unsigned kSustainSkip = 1024;  // burst is fully decayed by here

// ── The OLD shaper, verbatim, as the reference ───────────────────────────────
static float softClipTanhLegacy(float x)
{
    const float a = std::fabs(x);
    if (a <= std::fmin(kKnee, kCeil)) return x;
    const float denom = kCeil - kKnee;
    if (denom <= 1e-6f) return std::copysign(std::fmin(a, kCeil), x);
    const float over   = (a - kKnee) / denom;
    const float shaped = kKnee + denom * std::tanh(over);
    return std::copysign(shaped, x);
}

static bool isOnset(unsigned i)   { return (i % kOnsetPeriod) < kOnsetWin; }
static bool isSustain(unsigned i) { return (i % kOnsetPeriod) >= kSustainSkip; }

// Total squared energy of (a-b) over the samples selected by pred, plus the
// sample count, so callers can report both the total and the per-sample density.
template <typename Pred>
static void residual(const std::vector<float>& a, const std::vector<float>& b, Pred pred,
                     double& energyOut, unsigned& countOut)
{
    double acc = 0.0; unsigned cnt = 0;
    for (unsigned i = 0; i < a.size(); ++i)
        if (pred(i)) { const double d = double(a[i]) - double(b[i]); acc += d * d; ++cnt; }
    energyOut = acc; countOut = cnt;
}

// Onset SHAPE error: RMS of (g*y - x) over each onset window, where g is the
// least-squares gain that best matches the window to the clean input.
//
// The gain fit is the whole point. A raw error against the unclipped input is
// dominated by the truncation both shapers perform on a peak that overshoots the
// ceiling by 6 dB — it measures clipping, which is intended and identical, not
// detail. Removing the best-fit level leaves exactly what "the transient lost its
// shape" means. Result is normalised by the clean window's own norm, so onsets of
// different sizes contribute comparably.
static float onsetShapeErr(const std::vector<float>& y, const std::vector<float>& clean)
{
    double acc = 0.0; unsigned wins = 0;
    for (unsigned s = 0; s + kOnsetWin <= N; s += kOnsetPeriod)
    {
        double xy = 0.0, yy = 0.0, xx = 0.0;
        for (unsigned i = s; i < s + kOnsetWin; ++i) {
            xy += double(clean[i]) * double(y[i]);
            yy += double(y[i]) * double(y[i]);
            xx += double(clean[i]) * double(clean[i]);
        }
        if (yy <= 0.0 || xx <= 0.0) continue;
        const double g = xy / yy;
        double err = 0.0;
        for (unsigned i = s; i < s + kOnsetWin; ++i) {
            const double d = g * double(y[i]) - double(clean[i]);
            err += d * d;
        }
        acc += std::sqrt(err / xx);
        ++wins;
    }
    return wins ? float(acc / double(wins)) : 0.f;
}

int main()
{
    int failures = 0;
    auto check = [&](bool ok, const char* what) {
        if (!ok) { std::printf("FAIL: %s\n", what); ++failures; }
        else      std::printf("ok:   %s\n", what);
    };

    // ── The test signal: loud sustained tone + sharp percussive onsets ────────
    // Sustained sits ABOVE the knee (0.95 > 0.708) so the sustained region is
    // genuinely being shaped; onsets peak at `peak`, swept below.
    auto makeSignal = [](float peak) {
        std::vector<float> v(N);
        for (unsigned i = 0; i < N; ++i) {
            const float t = float(i) / kFs;
            float s = 0.95f * std::sin(2.f * float(M_PI) * 220.f * t);
            const unsigned ph = i % kOnsetPeriod;
            if (ph < 512) {
                const float env = std::exp(-float(ph) / 60.f);
                s += (peak - 0.95f) * env * std::sin(2.f * float(M_PI) * 1200.f * float(ph) / kFs);
            }
            v[i] = s;
        }
        return v;
    };

    // The drive level is NOT a free choice made until the number looked good, so
    // all three regimes are pinned here and the honest trade is asserted:
    //
    //   a harder curve preserves shape BELOW the ceiling and necessarily
    //   truncates harder ABOVE it.
    //
    // The clipper earns its keep from the knee to a couple of dB past the ceiling.
    // Slam it 4 dB past full scale and NO exponent wins — both curves are flat and
    // the transient is gone either way; that regime belongs to stage 1, the
    // limiter. What must not happen is the new shaper falling apart there, so the
    // overshoot case asserts a floor rather than a win.
    //
    // FLOORS: set ~1.5 dB under the measured value of the SHIPPED curve, not at the
    // round numbers the ADAA build needed. The old floors were {3.0, 2.0, -1.0} while
    // the stage measures {11.58, 5.11, +0.69} — 8 dB of slack, enough that a
    // regression all the way back to ADAA-level smearing (+6.04 dB) would have passed
    // every assertion. A test that cannot fail on the defect the story exists to have
    // removed is not a gate. Note the overshoot case is now a WIN (+0.69) and is
    // asserted as one; under ADAA it was a loss and could only be given a floor.
    struct Regime { float peak; const char* label; float minMarginDb; };
    const Regime regimes[] = {
        { 1.15f, "+1.2 dBFS drive (design regime)", 10.0f },
        { 1.30f, "+2.3 dBFS drive",                  4.5f },
        { 1.60f, "+4.1 dBFS drive (overshoot)",      0.3f },
    };

    std::vector<float> clean = makeSignal(1.30f);

    // ── OLD: sample-wise tanh shaper ─────────────────────────────────────────
    auto runOld = [](const std::vector<float>& x) {
        std::vector<float> y(N);
        for (unsigned i = 0; i < N; ++i) y[i] = softClipTanhLegacy(x[i]);
        return y;
    };

    // ── NEW: the real class, limiter OFF so only the clip stage is under test.
    // Processed in blocks so block boundaries are exercised the way render() does.
    auto runNew = [](const std::vector<float>& x) {
        nx::MasterLimiter lim; lim.prepare(kFs);
        lim.setLimiterEnabled(false);
        lim.setClipEnabled(true);
        std::vector<float> y = x, scratchR = x;
        for (unsigned off = 0; off < N; off += BLK)
            lim.process(&y[off], &scratchR[off], BLK);
        return y;
    };

    std::vector<float> yOld = runOld(clean);
    std::vector<float> yNew = runNew(clean);

    // ── Both must honour the same ceiling (matched peak ceiling) ─────────────
    float pkOld = 0.f, pkNew = 0.f;
    for (unsigned i = 0; i < N; ++i) {
        pkOld = std::max(pkOld, std::fabs(yOld[i]));
        pkNew = std::max(pkNew, std::fabs(yNew[i]));
    }
    std::printf("      peak old=%.6f  new=%.6f  (ceiling %.6f)\n", pkOld, pkNew, kCeil);
    check(pkNew <= kCeil + 1e-4f, "new shaper honours the ceiling");
    check(pkOld <= kCeil + 1e-4f, "old shaper honours the ceiling (sanity)");

    // ── AC1a: transient-onset waveform SHAPE error vs the UNCLIPPED input ────
    // Loudness is matched per onset window by the least-squares gain fit inside
    // onsetShapeErr(); the peak ceiling is matched because both shapers run with
    // the same ceil_ and both were just asserted to honour it.
    for (const Regime& rg : regimes)
    {
        const std::vector<float> x = makeSignal(rg.peak);
        const float eOld2 = onsetShapeErr(runOld(x), x);
        const float eNew2 = onsetShapeErr(runNew(x), x);
        // Clamp BOTH sides: clamping only the denominator turns a zero old-shaper
        // error into -inf and prints a margin nobody can act on.
        const float marginDb = 20.f * std::log10(std::fmax(eOld2, 1e-12f)
                                               / std::fmax(eNew2, 1e-12f));
        std::printf("      %-34s onset shape err old=%.4e new=%.4e -> margin %+.2f dB (floor %+.1f)\n",
                    rg.label, eOld2, eNew2, marginDb, rg.minMarginDb);
        char what[160];
        std::snprintf(what, sizeof what, "%s: onset shape margin >= %+.1f dB",
                      rg.label, rg.minMarginDb);
        check(marginDb >= rg.minMarginDb, what);
    }

    // ── AC1b: WITHDRAWN (code review 2026-07-21) ─────────────────────────────
    // This used to assert `eSu > eOn` on the residual |old - new|, and reported a
    // headline "96.3 % of the change is on sustained content".
    //
    // It was withdrawn, not repaired, because the comparison was unmatched: yOld and
    // yNew are the two shapers' RAW outputs at different loudness (tanh lands 0.941
    // where the corner lands 0.995 on the same input), so the residual between them
    // is dominated by that level difference, not by where each shaper altered the
    // waveform. Task T3 of the story states the rule this broke: "Match loudness and
    // match peak ceiling before comparing — an unmatched comparison proves nothing
    // and will be caught in review."
    //
    // Repairing it is not just a normalisation: onset and sustained windows would
    // need separate gain fits, at which point the metric measures the same thing
    // AC1a already measures per onset, with no independent claim left. AC1a stands on
    // its own — it is matched, it is per-window, and it is asserted at three drives.
    //
    // The energies are still PRINTED, unasserted, as a diagnostic. Do not re-promote
    // them to a claim without matching first.
    double eOn = 0.0, eSu = 0.0; unsigned cOn = 0, cSu = 0;
    residual(yOld, yNew, isOnset,   eOn, cOn);
    residual(yOld, yNew, isSustain, eSu, cSu);
    std::printf("      [diagnostic, UNMATCHED — not a claim] residual |old-new| energy:"
                " onset=%.6e (%u smp)  sustained=%.6e (%u smp)\n", eOn, cOn, eSu, cSu);

    std::printf(failures ? "\n%d FAILURE(S)\n" : "\nALL PASS\n", failures);
    return failures ? 1 : 0;
}
