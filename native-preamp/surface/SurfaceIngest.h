// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// SurfaceIngest.h: the pure logic of the control surface on the engine side, no I/O and no thread.
//  - SurfaceTakeover: the anti-jump state machine of docs/superpowers/specs/2026-06-11-pot-takeover-design.md,
//    one per pot. It lives here and not in the Pico (Leo, 2026-11-05): the values it needs are here.
//  - SurfaceMeterHold: turns the per-block peaks of the meter shm into one MeterFrame.

#include "SurfaceMap.h"
#include <cmath>
#include <cstdint>

namespace nxsurface {

enum class PotState : uint8_t { Synced, Diverged };

constexpr float kSnapEpsilon = 0.02f;  // |pot - value| below this is "the same place"
// Below this, a value we read IS the value we know. What travels the queues is the exact float, so this
// is not a rounding allowance for a law, just float noise: far under one ADC step (2.4e-4).
constexpr float kValueTolerance = 1e-5f;
// How long the old value may still be there after we queued a write. The audio thread drains every
// block (0.36 ms at -p16): a write older than this was lost, or the engine has stalled.
constexpr uint32_t kOwnWriteGraceMs = 250;
// After the boot apply, how long a send-target change still counts as the bridge restoring the stored
// setting (it pushes the device settings as soon as it reaches the new engine) rather than a user edit.
constexpr uint32_t kBootRetargetMs = 15000;

inline float clamp01(float v) { return v < 0.f ? 0.f : (v > 1.f ? 1.f : v); }

// Value scaling, convergent (spec, option 4): the move is applied relative to the remaining travel, so
// the sound moves on the first degree, in the direction of the gesture, and value and pot meet at the
// stop. Linear in the end position, so the path does not matter. A division by zero cannot come from a
// real move: going up, potFrom < potTo <= 1; going down, potFrom > potTo >= 0.
inline float scaleValue(float value, float potFrom, float potTo) {
    const float d = potTo - potFrom;
    float v = value;
    if (d > 0.f && potFrom < 1.f)       v = value + d * (1.f - value) / (1.f - potFrom);
    else if (d < 0.f && potFrom > 0.f)  v = value + d * value / potFrom;
    return std::isfinite(v) ? clamp01(v) : clamp01(value);
}

class SurfaceTakeover {
public:
    // One valid StatusFrame. ReadFn: float(uint16_t id), the current value (atomics, never the RT
    // thread's state). WriteFn: bool(uint16_t id, float norm), false = refused, retried next frame.
    SurfaceTakeover() { for (int i = 0; i < NXS_POT_COUNT; ++i) ids_[i] = kPots[i].id; }

    // Apply the faceplate at boot (Leo, 2026-11-19, amends the spec's "connecting writes nothing"):
    // the FIRST connection of this engine run writes every pot's position and every kill toggle's state,
    // so the sound starts as the faceplate reads instead of asking for a catch-up turn on each pot. Later
    // reconnections (a link drop mid-show) keep the no-jump takeover. Off by default: SurfaceLinkCore
    // turns it on.
    void setApplyAtBoot(bool on) { applyAtBoot_ = on; }

    // Same, with the parameter each pot drives this frame (resolveTargets(): the send pots can be
    // re-pointed by a device setting). A pot whose target changed is re-baselined on its new parameter,
    // like at connection: no write until it moves, then the takeover rule applies, so switching the
    // target never jumps the new send to the pot's position. Exception: within kBootRetargetMs of the
    // boot apply, a retarget is the bridge pushing the stored setting right after the engine started,
    // so the pot is applied on its new target too.
    template <class ReadFn, class WriteFn>
    void onFrame(const nxs_status& s, uint32_t nowMs, const ParamId* targets, ReadFn&& read, WriteFn&& write) {
        const bool bootWindow = bootApplied_ && (uint32_t)(nowMs - bootMs_) < kBootRetargetMs;
        for (int i = 0; i < NXS_POT_COUNT; ++i) {
            if (targets[i] == ids_[i]) continue;
            ids_[i] = targets[i];
            if (!baselined_) continue;
            if (bootWindow) applyPot(i, s.pots[i], nowMs, read, write);
            else rebaselinePot(i, s.pots[i], read);
        }
        onFrame(s, nowMs, read, write);
    }

    template <class ReadFn, class WriteFn>
    void onFrame(const nxs_status& s, uint32_t nowMs, ReadFn&& read, WriteFn&& write) {
        const bool rebaseline = !baselined_ || (uint32_t)(nowMs - lastFrameMs_) >= (uint32_t)NXS_LINK_TIMEOUT_MS;
        lastFrameMs_ = nowMs;
        if (rebaseline) { baseline(s, nowMs, read, write); return; }

        for (int i = 0; i < NXS_POT_COUNT; ++i) stepPot(i, s.pots[i], nowMs, read, write);

        for (int b = 0; b < NXS_TOGGLE_COUNT; ++b) {
            const uint8_t mask = (uint8_t)(1u << b);
            if (((s.toggles ^ toggles_) & mask) == 0) continue;
            if (write((uint16_t)kToggles[b], (s.toggles & mask) ? 1.f : 0.f))
                toggles_ = (uint8_t)(toggles_ ^ mask);
        }
    }

