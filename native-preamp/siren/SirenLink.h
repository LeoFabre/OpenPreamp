// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// native-preamp/siren/SirenLink.h -- the siren on its own core.
//
// WHY: the siren is a circuit solved at every sample. On the A53 it needs 134-397 us per 16-frame block
// on average, with p99 up to 530 us, and the whole engine has 363 us. It cannot share the audio core. On
// its own core only its AVERAGE has to stay under real time, this ring absorbs the bursts, and if it
// ever falls behind, only the siren crackles: the master and the inputs stay clean.
//
// WHAT CROSSES: audio one way, in a compile-time ring (no allocation, 2 KB, stays inside the cluster's
// caches); the controls the other way, packed in one 64-bit atomic, so there is nothing to tear and no
// lock; the LED level in one atomic float. The audio thread only ever does relaxed/acquire loads,
// release stores and copies: no syscall, no wait. A slow worker costs it nothing.
//
// LATENCY: the worker keeps the ring full, so a control takes up to kCapacity frames to be heard
// (8.7 ms at 44.1 kHz). Sends and dry path are delayed alike, they read the same samples.
//
// This header has no platform API. The thread lives in SirenWorkerImpl.inl.
#include <atomic>
#include <cstdint>
#include <cstring>

namespace nxsiren {

// The controls the engine still has. Same field names as siren::SirenEngine::Params, so InputCore's
// setParam() reads the same in both builds.
struct SirenControl {
    bool  trigBtn = false, sirenBtn = false, toneBtn = false, power = false;
    int   tone = 1, mode = 0, speed = 1;
    float volume = 1.0f;
};

class SirenLink {
public:
    // What the worker keeps ahead, so the latency, and how late it may run: 384 - 64 = 320 frames, 7.25 ms.
    // The worst cold start measured on the A53 runs 5.2 ms late (Mode 4, Speed 2, the LFO's switching burst).
    static constexpr uint32_t kCapacity = 384;   // frames
    static constexpr uint32_t kStorage  = 512;   // frames, power of two, for the index mask
    static constexpr uint32_t kMask     = kStorage - 1;

    // ---- audio thread ------------------------------------------------------------------------
    // Fills `out` with exactly `frames` samples. Whatever the worker has not produced yet is zero,
    // and counted: an underrun here is the siren crackling, not the engine.
    void read(float* out, uint32_t frames)
    {
        const uint32_t tail = tail_.load(std::memory_order_relaxed);
        const uint32_t avail = head_.load(std::memory_order_acquire) - tail;
        const uint32_t n = avail < frames ? avail : frames;
        for (uint32_t i = 0; i < n; ++i) out[i] = ring_[(tail + i) & kMask];
        for (uint32_t i = n; i < frames; ++i) out[i] = 0.f;
        tail_.store(tail + n, std::memory_order_release);
        if (n < frames) underruns_.fetch_add(1, std::memory_order_relaxed);
    }
    void setControl(const SirenControl& c) { control_.store(pack(c), std::memory_order_relaxed); }
    float    led()       const { return led_.load(std::memory_order_relaxed); }
    uint32_t underruns() const { return underruns_.load(std::memory_order_relaxed); }

    // ---- worker thread -----------------------------------------------------------------------
    uint32_t freeFrames() const
    {
        return kCapacity - (head_.load(std::memory_order_relaxed) - tail_.load(std::memory_order_acquire));
    }
    // The caller checked freeFrames() first; the index is published once, per block.
    void write(const float* in, uint32_t frames)
    {
        const uint32_t head = head_.load(std::memory_order_relaxed);
        for (uint32_t i = 0; i < frames; ++i) ring_[(head + i) & kMask] = in[i];
        head_.store(head + frames, std::memory_order_release);
    }
    SirenControl control() const { return unpack(control_.load(std::memory_order_relaxed)); }
    void setLed(float v) { led_.store(v, std::memory_order_relaxed); }

    static uint64_t pack(const SirenControl& c)
    {
        uint32_t vol; std::memcpy(&vol, &c.volume, sizeof vol);
        const uint32_t bits = (c.trigBtn ? 1u : 0u) | (c.sirenBtn ? 2u : 0u) | (c.toneBtn ? 4u : 0u)
                            | (c.power ? 8u : 0u) | ((uint32_t) (c.tone & 3) << 4)
                            | ((uint32_t) (c.mode & 3) << 6) | ((uint32_t) (c.speed & 3) << 8);
        return ((uint64_t) bits << 32) | vol;
    }
    static SirenControl unpack(uint64_t v)
    {
        SirenControl c; const uint32_t bits = (uint32_t) (v >> 32), vol = (uint32_t) v;
        c.trigBtn = bits & 1u; c.sirenBtn = bits & 2u; c.toneBtn = bits & 4u; c.power = bits & 8u;
        c.tone = (bits >> 4) & 3; c.mode = (bits >> 6) & 3; c.speed = (bits >> 8) & 3;
        std::memcpy(&c.volume, &vol, sizeof vol);
        return c;
    }

private:
    static_assert((kStorage & kMask) == 0 && kCapacity <= kStorage, "kStorage must be a power of two");
    // One cache line per writer: each core keeps its own index, and one 16-frame block is one line of
    // the ring, so the traffic between cores stays at a few lines per block.
    alignas(64) std::atomic<uint32_t> head_{0};
    alignas(64) std::atomic<uint32_t> tail_{0};
    alignas(64) std::atomic<uint64_t> control_{pack(SirenControl{})};
    std::atomic<float>    led_{0.f};
    std::atomic<uint32_t> underruns_{0};
    alignas(64) float ring_[kStorage] = {};
};

// Implemented in SirenWorkerImpl.inl. Start before audio goes live, stop after it has stopped.
bool startWorker(SirenLink& link, double sampleRate);
void stopWorker();

} // namespace nxsiren
