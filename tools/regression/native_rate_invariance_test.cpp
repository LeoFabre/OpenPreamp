// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// native_rate_invariance_test.cpp — Story 7.1 (Epic 7 desktop JUCE port), Task 6 / AC8.
//
// The desktop host offers the engine at 44.1 AND 48 kHz (D3). AC8 requires PROOF that the
// DSP is genuinely correct at every offered rate — not merely that a rate is selectable —
// and it must honestly bound the one rate that is NOT offered (96 kHz).
//
// This test has two jobs:
//
//   1. VERIFY the rate-safe modules behave consistently at the two OFFERED rates
//      (44.1 / 48 kHz): a strip biquad (HP + EQ), the master-limiter clip stage, the
//      sampler's SRC, and MonoPredelay's wall-clock delay. "Consistent" means either a
//      frequency response that matches at a fixed Hz, or a time constant whose sample
//      count scales with fs so the WALL-CLOCK behaviour is invariant.
//
//   2. PIN the two modules the 2026-07-22 audit flagged as NOT rate-safe, so their known
//      limits cannot silently worsen and 96 kHz is provably out of scope here:
//        - MonoPredelay — its 500 ms buffer is 24001 samples; at 96 kHz that is only
//          ~250 ms, so a long predelay saturates. Pinned below.
//        - Freeverb (revmodel) — comb/allpass lengths are compile-time constants in
//          SAMPLES with no setSampleRate, so its reverb TIME (seconds) retunes with fs.
//          Pinned below, with the seconds-per-rate consequence printed.
//
// Modules the audit classified RATE-SAFE because their time constants derive from fs
// (dubwize delay time, graindr pitch) are NOT bespoke-tested here: this test covers the
// modules whose rate behaviour is load-bearing or non-obvious — the strip biquad/EQ, the
// memoryless clip, MonoPredelay's wall-clock delay, and the sampler SRC — plus the two the
// audit flagged as NOT rate-safe. Extending explicit 44.1/48 kHz coverage to dubwize delay,
// graindr pitch and MasterEq is tracked as a follow-up (see the story's Review Findings).
//
// Compile & run (from repo root):
//   c++ -std=c++17 -O2 -I native-preamp -I native-preamp/dsp -I native-preamp/dsp/freeverb \
//       -I native-preamp/dsp/sampletower \
//       native-preamp/dsp/freeverb/revmodel.cpp native-preamp/dsp/freeverb/comb.cpp \
//       native-preamp/dsp/freeverb/allpass.cpp native-preamp/dsp/sampletower/AudioFile.cpp \
//       tools/regression/native_rate_invariance_test.cpp -o /tmp/rate && /tmp/rate

#include "dsp/Strip.hpp"            // via -I native-preamp
#include "dsp/MasterLimiter.hpp"
#include "dsp/MonoPredelay.hpp"
#include "revmodel.hpp"             // via -I native-preamp/dsp/freeverb
#include "SampleVoice.hpp"          // via -I native-preamp/dsp/sampletower
#include "SampleBuffer.hpp"
#include "test_signal.hpp"
#include <cstdio>
#include <cmath>
#include <vector>
#include <functional>

namespace {

constexpr double kPi = 3.14159265358979323846;

// RMS of a buffer over [from, to).
float rms(const std::vector<float>& x, int from, int to) {
    double acc = 0.0; int n = 0;
    for (int i = from; i < to && i < (int)x.size(); ++i) { acc += (double)x[i]*x[i]; ++n; }
    return n ? (float)std::sqrt(acc / n) : 0.f;
}

// Steady-state linear gain of a configured Strip at frequency `hz`, at sample rate `fs`.
// Feeds a unit sine for ~0.3 s and measures output/input RMS over the settled tail.
float stripGainAtHz(float fs, float hz, const std::function<void(nxstrip::Strip&)>& cfg) {
    nxstrip::Strip s;
    s.setSampleRate(fs);
    cfg(s);
    const int N = (int)(0.3f * fs);
    std::vector<float> in(N), out(N);
    for (int n = 0; n < N; ++n) in[n] = std::sin(2.0*kPi*hz*n/fs);
    s.process(in.data(), out.data(), (uint32_t)N);
    const int from = N/2;                 // skip the transient
    const float gi = rms(in, from, N);
    const float go = rms(out, from, N);
    return gi > 0.f ? go/gi : 0.f;
}

inline float toDb(float lin) { return 20.f * std::log10(std::fmax(lin, 1e-9f)); }

} // namespace

