// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// ab_clipper.cpp — MANUAL AUDITION TOOL, not a gate. Renders the same material
// through the candidate clip algorithms and writes WAVs for a listening A/B.
//
// Deliberately NOT named native_*.cpp: tools/crossbuild/build-tests.sh globs
// tools/regression/native_*.cpp into run-all, and this needs CLI args and produces
// files rather than a pass/fail verdict. Build it by explicit path.
//
//   tools/crossbuild/build-tests.sh tools/audition/ab_clipper.cpp
//
// ...except build-tests.sh runs the binary with no args, so pass args by invoking
// the container directly — see tools/audition/README.md.
//
// THE THREE CANDIDATES
// --------------------
//   1_tanh_old       the shipped-until-2026-07-20 soft clip:
//                    knee + (ceil-knee)*tanh((|x|-knee)/(ceil-knee))
//   2_corner         what story 2.1 implemented: identity to the knee, then a
//                    `1 - t^5` corner reaching the ceiling exactly, applied
//                    sample-wise and stateless. This calls the REAL
//                    nx::MasterLimiter, not a copy.
//                    RENAMED 2026-07-21, was `2_adaa_corner`: the ADAA-1 wrapper
//                    that name referred to was measured and REMOVED the same day
//                    (it ADDED 12-16 dB of aliasing). The old name was kept for a
//                    while so renders stayed comparable by filename, but a name
//                    that misstates the algorithm is the more expensive error --
//                    continuity is carried by the README note instead. Renders
//                    made before 2026-07-21 carry the old name on disk.
//   3_hp_foldback    Au5's "highpass foldback distortion":
//                      clipped = hardClip(x, ceiling)
//                      delta   = x - clipped          (exactly the removed tips)
//                      out     = clipped - amount * HP(delta)
//                    with HP a 12 dB/oct Butterworth at ~2-3 kHz. Without the HP
//                    that is `2T - x`, i.e. classic foldback: the peak folds back
//                    down instead of flattening. With it, only the TOP END folds,
//                    so lows stay flat-clipped for loudness while HF transient
//                    detail is re-injected.
//
// FAIRNESS — this is the whole point of the tool, so it is not optional:
//   * every candidate gets the SAME input at the SAME drive;
//   * each output is RMS-matched to the others (a louder file always "wins" a
//     blind A/B, which would prove nothing);
//   * then ONE common gain is applied to all so the hottest file peaks at -1 dBFS.
//     Common, not per-file, so the relative differences survive normalisation.
//   * 0_dry.wav is the undistorted reference at the same drive and the same
//     treatment, so you can hear what was done to the signal at all.

#include "MasterLimiter.hpp"
#include "AudioFile.hpp"
#include <cstdio>
#include <cstring>
#include <cstdint>
#include <cmath>
#include <string>
#include <vector>
#include <algorithm>

using Buf = std::vector<std::vector<float>>;   // [ch][n]

static constexpr float kCeil = nx::MasterLimiter::kDefaultCeilingLin; // 0 dBFS, class default
static constexpr float kKnee = nx::MasterLimiter::kDefaultKneeLin;    // -3 dBFS, class default

// ── minimal 24-bit PCM WAV writer (AudioFile.hpp decodes but cannot encode) ──
static bool writeWav24(const std::string& path, const Buf& b, double sr)
{
    if (b.empty() || b[0].empty()) return false;
    const uint16_t ch = uint16_t(b.size());
    const uint32_t n  = uint32_t(b[0].size());
    const uint32_t dataBytes = n * ch * 3u;
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    auto u32 = [&](uint32_t v){ std::fwrite(&v, 4, 1, f); };
    auto u16 = [&](uint16_t v){ std::fwrite(&v, 2, 1, f); };
    std::fwrite("RIFF", 1, 4, f); u32(36 + dataBytes); std::fwrite("WAVE", 1, 4, f);
    std::fwrite("fmt ", 1, 4, f); u32(16); u16(1); u16(ch);
    u32(uint32_t(sr)); u32(uint32_t(sr) * ch * 3u); u16(uint16_t(ch * 3)); u16(24);
    std::fwrite("data", 1, 4, f); u32(dataBytes);
    for (uint32_t i = 0; i < n; ++i)
        for (uint16_t c = 0; c < ch; ++c) {
            float s = std::fmax(-1.f, std::fmin(1.f, b[c][i]));
            int32_t v = int32_t(std::lround(double(s) * 8388607.0));
            std::fwrite(&v, 3, 1, f);   // little-endian low 3 bytes
        }
    std::fclose(f);
    return true;
}

