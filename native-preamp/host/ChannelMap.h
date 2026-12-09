// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// native-preamp/host/ChannelMap.h — Story 7.3 (Epic 7 desktop JUCE port).
//
// THE RUNTIME CHANNEL MAP + INTERNAL LOOPBACK BUSES.
//
// Config.h holds the engine's channel map as compile-time `cfg::k*` constants. On the Bela that
// map is fixed and `render.cpp` keeps consuming `cfg::k*` directly (AC6: the Bela path is
// unchanged and bit-exact — this header does not touch it). A configurable host (the JUCE desktop)
// instead drives its per-block gather/scatter from a ChannelMap it owns at runtime, so a builder
// with a 2-in/2-out interface can pick which engine channels reach the hardware and can loop the
// FX sends back into the FX returns INSIDE the app (no physical cable, no 10-channel interface).
//
// PLATFORM-FREE, exactly like AudioCallbackContract.h: standard headers only. No OS/Bela/JUCE/
// socket/file/JSON includes may ever leak in — JSON parsing and file IO live in the host (the
// desktop uses juce::JSON to build a ChannelMap; this header only defines the data + pure logic).
//
// The map addresses the seam's ports (native-preamp/host/AudioCallbackContract.h). Engine indices
// are 0-based, as Config.h defines them (AC6); the operator/webapp 1-based jack labels are a UI
// concern and are NOT reconciled here.

#include <cstdint>

namespace nxhost {

// ── Engine ports ────────────────────────────────────────────────────────────────────────────
// The routable engine INPUT ports (10) — one per pointer in EngineInputs. FX returns are ports
// like any other: "unpatched" is expressed as a Silence source, never a null pointer (the seam
// asserts require every input non-null).
enum InPort : uint8_t {
    IN_A_L = 0, IN_A_R,          // Input A stereo
    IN_B_L,     IN_B_R,          // Input B stereo
    IN_C,       IN_D,            // Input C / D mono
    IN_FXA_RET_L, IN_FXA_RET_R,  // FX A stereo return
    IN_FXB_RET_L, IN_FXB_RET_R,  // FX B stereo return
    kNumInPorts
};

// The routable engine OUTPUT ports (8). The internal BUS (out[0]/out[1]) is NOT here: it is a
// mandatory scratch sink that always exists, never routed to hardware. A null output PAIR skips
// that stage (per the seam contract), so an output routed to None leaves its pair null.
enum OutPort : uint8_t {
    OUT_MASTER_L = 0, OUT_MASTER_R,   // master output stage
    OUT_BOOTH_L,      OUT_BOOTH_R,    // booth output stage
    OUT_FXA_SEND_L,   OUT_FXA_SEND_R, // FX A send
    OUT_FXB_SEND_L,   OUT_FXB_SEND_R, // FX B send
    kNumOutPorts
};

// Two stereo internal loopback buses. LOOP_A carries FX A send → FX A return; LOOP_B carries B.
// The host (see Patchbay.h) implements them as a sample-continuous ring delay line: a send is read
// back as its return a FIXED kMaxBlock samples later, independent of the host's device buffer size
// (host-side loopback — Story 7.3 decision D1: desktop-only, the Bela uses real external hardware
// loops and never touches this). Latency ≈ 2.9 ms @ 44.1k, ≈ 2.67 ms @ 48k.
enum LoopBus : uint8_t { LOOP_NONE = 0, LOOP_A = 1, LOOP_B = 2 };

// ── Routes ──────────────────────────────────────────────────────────────────────────────────
// Where an engine INPUT port sources its samples from.
//   * SystemLoopback (Story 7.8, desktop-only): the OS render-endpoint audio captured by the host
//     (Windows WASAPI loopback / macOS Core Audio taps) and pushed — already resampled to the engine
//     rate — into the Patchbay's system-audio SPSC ring. The L/R channel is the port's own channel
//     (even InPort = L, odd = R), so no extra field is needed. Lets "play the computer's audio through
//     the preamp" work with no third-party virtual cable and no signed driver.
enum class SrcKind : uint8_t { Silence = 0, Device = 1, Loopback = 2, SystemLoopback = 3 };
struct InRoute {
    SrcKind kind    = SrcKind::Silence;
    uint8_t deviceCh = 0;             // valid iff kind==Device (a 0-based device input channel)
    LoopBus loop     = LOOP_NONE;     // valid iff kind==Loopback (which bus to read)
};

// Where an engine OUTPUT port sends its samples to.
enum class DstKind : uint8_t { None = 0, Device = 1, Loopback = 2 };
struct OutRoute {
    DstKind kind    = DstKind::None;
    uint8_t deviceCh = 0;             // valid iff kind==Device (a 0-based device output channel)
    LoopBus loop     = LOOP_NONE;     // valid iff kind==Loopback (which bus to write)
};

// The full runtime map: a source for every input port, a destination for every output port.
// Trivially copyable / no heap — safe to hold as a fixed member and to swap in lock-free at a
// block boundary (RT-safe, NFR-2). Build/mutate it OFF the audio thread.
struct ChannelMap {
    InRoute  in[kNumInPorts];
    OutRoute out[kNumOutPorts];

