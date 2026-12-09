// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// SurfaceLink: the Bela side of the control surface (AD-11). A non-RT thread that is the I2C master:
// every ~10 ms it reads a StatusFrame from the Pico and writes it a MeterFrame.
//
// Threading: this thread is the SINGLE producer of InputCore's surface queue. It reads parameters
// through relaxed atomics and the meter shm through its read-only mapping. It never touches the audio
// thread's state, and I2C never runs on the audio thread. No affinity, like ControlServer: it inherits
// the non-isolated core 0, where a blocking ioctl costs the audio nothing.
//
// A plain pthread rather than std::thread, for its stack: setup() calls mlockall(MCL_FUTURE), so a
// default 8 MB stack would become 8 MB of resident memory on a 442 MB device.
//
// Absent hardware is a normal state: no bus, no Pico or a foreign device at the address give a quiet
// retry every 2 s and one log line per change of state, never an abort. Nothing is ever written to the
// bus before a valid StatusFrame has proved that a Pico speaking this protocol is at this address.
//
// Include from render.cpp only. The desktop host never sees this file.

#if !defined(__linux__)
#error "SurfaceLink.h is Linux only: the desktop host has no I2C surface and must not include it"
#endif

#include "surface/SurfaceIngest.h"
#include "surface/SurfaceProtocol.h"
#include "dsp/MeterShm.hpp"

#include <atomic>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

#include <fcntl.h>
#include <linux/i2c-dev.h>
#include <linux/i2c.h>
#include <pthread.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

namespace nxsurface {

// UNVERIFIED: the bus number of the Qwiic connector on the Gem Multi / PocketBeagle 2 could not be
// checked (device off when this was written). Check with `i2cdetect -l` and `i2cdetect -r -y N`, then
// fix this or set NEXUS_SURFACE_I2C. A wrong bus is harmless: nothing valid answers, nothing is written.
constexpr const char* kDefaultBusPath = "/dev/i2c-1";
constexpr const char* kBusEnvVar = "NEXUS_SURFACE_I2C";

constexpr uint32_t kExchangePeriodMs = 10;   // ~100 Hz. A slow bus just makes the real rate lower.
constexpr uint32_t kRetryPeriodMs    = 2000;
// A faceplate first seen within this long after the engine started is "there at boot": its positions are
// applied (SurfaceTakeover::setApplyAtBoot). Covers the Pico's own boot and a few bus retries.
constexpr uint32_t kBootApplyWindowMs = 30000;
constexpr uint32_t kMeterPollMs      = 2;    // see SurfaceMeterHold: catches one block in 5 or 6, so any
                                             // transient over ~2 ms; 500 wakeups/s is the price on core 0
constexpr uint32_t kIdlePollMs       = 50;   // offline: no meter sampling, no reason to wake up

// Ghost UI telemetry: positions after invert, 0..1, -1 = unknown or no pot behind this value. Purely
// additive slots: the first free one is 17 (13..16 are the four Larsen killers). 8 values per slot.
constexpr int kPotSlotFirst = 17;
constexpr int kPotSlotCount = 9;
static_assert(kPotSlotCount * (int)nxmeter::kSlotValues >= NXS_POT_COUNT, "telemetry slots too few");
static_assert(kPotSlotFirst + kPotSlotCount <= (int)nxmeter::kNumSlots, "telemetry slots out of range");

// false = disabled. A number is a bus, anything else a device path.
inline bool resolveBusPath(const char* env, char* out, size_t outLen) {
    if (env == nullptr || env[0] == '\0') { std::snprintf(out, outLen, "%s", kDefaultBusPath); return true; }
    if (strcasecmp(env, "off") == 0) return false;
    bool digits = true;
    for (const char* c = env; *c; ++c) digits = digits && std::isdigit((unsigned char)*c);
    if (digits) std::snprintf(out, outLen, "/dev/i2c-%s", env);
    else        std::snprintf(out, outLen, "%s", env);
    return true;
}

struct ISurfaceTransport {
    virtual ~ISurfaceTransport() = default;
    virtual bool open() = 0;
    virtual void close() = 0;
    virtual bool read(uint8_t* buf, size_t len) = 0;
    virtual bool write(const uint8_t* buf, size_t len) = 0;
};

class I2cTransport final : public ISurfaceTransport {
public:
    void setPath(const char* path) { std::snprintf(path_, sizeof path_, "%s", path); }
    const char* path() const { return path_; }
    ~I2cTransport() override { close(); }