    PotState state(int i) const { return pots_[i].state; }
    ParamId target(int i) const { return ids_[i]; }
    // Position of each pot after invert, as of the last frame. For the ghost UI telemetry.
    const float* positions() const { return pos_; }

private:
    struct Pot {
        PotState state = PotState::Synced;
        uint16_t lastRaw = 0;     // the position the current value already accounts for
        bool     pending = false; // our write is in the queue, not yet visible in the engine
        float    value = 0.f;     // the engine's value as far as we know
        float    expected = 0.f;  // pending: what we wrote
        uint32_t writtenMs = 0;   // pending: when
    };

    template <class ReadFn>
    void rebaselinePot(int i, uint16_t raw, ReadFn& read) {
        Pot& p = pots_[i];
        const float pos = potNorm(i, raw);
        const float cur = read((uint16_t)ids_[i]);
        p.value = std::isfinite(cur) ? cur : 0.f;
        p.lastRaw = raw;
        p.pending = false;
        p.state = std::fabs(pos - p.value) < kSnapEpsilon ? PotState::Synced : PotState::Diverged;
        pos_[i] = pos;
    }

    // Boot apply of one pot: write its position (Synced, an own write in flight). A refused write
    // (queue full) falls back to the takeover baseline, nothing is lost.
    template <class ReadFn, class WriteFn>
    void applyPot(int i, uint16_t raw, uint32_t nowMs, ReadFn& read, WriteFn& write) {
        rebaselinePot(i, raw, read);
        Pot& p = pots_[i];
        const float pos = pos_[i];
        if (std::fabs(pos - p.value) <= kValueTolerance) { p.state = PotState::Synced; return; }
        if (!write((uint16_t)ids_[i], pos)) return;
        p.state = PotState::Synced;
        p.pending = true;
        p.expected = pos;
        p.writtenMs = nowMs;
    }

    template <class ReadFn, class WriteFn>
    void baseline(const nxs_status& s, uint32_t nowMs, ReadFn& read, WriteFn& write) {
        const bool apply = applyAtBoot_ && !bootApplied_;
        for (int i = 0; i < NXS_POT_COUNT; ++i) {
            if (apply) applyPot(i, s.pots[i], nowMs, read, write);
            else rebaselinePot(i, s.pots[i], read);
        }
        if (apply) {
            // toggles_ = what the engine holds now, so the next frame's toggle pass writes every kill
            // the faceplate disagrees with (and retries any refused write, like a flip).
            uint8_t engine = 0;
            for (int b = 0; b < NXS_TOGGLE_COUNT; ++b)
                if (read((uint16_t)kToggles[b]) >= 0.5f) engine = (uint8_t)(engine | (1u << b));
            toggles_ = engine;
            bootApplied_ = true;
            bootMs_ = nowMs;
        } else {
            toggles_ = s.toggles;
        }
        baselined_ = true;
    }

    template <class ReadFn, class WriteFn>
    void stepPot(int i, uint16_t raw, uint32_t nowMs, ReadFn& read, WriteFn& write) {
        Pot& p = pots_[i];
        const float pos = potNorm(i, raw);
        pos_[i] = pos;
        float cur = read((uint16_t)ids_[i]);
        if (!std::isfinite(cur)) cur = p.value;

        // Who wrote what we are reading?
        bool foreign = false;
        if (p.pending) {
            if (std::fabs(cur - p.expected) <= kValueTolerance) {
                p.value = p.expected;     // ours has landed
                p.pending = false;
            } else if (std::fabs(cur - p.value) <= kValueTolerance
                       && (uint32_t)(nowMs - p.writtenMs) < kOwnWriteGraceMs) {
                return;                   // ours is still in the queue. One write in flight per pot: a
                                          // move meanwhile stays visible in raw != lastRaw and is
                                          // coalesced into the next write, nothing is lost.
            } else {
                foreign = true;           // neither ours nor the old value, or ours never landed
                p.pending = false;
            }
        } else if (std::fabs(cur - p.value) > kValueTolerance) {
            foreign = true;
        }
        if (foreign) {
            p.value = cur;                // while DIVERGED this only recalibrates the reference
            if (p.state == PotState::Synced && std::fabs(pos - cur) >= kSnapEpsilon)
                p.state = PotState::Diverged;
        }

        if (raw == p.lastRaw) return;     // no move of the pot, no write, ever

        float target = pos;
        PotState next = PotState::Synced;
        if (p.state == PotState::Diverged) {
            target = scaleValue(p.value, potNorm(i, p.lastRaw), pos);
            const bool atStop = raw == 0 || raw == NXS_POT_MAX;
            next = (atStop || std::fabs(pos - target) < kSnapEpsilon) ? PotState::Synced : PotState::Diverged;
        }
        if (std::fabs(target - p.value) > kValueTolerance) {
            if (!write((uint16_t)ids_[i], target)) return;  // refused: nothing committed
            p.pending = true;
            p.expected = target;
            p.writtenMs = nowMs;
        }
        p.lastRaw = raw;
        p.state = next;
    }

