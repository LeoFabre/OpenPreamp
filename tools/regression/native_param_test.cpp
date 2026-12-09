// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// native_param_test.cpp — Phase 3, Task 1 (updated for Task 1b send fan-out).
// Tests the InputCore flat setParam surface + RT SPSC param queue.
//
// Strategy:
//   1. Capture "flat default" output for 1 kHz sine (applyDefaults, no param changes).
//      Default: only slot5 (dry/moses) active at 0 dB, all other send slots muted.
//   2. Push two ParamMsgs via pushParam():
//      - STRIP_A_GAIN = 1.0 → +24 dB gain boost on input_a (propagates via dry/moses bus)
//      - SUBROAR_DRIVE = 1.0 → maximum saturation drive on roarLp_ (setParam coverage)
//   3. Run another block through process() — drainParams() applies them.
//   4. Assert:
//      (a) output is finite and bounded (|y| < 20)
//      (b) Gain boost measurably changed the output RMS vs baseline (>5%)
//
// Compile & run (from repo root):
//   c++ -std=c++17 -I native-preamp -I native-preamp/dsp/freeverb \
//       -I native-preamp/dsp/sampletower \
//       native-preamp/dsp/freeverb/revmodel.cpp \
//       native-preamp/dsp/freeverb/comb.cpp \
//       native-preamp/dsp/freeverb/allpass.cpp \
//       native-preamp/dsp/sampletower/AudioFile.cpp \
//       tools/regression/native_param_test.cpp -o /tmp/ptest && /tmp/ptest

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

