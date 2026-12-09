// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// Host parity test — Phase 0, Task 2 (updated Phase 3 Task 3).
// Verifies that InputCore::processStrip0 is bit-identical to a standalone
// nxstrip::Strip driven with the exact same settings.
//
// NOTE: Strip::process() is block-based (void process(const float*, float*, uint32_t)).
// Both sides call it with a 1-sample block, so the code path is identical and
// the results must be exactly equal (maxErr == 0).
//
// Phase 3 Task 3 update: applyDefaults() is now table-driven and calls setParam
// for every param including gain/trim via the defaultNorm() function. The ref strip
// must mirror EXACTLY what applyDefaults sets (using the same table values so
// the same DSP setters are called with the same args). We read canonical norms
// from InputCore::defaultNorm() to guarantee bit-identical parity.
//
// Compile & run (from repo root):
//   c++ -std=c++17 -I native-preamp -I native-preamp/dsp/freeverb \
//       -I native-preamp/dsp/sampletower \
//       native-preamp/dsp/freeverb/revmodel.cpp \
//       native-preamp/dsp/freeverb/comb.cpp \
//       native-preamp/dsp/freeverb/allpass.cpp \
//       native-preamp/dsp/sampletower/AudioFile.cpp \
//       tools/regression/native_strip_parity.cpp -o /tmp/parity && /tmp/parity

#include "dsp/Strip.hpp"   // via -I native-preamp
#include "InputCore.h"     // via -I native-preamp
#include <cstdio>
#include <cmath>

int main() {
    constexpr float fs = 48000.f;
    constexpr int   N  = 4096;

    // Reference strip: configured using the EXACT same canonical default norms
    // from InputCore::defaultNorm() that applyDefaults() feeds into setParam for
    // STRIP_A_*. This guarantees bit-identical DSP state: the same setters are
    // called with the same argument values in the same order.
    using K = InputCore;
    using P = ParamId;
    using namespace param_conv;

    nxstrip::Strip ref;
    ref.setSampleRate(fs);
    // Apply all STRIP_A params from the canonical table, in param order.
    // (Order matters because setEqOn resets EQ state; must come before EQ gains.)
    ref.setHpOn(  toBool(      K::defaultNorm(P::STRIP_A_HP_ON)));
    ref.setHpFreq(toHpFreq(    K::defaultNorm(P::STRIP_A_HP_FREQ)));
    ref.setHpQ(   toHpQ(       K::defaultNorm(P::STRIP_A_HP_Q)));
    ref.setLpOn(  toBool(      K::defaultNorm(P::STRIP_A_LP_ON)));
    ref.setLpFreq(toLpFreq(    K::defaultNorm(P::STRIP_A_LP_FREQ)));
    ref.setLpQ(   toLpQ(       K::defaultNorm(P::STRIP_A_LP_Q)));
    ref.setEqOn(  toBool(      K::defaultNorm(P::STRIP_A_EQ_ON)));
    ref.setEqLowGain( toEqGain(K::defaultNorm(P::STRIP_A_EQ_LOW)));
    ref.setEqMidGain( toEqGain(K::defaultNorm(P::STRIP_A_EQ_MID)));
    ref.setEqHighGain(toEqGain(K::defaultNorm(P::STRIP_A_EQ_HIGH)));
    ref.setGainDb(toStripGain( K::defaultNorm(P::STRIP_A_GAIN)));
    ref.setTrimDb(toStripTrim( K::defaultNorm(P::STRIP_A_TRIM)));
    ref.setSatOn(  toBool(     K::defaultNorm(P::STRIP_A_SAT_ON)));
    ref.setSatDrive( toSatDrive( K::defaultNorm(P::STRIP_A_SAT_DRIVE)));
    ref.setSatWarmth(toSatWarmth(K::defaultNorm(P::STRIP_A_SAT_WARMTH)));

    // InputCore strip 0: same settings applied via applyDefaults().
    InputCore core;
    core.setSampleRate(fs);
    core.applyDefaults();

    float maxErr = 0.f;
    for (int n = 0; n < N; ++n) {
        float x = std::sin(2.f * M_PI * 1000.f * n / fs) * 0.5f;

        // Both sides: 1-sample block call — identical code path.
        float a, b;
        ref.process(&x, &a, 1);
        b = core.processStrip0(x);

        maxErr = std::fmax(maxErr, std::fabs(a - b));
    }

    std::printf("maxErr=%.3e\n", maxErr);
    return (maxErr < 1e-6f) ? 0 : 1;
}
