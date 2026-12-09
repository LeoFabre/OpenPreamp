// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// native_fx_hf_test.cpp — regression guard for the wet-return HF artifact.
//
// Bug (fixed): echoStrip_ / verbOutStrip_ were single mono Strip instances
// processed as .process(L) then .process(R) on the SAME instance, sharing the
// biquad recurrence state across the two decorrelated channels. The per-block
// state swap injected a discontinuity that generated a strong 2nd harmonic +
// a block-rate IMD ladder — the audible "bit-crush in the highs" on the reverb
// and delay returns. Fix = one Strip instance per channel (separate state).
//
// This test feeds a pure 7 kHz tone into the isolated delay and reverb returns
// and measures the 2nd-harmonic (14 kHz) level relative to the fundamental via
// Goertzel single-bin power. A linear wet path must produce NO 14 kHz energy;
// the bug put it at ~ -67 dB. We assert < -120 dB (huge margin; pre-fix fails).
//
// Build (from repo root):
//   c++ -std=c++17 -O2 -I native-preamp -I native-preamp/dsp/freeverb \
//       -I native-preamp/dsp/sampletower \
//       native-preamp/dsp/freeverb/revmodel.cpp native-preamp/dsp/freeverb/comb.cpp \
//       native-preamp/dsp/freeverb/allpass.cpp native-preamp/dsp/sampletower/AudioFile.cpp \
//       tools/regression/native_fx_hf_test.cpp -o /tmp/fx_hf && /tmp/fx_hf
#include "InputCore.h"
#include "Params.h"
#include <vector>
#include <cmath>
#include <cstdio>

static constexpr float FS = 48000.f;
static constexpr int   BL = 32;

// Goertzel power at frequency hz over buf (Hann-windowed for low leakage).
static double goertzel(const std::vector<float>& buf, int from, int n, double hz) {
    const double w = 2.0 * M_PI * hz / FS;
    const double c = 2.0 * std::cos(w);
    double s0 = 0, s1 = 0, s2 = 0;
    for (int i = 0; i < n; ++i) {
        const double win = 0.5 - 0.5 * std::cos(2.0 * M_PI * i / (n - 1));
        s0 = win * buf[from + i] + c * s1 - s2;
        s2 = s1; s1 = s0;
    }
    return s1 * s1 + s2 * s2 - c * s1 * s2; // |X(hz)|^2 (unnormalized)
}

static bool runMode(const char* name, ParamId onSlot) {
    InputCore core;
    core.setSampleRate(FS);
    core.applyDefaults();
    core.loadSamples();
    // Kill dry on all inputs, open the target send on input_a at 0 dB.
    for (ParamId g5 : {ParamId::SENDS_A_G5, ParamId::SENDS_B_G5,
                       ParamId::SENDS_C_G5, ParamId::SENDS_D_G5})
        core.setParam(g5, 0.f);
    core.setParam(onSlot, 5.f / 6.f);

    const int total = (int)(6.0 * FS);
    std::vector<float> out(total, 0.f);
    float a[BL], z[BL] = {0};
    int off = 0;
    auto block = [&](int n, bool capture) {
        for (int i = 0; i < n; ++i)
            a[i] = capture ? 0.2f * (float)std::sin(2.0 * M_PI * 7000.0 * (off + i) / FS) : 0.f;
        const float* in[4] = { capture ? a : z, z, z, z };
        float oL[BL], oR[BL]; float* o[2] = { oL, oR };
        core.process(in, o, (unsigned)n);
        if (capture) for (int i = 0; i < n; ++i) out[off + i] = 0.5f * (oL[i] + oR[i]);
        off += n;
    };
    // 0.5 s settle (silence) then the tone for the rest.
    for (int s = 0; s < (int)(0.5 * FS) / BL; ++s) block(BL, false);
    off = 0;
    for (int p = 0; p < total; p += BL) block(std::min(BL, total - p), true);

    // Steady-state window 3..5 s.
    const int from = (int)(3.0 * FS), n = (int)(2.0 * FS);
    const double pFund = goertzel(out, from, n, 7000.0);
    const double pH2   = goertzel(out, from, n, 14000.0);
    const double h2_db = 10.0 * std::log10((pH2 + 1e-30) / (pFund + 1e-30));
    const bool ok = h2_db < -120.0;
    std::printf("  %-7s  H2/fund = %7.1f dB   %s\n", name, h2_db, ok ? "PASS" : "FAIL");
    return ok;
}

int main() {
    std::printf("=== native_fx_hf_test: wet-return 2nd-harmonic guard (7 kHz in) ===\n");
    bool ok = true;
    ok &= runMode("delay",  ParamId::SENDS_A_G1); // slot1 = echo
    ok &= runMode("reverb", ParamId::SENDS_A_G4); // slot4 = verb
    std::printf("native_fx_hf_test: %s\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
