// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// Deterministic stereo test signal: Paul-Kellet pink noise (LCG-seeded) + a
// log sweep 20 Hz -> 18 kHz, peak-normalised to ~ -6 dBFS. Integer LCG only, so
// it is identical across runs and machines. Factored from
// hamburger-dpf/test/test_render_offline.cpp.
#include <vector>
#include <cstdint>
#include <cmath>
#include <algorithm>

namespace testsig {

constexpr double kFs    = 48000.0;
constexpr int    kBlock = 256;
constexpr int    kTotal = static_cast<int>(2.0 * kFs); // ~2 s

// ── Rate-parameterized generator (Story 7.1, Task 6 / AC8) ──────────────────
// The harness historically hardcoded 48 kHz. Epic 7 offers the engine at 44.1
// AND 48 kHz on the desktop (D3), so rate-sensitive tests must run at BOTH.
// kFs above stays 48 kHz for the ~30 existing single-rate tests; a rate-aware
// test builds its signal at an explicit fs via makeStereoAt(fs, seconds, ...)
// — native_rate_invariance_test.cpp uses the 44.1/48 kHz pair directly.
// 96 kHz is deliberately NOT offered (Freeverb / MonoPredelay are not rate-safe
// there and AC3 forbids editing DSP headers — see deferred-work.md).

struct PinkGen {
    uint32_t s;
    float b0=0,b1=0,b2=0,b3=0,b4=0,b5=0,b6=0;
    explicit PinkGen(uint32_t seed) : s(seed ? seed : 1u) {}
    float white() {
        s = 1664525u * s + 1013904223u;
        return (static_cast<float>(s >> 8) * (1.0f / 8388608.0f)) - 1.0f;
    }
    float next() {
        const float w = white();
        b0 = 0.99886f*b0 + w*0.0555179f;
        b1 = 0.99332f*b1 + w*0.0750759f;
        b2 = 0.96900f*b2 + w*0.1538520f;
        b3 = 0.86650f*b3 + w*0.3104856f;
        b4 = 0.55000f*b4 + w*0.5329522f;
        b5 = -0.7616f*b5 - w*0.0168980f;
        const float pink = b0+b1+b2+b3+b4+b5+b6 + w*0.5362f;
        b6 = w*0.115926f;
        return pink * 0.125f;
    }
};

// Rate-parameterized generator: the SAME pink+sweep program (20 Hz -> 18 kHz), for
// `seconds` of audio at sample rate `fs`. The log-sweep is defined in WALL-CLOCK time
// (t in seconds), so a given frequency lands at the same instant at every rate — which
// is exactly what a rate-invariance test needs. Peak-normalised to ~ -6 dBFS.
inline void makeStereoAt(double fs, double seconds,
                         std::vector<float>& L, std::vector<float>& R) {
    const int total = static_cast<int>(seconds * fs);
    L.assign(total, 0.0f);
    R.assign(total, 0.0f);
    PinkGen pl(1234567u), pr(1234568u);
    const double dur = seconds;
    const double f0 = 20.0, f1 = 18000.0;
    const double k = std::log(f1 / f0);
    float peak = 0.0f;
    for (int n = 0; n < total; ++n) {
        const double t = double(n) / fs;
        const double phase = 2.0*M_PI*f0*dur/k*(std::exp(k*t/dur) - 1.0);
        const float sw = static_cast<float>(std::sin(phase));
        const float l = 0.6f*pl.next() + 0.5f*sw;
        const float r = 0.6f*pr.next() + 0.5f*sw;
        L[n] = l; R[n] = r;
        peak = std::max({peak, std::fabs(l), std::fabs(r)});
    }
    if (peak <= 0.0f) peak = 1.0f;
    const float target = std::pow(10.0f, -6.0f/20.0f);
    const float scale = target / peak;
    for (int n = 0; n < total; ++n) { L[n]*=scale; R[n]*=scale; }
}

// Back-compat: the original 48 kHz / ~2 s program, unchanged for existing callers.
inline void makeStereo(std::vector<float>& L, std::vector<float>& R) {
    makeStereoAt(kFs, double(kTotal) / kFs, L, R);
}

} // namespace testsig
