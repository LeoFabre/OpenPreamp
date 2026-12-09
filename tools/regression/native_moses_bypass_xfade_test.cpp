// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// native_moses_bypass_xfade_test.cpp — MOSES_BYPASS 10 ms crossfade.
//
// Moses at unity is an ALLPASS, not the dry signal: at 60 Hz the default
// crossovers rotate the phase by ~170 deg. A hard Moses <-> dry switch therefore
// jumps the waveform by up to ~2x its amplitude (a click). The bypass now walks a
// linear equal-gain crossfade over round(10 ms * fs) samples; settled at either
// end it must be BIT-EXACT the old hard switch.
//
// Real InputCores (real defaults, real routing), 16-frame blocks, the same 60 Hz
// sine at -1.9 dBFS on input A (under the -1 dBFS master limiter, so the limiter
// never touches the comparison):
//   A   never bypassed                         -> pure Moses output
//   R   bypassed during warmup                  -> dry
//   B   bypass ON at t0, OFF at t1              -> the instance under test
//   S   bypassed from the first sample (snapped by setSampleRate, no fade)
//   SK  same as S with all four Moses bands KILLED
// Proofs:
//   (1) bit-exact steady states (the fast path is the old code): B == A before
//       t0; S == SK over the whole run, i.e. bypassed, the output does not depend
//       on Moses at all — the plain dry copy, no multiply. After the fades, the bus
//       is bit-identical to R (ON) and to A (back OFF). That last part needs the
//       flat MasterEq to be a true passthrough (neutral bands skipped since
//       2026-11-16): its always-on 0 dB biquads used to turn any history
//       difference into persistent LF rounding noise (~1e-3 of the signal). The
//       crossfade position itself must land on EXACTLY 1.f / 0.f as well.
//   (2) the max sample-to-sample step of B across both toggles stays within the
//       sine's own max step plus the fade's slope bound max|dry-Moses| / len; the
//       hard switch the old code did is printed for the record (at t0, and its
//       worst case over a period, max|dry-Moses|).
//   (3) the fade length: after k blocks the position is 16k/len (to float
//       rounding), < 1 until the block holding sample len-1 and exactly 1.f from it
//       (441 samples at 44.1 kHz, 480 at 48 kHz: from fs, not hardcoded); the same
//       on the way back. On the bus, the Moses fraction y = (B-R)/(A-R), read where
//       |A-R| > 0.5, follows the same line (to 1e-4).
// t0 is placed on the block boundary nearest the worst dry-vs-Moses gap, so the
// toggle is taken where a hard switch hurts the most.
//
// Compile & run (from repo root):
//   c++ -std=c++17 -O2 -I native-preamp -I native-preamp/dsp/freeverb \
//       -I native-preamp/dsp/sampletower \
//       native-preamp/dsp/freeverb/revmodel.cpp \
//       native-preamp/dsp/freeverb/comb.cpp \
//       native-preamp/dsp/freeverb/allpass.cpp \
//       native-preamp/dsp/sampletower/AudioFile.cpp \
//       tools/regression/native_moses_bypass_xfade_test.cpp -o /tmp/mbxfade && /tmp/mbxfade

#include "InputCore.h"
#include "Params.h"
#include <cstdio>
#include <cmath>
#include <algorithm>
#include <vector>

