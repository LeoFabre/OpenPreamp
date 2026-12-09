// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// ab_moses.cpp — MANUAL AUDITION TOOL, not a gate. Renders a synthetic dub loop through the REAL
// engine (InputCore, real defaults, real routing, 44.1 kHz, 16-frame blocks) for a listening A/B of
// the 2026-11-17 Moses change (1f465c2): the 10 ms MOSES_BYPASS crossfade, and the subroar branch
// run through Moses' own allpass rotation (the 80 Hz cancellation with slot3 at -6 dB).
//
// The SAME source file is compiled twice, once against each engine tree (old = f2bbd35, new = HEAD),
// by tools/audition/render-moses.sh. It only uses ParamIds both trees share.
//
//   ab_moses render <old|new> <rawdir>     every scenario -> <rawdir>/<scenario>_<tag>.f32 (raw, unscaled)
//   ab_moses finish <rawdir> <outdir>      common post-gain per group, 24-bit WAVs, band RMS table
//
// FAIRNESS: both members of a pair get the same input and ONE common post-gain (hottest of the group
// peaks at -1 dBFS). Never per-file loudness matching: the level differences ARE the effect here.
// The written file is the MASTER OUTPUT stage (bus -> output gain -> limiter/clip); the bus peak and
// max |master - bus| are printed so you can see the limiter never touched the comparison.
#include "InputCore.h"
#include "Params.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

constexpr float    kFs     = 44100.f;
constexpr unsigned kBlock  = 16;
constexpr unsigned kFrames = (unsigned)(16.0 * 44100.0) / kBlock * kBlock;   // ~16 s, whole blocks
// Input A peak, dBFS, per group. Bypass groups (direct only): -12 (AB_MOSES_BYP_DBFS). Subroar
// groups: -23 (AB_MOSES_SRC_DBFS) — the subroar at its default settings adds ~+16 dB in the sub
// bands, and at -12 (still at -20) the 0 dB subroar run crosses the clip stage's -3 dBFS knee.
// source.wav is the loop at unit level, normalised like every other file.
float envf(const char* k, float d) { const char* v = std::getenv(k); return v ? (float)std::atof(v) : d; }

struct Stereo { std::vector<float> L, R; };

// ── the source: a deterministic ~16 s dub loop, 72 bpm, 4/4, 4.8 bars ────────────────────────────
// sub bass line (fundamentals 41..65 Hz + 2nd/3rd harmonics, softly saturated), kick on 1 and 3,
// rim on 3, offbeat skank chord (organ-ish, 300 Hz..2 kHz) slightly left, closed hats slightly right.
uint32_t g_rng = 0x1234567u;
float noise() { g_rng = g_rng * 1664525u + 1013904223u; return (float)(g_rng >> 8) / 8388608.f - 1.f; }

