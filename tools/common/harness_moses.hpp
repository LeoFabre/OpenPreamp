// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
#include <string>
#include <vector>
#include "MultibandCompressor.hpp"   // resolved via -I plugins/<tree>/dsp
#include "test_signal.hpp"

namespace harness {
using Engine = moses::MultibandCompressor;

inline void prepare(Engine& e) {
    e.prepare((float)testsig::kFs, 2, (std::size_t)testsig::kBlock);
    e.reset();
}
inline const std::vector<std::string>& presetNames() {
    static const std::vector<std::string> n = {"all_bands_comp", "gentle"};
    return n;
}
inline bool applyPreset(Engine& e, const std::string& p) {
    if (p == "all_bands_comp") {
        e.setCrossovers(120.f, 800.f, 5000.f);
        for (int b = 0; b < moses::kNumBands; ++b) {
            e.setBandThresholdDb(b, -30.f); e.setBandRatio(b, 4.f);
            e.setBandAttackMs(b, 5.f);  e.setBandReleaseMs(b, 80.f);
            e.setBandMakeupDb(b, 0.f);
        }
        e.setStereoLink(true);
        return true;
    }
    if (p == "gentle") {
        e.setCrossovers(120.f, 800.f, 5000.f);
        for (int b = 0; b < moses::kNumBands; ++b) {
            e.setBandThresholdDb(b, -12.f); e.setBandRatio(b, 2.f);
            e.setBandAttackMs(b, 20.f); e.setBandReleaseMs(b, 150.f);
            e.setBandMakeupDb(b, 0.f);
        }
        e.setStereoLink(true);
        return true;
    }
    return false;
}
inline void render(Engine& e, const float* inL, const float* inR,
                   float* outL, float* outR, int n) {
    const float* ins[2]  = { inL, inR };
    float*       outs[2] = { outL, outR };
    e.process(ins, outs, (std::size_t)n);
}
} // namespace harness