    Pot      pots_[NXS_POT_COUNT];
    ParamId  ids_[NXS_POT_COUNT];     // what each pot drives (kPots, or resolveTargets())
    bool     applyAtBoot_ = false;
    bool     bootApplied_ = false;     // once per engine run: reconnections keep the takeover
    uint32_t bootMs_ = 0;
    float    pos_[NXS_POT_COUNT] = {};
    uint8_t  toggles_ = 0;
    bool     baselined_ = false;
    uint32_t lastFrameMs_ = 0;
};

// ---- meters --------------------------------------------------------------------------------
// One sample of the meter shm: linear peaks (|sample|) and gain reductions in dB.
struct SurfaceMeterInput {
    float mosesPeak[NXS_MOSES_BANDS];  // slot 0, values[0..3]
    float mosesGr[NXS_MOSES_BANDS];    // slot 0, values[4..7], magnitude
    float masterPeakL, masterPeakR;    // slot 9 values[0], [1]: L on vu_master, R on vu_booth (2026-11-14)
    float masterGr;                    // slot 9 values[2]: bottom row of both boards
    float boothPeak;                   // slot 10, max L/R: D37 of the Booth board (or its bar, VU_BOOTH)
    float boothGr;                     // slot 10 values[2]: bottom row of vu_booth in VU_BOOTH mode
    float statusPeak[NXS_STATUS_LEDS]; // slots 1..6
};

// The slots hold per-BLOCK values (0.36 ms at -p16), overwritten by the next block, so reading them at
// the frame rate would see one block in 27 and miss transients. This keeps the max between two frames.
class SurfaceMeterHold {
public:
    void accumulate(const SurfaceMeterInput& in) {
        for (int i = 0; i < NXS_MOSES_BANDS; ++i) {
            up(h_.mosesPeak[i], in.mosesPeak[i]);
            up(h_.mosesGr[i], std::fabs(in.mosesGr[i]));
        }
        up(h_.masterPeakL, in.masterPeakL);
        up(h_.masterPeakR, in.masterPeakR);
        up(h_.masterGr, std::fabs(in.masterGr));
        up(h_.boothPeak, in.boothPeak);
        up(h_.boothGr, std::fabs(in.boothGr));
        for (int i = 0; i < NXS_STATUS_LEDS; ++i) up(h_.statusPeak[i], in.statusPeak[i]);
    }

    // The frame since the last take(); resets the hold. `vuBooth` (LED_VU_MODE): [12] [14] [15] carry
    // master max L/R, booth max L/R and the booth GR instead (SurfaceProtocol.h, flags bit 1, which
    // SurfaceLink sets).
    nxs_meters take(bool vuBooth = false) {
        nxs_meters m{}; // brightness, flags, clip mode and palette are filled by SurfaceLink
        m.seq = seq_++;
        for (int i = 0; i < NXS_MOSES_BANDS; ++i) {
            m.mosesLevel[i] = level(h_.mosesPeak[i]);
            m.mosesGr[i] = nxs_gr_encode(h_.mosesGr[i]);
        }
        m.masterLevelL = level(h_.masterPeakL);
        m.masterLevelR = level(h_.masterPeakR);
        m.masterGr = nxs_gr_encode(h_.masterGr);
        m.boothLevel = level(h_.boothPeak);
        if (vuBooth) {
            m.masterLevelL = level(h_.masterPeakL > h_.masterPeakR ? h_.masterPeakL : h_.masterPeakR);
            m.masterLevelR = m.boothLevel;
            m.boothLevel = nxs_gr_encode(h_.boothGr);
        }
        for (int i = 0; i < NXS_STATUS_LEDS; ++i) m.statusLevel[i] = level(h_.statusPeak[i]);
        reset();
        return m;
    }

    void reset() { h_ = SurfaceMeterInput{}; }

private:
    static void up(float& hold, float v) { if (v > hold) hold = v; } // false for NaN
    static uint8_t level(float peak) {
        return peak > 0.f ? nxs_level_encode(20.f * std::log10(peak)) : (uint8_t)0;
    }
    SurfaceMeterInput h_{};
    uint8_t seq_ = 0;
};

} // namespace nxsurface