Stereo makeSource() {
    // 72 bpm, not 75: at 75 bpm every 2 s toggle lands exactly on the sixteenth grid, i.e. at the
    // quietest instant of every decay, which hides the click. At 72 the toggles walk across the bar.
    const double pi = M_PI, beat = 60.0 / 72.0, eighth = beat / 2.0, bar = 4.0 * beat;
    Stereo s; s.L.assign(kFrames, 0.f); s.R.assign(kFrames, 0.f);
    // bass: one note (Hz, 0 = rest) per eighth, 8 per bar; two alternating bars.
    const float line[2][8] = {
        { 41.20f, 0.f, 41.20f, 49.00f, 55.00f, 0.f, 49.00f, 41.20f },     // E1 . E1 G1 A1 . G1 E1
        { 61.74f, 0.f, 55.00f, 49.00f, 65.41f, 55.00f, 0.f, 49.00f },     // B1 . A1 G1 C2 A1 . G1
    };
    // skank chord (E minor-ish voicing, organ: fundamental + 2nd + 3rd)
    const float chord[] = { 329.6f, 392.0f, 493.9f, 659.3f };
    // hat: a fixed bandpass on noise, ~8 kHz
    double hx1 = 0, hx2 = 0, hy1 = 0, hy2 = 0;
    const double hw = 2 * pi * 8000.0 / kFs, hal = std::sin(hw) / (2 * 1.5), hc = std::cos(hw);
    const double hb0 = hal / (1 + hal), ha1 = -2 * hc / (1 + hal), ha2 = (1 - hal) / (1 + hal);
    // rim body: a bandpass on noise at ~1.8 kHz
    double rx1 = 0, rx2 = 0, ry1 = 0, ry2 = 0;
    const double rw = 2 * pi * 1800.0 / kFs, ral = std::sin(rw) / (2 * 2.0), rc = std::cos(rw);
    const double rb0 = ral / (1 + ral), ra1 = -2 * rc / (1 + ral), ra2 = (1 - ral) / (1 + ral);
    double bassPh = 0, kickPh = 0;
    float lastNote = 41.2f;
    for (unsigned n = 0; n < kFrames; ++n) {
        const double t = n / (double)kFs;
        const double tBar = std::fmod(t, bar);
        const int barIdx = (int)(t / bar);
        const int e = (int)(tBar / eighth);                     // eighth index in the bar
        const double te = std::fmod(tBar, eighth);              // time in the eighth
        const double tBeat = std::fmod(tBar, beat);
        const int beatIdx = (int)(tBar / beat);
        // bass: notes hold the eighth with a soft attack and a slow decay; the phase runs continuously
        const float note = line[barIdx & 1][e];
        float bass = 0.f;
        if (note > 0.f) {
            lastNote = note;
            const double env = (1 - std::exp(-te / 0.006)) * std::exp(-te / 0.6) * (te < eighth - 0.01 ? 1.0 : (eighth - te) / 0.01);
            bassPh += 2 * pi * note / kFs;
            const double x = std::sin(bassPh) + 0.35 * std::sin(2 * bassPh + 0.3) + 0.18 * std::sin(3 * bassPh + 0.7);
            bass = (float)(env * std::tanh(1.3 * x) / std::tanh(1.3));
        } else {
            bassPh += 2 * pi * lastNote / kFs;
        }
        // kick on beats 1 and 3: 52 Hz body, pitch drop from 160 Hz, 0.35 s decay
        float kick = 0.f;
        if (beatIdx == 0 || beatIdx == 2) {
            const double f = 52.0 + 110.0 * std::exp(-tBeat / 0.025);
            kickPh = tBeat < 1.0 / kFs ? 0.0 : kickPh + 2 * pi * f / kFs;
            kick = (float)(std::exp(-tBeat / 0.18) * std::sin(kickPh) + 0.15 * std::exp(-tBeat / 0.002) * noise());
        }
        // rim on beat 3: 420 Hz tone + noise burst at 1.8 kHz, short
        float rim = 0.f;
        {
            const float nz = noise();
            const double ry = rb0 * nz - rb0 * rx2 - ra1 * ry1 - ra2 * ry2;
            rx2 = rx1; rx1 = nz; ry2 = ry1; ry1 = ry;
            if (beatIdx == 2) rim = (float)(std::exp(-tBeat / 0.012) * (0.6 * std::sin(2 * pi * 420.0 * tBeat) + 2.5 * ry)
                                            + 0.3 * std::exp(-tBeat / 0.05) * std::sin(2 * pi * 190.0 * tBeat));
        }
        // skank on the offbeat of every beat (the "and"): organ chord, 0.12 s, gated
        float skank = 0.f;
        if (e & 1) {
            const double env = (1 - std::exp(-te / 0.003)) * std::exp(-te / 0.09);
            for (float f : chord)
                skank += (float)(env * (std::sin(2 * pi * f * t) + 0.5 * std::sin(4 * pi * f * t) + 0.25 * std::sin(6 * pi * f * t)));
            skank *= 0.25f;
        }
        // closed hats on every sixteenth, accent on the offbeat eighths
        float hat = 0.f;
        {
            const double six = eighth / 2.0, ts = std::fmod(tBar, six);
            const int si = (int)(tBar / six);
            const float nz = noise();
            const double hy = hb0 * nz - hb0 * hx2 - ha1 * hy1 - ha2 * hy2;
            hx2 = hx1; hx1 = nz; hy2 = hy1; hy1 = hy;
            hat = (float)(std::exp(-ts / 0.018) * hy * ((si % 4) == 2 ? 1.0 : 0.55));
        }
        const float mono = 0.85f * bass + 0.9f * kick + 0.7f * rim;
        s.L[n] = mono + 0.32f * skank + 0.35f * hat;
        s.R[n] = mono + 0.20f * skank + 0.55f * hat;
    }
    float pk = 0.f;
    for (unsigned n = 0; n < kFrames; ++n) pk = std::max(pk, std::max(std::fabs(s.L[n]), std::fabs(s.R[n])));
    for (unsigned n = 0; n < kFrames; ++n) { s.L[n] /= pk; s.R[n] /= pk; }
    return s;
}

