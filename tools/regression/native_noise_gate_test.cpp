// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// native_noise_gate_test — the input noise gates through the WHOLE engine (story 2.4, FR-33).
//
//   1. OFF (the default) is bit-exact: an engine whose gate params were never touched and one
//      where every gate was enabled, tuned and disabled again give identical master output.
//   2. ON, input C alone fed a quiet tone under the threshold: the master goes silent (the gate
//      closes before the strip, so nothing of C reaches the bus).
//   3. ON, the same tone above the threshold: it passes, at the level the gate-off engine gives.
//   4. A/B stereo linked: the gate on A opens for a quiet right side when the left is loud.
//
// Build like every native_* test (tools/crossbuild/build-tests.sh, or clang++ natively with the
// same -I and the freeverb/sampletower sources).
#include "InputCore.h"
#include "Params.h"
#include <cmath>
#include <cstdio>

static int fails = 0;
#define CHECK(c, msg) do { if (!(c)) { std::printf("  [FAIL] %s\n", msg); ++fails; } else std::printf("  [PASS] %s\n", msg); } while (0)

constexpr float    kFs = 48000.f;
constexpr unsigned kBlk = 16;

static void set(InputCore& core, ParamId id, float norm) { core.setParam(id, norm); }

static float dbNorm(float db) { return (db + 80.f) / 80.f; }   // threshold law: -80..0 dB

// Runs `seconds` with the given per-input amplitudes (sine 200 Hz; A/B right side may differ)
// and returns the master RMS over the last quarter.
static double run(InputCore& core, float aL, float aR, float c, float seconds, float* firstBlock = nullptr)
{
    const unsigned n = (unsigned)(seconds * kFs);
    double acc = 0.0; unsigned cnt = 0;
    static unsigned t = 0;
    for (unsigned done = 0; done < n; done += kBlk) {
        float inAL[kBlk], inAR[kBlk], z[kBlk] = {}, inC[kBlk], oL[kBlk], oR[kBlk];
        for (unsigned i = 0; i < kBlk; ++i) {
            const float s = std::sin(2.f * 3.14159265f * 200.f * (float)(t++) / kFs);
            inAL[i] = aL * s; inAR[i] = aR * s; inC[i] = c * s;
        }
        float* out[2] = {oL, oR};
        core.process(inAL, inAR, z, z, inC, z, out, kBlk);
        if (firstBlock && done == 0) for (unsigned i = 0; i < kBlk; ++i) firstBlock[i] = oL[i];
        if (done >= n * 3 / 4) for (unsigned i = 0; i < kBlk; ++i) { acc += (double)oL[i] * oL[i]; ++cnt; }
    }
    return std::sqrt(acc / std::max(1u, cnt));
}

int main()
{
    std::printf("native_noise_gate_test\n");

    // 1. OFF is bit-exact, including after an enable/tune/disable round trip.
    {
        InputCore ref, toggled;
        for (auto* c : {&ref, &toggled}) { c->setSampleRate(kFs); c->applyDefaults(); }
        const ParamId en[4] = {ParamId::GATE_A_ENABLED, ParamId::GATE_B_ENABLED, ParamId::GATE_C_ENABLED, ParamId::GATE_D_ENABLED};
        for (auto id : en) set(toggled, id, 1.f);
        set(toggled, ParamId::GATE_C_THRESHOLD, dbNorm(-20.f));
        set(toggled, ParamId::GATE_C_RELEASE, 0.2f);
        for (auto id : en) set(toggled, id, 0.f);
        bool same = true;
        unsigned t = 0;
        for (unsigned b = 0; b < 3000 && same; ++b) {
            float in[kBlk], oa[2][kBlk], ob[2][kBlk];
            for (unsigned i = 0; i < kBlk; ++i) in[i] = 0.1f * std::sin(0.02f * (float)(t++));
            float* outA[2] = {oa[0], oa[1]}; float* outB[2] = {ob[0], ob[1]};
            ref.process(in, in, in, in, in, in, outA, kBlk);
            toggled.process(in, in, in, in, in, in, outB, kBlk);
            for (unsigned i = 0; i < kBlk; ++i) same &= (oa[0][i] == ob[0][i] && oa[1][i] == ob[1][i]);
        }
        CHECK(same, "gates off (after an on/tune/off round trip): master bit-identical to an untouched engine");
    }

    // Reference level of C alone through the engine, gate off.
    InputCore off; off.setSampleRate(kFs); off.applyDefaults();
    const double refQuiet = run(off, 0.f, 0.f, 0.003f, 1.f);   // ~ -50 dBFS peak
    const double refLoud  = run(off, 0.f, 0.f, 0.1f, 1.f);     // -20 dBFS peak
    CHECK(refQuiet > 0.0 && refLoud > 0.0, "input C reaches the master with the gate off");

    // 2. and 3. Gate on C, threshold -40 dB.
    {
        InputCore core; core.setSampleRate(kFs); core.applyDefaults();
        set(core, ParamId::GATE_C_ENABLED, 1.f);
        set(core, ParamId::GATE_C_THRESHOLD, dbNorm(-40.f));
        const double quiet = run(core, 0.f, 0.f, 0.003f, 2.f);
        CHECK(quiet < refQuiet * 1e-3, "a tone under the threshold is gated out of the master (>= 60 dB down)");
        const double loud = run(core, 0.f, 0.f, 0.1f, 1.f);
        CHECK(std::fabs(20.0 * std::log10(loud / refLoud)) < 0.1, "a tone over the threshold passes at the gate-off level (< 0.1 dB)");
    }

    // 4. Stereo link on A: loud left, quiet right -> right is NOT gated.
    {
        InputCore core; core.setSampleRate(kFs); core.applyDefaults();
        set(core, ParamId::GATE_A_ENABLED, 1.f);
        set(core, ParamId::GATE_A_THRESHOLD, dbNorm(-40.f));
        InputCore ref; ref.setSampleRate(kFs); ref.applyDefaults();
        const double g = run(core, 0.1f, 0.001f, 0.f, 1.f);
        const double r = run(ref,  0.1f, 0.001f, 0.f, 1.f);
        CHECK(std::fabs(20.0 * std::log10(g / r)) < 0.1, "A is stereo-linked: a loud left keeps the quiet right open");
    }

    std::printf(fails ? "=== FAILURES (%d) ===\n" : "=== ALL PASS (0 failures) ===\n", fails);
    return fails ? 1 : 0;
}
