// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// native_control_server_test.cpp — story 7.2, Task 5.
//
// Exercises the ControlServer POSIX socket path end-to-end through the nxsock::
// shim: bind/listen/accept/recv/send + a clean stop()/join. Verifies the wire
// protocol is unchanged by the shim refactor:
//   * a 0xFFFF snapshot request returns [u16 count][count × 6B] with
//     count == kParamCount and the right total size;
//   * a 6-byte write frame {id, norm} reaches the SPSC queue and, after
//     drainParams(), is reflected in a subsequent snapshot;
//   * stop() unblocks accept() and joins within a bounded time.
//
// This is the platform path that macOS/Linux/Bela use. Story 7.4 makes the SAME test run on
// Windows too: the loopback client below is Winsock-vs-POSIX behind a thin `#if`, so the Winsock
// ControlServer path (bind/listen/accept/recv/send + stop()/join) is exercised at RUNTIME on
// Windows, not merely compiled. Build it with tools/regression/win-tests/CMakeLists.txt.

#include <cstdio>
#include <cstdint>
#include <cstring>
#include <cmath>
#include <chrono>
#include <thread>
#include <vector>
#include <string>

#include "../../native-preamp/InputCore.h"
#include "../../native-preamp/host/Patchbay.h"          // story 7.6: a real map to declare
#include "../../native-preamp/host/RoutingService.h"     // story 7.6: the provider under test
#include "../../native-preamp/ControlServer.h"   // On Windows this pulls in <winsock2.h>/<ws2tcpip.h>
                                                 // with WIN32_LEAN_AND_MEAN/NOMINMAX/NOGDI set BEFORE
                                                 // the DSP headers — otherwise wingdi's ALTERNATE (and
                                                 // the min/max macros) collide with DSP enum members.
                                                 // Reuse that proven setup; do NOT include winsock
                                                 // ourselves (order-fragile).

#if defined(_WIN32)
 #pragma comment(lib, "ws2_32.lib")
 using sockfd_t = SOCKET;
 static const sockfd_t kBadSock = INVALID_SOCKET;
 static void closeSock(sockfd_t s) { ::closesocket(s); }
#else
 #include <sys/socket.h>
 #include <netinet/in.h>
 #include <arpa/inet.h>
 #include <unistd.h>
 using sockfd_t = int;
 static const sockfd_t kBadSock = -1;
 static void closeSock(sockfd_t s) { ::close(s); }
#endif

static int g_failures = 0;
static void check(bool cond, const char* msg) {
    std::printf("  [%s] %s\n", cond ? "PASS" : "FAIL", msg);
    if (!cond) ++g_failures;
}

