// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// native_master_dynamics_ctrl_test.cpp — verifies the 5 master-dynamics
// continuous params route through InputCore::setParam into the final
// MasterLimiter stage. The clip ceiling is the LAST stage in the graph, so a
// low ceiling must bound the master output regardless of upstream level.
//
// Compile & run (from repo root):
//   c++ -std=c++17 -I native-preamp -I native-preamp/dsp/freeverb \
//       -I native-preamp/dsp/sampletower \
//       native-preamp/dsp/freeverb/revmodel.cpp \
//       native-preamp/dsp/freeverb/comb.cpp \
//       native-preamp/dsp/freeverb/allpass.cpp \
//       native-preamp/dsp/sampletower/AudioFile.cpp \
//       tools/regression/native_master_dynamics_ctrl_test.cpp -o /tmp/mdtest && /tmp/mdtest
#include "InputCore.h"
#include "Params.h"
#include <cstdio>
#include <cmath>
#include <algorithm>

static float dbToLin(float db) { return std::pow(10.f, db / 20.f); }

int main() {
    constexpr float fs = 48000.f;
    constexpr unsigned BLK = 32;
    int failures = 0;
    auto check = [&](bool ok, const char* what) {
        std::printf(ok ? "ok:   %s\n" : "FAIL: %s\n", what);
        if (!ok) ++failures;
    };

    InputCore core;
    core.setSampleRate(fs);
    core.applyDefaults();
    core.loadSamples();           // gracefully handles missing config on host

    // Push the soft-clip ceiling down to -3 dBFS (norm 0.0 in the -3..0 range).
    core.pushParam(ParamMsg{ (uint16_t)ParamId::MASTER_CLIP_CEILING, 0.0f });

    float peak = 0.f; bool finite = true; unsigned phase = 0;
    for (int blk = 0; blk < 256; ++blk) {        // settle, then measure
        float a[BLK], b[BLK], c[BLK], d[BLK], oL[BLK], oR[BLK];
        for (unsigned i = 0; i < BLK; ++i, ++phase) {
            const float s = 4.0f * std::sin(2.f * float(M_PI) * 220.f * float(phase) / fs);
            a[i] = b[i] = c[i] = d[i] = s;
        }
        const float* in[4] = { a, b, c, d }; float* out[2] = { oL, oR };
        core.process(in, out, BLK);
        if (blk >= 200)
            for (unsigned i = 0; i < BLK; ++i) {
                finite &= std::isfinite(oL[i]) && std::isfinite(oR[i]);
                peak = std::max(peak, std::max(std::fabs(oL[i]), std::fabs(oR[i])));
            }
    }
    check(finite, "master output finite with low ceiling");
    check(peak <= dbToLin(-3.f) + 5e-3f, "MASTER_CLIP_CEILING=-3dB bounds master output");

    // Exercise the other four params at extremes (incl. knee 0 dB >= ceiling -3 dB).
    core.pushParam(ParamMsg{ (uint16_t)ParamId::MASTER_LIM_THRESHOLD, 0.0f });  // -12 dB
    core.pushParam(ParamMsg{ (uint16_t)ParamId::MASTER_LIM_ATTACK_MS, 0.0f });  // 0.1 ms
    core.pushParam(ParamMsg{ (uint16_t)ParamId::MASTER_LIM_RELEASE_MS, 1.0f }); // 500 ms
    core.pushParam(ParamMsg{ (uint16_t)ParamId::MASTER_CLIP_KNEE, 1.0f });      // 0 dB → guard
    bool finite2 = true; float peak2 = 0.f;
    for (int blk = 0; blk < 64; ++blk) {
        float a[BLK], b[BLK], c[BLK], d[BLK], oL[BLK], oR[BLK];
        for (unsigned i = 0; i < BLK; ++i, ++phase) {
            const float s = 4.0f * std::sin(2.f * float(M_PI) * 220.f * float(phase) / fs);
            a[i] = b[i] = c[i] = d[i] = s;
        }
        const float* in[4] = { a, b, c, d }; float* out[2] = { oL, oR };
        core.process(in, out, BLK);
        for (unsigned i = 0; i < BLK; ++i) {
            finite2 &= std::isfinite(oL[i]) && std::isfinite(oR[i]);
            peak2 = std::max(peak2, std::max(std::fabs(oL[i]), std::fabs(oR[i])));
        }
    }
    check(finite2, "all master-dynamics params at extremes → finite output");
    check(peak2 <= dbToLin(-3.f) + 5e-3f, "knee>=ceiling guard keeps master bounded");

    std::printf(failures ? "\n%d FAILURE(S)\n" : "\nALL PASS\n", failures);
    return failures ? 1 : 0;
}
