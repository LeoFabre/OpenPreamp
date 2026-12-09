// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
#include <string>
#include <vector>
#include <cmath>
#include "Sampler.hpp"          // namespace st; pulls in SampleVoice.hpp
#include "test_signal.hpp"

namespace harness {
using Engine = st::Sampler;

inline void prepare(Engine& e) {
    e.setHostSampleRate(testsig::kFs);
}
inline const std::vector<std::string>& presetNames() {
    static const std::vector<std::string> n = {"multi_voice"};
    return n;
}
// 0.5 s decaying sine at `freq`, duplicated into 2 channels.
inline std::vector<std::vector<float>> synthSample(float freq) {
    const int len = (int)(0.5 * testsig::kFs);
    std::vector<float> mono((std::size_t)len);
    for (int i = 0; i < len; ++i) {
        const double t = double(i) / testsig::kFs;
        const float env = std::exp(-3.0f * (float)t);
        mono[(std::size_t)i] = env * (float)std::sin(2.0 * M_PI * freq * t) * 0.5f;
    }
    return std::vector<std::vector<float>>(2, mono);
}
inline bool applyPreset(Engine& e, const std::string& p) {
    if (p != "multi_voice") return false;
    const float freqs[3]  = {220.f, 330.f, 440.f};
    const float speeds[3] = {1.0f, 1.5f, 0.75f};
    for (int slot = 0; slot < 3; ++slot) {
        e.loadSlot(slot, synthSample(freqs[slot]), testsig::kFs);
        e.setLoopingForSlot(slot, true);            // loop so voices play the whole render
        e.voice(slot).setSpeed(speeds[slot]);       // pitch via resample ratio
        e.noteOn(st::Sampler::kBaseNote + slot);    // note 60+slot triggers slot
    }
    return true;
}
inline void render(Engine& e, const float* /*inL*/, const float* /*inR*/,
                   float* outL, float* outR, int n) {
    for (int i = 0; i < n; ++i) { outL[i] = 0.f; outR[i] = 0.f; }  // render() is additive
    e.render(outL, outR, (uint32_t)n);
}
} // namespace harness
