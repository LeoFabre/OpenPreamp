// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// native_punch_all_test — PUNCH_ALL is an OVERRIDE of the per-input punch switches (2026-11-30).
//
//   1. Off (the default): bit-identical to an engine that never heard of it.
//   2. On, input A NOT punched on its own: A goes through the BigKnob exactly like an engine where
//      A's own punch switch is on (same level, same filtering).
//   3. Off again: A is back on its OWN switch (not punched), the per-input targets were untouched.
//   4. On, with A's own switch already on: no change (no double feed).
//
// The BigKnob is set to a 500 Hz Vintage HP step and A carries 100 Hz, so "punched" is a clear
// ~-20 dB-ish drop on the master, not a subtle difference.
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
constexpr float    kDb0 = 1.f;             // the send law's 0 dB (norm 1.0, send_gain::normToLin)

static void setup(InputCore& c)
{
    c.setSampleRate(kFs);
    c.applyDefaults();
    c.setParam(ParamId::BIGKNOB_FREQ, 0.5f);   // Vintage step 5 = 500 Hz HP
}

static void punchA(InputCore& c, bool on)
{
    c.setParam(ParamId::SENDS_A_G5, on ? 0.f : kDb0);
    c.setParam(ParamId::SENDS_A_G8, on ? kDb0 : 0.f);
}

// RMS of the master L over the last half of `seconds` of a 100 Hz tone on input A.
static double run(InputCore& c, float seconds)
{
    static unsigned t = 0;
    const unsigned n = (unsigned)(seconds * kFs);
    double acc = 0.0; unsigned cnt = 0;
    for (unsigned done = 0; done < n; done += kBlk) {
        float a[kBlk], z[kBlk] = {}, oL[kBlk], oR[kBlk];
        for (unsigned i = 0; i < kBlk; ++i) a[i] = 0.1f * std::sin(2.f * 3.14159265f * 100.f * (float)(t++) / kFs);
        float* out[2] = {oL, oR};
        c.process(a, a, z, z, z, z, out, kBlk);
        if (done >= n / 2) for (unsigned i = 0; i < kBlk; ++i) { acc += (double)oL[i] * oL[i]; ++cnt; }
    }
    return std::sqrt(acc / std::max(1u, cnt));
}

static double db(double a, double b) { return 20.0 * std::log10(a / b); }

int main()
{
    std::printf("native_punch_all_test\n");

    // 1. Off is bit-exact against an engine that never touched it (including an on/off round trip
    //    that has fully settled).
    {
        InputCore ref, rt;
        setup(ref); setup(rt);
        rt.setParam(ParamId::PUNCH_ALL, 1.f);
        rt.setParam(ParamId::PUNCH_ALL, 0.f);   // same block: the smoother never moved
        bool same = true;
        unsigned t = 0;
        for (unsigned b = 0; b < 3000 && same; ++b) {
            float in[kBlk], oa[2][kBlk], ob[2][kBlk];
            for (unsigned i = 0; i < kBlk; ++i) in[i] = 0.1f * std::sin(0.013f * (float)(t++));
            float* outA[2] = {oa[0], oa[1]}; float* outB[2] = {ob[0], ob[1]};
            ref.process(in, in, in, in, in, in, outA, kBlk);
            rt.process(in, in, in, in, in, in, outB, kBlk);
            for (unsigned i = 0; i < kBlk; ++i) same &= (oa[0][i] == ob[0][i] && oa[1][i] == ob[1][i]);
        }
        CHECK(same, "Punch All off: master bit-identical to an untouched engine");
    }

    InputCore dry;    setup(dry);
    InputCore solo;   setup(solo); punchA(solo, true);
    const double rDry = run(dry, 1.f), rSolo = run(solo, 1.f);
    std::printf("    A dry %.5f, A punched on its own %.5f (%.1f dB)\n", rDry, rSolo, db(rSolo, rDry));
    CHECK(db(rSolo, rDry) < -6.0, "sanity: the 500 Hz HP clearly cuts a punched 100 Hz tone");

    // 2./3. Override on, then off, with A's own switch OFF.
    {
        InputCore c; setup(c);
        c.setParam(ParamId::PUNCH_ALL, 1.f);
        const double on = run(c, 1.f);
        std::printf("    override on %.5f (%.2f dB vs solo)\n", on, db(on, rSolo));
        CHECK(std::fabs(db(on, rSolo)) < 0.1, "Punch All on: A sounds exactly like A punched on its own (< 0.1 dB)");
        c.setParam(ParamId::PUNCH_ALL, 0.f);
        const double off = run(c, 1.f);
        CHECK(std::fabs(db(off, rDry)) < 0.1, "Punch All off: A is back on its own switch, not punched (< 0.1 dB)");
    }

    // 4. Override on while A is already punched: no double feed.
    {
        InputCore c; setup(c); punchA(c, true);
        c.setParam(ParamId::PUNCH_ALL, 1.f);
        const double both = run(c, 1.f);
        CHECK(std::fabs(db(both, rSolo)) < 0.1, "Punch All on an already-punched input changes nothing (< 0.1 dB)");
    }

    std::printf(fails ? "=== FAILURES (%d) ===\n" : "=== ALL PASS (0 failures) ===\n", fails);
    return fails ? 1 : 0;
}
