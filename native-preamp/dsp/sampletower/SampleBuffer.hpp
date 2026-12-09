// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
#include <vector>
#include <atomic>
#include <utility>

namespace st {

// Immutable, heap-allocated decoded sample. Allocated only on the non-RT thread;
// never mutated after construction. The RT thread holds a pointer and only reads.
// live() tracks outstanding instances so tests can assert no leaks.
struct SampleBuffer {
    std::vector<std::vector<float>> channels; // exactly 2 channels
    double lengthFrames   = 0.0;
    double fileSampleRate = 48000.0;

    SampleBuffer(std::vector<std::vector<float>> ch, double len, double sr)
        : channels(std::move(ch)), lengthFrames(len),
          fileSampleRate(sr > 0.0 ? sr : 48000.0) { ++live(); }
    ~SampleBuffer() { --live(); }

    SampleBuffer(const SampleBuffer&)            = delete;
    SampleBuffer& operator=(const SampleBuffer&) = delete;

    static std::atomic<int>& live() { static std::atomic<int> c{0}; return c; }
};

} // namespace st
