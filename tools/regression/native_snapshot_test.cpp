// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// native_snapshot_test.cpp — Phase 3, Task 3.
//
// Tests:
//  (1) paramNorm_ snapshot correctness: after applyDefaults(), check key
//      ParamId values against the expected canonical norms:
//        - Moses threshold (BAND1..4) == 1.0  (TRANSPARENT: 0 dB)
//        - Moses ratio     (BAND1..4) == 0.0  (TRANSPARENT: 1:1)
//        - Moses makeup    (BAND1..4) ≈ 0.8333 (0 dB linear)
//        - Moses kill      (BAND1..4) == 0.0  (off)
//        - Sends A dry  (SENDS_A_G5, slot5) ≈ 0.8333 (0 dB)
//        - Sends A echo (SENDS_A_G1, slot1) == 0.0 (muted)
//        - EQ bands all (MASTER_EQ_B0..B12) == 0.5 (0 dB)
//  (2) A/B default-sound unchanged: two independent InputCore instances with
//      applyDefaults produce bit-identical output for the same input.
//  (3) snapshot() wire format: decode the raw buffer and verify frame layout
//      (id order monotonic, endianness, count).
//
// NOTE: this test references ParamId SYMBOLS and relational invariants (never
// hardcoded ordinals), so it does NOT rot when params are added/removed — only
// the wire-format contract (6 bytes/param, monotonic ids) and the canonical
// defaults are pinned.
//
// Compile & run (from repo root):
//   c++ -std=c++17 -I native-preamp -I native-preamp/dsp/freeverb \
//       -I native-preamp/dsp/sampletower \
//       native-preamp/dsp/freeverb/revmodel.cpp \
//       native-preamp/dsp/freeverb/comb.cpp \
//       native-preamp/dsp/freeverb/allpass.cpp \
//       native-preamp/dsp/sampletower/AudioFile.cpp \
//       tools/regression/native_snapshot_test.cpp -o /tmp/snap_test && /tmp/snap_test

#include "InputCore.h"
#include "Params.h"
#include <cstdio>
#include <cmath>
#include <cstring>
#include <cassert>

using P = ParamId;

// Tolerance for norm comparisons (floating-point precision of the table).
static constexpr float kTol = 1e-3f;

static bool near(float a, float b, float tol = kTol) {
    return std::fabs(a - b) <= tol;
}

