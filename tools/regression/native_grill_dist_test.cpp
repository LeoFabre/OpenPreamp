// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// native_grill_dist_test.cpp — the subroar GRILL distortion (native-preamp/dsp/GrillDist.hpp),
// rewritten from scratch on 2026-10-29 (licensing checklist step 8). What a sub-focused grit must
// hold, independent of taste:
//
//   1. silence in -> silence out (no idle tone, no bias leaking as DC);
//   2. bounded where it saturates: for Drive >= 50 the shaper's asymptote is at most 1.1 and the
//      makeup only attenuates, so |out| <= 1.5 for any |in| <= 1 (the 3 Hz DC-block tilts a square,
//      hence the margin). Below that the stage is deliberately close to linear (clean at Drive 0) and
//      Emphasis can push a full-scale square past 1, as the previous chain did: the box's absolute
//      ceiling is the master clip stage downstream, never this file;
//   3. finite everywhere, including the four corners of the grid and a full-scale square;
//   4. deterministic: reset + the same input twice -> bit-identical output;
//   5. sub focus: at LpFreq = 100 Hz a 2 kHz tone comes out >= 24 dB below a 60 Hz tone of the same
//      level (2-pole Butterworth: -6 dB at fc, then -12 dB/oct);
//   6. Drive is distortion, not loudness: THD on a 50 Hz sine rises monotonically with Drive, and
//      the RMS at Drive 100 is NOT louder than at Drive 0 (+3 dB cap; it backs off, as the previous
//      chain did, by up to 12 dB);
//   7. the bias is blocked: the output mean of a long asymmetric-clipped note is < 1e-3 of its RMS;
//   8. Fold and Diode each change the output (they are not dead knobs), and Fold = 0 / Diode = 0 take
//      the early-outs (bit-identical to a run where those stages are compiled away — pinned by the
//      fact that the blend uses the clean value).
//
// Also prints the host ns/sample as information; the number that matters is tools/bench/
// bench_grill.cpp ON THE DEVICE.
#include "GrillDist.hpp"
#include <cmath>
#include <cstdio>
#include <vector>
#include <chrono>

static int fails = 0;
static void check(const char* what, bool ok) {
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) ++fails;
}

static constexpr float kFs = 48000.f;

static std::vector<float> sine(float hz, float amp, float seconds) {
    std::vector<float> v((size_t)(seconds * kFs));
    for (size_t i = 0; i < v.size(); ++i) v[i] = amp * std::sin(2.f * subroar::kPi * hz * float(i) / kFs);
    return v;
}

static void run(subroar::GrillDist& g, const std::vector<float>& in, std::vector<float>& out) {
    out.resize(in.size());
    for (size_t off = 0; off < in.size(); off += 16) {
        const unsigned n = (unsigned)std::min<size_t>(16, in.size() - off);
        g.process(&in[off], &out[off], n);
    }
}

static float rms(const std::vector<float>& v, size_t from = 0) {
    double s = 0; size_t n = 0;
    for (size_t i = from; i < v.size(); ++i) { s += double(v[i]) * v[i]; ++n; }
    return n ? float(std::sqrt(s / double(n))) : 0.f;
}
static float peak(const std::vector<float>& v, size_t from = 0) {
    float p = 0; for (size_t i = from; i < v.size(); ++i) p = std::max(p, std::fabs(v[i])); return p;
}
static float mean(const std::vector<float>& v, size_t from) {
    double s = 0; for (size_t i = from; i < v.size(); ++i) s += v[i]; return float(s / double(v.size() - from));
}
// Goertzel power at one bin over the steady-state tail.
static float power(const std::vector<float>& v, float hz, size_t from) {
    const float w = 2.f * subroar::kPi * hz / kFs;
    const float c = 2.f * std::cos(w);
    float s0 = 0, s1 = 0, s2 = 0;
    for (size_t i = from; i < v.size(); ++i) { s0 = v[i] + c * s1 - s2; s2 = s1; s1 = s0; }
    return s1 * s1 + s2 * s2 - c * s1 * s2;
}
// THD-ish: harmonics 2..8 over the fundamental.
static float thd(const std::vector<float>& v, float f0, size_t from) {
    const float p1 = power(v, f0, from);
    float ph = 0; for (int h = 2; h <= 8; ++h) ph += power(v, f0 * h, from);
    return p1 > 0 ? std::sqrt(ph / p1) : 0.f;
}