    bool open() override {
        close();
        fd_ = ::open(path_, O_RDWR | O_CLOEXEC);
        if (fd_ < 0) return false;
        ::ioctl(fd_, I2C_TIMEOUT, 5);   // x 10 ms: a stuck bus blocks this thread for 50 ms at worst
        ::ioctl(fd_, I2C_RETRIES, 0);
        return true;
    }
    void close() override { if (fd_ >= 0) { ::close(fd_); fd_ = -1; } }
    bool read(uint8_t* buf, size_t len) override {
        i2c_msg msg{};
        msg.addr = NXS_I2C_ADDR; msg.flags = I2C_M_RD; msg.len = (uint16_t)len; msg.buf = buf;
        return transfer(msg);
    }
    bool write(const uint8_t* buf, size_t len) override {
        i2c_msg msg{};
        msg.addr = NXS_I2C_ADDR; msg.flags = 0; msg.len = (uint16_t)len; msg.buf = const_cast<uint8_t*>(buf);
        return transfer(msg);
    }

private:
    bool transfer(i2c_msg& msg) {
        i2c_rdwr_ioctl_data d{};
        d.msgs = &msg; d.nmsgs = 1;
        return fd_ >= 0 && ::ioctl(fd_, I2C_RDWR, &d) == 1;
    }
    int fd_ = -1;
    char path_[64] = {};
};

// Read-only view of the meter shm. Never creates the segment, never writes to it.
class MeterShmReader {
public:
    ~MeterShmReader() { close(); }
    bool isOpen() const { return base_ != nullptr; }

    bool open() {
        close();
        const char* env = std::getenv(nxmeter::kNameEnvVar);
        const char* name = (env && env[0]) ? env : nxmeter::kDefaultName;
        const int fd = ::shm_open(name, O_RDONLY, 0);
        if (fd < 0) return false;
        void* m = ::mmap(nullptr, nxmeter::kSegmentSize, PROT_READ, MAP_SHARED, fd, 0);
        ::close(fd);
        if (m == MAP_FAILED) return false;
        const auto* h = static_cast<const nxmeter::Header*>(m);
        if (h->magic != nxmeter::kMagic || h->version != nxmeter::kVersion || h->nslots != nxmeter::kNumSlots) {
            ::munmap(m, nxmeter::kSegmentSize);
            return false;
        }
        base_ = static_cast<const unsigned char*>(m);
        return true;
    }
    void close() { if (base_) { ::munmap(const_cast<unsigned char*>(base_), nxmeter::kSegmentSize); base_ = nullptr; } }

    bool sample(SurfaceMeterInput& in) const {
        if (!base_) return false;
        float v[nxmeter::kSlotValues];
        load(0, v);
        for (int b = 0; b < NXS_MOSES_BANDS; ++b) { in.mosesPeak[b] = v[b]; in.mosesGr[b] = v[4 + b]; }
        load(9, v);
        in.masterPeakL = v[0]; in.masterPeakR = v[1]; in.masterGr = v[2];
        load(10, v);
        in.boothPeak = v[0] > v[1] ? v[0] : v[1];
        in.boothGr = v[2];
        for (int s = 0; s < NXS_STATUS_LEDS; ++s) {
            load(1 + s, v);
            in.statusPeak[s] = v[0] > v[1] ? v[0] : v[1];
        }
        return true;
    }

private:
    void load(int slot, float* out) const {
        const auto* s = reinterpret_cast<const nxmeter::Slot*>(base_ + sizeof(nxmeter::Header)) + slot;
        if (nxmeter::detail::loadAcquire(&s->frame_counter) == 0) { // never written: reads as silence
            for (uint32_t i = 0; i < nxmeter::kSlotValues; ++i) out[i] = 0.f;
            return;
        }
        for (uint32_t i = 0; i < nxmeter::kSlotValues; ++i) {
            const uint32_t bits = __atomic_load_n(reinterpret_cast<const uint32_t*>(&s->values[i]), __ATOMIC_RELAXED);
            std::memcpy(&out[i], &bits, sizeof bits); // tearing across floats is fine for meters
        }
    }
    const unsigned char* base_ = nullptr;
};

// Publishes the pot positions on the additive slots, from this non-RT thread. Safe as is: a slot has a
// single writer by contract, claim()/publish() are atomics on its own cache line, and these slots
// belong to nobody else. Only a slot that changed is republished.
class PotTelemetry {
public:
    bool open() {
        bool ok = true;
        for (int s = 0; s < kPotSlotCount; ++s) ok = w_[s].open(kPotSlotFirst + s) && ok;
        return ok;
    }
    void publish(const float* positions) {
        for (int s = 0; s < kPotSlotCount; ++s) {
            float v[nxmeter::kSlotValues];
            bool changed = !published_[s];
            for (int k = 0; k < (int)nxmeter::kSlotValues; ++k) {
                const int i = s * (int)nxmeter::kSlotValues + k;
                v[k] = i < NXS_POT_COUNT ? positions[i] : -1.f;
                changed = changed || v[k] != last_[s][k];
            }
            if (!changed) continue;
            w_[s].publish(v, nxmeter::kSlotValues);
            std::memcpy(last_[s], v, sizeof v);
            published_[s] = true;
        }
    }
    void publishUnknown() {
        float pos[NXS_POT_COUNT];
        for (float& p : pos) p = -1.f;
        publish(pos);
    }
private:
    nxmeter::MeterShmWriter w_[kPotSlotCount];
    float last_[kPotSlotCount][nxmeter::kSlotValues] = {};
    bool  published_[kPotSlotCount] = {};
};

struct SurfaceHooks {
    void* ctx = nullptr;
    bool  (*push)(void* ctx, uint16_t id, float norm) = nullptr;
    float (*read)(void* ctx, uint16_t id) = nullptr;
};

// One exchange at a time and the supervision around it. No thread and no clock of its own: tests drive it.
class SurfaceLinkCore {
public:
    SurfaceLinkCore(ISurfaceTransport& t, SurfaceHooks hooks, PotTelemetry* telemetry)
        : t_(t), hooks_(hooks), telemetry_(telemetry) {}