// Connect a loopback client to 127.0.0.1:port, retrying briefly while the
// server thread finishes binding. Returns a connected socket or kBadSock.
static sockfd_t connectClient(uint16_t port) {
    for (int attempt = 0; attempt < 50; ++attempt) {
        sockfd_t fd = ::socket(AF_INET, SOCK_STREAM, 0);
        if (fd == kBadSock) return kBadSock;
        struct sockaddr_in a;
        std::memset(&a, 0, sizeof(a));
        a.sin_family      = AF_INET;
        a.sin_port        = htons(port);
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (::connect(fd, reinterpret_cast<struct sockaddr*>(&a), sizeof(a)) == 0)
            return fd;
        closeSock(fd);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return kBadSock;
}

static bool sendAll(sockfd_t fd, const void* buf, size_t n) {
    const char* p = static_cast<const char*>(buf);
    size_t sent = 0;
    while (sent < n) {
        int k = ::send(fd, p + sent, (int)(n - sent), 0);
        if (k <= 0) return false;
        sent += (size_t)k;
    }
    return true;
}

static bool recvAll(sockfd_t fd, void* buf, size_t n) {
    char* p = static_cast<char*>(buf);
    size_t got = 0;
    while (got < n) {
        int k = ::recv(fd, p + got, (int)(n - got), 0);
        if (k <= 0) return false;
        got += (size_t)k;
    }
    return true;
}

int main() {
   #if defined(_WIN32)
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        std::printf("native_control_server_test: WSAStartup failed\n");
        return 1;
    }
    // Private meter segment so this test never disturbs a real engine.
    _putenv("NEXUS_METERS_NAME=Local\\nexus-meters-ctltest");
   #else
    // Private meter segment so this test never disturbs a real engine.
    ::setenv("NEXUS_METERS_NAME", "/nexus-meters-ctltest", 1);
   #endif

    InputCore core;
    core.setSampleRate(48000.f);
    core.applyDefaults();

    ControlServer srv;
   #if defined(_WIN32)
    std::printf("=== ControlServer Winsock loopback (story 7.4 runtime) ===\n");
   #else
    std::printf("=== ControlServer POSIX loopback (story 7.2) ===\n");
   #endif

    check(srv.start(core), "start() opened the listening socket");

    sockfd_t fd = connectClient(ControlServer::kPort);
    check(fd != kBadSock, "client connected to 127.0.0.1:51099");
    if (fd == kBadSock) { srv.stop(); std::printf("=== ABORT (no connection) ===\n"); return 1; }

    // ── 0xFFFF snapshot request → dump response ─────────────────────────────
    {
        uint8_t req[6];
        uint16_t id = 0xFFFFu; float v = 0.f;
        std::memcpy(req, &id, 2); std::memcpy(req + 2, &v, 4);
        check(sendAll(fd, req, 6), "sent 0xFFFF snapshot request");

        uint8_t countLE[2];
        check(recvAll(fd, countLE, 2), "read dump count header");
        uint16_t count = (uint16_t)(countLE[0] | (countLE[1] << 8));
        check(count == ControlServer::kParamCount, "dump count == kParamCount");

        std::vector<uint8_t> body((size_t)count * 6u);
        check(recvAll(fd, body.data(), body.size()), "read all dump frames");
        // First entry id must be 0 and monotonic — spot-check the first two ids.
        uint16_t id0, id1;
        std::memcpy(&id0, body.data(), 2);
        std::memcpy(&id1, body.data() + 6, 2);
        check(id0 == 0 && id1 == 1, "dump ids start 0,1 (monotonic)");
    }

    // ── 0xFFF9 routable-surface declaration (story 7.6, Task 2) ─────────────
    // Two cases on the ONE socket, because the difference between them is AC2:
    //   * with no provider registered — the appliance's state — the reply is a well-formed
    //     declaration saying routable=false. The bridge must read "nothing routable" as a VALUE,
    //     not infer it from a timeout, or an engine that is merely slow reads as an engine with
    //     no routing.
    //   * with a provider registered, the same sentinel returns the real surface. Registering it
    //     AFTER start() is deliberate: the desktop host learns its device after the server is up.
    {
        auto queryDecl = [&](nxhost::RoutingDecl& out, const char* tag) -> bool {
            uint8_t req[6];
            uint16_t id = 0xFFF9u; float v = 0.f;
            std::memcpy(req, &id, 2); std::memcpy(req + 2, &v, 4);
            if (!sendAll(fd, req, 6)) { check(false, tag); return false; }
            uint8_t lenLE[2];
            if (!recvAll(fd, lenLE, 2)) { check(false, tag); return false; }
            const uint16_t len = (uint16_t)(lenLE[0] | (lenLE[1] << 8));
            if (len == 0 || len > nxhost::kRoutingDeclMaxBytes) { check(false, tag); return false; }
            std::vector<uint8_t> body(len);
            if (!recvAll(fd, body.data(), body.size())) { check(false, tag); return false; }
            return nxhost::decodeRoutingDecl(body.data(), len, out);
        };

        nxhost::RoutingDecl none;
        check(queryDecl(none, "0xFFF9 replied with a decodable declaration (no provider)"),
              "0xFFF9 replied with a decodable declaration (no provider)");
        check(!none.routable, "no provider => routable=false on the wire (AC2: the Bela's answer)");
        check(none.nIn == 0 && none.nOut == 0, "no provider => no ports on the wire");

        nxhost::Patchbay pb;
        pb.setMap(nxhost::ChannelMap::desktopDefault(2));
        nxhost::RoutingService svc;
        svc.attach(&pb);
        const char* inN[]  = { "In 1", "In 2" };
        const char* outN[] = { "Out 1", "Out 2" };
        svc.setDevice("Test Device", 2, 2, inN, outN);
        srv.setRoutingProvider(&svc);

        nxhost::RoutingDecl decl;
        check(queryDecl(decl, "0xFFF9 replied with a decodable declaration (provider)"),
              "0xFFF9 replied with a decodable declaration (provider)");
        check(decl.routable, "provider => routable=true on the wire");
        check(decl.nIn == nxhost::kNumInPorts && decl.nOut == nxhost::kNumOutPorts,
              "provider => the full port vocabulary crosses the wire");
        check(std::strcmp(decl.deviceName, "Test Device") == 0,
              "provider => the device name crosses the wire");
        check(decl.nDevIn == 2 && std::strcmp(decl.devInName[1], "In 2") == 0,
              "provider => the real device channel list crosses the wire (AC4)");
        check(decl.in[nxhost::IN_A_L].kind == (uint8_t)nxhost::SrcKind::Device
           && decl.in[nxhost::IN_A_L].deviceCh == 0,
              "provider => the CURRENT route crosses the wire");

        // The stream must still be framed after a variable-length reply: the next request has to
        // work. This is the risk the length prefix exists to remove, so it is asserted, not assumed.
        uint8_t req[6]; uint16_t sid = 0xFFFFu; float z = 0.f;
        std::memcpy(req, &sid, 2); std::memcpy(req + 2, &z, 4);
        sendAll(fd, req, 6);
        uint8_t countLE[2];
        check(recvAll(fd, countLE, 2), "the socket is still framed after a variable-length reply");
        const uint16_t count = (uint16_t)(countLE[0] | (countLE[1] << 8));
        check(count == ControlServer::kParamCount, "a following 0xFFFF snapshot is intact");
        std::vector<uint8_t> body((size_t)count * 6u);
        recvAll(fd, body.data(), body.size());

        // ── 0xFFF8 apply: the first request on this protocol that carries a BODY ──────────────
        // The framing risk is the whole point of these assertions: the payload length rides in the
        // frame's value field, so a reader that got it wrong would consume the body as param writes
        // (silently moving whatever params those bytes happen to name) or would leave it in the
        // stream to corrupt the next request. Both are asserted against.
        {
            auto applyMap = [&](const nxhost::ChannelMap& m, bool& ok, std::string& text) -> bool {
                std::vector<uint8_t> body;
                body.push_back((uint8_t) nxhost::kNumInPorts);
                body.push_back((uint8_t) nxhost::kNumOutPorts);
                for (uint8_t p = 0; p < nxhost::kNumInPorts; ++p) {
                    body.push_back((uint8_t) m.in[p].kind);
                    body.push_back(m.in[p].deviceCh);
                    body.push_back((uint8_t) m.in[p].loop);
                }
                for (uint8_t p = 0; p < nxhost::kNumOutPorts; ++p) {
                    body.push_back((uint8_t) m.out[p].kind);
                    body.push_back(m.out[p].deviceCh);
                    body.push_back((uint8_t) m.out[p].loop);
                }
                uint8_t req[6];
                uint16_t id = 0xFFF8u;
                float len = (float) body.size();
                std::memcpy(req, &id, 2); std::memcpy(req + 2, &len, 4);
                if (!sendAll(fd, req, 6)) return false;
                if (!sendAll(fd, body.data(), body.size())) return false;
                // Reply framing (Story 7.6 review fix): [u16 len][ok][u16 tlen][text] — the SAME
                // [u16 len][body] shape sendRoutingDecl uses, so the bridge's generic reader frames it.
                uint8_t lenLE[2];
                if (!recvAll(fd, lenLE, 2)) return false;
                const uint16_t blobLen = (uint16_t)(lenLE[0] | (lenLE[1] << 8));
                uint8_t hdr[3];
                if (!recvAll(fd, hdr, 3)) return false;
                ok = hdr[0] != 0;
                const uint16_t tlen = (uint16_t)(hdr[1] | (hdr[2] << 8));
                if (blobLen != (uint16_t)(3u + tlen)) return false;  // outer len must frame the whole body
                text.assign(tlen, '\0');
                if (tlen && !recvAll(fd, (uint8_t*) &text[0], tlen)) return false;
                return true;
            };

            nxhost::ChannelMap want = nxhost::ChannelMap::desktopDefault(2);
            want.in[nxhost::IN_A_L] = nxhost::InRoute{ nxhost::SrcKind::Device, 1, nxhost::LOOP_NONE };
            bool ok = false; std::string text;
            check(applyMap(want, ok, text), "0xFFF8 round-tripped an apply request with a body");
            check(ok, "0xFFF8 accepted a valid map");
            check(pb.map().in[nxhost::IN_A_L].deviceCh == 1,
                  "0xFFF8 reached the patchbay through the socket");

            // A refusal must still ARRIVE as a refusal with a reason — the bridge answers its POST
            // with this text, so an empty reply would leave the operator with nothing to act on.
            nxhost::ChannelMap bad = want;
            bad.in[nxhost::IN_B_L] = nxhost::InRoute{ (nxhost::SrcKind) 9, 0, nxhost::LOOP_NONE };
            ok = true; text.clear();
            check(applyMap(bad, ok, text), "0xFFF8 answered an invalid map");
            check(!ok, "0xFFF8 refused an invalid map");
            check(!text.empty(), "0xFFF8 refusal carries a reason");
            check(pb.map().in[nxhost::IN_B_L].kind != (nxhost::SrcKind) 9,
                  "0xFFF8 refusal did not reach the patchbay");

            // The body must be fully consumed: a param write sent right after must still land, and
            // the following snapshot must still be intact.
            const uint16_t pid = (uint16_t) ParamId::MASTER_GAIN;
            const float pv = 0.6f;
            uint8_t pf[6];
            std::memcpy(pf, &pid, 2); std::memcpy(pf + 2, &pv, 4);
            sendAll(fd, pf, 6);
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            core.drainParams();
            uint8_t sreq[6]; uint16_t sid = 0xFFFFu; float z = 0.f;
            std::memcpy(sreq, &sid, 2); std::memcpy(sreq + 2, &z, 4);
            sendAll(fd, sreq, 6);
            uint8_t cnt[2];
            check(recvAll(fd, cnt, 2), "the socket is still framed after an apply WITH a body");
            const uint16_t c2 = (uint16_t)(cnt[0] | (cnt[1] << 8));
            std::vector<uint8_t> sbody((size_t) c2 * 6u);
            recvAll(fd, sbody.data(), sbody.size());
            float got = -1.f;
            for (uint16_t i = 0; i < c2; ++i) {
                uint16_t eid; std::memcpy(&eid, sbody.data() + i * 6, 2);
                if (eid == pid) { std::memcpy(&got, sbody.data() + i * 6 + 2, 4); break; }
            }
            check(std::fabs(got - pv) < 1e-4f,
                  "a param write after an apply body still lands (the body was consumed exactly)");
        }

        srv.setRoutingProvider(nullptr);   // do not outlive svc/pb (both scope-local)
    }

    // ── write frame reaches the queue and is applied ────────────────────────
    // Pick a param whose default is not 0.5 so the change is unambiguous.
    const uint16_t testId = (uint16_t)ParamId::MASTER_GAIN;
    const float    before = InputCore::defaultNorm(ParamId::MASTER_GAIN);
    const float    target = (std::fabs(before - 0.25f) > 0.01f) ? 0.25f : 0.75f;
    {
        uint8_t frame[6];
        std::memcpy(frame, &testId, 2); std::memcpy(frame + 2, &target, 4);
        check(sendAll(fd, frame, 6), "sent a write frame {MASTER_GAIN, target}");

        // Give the socket thread time to recv + enqueue, then drain as the SPSC
        // consumer (the test thread stands in for the RT audio thread here).
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        core.drainParams();

        // Read it back via a fresh snapshot.
        uint8_t req[6]; uint16_t id = 0xFFFFu; float z = 0.f;
        std::memcpy(req, &id, 2); std::memcpy(req + 2, &z, 4);
        sendAll(fd, req, 6);
        uint8_t countLE[2]; recvAll(fd, countLE, 2);
        uint16_t count = (uint16_t)(countLE[0] | (countLE[1] << 8));
        std::vector<uint8_t> body((size_t)count * 6u);
        recvAll(fd, body.data(), body.size());
        float got = -1.f;
        for (uint16_t i = 0; i < count; ++i) {
            uint16_t eid; std::memcpy(&eid, body.data() + i * 6, 2);
            if (eid == testId) { std::memcpy(&got, body.data() + i * 6 + 2, 4); break; }
        }
        std::printf("  [dbg] MASTER_GAIN: before=%.4f target=%.4f readback=%.4f\n", before, target, got);
        check(std::fabs(got - target) < 1e-4f, "write frame applied and reflected in snapshot");
    }

    closeSock(fd);

    // ── A client that vanishes mid-reply must not KILL THE ENGINE ───────────
    // Found on the device, 2026-07-28. The engine died silently — no segfault, no OOM, nothing in
    // dmesg — while answering a request whose peer had already gone. Cause: `nxsock::sendN` calls
    // `::send(..., 0)` and nothing installs a SIGPIPE handler, so writing to a closed peer raises
    // SIGPIPE, whose DEFAULT DISPOSITION IS TO TERMINATE THE PROCESS.
    //
    // This is not specific to any one sentinel — `sendDump` (0xFFFF/0xFFFE) and `sendSamplerStatus`
    // (0xFFFA) have always had it. It stayed latent because the only client is the bridge and it does
    // not normally vanish mid-request. But `stop-bridge.sh` and `start-bridge-native.sh` are ROUTINE
    // operations, and a bridge killed while the engine is mid-dump takes the audio down with it. Story
    // 7.6 makes it far more reachable: the bridge now queries 0xFFF9 on a 1 s cadence rather than only
    // twice per connection.
    //
    // SO_LINGER{1,0} makes the close send an RST instead of a FIN, so the server's next write is a
    // guaranteed EPIPE rather than a race.
    {
        bool survived = true;
        for (int attempt = 0; attempt < 12 && survived; ++attempt) {
            sockfd_t v = connectClient(ControlServer::kPort);
            if (v == kBadSock) { check(false, "reconnect for the vanishing-client probe"); break; }
           #if !defined(_WIN32)
            struct linger lg; lg.l_onoff = 1; lg.l_linger = 0;
            ::setsockopt(v, SOL_SOCKET, SO_LINGER, &lg, sizeof(lg));
           #endif
            // Ask for a big reply (the ~1.3 kB param dump), then vanish without reading a byte.
            uint8_t req[6];
            const uint16_t id = (attempt % 2) ? 0xFFF9u : 0xFFFFu;   // both reply-writing paths
            float z = 0.f;
            std::memcpy(req, &id, 2); std::memcpy(req + 2, &z, 4);
            sendAll(v, req, 6);
            closeSock(v);                      // RST — the server is now writing into a dead socket
            std::this_thread::sleep_for(std::chrono::milliseconds(25));

            // The ONLY thing that matters: is the server still there?
            sockfd_t probe = connectClient(ControlServer::kPort);
            if (probe == kBadSock) { survived = false; break; }
            uint8_t sreq[6]; uint16_t sid = 0xFFFFu;
            std::memcpy(sreq, &sid, 2); std::memcpy(sreq + 2, &z, 4);
            if (!sendAll(probe, sreq, 6)) { survived = false; closeSock(probe); break; }
            uint8_t cnt[2];
            if (!recvAll(probe, cnt, 2)) { survived = false; closeSock(probe); break; }
            const uint16_t c = (uint16_t)(cnt[0] | (cnt[1] << 8));
            std::vector<uint8_t> body((size_t)c * 6u);
            recvAll(probe, body.data(), body.size());
            if (c != ControlServer::kParamCount) survived = false;
            closeSock(probe);
        }
        check(survived,
              "a client that vanishes mid-reply does not kill the process (SIGPIPE on a dead peer)");
    }

    // ── stop() must unblock accept() and join within a bounded time ─────────
    {
        auto t0 = std::chrono::steady_clock::now();
        srv.stop();
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                      std::chrono::steady_clock::now() - t0).count();
        std::printf("  [dbg] stop() returned in %lld ms\n", (long long)ms);
        check(ms < 2000, "stop() unblocked accept() and joined < 2s");
    }

   #if defined(_WIN32)
    WSACleanup();
   #endif

    std::printf(g_failures == 0 ? "=== ALL PASS (0 failures) ===\n"
                                : "=== %d FAILURE(S) ===\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