// ── engine runs ──────────────────────────────────────────────────────────────────────────────────
float sendNorm(float db) { return db <= -60.f ? 0.f : (db + 60.f) / 60.f; }   // capped send law

struct Scn {
    bool  comp = false;          // Moses low band compressing
    float roarDb = -100.f;       // slot3 (subroar) send, -100 = off
    int   bypass = 0;            // 0 = active, 1 = bypassed from sample 0, 2 = toggled every 2 s
    bool  hot = false;           // input at the bypass-group level (else the subroar-group level)
};
float g_hotPeak = 0.f, g_subPeak = 0.f;

// Moses compressing on the bass: band 1 (below the ~75 Hz low crossover) and band 2 (75..250 Hz).
// Tuned for ~4-6 dB of reduction on the bass, see the band table.
// Norms (threshold -40..0 dB, ratio 1..16:1); override AB_MOSES_THR1 / _THR2 / _RATIO.
float kCompThr1 = 0.f, kCompThr2 = 0.f, kCompRatio = 0.f;

struct Out { Stereo master, bus; std::vector<unsigned> toggles; };

Out runEngine(const Stereo& src, const Scn& sc) {
    InputCore* c = new InputCore();   // multi-MB: heap, never the stack
    c->setSampleRate(kFs);
    c->applyDefaults();
    c->loadSamples();
    if (sc.comp) {
        c->setParam(ParamId::MOSES_BAND1_THRESHOLD, kCompThr1);
        c->setParam(ParamId::MOSES_BAND2_THRESHOLD, kCompThr2);
        c->setParam(ParamId::MOSES_BAND1_RATIO, kCompRatio);
        c->setParam(ParamId::MOSES_BAND2_RATIO, kCompRatio);
    }
    c->setParam(ParamId::SENDS_A_G3, sendNorm(sc.roarDb));
    if (sc.bypass == 1) { c->setParam(ParamId::MOSES_BYPASS, 1.f); c->setSampleRate(kFs); }  // snapped, no fade
    Out o;
    o.master.L.assign(kFrames, 0.f); o.master.R.assign(kFrames, 0.f);
    o.bus.L.assign(kFrames, 0.f);    o.bus.R.assign(kFrames, 0.f);
    float z[kBlock] = {0.f}, bL[kBlock], bR[kBlock], mL[kBlock], mR[kBlock], bo[2][kBlock], fx[4][kBlock];
    float* bus[2] = { bL, bR };
    const unsigned period = (unsigned)(2.0f * kFs);
    unsigned nextToggle = period; bool on = false;
    for (unsigned n = 0; n < kFrames; n += kBlock) {
        if (sc.bypass == 2 && n + kBlock / 2 >= nextToggle) {    // the block boundary nearest k * 2 s
            on = !on;
            c->setParam(ParamId::MOSES_BYPASS, on ? 1.f : 0.f);
            o.toggles.push_back(n);
            nextToggle += period;
        }
        float xL[kBlock], xR[kBlock];
        const float g = sc.hot ? g_hotPeak : g_subPeak;
        for (unsigned i = 0; i < kBlock; ++i) { xL[i] = src.L[n + i] * g; xR[i] = src.R[n + i] * g; }
        c->process(xL, xR, z, z, z, z, bus, z, z, z, z,
                   fx[0], fx[1], fx[2], fx[3], mL, mR, bo[0], bo[1], kBlock);
        for (unsigned i = 0; i < kBlock; ++i) {
            o.master.L[n + i] = mL[i]; o.master.R[n + i] = mR[i];
            o.bus.L[n + i] = bL[i];    o.bus.R[n + i] = bR[i];
        }
    }
    delete c;
    return o;
}