    bool online() const { return online_; }
    // The Pico answers with another protocol version: pots ignored, MeterFrames still written so its
    // faceplate can show the mismatch.
    bool mismatch() const { return mismatch_; }
    void addMeterSample(const SurfaceMeterInput& in) { hold_.accumulate(in); }

    void tick(uint32_t nowMs) {
        if (!started_) { started_ = true; startMs_ = nowMs; }
        if (!busOpen_) {
            if (!due(nowMs, nextOpenMs_)) return;
            busOpen_ = t_.open();
            if (busOpen_ != busOk_ || !busLogged_) {
                std::fprintf(stderr, "[SurfaceLink] bus %s\n", busOpen_ ? "open" : "unavailable, retrying every 2 s");
                busOk_ = busOpen_; busLogged_ = true;
            }
            if (!busOpen_) { nextOpenMs_ = nowMs + kRetryPeriodMs; return; }
            nextExchangeMs_ = nowMs;
        }
        if (!due(nowMs, nextExchangeMs_)) return;

        uint8_t frame[NXS_STATUS_FRAME_LEN];
        const bool ioOk = t_.read(frame, sizeof frame);
        nxs_status s;
        if (ioOk && nxs_status_unpack(frame, &s)) {
            lastValidMs_ = nowMs;
            mismatch_ = false;
            if (!online_) {
                online_ = true;
                hold_.reset();
                havePrev_ = false; // the first frame after a (re)connection is the reference, never a gesture
                std::fprintf(stderr, "[SurfaceLink] Pico online\n");
            }
            stopRainbowOnGesture(s);
            // Faceplate found at engine start: its pots and kills set the sound (once). Plugged in later,
            // mid-show, it gets the no-jump takeover like any reconnection.
            takeover_.setApplyAtBoot((uint32_t)(nowMs - startMs_) < kBootApplyWindowMs);
            ParamId targets[NXS_POT_COUNT];
            resolveTargets(param_conv::toSurfaceSendSlot(hooks_.read(hooks_.ctx, (uint16_t)ParamId::SURFACE_SEND_A_SLOT)),
                           param_conv::toSurfaceSendSlot(hooks_.read(hooks_.ctx, (uint16_t)ParamId::SURFACE_SEND_B_SLOT)),
                           targets,
                           param_conv::toSurfaceBoothInput(hooks_.read(hooks_.ctx, (uint16_t)ParamId::SURFACE_BOOTH_INPUT)),
                           param_conv::toSurfaceSendSlot(hooks_.read(hooks_.ctx, (uint16_t)ParamId::SURFACE_BOOTH_SLOT)));
            takeover_.onFrame(s, nowMs, targets,
                [this](uint16_t id) { return hooks_.read(hooks_.ctx, id); },
                [this](uint16_t id, float v) { return hooks_.push(hooks_.ctx, id, v); });
            if (telemetry_) telemetry_->publish(takeover_.positions());
        } else if (ioOk) {
            uint8_t picoVersion = 0;
            if (nxs_frame_other_version(frame, sizeof frame, NXS_STATUS_MAGIC, NXS_STATUS_FRAME_LEN, &picoVersion)) {
                lastValidMs_ = nowMs;
                if (!mismatch_) {
                    mismatch_ = true;
                    if (online_) { online_ = false; if (telemetry_) telemetry_->publishUnknown(); }
                    hold_.reset();
                    std::fprintf(stderr, "[SurfaceLink] Pico protocol v%u, engine v%u: pots ignored\n",
                                 (unsigned)picoVersion, (unsigned)NXS_PROTO_VERSION);
                }
            }
        }
        if ((online_ || mismatch_) && ioOk) {
            const bool vuBooth = hooks_.read(hooks_.ctx, (uint16_t)ParamId::LED_VU_MODE) >= 0.5f;
            nxs_meters m = hold_.take(vuBooth);
            // Faceplate LEDs (2026-11-14): device settings stored by the engine, read here (non-RT thread).
            m.brightness = param_conv::ledBrightnessByte(hooks_.read(hooks_.ctx, (uint16_t)ParamId::LED_BRIGHTNESS));
            m.flags = (uint8_t)((hooks_.read(hooks_.ctx, (uint16_t)ParamId::LED_RAINBOW) >= 0.5f ? NXS_METER_FLAG_RAINBOW : 0)
                              | (vuBooth ? NXS_METER_FLAG_VU_BOOTH : 0));
            m.clipMode = param_conv::ledClipMode(hooks_.read(hooks_.ctx, (uint16_t)ParamId::LED_CLIP_MODE));
            static const ParamId kPal[NXS_PAL_COUNT] = {ParamId::LED_COLOR_GREEN, ParamId::LED_COLOR_AMBER,
                ParamId::LED_COLOR_RED, ParamId::LED_COLOR_GR, ParamId::LED_COLOR_CLIP};
            static const uint32_t kPalDefault[NXS_PAL_COUNT] = {param_conv::kLedGreen, param_conv::kLedAmber,
                param_conv::kLedRed, param_conv::kLedGr, param_conv::kLedClip};
            for (int c = 0; c < NXS_PAL_COUNT; ++c) {
                const uint32_t rgb = param_conv::ledColorRgb(hooks_.read(hooks_.ctx, (uint16_t)kPal[c]), kPalDefault[c]);
                m.palette[c][0] = (uint8_t)(rgb >> 16); m.palette[c][1] = (uint8_t)(rgb >> 8); m.palette[c][2] = (uint8_t)rgb;
            }
            m.idle = nxs_idle_encode(hooks_.read(hooks_.ctx, (uint16_t)ParamId::SURFACE_IDLE_ENABLED) >= 0.5f,
                                     param_conv::toSurfaceIdleDelaySec(
                                         hooks_.read(hooks_.ctx, (uint16_t)ParamId::SURFACE_IDLE_DELAY)));
            uint8_t out[NXS_METER_FRAME_LEN];
            nxs_meters_pack(&m, out);
            t_.write(out, sizeof out);
        }
        if ((online_ || mismatch_) && (uint32_t)(nowMs - lastValidMs_) >= (uint32_t)NXS_LINK_TIMEOUT_MS) {
            online_ = false;
            mismatch_ = false;
            std::fprintf(stderr, "[SurfaceLink] Pico offline, retrying every 2 s\n");
            if (telemetry_) telemetry_->publishUnknown();
            t_.close();
            busOpen_ = false;
            nextOpenMs_ = nowMs + kRetryPeriodMs;
            return;
        }
        nextExchangeMs_ = nowMs + ((online_ || mismatch_) ? kExchangePeriodMs : kRetryPeriodMs);
    }

