// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// Host sanity test — Phase 2, Task 5.
// Constructs InputCore, calls setSampleRate+applyDefaults+loadSamples, then drives a 1 kHz
// sine through all 4 inputs (via process) for 4096 samples.
// Full chain: 4 strips → BigKnob punch → Moses → subroar → Siren → Graindr → Dubwize echo → Freeverb reverb → SampleTower sampler → MasterEq.
// Asserts every output sample is finite and bounded (|y| < 10).
// loadSamples() gracefully handles missing config — sampler stays idle, test still passes.
//
// Compile & run (from repo root):
//   c++ -std=c++17 -I native-preamp -I native-preamp/dsp/freeverb \
//       -I native-preamp/dsp/sampletower \
//       native-preamp/dsp/freeverb/revmodel.cpp \
//       native-preamp/dsp/freeverb/comb.cpp \
//       native-preamp/dsp/freeverb/allpass.cpp \
//       native-preamp/dsp/sampletower/AudioFile.cpp \
//       tools/regression/native_graph_sanity.cpp -o /tmp/sane && /tmp/sane

#include "InputCore.h"
#include <cstdio>
#include <cmath>
#include <cassert>

int main() {
    constexpr float fs = 48000.f;
    constexpr unsigned N = 4096;
    constexpr unsigned BLOCK = 32;

    InputCore core;
    core.setSampleRate(fs);
    core.applyDefaults();
    // loadSamples() gracefully handles missing $HOME/SampleTower/samples_config.json
    // on the host dev machine — sampler stays idle, process() still runs cleanly.
    core.loadSamples();
    std::printf("native_graph_sanity: SampleTower slots loaded=%d (0 expected on host)\n", core.slotsLoaded());

    float outL[BLOCK], outR[BLOCK];
    unsigned failures = 0;
    float maxAbs = 0.f;

    for (unsigned offset = 0; offset < N; offset += BLOCK) {
        const unsigned blk = (offset + BLOCK <= N) ? BLOCK : N - offset;

        // Generate 1 kHz sine on all 4 inputs (0.5 amplitude)
        float a[BLOCK], b[BLOCK], c[BLOCK], d[BLOCK];
        for (unsigned i = 0; i < blk; ++i) {
            const float x = 0.5f * std::sin(2.f * float(M_PI) * 1000.f * float(offset + i) / fs);
            a[i] = x; b[i] = x; c[i] = x; d[i] = x;
        }

        const float* in[4] = { a, b, c, d };
        float* out[2] = { outL, outR };
        core.process(in, out, blk);

        for (unsigned i = 0; i < blk; ++i) {
            const float l = outL[i], r = outR[i];
            if (!std::isfinite(l) || !std::isfinite(r) || std::fabs(l) >= 10.f || std::fabs(r) >= 10.f) {
                ++failures;
                std::fprintf(stderr, "FAIL sample %u: outL=%.6f outR=%.6f\n", offset + i, l, r);
            }
            const float a_ = std::max(std::fabs(l), std::fabs(r));
            if (a_ > maxAbs) maxAbs = a_;
        }
    }

    std::printf("native_graph_sanity: %u samples, maxAbs=%.4f, failures=%u %s\n",
                N, maxAbs, failures, failures == 0 ? "PASS" : "FAIL");
    return failures == 0 ? 0 : 1;
}
