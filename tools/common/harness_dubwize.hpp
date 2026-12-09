// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
#include <string>
#include <vector>
#include "DubwizeEngine.hpp"   // pulls in BitMod.hpp / Lfo.hpp transitively
#include "test_signal.hpp"

namespace harness {
using Engine = dubwize::DubwizeEngine;

inline void prepare(Engine& e) {
    e.prepare(testsig::kFs, testsig::kBlock);   // prepare() is also the reset
}
inline const std::vector<std::string>& presetNames() {
    static const std::vector<std::string> n = {"tape_analog", "bitmod", "filters", "fb_filt_bitmod"};
    return n;
}
inline bool applyPreset(Engine& e, const std::string& p) {
    using DE = dubwize::DubwizeEngine;
    if (p == "tape_analog") {
        DE::DelayParams dp;                       // defaults from the struct
        dp.time_ms = 300.f; dp.feedback_pct = 55.f;
        dp.toneType = DE::ToneType::Tape;
        dp.tapeDrive = 6.f; dp.tapeComp_pct = 50.f; dp.tapeAge_pct = 30.f; dp.tapeBias = 0.2f;
        dp.modRate_Hz = 0.5f; dp.modDepth_pct = 0.f; dp.modEnabled = false;   // keep loop time-invariant for null test
        dp.noiseEnabled = false; dp.crossFeed_pct = 20.f; dp.hold = false;
        dp.time2_ms = 300.f; dp.timeLink = true;
        DE::EffectsParams ep;
        ep.routing = DE::EffectsRouting::Loop;
        ep.filterEnabled = true;
        ep.lpfCutoff_Hz = 4000.f; ep.lpfQ_lin = 0.707f; ep.lpfPosition = DE::FilterPosition::PostBitmod;
        ep.hpfCutoff_Hz = 120.f;  ep.hpfQ_lin = 0.707f; ep.hpfPosition = DE::FilterPosition::PostBitmod;
        ep.bmEnabled = false;
        e.setDelayParameters(dp); e.setEffectsParameters(ep);
        return true;
    }
    if (p == "bitmod") {
        DE::DelayParams dp;
        dp.time_ms = 250.f; dp.feedback_pct = 40.f;
        dp.toneType = DE::ToneType::Digital;
        dp.noiseEnabled = false; dp.modEnabled = false;
        DE::EffectsParams ep;
        ep.routing = DE::EffectsRouting::Loop;
        ep.bmEnabled = true; ep.bmLevel_dB = -6.f;
        ep.bmOperation = dubwize::BitMod::Operation::Xor;
        ep.bmOperands = DE::BitModOperands::PostFxPostFx;
        e.setDelayParameters(dp); e.setEffectsParameters(ep);
        return true;
    }
    if (p == "filters") {
        // Digital tone (no tape) + active SVF LPF/HPF with tighter Q, to exercise
        // the in-loop filter coefficient path in isolation.
        DE::DelayParams dp;
        dp.time_ms = 280.f; dp.feedback_pct = 45.f;
        dp.toneType = DE::ToneType::Digital;
        dp.noiseEnabled = false; dp.modEnabled = false;
        DE::EffectsParams ep;
        ep.routing = DE::EffectsRouting::Loop;
        ep.filterEnabled = true;
        ep.lpfCutoff_Hz = 1200.f; ep.lpfQ_lin = 3.0f; ep.lpfPosition = DE::FilterPosition::Feedback;
        ep.hpfCutoff_Hz = 300.f;  ep.hpfQ_lin = 2.0f; ep.hpfPosition = DE::FilterPosition::Feedback;
        ep.bmEnabled = false;
        e.setDelayParameters(dp); e.setEffectsParameters(ep);
        return true;
    }
    if (p == "fb_filt_bitmod") {
        // Worst case for non-bit-identical feedback filters: Feedback-position
        // SVF lpf/hpf AND bitmod both on, so any filter difference recirculates
        // into the (extremely nonlinear) bitmod XOR on the next sample.
        DE::DelayParams dp;
        dp.time_ms = 280.f; dp.feedback_pct = 45.f;
        dp.toneType = DE::ToneType::Digital;
        dp.noiseEnabled = false; dp.modEnabled = false;
        DE::EffectsParams ep;
        ep.routing = DE::EffectsRouting::Loop;
        ep.filterEnabled = true;
        ep.lpfCutoff_Hz = 1200.f; ep.lpfQ_lin = 3.0f; ep.lpfPosition = DE::FilterPosition::Feedback;
        ep.hpfCutoff_Hz = 300.f;  ep.hpfQ_lin = 2.0f; ep.hpfPosition = DE::FilterPosition::Feedback;
        ep.bmEnabled = true; ep.bmLevel_dB = -6.f;
        ep.bmOperation = dubwize::BitMod::Operation::Xor;
        ep.bmOperands = DE::BitModOperands::PostFxPostFx;
        e.setDelayParameters(dp); e.setEffectsParameters(ep);
        return true;
    }
    return false;
}
inline void render(Engine& e, const float* inL, const float* inR,
                   float* outL, float* outR, int n) {
    for (int i = 0; i < n; ++i) { outL[i] = inL[i]; outR[i] = inR[i]; }
    float* buf[2] = { outL, outR };
    e.process(buf, 2, n);   // in place
}
} // namespace harness
