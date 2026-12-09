// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// native_routing_decl_test.cpp — Story 7.6 (routing UI in the web app), Task 2.
//
// Proves the ROUTABLE-SURFACE DECLARATION: the payload the host hands the bridge so the webapp can
// render a routing page with NO client-side knowledge of this product's ports, and so story 7.9 can
// light the page up on the Bela by answering the same sentinel instead of by editing the SPA (AC2).
//
// Why a test at this level: the declaration is the ONE artifact both AC2 and AC4 rest on. AC4 wants
// "the current device's REAL channel list, not a hardcoded one", and AC2 wants "absent because the
// host declared nothing routable", which is exactly the null-provider case below. Neither is
// observable from the SPA without a running desktop host and a real sound card, and the wire format
// is the first variable-length payload on the ControlServer protocol — so it is round-tripped here.
//
// Jobs:
//   1. No provider (the Bela, today) => routable=false, nothing else claimed. This is AC2's proof at
//      the source: the appliance declares an empty surface, and the SPA hides the page for that
//      reason alone.
//   2. A desktop provider declares the engine's port vocabulary WITH labels, allowed kinds, stereo
//      pairing and the CURRENT route of every port — enough to render with no client-side table.
//   3. The device's real channel list is what is declared, and it follows a device change (AC4).
//   4. Wire round-trip: encode -> decode is lossless for every field, including names at the length
//      cap and an empty device list.
//   5. A cap-limited buffer REFUSES to encode rather than truncating (a truncated declaration would
//      decode as a plausible-but-wrong surface, e.g. fewer channels than the device really has).
//   6. Truncated / wrong-version / garbage input is REJECTED by the decoder, so a desynced engine
//      cannot present the bridge with a half-parsed surface.
//   7. "System audio" is declared as an allowed input source only when the host says the mechanism
//      is available (story 7.8 left this gating here).
//
// Compile & run (from repo root):
//   c++ -std=c++17 -I native-preamp -I native-preamp/dsp/freeverb -I native-preamp/dsp/sampletower \
//       native-preamp/dsp/freeverb/revmodel.cpp native-preamp/dsp/freeverb/comb.cpp \
//       native-preamp/dsp/freeverb/allpass.cpp native-preamp/dsp/sampletower/AudioFile.cpp \
//       tools/regression/native_routing_decl_test.cpp -o /tmp/routingdecl && /tmp/routingdecl

#include "host/ChannelMap.h"
#include "host/Patchbay.h"
#include "host/RoutingDeclaration.h"   // the wire + the provider interface (Task 2)
#include "host/RoutingService.h"       // the concrete platform-free provider (Task 2)

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace nxhost;

static int failures = 0;
static void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok) ++failures;
}

// ── helpers ─────────────────────────────────────────────────────────────────────────────────────
static bool hasKind(uint8_t mask, SrcKind k) { return (mask & kindBit(k)) != 0; }
static bool hasKind(uint8_t mask, DstKind k) { return (mask & kindBit(k)) != 0; }

