// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// native-preamp/host/Patchbay.h — Story 7.3 (Epic 7 desktop JUCE port).
//
// Host-side runtime routing built on ChannelMap. A configurable host (the JUCE desktop) owns a
// Patchbay and, per audio block, does: gather() -> nxhost::processEngineBlock(...) -> scatter().
// The Bela host does NOT use this — it keeps its compile-time Config.h gather/scatter (bit-exact).
//
// Responsibilities:
//   * gather()  : point each EngineInputs pointer at a device input channel / an internal loopback
//                 bus / the shared silence buffer, per the map. Every input is non-null (silence,
//                 never nullptr) so the seam's debug asserts hold.
//   * prepareOutputs() : wire EngineOutputs at per-port scratch buffers, honoring the null-PAIR
//                 rule (a stage with no routed port stays null -> skipped inside process()).
//   * scatter() : after process() has filled the scratch, write each output to its device channel
//                 / capture it into a loopback bus for NEXT block; ZERO every device output channel
//                 not driven (clean silence, never stale — the kUnusedOut invariant, generalized).
//
// The internal loopback is a FIXED one-block (kMaxBlock-frame) delay by design (Story 7.3 D1): a
// send is read back as its return exactly kMaxBlock samples later. It is implemented as a
// sample-continuous ring delay line per bus/channel, NOT a per-sub-block buffer — so the delay is
// independent of how the host sub-blocks the device buffer (a 480-frame CoreAudio buffer sub-blocked
// 128+128+128+96 reconstructs a clean, un-spliced return). Desktop-only; the Bela uses real hardware
// loops. Latency: kMaxBlock/44100 ≈ 2.9 ms @ 44.1k, /48000 ≈ 2.67 ms @ 48k.
//
// RT-safe: all buffers are fixed-size members (no alloc), no locks/syscalls/logging. Swap the map
// with setMap() off the audio thread (or at a block boundary — ChannelMap is trivially copyable).
// PLATFORM-FREE: includes only ChannelMap.h + the seam header + <atomic> (std, no OS).
//
// Story 7.8 adds a SECOND ring, the system-audio capture ring, which is CROSS-THREAD (unlike the
// FX loopback ring, which is written and read by the one audio thread): an OS capture thread
// (WASAPI loopback / Core Audio tap) is the producer via pushSystemAudio(); gather() on the audio
// thread is the consumer. It is a lock-free SPSC ring (free-running atomic indices, acquire/release
// — the InputCore pushParam/drainParams shape), so the producer never blocks the audio thread and
// the audio thread never blocks the producer. Underrun (capture lagging) → silence, never a stall.
// Samples must ALREADY be at the engine rate when pushed (the backend resamples — Story 7.8 Task 3).

#include "ChannelMap.h"
#include "AudioCallbackContract.h"   // EngineInputs / EngineOutputs / kMaxBlock
#include <atomic>
#include <mutex>

namespace nxhost {

class Patchbay {
public:
    // ── Map ownership: double-buffered, swapped at a block boundary (Story 7.6 Task 1) ──────────
    //
    // Until 7.6 the map was only ever set with audio STOPPED (setMap() from prepareToPlay), so a bare
    // `map_ = m` copy was safe and that is what this was. The routing UI swaps it from a CONTROL
    // thread while the audio thread is mid-callback, which made that copy two distinct defects:
    //   * a data race — the audio thread reading a struct another thread is overwriting;
    //   * a SPLIT BLOCK — gather(), prepareOutputs() and scatter() each read the map independently,
    //     so a swap landing between them applied half of one map and half of the other, which is a
    //     wrong routing nobody wrote rather than merely a late one.
    // So: two maps, an atomic generation counter selecting one (slot = gen & 1), and the audio side
    // PINS the active map once per block and uses that pin for all three calls. A swap therefore
    // takes effect at the next block boundary, whole or not at all.
    //
    // setMap() has TWO writers (Story 7.6 code review): the ControlServer socket thread via
    // RoutingService::applyRouting(), AND the audio-device/prepareToPlay thread via the host's
    // loadChannelMap(). A bare read-modify-write of gen_ let them lose an update and tear a map the
    // audio thread then pinned mid-block. writerMx_ serializes the two writers. It is NEVER taken by
    // the audio RENDER thread — that thread only reads, lock-free, through pinBlock() — so the lock
    // stays off the RT path.
    void setMap(const ChannelMap& m) {
        std::lock_guard<std::mutex> lk(writerMx_);
        const uint32_t next = gen_.load(std::memory_order_relaxed) + 1u;
        const unsigned slot = next & 1u;
        maps_[slot] = m;
        // Precompute once (off the audio thread) whether any input port sources system audio, so
        // gather() only drains the capture ring when the feature is actually routed.
        bool sys = false;
        for (uint8_t p = 0; p < kNumInPorts; ++p)
            if (maps_[slot].in[p].kind == SrcKind::SystemLoopback) sys = true;
        sysActive_[slot] = sys;
        // Release: everything written above is visible to the acquire in pinBlock() below.
        gen_.store(next, std::memory_order_release);
    }
    const ChannelMap& map() const { return maps_[gen_.load(std::memory_order_acquire) & 1u]; }

