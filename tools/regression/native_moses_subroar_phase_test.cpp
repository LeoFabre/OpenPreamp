// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// native_moses_subroar_phase_test.cpp — subroar + Moses phase alignment.
//
// Moses splits into 4 bands (LR4 crossovers + allpass compensation). With every
// band at unity the recombined sum is an ALLPASS: flat magnitude, rotated phase.
// The subroar branch (slot3 -> valve_ = GrillDist, LP 50..250 Hz) bypasses Moses
// and is summed into the master next to Moses' output. One input feeding BOTH
// paths therefore sums, in the low end, a phase-rotated copy (Moses) with an
// unrotated, LP-filtered copy (subroar). MOSES_BYPASS removes the rotation, so
// any level difference between Moses ON and Moses BYPASS at the same settings is
// the cost of that rotation on the summed bass.
//
// Before the fix (2026-11-16, same table): up to 8 dB (slot3 0 dB, linear) and
// 35 dB (slot3 -6 dB, linear: near-cancellation at 80 Hz) between ON and BYPASS.
// The fix runs the subroar through Moses' own rotation, AP(xoB).AP(xoA).AP(xoC),
// after the valve, crossfaded off with MOSES_BYPASS. Part 1 below checks that
// topology claim numerically on a bare MultibandCompressor; part 2 is the table.
//
// Method: the REAL InputCore (real defaults, real routing), 44.1 kHz, 16-frame
// blocks, one sine on input A (in[0], -23 dBFS), inputs B/C/D silent. Slot5
// (dry/Moses) stays at its default (0 dB). Slot3 (subroar) defaults to 0 on every
// input, so it is set explicitly: off / 0 dB / -6 dB. Subroar drive: "lin"
// (Drive 0, Diode 0, Fold 0 — the shaper is ~linear at this level, Emphasis kept
// at its default, it is a linear shelf) and "def" (all subroar defaults: Drive 40,
// Diode 30, Emphasis 50 %). Fresh core per run; 1.5 s settle (the GrillDist DC
// block sits at 3 Hz), then the fundamental's level is read by a single-bin DFT
// over exactly 1 s (an integer number of cycles for every integer Hz), so the
// harmonics the valve adds at default drive are excluded from the number.
//
// Asserts: finite, below the master limiter threshold (so it never masks the
// comparison), |ON - BYPASS| <= 0.1 dB at every frequency in the linear runs and
// <= 0.25 dB at default drive. The ON column is the absolute response
// (subroar + Moses): its remaining low-mid dip is the subroar's own LP phase
// against the dry path, printed, not asserted.
//
// Compile & run (from repo root):
//   c++ -std=c++17 -O2 -I native-preamp -I native-preamp/dsp/freeverb \
//       -I native-preamp/dsp/sampletower \
//       native-preamp/dsp/freeverb/revmodel.cpp \
//       native-preamp/dsp/freeverb/comb.cpp \
//       native-preamp/dsp/freeverb/allpass.cpp \
//       native-preamp/dsp/sampletower/AudioFile.cpp \
//       tools/regression/native_moses_subroar_phase_test.cpp -o /tmp/msubphase && /tmp/msubphase

#include "InputCore.h"
#include "Params.h"
#include <cstdio>
#include <cmath>
#include <algorithm>
#include <complex>
#include <vector>