int main() {
    int fails = 0;
    auto check = [&](bool ok, const char* msg) {
        std::printf("  %s %s\n", ok ? "PASS" : "FAIL", msg);
        if (!ok) ++fails;
    };

    const float f441 = 44100.f, f480 = 48000.f;

    // ─────────────────────────────────────────────────────────────────────────
    // 1a. Strip biquad (HP) — response at a fixed Hz must match across offered rates.
    // ─────────────────────────────────────────────────────────────────────────
    {
        auto cfgHp = [](nxstrip::Strip& s){ s.setHpOn(true); s.setHpFreq(1000.f); s.setHpQ(0.707f); };
        const float g441 = toDb(stripGainAtHz(f441, 200.f, cfgHp));  // 200 Hz, well below 1 kHz cutoff
        const float g480 = toDb(stripGainAtHz(f480, 200.f, cfgHp));
        std::printf("strip HP @200Hz (fc=1k): 44.1k=%.2f dB  48k=%.2f dB  (d=%.3f dB)\n",
                    g441, g480, std::fabs(g441 - g480));
        check(std::fabs(g441 - g480) < 0.35f,
              "strip HP: attenuation at 200 Hz matches at 44.1/48 kHz (biquad is rate-parameterized)");
        check(g480 < -18.f, "strip HP: 200 Hz is actually attenuated (~2nd-order rolloff), not a no-op");
    }

    // ─────────────────────────────────────────────────────────────────────────
    // 1b. Strip EQ (high shelf) — a +6 dB high boost must match across offered rates.
    // ─────────────────────────────────────────────────────────────────────────
    {
        auto cfgEq = [](nxstrip::Strip& s){ s.setEqOn(true); s.setEqHighGain(6.f); };
        const float g441 = toDb(stripGainAtHz(f441, 8000.f, cfgEq));
        const float g480 = toDb(stripGainAtHz(f480, 8000.f, cfgEq));
        std::printf("strip EQ high +6dB @8kHz: 44.1k=%.2f dB  48k=%.2f dB  (d=%.3f dB)\n",
                    g441, g480, std::fabs(g441 - g480));
        check(std::fabs(g441 - g480) < 0.6f,
              "strip EQ: +6 dB high boost at 8 kHz matches at 44.1/48 kHz");
    }

    // ─────────────────────────────────────────────────────────────────────────
    // 1c. Master-limiter CLIP stage — memoryless shaper, must be rate-INDEPENDENT.
    //     Same input sequence with prepare(44.1k) vs prepare(48k) => identical output.
    // ─────────────────────────────────────────────────────────────────────────
    {
        auto clipRun = [](float fs, std::vector<float>& L, std::vector<float>& R) {
            nx::MasterLimiter lim;
            lim.prepare(fs);
            lim.setLimiterEnabled(false);   // isolate the clip (limiter has fs-dependent ballistics)
            lim.setClipEnabled(true);
            lim.setKneeLin(0.5f);
            lim.setCeilingLin(1.0f);
            lim.process(L.data(), R.data(), (unsigned)L.size());
        };
        const int N = 2048;
        std::vector<float> L1(N), R1(N), L2(N), R2(N);
        for (int n = 0; n < N; ++n) {
            const float x = -1.6f + 3.2f * (float)n/(N-1);   // ramp through the knee/ceiling
            L1[n]=L2[n]=x; R1[n]=R2[n]=0.5f*x;
        }
        clipRun(f441, L1, R1);
        clipRun(f480, L2, R2);
        float maxd = 0.f;
        for (int n = 0; n < N; ++n)
            maxd = std::fmax(maxd, std::fmax(std::fabs(L1[n]-L2[n]), std::fabs(R1[n]-R2[n])));
        std::printf("master clip rate-independence: maxErr=%.3e over %d samples\n", maxd, N);
        check(maxd == 0.f, "master limiter clip: bit-identical at 44.1 vs 48 kHz (memoryless shaper)");
        check(std::fabs(L1[N-1]) <= 1.0f + 1e-6f, "master limiter clip: output respects the ceiling");
    }

    // ─────────────────────────────────────────────────────────────────────────
    // 2a. MonoPredelay — wall-clock delay invariant at the OFFERED rates; 500 ms fits.
    //     honest-limit: at 96 kHz the same 500 ms request SATURATES at ~250 ms (pinned).
    // ─────────────────────────────────────────────────────────────────────────
    auto predelayDelaySamples = [](float fs, float maxMs, float reqMs) -> int {
        nxdsp::MonoPredelay pd;
        pd.reset(fs, maxMs);
        pd.setDelayMs(reqMs);
        // Settle the slew with zeros (slew completes within 0.25 s by construction).
        for (int n = 0; n < (int)(0.4f*fs); ++n) (void)pd.processSample(0.f);
        // Impulse, then find the peak position in the output.
        const int W = (int)(0.6f*fs);
        int peakPos = 0; float peak = -1.f;
        for (int n = 0; n < W; ++n) {
            const float x = (n == 0) ? 1.f : 0.f;
            const float y = pd.processSample(x);
            if (std::fabs(y) > peak) { peak = std::fabs(y); peakPos = n; }
        }
        return peakPos;
    };
    {
        const int p441 = predelayDelaySamples(f441, 500.f, 100.f);
        const int p480 = predelayDelaySamples(f480, 500.f, 100.f);
        const float wc441 = p441 / f441, wc480 = p480 / f480;
        std::printf("predelay 100ms: 44.1k=%d smp (%.4fs)  48k=%d smp (%.4fs)\n",
                    p441, wc441, p480, wc480);
        check(std::fabs(wc441 - 0.100f) < 0.002f && std::fabs(wc480 - 0.100f) < 0.002f,
              "predelay: 100 ms is wall-clock-accurate at both offered rates");

        // 500 ms fits at both offered rates (cap = 24001 samples = 500 ms @48k, ~544 ms @44.1k).
        const int q480 = predelayDelaySamples(f480, 500.f, 500.f);
        std::printf("predelay 500ms @48k: %d smp (%.4fs)\n", q480, q480/f480);
        check(std::fabs(q480/f480 - 0.500f) < 0.003f,
              "predelay: 500 ms is exact at 48 kHz (within the 24001-sample cap)");

        // honest-limit PIN: 96 kHz saturates a 500 ms request near 250 ms.
        const int q96 = predelayDelaySamples(96000.f, 500.f, 500.f);
        std::printf("predelay 500ms @96k: %d smp (%.4fs)  <-- SATURATES (96k deferred)\n",
                    q96, q96/96000.f);
        check(q96/96000.f < 0.30f && q96/96000.f > 0.24f,
              "predelay HONEST-LIMIT: 96 kHz saturates ~250 ms (why 96k is deferred, not offered)");
    }

    // ─────────────────────────────────────────────────────────────────────────
    // 2b. Freeverb (revmodel) honest-limit PIN — no setSampleRate; decay is fixed in
    //     SAMPLES, so reverb TIME (seconds) retunes with fs. Pin the fixed decay so it
    //     cannot silently change, and print the seconds-per-rate consequence.
    // ─────────────────────────────────────────────────────────────────────────
    {
        revmodel rv;
        rv.setroomsize(0.5f); rv.setdamp(0.5f); rv.setwet(1.f); rv.setdry(0.f); rv.setwidth(1.f);
        rv.mute();
        const int N = 48000;                       // 2 s @ 48k, but the buffers are fs-agnostic
        std::vector<float> inL(N,0.f), inR(N,0.f), outL(N,0.f), outR(N,0.f);
        inL[0] = 1.f; inR[0] = 1.f;                // impulse
        rv.processreplace(inL.data(), inR.data(), outL.data(), outR.data(), N, 1);
        const float early = rms(outL, 1000, 5000);
        const float late  = rms(outL, 20000, 40000);
        std::printf("freeverb impulse tail: earlyRMS=%.4e lateRMS=%.4e (fixed in SAMPLES)\n",
                    early, late);
        std::printf("freeverb HONEST-LIMIT: this fixed sample-decay reads as different seconds per rate\n"
                    "   -> the SAME reverb is longer at 44.1k than it would be at 96k; 96k retune deferred.\n");
        check(late < early, "freeverb: tail decays (pin: late energy below early energy)");

        // TIGHT decay pin (deferred item, story-7.1 code review). The loose "a tail
        // exists / decays / is gradual" checks let a change to the comb/allpass delay
        // lengths (tuning.h) pass silently — the very thing the honest-limit narrative
        // above says is fixed. The impulse response is fully deterministic here
        // (fixed-length buffers, roomsize/damp/wet/dry pinned, target aarch64/NEON), so
        // pin the actual energies. Values measured 2026-07-23 on the crossbuild path;
        // a comb/allpass retune moves these by far more than the tolerance band.
        const float kEarlyRef = 2.6556e-02f, kLateRef = 7.0703e-04f;
        std::printf("   pin: earlyRMS %.4e (ref %.4e +-5%%)  lateRMS %.4e (ref %.4e +-10%%)\n",
                    early, kEarlyRef, late, kLateRef);
        check(std::fabs(early - kEarlyRef) <= 0.05f * kEarlyRef,
              "freeverb PIN: early tail energy matches the fixed comb/allpass decay (+-5%)");
        check(std::fabs(late - kLateRef) <= 0.10f * kLateRef,
              "freeverb PIN: late tail energy matches the fixed comb/allpass decay (+-10%)");
    }

    // ─────────────────────────────────────────────────────────────────────────
    // 2c/1d. Sampler SRC — a file authored at fileRate plays at its natural pitch on any
    //     host rate: increment = fileRate/hostRate, so WALL-CLOCK playout is invariant.
    // ─────────────────────────────────────────────────────────────────────────
    {
        const double fileRate = 44100.0;
        const int    fileLen  = 44100;             // 1.000 s of source material
        std::vector<std::vector<float>> ch(2, std::vector<float>(fileLen));
        for (int n = 0; n < fileLen; ++n) {
            const float s = std::sin(2.0*kPi*440.0*n/fileRate);
            ch[0][n] = s; ch[1][n] = s;
        }
        st::SampleBuffer sb(ch, (double)fileLen, fileRate);

        auto playoutWallClock = [&](double hostRate) -> double {
            st::SampleVoice v;
            v.swapBuffer(&sb);
            v.setHostSampleRate(hostRate);
            v.setSpeed(1.f);
            v.setLooping(false);
            v.start();
            long frames = 0;
            while (v.isPlaying() && frames < 4*fileLen) {
                float l = 0.f, r = 0.f;
                v.render(&l, &r, 1);
                ++frames;
            }
            v.swapBuffer(nullptr);                 // detach (do not delete stack buffer)
            return (double)frames / hostRate;
        };
        const double wc441 = playoutWallClock(44100.0);
        const double wc480 = playoutWallClock(48000.0);
        std::printf("sampler SRC playout: 44.1k=%.4fs  48k=%.4fs  (source=1.000s @44.1k)\n",
                    wc441, wc480);
        check(std::fabs(wc441 - 1.0) < 0.002 && std::fabs(wc480 - 1.0) < 0.002,
              "sampler SRC: a 44.1k-authored file plays for the same wall-clock at both host rates");
    }

    std::printf("native_rate_invariance_test: %s\n", fails == 0 ? "PASS" : "FAIL");
    return fails == 0 ? 0 : 1;
}
