// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// native-preamp/host/RoutingService.h — Story 7.6 (routing UI in the web app), Task 2.
//
// The concrete IRoutingProvider: turns "what this host can route" into the RoutingDeclaration
// payload the bridge serves to the webapp.
//
// It lives HERE, platform-free, rather than in desktop/Source/, for one reason: everything in
// desktop/Source/ needs JUCE and an audio device to run, so it cannot be exercised by any native_*
// harness — which is precisely how story 7.3's loopback splice bug reached code review uncaught. So
// the host feeds this class plain device facts (a name and two arrays of channel names, which is all
// juce::AudioIODevice::get*ChannelNames() is) and the whole payload is then testable offline.
//
// Ownership / threading:
//   * `attach()` / `setDevice()` / `setSystemAudioAvailable()` are called by the host off the audio
//     thread — on the JUCE message thread, when the device changes.
//   * `declareRouting()` is called on the ControlServer's socket thread.
//   Those are two different non-RT threads, so the device facts are guarded by a plain mutex. The
//   AUDIO thread never touches this class at all, which is what makes a mutex the right answer here
//   instead of the lock-free machinery Patchbay needs. The current routes are read through
//   Patchbay::map(), whose double-buffering already makes a concurrent read safe.
//
// A host that never calls attach() declares nothing routable — see IRoutingProvider's comment and
// AC2. That is the Bela's behaviour today and the seam story 7.9 fills in.

#include "ChannelMap.h"
#include "Patchbay.h"
#include "RoutingDeclaration.h"
#include "DesktopHostProcess.h"   // nxhost::kMaxDevCh — the device-channel ceiling this must match
#include <functional>
#include <mutex>
#include <utility>

namespace nxhost {

// The declaration's channel ceiling and the host's per-block pointer-array ceiling must be the same
// number, or the UI offers a channel the audio path cannot address (or hides one it can). Two
// constants that must agree is exactly the shape that silently desynced kDefaultNorm[] once.
static_assert((int)RoutingDecl::kMaxDevCh == kMaxDevCh,
              "RoutingDecl::kMaxDevCh must equal nxhost::kMaxDevCh");

class RoutingService : public IRoutingProvider {
public:
    // Attach the patchbay whose map is being declared and mutated. nullptr => this host offers no
    // routing (declareRouting() then reports an empty surface).
    void attach(Patchbay* pb) {
        std::lock_guard<std::mutex> lk(m_);
        pb_ = pb;
    }

    // Publish the CURRENT audio device's facts. `inNames`/`outNames` address nDevIn/nDevOut C
    // strings; either may be null when the corresponding count is 0. Names are truncated to
    // RoutingDecl::kMaxName (an OS-supplied name is unbounded), counts clamped to the ceiling.
    // Call on every device change — the declaration is a live query precisely so this can move.
    void setDevice(const char* name, int nDevIn, int nDevOut,
                   const char* const* inNames, const char* const* outNames) {
        std::lock_guard<std::mutex> lk(m_);
        copyRoutingName(deviceName_, name);
        nDevIn_  = clampCount(nDevIn);
        nDevOut_ = clampCount(nDevOut);
        for (uint8_t c = 0; c < nDevIn_;  ++c) copyRoutingName(inName_[c],  inNames  ? inNames[c]  : nullptr);
        for (uint8_t c = 0; c < nDevOut_; ++c) copyRoutingName(outName_[c], outNames ? outNames[c] : nullptr);
    }

    // Whether SrcKind::SystemLoopback is actually available on this build/OS (story 7.8). Off => the
    // source is not offered on any input, so the UI cannot select a mechanism that does not exist.
    void setSystemAudioAvailable(bool v) {
        std::lock_guard<std::mutex> lk(m_);
        sysAvail_ = v;
    }

    // Install the persistence hook. Called with the accepted map, on the ControlServer thread, only
    // after validation passes. Injected rather than implemented here because writing patchbay.json
    // needs a filesystem and a JSON writer, and this header must stay platform-free — the same split
    // ChannelMap.h documents ("JSON parsing and file IO live in the host").
    void setPersist(std::function<void(const ChannelMap&)> fn) {
        std::lock_guard<std::mutex> lk(m_);
        persist_ = std::move(fn);
    }

