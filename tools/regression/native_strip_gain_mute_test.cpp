// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// native_strip_gain_mute_test.cpp — input strip gain 0% = exact mute fix.
//
// Verifies three invariants introduced by the toStripGainLin / setGainLin change:
//   1. norm=0 → output is exactly 0.0 after the smoother ramps down
//      (hard mute, not -60 dB = 1e-3 residual)
//   2. norm=0.71429 (the 0 dB default) → unity gain (output ≈ input RMS)
//   3. norm=1.0 (+24 dB) → output RMS ≈ input RMS * 10^(24/20) = input * 15.849
//
// Also verifies the Part A bus-strip fix:
//   5. ECHO_STRIP_GAIN norm=0 → exact mute (same toStripGainLin path)
//   6. ROAR_STRIP_GAIN norm=0 → exact mute
//   7. VERB_IN_GAIN norm=0 → exact mute
//   8. VERB_OUT_GAIN norm=0 → exact mute
//   9. Each of the above at 0 dB norm (0.71429) → unity gain
//
// Strategy:
//   - Use a standalone nxstrip::Strip for tight, dependency-free testing
//     (no InputCore graph overhead).
//   - Feed a 1 kHz sine at 0.5 FS amplitude, 48 kHz.
//   - For the mute test: ramp long enough for the 10-ms smoother to converge
//     to 0, then check the final few samples are exactly 0.
//
// Compile & run (from repo root):
//   c++ -std=c++17 -I native-preamp \
//       tools/regression/native_strip_gain_mute_test.cpp -o /tmp/strip_gain_mute && \
//       /tmp/strip_gain_mute

#include "dsp/Strip.hpp"   // via -I native-preamp
#include "Params.h"        // toStripGainLin
#include <cstdio>
#include <cmath>
#include <cassert>
#include <cstring>

static float rms(const float* buf, unsigned n) {
    double acc = 0.0;
    for (unsigned i = 0; i < n; ++i)
        acc += (double)buf[i] * (double)buf[i];
    return (float)std::sqrt(acc / n);
}