    // The Bela / appliance fixed map, reproducing Config.h EXACTLY: every engine port maps to its
    // Config.h device channel, no internal loopback (FX loops are external hardware on the box).
    // Used as the parity reference in tests (native_patchbay_test.cpp asserts these literals against
    // cfg::k*). NOTE: this is NOT what the desktop loads when no patchbay.json exists — the desktop
    // ALWAYS starts from desktopDefault() (stereo + internal FX loopback), even on multichannel
    // hardware; full multichannel routing on the desktop is set explicitly via patchbay.json / the
    // future 7.6 UI. This map is the appliance's wiring and the test reference, not a desktop default.
    static ChannelMap belaDefault() {
        ChannelMap m;
        // inputs ← device channels (cfg::kInA={2,3}, kInB={4,5}, kInC=6, kInD=7,
        // kFxaReturnIn={8,8}, kFxbReturnIn={9,9}: each mono return feeds both sides)
        const uint8_t inDev[kNumInPorts] = { 2,3, 4,5, 6, 7, 8,8, 9,9 };
        for (uint8_t p = 0; p < kNumInPorts; ++p)
            m.in[p] = InRoute{ SrcKind::Device, inDev[p], LOOP_NONE };
        // outputs → device channels (kOutL/R=4/5, kBoothOut={2,3}, kFxaSendOut={6,7},
        // kFxbSendMono=8). Two things render.cpp does are NOT expressible here and are left
        // out: the FX B mono fold is (L+R)/2 on the Bela but a plain SUM on a Patchbay (device
        // dests sum, no gain), and the master mirror on OUT 0/1 (one port, one channel). OUT 9
        // (sub) is not a routable engine output — zeroed by the host scatter, not in this table.
        const uint8_t outDev[kNumOutPorts] = { 4,5, 2,3, 6,7, 8,8 };
        for (uint8_t p = 0; p < kNumOutPorts; ++p)
            m.out[p] = OutRoute{ DstKind::Device, outDev[p], LOOP_NONE };
        return m;
    }

    // The desktop 2-in/2-out default: Input A ← device 0/1; master out → device 0/1; the FX A/B
    // sends loop INTERNALLY back to the FX A/B returns; everything else silent/dropped. This is
    // the map that lets a small sound card "hear the whole product, FX loops included" (AC3).
    static ChannelMap desktopStereoDefault() {
        ChannelMap m;   // all inputs Silence, all outputs None by default
        m.in[IN_A_L] = InRoute{ SrcKind::Device, 0, LOOP_NONE };
        m.in[IN_A_R] = InRoute{ SrcKind::Device, 1, LOOP_NONE };
        m.in[IN_FXA_RET_L] = InRoute{ SrcKind::Loopback, 0, LOOP_A };
        m.in[IN_FXA_RET_R] = InRoute{ SrcKind::Loopback, 0, LOOP_A };
        m.in[IN_FXB_RET_L] = InRoute{ SrcKind::Loopback, 0, LOOP_B };
        m.in[IN_FXB_RET_R] = InRoute{ SrcKind::Loopback, 0, LOOP_B };
        m.out[OUT_MASTER_L] = OutRoute{ DstKind::Device, 0, LOOP_NONE };
        m.out[OUT_MASTER_R] = OutRoute{ DstKind::Device, 1, LOOP_NONE };
        m.out[OUT_FXA_SEND_L] = OutRoute{ DstKind::Loopback, 0, LOOP_A };
        m.out[OUT_FXA_SEND_R] = OutRoute{ DstKind::Loopback, 0, LOOP_A };
        m.out[OUT_FXB_SEND_L] = OutRoute{ DstKind::Loopback, 0, LOOP_B };
        m.out[OUT_FXB_SEND_R] = OutRoute{ DstKind::Loopback, 0, LOOP_B };
        return m;
    }

    // The desktop default adapted to the device's real input count: >=2 inputs → the stereo
    // default above; exactly 1 input → dual-mono Input A (both A channels from device 0), so a
    // mono mic (the common laptop/USB case, the reason for the 7.1 P1 fix) is not half-silent;
    // 0 inputs → Input A silent. Output side + internal FX loopback are the same in all cases.
    static ChannelMap desktopDefault(int numInputs) {
        ChannelMap m = desktopStereoDefault();
        if (numInputs <= 0) {
            m.in[IN_A_L] = InRoute{ SrcKind::Silence, 0, LOOP_NONE };
            m.in[IN_A_R] = InRoute{ SrcKind::Silence, 0, LOOP_NONE };
        } else if (numInputs == 1) {
            m.in[IN_A_L] = InRoute{ SrcKind::Device, 0, LOOP_NONE };
            m.in[IN_A_R] = InRoute{ SrcKind::Device, 0, LOOP_NONE };   // dual-mono
        }
        return m;
    }
};

} // namespace nxhost