namespace {

constexpr float    kFs     = 44100.f;
constexpr unsigned kBlock  = 16;          // -p16, as on the device
constexpr unsigned kSettle = 66150;       // 1.5 s
constexpr unsigned kMeas   = 44100;       // 1 s -> integer cycles for integer Hz
constexpr float    kAmp    = 0.0708f;     // -23 dBFS on input A (default drive stays under the limiter)

struct Run { std::complex<double> fund; float peak; bool finite; };

// norm for a send at `db` dB on the capped send law (-60..0 dB, norm 1 = 0 dB).
float sendNorm(float db) { return db <= -60.f ? 0.f : (db + 60.f) / 60.f; }

Run runOne(float hz, bool mosesBypass, float roarSendDb, bool linearDrive) {
    InputCore* core = new InputCore();   // multi-MB: heap, never the stack
    core->setSampleRate(kFs);
    core->applyDefaults();
    core->loadSamples();
    core->setParam(ParamId::MOSES_BYPASS, mosesBypass ? 1.f : 0.f);
    core->setParam(ParamId::SENDS_A_G3, sendNorm(roarSendDb));
    if (linearDrive) {
        core->setParam(ParamId::SUBROAR_DRIVE, 0.f);
        core->setParam(ParamId::SUBROAR_DIODE, 0.f);
        core->setParam(ParamId::SUBROAR_FOLD,  0.f);
    }

    const double w = 2.0 * M_PI * (double)hz / (double)kFs;
    float a[kBlock], z[kBlock] = {0.f}, oL[kBlock], oR[kBlock];
    const float* in[4]  = { a, z, z, z };
    float*       out[2] = { oL, oR };
    std::complex<double> acc(0.0, 0.0);
    float peak = 0.f; bool finite = true;
    unsigned n = 0;
    while (n < kSettle + kMeas) {
        for (unsigned i = 0; i < kBlock; ++i) a[i] = kAmp * (float)std::sin(w * (double)(n + i));
        core->process(in, out, kBlock);
        for (unsigned i = 0; i < kBlock; ++i, ++n) {
            if (!std::isfinite(oL[i])) finite = false;
            if (n < kSettle) continue;
            const double ph = w * (double)n;
            acc += std::complex<double>((double)oL[i] * std::cos(ph), -(double)oL[i] * std::sin(ph));
            if (std::fabs(oL[i]) > peak) peak = std::fabs(oL[i]);
        }
    }
    delete core;
    // Amplitude of the fundamental relative to the input sine amplitude.
    return { acc * (2.0 / (double)kMeas) / (double)kAmp, peak, finite };
}

double db(const std::complex<double>& c) { return 20.0 * std::log10(std::abs(c) + 1e-30); }

// Part 1: Moses at unity (constructor defaults: ratio 1, makeup 0 dB, no kill)
// vs a cascade of LR allpasses. Max |difference| over 1 s of white noise.
// full = AP(xoB).AP(xoA).AP(xoC); otherwise the wrong hypothesis AP(xoA) alone.
float topologyErr(float fs, float xoA, float xoB, float xoC, bool full) {
    moses::MultibandCompressor m;
    m.prepare(fs, 2, kBlock);
    m.reset();
    m.setCrossovers(xoA, xoB, xoC);
    moses::LinkwitzRileyFilter ap[3];
    const float hz[3] = { xoB, xoA, xoC };
    for (int k = 0; k < 3; ++k) {
        ap[k].prepare(fs, 1);
        ap[k].setType(moses::LinkwitzRileyFilter::Type::allpass);
        ap[k].setCutoffFrequency(hz[k]);
    }
    unsigned rng = 12345u;
    float x[kBlock], yL[kBlock], yR[kBlock], err = 0.f;
    const float* in[2] = { x, x };
    float* out[2] = { yL, yR };
    for (unsigned n = 0; n < (unsigned)fs; n += kBlock) {
        for (unsigned i = 0; i < kBlock; ++i) {
            rng = rng * 1664525u + 1013904223u;
            x[i] = 0.25f * ((float)(rng >> 8) / 8388608.f - 1.f);
        }
        m.process(in, out, kBlock);
        for (unsigned i = 0; i < kBlock; ++i) {
            float y = x[i];
            if (full) y = ap[2].processSample(0, ap[0].processSample(0, y));
            y = ap[1].processSample(0, y);
            err = std::max(err, std::fabs(yL[i] - y));
        }
    }
    return err;
}

} // namespace

