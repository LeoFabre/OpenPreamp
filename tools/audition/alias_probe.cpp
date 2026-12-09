// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// alias_probe.cpp — separate HARMONIC distortion from ALIASING for the master
// clip stage, so the ADAA corner's HF deficit vs a raw hard clipper can be
// attributed rather than guessed.
//
// The listening A/B (2026-07-21) showed the raw hard-clip branch carrying ~0.54 dB
// MORE >5 kHz energy than the ADAA corner on real program. That surplus is one of
// two things with opposite verdicts:
//
//   - aliasing        : inharmonic, folded down from above Nyquist. Suppressing it
//                       is exactly ADAA's job; its presence is a defect even when
//                       it reads as "more open".
//   - lost harmonics  : ADAA-1 carries an inherent first-order-hold HF droop, so it
//                       also attenuates LEGITIMATE harmonics. That is a real cost.
//
// Music cannot separate them. A single sine can, if the bins are chosen so that no
// harmonic ever lands on an alias:
//
//   fs/N is the bin spacing; pick the fundamental at an EXACT bin b (odd), so
//   harmonic k lands exactly on bin (k*b mod N), folded to [0, N/2]. With N a power
//   of two and b odd, k1*b == k2*b (mod N) needs k1-k2 == 0 (mod N), and a fold
//   collision k1*b == -(k2*b) needs k1+k2 == 0 (mod N) — neither happens for the
//   k range used here. Exact-bin placement also means ZERO spectral leakage, so no
//   window is needed and the noise floor stays at float precision.
//
// Writes raw float32 (not WAV): 24-bit quantisation would put a -140 dB floor under
// a measurement whose whole point is small inharmonic residues.
//
// Build/run: see alias-probe.sh (same container as render-ab.sh).

#include "MasterLimiter.hpp"
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <vector>
#include <string>

static constexpr float    kFs   = 48000.f;
static constexpr unsigned kN    = 65536;   // power of two -> exact bin arithmetic
static unsigned kBin = 3793;               // odd; f0 = 3793*48000/65536 ~= 2778.2 Hz
static constexpr unsigned kBlk  = 64;
static constexpr float    kCeil = nx::MasterLimiter::kDefaultCeilingLin;

static inline float hardClip(float x)
{
    return std::fmax(-kCeil, std::fmin(x, kCeil));
}

// The shipped corner curve, applied SAMPLE-WISE with no anti-aliasing.
//
// This is the control that makes the experiment valid. Comparing the ADAA corner
// against a plain hard clip confounds two changes at once — a hard clip is a
// DIFFERENT CURVE (it bends only at the ceiling, the corner starts at the knee) —
// so any difference cannot be attributed to ADAA. Same curve, ADAA on vs off, is
// the only comparison that isolates it.
//
// Reproduced here rather than exposed from MasterLimiter: the DSP header should not
// grow a public naive path that exists purely to be a test fixture. Must stay in
// step with MasterLimiter::softClip() — note that is now the ONLY shaper entry
// point; the separate shape() / shapeAntideriv() helpers this comment used to name
// were folded away or deleted when ADAA was removed on 2026-07-21.
//
// kKnee mirrors the class DEFAULT. MasterLimiter::setKneeLin() is runtime-settable
// and there is no accessor to read it back, so if that default ever moves, this
// constant must move with it or the "same curve" control silently stops being the
// same curve — which is the single property this whole measurement rests on.
static constexpr float kKnee    = nx::MasterLimiter::kDefaultKneeLin; // -3 dBFS, class default
static constexpr float kCornerW = nx::MasterLimiter::kCornerW;

static inline float shapeNaive(float x)
{
    const float a = std::fabs(x);
    // Keyed off min(knee, ceiling), matching the shipped shaper. With kCeil > kKnee
    // hard-coded here the two are equivalent, but the real stage had exactly this
    // bug — transparency keyed off the knee alone passed signal straight through
    // above a ceiling set below the knee — and a divergent control is worthless.
    if (a <= std::fmin(kKnee, kCeil)) return x;
    const float W = kCornerW * (kCeil - kKnee);
    if (a >= kKnee + W) return std::copysign(kCeil, x);
    const float t  = (a - kKnee) / W;
    const float t2 = t * t;
    const float t6 = t2 * t2 * t2;
    return std::copysign(kKnee + W * (t - t6 * (1.f / 6.f)), x);
}

// Antiderivative of shapeNaive. This has NO counterpart in MasterLimiter any more —
// the class's shapeAntideriv() was deleted with the ADAA wrapper. It survives here
// solely to build branch D below, the ungated-ADAA diagnostic, which is what proved
// the gate (not the ADAA maths) was the fault. Keep it in step with shapeNaive.
static inline float shapeAntiderivNaive(float x)
{
    const float a  = std::fabs(x);
    const float k2 = 0.5f * kKnee * kKnee;
    if (a <= kKnee) return 0.5f * a * a;
    const float W = kCornerW * (kCeil - kKnee);
    if (a >= kKnee + W)
        return k2 + W * kKnee + (10.f / 21.f) * W * W + kCeil * (a - kKnee - W);
    const float t  = (a - kKnee) / W;
    const float t2 = t * t;
    const float t7 = t2 * t2 * t2 * t;
    return k2 + W * (kKnee * t + W * (0.5f * t2 - t7 * (1.f / 42.f)));
}

static void dump(const std::string& path, const std::vector<float>& v)
{
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) { std::fprintf(stderr, "cannot write %s\n", path.c_str()); std::exit(2); }
    std::fwrite(v.data(), sizeof(float), v.size(), f);
    std::fclose(f);
    std::printf("wrote %s (%zu samples)\n", path.c_str(), v.size());
}