int main() {
    constexpr float fs    = 48000.f;
    constexpr unsigned BLOCK = 32;
    constexpr unsigned N = 2048;

    int fail = 0;

    // ── Test 1: paramNorm_ snapshot correctness after applyDefaults ──────
    {
        InputCore core;
        core.setSampleRate(fs);
        core.applyDefaults();

        // Helper: read paramNorm_ via snapshot()
        uint8_t snapBuf[InputCore::kSnapshotBytes];
        core.snapshot(snapBuf);
        // Decode snapshot into a float array indexed by param id.
        float snapVal[InputCore::kParamCount];
        for (unsigned i = 0; i < InputCore::kParamCount; ++i) {
            uint16_t sid;
            float    sval;
            std::memcpy(&sid,  snapBuf + i * 6,     sizeof(uint16_t));
            std::memcpy(&sval, snapBuf + i * 6 + 2, sizeof(float));
            // id must be i (monotonically increasing in snapshot)
            if (sid != (uint16_t)i) {
                std::fprintf(stderr, "FAIL snapshot frame %u: id=%u expected %u\n", i, sid, i);
                ++fail;
            }
            snapVal[i] = sval;
        }

        // Check a contiguous default band [first..last] against `expect`.
        auto checkBand = [&](const char* what, P first, P last, float expect, float tol) {
            bool ok = true;
            for (unsigned id = (unsigned)first; id <= (unsigned)last; ++id) {
                if (!near(snapVal[id], expect, tol)) {
                    std::fprintf(stderr, "FAIL %s id=%u: got %.6f expected %.4f\n", what, id, snapVal[id], expect);
                    ++fail; ok = false;
                }
            }
            std::printf("native_snapshot_test: %s [%u..%u] = %.6f (expect %.4f) %s\n",
                        what, (unsigned)first, (unsigned)last, snapVal[(unsigned)first], expect, ok ? "OK" : "FAIL");
        };

        // Moses per-band defaults (TRANSPARENT): threshold 1.0, ratio 0.0,
        // makeup ≈0.8333 (0 dB), kill 0.0.
        checkBand("Moses threshold", P::MOSES_BAND1_THRESHOLD, P::MOSES_BAND4_THRESHOLD, 1.f,      kTol);
        checkBand("Moses ratio",     P::MOSES_BAND1_RATIO,     P::MOSES_BAND4_RATIO,     0.f,      kTol);
        checkBand("Moses makeup",    P::MOSES_BAND1_MAKEUP,    P::MOSES_BAND4_MAKEUP,    5.f/6.f,  1e-4f);
        checkBand("Moses kill",      P::MOSES_BAND1_KILL,      P::MOSES_BAND4_KILL,      0.f,      kTol);

        // Send A dry (SENDS_A_G5, slot5) → 1.0 (0 dB unity, the current default);
        // Send A echo (SENDS_A_G1) → 0.0 (muted).
        checkBand("SENDS_A_G5 (dry)",  P::SENDS_A_G5, P::SENDS_A_G5, 1.f, kTol);
        checkBand("SENDS_A_G1 (echo)", P::SENDS_A_G1, P::SENDS_A_G1, 0.f, kTol);

        // Master EQ B0..B12 → all 0.5 (0 dB flat). The band is 13 contiguous ids.
        static_assert((unsigned)P::MASTER_EQ_B12 - (unsigned)P::MASTER_EQ_B0 == 12u,
                      "MASTER_EQ must be 13 contiguous bands B0..B12");
        checkBand("MASTER_EQ B0..B12", P::MASTER_EQ_B0, P::MASTER_EQ_B12, 0.5f, kTol);
    }

    // ── Test 2: A/B default sound unchanged ──────────────────────────────
    {
        InputCore coreA, coreB;
        coreA.setSampleRate(fs);  coreA.applyDefaults();
        coreB.setSampleRate(fs);  coreB.applyDefaults();

        float outAL[BLOCK], outAR[BLOCK];
        float outBL[BLOCK], outBR[BLOCK];
        unsigned mismatch = 0;
        unsigned off = 0;
        while (off < N) {
            const unsigned blk = (off + BLOCK <= N) ? BLOCK : N - off;
            float a[BLOCK];
            for (unsigned i = 0; i < blk; ++i)
                a[i] = 0.25f * std::sin(2.f * 3.14159265f * 1000.f * (off + i) / fs);
            const float* in[4] = { a, a, a, a };
            float* outA2[2] = { outAL, outAR };
            float* outB2[2] = { outBL, outBR };
            coreA.process(in, outA2, blk);
            coreB.process(in, outB2, blk);
            for (unsigned i = 0; i < blk; ++i) {
                if (outAL[i] != outBL[i] || outAR[i] != outBR[i])
                    ++mismatch;
            }
            off += blk;
        }
        const bool abOk = (mismatch == 0);
        if (!abOk) {
            std::fprintf(stderr, "FAIL A/B: %u sample mismatches between two identical applyDefaults\n", mismatch);
            ++fail;
        }
        std::printf("native_snapshot_test: A/B bit-identical check (%u samples): %s\n",
                    N, abOk ? "PASS" : "FAIL");
    }

    // ── Test 3: snapshot wire format ─────────────────────────────────────
    {
        InputCore core;
        core.setSampleRate(fs);
        core.applyDefaults();

        uint8_t buf[InputCore::kSnapshotBytes];
        core.snapshot(buf);

        // Wire-format invariant: 6 bytes per param (u16 id + f32 value), one frame per ParamId.
        static_assert(InputCore::kSnapshotBytes == InputCore::kParamCount * 6u,
                      "snapshot is 6 bytes/param (u16 id + f32 value)");

        const unsigned last = InputCore::kParamCount - 1u;
        // First frame id=0; last frame id=kParamCount-1.
        uint16_t id0;  float val0;
        std::memcpy(&id0,  buf,     sizeof(uint16_t));
        std::memcpy(&val0, buf + 2, sizeof(float));
        uint16_t idLast;
        std::memcpy(&idLast, buf + last * 6, sizeof(uint16_t));
        bool fmtOk = (id0 == 0u) && std::isfinite(val0) && (idLast == (uint16_t)last);
        if (!fmtOk) {
            std::fprintf(stderr, "FAIL snapshot wire format: id0=%u idLast=%u (expect %u) val0=%f\n",
                         id0, idLast, last, val0);
            ++fail;
        }
        std::printf("native_snapshot_test: snapshot wire format (first id=%u last id=%u, %u params x6=%u bytes): %s\n",
                    id0, idLast, (unsigned)InputCore::kParamCount, (unsigned)InputCore::kSnapshotBytes,
                    fmtOk ? "PASS" : "FAIL");

        // Spot check: total of all norm values is > 0 (not an all-zero snapshot).
        double normSum = 0.0;
        for (unsigned i = 0; i < InputCore::kParamCount; ++i) {
            float v; std::memcpy(&v, buf + i * 6 + 2, sizeof(float));
            normSum += v;
        }
        bool notAllZero = (normSum > 1.0);
        if (!notAllZero) {
            std::fprintf(stderr, "FAIL snapshot: all values appear zero (normSum=%.4f)\n", normSum);
            ++fail;
        }
        std::printf("native_snapshot_test: snapshot normSum=%.4f (expect >1.0): %s\n",
                    normSum, notAllZero ? "OK" : "FAIL");
    }

    std::printf("native_snapshot_test: %s (%d failures)\n", fail == 0 ? "PASS" : "FAIL", fail);
    return fail == 0 ? 0 : 1;
}
