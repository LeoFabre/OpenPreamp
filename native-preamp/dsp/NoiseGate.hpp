// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// nx::NoiseGate — the input noise gate (story 2.4, FR-33, 2026-11-30, Leo).
//
// One per input A-D, BEFORE the strip: it reads the raw input, so its threshold does not move
// when the operator rides the gain or fader (a console's gate sits there too). On C/D the fixed
// order `strip -> larsen -> [talkover detector]` is untouched: the gate is upstream of all of it.
// OFF by default; with the enable off InputCore does not call process() at all and the strip
// reads the input buffer itself, so the path is bit-exact and costs nothing.
//
// Stereo inputs (A, B) are LINKED: one detector on max(|L|, |R|), one gain for both sides, so
// the image never shifts while the gate moves.
//
// Detector: peak follower, instant rise, 20 ms fall (smooths the zero crossings of a low note so
// it does not read as silence every half period: an 80 Hz note dips 2.7 dB between peaks, inside
// the hysteresis band; lower notes are bridged by the hold).
// State: opens above the threshold; closes only once the level has stayed below (threshold -
// kHysteresisDb) for the whole HOLD time, without a break. The hysteresis band plus the hold are what keep a signal
// hovering at the threshold from chattering — not the gain smoothing, which only shapes edges.
// Gain: one-pole toward 1 (open, ATTACK time constant) or toward the range floor (closed,
// RELEASE time constant). RANGE is how far a closed gate attenuates: 0 dB = never acts,
// 80 dB = effectively silent.

#include <algorithm>
#include <cmath>

namespace nx {

class NoiseGate {
public:
    static constexpr float kHysteresisDb = 4.f;
    static constexpr float kDetectorFallMs = 20.f;

    void setSampleRate(float fs) {
        fs_ = std::max(1.f, fs);
        envFall_ = coef(kDetectorFallMs);
        updateTimes();
    }
    void setThresholdDb(float db) {
        if (!std::isfinite(db)) return;
        thrOpen_  = dbToLin(db);
        thrClose_ = dbToLin(db - kHysteresisDb);
    }
    void setRangeDb(float db) {
        if (!std::isfinite(db)) return;
        floor_ = dbToLin(-std::clamp(db, 0.f, 120.f));
    }
    void setAttackMs(float ms)  { if (std::isfinite(ms)) { attackMs_  = std::max(0.01f, ms); updateTimes(); } }
    void setHoldMs(float ms)    { if (std::isfinite(ms)) { holdMs_    = std::max(0.f,   ms); updateTimes(); } }
    void setReleaseMs(float ms) { if (std::isfinite(ms)) { releaseMs_ = std::max(0.1f,  ms); updateTimes(); } }

    // Back to "open, quiet": called when the gate is (re)enabled, so it starts passing signal and
    // closes through its release if the input is quiet — never a jump from silence on a live input.
    void reset() { env_ = 0.f; gain_ = 1.f; open_ = true; holdLeft_ = holdSamples_; }

    // Mono: inR == outR == nullptr. In-place is allowed (in == out).
    void process(const float* inL, const float* inR, float* outL, float* outR, unsigned n) {
        for (unsigned i = 0; i < n; ++i) {
            const float l = inL[i];
            const float r = inR ? inR[i] : 0.f;
            const float a = std::max(std::fabs(l), std::fabs(r));
            env_ = a > env_ ? a : env_ * envFall_;
            if (env_ >= thrOpen_) {
                open_ = true;
                holdLeft_ = holdSamples_;
            } else if (open_) {
                // The hold counts CONTINUOUS time under the close level: any return above it
                // restarts it. Counting cumulatively let the dips of a low note add up and close
                // the gate on a sustained signal (caught by gate_does_not_chatter_at_the_threshold).
                if (env_ >= thrClose_)  holdLeft_ = holdSamples_;
                else if (holdLeft_ > 0) --holdLeft_;
                else                    open_ = false;
            }
            const float target = open_ ? 1.f : floor_;
            const float k = target > gain_ ? attack_ : release_;
            gain_ = target + (gain_ - target) * k;
            outL[i] = l * gain_;
            if (outR) outR[i] = r * gain_;
        }
        if (gain_ < 1e-20f) gain_ = 0.f;   // no denormals in a long silence
    }

    float gain() const { return gain_; }   // 0..1, for the LED
    bool  isOpen() const { return open_; }

private:
    static float dbToLin(float db) { return std::pow(10.f, db / 20.f); }
    float coef(float ms) const { return std::exp(-1.f / (std::max(0.001f, ms) * 0.001f * fs_)); }
    void updateTimes() {
        attack_  = coef(attackMs_);
        release_ = coef(releaseMs_);
        holdSamples_ = (unsigned)std::lround(holdMs_ * 0.001f * fs_);
    }

    float fs_ = 48000.f;
    float thrOpen_ = dbToLin(-50.f), thrClose_ = dbToLin(-54.f);
    float floor_ = dbToLin(-80.f);
    float attackMs_ = 1.f, holdMs_ = 50.f, releaseMs_ = 150.f;
    float attack_ = 0.f, release_ = 0.f, envFall_ = 0.f;
    unsigned holdSamples_ = 0, holdLeft_ = 0;
    float env_ = 0.f, gain_ = 1.f;
    bool open_ = true;
};

} // namespace nx