    // True iff any input port routes SrcKind::SystemLoopback — the host uses this to decide whether
    // to run the OS capture backend at all (Story 7.8). Computed in setMap(), off the audio thread.
    bool systemAudioRouted() const { return sysActive_[gen_.load(std::memory_order_acquire) & 1u]; }

    // ── System-audio capture ring (Story 7.8) — PRODUCER side (OS capture thread) ──────────────
    // Push `n` frames of stereo audio ALREADY RESAMPLED to the engine rate. Lock-free, wait-free,
    // never allocates. If the ring is full (consumer lagging, unusual) the excess is DROPPED rather
    // than blocking the capture thread. Call resetSystemAudio() before the first push after a
    // (re)start / endpoint change so a stale tail is not replayed.
    void pushSystemAudio(const float* L, const float* R, unsigned n) {
        unsigned w = sysWrite_.load(std::memory_order_relaxed);
        const unsigned r = sysRead_.load(std::memory_order_acquire);
        for (unsigned i = 0; i < n; ++i) {
            if (w - r >= kSysRingLen) break;          // full → drop the rest (never block/alloc)
            sysRingL_[w & (kSysRingLen - 1)] = L[i];
            sysRingR_[w & (kSysRingLen - 1)] = R[i];
            ++w;
        }
        sysWrite_.store(w, std::memory_order_release);
    }

    // Reset the capture ring (drop everything buffered). Call from the audio side on enable/disable
    // or endpoint change so the next drain starts clean. Cheap; safe to call before capture starts.
    void resetSystemAudio() {
        sysRead_.store(0, std::memory_order_relaxed);
        sysWrite_.store(0, std::memory_order_release);
    }

    // Fill `in` from device inputs / loopback buses / silence. `devIn[c]` addresses >= F floats for
    // device input channel c (already offset to this sub-block); c valid in [0, nDevIn). A Device
    // source whose channel index is out of range degrades to silence (the readCh bounds-guard rule).
    // A Loopback source reads the bus delayed by exactly kMaxBlock samples from the continuous ring
    // and hands back a contiguous per-port scratch pointer (the ring may wrap, so we cannot return a
    // raw ring pointer). Must be called with the SAME F as the matching scatter() for this sub-block.
    void gather(EngineInputs& in, const float* const* devIn, int nDevIn, unsigned F) {
        pinBlock();   // the block's entry point: pin the active map (and notice a re-patch) ONCE
        // Drain the system-audio capture ring ONCE per block (both L and R ports read the same
        // drained scratch, so draining per-port would consume 2×F and desync L/R). Underrun →
        // silence-fill the tail (capture lagging must never stall the audio thread). Only when a
        // port actually routes system audio, so an idle feature does not consume captured frames.
        // Read from the PINNED map, not the live one, so this agrees with src() below.
        if (sysActive_[seenGen_ & 1u]) {
            unsigned rd = sysRead_.load(std::memory_order_relaxed);
            const unsigned wr = sysWrite_.load(std::memory_order_acquire);
            const unsigned avail = wr - rd;
            const unsigned take = (avail < F) ? avail : F;
            for (unsigned n = 0; n < take; ++n) {
                sysIn_[0][n] = sysRingL_[(rd + n) & (kSysRingLen - 1)];
                sysIn_[1][n] = sysRingR_[(rd + n) & (kSysRingLen - 1)];
            }
            for (unsigned n = take; n < F; ++n) { sysIn_[0][n] = 0.f; sysIn_[1][n] = 0.f; }
            sysRead_.store(rd + take, std::memory_order_release);
        }
        auto src = [&](InPort p, int loopCh) -> const float* {
            const InRoute& r = blockMap_->in[p];
            if (r.kind == SrcKind::Device)
                return (r.deviceCh < nDevIn) ? devIn[r.deviceCh] : silence_;
            if (r.kind == SrcKind::Loopback && r.loop != LOOP_NONE) {
                float* dst = loopIn_[p];
                const float* ring = loopRing_[r.loop][loopCh];
                for (unsigned n = 0; n < F; ++n)
                    dst[n] = ring[(loopPos_ + kLoopRingLen - kMaxBlock + n) % kLoopRingLen];
                return dst;
            }
            if (r.kind == SrcKind::SystemLoopback)
                return sysIn_[loopCh & 1];            // drained above; L=0 / R=1 by the port's channel
            return silence_;
        };
        in.aL = src(IN_A_L, 0);            in.aR = src(IN_A_R, 1);
        in.bL = src(IN_B_L, 0);            in.bR = src(IN_B_R, 1);
        in.c  = src(IN_C,   0);            in.d  = src(IN_D,   1);
        in.fxARetL = src(IN_FXA_RET_L, 0); in.fxARetR = src(IN_FXA_RET_R, 1);
        in.fxBRetL = src(IN_FXB_RET_L, 0); in.fxBRetR = src(IN_FXB_RET_R, 1);
    }

