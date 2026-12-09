// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// native-preamp/host/RoutingDeclaration.h — Story 7.6 (routing UI in the web app), Task 2.
//
// THE ROUTABLE-SURFACE DECLARATION: what the host tells the bridge about its own I/O, so the webapp
// can render a routing page with NO client-side knowledge of this product.
//
// Why a declaration and not a derivation. Before this story the bridge answered "is routing offered?"
// with `platform == "desktop"` — a client-side-shaped guess performed server-side. AC2 forbids that
// shape: the page must be driven entirely by a declared payload, so that story 7.9 (Bela I/O
// selection) can light the page up by making the appliance ANSWER this declaration, not by editing
// the SPA. That is why the payload carries port LABELS and the device's channel list rather than
// letting the UI hold a table of either: 7.9 is then "different labels, different channel list",
// which is a payload change.
//
// Why it is a live query rather than a spawn-time env var. The device's real channel list is known
// only to the audio host and CHANGES at runtime (the user picks another interface). `applyBridgeEnv`
// hands the bridge its facts once, at spawn; a value that changes after that cannot travel that way.
// So this rides the ControlServer socket the bridge is already a client of, as sentinel 0xFFF9 —
// the same class render.cpp runs on the Bela, which is what makes 7.9 a declaration change.
//
// A host with no provider registered (the Bela today) declares `routable=false` and nothing else.
// That is a VALUE the bridge reads, not an error it infers from silence — see AC2.
//
// PLATFORM-FREE, same discipline as ChannelMap.h / AudioCallbackContract.h: standard headers only.
// No OS / JUCE / Bela / socket / JSON include may ever leak in. The serialization lives here (one
// definition of the wire, mirrored in webapp/backend/src/routing.rs) because both the host that
// writes it and the tests that check it need exactly the same bytes.
//
// ─── Wire format (mirrored by webapp/backend/src/routing.rs) ─────────────────────────────────────
// The reply on the socket is [uint16 len LE][len bytes], and `len bytes` is this payload:
//
//   u8   version                         (kVersion; a reader MUST reject anything else)
//   u8   flags        bit0 routable, bit1 systemAudio, bit2 loopbackBuses
//   u8   nIn                             number of engine INPUT ports declared
//   u8   nOut                            number of engine OUTPUT ports declared
//   u8   nDevIn                          device input channels
//   u8   nDevOut                         device output channels
//   str  deviceName                      the audio device's name ("" if none is open)
//   nIn      × { u8 allowed, u8 pair, u8 kind, u8 deviceCh, u8 loop, str label }
//   nOut     × { u8 allowed, u8 pair, u8 kind, u8 deviceCh, u8 loop, str label }
//   nDevIn   × str                       device input channel names, in channel order
//   nDevOut  × str                       device output channel names, in channel order
//
//   str      = [u8 len][len bytes UTF-8], len <= kMaxName. No NUL on the wire.
//   allowed  = bitmask of the SrcKind (inputs) / DstKind (outputs) ordinals this port accepts,
//              bit n = kind n. Inputs and outputs share ordinal 0 with DIFFERENT names
//              (SrcKind::Silence vs DstKind::None) — a reader must name it per direction.
//   pair     = the index of this port's stereo partner, or kNoPair for a mono port (C and D).
//              The UI needs it to refuse a half-routed stage: prepareOutputs() skips a stage unless
//              BOTH its ports are routed, so routing one side silences the whole stage.
//   kind / deviceCh / loop = the port's CURRENT route, so the page renders state instead of
//              guessing it. `loop` is a LoopBus ordinal (0 none, 1 A, 2 B).
//
// Engine indices are 0-based here, as Config.h and ChannelMap.h define them. The operator-facing
// 1-based jack labels are a UI concern and are NOT reconciled here (the same rule as ChannelMap.h).

#include "ChannelMap.h"
#include <cstdint>
#include <cstring>

namespace nxhost {

// Bit for a kind ordinal, in the `allowed` mask. Two overloads rather than one templated helper so
// a call site cannot silently mix an input kind into an output mask.
inline constexpr uint8_t kindBit(SrcKind k) { return (uint8_t)(1u << (unsigned)k); }
inline constexpr uint8_t kindBit(DstKind k) { return (uint8_t)(1u << (unsigned)k); }

// One engine port as declared to the webapp: what it is called, what it accepts, how it pairs, and
// where it is routed right now.
struct RoutingPortDecl {
    char    label[32] = {};      // NUL-terminated, <= RoutingDecl::kMaxName chars
    uint8_t allowed   = 0;       // bitmask over SrcKind (inputs) / DstKind (outputs) ordinals
    uint8_t pair      = 0xFF;    // stereo partner port index, or RoutingDecl::kNoPair
    uint8_t kind      = 0;       // CURRENT route: SrcKind / DstKind ordinal
    uint8_t deviceCh  = 0;       // CURRENT route: device channel, valid iff kind == Device
    uint8_t loop      = 0;       // CURRENT route: LoopBus ordinal, valid iff kind == Loopback
};

// The whole declaration. A fixed-size POD (no heap, trivially copyable) so it can be filled on the
// control thread and encoded into a stack buffer with no allocation — the ControlServer thread has
// no business allocating, and a fixed bound is also what makes the decoder's rejection tests
// meaningful.
struct RoutingDecl {
    static constexpr uint8_t  kVersion  = 1;
    static constexpr uint8_t  kNoPair   = 0xFF;
    static constexpr unsigned kMaxName  = 31;   // chars, excluding the NUL (label[32] holds it)
    static constexpr unsigned kMaxDevCh = 32;   // == nxhost::kMaxDevCh (static_assert in RoutingService.h)

