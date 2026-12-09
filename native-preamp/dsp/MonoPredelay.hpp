// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
#include <cstring>
#include <cmath>

namespace nxdsp {

// Mono predelay: a fixed-capacity circular buffer that delays a signal by a
// settable time (ms). Integer-sample read (no fractional interpolation — predelay
// is set-and-forget; a knob sweep glides through integer steps, masked by the
// reverb tail). The delay length is linearly slewed toward its target (~250 ms
// full-range glide) to avoid hard clicks. RT-safe: no allocation after reset(),
// no locks, no syscalls.
class MonoPredelay {
public:
    void reset(float sampleRate, float maxDelayMs) {
        fs_ = sampleRate;
        maxSamples_ = (int)std::ceil(maxDelayMs * 0.001f * fs_) + 1;
        if (maxSamples_ > kCapacity) maxSamples_ = kCapacity;
        if (maxSamples_ < 1) maxSamples_ = 1;
        std::memset(buf_, 0, sizeof(buf_));
        write_ = 0;
        delaySamples_ = 0.f;
        targetSamples_ = 0.f;
        // Full-range glide in ~250 ms.
        slewPerSample_ = (float)(maxSamples_ - 1) / (0.25f * fs_);
        if (slewPerSample_ < 1e-6f) slewPerSample_ = 1e-6f;
    }

    void setDelayMs(float ms) {
        float s = ms * 0.001f * fs_;
        if (s < 0.f) s = 0.f;
        if (s > (float)(maxSamples_ - 1)) s = (float)(maxSamples_ - 1);
        targetSamples_ = s;
    }

    inline float processSample(float x) {
        buf_[write_] = x;
        if (delaySamples_ != targetSamples_) {
            float d = targetSamples_ - delaySamples_;
            if (d > slewPerSample_)       delaySamples_ += slewPerSample_;
            else if (d < -slewPerSample_) delaySamples_ -= slewPerSample_;
            else                          delaySamples_ = targetSamples_;
        }
        int di = (int)delaySamples_;
        int read = write_ - di;
        if (read < 0) read += maxSamples_;
        float y = buf_[read];
        if (++write_ >= maxSamples_) write_ = 0;
        return y;
    }

private:
    static constexpr int kCapacity = 24001; // 500 ms @ 48 kHz + 1
    float fs_ = 48000.f;
    int   maxSamples_ = kCapacity;
    int   write_ = 0;
    float delaySamples_ = 0.f, targetSamples_ = 0.f, slewPerSample_ = 1e-6f;
    float buf_[kCapacity] = {}; // ~96 KB — instances must be static/engine members, never stack locals
};
static_assert(sizeof(MonoPredelay) < 200000, "MonoPredelay must stay a member/static — too large for a stack local");

} // namespace nxdsp