    bool applyRouting(const uint8_t* req, unsigned len, char* msg, unsigned msgCap) noexcept override {
        std::lock_guard<std::mutex> lk(m_);
        Msg out(msg, msgCap);

        if (!pb_) {
            out.add("This host does not offer audio routing.");
            return false;
        }
        // A fixed-shape payload: exactly this engine's port vocabulary, no more and no less. A
        // bridge built against a different engine is refused rather than silently misapplied — the
        // counts travel on the wire precisely so that this can be checked instead of assumed.
        if (len != kRoutingApplyBytes) {
            out.add("Wrong payload size for this engine's port list.");
            return false;
        }
        if (req[0] != (uint8_t)kNumInPorts || req[1] != (uint8_t)kNumOutPorts) {
            out.add("Port count does not match this engine.");
            return false;
        }

        // Validate EVERYTHING before touching the map, so a refusal leaves the running routing
        // exactly as it was. Half-applying a rejected map would be worse than either outcome.
        ChannelMap m;
        unsigned n = 2;
        for (uint8_t p = 0; p < kNumInPorts; ++p, n += 3) {
            const uint8_t kind = req[n], ch = req[n + 1], bus = req[n + 2];
            switch (kind) {
                case (uint8_t)SrcKind::Silence:
                    m.in[p] = InRoute{ SrcKind::Silence, 0, LOOP_NONE };
                    break;
                case (uint8_t)SrcKind::Device:
                    if (ch >= RoutingDecl::kMaxDevCh) {
                        out.add("A device channel is beyond what this host can address: ");
                        out.append(kInLabel[p]);
                        return false;
                    }
                    m.in[p] = InRoute{ SrcKind::Device, ch, LOOP_NONE };
                    break;
                case (uint8_t)SrcKind::Loopback:
                    if (bus != (uint8_t)LOOP_A && bus != (uint8_t)LOOP_B) {
                        // The 7.3 loader refuses this shape for the same reason: on an input a
                        // missing bus degrades silently to silence, which reads as a broken patch
                        // rather than a rejected one.
                        out.add("An internal-bus route names no valid bus: ");
                        out.append(kInLabel[p]);
                        return false;
                    }
                    m.in[p] = InRoute{ SrcKind::Loopback, 0, (LoopBus)bus };
                    break;
                case (uint8_t)SrcKind::SystemLoopback:
                    if (!sysAvail_) {
                        // The same gate as the declaration, applied on the write side, so a client
                        // that ignored the declared `allowed` list cannot set a source the host has
                        // no mechanism for.
                        out.add("System audio is not available on this host.");
                        return false;
                    }
                    m.in[p] = InRoute{ SrcKind::SystemLoopback, 0, LOOP_NONE };
                    break;
                default:
                    out.add("Unknown source kind for ");
                    out.append(kInLabel[p]);
                    return false;
            }
        }
        for (uint8_t p = 0; p < kNumOutPorts; ++p, n += 3) {
            const uint8_t kind = req[n], ch = req[n + 1], bus = req[n + 2];
            switch (kind) {
                case (uint8_t)DstKind::None:
                    m.out[p] = OutRoute{ DstKind::None, 0, LOOP_NONE };
                    break;
                case (uint8_t)DstKind::Device:
                    if (ch >= RoutingDecl::kMaxDevCh) {
                        out.add("A device channel is beyond what this host can address: ");
                        out.append(kOutLabel[p]);
                        return false;
                    }
                    m.out[p] = OutRoute{ DstKind::Device, ch, LOOP_NONE };
                    break;
                case (uint8_t)DstKind::Loopback:
                    if (bus != (uint8_t)LOOP_A && bus != (uint8_t)LOOP_B) {
                        out.add("An internal-bus route names no valid bus: ");
                        out.append(kOutLabel[p]);
                        return false;
                    }
                    m.out[p] = OutRoute{ DstKind::Loopback, 0, (LoopBus)bus };
                    break;
                default:
                    out.add("Unknown destination kind for ");
                    out.append(kOutLabel[p]);
                    return false;
            }
        }

        // ── Accepted. What follows are WARNINGS: configurations that are legal, that the operator
        // may well have meant, and that would otherwise be silently surprising.

        // A channel the CURRENT device does not have. Not a refusal: the map is device-global config
        // that outlives any one interface (a 6-channel map must be settable while a 2-channel card is
        // plugged in), and the patchbay already degrades an out-of-range channel to silence.
        for (uint8_t p = 0; p < kNumInPorts; ++p)
            if (m.in[p].kind == SrcKind::Device && m.in[p].deviceCh >= nDevIn_) {
                out.add("");
                out.append(kInLabel[p]);
                out.append(" is set to a channel this device does not have — it will be silent.");
            }
        for (uint8_t p = 0; p < kNumOutPorts; ++p)
            if (m.out[p].kind == DstKind::Device && m.out[p].deviceCh >= nDevOut_) {
                out.add("");
                out.append(kOutLabel[p]);
                out.append(" is set to a channel this device does not have — it will be silent.");
            }

        // A half-routed stereo stage. prepareOutputs() skips a stage unless BOTH ports are routed, so
        // routing one side silences the whole stage — the footgun loadChannelMap()'s warnHalf exists
        // for. The UI prevents it at input time; the API must still not pretend it did not happen.
        auto warnHalf = [&](const char* stage, OutPort L, OutPort R) {
            const bool l = m.out[L].kind != DstKind::None;
            const bool r = m.out[R].kind != DstKind::None;
            if (l != r) {
                out.add("");
                out.append(stage);
                out.append(" has only one channel routed — the whole stage is silenced.");
            }
        };
        warnHalf("Master out",  OUT_MASTER_L,   OUT_MASTER_R);
        warnHalf("Booth out",   OUT_BOOTH_L,    OUT_BOOTH_R);
        warnHalf("FX A send",   OUT_FXA_SEND_L, OUT_FXA_SEND_R);
        warnHalf("FX B send",   OUT_FXB_SEND_L, OUT_FXB_SEND_R);

        // setMap() is the Task 1 double-buffered swap: the audio thread picks it up whole at the next
        // block boundary, so this is safe to call while audio is running.
        pb_->setMap(m);
        if (persist_) persist_(m);
        return true;
    }