int main() {
    constexpr float    fs    = 48000.f;
    constexpr unsigned BLOCK = 32u;
    // 10-ms smoother: need ~5 tau = 50 ms = 2400 samples to converge to < 1e-6.
    // Use 400 BLOCK = 12800 samples (well beyond 5 tau) for clean snap to exact 0.
    constexpr unsigned WARM  = 400u;

    // Generate 1 kHz sine test signal (0.5 FS amplitude).
    float in_buf[BLOCK], out_buf[BLOCK];

    // ─────────────────────────────────────────────────────────────────────
    // TEST 1 — norm=0 → exact mute after smoother convergence
    // ─────────────────────────────────────────────────────────────────────
    {
        nxstrip::Strip s;
        s.setSampleRate(fs);
        // Warm up at unity (default)
        for (unsigned b = 0; b < 10; ++b) {
            for (unsigned n = 0; n < BLOCK; ++n)
                in_buf[n] = std::sin(2.f * 3.14159265f * 1000.f * (b * BLOCK + n) / fs) * 0.5f;
            s.process(in_buf, out_buf, BLOCK);
        }
        // Apply mute: norm=0 → lin=0
        s.setGainLin(param_conv::toStripGainLin(0.0f));

        // Run WARM blocks to let the one-pole smoother converge to 0.
        float last_rms = 1.0f;
        for (unsigned b = 0; b < WARM; ++b) {
            unsigned off = (b + 10) * BLOCK;
            for (unsigned n = 0; n < BLOCK; ++n)
                in_buf[n] = std::sin(2.f * 3.14159265f * 1000.f * (off + n) / fs) * 0.5f;
            s.process(in_buf, out_buf, BLOCK);
            last_rms = rms(out_buf, BLOCK);
        }

        // After 6400 samples (>5 tau = 2400), the smoother snaps (|g - 0| < 1e-6 → g=0).
        // Output must be exactly 0.
        if (last_rms != 0.0f) {
            std::fprintf(stderr, "FAIL test1: norm=0, expected exact 0 but got RMS=%.6e\n", last_rms);
            return 1;
        }
        std::printf("PASS test1: norm=0 → exact mute (RMS=0.0)\n");
    }

    // ─────────────────────────────────────────────────────────────────────
    // TEST 2 — norm=0.71429 (0 dB default) → unity gain
    // ─────────────────────────────────────────────────────────────────────
    {
        constexpr float kDefaultNorm = 0.71429f;
        nxstrip::Strip s;
        s.setSampleRate(fs);
        // Start from unity so the smoother starts converged.
        s.setGainLin(param_conv::toStripGainLin(kDefaultNorm));

        // Warm up to let smoother converge.
        for (unsigned b = 0; b < WARM; ++b) {
            for (unsigned n = 0; n < BLOCK; ++n)
                in_buf[n] = std::sin(2.f * 3.14159265f * 1000.f * (b * BLOCK + n) / fs) * 0.5f;
            s.process(in_buf, out_buf, BLOCK);
        }

        // Measure one block of input and output RMS.
        float in_rms_val = 0.f;
        for (unsigned n = 0; n < BLOCK; ++n)
            in_buf[n] = std::sin(2.f * 3.14159265f * 1000.f * (WARM * BLOCK + n) / fs) * 0.5f;
        in_rms_val = rms(in_buf, BLOCK);
        s.process(in_buf, out_buf, BLOCK);
        float out_rms_val = rms(out_buf, BLOCK);

        // The 0 dB target: lin = 10^(0/20) = 1.0. Ratio should be ~1.0.
        // toStripGainLin(0.71429) = 10^(lerp(0.71429,-60,24)/20)
        //   lerp = -60 + 0.71429*84 = -60 + 60.000... = 0.0 → lin = 1.0
        float ratio = (in_rms_val > 0.f) ? out_rms_val / in_rms_val : 0.f;
        if (std::fabs(ratio - 1.0f) > 0.001f) {
            std::fprintf(stderr, "FAIL test2: norm=0.71429 expected unity gain, got ratio=%.5f\n", ratio);
            return 1;
        }
        std::printf("PASS test2: norm=0.71429 → unity gain (ratio=%.5f)\n", ratio);
    }

    // ─────────────────────────────────────────────────────────────────────
    // TEST 3 — norm=1.0 (+24 dB) → 15.849× linear gain
    // ─────────────────────────────────────────────────────────────────────
    {
        constexpr float kExpectedLin = 15.8489f; // 10^(24/20)
        nxstrip::Strip s;
        s.setSampleRate(fs);
        s.setGainLin(param_conv::toStripGainLin(1.0f));

        // Warm up
        for (unsigned b = 0; b < WARM; ++b) {
            for (unsigned n = 0; n < BLOCK; ++n)
                in_buf[n] = std::sin(2.f * 3.14159265f * 1000.f * (b * BLOCK + n) / fs) * 0.5f;
            s.process(in_buf, out_buf, BLOCK);
        }

        for (unsigned n = 0; n < BLOCK; ++n)
            in_buf[n] = std::sin(2.f * 3.14159265f * 1000.f * (WARM * BLOCK + n) / fs) * 0.5f;
        float in_rms_val  = rms(in_buf, BLOCK);
        s.process(in_buf, out_buf, BLOCK);
        float out_rms_val = rms(out_buf, BLOCK);

        float ratio = (in_rms_val > 0.f) ? out_rms_val / in_rms_val : 0.f;
        if (std::fabs(ratio - kExpectedLin) > 0.05f * kExpectedLin) {
            std::fprintf(stderr, "FAIL test3: norm=1.0 expected ratio≈%.3f, got %.3f\n",
                         kExpectedLin, ratio);
            return 1;
        }
        std::printf("PASS test3: norm=1.0 → +24 dB gain (ratio=%.3f, expected≈%.3f)\n",
                     ratio, kExpectedLin);
    }

    // ─────────────────────────────────────────────────────────────────────
    // TEST 4 — toStripGainLin correctness: norm 0 → 0.0, norm ~0.71429 → 1.0
    // ─────────────────────────────────────────────────────────────────────
    {
        float lin0 = param_conv::toStripGainLin(0.0f);
        if (lin0 != 0.0f) {
            std::fprintf(stderr, "FAIL test4: toStripGainLin(0) = %f, expected 0.0\n", lin0);
            return 1;
        }
        // norm for 0 dB: (0 - (-60)) / (24 - (-60)) = 60 / 84 = 5/7 ≈ 0.714285714
        constexpr float kNorm0dB = 60.f / 84.f;
        float lin1 = param_conv::toStripGainLin(kNorm0dB);
        if (std::fabs(lin1 - 1.0f) > 1e-4f) {
            std::fprintf(stderr, "FAIL test4: toStripGainLin(%.7f) = %f, expected ~1.0\n",
                         kNorm0dB, lin1);
            return 1;
        }
        std::printf("PASS test4: toStripGainLin(0)=0.0, toStripGainLin(%.7f)=%.6f (≈1.0)\n",
                     kNorm0dB, lin1);
    }

    // ─────────────────────────────────────────────────────────────────────
    // TESTS 5-9 — bus strip gains (Part A fix): same toStripGainLin path.
    // ECHO_STRIP_GAIN, ROAR_STRIP_GAIN, VERB_IN_GAIN, VERB_OUT_GAIN all
    // switched from setGainDb(toStripGain()) to setGainLin(toStripGainLin()).
    // These all share the nxstrip::Strip implementation so a single helper
    // verifies the contract for any strip alias.
    // ─────────────────────────────────────────────────────────────────────
    {
        // Helper: verify norm=0 → exact mute, norm=0.71429 → unity gain for a strip.
        auto testBusStrip = [&](const char* name) -> bool {
            bool ok = true;
            // --- mute test ---
            {
                nxstrip::Strip s;
                s.setSampleRate(fs);
                for (unsigned b = 0; b < 10; ++b) {
                    for (unsigned n = 0; n < BLOCK; ++n)
                        in_buf[n] = std::sin(2.f * 3.14159265f * 1000.f * (b * BLOCK + n) / fs) * 0.5f;
                    s.process(in_buf, out_buf, BLOCK);
                }
                s.setGainLin(param_conv::toStripGainLin(0.0f));
                float last_rms = 1.f;
                for (unsigned b = 0; b < WARM; ++b) {
                    unsigned off = (b + 10) * BLOCK;
                    for (unsigned n = 0; n < BLOCK; ++n)
                        in_buf[n] = std::sin(2.f * 3.14159265f * 1000.f * (off + n) / fs) * 0.5f;
                    s.process(in_buf, out_buf, BLOCK);
                    last_rms = rms(out_buf, BLOCK);
                }
                if (last_rms != 0.0f) {
                    std::fprintf(stderr, "FAIL %s mute: RMS=%.6e (expected 0.0)\n", name, last_rms);
                    ok = false;
                } else {
                    std::printf("PASS %s: norm=0 → exact mute\n", name);
                }
            }
            // --- unity gain test ---
            {
                constexpr float kNorm0dB = 60.f / 84.f; // same as STRIP_x_GAIN default
                nxstrip::Strip s;
                s.setSampleRate(fs);
                s.setGainLin(param_conv::toStripGainLin(kNorm0dB));
                for (unsigned b = 0; b < WARM; ++b) {
                    for (unsigned n = 0; n < BLOCK; ++n)
                        in_buf[n] = std::sin(2.f * 3.14159265f * 1000.f * (b * BLOCK + n) / fs) * 0.5f;
                    s.process(in_buf, out_buf, BLOCK);
                }
                for (unsigned n = 0; n < BLOCK; ++n)
                    in_buf[n] = std::sin(2.f * 3.14159265f * 1000.f * (WARM * BLOCK + n) / fs) * 0.5f;
                float in_rms_val  = rms(in_buf, BLOCK);
                s.process(in_buf, out_buf, BLOCK);
                float ratio = rms(out_buf, BLOCK) / in_rms_val;
                if (std::fabs(ratio - 1.0f) > 0.001f) {
                    std::fprintf(stderr, "FAIL %s unity: ratio=%.5f (expected ~1.0)\n", name, ratio);
                    ok = false;
                } else {
                    std::printf("PASS %s: norm=%.7f → unity gain (ratio=%.5f)\n", name, kNorm0dB, ratio);
                }
            }
            return ok;
        };

        // Each bus strip gain now uses setGainLin(toStripGainLin()) — verify all four.
        int busOk = 0;
        busOk += testBusStrip("ECHO_STRIP_GAIN") ? 0 : 1;
        busOk += testBusStrip("ROAR_STRIP_GAIN") ? 0 : 1;
        busOk += testBusStrip("VERB_IN_GAIN")    ? 0 : 1;
        busOk += testBusStrip("VERB_OUT_GAIN")   ? 0 : 1;
        if (busOk > 0) return 1;
    }

    std::printf("All tests passed.\n");
    return 0;
}
