// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
#include <string>
#include <vector>
#include "BigKnobDsp.hpp"   // resolved via -I plugins/bigknob-dpf/dsp
#include "test_signal.hpp"

namespace harness {
using Engine = bigknob::BigKnobDsp;

inline void prepare(Engine& e) {
    e.init(testsig::kFs);
}

inline const std::vector<std::string>& presetNames() {
    // hp_step_color = full path (SVF + 2 one-poles + colour, Impedance);
    // hp_clean = colour-bypass fast path; lp_color = LP mirror + colour.
    static const std::vector<std::string> n = {"hp_step_color", "hp_clean", "lp_color"};
    return n;
}

inline bool applyPreset(Engine& e, const std::string& p) {
    bigknob::BigKnobParams bp;
    if (p == "hp_step_color") {
        bp.lp=false; bp.freqHz=1000.f; bp.step=true;  bp.reso=0.5f; bp.impedance=true;  bp.color=0.5f; bp.gainDb=3.f;
    } else if (p == "hp_clean") {
        bp.lp=false; bp.freqHz=1200.f; bp.step=false; bp.reso=0.3f; bp.impedance=false; bp.color=0.0f; bp.gainDb=0.f;
    } else if (p == "lp_color") {
        bp.lp=true;  bp.freqHz=800.f;  bp.step=true;  bp.reso=0.7f; bp.impedance=true;  bp.color=0.8f; bp.gainDb=-2.f;
    } else {
        return false;
    }
    e.setParams(bp);
    e.reset();
    return true;
}

inline void render(Engine& e, const float* inL, const float* inR,
                   float* outL, float* outR, int n) {
    e.process(inL, inR, outL, outR, (uint32_t)n);
}
} // namespace harness