// ── raw I/O and WAV ──────────────────────────────────────────────────────────────────────────────
bool writeRaw(const std::string& p, const Stereo& s) {
    FILE* f = std::fopen(p.c_str(), "wb"); if (!f) return false;
    for (size_t n = 0; n < s.L.size(); ++n) { std::fwrite(&s.L[n], 4, 1, f); std::fwrite(&s.R[n], 4, 1, f); }
    std::fclose(f); return true;
}
bool readRaw(const std::string& p, Stereo& s) {
    FILE* f = std::fopen(p.c_str(), "rb"); if (!f) return false;
    s.L.clear(); s.R.clear(); float v[2];
    while (std::fread(v, 4, 2, f) == 2) { s.L.push_back(v[0]); s.R.push_back(v[1]); }
    std::fclose(f); return !s.L.empty();
}
bool writeWav24(const std::string& path, const Stereo& s, float gain) {
    const uint32_t n = (uint32_t)s.L.size(), dataBytes = n * 6u;
    FILE* f = std::fopen(path.c_str(), "wb"); if (!f) return false;
    auto u32 = [&](uint32_t v) { std::fwrite(&v, 4, 1, f); };
    auto u16 = [&](uint16_t v) { std::fwrite(&v, 2, 1, f); };
    std::fwrite("RIFF", 1, 4, f); u32(36 + dataBytes); std::fwrite("WAVE", 1, 4, f);
    std::fwrite("fmt ", 1, 4, f); u32(16); u16(1); u16(2);
    u32((uint32_t)kFs); u32((uint32_t)kFs * 6u); u16(6); u16(24);
    std::fwrite("data", 1, 4, f); u32(dataBytes);
    for (uint32_t i = 0; i < n; ++i)
        for (float x : { s.L[i], s.R[i] }) {
            const float v = std::fmax(-1.f, std::fmin(1.f, x * gain));
            const int32_t q = (int32_t)std::lround((double)v * 8388607.0);
            std::fwrite(&q, 3, 1, f);
        }
    std::fclose(f); return true;
}

float peakOf(const Stereo& s) {
    float p = 0.f;
    for (size_t n = 0; n < s.L.size(); ++n) p = std::max(p, std::max(std::fabs(s.L[n]), std::fabs(s.R[n])));
    return p;
}
float maxDiff(const Stereo& a, const Stereo& b) {
    float m = 0.f;
    for (size_t n = 0; n < a.L.size() && n < b.L.size(); ++n)
        m = std::max(m, std::max(std::fabs(a.L[n] - b.L[n]), std::fabs(a.R[n] - b.R[n])));
    return m;
}
double dbfs(double x) { return 20.0 * std::log10(x + 1e-30); }