// ── 12 dB/oct Butterworth highpass (RBJ), Q = 1/sqrt(2) ──────────────────────
struct Hp2 {
    float b0=1,b1=0,b2=0,a1=0,a2=0, x1=0,x2=0,y1=0,y2=0;
    void set(double fc, double sr) {
        const double w = 2.0 * M_PI * fc / sr, c = std::cos(w), s = std::sin(w);
        const double q = 0.70710678, alpha = s / (2.0 * q);
        const double a0 = 1.0 + alpha;
        b0 = float(((1.0 + c) / 2.0) / a0);
        b1 = float((-(1.0 + c))     / a0);
        b2 = b0;
        a1 = float((-2.0 * c)       / a0);
        a2 = float((1.0 - alpha)    / a0);
    }
    void reset() { x1=x2=y1=y2=0.f; }
    float tick(float x) {
        const float y = b0*x + b1*x1 + b2*x2 - a1*y1 - a2*y2;
        x2=x1; x1=x; y2=y1; y1=y; return y;
    }
};

static float tanhOld(float x)
{
    const float a = std::fabs(x);
    if (a <= std::fmin(kKnee, kCeil)) return x;
    const float d = kCeil - kKnee;
    if (d <= 1e-6f) return std::copysign(std::fmin(a, kCeil), x);
    return std::copysign(kKnee + d * std::tanh((a - kKnee) / d), x);
}

static inline float hardClip(float x) { return std::fmax(-kCeil, std::fmin(x, kCeil)); }

static double rmsOf(const Buf& b)
{
    double acc = 0.0; size_t n = 0;
    for (const auto& c : b) for (float s : c) { acc += double(s)*double(s); ++n; }
    return n ? std::sqrt(acc / double(n)) : 0.0;
}
static float peakOf(const Buf& b)
{
    float p = 0.f;
    for (const auto& c : b) for (float s : c) p = std::max(p, std::fabs(s));
    return p;
}
static void gain(Buf& b, float g) { for (auto& c : b) for (float& s : c) s *= g; }

// A drum-ish fallback so the tool is usable before you pick a file. Real material
// is far more informative — transient detail is a program-dependent judgement.
static Buf demoSignal(double sr, double secs)
{
    const size_t n = size_t(sr * secs);
    Buf b(2, std::vector<float>(n, 0.f));
    const double beat = 0.5;                       // 120 bpm
    uint32_t rng = 22222u;
    auto noise = [&]{ rng = rng*1664525u + 1013904223u; return float(int32_t(rng))/2147483648.f; };
    for (size_t i = 0; i < n; ++i) {
        const double t = double(i)/sr;
        const double ph = std::fmod(t, beat);
        float s = 0.f;
        s += 0.55f * float(std::sin(2*M_PI*55.0*t));                 // sustained bass
        if (ph < 0.25) {                                             // kick
            const double e = std::exp(-ph/0.045);
            s += 0.95f * float(e * std::sin(2*M_PI*58.0*ph*(1.0+6.0*std::exp(-ph/0.02))));
        }
        if (std::fmod(t, 2*beat) > beat && ph < 0.18) {              // snare
            const double e = std::exp(-ph/0.055);
            s += 0.55f * float(e) * (0.6f*noise() + 0.4f*float(std::sin(2*M_PI*190.0*ph)));
        }
        const double hp = std::fmod(t, beat/2);
        if (hp < 0.03) s += 0.30f * float(std::exp(-hp/0.006)) * noise();  // hats
        b[0][i] = s; b[1][i] = s;
    }
    return b;
}

