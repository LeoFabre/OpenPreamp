// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// tools/regression/bigknob_response_test.cpp
// Host magnitude-response checks for the redesigned BigKnob. Compile against the
// native engine DSP (the source of truth), NOT the DPF submodule copy.
#include "BigKnobDsp.hpp"            // -I native-preamp/dsp
#include <cmath>
#include <cstdio>
#include <vector>

using namespace bigknob;
static constexpr float kFs = 48000.f;
static constexpr float kPi2 = 6.28318530717958647692f;

// Steady-state gain (dB) of the filter at frequency f, for the given params.
static float gainDb(BigKnobParams p, float f) {
    BigKnobDsp e; e.init(kFs); e.setParams(p); e.reset();
    const int warm = 16384, meas = 16384;
    std::vector<float> in(warm + meas), oL(warm + meas), oR(warm + meas);
    for (int i = 0; i < warm + meas; ++i) in[i] = std::sin(kPi2 * f * i / kFs);
    e.process(in.data(), in.data(), oL.data(), oR.data(), (uint32_t)(warm + meas));
    double so = 0, si = 0;
    for (int i = warm; i < warm + meas; ++i) { so += double(oL[i]) * oL[i]; si += double(in[i]) * in[i]; }
    return 10.f * std::log10(float(so / si));
}

static int g_fail = 0;
static void near(const char* name, float got, float want, float tolDb) {
    bool ok = std::fabs(got - want) <= tolDb;
    std::printf("%-40s got=%+6.2f want=%+6.2f tol=%.1f  %s\n",
                name, got, want, tolDb, ok ? "OK" : "FAIL");
    if (!ok) ++g_fail;
}

// --- Scalar/NEON parity: run a deterministic pseudo-random stereo signal
// through the active processSlice path (NEON here on arm64, scalar when
// __ARM_NEON is undefined) and print a high-precision checksum per config.
// Build both ways and diff the checksums (gate: per-config rel diff < 1e-5).
static double parityChecksum(const char* name, BigKnobParams p) {
    BigKnobDsp e; e.init(kFs); e.setParams(p); e.reset();
    const int N = 4096;
    std::vector<float> iL(N), iR(N), oL(N), oR(N);
    for (int i = 0; i < N; ++i) {
        const float t = float(i);
        iL[i] = 0.5f*std::sin(kPi2*220.f*t/kFs + 0.3f)
              + 0.3f*std::sin(kPi2*1300.f*t/kFs + 1.1f)
              + 0.2f*std::sin(kPi2*5700.f*t/kFs + 2.4f);
        iR[i] = 0.45f*std::sin(kPi2*330.f*t/kFs + 0.7f)
              + 0.35f*std::sin(kPi2*990.f*t/kFs + 1.9f)
              + 0.18f*std::sin(kPi2*4100.f*t/kFs + 0.05f);
    }
    e.process(iL.data(), iR.data(), oL.data(), oR.data(), (uint32_t)N);
    double sum = 0;
    for (int i = 0; i < N; ++i) sum += std::fabs(double(oL[i])) + std::fabs(double(oR[i]));
    std::printf("PARITY %-28s sum=%.9e\n", name, sum);
    return sum;
}