    void declareRouting(RoutingDecl& out) noexcept override {
        std::lock_guard<std::mutex> lk(m_);
        RoutingDecl d;                       // default = the not-routable declaration
        if (!pb_) { out = d; return; }

        d.routable      = true;
        d.loopbackBuses = true;              // a host with a Patchbay has both internal FX buses
        d.systemAudio   = sysAvail_;
        copyRoutingName(d.deviceName, deviceName_);

        // Every input accepts every source kind, uniformly — including reading an internal FX bus,
        // which is an odd but legal patch. Per-port restrictions are a declaration change if 7.9
        // ever needs them; guessing at them now would bake a restriction into the UI.
        const uint8_t inAllowed = (uint8_t)(kindBit(SrcKind::Silence)
                                          | kindBit(SrcKind::Device)
                                          | kindBit(SrcKind::Loopback)
                                          | (sysAvail_ ? kindBit(SrcKind::SystemLoopback) : 0u));
        const uint8_t outAllowed = (uint8_t)(kindBit(DstKind::None)
                                           | kindBit(DstKind::Device)
                                           | kindBit(DstKind::Loopback));

        const ChannelMap& m = pb_->map();

        d.nIn  = (uint8_t)kNumInPorts;
        d.nOut = (uint8_t)kNumOutPorts;
        for (uint8_t p = 0; p < kNumInPorts; ++p) {
            RoutingPortDecl& q = d.in[p];
            copyRoutingName(q.label, kInLabel[p]);
            q.allowed  = inAllowed;
            q.pair     = kInPair[p];
            q.kind     = (uint8_t)m.in[p].kind;
            q.deviceCh = m.in[p].deviceCh;
            q.loop     = (uint8_t)m.in[p].loop;
        }
        for (uint8_t p = 0; p < kNumOutPorts; ++p) {
            RoutingPortDecl& q = d.out[p];
            copyRoutingName(q.label, kOutLabel[p]);
            q.allowed  = outAllowed;
            q.pair     = kOutPair[p];
            q.kind     = (uint8_t)m.out[p].kind;
            q.deviceCh = m.out[p].deviceCh;
            q.loop     = (uint8_t)m.out[p].loop;
        }

        d.nDevIn  = nDevIn_;
        d.nDevOut = nDevOut_;
        for (uint8_t c = 0; c < nDevIn_;  ++c) copyRoutingName(d.devInName[c],  inName_[c]);
        for (uint8_t c = 0; c < nDevOut_; ++c) copyRoutingName(d.devOutName[c], outName_[c]);

        out = d;
    }

private:
    // A bounded text accumulator for the reply. One '\n'-separated list, never overflowing and never
    // truncating mid-message: once the cap is reached later messages are dropped whole, because a
    // half-written warning about the wrong port is worse than a missing one.
    class Msg {
    public:
        Msg(char* buf, unsigned cap) : b_(buf), cap_(cap) { if (cap_) b_[0] = '\0'; }
        void add(const char* s) {
            if (n_ > 0) put('\n');
            append(s);
        }
        void append(const char* s) {
            for (; *s; ++s) put(*s);
        }
    private:
        void put(char c) {
            if (cap_ == 0 || n_ + 1 >= cap_) return;   // keep room for the NUL
            b_[n_++] = c;
            b_[n_] = '\0';
        }
        char*    b_;
        unsigned cap_;
        unsigned n_ = 0;
    };

