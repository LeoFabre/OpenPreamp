// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// bench_larsen.cpp — per-sample cost of the Larsen (acoustic-feedback) killer on
// inputs C/D (story 2.2, AD-19 RT gate). Closes the "notch-path RT cost is
// INFERRED, not measured" carry-forward item: the on-device soak never patched a
// signal into C/D, so no notch was ever allocated — it exercised only the
// always-on analysis bank. This bench measures BOTH states directly on the A53:
//
//   BASELINE : broadband noise -> emergence low -> NO notch allocated. This is
//              exactly what the soak measured: the 24-band bank + envelopes +
//              emergence test every block (the dominant, always-on cost).
//   HOT      : four sustained tones -> the pool fills to 4 active notches at max
//              depth AND the frequency estimator keeps refining candidates. This
//              adds the notch biquads + the estimator + depth stepping — the ~17 %
//              that was inferred. HOT is the true worst-case per-sample cost.
//
// The DELTA (hot - baseline) is the previously-inferred notch-path cost, now a
// number. HOT x BLK x (channels enabled) is what to compare against the -p16 budget.
//
// Self-contained (only LarsenKiller.hpp -> LarsenAnalysis.hpp + bench_common.hpp).
// Run it ON THE DEVICE — under qemu the timing is functional-emulation, not A53
// cycles, so the ns figure means nothing there. Build from /tmp (NEVER the Bela
// project dir — Bela's make links every .cpp there into the engine):
//   g++ -std=c++17 -O2 -I<dsp> -I<bench> bench_larsen.cpp -o /tmp/larsenbench && /tmp/larsenbench

#include "LarsenKiller.hpp"    // -I native-preamp/dsp
#include "bench_common.hpp"    // -I tools/bench
#include <cstdio>
#include <cmath>
#include <vector>
#include <algorithm>

static constexpr float    kFs = 44100.f;
static constexpr unsigned BLK = 16;          // the shipped period size (-p16)
static constexpr unsigned N   = 16 * 1024;   // 1024 blocks per pass (~0.37 s of audio)

// Broadband noise: high emergence nowhere, so the detector allocates nothing —
// the analysis bank runs but no notch biquad / no confirmed candidate.
static void makeNoise(std::vector<float>& v) {
    unsigned seed = 22222u;
    for (auto& x : v) { seed = seed * 1664525u + 1013904223u;
                        x = 0.30f * ((int)(seed >> 9) / 4194304.0f - 1.0f); }
}

// One sustained single tone. A LONE stable frequency is what real acoustic feedback
// looks like — and it is the ONLY thing the killer notches: four SIMULTANEOUS tones
// are a chord, rejected by the frequency-stability gate (an unstable zero-crossing
// estimate), which is by design. So notches must be allocated one stable tone at a time.
static void makeTone(std::vector<float>& v, float freq, unsigned n) {
    v.resize(n);
    for (unsigned i = 0; i < n; ++i)
        v[i] = 0.40f * std::sin(2.f * float(M_PI) * freq * float(i) / kFs);
}

// Fill the pool to four active notches the way feedback actually builds them: one
// stable mode at a time, each held long past the confirmation window. Notches persist
// after the tone stops (they do not release on "no more emergence"), so sequentially
// presenting four single tones leaves all four allocated.
static void allocateFour(nx::LarsenKiller& lk) {
    const float f[4] = { 260.f, 620.f, 1480.f, 2960.f };
    const unsigned perTone = (unsigned)(1.8f * kFs);   // 1.8 s each >> confirmation window
    std::vector<float> tone;
    for (float fk : f) {
        makeTone(tone, fk, perTone);
        for (unsigned off = 0; off < perTone; off += BLK)
            lk.process(&tone[off], std::min(BLK, perTone - off));
    }
}

// Run `passes` passes of the signal through one killer instance (state persists
// across passes) to drive the analysis bank to steady state.
static void warm(nx::LarsenKiller& lk, const std::vector<float>& src, int passes) {
    std::vector<float> work(N);
    for (int p = 0; p < passes; ++p) {
        work = src;
        for (unsigned off = 0; off < N; off += BLK) lk.process(&work[off], BLK);
    }
}

// Time the steady-state per-sample cost: median over `reps` passes, each pass a
// fresh copy of src through the (already warmed) instance so it stays in state.
static double timeSteady(nx::LarsenKiller& lk, const std::vector<float>& src, int reps) {
    std::vector<float> work(N);
    std::vector<double> t; t.reserve(reps);
    volatile float sink = 0.f;
    for (int r = -2; r < reps; ++r) {          // 2 warm-up passes (cache)
        work = src;
        const double t0 = bench::now();
        for (unsigned off = 0; off < N; off += BLK) lk.process(&work[off], BLK);
        const double dt = bench::now() - t0;
        if (r >= 0) t.push_back(dt);
        sink += work[N - 1];
    }
    (void)sink;
    return bench::median(t) / double(N);       // per sample (mono — one instance is one channel)
}

int main() {
    nx::LarsenKiller::Config cfg;   // defaults: sensitivity 0.5, maxDepthDb -18, notchQ 40, no auto-release
    const int reps = 40;

    std::vector<float> noise(N), tone(N);
    makeNoise(noise);
    makeTone(tone, 260.f, N);                   // steady tone at an ALREADY-allocated notch freq, so the
                                                // four notches stay put (estimator coalesces onto notch 0)
                                                // instead of confirming a fifth and evicting one mid-timing

    // ── BASELINE: analysis bank only (what the soak measured) ────────────────
    nx::LarsenKiller lkBase; lkBase.setSampleRate(kFs); lkBase.setConfig(cfg);
    warm(lkBase, noise, 3);
    const unsigned baseNotches = lkBase.activeCount();
    const double mBase = timeSteady(lkBase, noise, reps);

    // ── HOT: full path — 4 notches active + estimator refining ───────────────
    nx::LarsenKiller lkHot; lkHot.setSampleRate(kFs); lkHot.setConfig(cfg);
    allocateFour(lkHot);                        // sequential single tones -> 4 persistent notches
    const unsigned hotNotches = lkHot.activeCount();
    const double mHot = timeSteady(lkHot, tone, reps);   // time with 4 notches active + estimator busy

    std::printf("Larsen killer, per instance (one mic channel), %u samples, median of %d passes:\n", N, reps);
    std::printf("  BASELINE (noise, %u notches) : %7.3f ns/sample   <- the soak's always-on cost\n",
                baseNotches, mBase);
    std::printf("  HOT      (tones, %u notches) : %7.3f ns/sample   <- worst case (notches + estimator)\n",
                hotNotches, mHot);
    std::printf("  DELTA (notch path, was inferred): %+7.3f ns/sample  (%+.1f%%)\n",
                mHot - mBase, mBase > 0 ? 100.0 * (mHot - mBase) / mBase : 0.0);
    std::printf("  per BLOCK of %u @ %.0f Hz:\n", BLK, kFs);
    std::printf("    baseline, 2 ch (C+D on): %.3f us\n", mBase * BLK * 2.0 / 1000.0);
    std::printf("    HOT worst, 2 ch (C+D on): %.3f us   <- add to the engine's other stages vs the -p16 budget\n",
                mHot * BLK * 2.0 / 1000.0);
    std::printf("    notch-path delta, 2 ch : %.3f us\n", (mHot - mBase) * BLK * 2.0 / 1000.0);

    if (hotNotches < 4)
        std::printf("  WARN: HOT allocated only %u/4 notches — worst case may be understated\n", hotNotches);
    return 0;
}