    // Wire the REQUIRED bus + each output stage at its scratch, honoring the null-pair rule.
    // A stage is active iff BOTH its ports are routed (not None); a half-routed stage is treated as
    // inactive (skipped) so the contract's "null both or non-null both" always holds.
    void prepareOutputs(EngineOutputs& out) {
        pinBlock();                           // no-op when gather() already pinned this block
        out.busL = busL_; out.busR = busR_;   // internal bus — always required, discarded
        auto stage = [&](OutPort L, OutPort R, float*& oL, float*& oR) {
            const bool active = blockMap_->out[L].kind != DstKind::None
                             && blockMap_->out[R].kind != DstKind::None;
            oL = active ? outScratch_[L] : nullptr;
            oR = active ? outScratch_[R] : nullptr;
        };
        stage(OUT_MASTER_L,   OUT_MASTER_R,   out.masterOutL, out.masterOutR);
        stage(OUT_BOOTH_L,    OUT_BOOTH_R,    out.boothOutL,  out.boothOutR);
        stage(OUT_FXA_SEND_L, OUT_FXA_SEND_R, out.fxASendL,   out.fxASendR);
        stage(OUT_FXB_SEND_L, OUT_FXB_SEND_R, out.fxBSendL,   out.fxBSendR);
    }

    // Route the filled scratch to the device / loopback buses. `devOut[c]` addresses >= F floats for
    // device output channel c, c valid in [0, nDevOut). Every device output channel is zeroed first,
    // so any channel the map does not drive is cleanly silent (never stale). Device dests SUM (so two
    // engine ports may share a physical channel); loopback captures OVERWRITE (one driver per bus ch).
    // Loopback writes go into the continuous ring at the current write head; after routing, the head
    // advances by F (once per sub-block) so the matching gather() reads them kMaxBlock samples later.
    void scatter(const EngineOutputs& out, float* const* devOut, int nDevOut, unsigned F) {
        pinBlock();                                     // no-op when gather() already pinned this block
        for (int c = 0; c < nDevOut; ++c)
            for (unsigned n = 0; n < F; ++n) devOut[c][n] = 0.f;

        auto route = [&](OutPort p, const float* scratch) {
            if (!scratch) return;                       // stage skipped (null pair)
            const OutRoute& r = blockMap_->out[p];
            if (r.kind == DstKind::Device) {
                if (r.deviceCh < nDevOut)
                    for (unsigned n = 0; n < F; ++n) devOut[r.deviceCh][n] += scratch[n];
            } else if (r.kind == DstKind::Loopback && r.loop != LOOP_NONE) {
                const int ch = (p & 1);                 // even port = L (0), odd = R (1)
                float* ring = loopRing_[r.loop][ch];
                for (unsigned n = 0; n < F; ++n) ring[(loopPos_ + n) % kLoopRingLen] = scratch[n];
            }
        };
        route(OUT_MASTER_L,   out.masterOutL); route(OUT_MASTER_R,   out.masterOutR);
        route(OUT_BOOTH_L,    out.boothOutL);  route(OUT_BOOTH_R,    out.boothOutR);
        route(OUT_FXA_SEND_L, out.fxASendL);   route(OUT_FXA_SEND_R, out.fxASendR);
        route(OUT_FXB_SEND_L, out.fxBSendL);   route(OUT_FXB_SEND_R, out.fxBSendR);

        // Advance the continuous ring write head once per sub-block (F <= kMaxBlock; the ring is
        // 2*kMaxBlock so the read window [head-kMaxBlock, head) and write window [head, head+F)
        // never overlap). The read side (gather) is always kMaxBlock samples behind this head.
        loopPos_ = (loopPos_ + F) % kLoopRingLen;

        // End of the block: release the pin so the next block re-reads the generation and therefore
        // observes any re-patch that landed while this one was running.
        pinned_ = false;
    }

