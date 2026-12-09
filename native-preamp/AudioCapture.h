// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// AudioCapture: records what leaves the box (master out, post-limiter) to a WAV in /dev/shm, on request,
// so a sound that really ran in the engine on the device can be listened to without plugging anything in.
//
// Request: write the number of seconds into /dev/shm/engine-capture-request (e.g. `echo 20 > ...`). The
// non-RT thread picks it up within 200 ms, deletes it, records, and leaves
// /dev/shm/engine-capture-<unix time>.wav (32-bit float, stereo, engine rate) once complete: it is written
// as .part and renamed at the end, so a file with the final name is always whole. tmpfs only, never the SD
// (CLAUDE.md: an SD write stalls the memory bus under the audio thread).
//
// RT side: push() costs one relaxed load when idle; armed, it copies the block into a static SPSC ring
// (no lock, no allocation, no syscall). If the writer falls more than the ring behind, frames are dropped
// and counted, never waited for. The ring is static so mlockall() in setup() makes it resident.
//
// Thread: a plain pthread with a small stack (see SurfaceLink.h for why), no affinity: it inherits core 0.
// Include from render.cpp only. The desktop host never sees this file.
#pragma once
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <pthread.h>
#include <unistd.h>

namespace nxcapture {

class AudioCapture {
public:
    static constexpr unsigned kRingFrames = 1u << 17;   // ~3 s at 44.1 kHz: far more than the writer's 50 ms poll
    static constexpr const char* kRequest = "/dev/shm/engine-capture-request";

    ~AudioCapture() { stop(); }

    bool start(unsigned sampleRate) {
        if (running_.exchange(true)) return false;
        sampleRate_ = sampleRate;
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setstacksize(&attr, 128 * 1024);
        const int rc = pthread_create(&thread_, &attr, &AudioCapture::entry, this);
        pthread_attr_destroy(&attr);
        if (rc != 0) { running_.store(false); std::fprintf(stderr, "[AudioCapture] thread not started (%d)\n", rc); return false; }
        joinable_ = true;
        return true;
    }

    void stop() {
        running_.store(false);
        if (joinable_) { pthread_join(thread_, nullptr); joinable_ = false; }
    }

    // Audio thread only.
    void push(const float* l, const float* r, unsigned n) {
        if (!armed_.load(std::memory_order_acquire)) return;
        uint64_t w = write_.load(std::memory_order_relaxed);
        const uint64_t rd = read_.load(std::memory_order_acquire);
        for (unsigned i = 0; i < n; ++i) {
            if (w - rd >= kRingFrames) { dropped_.fetch_add(n - i, std::memory_order_relaxed); break; }
            float* f = ring_ + 2 * (w & (kRingFrames - 1));
            f[0] = l[i]; f[1] = r[i]; ++w;
        }
        write_.store(w, std::memory_order_release);
    }

private:
    static void* entry(void* self) { static_cast<AudioCapture*>(self)->run(); return nullptr; }

    void run() {
        while (running_.load()) {
            usleep(200 * 1000);
            unsigned secs = 0;
            if (FILE* q = std::fopen(kRequest, "r")) {
                if (std::fscanf(q, "%u", &secs) != 1) secs = 0;
                std::fclose(q);
                ::unlink(kRequest);
            }
            if (secs > 0) record(secs > 600 ? 600 : secs);
        }
    }

    void record(unsigned secs) {
        char part[96], done[96];
        const long stamp = (long) std::time(nullptr);
        std::snprintf(done, sizeof done, "/dev/shm/engine-capture-%ld.wav", stamp);
        std::snprintf(part, sizeof part, "%s.part", done);
        FILE* f = std::fopen(part, "wb");
        if (!f) { std::fprintf(stderr, "[AudioCapture] cannot open %s\n", part); return; }
        writeHeader(f, 0);
        const uint64_t want = (uint64_t) secs * sampleRate_;
        uint64_t got = 0;
        dropped_.store(0);
        read_.store(write_.load(std::memory_order_acquire), std::memory_order_release);
        armed_.store(true, std::memory_order_release);
        std::fprintf(stderr, "[AudioCapture] recording %u s -> %s\n", secs, done);
        while (got < want && running_.load()) {
            usleep(50 * 1000);
            uint64_t rd = read_.load(std::memory_order_relaxed);
            const uint64_t w = write_.load(std::memory_order_acquire);
            while (rd < w && got < want) {
                const unsigned at = (unsigned) (rd & (kRingFrames - 1));
                uint64_t run = w - rd;
                if (run > kRingFrames - at) run = kRingFrames - at;
                if (run > want - got) run = want - got;
                std::fwrite(ring_ + 2 * at, sizeof(float) * 2, (size_t) run, f);
                rd += run; got += run;
            }
            read_.store(rd, std::memory_order_release);
        }
        armed_.store(false, std::memory_order_release);
        writeHeader(f, (uint32_t) (got * 2 * sizeof(float)));
        std::fclose(f);
        std::rename(part, done);
        std::fprintf(stderr, "[AudioCapture] done: %s, %llu frames, %llu dropped\n", done,
                     (unsigned long long) got, (unsigned long long) dropped_.load());
    }

    void writeHeader(FILE* f, uint32_t dataBytes) {
        auto u32 = [&](uint32_t v) { std::fwrite(&v, 4, 1, f); };
        auto u16 = [&](uint16_t v) { std::fwrite(&v, 2, 1, f); };
        std::fseek(f, 0, SEEK_SET);
        std::fwrite("RIFF", 1, 4, f); u32(36 + dataBytes); std::fwrite("WAVEfmt ", 1, 8, f);
        u32(16); u16(3 /* IEEE float */); u16(2); u32(sampleRate_); u32(sampleRate_ * 8); u16(8); u16(32);
        std::fwrite("data", 1, 4, f); u32(dataBytes);
        std::fseek(f, 0, SEEK_END);
    }

    static inline float ring_[2 * kRingFrames];   // 1 MB, static: locked resident by mlockall()
    std::atomic<uint64_t> write_{0}, read_{0}, dropped_{0};
    std::atomic<bool> armed_{false}, running_{false};
    unsigned sampleRate_ = 44100;
    pthread_t thread_{};
    bool joinable_ = false;
};

} // namespace nxcapture
