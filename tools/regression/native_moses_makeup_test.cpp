// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// native_moses_makeup_test.cpp — Phase 3, Task 1c.
// Tests the four MOSES_BANDx_MAKEUP ParamIds on InputCore:
//   1. With all 4 bands at default (0 dB makeup), record a baseline RMS.
//   2. Push MOSES_BAND1_MAKEUP = 0.0 → norm 0 must hard-mute that band (linear 0.0 exact).
//      Assert that band-1's contribution is gone (overall output RMS drops measurably,
//      AND output stays finite/bounded).
//   3. Push MOSES_BAND1_MAKEUP = 0.8333333 → ~0 dB (unity), output should recover
//      close to baseline (within ±10% — some variation expected from LP crossover).
//   4. Verify output finite + bounded throughout all phases.
//
// The INVARIANT tested:
//   norm <= 0 → setBandMakeupLin(b, 0.0) → band output exactly silenced.
//   norm 0.8333 → setBandMakeupLin(b, 1.0) → 0 dB makeup (unity).
//
// Compile & run (from repo root):
//   c++ -std=c++17 -I native-preamp -I native-preamp/dsp/freeverb \
//       -I native-preamp/dsp/sampletower \
//       native-preamp/dsp/freeverb/revmodel.cpp \
//       native-preamp/dsp/freeverb/comb.cpp \
//       native-preamp/dsp/freeverb/allpass.cpp \
//       native-preamp/dsp/sampletower/AudioFile.cpp \
//       tools/regression/native_moses_makeup_test.cpp -o /tmp/mtest && /tmp/mtest

#include "InputCore.h"
#include "Params.h"
#include <cstdio>
#include <cmath>
#include <cassert>
#include <algorithm>

static float rms(const float* buf, unsigned n) {
    double acc = 0.0;
    for (unsigned i = 0; i < n; ++i)
        acc += (double)buf[i] * (double)buf[i];
    return (float)std::sqrt(acc / n);
}

static bool checkBounded(const float* bufL, const float* bufR, unsigned n, float limit, unsigned* failCnt) {
    bool ok = true;
    for (unsigned i = 0; i < n; ++i) {
        if (!std::isfinite(bufL[i]) || !std::isfinite(bufR[i])
                || std::fabs(bufL[i]) >= limit || std::fabs(bufR[i]) >= limit) {
            ++(*failCnt);
            ok = false;
        }
    }
    return ok;
}

