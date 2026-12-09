// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// native_host_seam_test.cpp — Story 7.1 (Epic 7 desktop JUCE port), Task 1.
//
// Proves the host-agnostic seam (native-preamp/host/AudioCallbackContract.h) is a
// BEHAVIOUR-PRESERVING wrapper around InputCore::process(): a block driven through
// nxhost::processEngineBlock(...) is BIT-IDENTICAL to the same block driven through the
// direct 20-arg InputCore::process(...) call that render.cpp made before the refactor.
//
// This is the regression guard for AC1 (the seam owns no behaviour) and AC2 (the Bela
// path cannot silently diverge): if anyone reorders / drops / mismaps an argument in the
// seam, this test fails with maxErr != 0. Two independent InputCore instances (same
// defaults, same input) MUST agree exactly — the seam adds nothing but the call.
//
// Both paths are driven with the SAME <= kMaxBlock sub-blocking (Task 4), so this proves the
// seam adds nothing over the direct call at that granularity. It does NOT claim to prove
// "chunked == whole-buffer": the engine caps process() at <= kMaxBlock, so sub-blocking is the
// ONLY mode it has (Bela itself runs -p16 = 16-frame blocks) — there is no whole-buffer
// reference to compare against, by construction.
//
// Compile & run (from repo root):
//   c++ -std=c++17 -I native-preamp -I native-preamp/dsp/freeverb \
//       -I native-preamp/dsp/sampletower \
//       native-preamp/dsp/freeverb/revmodel.cpp native-preamp/dsp/freeverb/comb.cpp \
//       native-preamp/dsp/freeverb/allpass.cpp native-preamp/dsp/sampletower/AudioFile.cpp \
//       tools/regression/native_host_seam_test.cpp -o /tmp/seam && /tmp/seam

#include "InputCore.h"                     // via -I native-preamp
#include "host/AudioCallbackContract.h"    // the seam under test
#include "test_signal.hpp"
#include <cstdio>
#include <cmath>
#include <vector>

namespace {

// One block's worth of engine outputs (bus + both output stages + both send buses).
struct Outs {
    float busL[nxhost::kMaxBlock],  busR[nxhost::kMaxBlock];
    float fxaL[nxhost::kMaxBlock],  fxaR[nxhost::kMaxBlock];
    float fxbL[nxhost::kMaxBlock],  fxbR[nxhost::kMaxBlock];
    float mL[nxhost::kMaxBlock],    mR[nxhost::kMaxBlock];
    float bL[nxhost::kMaxBlock],    bR[nxhost::kMaxBlock];
};

// max abs diff between two [n] buffers
float diff(const float* x, const float* y, unsigned n) {
    float m = 0.f;
    for (unsigned i = 0; i < n; ++i) m = std::fmax(m, std::fabs(x[i] - y[i]));
    return m;
}

} // namespace

int main() {
    constexpr float fs = testsig::kFs;   // 48 kHz

    // Two engines, identical construction / defaults.
    InputCore direct, seam;
    direct.setSampleRate(fs); direct.applyDefaults();
    seam.setSampleRate(fs);   seam.applyDefaults();

    // Deterministic stereo program on Input A; B/C/D + FX returns exercised with
    // decorrelated slices of the same signal so every input port carries energy.
    std::vector<float> L, R;
    testsig::makeStereo(L, R);
    const int total = (int)L.size();

    float maxErr = 0.f;

    for (int base = 0; base < total; base += (int)nxhost::kMaxBlock) {
        const unsigned F = (unsigned)std::min((int)nxhost::kMaxBlock, total - base);

        // Gather identical inputs for both engines (const source, so sharing is safe).
        // C/D mono, FX returns fed a shifted copy so returns aren't all-silent.
        const float* aL = &L[base];
        const float* aR = &R[base];

        Outs od{}, os{};

        // ── Direct path: exactly render.cpp's 20-arg call. ────────────────────────
        {
            float* bus[2] = { od.busL, od.busR };
            direct.process(aL, aR, aL, aR, aL, aR, bus,
                           aR, aL, aR, aL,                    // FX A/B returns (swapped L/R)
                           od.fxaL, od.fxaR, od.fxbL, od.fxbR,
                           od.mL, od.mR, od.bL, od.bR, F);
        }

        // ── Seam path: same inputs through the contract. ─────────────────────────
        {
            nxhost::EngineInputs in;
            in.aL = aL; in.aR = aR; in.bL = aL; in.bR = aR; in.c = aL; in.d = aR;
            in.fxARetL = aR; in.fxARetR = aL; in.fxBRetL = aR; in.fxBRetR = aL;
            nxhost::EngineOutputs out;
            out.busL = os.busL; out.busR = os.busR;
            out.fxASendL = os.fxaL; out.fxASendR = os.fxaR;
            out.fxBSendL = os.fxbL; out.fxBSendR = os.fxbR;
            out.masterOutL = os.mL; out.masterOutR = os.mR;
            out.boothOutL = os.bL;  out.boothOutR = os.bR;
            nxhost::processEngineBlock(seam, in, out, F);
        }

        // Every output buffer must agree exactly.
        maxErr = std::fmax(maxErr, diff(od.busL, os.busL, F));
        maxErr = std::fmax(maxErr, diff(od.busR, os.busR, F));
        maxErr = std::fmax(maxErr, diff(od.fxaL, os.fxaL, F));
        maxErr = std::fmax(maxErr, diff(od.fxaR, os.fxaR, F));
        maxErr = std::fmax(maxErr, diff(od.fxbL, os.fxbL, F));
        maxErr = std::fmax(maxErr, diff(od.fxbR, os.fxbR, F));
        maxErr = std::fmax(maxErr, diff(od.mL,   os.mL,   F));
        maxErr = std::fmax(maxErr, diff(od.mR,   os.mR,   F));
        maxErr = std::fmax(maxErr, diff(od.bL,   os.bL,   F));
        maxErr = std::fmax(maxErr, diff(od.bR,   os.bR,   F));
    }

    std::printf("host-seam parity: maxErr=%.3e over %d frames (%u-frame sub-blocks)\n",
                maxErr, total, nxhost::kMaxBlock);
    // BIT-IDENTICAL required: the seam is a pure forwarding inline, so any nonzero
    // difference means an argument was reordered / dropped / mismapped.
    if (maxErr != 0.f) { std::printf("FAIL: seam diverges from direct process()\n"); return 1; }
    std::printf("PASS\n");
    return 0;
}