    bool routable       = false;   // false => this host offers no routing at all (the Bela today)
    bool systemAudio    = false;   // SrcKind::SystemLoopback is available on this host (story 7.8)
    bool loopbackBuses  = false;   // the two internal FX loopback buses exist on this host

    char deviceName[kMaxName + 1] = {};

    uint8_t nIn = 0, nOut = 0;
    RoutingPortDecl in[kNumInPorts];
    RoutingPortDecl out[kNumOutPorts];

    uint8_t nDevIn = 0, nDevOut = 0;
    char devInName [kMaxDevCh][kMaxName + 1] = {};
    char devOutName[kMaxDevCh][kMaxName + 1] = {};
};

// Upper bound on the encoded size, so callers can size a stack buffer once and the socket reader on
// the other side can refuse anything larger without allocating.
static constexpr unsigned kRoutingDeclMaxBytes =
      6                                                        // header
    + (1 + RoutingDecl::kMaxName)                              // device name
    + (unsigned)kNumInPorts  * (5 + 1 + RoutingDecl::kMaxName) // input ports
    + (unsigned)kNumOutPorts * (5 + 1 + RoutingDecl::kMaxName) // output ports
    + 2u * RoutingDecl::kMaxDevCh * (1 + RoutingDecl::kMaxName); // device channel names

// Copy a host-supplied (OS-supplied, therefore unbounded) name into a fixed field, TRUNCATING at the
// cap. Always NUL-terminates. A null source yields an empty string.
inline void copyRoutingName(char* dst, const char* src) {
    if (!src) { dst[0] = '\0'; return; }
    unsigned n = 0;
    while (n < RoutingDecl::kMaxName && src[n] != '\0') { dst[n] = src[n]; ++n; }
    dst[n] = '\0';
}

// ── Encode ──────────────────────────────────────────────────────────────────────────────────────
// Returns the number of bytes written, or 0 if `cap` cannot hold the whole payload.
//
// REFUSING is deliberate: a truncated declaration decodes as a plausible-but-wrong surface (fewer
// device channels than the device really has, a port list missing its tail), which is worse than no
// declaration at all because nothing downstream can tell it apart from the truth.
inline unsigned encodeRoutingDecl(const RoutingDecl& d, uint8_t* buf, unsigned cap) {
    unsigned n = 0;
    bool overflow = false;
    auto u8 = [&](uint8_t v) {
        if (n >= cap) { overflow = true; return; }
        buf[n++] = v;
    };
    auto str = [&](const char* s) {
        unsigned len = 0;
        while (len < RoutingDecl::kMaxName && s[len] != '\0') ++len;
        u8((uint8_t)len);
        for (unsigned i = 0; i < len; ++i) u8((uint8_t)s[i]);
    };
    auto port = [&](const RoutingPortDecl& p) {
        u8(p.allowed); u8(p.pair); u8(p.kind); u8(p.deviceCh); u8(p.loop);
        str(p.label);
    };

    const uint8_t flags = (uint8_t)((d.routable ? 1u : 0u)
                                  | (d.systemAudio ? 2u : 0u)
                                  | (d.loopbackBuses ? 4u : 0u));
    u8(RoutingDecl::kVersion);
    u8(flags);
    u8(d.nIn); u8(d.nOut); u8(d.nDevIn); u8(d.nDevOut);
    str(d.deviceName);
    for (uint8_t p = 0; p < d.nIn  && p < kNumInPorts;  ++p) port(d.in[p]);
    for (uint8_t p = 0; p < d.nOut && p < kNumOutPorts; ++p) port(d.out[p]);
    for (uint8_t c = 0; c < d.nDevIn  && c < RoutingDecl::kMaxDevCh; ++c) str(d.devInName[c]);
    for (uint8_t c = 0; c < d.nDevOut && c < RoutingDecl::kMaxDevCh; ++c) str(d.devOutName[c]);

    return overflow ? 0u : n;
}

// ── Decode ──────────────────────────────────────────────────────────────────────────────────────
// Returns false — leaving `out` untouched-but-unspecified — on ANY inconsistency: wrong version,
// short buffer, a count beyond this engine's vocabulary, a string running past the end. The engine
// and the bridge are separately deployable, so a desynced peer is a real case, and a half-parsed
// surface would be presented to the operator as fact.
//
// Present here (rather than only in the Rust mirror) so the encoder is round-tripped by a test in
// the same language that writes the bytes; the Rust decoder is checked against the same layout.
inline bool decodeRoutingDecl(const uint8_t* buf, unsigned len, RoutingDecl& out) {
    unsigned n = 0;
    bool bad = false;
    auto u8 = [&](void) -> uint8_t {
        if (n >= len) { bad = true; return 0; }
        return buf[n++];
    };
    auto str = [&](char* dst) {
        const uint8_t l = u8();
        if (bad || l > RoutingDecl::kMaxName || n + l > len) { bad = true; dst[0] = '\0'; return; }
        for (uint8_t i = 0; i < l; ++i) dst[i] = (char)buf[n + i];
        dst[l] = '\0';
        n += l;
    };

    if (len < 6) return false;
    if (buf[0] != RoutingDecl::kVersion) return false;

    RoutingDecl d;
    n = 1;
    const uint8_t flags = u8();
    d.routable      = (flags & 1u) != 0;
    d.systemAudio   = (flags & 2u) != 0;
    d.loopbackBuses = (flags & 4u) != 0;
    d.nIn     = u8();
    d.nOut    = u8();
    d.nDevIn  = u8();
    d.nDevOut = u8();
    if (d.nIn > kNumInPorts || d.nOut > kNumOutPorts
     || d.nDevIn > RoutingDecl::kMaxDevCh || d.nDevOut > RoutingDecl::kMaxDevCh)
        return false;

    str(d.deviceName);

    auto port = [&](RoutingPortDecl& p) {
        p.allowed  = u8();
        p.pair     = u8();
        p.kind     = u8();
        p.deviceCh = u8();
        p.loop     = u8();
        str(p.label);
    };
    for (uint8_t p = 0; p < d.nIn;  ++p) port(d.in[p]);
    for (uint8_t p = 0; p < d.nOut; ++p) port(d.out[p]);
    for (uint8_t c = 0; c < d.nDevIn;  ++c) str(d.devInName[c]);
    for (uint8_t c = 0; c < d.nDevOut; ++c) str(d.devOutName[c]);

    // Trailing bytes are as suspect as missing ones: they mean the peer wrote a layout this reader
    // does not know, and the fields already parsed may not mean what they appear to.
    if (bad || n != len) return false;

    out = d;
    return true;
}

// ── The provider seam ───────────────────────────────────────────────────────────────────────────
// A host that offers routing registers one of these with its ControlServer. A host that does not
// (the Bela today) registers nothing, and the sentinel answers an empty declaration — which is
// exactly AC2: the routing page is absent because the host declared nothing routable, and story 7.9
// makes it appear by registering a provider here rather than by touching the SPA.
//
// Called on the ControlServer's non-RT socket thread, NEVER on the audio thread. An implementation
// may therefore lock; it must not block for long, since it stalls one control request.
class IRoutingProvider {
public:
    virtual ~IRoutingProvider() = default;
    virtual void declareRouting(RoutingDecl& out) noexcept = 0;