int main() {
    // ── 1. No provider: the appliance declares nothing routable ────────────────────────────────
    {
        RoutingDecl d;
        // The ControlServer path with routing_ == nullptr must produce exactly this: an empty
        // surface. Modelled here by the default-constructed POD, which is what that path sends.
        check(!d.routable,       "no provider: routable=false (the Bela's declaration — AC2)");
        check(d.nIn == 0 && d.nOut == 0, "no provider: no ports claimed");
        check(d.nDevIn == 0 && d.nDevOut == 0, "no provider: no device channels claimed");
        check(!d.systemAudio,    "no provider: system audio not offered");
        check(!d.loopbackBuses,  "no provider: internal buses not offered");

        // And it must survive the wire, because "absent" is a value the bridge has to read, not an
        // error it has to infer from a short read.
        uint8_t buf[kRoutingDeclMaxBytes];
        const unsigned n = encodeRoutingDecl(d, buf, sizeof(buf));
        check(n > 0, "no provider: the empty declaration still encodes (absence is data)");
        RoutingDecl r;
        check(decodeRoutingDecl(buf, n, r) && !r.routable,
              "no provider: decodes back as routable=false");
    }

    // ── 2. A desktop provider declares the whole port vocabulary ────────────────────────────────
    Patchbay pb;
    RoutingService svc;
    {
        pb.setMap(ChannelMap::desktopDefault(2));
        svc.attach(&pb);
        svc.setSystemAudioAvailable(false);
        const char* inN[]  = { "Mic 1", "Mic 2" };
        const char* outN[] = { "Main L", "Main R" };
        svc.setDevice("Scarlett 2i2", 2, 2, inN, outN);

        RoutingDecl d;
        svc.declareRouting(d);

        check(d.routable, "desktop: routable=true");
        check(d.nIn == kNumInPorts && d.nOut == kNumOutPorts,
              "desktop: every engine port is declared (10 in / 8 out)");
        check(d.loopbackBuses, "desktop: the two internal FX buses are offered");

        // Labels: the UI must not own a table of these (AC2 — 7.9 changes labels via the payload).
        check(std::strcmp(d.in[IN_A_L].label, "Input A L") == 0, "desktop: input label from payload");
        check(std::strcmp(d.in[IN_FXB_RET_R].label, "FX B return R") == 0,
              "desktop: FX return label from payload");
        check(std::strcmp(d.out[OUT_MASTER_L].label, "Master out L") == 0,
              "desktop: output label from payload");
        bool allLabelled = true;
        for (uint8_t p = 0; p < d.nIn;  ++p) if (d.in[p].label[0]  == '\0') allLabelled = false;
        for (uint8_t p = 0; p < d.nOut; ++p) if (d.out[p].label[0] == '\0') allLabelled = false;
        check(allLabelled, "desktop: no port is declared without a label");

        // Allowed kinds, per direction.
        check(hasKind(d.in[IN_A_L].allowed, SrcKind::Silence)
           && hasKind(d.in[IN_A_L].allowed, SrcKind::Device)
           && hasKind(d.in[IN_A_L].allowed, SrcKind::Loopback),
              "desktop: an input allows silence/device/loopback");
        check(hasKind(d.out[OUT_MASTER_L].allowed, DstKind::None)
           && hasKind(d.out[OUT_MASTER_L].allowed, DstKind::Device)
           && hasKind(d.out[OUT_MASTER_L].allowed, DstKind::Loopback),
              "desktop: an output allows none/device/loopback");

        // Stereo pairing — the UI needs it to refuse a half-routed stage (the null-pair contract),
        // and it cannot derive it without knowing this product's ports.
        check(d.in[IN_A_L].pair == IN_A_R && d.in[IN_A_R].pair == IN_A_L,
              "desktop: Input A is declared as a stereo pair");
        check(d.in[IN_C].pair == RoutingDecl::kNoPair && d.in[IN_D].pair == RoutingDecl::kNoPair,
              "desktop: inputs C and D are declared MONO (not a pair)");
        check(d.out[OUT_FXA_SEND_L].pair == OUT_FXA_SEND_R,
              "desktop: the FX A send is declared as a stereo pair");

        // The CURRENT route of every port, so the page renders state instead of guessing it.
        check(d.in[IN_A_L].kind == (uint8_t)SrcKind::Device && d.in[IN_A_L].deviceCh == 0,
              "desktop: current route reported — Input A L <- device 0");
        check(d.in[IN_FXA_RET_L].kind == (uint8_t)SrcKind::Loopback
           && d.in[IN_FXA_RET_L].loop == (uint8_t)LOOP_A,
              "desktop: current route reported — FX A return <- internal bus A");
        check(d.in[IN_B_L].kind == (uint8_t)SrcKind::Silence,
              "desktop: current route reported — Input B silent");
        check(d.out[OUT_MASTER_R].kind == (uint8_t)DstKind::Device && d.out[OUT_MASTER_R].deviceCh == 1,
              "desktop: current route reported — master R -> device 1");
        check(d.out[OUT_BOOTH_L].kind == (uint8_t)DstKind::None,
              "desktop: current route reported — booth unrouted");
    }

    // ── 3. The REAL device channel list, and it follows a device change (AC4) ────────────────────
    {
        RoutingDecl d;
        svc.declareRouting(d);
        check(d.nDevIn == 2 && d.nDevOut == 2, "device: the real channel COUNT is declared");
        check(std::strcmp(d.devInName[0], "Mic 1") == 0
           && std::strcmp(d.devOutName[1], "Main R") == 0,
              "device: the real channel NAMES are declared");
        check(std::strcmp(d.deviceName, "Scarlett 2i2") == 0, "device: the device name is declared");

        // Switch device — the payload must follow, which is the whole reason this is a live query
        // and not a spawn-time env var.
        const char* inN[]  = { "In 1", "In 2", "In 3", "In 4", "In 5", "In 6" };
        const char* outN[] = { "Out 1", "Out 2" };
        svc.setDevice("Fireface 6", 6, 2, inN, outN);
        RoutingDecl d2;
        svc.declareRouting(d2);
        check(d2.nDevIn == 6 && d2.nDevOut == 2, "device: a device change changes the channel list");
        check(std::strcmp(d2.devInName[5], "In 6") == 0, "device: the new names are declared");
        check(std::strcmp(d2.deviceName, "Fireface 6") == 0, "device: the new device name is declared");

        // No device at all (nothing selected / device failed to open) is a legal declaration: the
        // surface is still routable, there is simply nothing to route TO.
        svc.setDevice("", 0, 0, nullptr, nullptr);
        RoutingDecl d3;
        svc.declareRouting(d3);
        check(d3.routable && d3.nDevIn == 0 && d3.nDevOut == 0,
              "device: no device => routable with an empty channel list (not an error)");
    }

    // ── 4. Wire round-trip is lossless ──────────────────────────────────────────────────────────
    {
        // A name at the length cap, and one that exceeds it (must be truncated to the cap, not
        // overflow — a device name is OS-supplied and unbounded).
        std::string capName(RoutingDecl::kMaxName, 'X');
        std::string tooLong(RoutingDecl::kMaxName + 40, 'Y');
        const char* inN[]  = { capName.c_str(), tooLong.c_str() };
        const char* outN[] = { "o", "" };
        svc.setDevice(tooLong.c_str(), 2, 2, inN, outN);
        svc.setSystemAudioAvailable(true);

        RoutingDecl d;
        svc.declareRouting(d);

        uint8_t buf[kRoutingDeclMaxBytes];
        const unsigned n = encodeRoutingDecl(d, buf, sizeof(buf));
        check(n > 0 && n <= kRoutingDeclMaxBytes, "wire: encodes within the declared maximum");

        RoutingDecl r;
        check(decodeRoutingDecl(buf, n, r), "wire: decodes");

        bool same = r.routable == d.routable
                 && r.systemAudio == d.systemAudio
                 && r.loopbackBuses == d.loopbackBuses
                 && r.nIn == d.nIn && r.nOut == d.nOut
                 && r.nDevIn == d.nDevIn && r.nDevOut == d.nDevOut
                 && std::strcmp(r.deviceName, d.deviceName) == 0;
        for (uint8_t p = 0; p < d.nIn; ++p)
            same = same && std::strcmp(r.in[p].label, d.in[p].label) == 0
                        && r.in[p].allowed == d.in[p].allowed && r.in[p].pair == d.in[p].pair
                        && r.in[p].kind == d.in[p].kind && r.in[p].deviceCh == d.in[p].deviceCh
                        && r.in[p].loop == d.in[p].loop;
        for (uint8_t p = 0; p < d.nOut; ++p)
            same = same && std::strcmp(r.out[p].label, d.out[p].label) == 0
                        && r.out[p].allowed == d.out[p].allowed && r.out[p].pair == d.out[p].pair
                        && r.out[p].kind == d.out[p].kind && r.out[p].deviceCh == d.out[p].deviceCh
                        && r.out[p].loop == d.out[p].loop;
        for (uint8_t c = 0; c < d.nDevIn;  ++c)
            same = same && std::strcmp(r.devInName[c],  d.devInName[c])  == 0;
        for (uint8_t c = 0; c < d.nDevOut; ++c)
            same = same && std::strcmp(r.devOutName[c], d.devOutName[c]) == 0;
        check(same, "wire: round-trip is lossless for every field");

        check(std::strlen(d.devInName[0]) == RoutingDecl::kMaxName,
              "wire: a name at the cap survives whole");
        check(std::strlen(d.devInName[1]) == RoutingDecl::kMaxName,
              "wire: an over-long name is truncated to the cap, never overflowed");
        check(d.devOutName[1][0] == '\0', "wire: an empty channel name stays empty");
    }

    // ── 5. A too-small buffer refuses rather than truncating ─────────────────────────────────────
    {
        RoutingDecl d;
        svc.declareRouting(d);
        uint8_t small[8];
        check(encodeRoutingDecl(d, small, sizeof(small)) == 0,
              "cap: a buffer too small returns 0 (refuses) instead of writing a partial surface");
        uint8_t zero[1];
        check(encodeRoutingDecl(d, zero, 0) == 0, "cap: a zero-length buffer refuses");
    }

    // ── 6. A corrupt payload is rejected, not half-parsed ───────────────────────────────────────
    {
        RoutingDecl d;
        svc.declareRouting(d);
        uint8_t buf[kRoutingDeclMaxBytes];
        const unsigned n = encodeRoutingDecl(d, buf, sizeof(buf));

        RoutingDecl r;
        check(!decodeRoutingDecl(buf, 0, r), "decode: empty input rejected");
        check(!decodeRoutingDecl(buf, n - 1, r), "decode: a payload one byte short is rejected");
        check(!decodeRoutingDecl(buf, 3, r), "decode: a header-only payload is rejected");

        std::vector<uint8_t> bad(buf, buf + n);
        bad[0] = 99;   // version
        check(!decodeRoutingDecl(bad.data(), n, r), "decode: an unknown version is rejected");

        // A port count beyond the engine's vocabulary must be refused, not trusted into an
        // out-of-bounds write.
        std::vector<uint8_t> over(buf, buf + n);
        over[2] = (uint8_t)(kNumInPorts + 5);
        check(!decodeRoutingDecl(over.data(), n, r), "decode: an impossible input-port count is rejected");
        std::vector<uint8_t> overDev(buf, buf + n);
        overDev[4] = (uint8_t)(RoutingDecl::kMaxDevCh + 1);
        check(!decodeRoutingDecl(overDev.data(), n, r),
              "decode: a device-channel count above the ceiling is rejected");
    }

    // ── 7. "System audio" is declared only when the host has the mechanism (story 7.8) ──────────
    {
        svc.setSystemAudioAvailable(false);
        RoutingDecl off;
        svc.declareRouting(off);
        check(!off.systemAudio, "sysaudio: not declared when unavailable");
        bool anyAllowed = false;
        for (uint8_t p = 0; p < off.nIn; ++p)
            if (hasKind(off.in[p].allowed, SrcKind::SystemLoopback)) anyAllowed = true;
        check(!anyAllowed, "sysaudio: not offered as a source on ANY input when unavailable");

        svc.setSystemAudioAvailable(true);
        RoutingDecl on;
        svc.declareRouting(on);
        check(on.systemAudio, "sysaudio: declared when available");
        check(hasKind(on.in[IN_A_L].allowed, SrcKind::SystemLoopback),
              "sysaudio: offered as a source when available");
    }

    // ── 7b. APPLY: the write path (Task 3) ──────────────────────────────────────────────────────
    // The UI's POST arrives here as a fixed-shape payload. Every rule below mirrors the discipline
    // patchbay.json's loader already enforces (MainComponent::loadChannelMap): a bad field is
    // REFUSED and reported, never coerced into channel 0 or a silent LOOP_NONE. The difference is
    // that a file's mistakes are the operator's own, while a rejected API call has to say why.
    {
        svc.attach(&pb);
        const char* inN[]  = { "In 1", "In 2" };
        const char* outN[] = { "Out 1", "Out 2" };
        svc.setDevice("Apply Test", 2, 2, inN, outN);

        // The persisted map is captured instead of written, so persistence is asserted without a
        // filesystem (the whole reason the service is platform-free).
        int persisted = 0;
        ChannelMap lastPersisted{};
        svc.setPersist([&](const ChannelMap& m) { ++persisted; lastPersisted = m; });

        // Build a valid request: Input A from device 1/0 (swapped), master out to device 0/1,
        // everything else left as-is.
        auto buildReq = [](const ChannelMap& m) {
            std::vector<uint8_t> r;
            r.push_back((uint8_t)kNumInPorts);
            r.push_back((uint8_t)kNumOutPorts);
            for (uint8_t p = 0; p < kNumInPorts; ++p) {
                r.push_back((uint8_t)m.in[p].kind);
                r.push_back(m.in[p].deviceCh);
                r.push_back((uint8_t)m.in[p].loop);
            }
            for (uint8_t p = 0; p < kNumOutPorts; ++p) {
                r.push_back((uint8_t)m.out[p].kind);
                r.push_back(m.out[p].deviceCh);
                r.push_back((uint8_t)m.out[p].loop);
            }
            return r;
        };

        ChannelMap want = ChannelMap::desktopDefault(2);
        want.in[IN_A_L] = InRoute{ SrcKind::Device, 1, LOOP_NONE };   // swap A's channels
        want.in[IN_A_R] = InRoute{ SrcKind::Device, 0, LOOP_NONE };
        std::vector<uint8_t> req = buildReq(want);

        char msg[256] = {};
        bool ok = svc.applyRouting(req.data(), (unsigned)req.size(), msg, sizeof(msg));
        check(ok, "apply: a valid map is accepted");
        check(persisted == 1, "apply: an accepted map is persisted exactly once");
        check(pb.map().in[IN_A_L].deviceCh == 1 && pb.map().in[IN_A_R].deviceCh == 0,
              "apply: the accepted map reaches the patchbay (via setMap, so at a block boundary)");
        check(lastPersisted.in[IN_A_L].deviceCh == 1,
              "apply: what is persisted is what was applied");
        check(msg[0] == '\0', "apply: a clean map produces no warnings");

        // A device channel the CURRENT device does not have is a WARNING, not a refusal: the map is
        // device-global config that outlives any one interface, and the patchbay already degrades an
        // out-of-range channel to silence. Refusing would make a 6-channel map unsettable while a
        // 2-channel card is plugged in.
        ChannelMap beyond = want;
        beyond.in[IN_B_L] = InRoute{ SrcKind::Device, 9, LOOP_NONE };
        req = buildReq(beyond);
        msg[0] = '\0';
        ok = svc.applyRouting(req.data(), (unsigned)req.size(), msg, sizeof(msg));
        check(ok, "apply: a channel beyond the current device is accepted");
        check(msg[0] != '\0', "apply: ...but it is reported as a warning");
        check(std::string(msg).find("Input B L") != std::string::npos,
              "apply: the warning names the port, not just the channel");

        // A half-routed stereo stage is legal and silences the WHOLE stage (the null-pair contract).
        // Warn — the UI prevents it at input time, but the API must not pretend it did not happen.
        ChannelMap half = want;
        half.out[OUT_BOOTH_L] = OutRoute{ DstKind::Device, 0, LOOP_NONE };
        half.out[OUT_BOOTH_R] = OutRoute{ DstKind::None,   0, LOOP_NONE };
        req = buildReq(half);
        msg[0] = '\0';
        ok = svc.applyRouting(req.data(), (unsigned)req.size(), msg, sizeof(msg));
        check(ok && msg[0] != '\0', "apply: a half-routed stage is accepted with a warning");
        check(std::string(msg).find("Booth") != std::string::npos,
              "apply: the half-routed warning names the stage");

        // ── Refusals. Each one keeps the CURRENT map, which is asserted, because "rejected but
        // applied anyway" is the failure mode that matters.
        const int persistedBefore = persisted;
        const uint8_t chBefore = pb.map().in[IN_A_L].deviceCh;
        auto refuses = [&](std::vector<uint8_t> bad, const char* what) {
            char m[256] = {};
            const bool accepted = svc.applyRouting(bad.data(), (unsigned)bad.size(), m, sizeof(m));
            check(!accepted, std::string("apply refuses: ") + what);
            check(m[0] != '\0', std::string("apply refuses with a reason: ") + what);
        };

        std::vector<uint8_t> bad = buildReq(want);
        bad[0] = (uint8_t)(kNumInPorts - 1);
        refuses(bad, "an input-port count that is not the engine's");
        bad = buildReq(want);
        bad[1] = (uint8_t)(kNumOutPorts + 1);
        refuses(bad, "an output-port count that is not the engine's");
        bad = buildReq(want);
        bad.pop_back();
        refuses(bad, "a truncated payload");
        bad = buildReq(want);
        bad.push_back(0);
        refuses(bad, "trailing bytes");
        bad = buildReq(want);
        bad[2] = 9;    // input 0 kind
        refuses(bad, "an unknown source kind");
        bad = buildReq(want);
        bad[2 + kNumInPorts * 3] = 9;   // output 0 kind
        refuses(bad, "an unknown destination kind");
        bad = buildReq(want);
        bad[2] = (uint8_t)SrcKind::Device; bad[3] = 200;
        refuses(bad, "a device channel beyond the addressable ceiling");
        bad = buildReq(want);
        bad[2] = (uint8_t)SrcKind::Loopback; bad[4] = 0;
        refuses(bad, "a loopback route with no bus");
        bad = buildReq(want);
        bad[2] = (uint8_t)SrcKind::Loopback; bad[4] = 7;
        refuses(bad, "a loopback route with an unknown bus");

        check(persisted == persistedBefore, "apply: a refused map is NOT persisted");
        check(pb.map().in[IN_A_L].deviceCh == chBefore,
              "apply: a refused map does NOT reach the patchbay");

        // System audio must not be settable on a host where the mechanism does not exist — the same
        // gate as the declaration, on the write side, so the UI cannot be talked past.
        svc.setSystemAudioAvailable(false);
        bad = buildReq(want);
        bad[2] = (uint8_t)SrcKind::SystemLoopback;
        refuses(bad, "system audio when the host has no such mechanism");
        svc.setSystemAudioAvailable(true);
        std::vector<uint8_t> sys = buildReq(want);
        sys[2] = (uint8_t)SrcKind::SystemLoopback;
        msg[0] = '\0';
        check(svc.applyRouting(sys.data(), (unsigned)sys.size(), msg, sizeof(msg)),
              "apply: system audio IS accepted when the host has it");

        // A host that does not route refuses everything, with a reason.
        svc.attach(nullptr);
        refuses(buildReq(want), "any map at all on a host that offers no routing");
        svc.attach(&pb);
        svc.setPersist(nullptr);
    }

    // ── 8. A detached provider goes back to declaring nothing ───────────────────────────────────
    {
        svc.attach(nullptr);
        RoutingDecl d;
        svc.declareRouting(d);
        check(!d.routable && d.nIn == 0 && d.nOut == 0,
              "detach: with no patchbay the surface is not routable (a host without one declares none)");
    }

    std::printf("\n%s — %d failure(s)\n", failures == 0 ? "ALL PASS" : "FAILURES", failures);
    return failures == 0 ? 0 : 1;
}
