// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// bench_grill.cpp — per-sample cost of the subroar GRILL distortion (GrillDist.hpp), on a hot
// sub signal with every stage engaged (Fold and Diode on, so no early-out is measured).
//
// Self-contained (bench_common.hpp for the clock and the median). Run it ON THE DEVICE for a
// number that means anything. Build from /tmp, NEVER the Bela project dir (Bela's make links
// every .cpp there into the engine and a stray main() breaks it):
//   g++ -std=c++17 -O2 -mcpu=cortex-a53 -I<native-preamp/dsp> -I<tools/bench> bench_grill.cpp -o /tmp/grillbench && /tmp/grillbench
//
// With -DGRILL_LEGACY_INCLUDE=\"<private copy of the pre-2026-10-29 header, class renamed
// subroar_legacy::GrillDistLegacy>\" it also times the old chain for the ratio.
#include "GrillDist.hpp"
#include "bench_common.hpp"
#ifdef GRILL_LEGACY_INCLUDE
#include GRILL_LEGACY_INCLUDE
#endif
#include <cstdio>
#include <cmath>
#include <vector>

static constexpr float    kFs = 44100.f;
static constexpr unsigned BLK = 16;          // the shipped period size (-p16)
static constexpr unsigned N   = 16 * 1024;

template <class G>
static double timeIt(G& g, const std::vector<float>& src, int reps, volatile float& sink) {
    g.setSampleRate(kFs); g.setDrive(70.f); g.setEmphasis(0.5f); g.setDiode(40.f); g.setFold(30.f); g.setLpFreq(150.f);
    std::vector<float> out(N);
    std::vector<double> t; t.reserve(reps);
    for (int r = -2; r < reps; ++r) {
        g.reset();
        const double t0 = bench::now();
        for (unsigned off = 0; off < N; off += BLK) g.process(&src[off], &out[off], BLK);
        const double dt = bench::now() - t0;
        if (r >= 0) t.push_back(dt);
        sink += out[N - 1];
    }
    return bench::median(t) / double(N);
}

int main() {
    std::vector<float> src(N);
    for (unsigned i = 0; i < N; ++i) {
        const float t = float(i) / kFs;
        float s = 0.8f * std::sin(2.f * float(M_PI) * 55.f * t);
        const unsigned ph = i % 8192;
        if (ph < 600) s += 0.5f * std::exp(-float(ph) / 90.f) * std::sin(2.f * float(M_PI) * 70.f * float(ph) / kFs);
        src[i] = s;
    }
    volatile float sink = 0.f;
    subroar::GrillDist g;
    const double nsNew = timeIt(g, src, 40, sink);
    std::printf("GrillDist (new, 2026-10-29): %.2f ns/sample  = %.2f us per 16-frame block\n", nsNew, nsNew * BLK / 1000.0);
#ifdef GRILL_LEGACY_INCLUDE
    subroar_legacy::GrillDistLegacy o;
    const double nsOld = timeIt(o, src, 40, sink);
    std::printf("GrillDist (legacy):          %.2f ns/sample  = %.2f us per block  -> new/old = %.2f\n", nsOld, nsOld * BLK / 1000.0, nsNew / nsOld);
#endif
    std::printf("(sink %.3f)\n", (float)sink);
    return 0;
}