    // Zero the loopback ring + reset the write head (call from prepareToPlay so the first block's FX
    // return is silent, not stale from a previous run / device switch — and, once 7.6 wires live
    // re-patch, on every re-patch so a bus that stops being driven does not replay frozen samples).
    void resetLoopback() {
        loopPos_ = 0;
        for (int b = 0; b < 3; ++b)
            for (int c = 0; c < 2; ++c)
                for (unsigned n = 0; n < kLoopRingLen; ++n) loopRing_[b][c][n] = 0.f;
    }

private:
    // Pin the active map for the current block, and notice a re-patch.
    //
    // Called by whichever of gather()/prepareOutputs()/scatter() runs first in a block; the later two
    // are no-ops because `pinned_` is already set. `pinned_` is cleared by scatter(), which is the end
    // of a block, so the NEXT block re-reads the generation. Audio-thread-only state: `blockMap_`,
    // `seenGen_` and `pinned_` are never touched by setMap().
    //
    // On a generation change the loopback ring is reset, which the deferred 7.3 note asked for: a bus
    // that stops being driven must not keep replaying the last block written into its ring. That reset
    // is a bounded memset of a fixed member array (no alloc, no lock, no syscall) and it happens only
    // on the one block where a swap is observed, so AD-2 holds.
    void pinBlock() noexcept {
        if (pinned_) return;
        const uint32_t g = gen_.load(std::memory_order_acquire);
        blockMap_ = &maps_[g & 1u];
        if (g != seenGen_) {
            seenGen_ = g;
            resetLoopback();
        }
        pinned_ = true;
    }

    static constexpr unsigned kLoopRingLen = 2 * kMaxBlock;  // one block of delay + one block in flight

    // Double-buffered map + generation. Slot = gen_ & 1. Written by the control thread in setMap(),
    // read by the audio thread through pinBlock().
    ChannelMap maps_[2] = { ChannelMap::belaDefault(), ChannelMap::belaDefault() };
    std::atomic<uint32_t> gen_{0};
    std::mutex writerMx_;   // serializes setMap()'s two writers; never taken on the audio render thread
    bool sysActive_[2] { false, false };

    // Audio-thread-only.
    const ChannelMap* blockMap_ = &maps_[0];
    uint32_t seenGen_ = 0;
    bool     pinned_  = false;
    float silence_[kMaxBlock] {};
    float busL_[kMaxBlock] {}, busR_[kMaxBlock] {};
    float outScratch_[kNumOutPorts][kMaxBlock] {};
    float loopIn_[kNumInPorts][kMaxBlock] {};   // contiguous delayed-read scratch, one per input port
    // loopRing_[bus][ch][frame]: sample-continuous 1-block delay line. bus indexed by LoopBus
    // (LOOP_A=1, LOOP_B=2; index 0 = LOOP_NONE, unused). loopPos_ is the free-running write head.
    float loopRing_[3][2][kLoopRingLen] {};
    unsigned loopPos_ = 0;

    // System-audio capture ring (Story 7.8): cross-thread SPSC, so pow2 length + index masking (both
    // ends branch-free). 4096 frames ≈ 93 ms @ 44.1k of capture-jitter headroom. Indices free-running;
    // position = index & (kSysRingLen-1). sysActive_ gates the per-block drain in gather().
    static constexpr unsigned kSysRingLen = 4096;      // MUST be a power of two (masked, not modulo)
    float sysRingL_[kSysRingLen] {}, sysRingR_[kSysRingLen] {};
    std::atomic<unsigned> sysWrite_{0}, sysRead_{0};
    float sysIn_[2][kMaxBlock] {};                      // per-block drained scratch (L=0, R=1)
};

} // namespace nxhost