int main(int argc, char** argv)
{
    const std::string outDir = (argc > 1) ? argv[1] : "tools/audition/probe";
    const float driveDb      = (argc > 2) ? std::atof(argv[2]) : 6.0f;
    if (argc > 3) kBin = unsigned(std::atoi(argv[3]));

    // The bin is load-bearing, so it is validated rather than trusted. Harmonic-vs-
    // alias separation needs the fundamental on an EXACT bin with b odd and N a power
    // of two (see the header): with b even, gcd(b, N) > 1 and harmonics collide onto
    // alias bins, so the measurement silently attributes garbage — the exact failure
    // this tool exists to prevent. atoi() also yields 0 for non-numeric input.
    if (kBin == 0 || (kBin % 2u) == 0u || kBin >= kN / 2u)
    {
        std::fprintf(stderr,
                     "alias_probe: bin must be ODD, non-zero and < N/2 (=%u); got '%s' -> %u\n"
                     "             an even bin collides harmonics onto alias bins and the\n"
                     "             harmonic/alias split becomes meaningless.\n",
                     kN / 2u, (argc > 3) ? argv[3] : "(default)", kBin);
        return 2;
    }

    const double f0   = double(kBin) * double(kFs) / double(kN);
    const float  amp  = std::pow(10.f, driveDb / 20.f) * kCeil;

    std::printf("f0 = %.4f Hz (bin %u of %u)   drive = %+.1f dB (peak %.4f, ceiling %.1f)\n",
                f0, kBin, kN, driveDb, amp, kCeil);

    // ── the source: an exact-bin sine ────────────────────────────────────────
    std::vector<float> src(kN);
    for (unsigned i = 0; i < kN; ++i)
        src[i] = amp * float(std::sin(2.0 * M_PI * double(kBin) * double(i) / double(kN)));

    // ── branch A: raw hard clip, no anti-aliasing (what branch 3 really was) ──
    std::vector<float> vHard(kN);
    for (unsigned i = 0; i < kN; ++i) vHard[i] = hardClip(src[i]);

    // ── branch B: the SHIPPED stage, via the real class ──────────────────────
    // Limiter off so only the clip stage is under test; blocked so any state a
    // future shaper introduces crosses block boundaries as it does in the engine.
    std::vector<float> vShipped = src, scratchR = src;
    {
        nx::MasterLimiter lim;
        lim.prepare(kFs);
        lim.setLimiterEnabled(false);
        lim.setClipEnabled(true);
        for (unsigned off = 0; off < kN; off += kBlk)
            lim.process(&vShipped[off], &scratchR[off], kBlk);
    }

    // ── branch C: the SAME corner curve, naive (the control that isolates ADAA) ─
    std::vector<float> vNaive(kN);
    for (unsigned i = 0; i < kN; ++i) vNaive[i] = shapeNaive(src[i]);

    // ── branch D: ADAA with the knee GATE REMOVED — the diagnostic ────────────
    // HISTORICAL, and kept deliberately. Until 2026-07-21 softClip() short-circuited
    // to `return x` when both x and x[n-1] sat below the knee, to keep the sub-knee
    // region bit-exact. But ADAA carries a half-sample group delay and the linear
    // short-circuit did not, so every knee crossing stepped between a delayed and an
    // undelayed output. This branch applies ADAA unconditionally: it dropped the
    // alias floor BELOW the naive branch, which is what proved the gate rather than
    // the ADAA maths was the fault, and sent the wrapper to the bin.
    //
    // The shipped stage no longer has any of this — branch B is stateless. Branch D
    // stays as the standing counter-example for the next person who proposes ADAA.
    std::vector<float> vNoGate(kN);
    {
        float xPrev = 0.f;
        for (unsigned i = 0; i < kN; ++i)
        {
            const float x = src[i], x0 = xPrev;
            xPrev = x;
            const float dx = x - x0;
            const float y  = (std::fabs(dx) <= 1e-5f)
                           ? shapeNaive(0.5f * (x + x0))
                           : (shapeAntiderivNaive(x) - shapeAntiderivNaive(x0)) / dx;
            vNoGate[i] = std::fmax(-kCeil, std::fmin(y, kCeil));
        }
    }

    dump(outDir + "/src.f32",   src);
    dump(outDir + "/hard.f32",  vHard);
    dump(outDir + "/naive.f32", vNaive);
    dump(outDir + "/shipped.f32", vShipped);
    dump(outDir + "/nogate.f32", vNoGate);

    // Write the parameters the analyser needs INTO the dump directory. They used to
    // be printed to stdout and re-supplied by hand via a PROBE_BIN env var, so
    // analysing a directory without re-exporting the same value classified every bin
    // wrongly and printed plausible-looking dB figures — a silent wrong answer, which
    // is worse than a crash for a measurement tool.
    {
        const std::string mp = outDir + "/meta.txt";
        FILE* mf = std::fopen(mp.c_str(), "w");
        if (!mf) { std::fprintf(stderr, "cannot write %s\n", mp.c_str()); return 2; }
        std::fprintf(mf, "bin %u\nfs %.10f\nN %u\ndrive_db %.4f\n",
                     kBin, double(kFs), kN, driveDb);
        std::fclose(mf);
        std::printf("wrote %s\n", mp.c_str());
    }

    std::printf("%u %.10f %.1f\n", kBin, double(kFs), driveDb);  // human-readable echo
    return 0;
}
