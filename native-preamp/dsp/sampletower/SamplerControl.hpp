// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
#include "Sampler.hpp"
#include "SampleBuffer.hpp"
#include "SampleConfig.hpp"
#include "AudioFile.hpp"
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>
#include <fstream>
#include "json.hpp"

namespace st {

// Lock-free bridge between the non-RT control thread (producer) and the RT audio
// thread (consumer). The producer decodes audio and diffs the config; the RT
// consumer applies pointer swaps, note triggers, and per-slot locks. Retired
// buffers are returned to the producer for deletion (never freed on the RT path).
class SamplerControl {
public:
    static constexpr int kNumSlots = Sampler::kNumSlots; // 11
    static constexpr int kBaseNote = Sampler::kBaseNote; // 60

    // ── Startup (non-RT, before the RT loop runs) ────────────────────────────
    void loadInitial(Sampler& s, const std::string& cfgPath) {
        const auto cfg = loadSampleConfig(cfgPath);
        uint16_t mask = 0;
        for (int i = 0; i < kNumSlots; ++i) {
            const bool has = i < (int) cfg.size();
            const std::string path = has ? cfg[i].path : std::string();
            const bool loop = has ? cfg[i].loop : false;
            if (!path.empty()) {
                DecodedAudio d = decodeAudioFile(path);
                if (decodeUsable(d)) {
                    SampleBuffer* old = s.swapSlotBuffer(i, makeBuffer(std::move(d)));
                    delete old; // null at startup
                    s.setLoopingForSlot(i, loop);
                } else {
                    mask |= (uint16_t) (1u << i);
                    std::fprintf(stderr,
                        "[SamplerControl] decode failed slot %d: %s\n", i, path.c_str());
                }
            }
            loadedPaths_[i] = path;
            loadedLoop_[i]  = loop;
        }
        decodeFailedMask_.store(mask, std::memory_order_relaxed);
    }

    // ── Producer: notes (non-RT) ─────────────────────────────────────────────
    void pushNoteOn(int note)  noexcept { enqueue(Cmd{Cmd::NoteOn,  note, nullptr, false}); }
    void pushNoteOff(int note) noexcept { enqueue(Cmd{Cmd::NoteOff, note, nullptr, false}); }

    // ── Producer: reconcile config (non-RT) ──────────────────────────────────
    void reloadFromConfig(const std::string& cfgPath) {
        reclaim(); // free buffers retired by the RT thread since last call
        const auto cfg = loadSampleConfig(cfgPath);
        // Safety: a file that fails to parse (or has no "samples" key) is treated
        // as transient corruption — do nothing (never mass-eject). An explicitly
        // empty "samples":[] array parses fine and is a legitimate full eject.
        if (cfg.empty() && !configHasSamplesKey(cfgPath)) return;
        uint16_t mask = decodeFailedMask_.load(std::memory_order_relaxed);
        for (int i = 0; i < kNumSlots; ++i) {
            const bool has = i < (int) cfg.size();
            const std::string path = has ? cfg[i].path : std::string();
            const bool loop = has ? cfg[i].loop : false;
            if (path != loadedPaths_[i]) {
                enqueue(Cmd{Cmd::Lock, kBaseNote + i, nullptr, false});
                SampleBuffer* b = nullptr;
                bool failed = false;
                if (!path.empty()) {
                    DecodedAudio d = decodeAudioFile(path);
                    if (decodeUsable(d)) b = makeBuffer(std::move(d));
                    else {
                        failed = true;
                        std::fprintf(stderr,
                            "[SamplerControl] decode failed slot %d: %s\n", i, path.c_str());
                    }
                }
                // Update the slot's failure bit: a successful (or now-empty) slot
                // clears it, a non-empty path that failed to decode sets it.
                if (failed) mask |=  (uint16_t) (1u << i);
                else        mask &= (uint16_t) ~(1u << i);
                enqueue(Cmd{Cmd::ApplyReload, kBaseNote + i, b, loop});
            } else if (loop != loadedLoop_[i]) {
                enqueue(Cmd{Cmd::SetLoop, kBaseNote + i, nullptr, loop});
            }
            loadedPaths_[i] = path;
            loadedLoop_[i]  = loop;
        }
        decodeFailedMask_.store(mask, std::memory_order_relaxed);
    }

    // Snapshot of slots whose configured (non-empty) path failed to decode:
    // bit i set => slot i is configured but could not be loaded (corrupt,
    // missing, or too large for the device's locked RAM). Read from any thread.
    uint16_t decodeFailedMask() const noexcept {
        return decodeFailedMask_.load(std::memory_order_relaxed);
    }