int main() {
    constexpr float fs    = 48000.f;
    constexpr unsigned BLOCK = 32;
    constexpr unsigned N_WARMUP = 2048;   // warm up transients
    constexpr unsigned N_MEAS  = 512;     // measurement window

    InputCore core;
    core.setSampleRate(fs);
    core.applyDefaults();
    core.loadSamples(); // gracefully handles missing config on host

    // ─── Generate a 1 kHz sine helper ────────────────────────────────────
    auto fillSine = [&](float* buf, unsigned n, unsigned offset) {
        for (unsigned i = 0; i < n; ++i)
            buf[i] = 0.25f * std::sin(2.f * float(M_PI) * 1000.f * float(offset + i) / fs);
    };

    // ─── Phase 1: warm up + capture baseline RMS ─────────────────────────
    {
        unsigned off = 0;
        while (off < N_WARMUP) {
            const unsigned blk = std::min(BLOCK, N_WARMUP - off);
            float a[BLOCK], b[BLOCK], c[BLOCK], d[BLOCK];
            float outL[BLOCK], outR[BLOCK];
            fillSine(a, blk, off); fillSine(b, blk, off);
            fillSine(c, blk, off); fillSine(d, blk, off);
            const float* in[4]  = { a, b, c, d };
            float*       out[2] = { outL, outR };
            core.process(in, out, blk);
            off += blk;
        }
    }

    // Capture baseline RMS (flat defaults)
    float baselineRms = 0.f;
    {
        float accumL[N_MEAS];
        unsigned off = N_WARMUP;
        unsigned filled = 0;
        while (filled < N_MEAS) {
            const unsigned blk = std::min(BLOCK, N_MEAS - filled);
            float a[BLOCK], b[BLOCK], c[BLOCK], d[BLOCK];
            float outL[BLOCK], outR[BLOCK];
            fillSine(a, blk, off); fillSine(b, blk, off);
            fillSine(c, blk, off); fillSine(d, blk, off);
            const float* in[4]  = { a, b, c, d };
            float*       out[2] = { outL, outR };
            core.process(in, out, blk);
            for (unsigned i = 0; i < blk; ++i) accumL[filled + i] = outL[i];
            filled += blk;
            off    += blk;
        }
        baselineRms = rms(accumL, N_MEAS);
    }
    std::printf("native_param_test: baseline RMS=%.6f\n", baselineRms);

    // ─── Phase 2: push two param changes via the SPSC queue ──────────────
    // STRIP_A_GAIN = 1.0 → +24 dB boost on input_a (full freq range, guaranteed audible)
    // This exercises the queue AND tests a change that is detectable regardless of topology:
    // input_a feeds the dry/moses bus (slot5 active by default), so the gain boost
    // propagates through Moses into the master output.
    {
        ParamMsg m;
        m.id = (uint16_t)ParamId::STRIP_A_GAIN;
        m.v  = 1.0f;   // norm 1.0 → toStripGain(1.0) = +24 dB
        bool ok = core.pushParam(m);
        std::printf("native_param_test: pushParam STRIP_A_GAIN=1.0 (+24 dB) -> %s\n", ok ? "queued" : "FULL");
        assert(ok && "queue unexpectedly full");
    }
    // SUBROAR_DRIVE = 1.0 → max drive (32) on subroar saturation
    // (subroar is muted by default send gains; this just exercises the setParam path)
    {
        ParamMsg m;
        m.id = (uint16_t)ParamId::SUBROAR_DRIVE;
        m.v  = 1.0f;   // norm 1.0 → toSatDrive(1.0) = 32
        bool ok = core.pushParam(m);
        std::printf("native_param_test: pushParam SUBROAR_DRIVE=1.0 -> %s\n", ok ? "queued" : "FULL");
        assert(ok && "queue unexpectedly full");
    }

    // ─── Phase 3: run blocks — drainParams() fires on first process() ────
    unsigned failures = 0;
    float changedRms = 0.f;
    {
        float accumL[N_MEAS];
        unsigned off = N_WARMUP + N_MEAS;
        unsigned filled = 0;
        while (filled < N_MEAS) {
            const unsigned blk = std::min(BLOCK, N_MEAS - filled);
            float a[BLOCK], b[BLOCK], c[BLOCK], d[BLOCK];
            float outL[BLOCK], outR[BLOCK];
            fillSine(a, blk, off); fillSine(b, blk, off);
            fillSine(c, blk, off); fillSine(d, blk, off);
            const float* in[4]  = { a, b, c, d };
            float*       out[2] = { outL, outR };
            core.process(in, out, blk);

            for (unsigned i = 0; i < blk; ++i) {
                const float l = outL[i], r = outR[i];
                if (!std::isfinite(l) || !std::isfinite(r)
                        || std::fabs(l) >= 20.f || std::fabs(r) >= 20.f) {
                    ++failures;
                    std::fprintf(stderr, "FAIL sample %u: outL=%.6f outR=%.6f\n",
                                 filled + i, l, r);
                }
                accumL[filled + i] = l;
            }
            filled += blk;
            off    += blk;
        }
        changedRms = rms(accumL, N_MEAS);
    }

    // ─── Assertions ──────────────────────────────────────────────────────
    // (a) output must be finite + bounded
    if (failures > 0)
        std::printf("native_param_test: FAIL — %u non-finite/oob samples\n", failures);

    // (b) +24 dB gain boost on strip_A must raise output measurably vs baseline.
    // strip_A feeds the dry/moses bus (slot5, default 0 dB), so the gain boost
    // propagates to Moses output. With 4 equal sine inputs, strip_A is 1/4 of the sum;
    // +24 dB on one strip ≈ ×16 on that component → ×4.75 RMS on the total → well over 5%.
    const bool rmsRose = (changedRms > baselineRms * 1.05f);
    if (!rmsRose)
        std::printf("native_param_test: FAIL — EQ boost did not raise RMS "
                    "(baseline=%.6f changed=%.6f)\n", baselineRms, changedRms);
    else
        std::printf("native_param_test: EQ boost raised RMS %.6f -> %.6f (%.1f%% rise)\n",
                    baselineRms, changedRms,
                    (changedRms / baselineRms - 1.f) * 100.f);

    const bool pass = (failures == 0) && rmsRose;
    std::printf("native_param_test: %s\n", pass ? "PASS" : "FAIL");
    return pass ? 0 : 1;
}
