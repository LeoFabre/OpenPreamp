// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// Svf.hpp — TPT (topology-preserving transform) filters after Zavalishin,
// "The Art of VA Filter Design". Coefficients are shared across channels and
// set at control rate only; states are per-channel.

#include <cmath>

namespace bigknob {

constexpr float kPi = 3.14159265358979323846f;

// 2-pole state-variable filter.
struct SvfCoeffs {
    float k = 1.0f;                          // damping = 1/Q
    float a1 = 0.0f, a2 = 0.0f, a3 = 0.0f;

    // fc: cutoff Hz (caller clamps to < 0.45*sr), q in [0.1, 16]
    void set(float fc, float q, float sr) noexcept {
        const float g = std::tan(kPi * fc / sr);
        k  = 1.0f / q;
        a1 = 1.0f / (1.0f + g * (g + k));
        a2 = g * a1;
        a3 = g * a2;
    }
};

struct SvfState {
    float ic1 = 0.0f, ic2 = 0.0f;

    void reset() noexcept { ic1 = ic2 = 0.0f; }
    bool finite() const noexcept { return std::isfinite(ic1) && std::isfinite(ic2); }

    // One sample; writes the simultaneous HP and LP outputs.
    inline void process(float in, const SvfCoeffs& c, float& hp, float& lp) noexcept {
        const float v3 = in - ic2;
        const float v1 = c.a1 * ic1 + c.a2 * v3;
        const float v2 = ic2 + c.a2 * ic1 + c.a3 * v3;
        ic1 = 2.0f * v1 - ic1;
        ic2 = 2.0f * v2 - ic2;
        hp  = in - c.k * v1 - v2;
        lp  = v2;
    }
};

// General 1-pole TPT low/high-pass (used by GrillDist's emphasis stage; no longer part of BigKnob).
struct OnePoleCoeffs {
    float G = 0.0f;
    void set(float fc, float sr) noexcept {
        const float g = std::tan(kPi * fc / sr);
        G = g / (1.0f + g);
    }
};

struct OnePoleState {
    float s = 0.0f;

    void reset() noexcept { s = 0.0f; }
    bool finite() const noexcept { return std::isfinite(s); }

    inline float lp(float in, const OnePoleCoeffs& c) noexcept {
        const float v = c.G * (in - s);
        const float y = v + s;
        s = y + v;
        return y;
    }
    inline float hp(float in, const OnePoleCoeffs& c) noexcept {
        return in - lp(in, c);
    }
};

// RBJ peaking EQ (cookbook). gainDb < 0 = a finite-depth dip ("notch"); the
// caller skips the stage bit-exactly when gainDb == 0 (transparent).
struct PeakCoeffs {
    float b0 = 1.f, b1 = 0.f, b2 = 0.f, a1 = 0.f, a2 = 0.f;
    void set(float fc, float q, float gainDb, float sr) noexcept {
        const float A  = std::pow(10.f, gainDb / 40.f);
        const float w0 = kPi * 2.f * fc / sr;
        const float cw = std::cos(w0), sw = std::sin(w0);
        const float alpha = sw / (2.f * q);
        const float a0 = 1.f + alpha / A;
        b0 = (1.f + alpha * A) / a0;
        b1 = (-2.f * cw) / a0;
        b2 = (1.f - alpha * A) / a0;
        a1 = (-2.f * cw) / a0;
        a2 = (1.f - alpha / A) / a0;
    }
};
struct PeakState {
    float z1 = 0.f, z2 = 0.f;                       // transposed direct form II
    void reset() noexcept { z1 = z2 = 0.f; }
    bool finite() const noexcept { return std::isfinite(z1) && std::isfinite(z2); }
    inline float process(float x, const PeakCoeffs& c) noexcept {
        const float y = c.b0 * x + z1;
        z1 = c.b1 * x - c.a1 * y + z2;
        z2 = c.b2 * x - c.a2 * y;
        return y;
    }
};

} // namespace bigknob