int main() {
    // Default crossovers, from defaultNorm() through param_conv::toMosesXoverHz.
    const float xoA = param_conv::toMosesXoverHz(0.01535f);
    const float xoB = param_conv::toMosesXoverHz(0.00367f);
    const float xoC = param_conv::toMosesXoverHz(0.33244f);
    std::printf("native_moses_subroar_phase_test\n");
    std::printf("default Moses crossovers: B(low)=%.1f Hz  A(mid)=%.1f Hz  C(high)=%.1f Hz\n",
                xoB, xoA, xoC);
    std::printf("subroar LPF default: %.0f Hz (SUBROAR_LPF_FREQ 0.5); input A sine %.0f dBFS, fs %.0f, block %u\n",
                param_conv::toSubroarLpf(0.5f), 20.0 * std::log10(kAmp), kFs, kBlock);
    const float topoFull = topologyErr(kFs, xoA, xoB, xoC, true);
    const float topoPart = topologyErr(kFs, xoA, xoB, xoC, false);
    std::printf("part 1: Moses(unity) vs AP(B).AP(A).AP(C): max |err| = %.3g on noise at -12 dBFS"
                " (vs AP(A) alone: %.3g)\n", topoFull, topoPart);
    std::printf("levels = fundamental at the master bus re the input sine, dB; diff = Moses ON - BYPASS\n");
    std::printf("ON = absolute response (subroar + Moses)\n\n");

    const float freqs[] = { 20, 30, 40, 50, 60, 63, 70, 75, 80, 90, 100, 125, 160,
                            200, 225, 250, 280, 315, 400 };
    struct Cfg { const char* name; float sendDb; bool lin; };
    const Cfg cfgs[] = {
        { "roar 0dB lin",  0.f,  true  },
        { "roar -6dB lin", -6.f, true  },
        { "roar 0dB def",  0.f,  false },
        { "roar -6dB def", -6.f, false },
    };
    constexpr int kNC = sizeof(cfgs) / sizeof(cfgs[0]);

    bool allFinite = true;
    float maxPeak = 0.f;
    double maxAbsDiff[kNC] = {0}, maxAbsDiffLow[kNC] = {0};
    float  maxAt[kNC] = {0};
    double minOn[kNC], maxOn[kNC]; float minOnAt[kNC] = {0};
    for (int k = 0; k < kNC; ++k) { minOn[k] = 1e9; maxOn[k] = -1e9; }

    std::printf("  Hz  | ref(off) ON  BYP  diff  rot.deg |");
    for (const Cfg& c : cfgs) std::printf(" %-13s ON    BYP   diff |", c.name);
    std::printf("\n");
    for (float hz : freqs) {
        const Run refOn  = runOne(hz, false, -100.f, true);
        const Run refByp = runOne(hz, true,  -100.f, true);
        allFinite &= refOn.finite && refByp.finite;
        // Moses' own rotation at hz: phase(ON) - phase(BYPASS), wrapped to (-180, 180].
        double rot = (std::arg(refOn.fund) - std::arg(refByp.fund)) * 180.0 / M_PI;
        while (rot > 180.0) rot -= 360.0;
        while (rot <= -180.0) rot += 360.0;
        std::printf(" %4.0f | %+6.2f %+6.2f %+5.2f %+7.1f |", hz, db(refOn.fund), db(refByp.fund),
                    db(refOn.fund) - db(refByp.fund), rot);
        for (int k = 0; k < kNC; ++k) {
            const Run on  = runOne(hz, false, cfgs[k].sendDb, cfgs[k].lin);
            const Run byp = runOne(hz, true,  cfgs[k].sendDb, cfgs[k].lin);
            allFinite &= on.finite && byp.finite;
            maxPeak = std::max(maxPeak, std::max(on.peak, byp.peak));
            const double d = db(on.fund) - db(byp.fund);
            if (std::fabs(d) > maxAbsDiff[k]) { maxAbsDiff[k] = std::fabs(d); maxAt[k] = hz; }
            if (hz <= 250.f && std::fabs(d) > maxAbsDiffLow[k]) maxAbsDiffLow[k] = std::fabs(d);
            if (db(on.fund) < minOn[k]) { minOn[k] = db(on.fund); minOnAt[k] = hz; }
            maxOn[k] = std::max(maxOn[k], db(on.fund));
            std::printf(" %13s %+6.2f %+6.2f %+5.2f |", "", db(on.fund), db(byp.fund), d);
        }
        std::printf("\n");
    }

    std::printf("\nmax |ON - BYPASS| per config (all freqs / <= 250 Hz):\n");
    for (int k = 0; k < kNC; ++k)
        std::printf("  %-14s %6.4f dB at %.0f Hz   (<=250 Hz: %6.4f dB)%s\n", cfgs[k].name,
                    maxAbsDiff[k], maxAt[k], maxAbsDiffLow[k],
                    maxAbsDiff[k] > 2.0 ? "   > 2 dB" : (maxAbsDiff[k] > 1.0 ? "   > 1 dB" : ""));
    std::printf("absolute response (ON) range per config, 20..400 Hz (the subroar's own LP vs dry):\n");
    for (int k = 0; k < kNC; ++k)
        std::printf("  %-14s %+6.2f .. %+6.2f dB, min at %.0f Hz\n", cfgs[k].name, minOn[k], maxOn[k], minOnAt[k]);
    const float limThr = std::pow(10.f, -1.f / 20.f);   // MASTER_LIM_THRESHOLD default -1 dBFS
    std::printf("max master bus peak over all runs: %.3f (limiter threshold %.3f)\n", maxPeak, limThr);

    int fails = 0;
    auto check = [&](bool ok, const char* msg) {
        std::printf("  %s %s\n", ok ? "PASS" : "FAIL", msg); if (!ok) ++fails; };
    check(allFinite, "all runs finite");
    check(maxPeak < limThr, "master bus stays below the limiter threshold (comparison not masked)");
    check(topoFull < 1e-4f && topoPart > 1e-2f,
          "Moses at unity == AP(xoB).AP(xoA).AP(xoC) (and != AP(xoA) alone)");
    for (int k = 0; k < kNC; ++k) {
        char msg[128];
        const double tol = cfgs[k].lin ? 0.1 : 0.25;
        std::snprintf(msg, sizeof msg, "%s: |ON - BYPASS| <= %.2f dB at every frequency", cfgs[k].name, tol);
        check(maxAbsDiff[k] <= tol, msg);
    }
    std::printf("native_moses_subroar_phase_test: %s\n", fails == 0 ? "PASS" : "FAIL");
    return fails == 0 ? 0 : 1;
}
