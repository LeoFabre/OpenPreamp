// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// native_master_eq_skip_test.cpp — MasterEq skips its neutral (0 dB) bands.
//
// A 0 dB peaking biquad is an identity only on paper: in float its low bands
// (31-80 Hz, Q = 2, poles at radius ~0.999) amplify their own rounding noise to
// ~1e-3 of a low sine, and the flat EQ ran 26 biquads per sample for that.
// Proves, against a verbatim copy of the old always-on MasterEq (OldEq below):
//   (1) the param law puts the knob's 0 dB EXACTLY at norm 0.5 (the default), and
//       a flat EQ is a bit-exact passthrough;
//   (2) a chain whose bands never cross the deadband is bit-identical to the old
//       code (all 13 bands active, 1 s of a music-like signal);
//   (3) transitions, at 31 Hz (worst: slowest poles) and 1 kHz, on a -6 dBFS 40 Hz
//       sine and a music-like mix, entering 0 -> +0.5 / +12 dB and leaving back to
//       0: the max sample step around the change stays within the program's own
//       max step (and the always-on reference's step at the same change), and the
//       warm entry tracks the always-on reference. The naive alternatives (zero-
//       state entry, instant skip on exit) are printed for the record;
//   (4) the exit fade takes the band out of the chain after round(10 ms * fs);
//   (5) host timing of 1e6 16-frame blocks, old vs new (x86/ARM host, NOT the A53).
//
// Compile & run (from repo root):
//   c++ -std=c++17 -O2 -I native-preamp -I native-preamp/dsp \
//       tools/regression/native_master_eq_skip_test.cpp -o /tmp/meqskip && /tmp/meqskip

#include "dsp/MasterEq.h"
#include "Params.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace {

// Verbatim copy of MasterEq before 2026-11-16 (always-on, sample-outer).
class OldEq {
public:
    static constexpr int kNumBands = 13;
    void setSampleRate(float fs) { fs_ = fs; for (int b = 0; b < kNumBands; ++b) upd(b); }
    void setBandGainDb(int b, float dB) { gainDb_[b] = dB; upd(b); }
    void process(float* L, float* R, uint32_t n) {
        for (uint32_t i = 0; i < n; ++i) {
            float l = L[i], r = R[i];
            for (int b = 0; b < kNumBands; ++b) { l = bands_[0][b].process(l); r = bands_[1][b].process(r); }
            L[i] = l; R[i] = r;
        }
    }
private:
    void upd(int b) {
        bands_[0][b].setCoeffs(MasterEq::kBandFreqs[b], MasterEq::kQ, gainDb_[b], fs_);
        bands_[1][b].setCoeffs(MasterEq::kBandFreqs[b], MasterEq::kQ, gainDb_[b], fs_);
    }
    float fs_ = 48000.f;
    float gainDb_[kNumBands] = {0};
    eq13::BiquadPeakEQ bands_[2][kNumBands];
};

constexpr float    kFs    = 44100.f;
constexpr unsigned kBlock = 16;
constexpr unsigned kN     = 44096;        // ~1 s, a multiple of kBlock
constexpr unsigned kT     = 22048;        // the change, on a block boundary

// kind 0: -6 dBFS 40 Hz sine. kind 1: music-like (55/220/1500 Hz + LF-heavy noise).
std::vector<float> signal(int kind, float scale = 1.f) {
    std::vector<float> x(kN); unsigned r = 1; double p = 0.0;
    for (unsigned n = 0; n < kN; ++n) {
        if (kind == 0) { x[n] = 0.5f * (float)std::sin(2.0 * M_PI * 40.0 * n / kFs); continue; }
        r = r * 1664525u + 1013904223u;
        const float w = (float)(r >> 8) / 8388608.f - 1.f;
        p = 0.98 * p + 0.02 * w;
        x[n] = scale * (0.25f * (float)std::sin(2.0 * M_PI * 55.0 * n / kFs)
                      + 0.15f * (float)std::sin(2.0 * M_PI * 220.0 * n / kFs)
                      + 0.10f * (float)std::sin(2.0 * M_PI * 1500.0 * n / kFs)
                      + 2.f * (float)p + 0.02f * w);
    }
    return x;
}