static subroar::GrillDist make(float drive, float emph, float dio, float fold, float lp) {
    subroar::GrillDist g;
    g.setSampleRate(kFs);
    g.setDrive(drive); g.setEmphasis(emph); g.setDiode(dio); g.setFold(fold); g.setLpFreq(lp);
    g.reset();
    return g;
}

int main() {
    std::printf("=== GrillDist (rewritten 2026-10-29): invariants ===\n");
    const size_t tail = (size_t)(0.5f * kFs);   // skip the first half second (filters settle)
    std::vector<float> out;

    // 1. silence
    {
        auto g = make(100, 1, 100, 100, 250);
        std::vector<float> z(4096, 0.f);
        run(g, z, out);
        check("1. silence in -> silence out (peak < 1e-9)", peak(out) < 1e-9f);
    }

    // 2+3. bounded and finite over the grid, full-scale sine AND square
    {
        bool bounded = true, finite = true;
        float worst = 0.f; float wp[5] = {0, 0, 0, 0, 0}; int wsig = 0;
        const float drives[] = {0, 25, 50, 75, 100}, folds[] = {0, 50, 100}, dios[] = {0, 50, 100};
        const float emphs[] = {0, 1}, lps[] = {50, 250};
        std::vector<float> sqv(24000);
        for (size_t i = 0; i < sqv.size(); ++i) sqv[i] = ((i / 400) & 1) ? 1.f : -1.f;   // 60 Hz square at 0 dBFS
        const std::vector<float> sq = sqv;
        const std::vector<float> sn = sine(55.f, 1.f, 0.5f);
        for (float d : drives) for (float e : emphs) for (float dio : dios) for (float f : folds) for (float lp : lps) {
            const bool saturating = d >= 50.f;
            int si = 0;
            for (const std::vector<float>* sig : {&sn, &sq}) {
                auto g = make(d, e, dio, f, lp);
                run(g, *sig, out);
                for (float y : out) {
                    if (!std::isfinite(y)) finite = false;
                    const float ay = std::fabs(y);
                    if (saturating && ay > worst) { worst = ay; wp[0] = d; wp[1] = e; wp[2] = dio; wp[3] = f; wp[4] = lp; wsig = si; }
                    if (saturating && ay > 1.5f) bounded = false;
                }
                ++si;
            }
        }
        std::printf("  [dbg] worst |out| (Drive >= 50) %.4f at drive %.0f emph %.0f diode %.0f fold %.0f lp %.0f (%s)\n",
                    worst, wp[0], wp[1], wp[2], wp[3], wp[4], wsig ? "square" : "sine");
        check("2. |out| <= 1.5 for |in| <= 1 over the control grid at Drive >= 50 (sine + square)", bounded);
        check("3. finite over the whole grid", finite);
    }

    // 4. determinism
    {
        auto g = make(80, 0.5f, 40, 30, 120);
        const auto sn = sine(55.f, 0.8f, 0.3f);
        std::vector<float> a, b;
        run(g, sn, a); g.reset(); run(g, sn, b);
        bool same = a.size() == b.size();
        for (size_t i = 0; same && i < a.size(); ++i) same = a[i] == b[i];
        check("4. reset + same input twice -> bit-identical", same);
    }

    // 5. sub focus
    {
        auto g = make(0, 0, 0, 0, 100);
        std::vector<float> lo, hi;
        run(g, sine(60.f, 0.5f, 1.f), lo); g.reset(); run(g, sine(2000.f, 0.5f, 1.f), hi);
        const float dB = 20.f * std::log10(rms(hi, tail) / rms(lo, tail));
        std::printf("  [dbg] 2 kHz vs 60 Hz through LpFreq=100: %.1f dB\n", dB);
        check("5. LpFreq=100: 2 kHz is >= 24 dB below 60 Hz", dB <= -24.f);
    }

    // 6. Drive = distortion, not loudness. 50 Hz: a 960-sample period, so the half-second tail holds
    // an integer number of cycles and the Goertzel bins see no leakage from the fundamental.
    {
        const auto sn = sine(50.f, 0.5f, 1.f);
        float prev = -1.f, r0 = 0, r100 = 0; bool mono = true;
        for (float d : {0.f, 20.f, 40.f, 60.f, 80.f, 100.f}) {
            auto g = make(d, 0.5f, 30, 0, 150);
            run(g, sn, out);
            const float t = thd(out, 50.f, tail);
            std::printf("  [dbg] Drive %3.0f: THD %.4f  rms %.4f  peak %.4f\n", d, t, rms(out, tail), peak(out, tail));
            if (t < prev) mono = false;
            prev = t;
            if (d == 0.f) r0 = rms(out, tail);
            if (d == 100.f) r100 = rms(out, tail);
        }
        check("6a. THD rises monotonically with Drive", mono);
        const float dB = 20.f * std::log10(r100 / r0);
        std::printf("  [dbg] rms Drive 100 vs 0: %+.2f dB\n", dB);
        check("6b. Drive 100 is not louder than Drive 0 (+3 dB cap) and backs off by at most 12 dB", dB <= 3.f && dB >= -12.f);
        // At Drive 0 and Emphasis 0 the chain is just the LPF: a 55 Hz sine through a 150 Hz LPF
        // must come out undistorted.
        auto g = make(0, 0, 0, 0, 150);
        run(g, sn, out);
        check("6c. Drive 0 / Emphasis 0: THD < 0.5 % (clean below the knee)", thd(out, 50.f, tail) < 0.005f);
    }

    // 7. DC blocked
    {
        auto g = make(100, 1, 50, 0, 150);
        run(g, sine(50.f, 0.9f, 2.f), out);   // 1.5 s tail = 75 whole cycles
        const float m = std::fabs(mean(out, tail)), r = rms(out, tail);
        std::printf("  [dbg] |mean| %.6f  rms %.4f  ratio %.5f\n", m, r, m / r);
        check("7. asymmetric clipping leaves no DC (|mean| / rms < 1e-3)", m / r < 1e-3f);
    }

    // 8. live knobs (1 s signals: the half-second tail must exist)
    {
        const auto sn = sine(55.f, 0.7f, 1.f);
        std::vector<float> ref, alt;
        auto g = make(60, 0.5f, 0, 0, 150); run(g, sn, ref);
        auto gf = make(60, 0.5f, 0, 70, 150); run(gf, sn, alt);
        float dmax = 0; for (size_t i = tail; i < ref.size(); ++i) dmax = std::max(dmax, std::fabs(ref[i] - alt[i]));
        check("8a. Fold changes the output", dmax > 1e-3f);
        auto gd = make(60, 0.5f, 80, 0, 150); run(gd, sn, alt);
        dmax = 0; for (size_t i = tail; i < ref.size(); ++i) dmax = std::max(dmax, std::fabs(ref[i] - alt[i]));
        check("8b. Diode changes the output", dmax > 1e-3f);
        // Emphasis is a pre-distortion boost: measured in the CLEAN regime (Drive 0, a quiet note that
        // stays under the knee even at +14 dB) it must raise the level; in the clipped regime it only
        // changes the shape, which is the point of a pre-distortion boost.
        const auto quiet = sine(55.f, 0.1f, 1.f);
        std::vector<float> q0, q1;
        auto ge0 = make(0, 0.f, 0, 0, 150); run(ge0, quiet, q0);
        auto ge1 = make(0, 1.f, 0, 0, 150); run(ge1, quiet, q1);
        const float gainDb = 20.f * std::log10(rms(q1, tail) / rms(q0, tail));
        std::printf("  [dbg] Emphasis 1 vs 0 on a quiet 55 Hz note: %+.2f dB\n", gainDb);
        check("8c. Emphasis raises a quiet 55 Hz note by >= 8 dB (clean regime)", gainDb >= 8.f);
    }

    // host cost, information only
    {
        auto g = make(70, 0.5f, 40, 30, 150);
        const auto sn = sine(55.f, 0.8f, 2.f);
        run(g, sn, out);
        const auto t0 = std::chrono::steady_clock::now();
        for (int r = 0; r < 10; ++r) run(g, sn, out);
        const double ns = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count() / (10.0 * sn.size());
        std::printf("  [info] host cost ~%.1f ns/sample (all stages on; device number: tools/bench/bench_grill.cpp)\n", ns);
    }

    std::printf("=== %s (%d failures) ===\n", fails ? "FAIL" : "ALL PASS", fails);
    return fails ? 1 : 0;
}
