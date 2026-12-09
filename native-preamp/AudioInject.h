// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// AudioInject: plays a WAV from /dev/shm INTO the inputs, looped, added to what the ADC reads, so the input
// stage (noise gates, strips, larsen killer) can be soaked and listened to on the device with nothing plugged
// in. The counterpart of AudioCapture.h, same rules: tmpfs only, request by file, non-RT thread, RT side lock-free.
//
// Request: write one line into /dev/shm/engine-inject-request:
//   "<path> <mask> <gain dB>"   path under /dev/shm/, mono 32-bit float WAV at the engine rate (<= ~23 s);
//                               mask bits: 1 = A (both sides), 2 = B, 4 = C, 8 = D
//   "off"                       stop
// The thread picks it up within 200 ms and deletes it. Off by default, and it never starts on its own.
//
// RT side: add() costs one acquire load when idle. Playing, it adds the looped sample to the masked inputs.
// The loader only rewrites the buffer after stopping playback and waiting far longer than one block.
// Include from render.cpp only. The desktop host never sees this file.
#pragma once
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <pthread.h>
#include <unistd.h>

namespace nxinject {

class AudioInject {
public:
    static constexpr unsigned kMaxFrames = 1u << 20;   // ~23.8 s at 44.1 kHz, 4 MB, locked by mlockall()
    static constexpr const char* kRequest = "/dev/shm/engine-inject-request";

    ~AudioInject() { stop(); }

    bool start(unsigned sampleRate) {
        if (running_.exchange(true)) return false;
        sampleRate_ = sampleRate;
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setstacksize(&attr, 128 * 1024);
        const int rc = pthread_create(&thread_, &attr, &AudioInject::entry, this);
        pthread_attr_destroy(&attr);
        if (rc != 0) { running_.store(false); std::fprintf(stderr, "[AudioInject] thread not started (%d)\n", rc); return false; }
        joinable_ = true;
        return true;
    }

    void stop() {
        running_.store(false);
        if (joinable_) { pthread_join(thread_, nullptr); joinable_ = false; }
    }

    // Audio thread only. Order of `in`: aL, aR, bL, bR, c, d.
    void add(float* const in[6], unsigned n) {
        if (!playing_.load(std::memory_order_acquire)) return;
        const unsigned mask = mask_, len = len_;
        const float g = gain_;
        unsigned p = pos_.load(std::memory_order_relaxed);
        for (unsigned i = 0; i < n; ++i) {
            const float s = g * buf_[p];
            if (mask & 1) { in[0][i] += s; in[1][i] += s; }
            if (mask & 2) { in[2][i] += s; in[3][i] += s; }
            if (mask & 4) in[4][i] += s;
            if (mask & 8) in[5][i] += s;
            if (++p >= len) p = 0;
        }
        pos_.store(p, std::memory_order_relaxed);
    }

private:
    static void* entry(void* self) { static_cast<AudioInject*>(self)->run(); return nullptr; }

    void run() {
        while (running_.load()) {
            usleep(200 * 1000);
            char line[256] = {0};
            FILE* q = std::fopen(kRequest, "r");
            if (!q) continue;
            const bool got = std::fgets(line, sizeof line, q) != nullptr;
            std::fclose(q);
            ::unlink(kRequest);
            if (got) handle(line);
        }
        playing_.store(false, std::memory_order_release);
    }

    void handle(const char* line) {
        playing_.store(false, std::memory_order_release);
        usleep(20 * 1000);   // >> one block: the audio thread is out of add() before the buffer changes
        char path[200] = {0};
        unsigned mask = 0;
        float db = 0.f;
        if (std::strncmp(line, "off", 3) == 0) { std::fprintf(stderr, "[AudioInject] off\n"); return; }
        if (std::sscanf(line, "%199s %u %f", path, &mask, &db) != 3 || (mask & 15u) == 0) {
            std::fprintf(stderr, "[AudioInject] bad request: %s\n", line); return;
        }
        // Trust boundary: only tmpfs files, no way out of /dev/shm.
        if (std::strncmp(path, "/dev/shm/", 9) != 0 || std::strstr(path, "..")) {
            std::fprintf(stderr, "[AudioInject] refused path %s (must be under /dev/shm/)\n", path); return;
        }
        const unsigned len = load(path);
        if (len == 0) return;
        mask_ = mask & 15u; len_ = len; gain_ = std::pow(10.f, db / 20.f);
        pos_.store(0, std::memory_order_relaxed);
        playing_.store(true, std::memory_order_release);
        std::fprintf(stderr, "[AudioInject] playing %s, %u frames looped, mask %u, %+.1f dB\n", path, len, mask_, db);
    }

    // Mono IEEE-float WAV only (what the soak tools write). Returns frames loaded, 0 on any mismatch.
    unsigned load(const char* path) {
        FILE* f = std::fopen(path, "rb");
        if (!f) { std::fprintf(stderr, "[AudioInject] cannot open %s\n", path); return 0; }
        char id[4]; uint32_t sz = 0;
        if (std::fread(id, 1, 4, f) != 4 || std::memcmp(id, "RIFF", 4) || std::fread(&sz, 4, 1, f) != 1
            || std::fread(id, 1, 4, f) != 4 || std::memcmp(id, "WAVE", 4)) { std::fclose(f); return fail(path, "not a WAV"); }
        uint16_t fmt = 0, ch = 0, bits = 0; uint32_t rate = 0;
        while (std::fread(id, 1, 4, f) == 4 && std::fread(&sz, 4, 1, f) == 1) {
            if (!std::memcmp(id, "fmt ", 4)) {
                uint8_t b[16] = {0};
                if (sz < 16 || std::fread(b, 1, 16, f) != 16) break;
                std::memcpy(&fmt, b, 2); std::memcpy(&ch, b + 2, 2); std::memcpy(&rate, b + 4, 4); std::memcpy(&bits, b + 14, 2);
                std::fseek(f, (long) (sz - 16 + (sz & 1)), SEEK_CUR);
            } else if (!std::memcmp(id, "data", 4)) {
                if (fmt != 3 || ch != 1 || bits != 32) { std::fclose(f); return fail(path, "need mono 32-bit float"); }
                if (rate != sampleRate_) std::fprintf(stderr, "[AudioInject] %s is %u Hz, engine %u Hz: plays off-pitch\n", path, rate, sampleRate_);
                unsigned n = sz / 4;
                if (n > kMaxFrames) n = kMaxFrames;
                n = (unsigned) std::fread(buf_, 4, n, f);
                std::fclose(f);
                return n ? n : fail(path, "empty data");
            } else {
                std::fseek(f, (long) (sz + (sz & 1)), SEEK_CUR);
            }
        }
        std::fclose(f);
        return fail(path, "no data chunk");
    }

    static unsigned fail(const char* path, const char* why) {
        std::fprintf(stderr, "[AudioInject] %s: %s\n", path, why);
        return 0;
    }

    static inline float buf_[kMaxFrames];
    std::atomic<bool> playing_{false}, running_{false};
    std::atomic<unsigned> pos_{0};
    unsigned mask_ = 0, len_ = 1, sampleRate_ = 44100;
    float gain_ = 0.f;
    pthread_t thread_{};
    bool joinable_ = false;
};

} // namespace nxinject