    // ── Consumer: apply commands (RT) ────────────────────────────────────────
    void drain(Sampler& s) noexcept {
        unsigned tail = tail_.load(std::memory_order_relaxed);
        while (tail != head_.load(std::memory_order_acquire)) {
            applyCmd(s, buf_[tail]);
            tail = (tail + 1u) & (kCap - 1u);
        }
        tail_.store(tail, std::memory_order_release);
    }

private:
    struct Cmd {
        enum Type : uint8_t { NoteOn, NoteOff, Lock, ApplyReload, SetLoop } type;
        int           note;  // notes: MIDI note; slot cmds: kBaseNote + slot
        SampleBuffer* buf;   // ApplyReload only (null = empty / decode failure)
        bool          loop;  // ApplyReload / SetLoop
    };

    void applyCmd(Sampler& s, const Cmd& c) noexcept {
        const int slot = c.note - kBaseNote;
        switch (c.type) {
            case Cmd::NoteOn:
                if (slot >= 0 && slot < kNumSlots && reloading_[slot]) return; // gated
                s.noteOn(c.note); // kKillNote (slot −1) passes through to killAll()
                break;
            case Cmd::NoteOff:
                s.noteOff(c.note);
                break;
            case Cmd::Lock:
                if (slot >= 0 && slot < kNumSlots) {
                    reloading_[slot] = true;
                    s.voice(slot).stopImmediately();
                }
                break;
            case Cmd::ApplyReload:
                if (slot >= 0 && slot < kNumSlots) {
                    pushReclaim(s.swapSlotBuffer(slot, c.buf));
                    s.setLoopingForSlot(slot, c.loop);
                    reloading_[slot] = false;
                } else {
                    pushReclaim(c.buf); // out of range: reclaim the orphan
                }
                break;
            case Cmd::SetLoop:
                if (slot >= 0 && slot < kNumSlots) s.setLoopingForSlot(slot, c.loop);
                break;
        }
    }

    // Command ring: producer (socket) -> consumer (RT).
    static const unsigned kCap = 64; // power of two
    Cmd buf_[kCap];
    std::atomic<unsigned> head_{0}, tail_{0};
    void enqueue(const Cmd& c) noexcept {
        const unsigned h = head_.load(std::memory_order_relaxed);
        const unsigned n = (h + 1u) & (kCap - 1u);
        if (n == tail_.load(std::memory_order_acquire)) {        // full (never in practice)
            std::fprintf(stderr, "[SamplerControl] cmd queue full, dropping\n");
            if (c.buf) delete c.buf;                              // avoid leak on drop
            return;
        }
        buf_[h] = c;
        head_.store(n, std::memory_order_release);
    }

    // Reclaim ring: producer (RT) -> consumer (socket).
    static const unsigned kRCap = 64; // power of two
    SampleBuffer* rbuf_[kRCap];
    std::atomic<unsigned> rhead_{0}, rtail_{0};
    void pushReclaim(SampleBuffer* b) noexcept {
        if (!b) return;
        const unsigned h = rhead_.load(std::memory_order_relaxed);
        const unsigned n = (h + 1u) & (kRCap - 1u);
        if (n == rtail_.load(std::memory_order_acquire)) return;  // full: leak (never frees on RT)
        rbuf_[h] = b;
        rhead_.store(n, std::memory_order_release);
    }
    void reclaim() noexcept {
        unsigned t = rtail_.load(std::memory_order_relaxed);
        while (t != rhead_.load(std::memory_order_acquire)) {
            delete rbuf_[t];
            t = (t + 1u) & (kRCap - 1u);
        }
        rtail_.store(t, std::memory_order_release);
    }

    // A decode is usable only if it succeeded AND yielded at least one frame.
    // A zero-length decode (empty file) would never play, so it counts as a
    // failure for the webapp's slot status.
    static bool decodeUsable(const DecodedAudio& d) noexcept {
        return d.ok && !d.channels.empty() && !d.channels[0].empty();
    }

    static SampleBuffer* makeBuffer(DecodedAudio&& d) {
        const double len = d.channels.empty() ? 0.0 : (double) d.channels[0].size();
        return new SampleBuffer(std::move(d.channels), len, d.sampleRate);
    }
    // Returns true if the file parses as valid JSON with a "samples" array key.
    // Used to distinguish a legitimate empty config from a corrupt/missing file.
    static bool configHasSamplesKey(const std::string& path) noexcept {
        std::ifstream in(path, std::ios::binary);
        if (!in.good()) return false;
        nlohmann::json j = nlohmann::json::parse(in, nullptr, /*allow_exceptions=*/false);
        return !j.is_discarded() && j.contains("samples") && j["samples"].is_array();
    }

    bool        reloading_[kNumSlots]  = {false}; // RT-owned
    std::string loadedPaths_[kNumSlots];          // producer-owned
    bool        loadedLoop_[kNumSlots] = {false}; // producer-owned
    // Producer-written (loadInitial / reloadFromConfig), read by the control
    // socket thread to answer the 0xFFFA status query. Atomic for clean
    // cross-thread visibility; no RT thread touches it.
    std::atomic<uint16_t> decodeFailedMask_{0};
};

} // namespace st