// Run an EQ over x in kBlock blocks (mono signal on both channels), calling
// change(eq) before the block starting at kT. Returns the L output.
template <class Eq, class F>
std::vector<float> runEq(Eq& eq, const std::vector<float>& x, F change) {
    std::vector<float> y(kN);
    float L[kBlock], R[kBlock];
    for (unsigned n = 0; n < kN; n += kBlock) {
        if (n == kT) change(eq);
        std::memcpy(L, &x[n], sizeof L); std::memcpy(R, &x[n], sizeof R);
        eq.process(L, R, kBlock);
        std::memcpy(&y[n], L, sizeof L);
    }
    return y;
}

float maxStep(const std::vector<float>& y, unsigned a, unsigned b) {
    float m = 0.f;
    for (unsigned n = a + 1; n < b; ++n) m = std::max(m, std::fabs(y[n] - y[n - 1]));
    return m;
}
float maxErr(const std::vector<float>& a, const std::vector<float>& b, unsigned from, unsigned to) {
    float m = 0.f;
    for (unsigned n = from; n < to; ++n) m = std::max(m, std::fabs(a[n] - b[n]));
    return m;
}

int g_fails = 0;
void check(bool ok, const char* msg) {
    std::printf("  %s %s\n", ok ? "PASS" : "FAIL", msg);
    if (!ok) ++g_fails;
}

} // namespace

