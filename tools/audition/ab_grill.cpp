// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// ab_grill.cpp — MANUAL AUDITION TOOL, not a gate. Renders the same sub material through the
// subroar GRILL distortion at several Drive settings and writes WAVs for a listening A/B.
//
// Written for the 2026-10-29 rewrite (licensing checklist step 8): the old chain carried
// Hamburger's GRILL math (AGPL) and is NOT in this tree any more. To hear the old one next to the
// new one, compile with -DGRILL_LEGACY_INCLUDE=\"/path/to/GrillDist_legacy.hpp\" pointing at a
// private copy of the pre-rewrite header with its class renamed `subroar_legacy::GrillDistLegacy`
// (same six setters). Without that define only the new chain is rendered.
//
//   tools/audition/render-grill.sh [audio-file | --demo]
//
// Output: tools/audition/out-grill/<name>_{dry,new_d40,new_d70,new_d100[,old_d40,...]}.wav
// FAIRNESS: every render gets the same input; each output is RMS-matched to the dry, then one common
// post-gain puts the hottest peak at -1 dBFS. Loudness never decides the A/B.
#include "GrillDist.hpp"
#include "sampletower/AudioFile.hpp"
#ifdef GRILL_LEGACY_INCLUDE
#include GRILL_LEGACY_INCLUDE
#endif
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

static constexpr float kFs = 48000.f;

// A dub bass line: 55 Hz notes with a soft attack, a sub drop, and a kick-ish thump every beat.
static std::vector<float> demo() {
    const float bpm = 70.f, beat = 60.f / bpm;
    std::vector<float> v((size_t)(8.f * kFs), 0.f);
    const float notes[] = {55.f, 55.f, 41.2f, 49.f, 55.f, 36.7f, 55.f, 49.f};
    for (size_t i = 0; i < v.size(); ++i) {
        const float t = float(i) / kFs;
        const int b = int(t / beat) % 8;
        const float tb = std::fmod(t, beat);
        const float env = (1.f - std::exp(-tb / 0.015f)) * std::exp(-tb / 0.9f);
        float s = 0.55f * env * std::sin(2.f * subroar::kPi * notes[b] * t);
        s += 0.12f * env * std::sin(2.f * subroar::kPi * notes[b] * 2.f * t);          // a little 2nd
        if (tb < 0.08f) s += 0.5f * std::exp(-tb / 0.02f) * std::sin(2.f * subroar::kPi * (60.f + 400.f * std::exp(-tb / 0.01f)) * tb); // kick
        v[i] = s;
    }
    return v;
}

// 24-bit mono WAV (same writer shape as ab_clipper.cpp).
static bool writeWav24(const std::string& path, const std::vector<float>& b, double sr) {
    if (b.empty()) return false;
    const uint32_t n = uint32_t(b.size()), dataBytes = n * 3u;
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    auto u32 = [&](uint32_t v){ std::fwrite(&v, 4, 1, f); };
    auto u16 = [&](uint16_t v){ std::fwrite(&v, 2, 1, f); };
    std::fwrite("RIFF", 1, 4, f); u32(36 + dataBytes); std::fwrite("WAVE", 1, 4, f);
    std::fwrite("fmt ", 1, 4, f); u32(16); u16(1); u16(1);
    u32(uint32_t(sr)); u32(uint32_t(sr) * 3u); u16(3); u16(24);
    std::fwrite("data", 1, 4, f); u32(dataBytes);
    for (uint32_t i = 0; i < n; ++i) {
        const float s = std::fmax(-1.f, std::fmin(1.f, b[i]));
        const int32_t v = int32_t(std::lround(double(s) * 8388607.0));
        std::fwrite(&v, 3, 1, f);
    }
    std::fclose(f);
    return true;
}

// Objective "fat vs fizzy" numbers: crest factor (peak/rms, lower = denser) and the share of the
// energy above 250 Hz (higher = more audible harmonics on a sub). A 2-pole Butterworth HP at 250 Hz.
static float hfShare(const std::vector<float>& v) {
    const double w = 2.0 * M_PI * 250.0 / kFs, c = std::cos(w), s = std::sin(w), al = s / (2.0 * 0.7071);
    const double b0 = (1 + c) / 2, b1 = -(1 + c), b2 = (1 + c) / 2, a0 = 1 + al, a1 = -2 * c, a2 = 1 - al;
    double x1 = 0, x2 = 0, y1 = 0, y2 = 0, eh = 0, et = 0;
    for (float xf : v) {
        const double x = xf;
        const double y = (b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2) / a0;
        x2 = x1; x1 = x; y2 = y1; y1 = y;
        eh += y * y; et += x * x;
    }
    return et > 0 ? float(eh / et) : 0.f;
}