    void shutdown() {
        if (telemetry_ && online_) telemetry_->publishUnknown();
        t_.close();
        busOpen_ = false;
        online_ = false;
        mismatch_ = false;
    }

private:
    static bool due(uint32_t now, uint32_t at) { return (int32_t)(now - at) >= 0; }

    // Rainbow mode (2026-11-14): any pot position or KILL different from the previous valid frame is a
    // gesture (the Pico repeats the exact same value for a still pot) and clears LED_RAINBOW through the
    // surface queue. The gesture still does its normal job: the takeover runs right after, unchanged.
    void stopRainbowOnGesture(const nxs_status& s) {
        bool moved = false;
        if (havePrev_) {
            moved = s.toggles != prevToggles_;
            for (int i = 0; i < NXS_POT_COUNT && !moved; ++i) moved = s.pots[i] != prevPots_[i];
        }
        if (moved && hooks_.read(hooks_.ctx, (uint16_t)ParamId::LED_RAINBOW) >= 0.5f)
            hooks_.push(hooks_.ctx, (uint16_t)ParamId::LED_RAINBOW, 0.f);
        std::memcpy(prevPots_, s.pots, sizeof prevPots_);
        prevToggles_ = s.toggles;
        havePrev_ = true;
    }

    ISurfaceTransport& t_;
    SurfaceHooks       hooks_;
    PotTelemetry*      telemetry_;
    SurfaceTakeover    takeover_;
    SurfaceMeterHold   hold_;
    bool busOpen_ = false, busOk_ = false, busLogged_ = false, online_ = false, mismatch_ = false;
    uint32_t nextOpenMs_ = 0, nextExchangeMs_ = 0, lastValidMs_ = 0;
    uint16_t prevPots_[NXS_POT_COUNT] = {};
    uint8_t  prevToggles_ = 0;
    bool     havePrev_ = false;
    bool     started_ = false;
    uint32_t startMs_ = 0;
};

class SurfaceLink {
public:
    ~SurfaceLink() { stop(); }