// ── click metrics around each toggle ─────────────────────────────────────────────────────────────
// Steady references: `on` = Moses never bypassed, `off` = bypassed from sample 0. e = toggled minus
// the steady render of the PREVIOUS state (0 up to the toggle, both engines). At the toggle sample:
//   disc  = |e[t] - e[t-1]|: the switch's own discontinuity. A hard switch puts the whole
//           |Moses - dry| gap there; the fade puts ~gap / 441 there and spreads the rest over 10 ms;
//   gap   = |Moses - dry| at t (what a hard switch jumps);
//   prog  = the program's own step at t (max of the two steady renders), for scale;
// and over [t, t + 15 ms]: step = max |y[n] - y[n-1]| of the toggled render, music = the same in the
// steady renders. Both channels, the max of L and R.
void toggleReport(const char* name, const Stereo& tog, const Stereo& on, const Stereo& off,
                  const std::vector<unsigned>& toggles, float* worstDisc) {
    const unsigned w = (unsigned)(0.015f * kFs);
    std::printf("  %s  t(s)     disc     gap      prog   disc/prog |  step15ms  music15ms\n", name);
    float worst = 0.f;
    for (size_t k = 0; k < toggles.size(); ++k) {
        const unsigned t = toggles[k];
        const bool toBypass = (k & 1) == 0;
        float disc = 0.f, gap = 0.f, prog = 0.f, st = 0.f, sm = 0.f;
        for (int ch = 0; ch < 2; ++ch) {
            const std::vector<float>& y = ch ? tog.R : tog.L;
            const std::vector<float>& a = ch ? on.R : on.L;
            const std::vector<float>& b = ch ? off.R : off.L;
            const std::vector<float>& pv = toBypass ? a : b;
            disc = std::max(disc, std::fabs((y[t] - pv[t]) - (y[t - 1] - pv[t - 1])));
            gap  = std::max(gap, std::fabs(a[t] - b[t]));
            prog = std::max(prog, std::max(std::fabs(a[t] - a[t - 1]), std::fabs(b[t] - b[t - 1])));
            for (unsigned n = t; n < std::min<unsigned>(t + w, kFrames); ++n) {
                st = std::max(st, std::fabs(y[n] - y[n - 1]));
                sm = std::max(sm, std::max(std::fabs(a[n] - a[n - 1]), std::fabs(b[n] - b[n - 1])));
            }
        }
        worst = std::max(worst, disc);
        std::printf("    #%zu %s %6.3f  %.5f  %.5f  %.5f  %6.2fx  |  %.5f   %.5f\n", k + 1, toBypass ? "ON " : "OFF",
                    t / kFs, disc, gap, prog, disc / std::max(prog, 1e-9f), st, sm);
    }
    std::printf("    worst disc %.5f (%.1f dBFS)\n", worst, dbfs(worst));
    if (worstDisc) *worstDisc = worst;
}