// Band shares: sub (< 90 Hz), low-mid (90..250 Hz: the 2nd/3rd harmonics of a sub, where "fat"
// lives) and above. Two 2-pole Butterworth low-passes, energies by subtraction.
struct Lp2 {
    double b0, b1, b2, a1, a2, x1 = 0, x2 = 0, y1 = 0, y2 = 0;
    explicit Lp2(double fc) {
        const double w = 2.0 * M_PI * fc / kFs, c = std::cos(w), s = std::sin(w), al = s / (2.0 * 0.7071), a0 = 1 + al;
        b0 = (1 - c) / 2 / a0; b1 = (1 - c) / a0; b2 = b0; a1 = -2 * c / a0; a2 = (1 - al) / a0;
    }
    double run(double x) { const double y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2; x2 = x1; x1 = x; y2 = y1; y1 = y; return y; }
};
static void bandShares(const std::vector<float>& v, float& sub, float& lowmid, float& hi) {
    Lp2 l90(90.0), l250(250.0);
    double e90 = 0, e250 = 0, et = 0;
    for (float x : v) { const double a = l90.run(x), b = l250.run(x); e90 += a * a; e250 += b * b; et += double(x) * x; }
    sub = et > 0 ? float(e90 / et) : 0; lowmid = et > 0 ? float((e250 - e90) / et) : 0; hi = et > 0 ? float((et - e250) / et) : 0;
}

static float rms(const std::vector<float>& v) { double s = 0; for (float x : v) s += double(x) * x; return float(std::sqrt(s / double(v.size()))); }
static float peak(const std::vector<float>& v) { float p = 0; for (float x : v) p = std::max(p, std::fabs(x)); return p; }

template <class G>
static std::vector<float> render(G& g, const std::vector<float>& in) {
    std::vector<float> out(in.size());
    g.reset();
    for (size_t off = 0; off < in.size(); off += 64) {
        const unsigned n = (unsigned)std::min<size_t>(64, in.size() - off);
        g.process(&in[off], &out[off], n);
    }
    return out;
}

template <class G>
static void setAll(G& g, float drive) {
    g.setSampleRate(kFs); g.setDrive(drive); g.setEmphasis(0.5f); g.setDiode(30.f); g.setFold(0.f); g.setLpFreq(150.f);
}

int main(int argc, char** argv) {
    const std::string src = argc > 1 ? argv[1] : "--demo";
    const std::string outDir = argc > 2 ? argv[2] : "tools/audition/out-grill";
    std::vector<float> in;
    std::string name = "demo";
    if (src == "--demo") in = demo();
    else {
        st::DecodedAudio f = st::decodeAudioFile(src);
        if (f.channels.empty() || f.channels[0].empty()) { std::fprintf(stderr, "cannot decode %s\n", src.c_str()); return 2; }
        const size_t frames = f.channels[0].size();
        in.assign(frames, 0.f);
        for (const auto& ch : f.channels) for (size_t i = 0; i < frames && i < ch.size(); ++i) in[i] += ch[i] / float(f.channels.size());
        if (std::fabs(f.sampleRate - kFs) > 1.0) std::fprintf(stderr, "note: file is %.0f Hz, rendered as if 48 kHz\n", f.sampleRate);
        const float pk = peak(in); if (pk > 0) for (float& x : in) x *= 0.7f / pk;
        name = src.substr(src.find_last_of("/\\") + 1); name = name.substr(0, name.find_last_of('.'));
    }

    struct R { std::string tag; std::vector<float> v; };
    std::vector<R> renders;
    renders.push_back({"dry", in});
    for (float d : {40.f, 70.f, 100.f}) {
        subroar::GrillDist g; setAll(g, d);
        renders.push_back({"new_d" + std::to_string(int(d)), render(g, in)});
#ifdef GRILL_LEGACY_INCLUDE
        subroar_legacy::GrillDistLegacy o; setAll(o, d);
        renders.push_back({"old_d" + std::to_string(int(d)), render(o, in)});
#endif
    }
    // The RAW levels first (before any matching): what a user updating the firmware would hear.
    for (const auto& r : renders) {
        float sub, lm, hi; bandShares(r.v, sub, lm, hi);
        std::printf("  raw %-12s rms %.4f (%+.2f dB vs dry)  crest %.2f  sub %.1f%%  lowmid %.1f%%  >250Hz %.2f%%\n", r.tag.c_str(), rms(r.v),
                    20.f * std::log10(rms(r.v) / rms(in)), peak(r.v) / rms(r.v), 100.f * sub, 100.f * lm, 100.f * hi);
    }
    // RMS-match to the dry, then one common post-gain.
    const float r0 = rms(in);
    float hottest = 0;
    for (auto& r : renders) { const float rr = rms(r.v); if (rr > 0) for (float& x : r.v) x *= r0 / rr; hottest = std::max(hottest, peak(r.v)); }
    const float post = hottest > 0 ? std::pow(10.f, -1.f / 20.f) / hottest : 1.f;
    for (auto& r : renders) {
        for (float& x : r.v) x *= post;
        const std::string path = outDir + "/" + name + "_" + r.tag + ".wav";
        if (!writeWav24(path, r.v, kFs)) { std::fprintf(stderr, "cannot write %s\n", path.c_str()); return 3; }
        std::printf("  %-28s rms %.4f  peak %.4f\n", path.c_str(), rms(r.v), peak(r.v));
    }
    return 0;
}