int main() {
    std::printf("native_master_eq_skip_test (fs %.0f, block %u)\n", kFs, kBlock);
    const unsigned fadeLen = (unsigned)std::lround(MasterEq::kFadeSeconds * kFs);

    // (1) the param law at the knob centre, and a flat EQ
    {
        const float c = param_conv::toEq13GainDb(0.5f);
        const float up = param_conv::toEq13GainDb(std::nextafter(0.5f, 1.f));
        const float dn = param_conv::toEq13GainDb(0.49f);
        std::printf("  toEq13GainDb: 0.5 -> %.9g dB, 0.5+1ulp -> %.3g dB, 0.49 -> %.3g dB (deadband %.2f dB)\n",
                    c, up, dn, MasterEq::kNeutralDb);
        check(c == 0.f, "the default / knob centre (norm 0.5) maps to EXACTLY 0.0f dB");
        check(std::fabs(up) <= MasterEq::kNeutralDb, "a knob a hair off centre stays inside the deadband");
        MasterEq eq; eq.setSampleRate(kFs);
        for (int b = 0; b < MasterEq::kNumBands; ++b) eq.setBandGainDb(b, c);
        const std::vector<float> x = signal(1);
        const std::vector<float> y = runEq(eq, x, [](MasterEq&) {});
        bool inChain = false;
        for (int b = 0; b < MasterEq::kNumBands; ++b) inChain |= eq.bandInChain(b);
        check(!inChain && std::memcmp(x.data(), y.data(), kN * sizeof(float)) == 0,
              "flat EQ (defaults): bit-exact passthrough, no band in the chain");
        OldEq old; old.setSampleRate(kFs);
        const std::vector<float> yo = runEq(old, x, [](OldEq&) {});
        std::printf("  old always-on flat EQ vs input: max |diff| = %.3g (the rounding noise the skip removes)\n",
                    maxErr(x, yo, 0, kN));
    }

    // (2) all bands active, never toggled: bit-identical to the old code
    {
        MasterEq eq; OldEq old; eq.setSampleRate(kFs); old.setSampleRate(kFs);
        const float g[13] = { 3.f, -2.f, 1.5f, -6.f, 4.f, 0.5f, -0.5f, 2.f, -3.f, 6.f, -1.f, 1.f, -12.f };
        for (int b = 0; b < 13; ++b) { eq.setBandGainDb(b, g[b]); old.setBandGainDb(b, g[b]); }
        const std::vector<float> x = signal(1, 0.5f);
        const std::vector<float> y  = runEq(eq,  x, [](MasterEq&) {});
        const std::vector<float> yo = runEq(old, x, [](OldEq&) {});
        check(std::memcmp(y.data(), yo.data(), kN * sizeof(float)) == 0,
              "all 13 bands active, never toggled: bit-identical to the old always-on EQ");
        // Mixed: some bands neutral. Differs from the old code ONLY by the removed
        // neutral-band rounding noise.
        MasterEq eq2; OldEq old2; eq2.setSampleRate(kFs); old2.setSampleRate(kFs);
        eq2.setBandGainDb(2, 4.f); old2.setBandGainDb(2, 4.f);
        eq2.setBandGainDb(9, -3.f); old2.setBandGainDb(9, -3.f);
        const std::vector<float> y2  = runEq(eq2,  x, [](MasterEq&) {});
        const std::vector<float> yo2 = runEq(old2, x, [](OldEq&) {});
        std::printf("  2 active + 11 neutral bands vs old: max |diff| = %.3g (old's neutral-band noise)\n",
                    maxErr(y2, yo2, 0, kN));
    }

    // (3) + (4) transitions, vs the old always-on EQ as the reference
    std::printf("  transitions (step = max |y[n]-y[n-1]| in [T-2, T+fade+64); program step = reference away from T):\n");
    for (int band : { 0, 8 })
    for (int kind = 0; kind < 2; ++kind)
    for (float g : { 0.5f, 12.f }) {
        const std::vector<float> x = signal(kind);
        const char* sig = kind == 0 ? "sine40" : "music ";
        const float hz = MasterEq::kBandFreqs[band];
        // ENTRY 0 -> g
        {
            MasterEq eq; OldEq ref; eq.setSampleRate(kFs); ref.setSampleRate(kFs);
            const auto y  = runEq(eq,  x, [&](MasterEq& e) { e.setBandGainDb(band, g); });
            const auto yr = runEq(ref, x, [&](OldEq& e)    { e.setBandGainDb(band, g); });
            // naive zero-state entry, for the record
            eq13::BiquadPeakEQ z; z.setCoeffs(hz, MasterEq::kQ, g, kFs);
            std::vector<float> yz(x); for (unsigned n = kT; n < kN; ++n) yz[n] = z.process(x[n]);
            const float prog = maxStep(yr, kT + 4410, kN);
            const float st = maxStep(y, kT - 2, kT + fadeLen + 64), rst = maxStep(yr, kT - 2, kT + fadeLen + 64);
            const float err = maxErr(y, yr, kT, kN);
            std::printf("    %5.0f Hz %s ENTRY 0->%4.1f dB: prog %.4f ref %.4f | new step %.4f err %.2g"
                        " | (zero-state: step %.4f err %.4f)\n", hz, sig, g, prog, rst, st, err,
                        maxStep(yz, kT - 2, kT + fadeLen + 64), maxErr(yz, yr, kT, kN));
            char msg[160];
            std::snprintf(msg, sizeof msg, "%.0f Hz %s entry 0->%.1f dB: step within the program's, tracks the reference", hz, sig, g);
            check(st <= 1.05f * std::max(prog, rst) && err < 2e-3f && eq.bandInChain(band), msg);
        }
        // EXIT g -> 0
        {
            MasterEq eq; OldEq ref; eq.setSampleRate(kFs); ref.setSampleRate(kFs);
            eq.setBandGainDb(band, g); ref.setBandGainDb(band, g);
            bool inBefore = false, outAfter = false;
            std::vector<float> y(kN);
            {
                float L[kBlock], R[kBlock];
                for (unsigned n = 0; n < kN; n += kBlock) {
                    if (n == kT) { inBefore = eq.bandInChain(band); eq.setBandGainDb(band, 0.f); }
                    std::memcpy(L, &x[n], sizeof L); std::memcpy(R, &x[n], sizeof R);
                    eq.process(L, R, kBlock);
                    std::memcpy(&y[n], L, sizeof L);
                    // Out exactly after the block holding sample fadeLen-1, not one before.
                    const unsigned endBlk = (fadeLen - 1) / kBlock + 1;
                    if (n == kT + (endBlk - 2) * kBlock) outAfter = eq.bandInChain(band);
                    if (n == kT + (endBlk - 1) * kBlock) outAfter = outAfter && !eq.bandInChain(band);
                }
            }
            const auto yr = runEq(ref, x, [&](OldEq& e) { e.setBandGainDb(band, 0.f); });
            // naive instant skip, for the record
            eq13::BiquadPeakEQ s; s.setCoeffs(hz, MasterEq::kQ, g, kFs);
            std::vector<float> ys(x); for (unsigned n = 0; n < kT; ++n) ys[n] = s.process(x[n]);
            const float prog = maxStep(yr, 4410, kT);
            const float st = maxStep(y, kT - 2, kT + fadeLen + 64), rst = maxStep(yr, kT - 2, kT + fadeLen + 64);
            const bool bitDryAfter = std::memcmp(&y[kT + fadeLen + kBlock], &x[kT + fadeLen + kBlock],
                                                 (kN - kT - fadeLen - kBlock) * sizeof(float)) == 0;
            std::printf("    %5.0f Hz %s EXIT %4.1f->0 dB:  prog %.4f ref %.4f | new step %.4f"
                        " | (instant skip: step %.4f)\n", hz, sig, g, prog, rst, st, maxStep(ys, kT - 2, kT + 64));
            char msg[160];
            std::snprintf(msg, sizeof msg, "%.0f Hz %s exit %.1f->0 dB: step within the program's, out of the chain after %u samples, then bit-exact dry",
                          hz, sig, g, fadeLen);
            check(st <= 1.05f * std::max(prog, rst) && inBefore && outAfter && bitDryAfter, msg);
        }
    }

    // (5) host timing (NOT the A53): 1e6 blocks of 16
    {
        const unsigned kBlocks = 1000000;
        float L[kBlock], R[kBlock];
        for (unsigned i = 0; i < kBlock; ++i) L[i] = R[i] = 0.1f * (float)std::sin(0.3 * i);
        auto timeIt = [&](auto& eq) {
            float sink = 0.f;
            const auto t0 = std::chrono::steady_clock::now();
            for (unsigned k = 0; k < kBlocks; ++k) {
                eq.process(L, R, kBlock);
                sink += L[k & 15];
                L[0] = R[0] = 0.1f;          // keep the signal alive, defeat hoisting
            }
            const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            if (sink == 12345.f) std::printf(" ");
            return s;
        };
        OldEq oldFlat; oldFlat.setSampleRate(kFs);
        MasterEq newFlat; newFlat.setSampleRate(kFs);
        MasterEq new3; new3.setSampleRate(kFs);
        new3.setBandGainDb(0, 3.f); new3.setBandGainDb(6, -2.f); new3.setBandGainDb(10, 1.5f);
        const double tOld = timeIt(oldFlat), tNew = timeIt(newFlat), t3 = timeIt(new3);
        std::printf("  host timing, 1e6 x 16-frame blocks: old (26 biquads always) %.3f s = %.1f ns/block |"
                    " new flat (0 biquads) %.3f s = %.1f ns/block | new, 3 bands active (6 biquads) %.3f s = %.1f ns/block\n",
                    tOld, tOld * 1e3, tNew, tNew * 1e3, t3, t3 * 1e3);
    }

    std::printf("native_master_eq_skip_test: %s\n", g_fails == 0 ? "PASS" : "FAIL");
    return g_fails == 0 ? 0 : 1;
}