    // Apply a new map. `req` is the APPLY payload (below); on return `msg` holds NUL-terminated
    // UTF-8 text: the reason on refusal, or zero or more '\n'-separated warnings on acceptance.
    // Returns true iff the map was applied.
    //
    // ─── APPLY payload (bridge → engine, after the 0xFFF8 frame) ───────────────────────────────
    //   u8   nIn                            MUST equal this engine's kNumInPorts
    //   u8   nOut                           MUST equal this engine's kNumOutPorts
    //   nIn  × { u8 kind, u8 deviceCh, u8 loop }     kind = SrcKind ordinal
    //   nOut × { u8 kind, u8 deviceCh, u8 loop }     kind = DstKind ordinal
    //
    // Fixed-shape and whole-map: there is no partial update, because a channel map is only
    // meaningful as a whole (the null-PAIR rule means one port's route changes another port's
    // audibility). The counts are sent and checked rather than assumed, so a bridge built against a
    // different engine is refused instead of silently misapplied.
    //
    //   REPLY: [u8 ok][u16 textLen LE][textLen bytes UTF-8]
    virtual bool applyRouting(const uint8_t* req, unsigned len,
                              char* msg, unsigned msgCap) noexcept = 0;
};

/// Size of an APPLY payload for this engine's port vocabulary — the only length the host accepts.
static constexpr unsigned kRoutingApplyBytes =
    2u + 3u * ((unsigned)kNumInPorts + (unsigned)kNumOutPorts);

/// Cap on the reply text. Generous enough for every port to warn at once, bounded so the socket
/// thread's reply buffer stays a fixed-size stack array.
static constexpr unsigned kRoutingMsgMax = 1024;

} // namespace nxhost