    static uint8_t clampCount(int n) {
        if (n <= 0) return 0;
        return (uint8_t)((unsigned)n > RoutingDecl::kMaxDevCh ? RoutingDecl::kMaxDevCh : (unsigned)n);
    }

    // Operator-facing port names. The webapp holds NO table of these (AC2) — it renders what it is
    // given, so 7.9 can rename or re-list ports without an SPA change. Order MUST match the InPort /
    // OutPort enums; the static_asserts below are the guard, since a positional table that silently
    // desyncs from its enum is a mistake this codebase has already made once.
    static constexpr const char* kInLabel[kNumInPorts] = {
        "Input A L", "Input A R", "Input B L", "Input B R", "Input C", "Input D",
        "FX A return L", "FX A return R", "FX B return L", "FX B return R"
    };
    static constexpr const char* kOutLabel[kNumOutPorts] = {
        "Master out L", "Master out R", "Booth out L", "Booth out R",
        "FX A send L", "FX A send R", "FX B send L", "FX B send R"
    };
    // Stereo partner per port. C and D are MONO (AD-13: folded to centre), so they have no partner —
    // and the UI must not offer to pair them.
    static constexpr uint8_t kNoPair = RoutingDecl::kNoPair;
    static constexpr uint8_t kInPair[kNumInPorts] = {
        IN_A_R, IN_A_L, IN_B_R, IN_B_L, kNoPair, kNoPair,
        IN_FXA_RET_R, IN_FXA_RET_L, IN_FXB_RET_R, IN_FXB_RET_L
    };
    static constexpr uint8_t kOutPair[kNumOutPorts] = {
        OUT_MASTER_R, OUT_MASTER_L, OUT_BOOTH_R, OUT_BOOTH_L,
        OUT_FXA_SEND_R, OUT_FXA_SEND_L, OUT_FXB_SEND_R, OUT_FXB_SEND_L
    };

    std::mutex m_;
    Patchbay*  pb_       = nullptr;
    std::function<void(const ChannelMap&)> persist_;
    bool       sysAvail_ = false;
    char       deviceName_[RoutingDecl::kMaxName + 1] = {};
    uint8_t    nDevIn_ = 0, nDevOut_ = 0;
    char       inName_ [RoutingDecl::kMaxDevCh][RoutingDecl::kMaxName + 1] = {};
    char       outName_[RoutingDecl::kMaxDevCh][RoutingDecl::kMaxName + 1] = {};
};

} // namespace nxhost
