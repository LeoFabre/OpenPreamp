// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
#include <string>
#include <vector>
#include "PitchShifterContainer.hpp"   // pulls in GranularPitchShifter.hpp, FastMathLFO.hpp
#include "test_signal.hpp"

namespace harness {
// Stereo = one container per channel.
struct Engine { graindr::PitchShifterContainer c[2]; };

inline void prepare(Engine& e) {
    e.c[0].reset((float)testsig::kFs);
    e.c[1].reset((float)testsig::kFs);
}
inline const std::vector<std::string>& presetNames() {
    static const std::vector<std::string> n = {"analog", "digital", "analog_hot"};
    return n;
}
inline bool applyPreset(Engine& e, const std::string& p) {
    using namespace graindr;
    ToneType tone;
    bool hot = false;
    if      (p == "analog")     tone = ANALOG;
    else if (p == "digital")    tone = DIGITAL;
    else if (p == "analog_hot") { tone = ANALOG; hot = true; }   // tanh deep in saturation
    else return false;
    const float fb  = hot ? 95.f : 40.f;
    const float shm = hot ? 100.f : 20.f;
    for (int ch = 0; ch < 2; ++ch) {
        // Single granular line (PS2 removed). (grainSize_ms, pitchShift, fineTune,
        //  texture, strech, feedback, shimmer, shimmerHiCut_Hz, grainLoCut_Hz, playbackDir, toneType)
        e.c[ch].setPs1Parameters(50.f, -12.f, 0.f, 0.5f, 1.f, fb, shm, 8000.f, 20.f, FORWARD, tone);
        const float phase = (ch == 0) ? 0.f : 90.f;
        e.c[ch].setModParams(0.3f, 20.f, FastMathLFO::SIN, phase);
    }
    return true;
}
inline void render(Engine& e, const float* inL, const float* inR,
                   float* outL, float* outR, int n) {
    for (int i = 0; i < n; ++i) { outL[i] = inL[i]; outR[i] = inR[i]; }
    e.c[0].processBlock(outL, n);   // mono, in place, per channel
    e.c[1].processBlock(outR, n);
}
} // namespace harness
