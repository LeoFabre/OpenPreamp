// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// bench_master_limiter.cpp — per-sample cost of the clip stage, OLD tanh vs NEW
// stateless hard-knee 1-t^5 corner (story 2.1, AC7).
//
// Self-contained: does NOT use bench_main.hpp (that driver needs a
// harness_<plugin>.hpp, which is far more scaffolding than one DSP class needs).
// Uses bench_common.hpp for the clock and the median.
//
// Run it ON THE DEVICE for a number that means anything — under qemu the tanh in
// the reference path is the HOST libm, so the ratio there is indicative only.
// Build on device (from /tmp, NEVER the Bela project dir — Bela's make links every
// .cpp in that dir into the engine and a stray main() breaks the binary):
//   g++ -std=c++17 -O2 -I<dsp> -I<bench> bench_master_limiter.cpp -o /tmp/mlbench && /tmp/mlbench

#include "MasterLimiter.hpp"
#include "bench_common.hpp"
#include <cstdio>
#include <cmath>
#include <vector>

static constexpr float    kFs = 44100.f;
static constexpr unsigned BLK = 16;          // the shipped period size (-p16)
static constexpr unsigned N   = 16 * 1024;   // 1024 blocks per pass

static constexpr float kKnee = nx::MasterLimiter::kDefaultKneeLin;
static constexpr float kCeil = nx::MasterLimiter::kDefaultCeilingLin;

// The OLD shaper, reproduced here as the reference (the DSP header must not carry
// a dead legacy path around just to be a benchmark fixture).
static inline float softClipTanhLegacy(float x)
{
    const float a = std::fabs(x);
    if (a <= std::fmin(kKnee, kCeil)) return x;
    const float denom = kCeil - kKnee;
    if (denom <= 1e-6f) return std::copysign(std::fmin(a, kCeil), x);
    return std::copysign(kKnee + denom * std::tanh((a - kKnee) / denom), x);
}

int main()
{
    // Hot signal: sustained above the knee with percussive onsets, so the shaped
    // path is genuinely taken. A silent/quiet buffer would measure the early-out
    // and report a cost of ~zero — the exact mistake bench-native.sh made.
    std::vector<float> src(N);
    for (unsigned i = 0; i < N; ++i) {
        const float t = float(i) / kFs;
        float s = 0.95f * std::sin(2.f * float(M_PI) * 220.f * t);
        const unsigned ph = i % 4096;
        if (ph < 512) s += 0.35f * std::exp(-float(ph) / 60.f)
                         * std::sin(2.f * float(M_PI) * 1200.f * float(ph) / kFs);
        src[i] = s;
    }

    std::vector<float> L(N), R(N);
    const int reps = 40;
    volatile float sink = 0.f;

    // ── NEW: the real class, clip stage only ─────────────────────────────────
    std::vector<double> tNew; tNew.reserve(reps);
    {
        nx::MasterLimiter lim; lim.prepare(kFs);
        lim.setLimiterEnabled(false); lim.setClipEnabled(true);
        for (int r = -2; r < reps; ++r) {          // 2 warm-up passes
            L = src; R = src;
            const double t0 = bench::now();
            for (unsigned off = 0; off < N; off += BLK) lim.process(&L[off], &R[off], BLK);
            const double dt = bench::now() - t0;
            if (r >= 0) tNew.push_back(dt);
            sink += L[N - 1];
        }
    }

    // ── OLD: the tanh shaper, same loop shape ────────────────────────────────
    std::vector<double> tOld; tOld.reserve(reps);
    for (int r = -2; r < reps; ++r) {
        L = src; R = src;
        const double t0 = bench::now();
        for (unsigned i = 0; i < N; ++i) { L[i] = softClipTanhLegacy(L[i]);
                                           R[i] = softClipTanhLegacy(R[i]); }
        const double dt = bench::now() - t0;
        if (r >= 0) tOld.push_back(dt);
        sink += L[N - 1];
    }

    const double mNew = bench::median(tNew) / double(N) / 2.0;  // per sample per channel
    const double mOld = bench::median(tOld) / double(N) / 2.0;
    std::printf("clip stage, hot signal, %u samples x 2ch, median of %d passes:\n", N, reps);
    std::printf("  OLD tanh      : %7.3f ns/sample/ch\n", mOld);
    std::printf("  NEW corner    : %7.3f ns/sample/ch\n", mNew);
    std::printf("  delta         : %+7.3f ns/sample/ch  (%+.1f%%)\n",
                mNew - mOld, 100.0 * (mNew - mOld) / mOld);
    std::printf("  per BLOCK of %u, 5 instances x 2ch: %+.3f us\n",
                BLK, (mNew - mOld) * BLK * 5.0 * 2.0 / 1000.0);
    (void)sink;
    return 0;
}