int main(int argc, char** argv)
{
    std::string in   = (argc > 1) ? argv[1] : "--demo";
    std::string out  = (argc > 2) ? argv[2] : "tools/audition/out";
    const float driveDb = (argc > 3) ? float(std::atof(argv[3])) : 8.0f;
    const double hpHz   = (argc > 4) ? std::atof(argv[4])        : 2500.0;
    const float  amount = (argc > 5) ? float(std::atof(argv[5])) : 1.0f;

    Buf src; double sr = 44100.0;
    if (in == "--demo") {
        src = demoSignal(sr, 8.0);
        std::printf("input : built-in demo (8 s, 44.1 kHz) — pass a real file for a real verdict\n");
    } else {
        st::DecodedAudio d = st::decodeAudioFile(in);
        if (!d.ok) { std::fprintf(stderr, "cannot decode %s: %s\n", in.c_str(), d.error.c_str()); return 2; }
        src = d.channels; sr = d.sampleRate;
        std::printf("input : %s  (%zu ch, %.0f Hz, %.1f s)\n",
                    in.c_str(), src.size(), sr, double(src[0].size())/sr);
    }
    std::printf("drive : %+.1f dB   |   foldback HP: %.0f Hz 12 dB/oct, amount %.2f\n",
                driveDb, hpHz, amount);

    const float dg = std::pow(10.f, driveDb/20.f);
    Buf driven = src; gain(driven, dg);

    const size_t nch = driven.size(), n = driven[0].size();

    // ── 0. dry reference (driven, unclipped) ─────────────────────────────────
    Buf dry = driven;

    // ── 1. old tanh soft clip ────────────────────────────────────────────────
    Buf vTanh = driven;
    for (auto& c : vTanh) for (float& s : c) s = tanhOld(s);

    // ── 2. the shipped corner — the REAL class, clip stage only (no ADAA) ────
    Buf vAdaa = driven;
    {
        nx::MasterLimiter lim; lim.prepare(float(sr));
        lim.setLimiterEnabled(false);          // isolate the clip stage
        lim.setClipEnabled(true);
        std::vector<float> L(n), R(n);
        for (size_t i = 0; i < n; ++i) { L[i] = vAdaa[0][i]; R[i] = vAdaa[nch>1?1:0][i]; }
        const unsigned BLK = 64;
        for (size_t off = 0; off < n; off += BLK)
            lim.process(&L[off], &R[off], unsigned(std::min<size_t>(BLK, n-off)));
        for (size_t i = 0; i < n; ++i) { vAdaa[0][i] = L[i]; if (nch>1) vAdaa[1][i] = R[i]; }
    }

    // ── 3. Au5 highpass foldback ─────────────────────────────────────────────
    Buf vFold = driven;
    {
        std::vector<Hp2> hp(nch);
        for (auto& h : hp) { h.set(hpHz, sr); h.reset(); }
        for (size_t c = 0; c < nch; ++c)
            for (size_t i = 0; i < n; ++i) {
                const float x   = driven[c][i];
                const float cl  = hardClip(x);
                const float dlt = x - cl;              // the removed peak tips
                const float f   = hp[c].tick(dlt);     // keep only the top end
                // Final clamp: foldback does NOT bound itself. 2T - x leaves
                // [-T,T] once x > 3T, so a stage that must guarantee a ceiling
                // needs this. Kept explicit rather than hidden in the maths.
                vFold[c][i] = hardClip(cl - amount * f);
            }
    }

    // ── fairness: RMS-match, then ONE common gain to -1 dBFS ─────────────────
    struct Out { const char* name; Buf* b; };
    Out outs[] = { {"0_dry", &dry}, {"1_tanh_old", &vTanh},
                   {"2_corner", &vAdaa}, {"3_hp_foldback", &vFold} };

    const double ref = rmsOf(vAdaa);
    std::printf("\n%-16s %10s %10s %10s\n", "variant", "rms", "peak", "match g");
    for (auto& o : outs) {
        const double r = rmsOf(*o.b);
        const float  g = (r > 0.0) ? float(ref / r) : 1.f;
        std::printf("%-16s %10.5f %10.5f %10.4f\n", o.name, r, peakOf(*o.b), g);
        gain(*o.b, g);
    }
    float worst = 0.f;
    for (auto& o : outs) worst = std::max(worst, peakOf(*o.b));
    const float common = (worst > 0.f) ? (std::pow(10.f, -1.f/20.f) / worst) : 1.f;
    std::printf("common post-gain (all files, preserves relative level): %.4f\n\n", common);

    for (auto& o : outs) {
        gain(*o.b, common);
        const std::string p = out + "/" + o.name + ".wav";
        if (writeWav24(p, *o.b, sr)) std::printf("wrote %s\n", p.c_str());
        else { std::fprintf(stderr, "FAILED to write %s (does %s/ exist?)\n", p.c_str(), out.c_str()); return 3; }
    }
    std::printf("\nListen in this order: 0_dry -> 1_tanh_old -> 2_corner -> 3_hp_foldback\n");
    return 0;
}
