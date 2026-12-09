// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// native_moses_declick_test.cpp — Moses band kill/solo de-click ramp.
//
// The per-band enable factor must RAMP (~3 ms) toward its 0/1 target instead of
// stepping, so kill/solo toggles produce no click. The ramp is a constant
// wall-clock time, so its sample count scales with the sample rate.
//
// Method: feed constant DC = 0.5. In a Linkwitz-Riley split, DC lands entirely
// in the lowest band (band 0); bands are configured for unity (no compression),
// so steady-state output = 0.5. Killing band 0:
//   - WITHOUT de-click: output drops 0.5 -> 0 in ONE sample (|Δ| ≈ 0.5).
//   - WITH de-click:    output ramps 0.5 -> 0 over R = 0.003 * fs samples, so
//                       max per-sample |Δ| ≈ 0.5/R is tiny and R scales with fs.
//
// Compile & run (from repo root, on the dev mac — arm64 NEON):
//   c++ -std=c++17 -O2 -I native-preamp/dsp \
//       tools/regression/native_moses_declick_test.cpp -o /tmp/mdeclick && /tmp/mdeclick

#include "MultibandCompressor.hpp"
#include <cstdio>
#include <cmath>
#include <algorithm>
#include <vector>

using moses::MultibandCompressor;

// Configure every band to unity (no compression) so band 0 passes DC at 0.5.
static void configUnity(MultibandCompressor& m) {
    m.setCrossovers(800.f, 120.f, 5000.f);   // A=800 mid, B=120 low, C=5000 high
    for (int b = 0; b < moses::kNumBands; ++b) {
        m.setBandThresholdDb(b, 0.f);   // threshold at 0 dBFS
        m.setBandRatio(b, 1.f);         // ratio 1:1 → no gain change at all
        m.setBandMakeupDb(b, 0.f);
        m.setBandAttackMs(b, 1.f);
        m.setBandReleaseMs(b, 1.f);
        m.setBandKill(b, false);
        m.setBandListen(b, false);
    }
    m.setStereoLink(true);
}

struct RampResult { int rampLenSamples; float maxDelta; float finalVal; };

// Warm up on DC, kill band 0 once, then capture the output tail and measure:
//   rampLenSamples = first sample index where level falls to ≤1% of steady,
//   maxDelta       = max per-sample |Δ| across the toggle (incl. step off steady),
//   finalVal       = last captured sample (should be ~0 once fully killed).
static RampResult measure(float fs) {
    constexpr int BLOCK = 16;
    MultibandCompressor m;
    m.prepare(fs, 2, (std::size_t)BLOCK);
    m.reset();
    configUnity(m);

    float dcL[BLOCK], dcR[BLOCK];
    for (int i = 0; i < BLOCK; ++i) { dcL[i] = 0.5f; dcR[i] = 0.5f; }
    float outL[BLOCK], outR[BLOCK];
    const float* in[2] = { dcL, dcR };
    float*      out[2] = { outL, outR };

    for (int i = 0; i < 128; ++i) m.process(in, out, BLOCK);  // settle biquads/env
    const float steady = outL[BLOCK - 1];                      // ≈ 0.5

    m.setBandKill(0, true);

    const float expR = 0.003f * fs;                            // expected ramp samples
    const int capBlocks = (int)(expR / BLOCK) + 8;
    std::vector<float> y;
    y.reserve((size_t)capBlocks * BLOCK);
    for (int blk = 0; blk < capBlocks; ++blk) {
        m.process(in, out, BLOCK);
        for (int i = 0; i < BLOCK; ++i) y.push_back(outL[i]);
    }

    float maxD = std::fabs(y[0] - steady);
    for (size_t i = 1; i < y.size(); ++i)
        maxD = std::max(maxD, std::fabs(y[i] - y[i - 1]));

    // Ramp length = first sample whose level has fallen to ≤1% of the steady
    // value. A RELATIVE threshold (not an absolute 1e-5) is deliberate: the
    // non-killed bands leave a tiny DC residual whose floor is sample-rate- and
    // settling-dependent (~2e-5 at 96 kHz before the crossover fully settles),
    // so an absolute floor would mis-measure the ramp end. 1% of steady (≈5e-3)
    // sits far above any residual yet is reached only at the very end of the
    // linear ramp, so this metric isolates the ramp duration itself.
    const float rampThresh = 0.01f * std::fabs(steady);
    int rampLen = (int)y.size();   // default: never crossed within the window
    for (size_t i = 0; i < y.size(); ++i)
        if (std::fabs(y[i]) <= rampThresh) { rampLen = (int)i; break; }

    return { rampLen, maxD, y.back() };
}

int main() {
    int fails = 0;
    auto check = [&](bool ok, const char* msg) {
        std::printf("  %s %s\n", ok ? "PASS" : "FAIL", msg);
        if (!ok) ++fails;
    };

    RampResult r48 = measure(48000.f);
    RampResult r96 = measure(96000.f);
    const float expR48 = 0.003f * 48000.f;  // 144
    const float expR96 = 0.003f * 96000.f;  // 288

    std::printf("48k: rampLen=%d (exp~%.0f) maxDelta=%.6f final=%.6g\n",
                r48.rampLenSamples, expR48, r48.maxDelta, r48.finalVal);
    std::printf("96k: rampLen=%d (exp~%.0f) maxDelta=%.6f final=%.6g\n",
                r96.rampLenSamples, expR96, r96.maxDelta, r96.finalVal);

    check(r48.maxDelta < 0.02f, "48k: kill toggle is click-free (tiny per-sample step)");
    check(r48.rampLenSamples >= (int)(expR48 * 0.9f) &&
          r48.rampLenSamples <= (int)(expR48 * 1.1f), "48k: ramp length ~3 ms");
    check(r48.finalVal < 1e-4f, "48k: band fully killed after ramp");

    check(r96.maxDelta < 0.02f, "96k: kill toggle is click-free");
    check(r96.rampLenSamples >= (int)(expR96 * 0.9f) &&
          r96.rampLenSamples <= (int)(expR96 * 1.1f),
          "96k: ramp length ~3 ms (sample count scales with fs)");

    const float ratio = (float)r96.rampLenSamples / (float)r48.rampLenSamples;
    check(ratio > 1.8f && ratio < 2.2f,
          "ramp wall-clock is sample-rate independent (96k/48k ≈ 2)");

    std::printf("native_moses_declick_test: %s\n", fails == 0 ? "PASS" : "FAIL");
    return fails == 0 ? 0 : 1;
}