int main() {
    BigKnobParams p;
    p.mode = FilterMode::VintageHP;   // defined in Task 3
    // Vintage now selects the step via the raw norm `sweep`, evenly spaced:
    // sweep 0 = OFF, step i (0-based) = (i+1)/kNumSteps. 100 Hz = step 1 → 0.2.
    p.sweep = 0.2f; p.reso = 1.0f; p.color = 0.f; p.gainDb = 0.f;

    // §3.1: plateau floor at 100 Hz step ≈ -10.5 dB, measured well below cutoff (40 Hz).
    near("vintage floor 100Hz @ 40Hz", gainDb(p, 40.f), -10.5f, 1.5f);

    // §3.2 peak at cutoff (100 Hz step), reso=1.0 → ~+32 dB (tolerance wide; tune Q const).
    near("vintage peak 100Hz @ 100Hz", gainDb(p, 100.f), 32.f, 4.0f);
    // §3.1 floor valley: 3k step ≈ -5 dB (measure at 800 Hz, below corner, above notch skirt).
    { BigKnobParams q=p; q.sweep=0.8f; near("vintage floor 3k @ 800Hz", gainDb(q,800.f), -5.f, 2.0f); }
    // §3.3 notch only at 7.5k: dip near -30 dB at 3 kHz; absent (just the -11 floor) at 5k.
    { BigKnobParams q=p; q.sweep=1.0f; near("vintage notch 7.5k @ 3k", gainDb(q,3000.f), -30.f, 4.0f); }
    { BigKnobParams q=p; q.sweep=0.9f; near("vintage no-notch 5k @ 3k", gainDb(q,3000.f), -11.f, 3.0f); }

    // Vintage OFF (sweep=0): true pass-through — ignores reso/color/gain, flat at any freq.
    { BigKnobParams q; q.mode=FilterMode::VintageHP; q.sweep=0.0f; q.reso=1.0f; q.color=0.5f; q.gainDb=6.0f;
      near("vintage OFF passthrough @ 200", gainDb(q, 200.f), 0.f, 0.5f);
      near("vintage OFF passthrough @ 5k",  gainDb(q, 5000.f), 0.f, 0.5f); }

    // Isolated peaking-cut biquad: -12 dB @ 3 kHz, Q=1.2 → ~-12 dB at center, ~0 dB at 300 Hz.
    {
        PeakCoeffs pc; pc.set(3000.f, 1.2f, -12.f, kFs);
        auto bell = [&](float f){
            PeakState ps; ps.reset();
            const int warm=8192, meas=8192; double so=0,si=0;
            for (int i=0;i<warm+meas;++i){ float x=std::sin(kPi2*f*i/kFs); float y=ps.process(x,pc);
                if(i>=warm){ so+=double(y)*y; si+=double(x)*x; } }
            return 10.f*std::log10(float(so/si));
        };
        near("peak-cut @3k center", bell(3000.f), -12.f, 1.0f);
        near("peak-cut @300 (skirt)", bell(300.f), 0.f, 1.0f);
    }

    // Combo: LP below centre, HP above, flat in the dead-zone. reso modest.
    BigKnobParams c; c.mode = FilterMode::ComboLPHP; c.reso = 0.3f; c.color = 0.f; c.gainDb = 0.f;
    c.sweep = 0.5f;  near("combo deadzone @ 1k",  gainDb(c, 1000.f), 0.f, 1.0f);
    // 80 Hz LP at 5k = ~6 oct above an 80 Hz, 12 dB/oct corner → ~-72 dB (hard cut, wide tol).
    c.sweep = 0.0f;  near("combo full-LP @ 5k",   gainDb(c, 5000.f), -72.f, 10.0f);
    // passband below cutoff: 60 Hz is just under the 80 Hz corner, inside the Q≈1.15 resonant
    // bump (~+2 dB) → tolerance admits the bump (this is the correct DJM-style behaviour).
    c.sweep = 0.0f;  near("combo full-LP @ 60",   gainDb(c, 60.f),   0.f, 3.0f);
    // 5k HP at 100 = ~5.6 oct below a 5k, 12 dB/oct corner → ~-68 dB (hard cut, wide tol).
    c.sweep = 1.0f;  near("combo full-HP @ 100",  gainDb(c, 100.f),  -68.f, 10.0f);
    c.sweep = 1.0f;  near("combo full-HP @ 12k",  gainDb(c, 12000.f), 0.f, 2.0f);   // passband above cutoff

    // --- Scalar/NEON parity checksums (compare across builds; see report) ---
    std::printf("\n");
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
    std::printf("PARITY build: NEON\n");
#else
    std::printf("PARITY build: SCALAR\n");
#endif
    double acc = 0;
    { BigKnobParams q; q.mode=FilterMode::VintageHP; q.sweep=0.2f;  q.reso=1.0f; q.color=0.5f; q.gainDb=0.f;
      acc += parityChecksum("vintage 100Hz reso1 col.5", q); }
    { BigKnobParams q; q.mode=FilterMode::VintageHP; q.sweep=1.0f;  q.reso=0.8f; q.color=0.0f; q.gainDb=0.f;
      acc += parityChecksum("vintage 7500Hz reso.8 notch", q); }
    { BigKnobParams q; q.mode=FilterMode::VintageHP; q.sweep=1.0f;  q.reso=0.8f; q.color=0.5f; q.gainDb=0.f;
      acc += parityChecksum("vintage 7500Hz notch+col.5", q); }
    { BigKnobParams q; q.mode=FilterMode::VintageHP; q.sweep=0.0f;  q.reso=1.0f; q.color=0.5f; q.gainDb=6.f;
      acc += parityChecksum("vintage OFF reso1 col.5 g6", q); }
    { BigKnobParams q; q.mode=FilterMode::ComboLPHP; q.sweep=0.2f; q.reso=0.4f; q.color=0.3f; q.gainDb=2.f;
      acc += parityChecksum("combo sweep.2 reso.4 col.3", q); }
    { BigKnobParams q; q.mode=FilterMode::ComboLPHP; q.sweep=0.8f; q.reso=0.4f; q.color=0.0f; q.gainDb=0.f;
      acc += parityChecksum("combo sweep.8", q); }
    { BigKnobParams q; q.mode=FilterMode::ComboLPHP; q.sweep=0.5f; q.reso=0.4f; q.color=0.0f; q.gainDb=0.f;
      acc += parityChecksum("combo sweep.5 deadzone", q); }
    std::printf("PARITY %-28s sum=%.9e\n", "OVERALL", acc);

    std::printf(g_fail ? "\n%d FAILURE(S)\n" : "\nALL OK\n", g_fail);
    return g_fail ? 1 : 0;
}