namespace {

constexpr unsigned kBlock = 16;
constexpr float    kHz    = 60.f;
constexpr float    kAmp   = 0.8f;   // -1.9 dBFS: near full scale, under the limiter

// bypassFromStart: MOSES_BYPASS written after applyDefaults, then setSampleRate()
// again, which snaps the crossfade to its target — bypassed from sample 0.
InputCore* makeCore(float fs, bool killAll, bool bypassFromStart) {
    InputCore* c = new InputCore();   // multi-MB: heap, never the stack
    c->setSampleRate(fs);
    c->applyDefaults();
    c->loadSamples();
    if (killAll) {
        c->setParam(ParamId::MOSES_BAND1_KILL, 1.f);
        c->setParam(ParamId::MOSES_BAND2_KILL, 1.f);
        c->setParam(ParamId::MOSES_BAND3_KILL, 1.f);
        c->setParam(ParamId::MOSES_BAND4_KILL, 1.f);
    }
    if (bypassFromStart) {
        c->setParam(ParamId::MOSES_BYPASS, 1.f);
        c->setSampleRate(fs);
    }
    return c;
}

// Run `total` samples (a multiple of kBlock); the bypass param is written before
// the block starting at sample `onAt` (1) and `offAt` (0); pass a value >= total
// to never toggle. `mix`, if given, receives mosesBypassMix() after every block.
std::vector<float> run(InputCore* c, float fs, unsigned total, unsigned onAt, unsigned offAt,
                       std::vector<float>* mix = nullptr) {
    std::vector<float> y(total);
    float a[kBlock], z[kBlock] = {0.f}, oL[kBlock], oR[kBlock];
    const float* in[4]  = { a, z, z, z };
    float*       out[2] = { oL, oR };
    const double w = 2.0 * M_PI * (double)kHz / (double)fs;
    for (unsigned n = 0; n < total; n += kBlock) {
        if (n == onAt)  c->setParam(ParamId::MOSES_BYPASS, 1.f);
        if (n == offAt) c->setParam(ParamId::MOSES_BYPASS, 0.f);
        for (unsigned i = 0; i < kBlock; ++i) a[i] = kAmp * (float)std::sin(w * (double)(n + i));
        c->process(in, out, kBlock);
        for (unsigned i = 0; i < kBlock; ++i) y[n + i] = oL[i];
        if (mix) mix->push_back(c->mosesBypassMix());
    }
    delete c;
    return y;
}

bool same(const std::vector<float>& x, const std::vector<float>& y, unsigned from, unsigned to) {
    for (unsigned n = from; n < to; ++n) if (x[n] != y[n]) return false;   // bit-exact
    return true;
}
float maxStep(const std::vector<float>& x, unsigned from, unsigned to) {
    float m = 0.f;
    for (unsigned n = from + 1; n < to; ++n) m = std::max(m, std::fabs(x[n] - x[n - 1]));
    return m;
}

int g_fails = 0;
void check(bool ok, const char* msg) {
    std::printf("  %s %s\n", ok ? "PASS" : "FAIL", msg);
    if (!ok) ++g_fails;
}

void testAt(float fs) {
    const unsigned len    = (unsigned)std::lround(0.010f * fs);   // expected fade length
    const unsigned endBlk = (len - 1) / kBlock + 1;                // fade blocks, sample len-1 in the last
    const unsigned warm   = (unsigned)fs / kBlock * kBlock;        // ~1 s settle
    const unsigned period = (unsigned)std::lround(fs / kHz);
    const unsigned seg    = ((unsigned)(0.2f * fs) / kBlock) * kBlock;
    const unsigned total  = warm + 3 * seg;
    std::printf("\nfs = %.0f Hz: fade len expected = %u samples (10 ms) -> %u blocks of %u\n",
                fs, len, endBlk, kBlock);

    const std::vector<float> A  = run(makeCore(fs, false, false), fs, total, total, total);
    const std::vector<float> R  = run(makeCore(fs, false, false), fs, total, 0, total);
    const std::vector<float> S  = run(makeCore(fs, false, true),  fs, total, total, total);
    const std::vector<float> SK = run(makeCore(fs, true,  true),  fs, total, total, total);

    // Worst dry-vs-Moses gap over one period after warmup -> place t0 there.
    unsigned worst = warm; float gap = 0.f;
    for (unsigned n = warm; n < warm + period; ++n)
        if (std::fabs(R[n] - A[n]) > gap) { gap = std::fabs(R[n] - A[n]); worst = n; }
    const unsigned t0 = (worst + kBlock / 2) / kBlock * kBlock;
    const unsigned t1 = t0 + seg;

    std::vector<float> mixB;
    const std::vector<float> B = run(makeCore(fs, false, false), fs, total, t0, t1, &mixB);

    // (1) bit-exact steady states
    check(!same(A, R, warm, warm + period), "sanity: Moses output differs from dry (allpass)");
    check(same(B, A, 0, t0), "bypass OFF: bit-identical to the never-bypassed run");
    check(same(S, SK, 0, total), "bypass ON: bit-identical with Moses' bands all killed (pure dry copy)");
    // Since MasterEq skips its neutral bands (2026-11-16) the flat master bus keeps
    // no rounding history, so the fade's end is now provable on the bus as well.
    check(same(B, R, t0 + len - 1, t1), "bus after the fade-in: bit-identical to the dry run");
    check(same(B, A, t1 + len - 1, total), "bus after the fade-back: bit-identical to the never-bypassed run");

    // (3) fade length, on the crossfade position (one reading per block)
    auto fadeOk = [&](unsigned tStart, bool up) {
        const unsigned b0 = tStart / kBlock;          // block holding the first fade sample
        bool ok = (mixB[b0 - 1] == (up ? 0.f : 1.f)); // nothing moved before the toggle
        for (unsigned k = 1; k <= endBlk + 4; ++k) {
            const float x   = mixB[b0 + k - 1];       // position after k blocks of fade
            const float lin = (float)(k * kBlock) / (float)len;
            if (k >= endBlk) ok &= (x == (up ? 1.f : 0.f));            // landed, exactly
            else             ok &= std::fabs(x - (up ? lin : 1.f - lin)) < 1e-5f
                                   && x != (up ? 1.f : 0.f);           // not early
        }
        return ok;
    };
    std::printf("  position after %u blocks: in %.9g, out %.9g; one block earlier: in %.6f, out %.6f\n",
                endBlk, mixB[t0 / kBlock + endBlk - 1], mixB[t1 / kBlock + endBlk - 1],
                mixB[t0 / kBlock + endBlk - 2], mixB[t1 / kBlock + endBlk - 2]);
    check(fadeOk(t0, true),  "fade-in: linear, lands on exactly 1.f in the block holding sample len-1");
    check(fadeOk(t1, false), "fade-back: linear, lands on exactly 0.f in the block holding sample len-1");
    check(mixB[t1 / kBlock - 1] == 1.f && mixB.back() == 0.f,
          "settled ON / OFF on exact 1.f / 0.f (the bit-exact fast paths of (1))");

    // The same fade on the bus: Moses fraction y = (B-R)/(A-R).
    float shapeErr = 0.f; unsigned used = 0;
    for (int pass = 0; pass < 2; ++pass) {
        const unsigned ts = pass == 0 ? t0 : t1;
        for (unsigned n = ts; n < ts + len + kBlock; ++n) {
            const float d = A[n] - R[n];
            if (std::fabs(d) < 0.5f) continue;
            const float lin = std::min(1.f, (float)(n - ts + 1) / (float)len);
            const float exp = pass == 0 ? 1.f - lin : lin;
            shapeErr = std::max(shapeErr, std::fabs((B[n] - R[n]) / d - exp)); ++used;
        }
    }
    std::printf("  on the bus: max |y - linear| = %.2g over %u samples\n", shapeErr, used);
    check(used > len / 2 && shapeErr < 1e-4f, "bus follows the linear crossfade (Moses fraction y)");

    // (2) click: per-sample step across the toggles vs the sine's own step
    const float sineStep = maxStep(A, warm, warm + period);
    const float xfStep   = std::max(maxStep(B, t0 - kBlock, t0 + len + kBlock),
                                    maxStep(B, t1 - kBlock, t1 + len + kBlock));
    const float bound    = sineStep + gap / (float)len;                // derivative + fade slope
    const float hardAtT0 = std::fabs(R[t0] - A[t0 - 1]);               // what the old switch did here
    std::printf("  sine max step %.5f | crossfade max step %.5f (bound %.5f) | hard switch at t0 %.5f,"
                " worst case %.5f (= max|dry-Moses|, %.0fx the sine step)\n",
                sineStep, xfStep, bound, hardAtT0, gap, gap / sineStep);
    check(xfStep <= bound * 1.02f, "crossfade step <= sine step + max|dry-Moses|/len (no click)");
    check(hardAtT0 > 10.f * xfStep, "a hard switch at the same instant would jump > 10x more");
}

} // namespace

int main() {
    std::printf("native_moses_bypass_xfade_test: 60 Hz sine at %.1f dBFS on input A, block %u\n",
                20.0 * std::log10(kAmp), kBlock);
    testAt(44100.f);
    testAt(48000.f);
    std::printf("native_moses_bypass_xfade_test: %s\n", g_fails == 0 ? "PASS" : "FAIL");
    return g_fails == 0 ? 0 : 1;
}