int render(const std::string& tag, const std::string& raw) {
    g_subPeak = std::pow(10.f, envf("AB_MOSES_SRC_DBFS", -23.f) / 20.f);
    g_hotPeak = std::pow(10.f, envf("AB_MOSES_BYP_DBFS", -12.f) / 20.f);
    kCompThr1 = envf("AB_MOSES_THR1", 0.20f); kCompThr2 = envf("AB_MOSES_THR2", 0.30f); kCompRatio = envf("AB_MOSES_RATIO", 0.4f);
    std::printf("[%s] Moses comp: band1 thr %.1f dB, band2 thr %.1f dB, ratio %.1f:1\n", tag.c_str(),
                param_conv::toMosesThreshDb(kCompThr1), param_conv::toMosesThreshDb(kCompThr2), param_conv::toMosesRatio(kCompRatio));
    const Stereo src = makeSource();
    if (tag == "new") writeRaw(raw + "/source.f32", src);
    struct Job { const char* name; Scn sc; };
    const Job jobs[] = {
        { "on_ref",             { false, -100.f, 0, true } },   // Moses active  = bypass "off" steady reference
        { "dry_ref",            { false, -100.f, 1, true } },   // Moses bypassed = bypass "on" steady reference
        { "bypass",             { false, -100.f, 2, true } },
        { "comp_on",            { true,  -100.f, 0, true } },
        { "comp_off",           { true,  -100.f, 1, true } },
        { "bypass_comp",        { true,  -100.f, 2, true } },
        { "ref_direct",         { false, -100.f, 0 } },          // scenario 3: Moses active, no subroar
        { "dry_direct",         { false, -100.f, 1 } },
        { "subroar",            { false,   -6.f, 0 } },
        { "subroar0db",         { false,    0.f, 0 } },
        { "ref_subroar_bypass", { false,   -6.f, 1 } },
    };
    std::vector<Out> outs;
    std::printf("[%s] input A peak: bypass groups %.1f dBFS, subroar groups %.1f dBFS; bus/out limiter threshold"
                " -1 dBFS = 0.8913, clip knee -3 dBFS = 0.7079\n", tag.c_str(), dbfs(g_hotPeak), dbfs(g_subPeak));
    for (const Job& j : jobs) {
        outs.push_back(runEngine(src, j.sc));
        const Out& o = outs.back();
        std::printf("[%s] %-20s bus peak %.4f (%6.2f dBFS)  master peak %.4f  max|master-bus| %.2g%s\n", tag.c_str(), j.name,
                    peakOf(o.bus), dbfs(peakOf(o.bus)), peakOf(o.master), maxDiff(o.master, o.bus),
                    peakOf(o.bus) > 0.7079f ? "  OVER THE CLIP KNEE" : "");
        writeRaw(raw + "/" + j.name + "_" + tag + ".f32", o.master);
    }
    std::printf("[%s] toggle clicks (master out):\n", tag.c_str());
    toggleReport("bypass     ", outs[2].master, outs[0].master, outs[1].master, outs[2].toggles, nullptr);
    toggleReport("bypass_comp", outs[5].master, outs[3].master, outs[4].master, outs[5].toggles, nullptr);
    return 0;
}

// ── finish: post-gain, WAVs, band table ──────────────────────────────────────────────────────────
struct Biq {
    double b0, b1, b2, a1, a2, x1 = 0, x2 = 0, y1 = 0, y2 = 0;
    Biq(bool hp, double fc, double q) {
        const double w = 2 * M_PI * fc / kFs, c = std::cos(w), al = std::sin(w) / (2 * q), a0 = 1 + al;
        if (hp) { b0 = (1 + c) / 2; b1 = -(1 + c); b2 = b0; } else { b0 = (1 - c) / 2; b1 = 1 - c; b2 = b0; }
        b0 /= a0; b1 /= a0; b2 /= a0; a1 = -2 * c / a0; a2 = (1 - al) / a0;
    }
    double run(double x) { const double y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2; x2 = x1; x1 = x; y2 = y1; y1 = y; return y; }
};
// 4th-order Butterworth HP at lo, then 4th-order Butterworth LP at hi, on the mid (L+R)/2.
// The first 0.5 s (filter settling, engine warmup) is not counted.
double bandRmsDb(const Stereo& s, double lo, double hi, float gain) {
    Biq h1(true, lo, 0.5412), h2(true, lo, 1.3066), l1(false, hi, 0.5412), l2(false, hi, 1.3066);
    double acc = 0; size_t cnt = 0;
    for (size_t n = 0; n < s.L.size(); ++n) {
        const double y = l2.run(l1.run(h2.run(h1.run(0.5 * (s.L[n] + s.R[n]) * gain))));
        if (n >= (size_t)(0.5 * kFs)) { acc += y * y; ++cnt; }
    }
    return 10.0 * std::log10(acc / (double)cnt + 1e-30);
}

