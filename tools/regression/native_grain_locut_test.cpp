// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// Behavioral test for the grain output low cut: a high low-cut frequency must
// attenuate low-frequency content in the grain wet relative to the 20 Hz default.
// Build: clang++ -std=c++17 -O2 -I native-preamp/dsp/graindr \
//        tools/regression/native_grain_locut_test.cpp -o /tmp/grain_locut && /tmp/grain_locut
#include "PitchShifterContainer.hpp"
#include <cassert>
#include <cstdio>
#include <cmath>
#include <vector>

static double rms_after(graindr::PitchShifterContainer& c, float freqHz, float fs, int n) {
    std::vector<float> buf(n);
    const float w = 2.0f * 3.14159265f * freqHz / fs;
    for (int i = 0; i < n; ++i) buf[i] = std::sin(w * i);
    c.processBlock(buf.data(), n);
    // measure the tail (skip the first half — grain latency / ramp).
    double acc = 0; int cnt = 0;
    for (int i = n / 2; i < n; ++i) { acc += (double)buf[i] * buf[i]; ++cnt; }
    return std::sqrt(acc / cnt);
}

int main() {
    const float fs = 48000.f;
    const int n = 24000;
    using namespace graindr;

    // Identity-ish settings (no pitch shift) so we mostly hear the input through the line.
    auto setup = [&](PitchShifterContainer& c, float loCutHz) {
        c.reset(fs);
        // (size, pitch, fine, texture, stretch, fb, shimmer, hiCut, loCut, dir, tone)
        c.setPs1Parameters(50.f, 0.f, 0.f, 0.5f, 1.f, 0.f, 0.f, 20000.f, loCutHz, FORWARD, DIGITAL);
    };

    // 60 Hz tone: with loCut at 20 Hz it passes; with loCut at 1500 Hz it is strongly cut.
    PitchShifterContainer low; setup(low, 20.f);
    double rmsOpen = rms_after(low, 60.f, fs, n);

    PitchShifterContainer high; setup(high, 1500.f);
    double rmsCut = rms_after(high, 60.f, fs, n);

    printf("60 Hz: loCut@20Hz rms=%.5f  loCut@1500Hz rms=%.5f\n", rmsOpen, rmsCut);
    assert(rmsCut < rmsOpen * 0.5); // high low-cut removes most of the 60 Hz energy
    printf("native_grain_locut_test: PASS\n");
    return 0;
}