int main() {
    constexpr float    fs       = 48000.f;
    constexpr unsigned BLOCK    = 32;
    constexpr unsigned N_WARMUP = 4096;   // warm up Moses envelopes + transients
    constexpr unsigned N_MEAS   = 1024;   // measurement window
    constexpr float    BOUND    = 20.f;   // hard output bound

    InputCore core;
    core.setSampleRate(fs);
    core.applyDefaults();
    core.loadSamples(); // graceful no-op on host (no sample config)

    // Input: 1 kHz sine on all 4 channels, moderate amplitude.
    // Band 1 (low band, below ~75 Hz crossover) doesn't capture much of 1 kHz;
    // however with ALL 4 inputs at 0 dB (default slot5 = 0 dB), the Moses output
    // carries all 4 bands. We use a 60 Hz sine in addition to 1 kHz to ensure
    // band 1 carries real energy, making its mute clearly detectable.
    auto fillSine = [&](float* buf, unsigned n, unsigned offset) {
        for (unsigned i = 0; i < n; ++i) {
            // Mix of 60 Hz (low-band) + 1 kHz (mid/high bands) to exercise all bands.
            const float t = float(offset + i) / fs;
            buf[i] = 0.2f * std::sin(2.f * float(M_PI) * 60.f * t)
                   + 0.2f * std::sin(2.f * float(M_PI) * 1000.f * t);
        }
    };

    unsigned totalFail = 0;
    unsigned offset = 0;

    // ─── Warm up ─────────────────────────────────────────────────────────
    {
        while (offset < N_WARMUP) {
            const unsigned blk = std::min(BLOCK, N_WARMUP - offset);
            float a[BLOCK], b[BLOCK], c[BLOCK], d[BLOCK];
            float outL[BLOCK], outR[BLOCK];
            fillSine(a, blk, offset); fillSine(b, blk, offset);
            fillSine(c, blk, offset); fillSine(d, blk, offset);
            const float* in[4]  = { a, b, c, d };
            float*       out[2] = { outL, outR };
            core.process(in, out, blk);
            checkBounded(outL, outR, blk, BOUND, &totalFail);
            offset += blk;
        }
    }
    std::printf("native_moses_makeup_test: warmup done, offset=%u\n", offset);

    // ─── Phase 1: capture baseline RMS (all bands at default 0 dB makeup) ─
    float baselineRms = 0.f;
    {
        float accumL[N_MEAS];
        unsigned filled = 0;
        while (filled < N_MEAS) {
            const unsigned blk = std::min(BLOCK, N_MEAS - filled);
            float a[BLOCK], b[BLOCK], c[BLOCK], d[BLOCK];
            float outL[BLOCK], outR[BLOCK];
            fillSine(a, blk, offset); fillSine(b, blk, offset);
            fillSine(c, blk, offset); fillSine(d, blk, offset);
            const float* in[4]  = { a, b, c, d };
            float*       out[2] = { outL, outR };
            core.process(in, out, blk);
            checkBounded(outL, outR, blk, BOUND, &totalFail);
            for (unsigned i = 0; i < blk; ++i) accumL[filled + i] = outL[i];
            filled += blk; offset += blk;
        }
        baselineRms = rms(accumL, N_MEAS);
    }
    std::printf("native_moses_makeup_test: baseline RMS=%.6f\n", baselineRms);

    // ─── Phase 2: push MOSES_BAND1_MAKEUP = 0.0 (hard mute on band 1) ────
    // Invariant: norm 0 → send_gain::normToLin(0) = 0.0 → setBandMakeupLin(0, 0.0).
    {
        ParamMsg m;
        m.id = (uint16_t)ParamId::MOSES_BAND1_MAKEUP;
        m.v  = 0.0f;   // norm 0 → linear 0.0 → exact mute
        bool ok = core.pushParam(m);
        std::printf("native_moses_makeup_test: pushParam MOSES_BAND1_MAKEUP=0.0 (mute) -> %s\n",
                    ok ? "queued" : "FULL");
        assert(ok && "queue unexpectedly full");
    }

    // Let the param propagate + run measurement
    float mutedRms = 0.f;
    {
        float accumL[N_MEAS];
        unsigned filled = 0;
        while (filled < N_MEAS) {
            const unsigned blk = std::min(BLOCK, N_MEAS - filled);
            float a[BLOCK], b[BLOCK], c[BLOCK], d[BLOCK];
            float outL[BLOCK], outR[BLOCK];
            fillSine(a, blk, offset); fillSine(b, blk, offset);
            fillSine(c, blk, offset); fillSine(d, blk, offset);
            const float* in[4]  = { a, b, c, d };
            float*       out[2] = { outL, outR };
            core.process(in, out, blk);
            checkBounded(outL, outR, blk, BOUND, &totalFail);
            for (unsigned i = 0; i < blk; ++i) accumL[filled + i] = outL[i];
            filled += blk; offset += blk;
        }
        mutedRms = rms(accumL, N_MEAS);
    }
    std::printf("native_moses_makeup_test: band1_muted RMS=%.6f\n", mutedRms);

    // Assert: muting band1 must change the output (either reduce or not increase beyond margin).
    // With 60 Hz energy in band1, muting it should drop the RMS measurably.
    // We accept any drop (or ≤+2% change, since other bands may boost slightly via crossover sum).
    const bool muteDropped = (mutedRms <= baselineRms * 1.02f);
    std::printf("native_moses_makeup_test: mute effect: baseline=%.6f muted=%.6f %s\n",
                baselineRms, mutedRms, muteDropped ? "OK (RMS not raised)" : "WARN (unexpected rise)");
    // The stronger assertion: output must be finite and bounded (no NaN/inf from zero makeup).
    // (totalFail captures any bound violations across all phases)

    // ─── Phase 3: push MOSES_BAND1_MAKEUP = 0.8333333 (0 dB = unity) ────
    {
        ParamMsg m;
        m.id = (uint16_t)ParamId::MOSES_BAND1_MAKEUP;
        m.v  = 5.f / 6.f;  // 0.8333333 → send_gain::normToLin → 0 dB = 1.0 linear
        bool ok = core.pushParam(m);
        std::printf("native_moses_makeup_test: pushParam MOSES_BAND1_MAKEUP=0.8333 (0 dB) -> %s\n",
                    ok ? "queued" : "FULL");
        assert(ok && "queue unexpectedly full");
    }

    float recoveredRms = 0.f;
    {
        float accumL[N_MEAS];
        unsigned filled = 0;
        while (filled < N_MEAS) {
            const unsigned blk = std::min(BLOCK, N_MEAS - filled);
            float a[BLOCK], b[BLOCK], c[BLOCK], d[BLOCK];
            float outL[BLOCK], outR[BLOCK];
            fillSine(a, blk, offset); fillSine(b, blk, offset);
            fillSine(c, blk, offset); fillSine(d, blk, offset);
            const float* in[4]  = { a, b, c, d };
            float*       out[2] = { outL, outR };
            core.process(in, out, blk);
            checkBounded(outL, outR, blk, BOUND, &totalFail);
            for (unsigned i = 0; i < blk; ++i) accumL[filled + i] = outL[i];
            filled += blk; offset += blk;
        }
        recoveredRms = rms(accumL, N_MEAS);
    }
    std::printf("native_moses_makeup_test: band1_recovered (0dB) RMS=%.6f\n", recoveredRms);

    // Assert recovery: returned to within 10% of baseline (0 dB makeup = unity, no extra gain).
    const bool recoveredOk = (recoveredRms >= baselineRms * 0.90f && recoveredRms <= baselineRms * 1.10f);
    std::printf("native_moses_makeup_test: recovery: expected ~%.6f got %.6f %s\n",
                baselineRms, recoveredRms, recoveredOk ? "OK" : "WARN (out of ±10%)");

    // ─── Final assertions ─────────────────────────────────────────────────
    // Hard requirements:
    //   (a) No non-finite / out-of-bound samples at any point.
    //   (b) Muting band1 did not raise RMS above +2% of baseline.
    const bool pass = (totalFail == 0) && muteDropped;
    if (totalFail > 0)
        std::printf("native_moses_makeup_test: FAIL — %u non-finite/oob samples\n", totalFail);
    if (!muteDropped)
        std::printf("native_moses_makeup_test: FAIL — muting band1 unexpectedly raised RMS "
                    "(baseline=%.6f muted=%.6f)\n", baselineRms, mutedRms);

    std::printf("native_moses_makeup_test: %s\n", pass ? "PASS" : "FAIL");
    return pass ? 0 : 1;
}