int finish(const std::string& raw, const std::string& outDir) {
    struct Item { std::string file, rawName; };
    struct Group { const char* name; std::vector<Item> items; };
    const std::vector<Group> groups = {
        { "source",      { { "source", "source" } } },
        { "bypass",      { { "bypass_old", "bypass_old" }, { "bypass_new", "bypass_new" } } },
        { "bypass_comp", { { "bypass_comp_old", "bypass_comp_old" }, { "bypass_comp_new", "bypass_comp_new" } } },
        { "subroar-6",   { { "subroar_old", "subroar_old" }, { "subroar_new", "subroar_new" },
                           { "ref_direct", "ref_direct_new" }, { "ref_subroar_bypass", "ref_subroar_bypass_new" } } },
        { "subroar0db",  { { "subroar0db_old", "subroar0db_old" }, { "subroar0db_new", "subroar0db_new" } } },
    };
    const double bands[][2] = { {30, 60}, {60, 120}, {120, 250}, {250, 500}, {500, 2000} };
    std::printf("\nband RMS of the RAW engine output (mid (L+R)/2, dBFS, t >= 0.5 s, before any post-gain:\n"
                "comparable across every file)\n");
    std::printf("  %-22s %8s %8s %8s %8s %8s | %8s  post-gain\n", "file", "30-60", "60-120", "120-250", "250-500", "500-2k", "peak");
    for (const Group& g : groups) {
        std::vector<Stereo> ss(g.items.size());
        float hottest = 0.f;
        for (size_t i = 0; i < g.items.size(); ++i) {
            if (!readRaw(raw + "/" + g.items[i].rawName + ".f32", ss[i])) { std::fprintf(stderr, "missing %s\n", g.items[i].rawName.c_str()); return 2; }
            hottest = std::max(hottest, peakOf(ss[i]));
        }
        const float post = std::pow(10.f, -1.f / 20.f) / hottest;
        for (size_t i = 0; i < g.items.size(); ++i) {
            const std::string path = outDir + "/" + g.items[i].file + ".wav";
            if (!writeWav24(path, ss[i], post)) { std::fprintf(stderr, "cannot write %s\n", path.c_str()); return 3; }
            std::printf("  %-22s", g.items[i].file.c_str());
            for (auto& b : bands) std::printf(" %8.2f", bandRmsDb(ss[i], b[0], b[1], 1.f));
            std::printf(" | %8.2f  %+.2f dB (group %s)\n", dbfs(peakOf(ss[i])), dbfs(post), g.name);
        }
    }
    // extra comparisons, raw
    Stereo a, b;
    if (readRaw(raw + "/ref_direct_old.f32", a) && readRaw(raw + "/ref_direct_new.f32", b)) {
        const float d = maxDiff(a, b);
        std::printf("\nref_direct old vs new (no subroar, Moses active): max |diff| = %.3g (%.1f dBFS)%s\n", d, dbfs(d),
                    d == 0.f ? "  BIT-IDENTICAL" : "");
        Stereo df = a;
        for (size_t n = 0; n < df.L.size(); ++n) { df.L[n] -= b.L[n]; df.R[n] -= b.R[n]; }
        std::printf("  diff band RMS dBFS:");
        for (auto& bd : bands) std::printf(" %.1f", bandRmsDb(df, bd[0], bd[1], 1.f));
        std::printf("   (ref_direct itself:");
        for (auto& bd : bands) std::printf(" %.1f", bandRmsDb(b, bd[0], bd[1], 1.f));
        std::printf(")\n");
    }
    if (readRaw(raw + "/dry_direct_old.f32", a) && readRaw(raw + "/dry_direct_new.f32", b))
        std::printf("dry_direct old vs new (Moses bypassed, no subroar): max |diff| = %.3g\n", maxDiff(a, b));
    if (readRaw(raw + "/comp_on_new.f32", a) && readRaw(raw + "/on_ref_new.f32", b)) {
        std::printf("Moses compression (comp_on vs on_ref, new, ~ gain reduction): band delta dB =");
        for (auto& bd : bands) std::printf(" %+.2f", bandRmsDb(a, bd[0], bd[1], 1.f) - bandRmsDb(b, bd[0], bd[1], 1.f));
        std::printf("\n");
    }
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    if (argc == 4 && std::string(argv[1]) == "render") return render(argv[2], argv[3]);
    if (argc == 4 && std::string(argv[1]) == "finish") return finish(argv[2], argv[3]);
    std::fprintf(stderr, "usage: ab_moses render <old|new> <rawdir> | finish <rawdir> <outdir>\n");
    return 1;
}