    // The real thing: bus from NEXUS_SURFACE_I2C. false if disabled or already running.
    bool start(SurfaceHooks hooks) {
        char path[64];
        if (!resolveBusPath(std::getenv(kBusEnvVar), path, sizeof path)) {
            std::fprintf(stderr, "[SurfaceLink] disabled by %s\n", kBusEnvVar);
            // The segment outlives the engine: without this, a previous run's positions stay readable.
            PotTelemetry telemetry;
            if (telemetry.open()) telemetry.publishUnknown();
            return false;
        }
        if (running_.load()) return false;
        i2c_.setPath(path);
        std::fprintf(stderr, "[SurfaceLink] using %s, Pico at 0x%02X\n", path, (unsigned)NXS_I2C_ADDR);
        return startWith(i2c_, hooks);
    }

    bool startWith(ISurfaceTransport& t, SurfaceHooks hooks) {
        if (running_.exchange(true)) return false;
        transport_ = &t;
        hooks_ = hooks;
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setstacksize(&attr, 256 * 1024);
        const int rc = pthread_create(&thread_, &attr, &SurfaceLink::entry, this);
        pthread_attr_destroy(&attr);
        if (rc != 0) {
            running_.store(false);
            std::fprintf(stderr, "[SurfaceLink] thread not started (%d)\n", rc);
            return false;
        }
        joinable_ = true;
        return true;
    }

    // Safe if never started or already stopped. Bounded by one I2C timeout.
    void stop() {
        running_.store(false);
        if (joinable_) { pthread_join(thread_, nullptr); joinable_ = false; }
    }

private:
    static void* entry(void* self) { static_cast<SurfaceLink*>(self)->run(); return nullptr; }

    void run() {
        PotTelemetry telemetry;
        const bool telemetryOk = telemetry.open();
        if (telemetryOk) telemetry.publishUnknown();   // the segment outlives the engine: no stale positions
        SurfaceLinkCore core(*transport_, hooks_, telemetryOk ? &telemetry : nullptr);
        MeterShmReader meters;
        while (running_.load(std::memory_order_relaxed)) {
            const bool active = core.online() || core.mismatch();
            if (active) {
                if (!meters.isOpen()) meters.open();
                SurfaceMeterInput in{};
                if (meters.sample(in)) core.addMeterSample(in);
            }
            core.tick(nowMs());
            sleepMs(active ? kMeterPollMs : kIdlePollMs);
        }
        core.shutdown();
    }

    static uint32_t nowMs() {
        timespec ts{};
        clock_gettime(CLOCK_MONOTONIC, &ts);
        return (uint32_t)((uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u);
    }
    static void sleepMs(uint32_t ms) {
        timespec ts{};
        ts.tv_sec = (time_t)(ms / 1000u);
        ts.tv_nsec = (long)(ms % 1000u) * 1000000L;
        nanosleep(&ts, nullptr);
    }

    std::atomic<bool> running_{false};
    bool              joinable_ = false;
    pthread_t         thread_{};
    ISurfaceTransport* transport_ = nullptr;
    SurfaceHooks      hooks_;
    I2cTransport      i2c_;
};

} // namespace nxsurface
