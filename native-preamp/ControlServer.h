// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// ControlServer — Phase 3, Task 2 + Phase 3, Task 3 (bidirectional dump).
//
// Localhost TCP control receiver: listens on 127.0.0.1:51099, reads a stream
// of 6-byte little-endian frames from a single connected client, and for each
// complete frame calls core.pushParam() to enqueue the update into the RT-safe
// SPSC queue that InputCore.drainParams() consumes at the top of process().
//
// ─── Wire format (fixed — Rust bridge must match exactly) ──────────────────
//   WRITE frame (bridge → engine): 6 bytes LE = {uint16_t id, float32 norm}.
//     id must be < ParamId::_COUNT; norm_val is clamped to [0, 1].
//     Out-of-range ids and NaN/Inf are silently dropped.
//
//   CURRENT-STATE DUMP REQUEST (bridge → engine): one 6-byte frame id = 0xFFFF.
//     value field is ignored.  The sentinel 0xFFFF is never a valid ParamId
//     (_COUNT is nowhere near 65535), so it is unambiguous.
//
//   DEFAULTS DUMP REQUEST (bridge → engine): one 6-byte frame id = 0xFFFE.
//     value field is ignored.  Returns the canonical compile-time defaults
//     (kDefaultNorm[]) — i.e. what the engine will produce after applyDefaults()
//     with no webapp overrides.  Same wire format as 0xFFFF response but sourced
//     from static const data (RT-safe, no atomics).
//
//   DUMP RESPONSE (engine → bridge, for both 0xFFFF and 0xFFFE):
//     [uint16_t count LE][count × {uint16_t id LE, float32 norm LE}]
//     count  = InputCore::kParamCount, little-endian.
//     Total  = 2 + kParamCount * 6 bytes = InputCore::kSnapshotBytes.
//     (No literal here on purpose: kParamCount is derived from ParamId::_COUNT, which
//     grows every time a param is added — a number written down here is a number that
//     goes stale. It said 221 while the engine shipped 251.)
//     The bridge reads exactly (2 + count * 6) bytes and decodes each entry
//     as (id, norm01).  id increases monotonically from 0 to _COUNT-1.
//
//   ROUTABLE-SURFACE DECLARATION REQUEST (bridge → engine): one 6-byte frame
//     id = 0xFFF9, value ignored.  Story 7.6.  Response:
//       [uint16_t len LE][len bytes]
//     where the payload is defined by host/RoutingDeclaration.h.  This is the
//     FIRST variable-length reply on this protocol — hence the length prefix, so
//     the reader knows how much to consume without parsing and the socket stays
//     framed for the next request.  A host that registered no provider (the Bela)
//     still answers, with routable=false: "nothing routable" is a value the bridge
//     reads, not something it infers from silence.  Bounded by
//     nxhost::kRoutingDeclMaxBytes; a reader MUST refuse a larger len.
//
//   APPLY ROUTING MAP REQUEST (bridge → engine): one 6-byte frame id = 0xFFF8
//     whose value field carries the PAYLOAD LENGTH, immediately followed by that
//     many payload bytes (layout: nxhost::IRoutingProvider::applyRouting).  Story
//     7.6, and the only request on this protocol with a body — the length rides in
//     the existing value field precisely so the fixed 6-byte framing is untouched.
//     Response:
//       [uint8_t ok][uint16_t textLen LE][textLen bytes UTF-8]
//     text = the refusal reason (ok=0) or '\n'-separated warnings (ok=1), so the
//     caller can report an outcome even when the map was refused.  A length other
//     than nxhost::kRoutingApplyBytes is answered with a refusal and then the
//     connection is DROPPED: we cannot know how many bytes belong to the request,
//     so the stream is unrecoverable.
//
//   The receiver accumulates bytes across read() calls; every complete 6 bytes
//   is one (id, value) message.  Partial frames are held until the next read.
//   Frame payloads are raw little-endian memcpy on every platform (all targets
//   here are LE); the shim below MUST NOT byte-swap them.
//
// ─── Threading model ───────────────────────────────────────────────────────
//   start() spawns ONE non-RT std::thread (no CPU affinity — defaults to
//   core 0, which is the non-isolated non-RT core on this Bela device).
//   This thread is the SINGLE producer of the SPSC queue; process() on the
//   RT audio thread is the SINGLE consumer.  The SPSC invariant is preserved.
//   The socket thread NEVER touches audio buffers or RT state directly — it
//   only calls the engine's public pushParam()/snapshot() APIs.
//   snapshot() reads relaxed atomics — safe from any non-RT thread.
//
//   stop() sets a flag, closes the listening socket (unblocks accept()), and
//   joins the thread.  Call from cleanup() — safe to call even if start()
//   was never called or already stopped.
//
// ─── Portability (story 7.2) ────────────────────────────────────────────────
//   The socket syscalls go through the tiny nxsock:: shim below so the same
//   protocol/threading code runs on POSIX (Linux/Bela/macOS — UNCHANGED) and on
//   Windows (Winsock). The shim wraps ONLY the ~8 calls that differ: the socket
//   type/sentinel, WSAStartup, closesocket vs close, WSAGetLastError vs errno,
//   and the char*/int argument differences of recv/send/setsockopt. The wire
//   protocol, framing, sentinel dispatch and std::thread lifecycle are identical
//   on every platform. The Windows paths are COMPILE-VERIFIED only in 7.2 (no
//   Windows CI here); the end-to-end check lands in story 7.4 where the bridge
//   runs on Windows.
//
// C++14-clean; no exceptions thrown in the socket thread.
// ───────────────────────────────────────────────────────────────────────────

#include "host/RoutingDeclaration.h"   // story 7.6: the 0xFFF9 declaration payload + provider seam
                                      // (platform-free, standard headers only — safe on the Bela,
                                      //  which registers no provider and so declares nothing).
#include <thread>
#include <atomic>
#include <cstring>
#include <cstdint>
#include <cstdio>
#include <cmath>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
// NOGDI drops <wingdi.h> whose macros (e.g. ALTERNATE) collide with DSP enum
// members reached through the InputCore.h include below.
#ifndef NOGDI
#define NOGDI
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
// Link Ws2_32: the desktop CMake target links it explicitly; this pragma is a
// belt-and-suspenders for MSVC and is ignored by other toolchains.
#if defined(_MSC_VER)
#pragma comment(lib, "Ws2_32.lib")
#endif
#else
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <errno.h>
#endif

#include "InputCore.h"
#include "Params.h"

// ── nxsock: the thin platform socket shim (only the calls that differ) ───────
namespace nxsock {
#if defined(_WIN32)
using socket_t = SOCKET;
constexpr socket_t kInvalid = INVALID_SOCKET;
inline bool valid(socket_t s) noexcept { return s != kInvalid; }
// Process-lifetime WSAStartup; WSACleanup at process exit. Idempotent.
inline void ensureInit() noexcept {
    struct WsaGuard {
        WsaGuard() {
            WSADATA w;
            // WSAStartup returns the error code directly (WSAGetLastError is not
            // meaningful before init), so a later socket() failure would otherwise
            // report a generic error hiding the real cause. Log it distinctly.
            const int rc = ::WSAStartup(MAKEWORD(2, 2), &w);
            if (rc != 0)
                std::fprintf(stderr, "[ControlServer] WSAStartup failed (err %d)\n", rc);
        }
        ~WsaGuard() { ::WSACleanup(); }
    };
    static WsaGuard g;
}
inline void closeSock(socket_t s) noexcept { ::closesocket(s); }
inline bool wouldIntr() noexcept { return ::WSAGetLastError() == WSAEINTR; }
inline int recvN(socket_t s, void* b, int n) noexcept { return ::recv(s, static_cast<char*>(b), n, 0); }
inline int sendN(socket_t s, const void* b, int n) noexcept { return ::send(s, static_cast<const char*>(b), n, 0); }
// Winsock has no signals: a closed peer surfaces as an error return, never as SIGPIPE.
inline void suppressSigpipe(socket_t) noexcept {}
inline void logErr(const char* what) noexcept { std::fprintf(stderr, "[ControlServer] %s (WSA err %d)\n", what, ::WSAGetLastError()); }
#else
using socket_t = int;
constexpr socket_t kInvalid = -1;
inline bool valid(socket_t s) noexcept { return s >= 0; }
inline void ensureInit() noexcept {}
inline void closeSock(socket_t s) noexcept { ::close(s); }
inline bool wouldIntr() noexcept { return errno == EINTR; }
inline int recvN(socket_t s, void* b, int n) noexcept { return static_cast<int>(::recv(s, b, static_cast<size_t>(n), 0)); }

// MSG_NOSIGNAL is NOT an optimisation — without it this call can KILL THE ENGINE.
//
// Writing to a socket whose peer has gone raises SIGPIPE, and SIGPIPE's default disposition is to
// TERMINATE THE PROCESS. Found on the device 2026-07-28: the engine vanished mid-reply with no
// segfault, no OOM and nothing in dmesg, because a client had disconnected before its request was
// answered. Silent process death is the whole signature.
//
// This was never specific to one sentinel — sendDump (0xFFFF/0xFFFE) and sendSamplerStatus (0xFFFA)
// always had it. It stayed latent only because the bridge does not normally vanish mid-request; but
// stop-bridge.sh / start-bridge-native.sh are ROUTINE, so "restarting the web UI kills the audio" was
// always one unlucky moment away. Story 7.6 made it far more reachable by querying 0xFFF9 on a 1 s
// cadence instead of twice per connection.
//
// Linux/Bela have MSG_NOSIGNAL. macOS does not, and uses the SO_NOSIGPIPE socket option instead —
// set on every accepted socket (see the accept path). Both are applied; neither is a fallback for the
// other, because a platform that has neither must not silently compile to the killable version.
inline int sendN(socket_t s, const void* b, int n) noexcept {
#if defined(MSG_NOSIGNAL)
    return static_cast<int>(::send(s, b, static_cast<size_t>(n), MSG_NOSIGNAL));
#else
    return static_cast<int>(::send(s, b, static_cast<size_t>(n), 0));
#endif
}

// Suppress SIGPIPE for THIS socket on platforms with no MSG_NOSIGNAL (macOS/BSD). A no-op elsewhere.
// Called once per accepted client. Failure is ignored: on a platform that has MSG_NOSIGNAL the send
// flag already covers it, and on one that has neither there is nothing further to do here.
inline void suppressSigpipe(socket_t s) noexcept {
#if !defined(MSG_NOSIGNAL) && defined(SO_NOSIGPIPE)
    int one = 1;
    ::setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#else
    (void) s;
#endif
}
inline void logErr(const char* what) noexcept { std::perror(what); }
#endif
} // namespace nxsock

class ControlServer {
public:
    static constexpr uint16_t kPort       = 51099;
    static constexpr uint16_t kParamCount = static_cast<uint16_t>(ParamId::_COUNT);

    // No-arg constructor — call start() to activate.
    ControlServer() = default;
    ~ControlServer() { stop(); }

    // Non-copyable, non-movable.
    ControlServer(const ControlServer&)            = delete;
    ControlServer& operator=(const ControlServer&) = delete;

    // ── start() ────────────────────────────────────────────────────────────
    // Opens the listening socket and spawns the receiver thread.
    // Returns true on success; false if socket setup fails (logs to stderr).
    // Idempotent: a second call while running does nothing and returns true.
    bool start(InputCore& core) {
        if (running_.load(std::memory_order_relaxed))
            return true;

        nxsock::ensureInit(); // WSAStartup on Windows; no-op elsewhere.

        // Create TCP socket.
        serverFd_ = ::socket(AF_INET, SOCK_STREAM, 0);
        if (!nxsock::valid(serverFd_)) {
            nxsock::logErr("socket");
            serverFd_ = nxsock::kInvalid;
            return false;
        }

        // SO_REUSEADDR — no wait after restart. (Winsock wants a char* optval;
        // the cast is valid on POSIX too, which takes const void*.)
        {
            int yes = 1;
            ::setsockopt(serverFd_, SOL_SOCKET, SO_REUSEADDR,
                         reinterpret_cast<const char*>(&yes), sizeof(yes));
        }

        // Bind to 127.0.0.1:51099. (Bind values are frozen here — story 7.5
        // makes them configurable; 7.2 must not change them.)
        struct sockaddr_in addr;
        std::memset(&addr, 0, sizeof(addr));
        addr.sin_family      = AF_INET;
        addr.sin_port        = htons(kPort);
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

        if (::bind(serverFd_, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) != 0) {
            nxsock::logErr("bind");
            nxsock::closeSock(serverFd_);
            serverFd_ = nxsock::kInvalid;
            return false;
        }

        if (::listen(serverFd_, 1) != 0) {
            nxsock::logErr("listen");
            nxsock::closeSock(serverFd_);
            serverFd_ = nxsock::kInvalid;
            return false;
        }

        running_.store(true, std::memory_order_relaxed);
        thread_ = std::thread(&ControlServer::loop, this, &core);
        std::fprintf(stderr, "[ControlServer] listening on 127.0.0.1:%u\n", (unsigned)kPort);
        return true;
    }

    // ── setRoutingProvider() (story 7.6) ───────────────────────────────────
    // Register (or clear) the host's routable-surface provider, which answers the
    // 0xFFF9 declaration sentinel.  A host that never calls this — render.cpp on
    // the Bela today — answers "nothing routable", which is what makes the webapp's
    // routing page absent for a DECLARED reason instead of a hardcoded one (AC2).
    // Story 7.9 lights the appliance up by registering a provider here.
    //
    // Atomic because the desktop host learns its audio device after start(), so this
    // is legitimately called while the socket thread is running.  The provider must
    // outlive the server (or be cleared with nullptr first).
    void setRoutingProvider(nxhost::IRoutingProvider* p) noexcept {
        routing_.store(p, std::memory_order_release);
    }

    // ── stop() ─────────────────────────────────────────────────────────────
    // Signals the receiver thread to exit, unblocks any pending accept(), then
    // joins.  Safe to call multiple times.
    void stop() {
        if (!running_.exchange(false, std::memory_order_acq_rel))
            return; // was already stopped

#if defined(_WIN32)
        // AC2: on Winsock, closesocket() on a listener blocked in accept() on
        // another thread does not reliably unblock it. Guarantee it with a
        // loopback self-connect BEFORE closing: accept() returns our throwaway
        // client, the receiver sees running_==false and exits. (Compile-only in
        // 7.2; verify at runtime on Windows in 7.4.)
        wakeAccept();
#endif

        // Close the server socket — on POSIX this alone unblocks accept()
        // (EBADF/EINVAL), which the loop detects and exits cleanly.
        if (nxsock::valid(serverFd_)) {
            nxsock::closeSock(serverFd_);
            serverFd_ = nxsock::kInvalid;
        }

        if (thread_.joinable())
            thread_.join();

        std::fprintf(stderr, "[ControlServer] stopped\n");
    }

private:
#if defined(_WIN32)
    // Best-effort loopback self-connect to unblock a pending accept(). Errors
    // are ignored — this only needs to nudge accept() into returning.
    void wakeAccept() noexcept {
        nxsock::socket_t c = ::socket(AF_INET, SOCK_STREAM, 0);
        if (!nxsock::valid(c))
            return;
        struct sockaddr_in a;
        std::memset(&a, 0, sizeof(a));
        a.sin_family      = AF_INET;
        a.sin_port        = htons(kPort);
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        ::connect(c, reinterpret_cast<struct sockaddr*>(&a), sizeof(a));
        nxsock::closeSock(c);
    }
#endif

    // ── sendDump: write a dump response on a connected socket ──────────────
    // Shared helper for both 0xFFFF (current-state) and 0xFFFE (defaults).
    // Wire format:
    //   [uint16_t count LE][count × {uint16_t id LE, float32 norm LE}]
    //   count = kParamCount; total = 2 + kParamCount*6 = kSnapshotBytes.
    // Uses a single stack buffer; send() may partial-send, so we loop until done.
    static void sendDump(nxsock::socket_t fd, const uint8_t* frames) noexcept {
        static const unsigned kTotal = 2u + InputCore::kSnapshotBytes; // 1316
        uint8_t buf[2u + InputCore::kSnapshotBytes];
        buf[0] = (uint8_t)(InputCore::kParamCount & 0xFFu);
        buf[1] = (uint8_t)(InputCore::kParamCount >> 8u);
        std::memcpy(buf + 2, frames, InputCore::kSnapshotBytes);
        unsigned sent = 0;
        while (sent < kTotal) {
            const int n = nxsock::sendN(fd, buf + sent, static_cast<int>(kTotal - sent));
            if (n <= 0) break; // client disconnected / error — stop silently
            sent += static_cast<unsigned>(n);
        }
    }

    // ── sendSnapshot: current live-state dump (0xFFFF request) ──────────────
    static void sendSnapshot(nxsock::socket_t fd, const InputCore& core) noexcept {
        uint8_t frames[InputCore::kSnapshotBytes];
        core.snapshot(frames);
        sendDump(fd, frames);
    }

    // ── sendDefaults: canonical defaults dump (0xFFFE request) ──────────────
    // Reads only compile-time kDefaultNorm[] — trivially RT-safe.
    static void sendDefaults(nxsock::socket_t fd) noexcept {
        uint8_t frames[InputCore::kSnapshotBytes];
        InputCore::defaultsSnapshot(frames);
        sendDump(fd, frames);
    }

    // ── sendSamplerStatus: decode-failure mask (0xFFFA request) ─────────────
    // Wire format: [uint16_t mask LE] (2 bytes). Bit i = slot i failed to decode.
    static void sendSamplerStatus(nxsock::socket_t fd, const InputCore& core) noexcept {
        const uint16_t mask = core.samplerDecodeFailedMask();
        uint8_t buf[2] = { (uint8_t)(mask & 0xFFu), (uint8_t)((mask >> 8) & 0xFFu) };
        unsigned sent = 0;
        while (sent < 2u) {
            const int n = nxsock::sendN(fd, buf + sent, static_cast<int>(2u - sent));
            if (n <= 0) break; // client disconnected / error — stop silently
            sent += static_cast<unsigned>(n);
        }
    }

    // ── sendRoutingDecl: routable-surface declaration (0xFFF9 request) ──────
    // Wire format: [uint16_t len LE][len bytes], the payload defined in
    // host/RoutingDeclaration.h.  The FIRST variable-length reply on this protocol,
    // hence the length prefix: the bridge must know how much to read without
    // parsing, and the socket must stay framed for the next request.
    //
    // With no provider registered this still sends a well-formed declaration whose
    // routable flag is false — "nothing routable" is a value, not a silence.  A
    // reader that had to infer it from a timeout would report a merely-slow engine
    // as an engine with no routing.
    //
    // Non-RT thread; a fixed stack buffer, no allocation.  If the declaration does
    // not fit (it cannot — kRoutingDeclMaxBytes is its own bound) nothing is sent
    // rather than a truncated surface.
    static void sendRoutingDecl(nxsock::socket_t fd, nxhost::IRoutingProvider* p) noexcept {
        nxhost::RoutingDecl decl;                 // default = not routable
        if (p) p->declareRouting(decl);

        uint8_t payload[nxhost::kRoutingDeclMaxBytes];
        const unsigned len = nxhost::encodeRoutingDecl(decl, payload, sizeof(payload));
        if (len == 0 || len > 0xFFFFu) return;    // refuse rather than send a partial surface

        uint8_t hdr[2] = { (uint8_t)(len & 0xFFu), (uint8_t)((len >> 8) & 0xFFu) };
        unsigned sent = 0;
        while (sent < 2u) {
            const int n = nxsock::sendN(fd, hdr + sent, static_cast<int>(2u - sent));
            if (n <= 0) return;                   // client gone — stop silently
            sent += static_cast<unsigned>(n);
        }
        sent = 0;
        while (sent < len) {
            const int n = nxsock::sendN(fd, payload + sent, static_cast<int>(len - sent));
            if (n <= 0) return;
            sent += static_cast<unsigned>(n);
        }
    }

    // ── sendRoutingResult: apply outcome (0xFFF8 reply) ─────────────────────
    // Wire format: [uint16_t len LE][body], body = [uint8_t ok][uint16_t textLen LE][textLen bytes UTF-8].
    // The outer [u16 len] mirrors sendRoutingDecl: the bridge's generic sentinel reader strips a u16
    // length from EVERY reply, so the apply reply MUST carry one too. (Story 7.6 code review: without
    // the prefix, a clean reply [01,00,00] was misread as len=1 and reported to the operator as a
    // failure even though the map applied; a reply with text was misframed and dropped the socket.)
    // `text` is the refusal reason when ok==0, or zero or more '\n'-separated
    // warnings when ok==1 — so the bridge can answer its POST with the outcome
    // EVEN ON A REFUSAL, instead of a bare status the operator cannot act on.
    static void sendRoutingResult(nxsock::socket_t fd, bool ok, const char* text) noexcept {
        unsigned tlen = 0;
        while (text[tlen] != '\0' && tlen < nxhost::kRoutingMsgMax) ++tlen;
        // body = [ok][u16 tlen] + text; tlen <= kRoutingMsgMax (1024) so bodyLen always fits a u16.
        const unsigned bodyLen = 3u + tlen;
        uint8_t hdr[5] = { (uint8_t)(bodyLen & 0xFFu), (uint8_t)((bodyLen >> 8) & 0xFFu),
                           (uint8_t)(ok ? 1 : 0),
                           (uint8_t)(tlen & 0xFFu), (uint8_t)((tlen >> 8) & 0xFFu) };
        unsigned sent = 0;
        while (sent < 5u) {
            const int n = nxsock::sendN(fd, hdr + sent, static_cast<int>(5u - sent));
            if (n <= 0) return;
            sent += static_cast<unsigned>(n);
        }
        sent = 0;
        while (sent < tlen) {
            const int n = nxsock::sendN(fd, reinterpret_cast<const uint8_t*>(text) + sent,
                                       static_cast<int>(tlen - sent));
            if (n <= 0) return;
            sent += static_cast<unsigned>(n);
        }
    }

    // ── Receiver loop (runs on non-RT thread) ──────────────────────────────
    void loop(InputCore* core) {
        while (running_.load(std::memory_order_relaxed)) {
            // ── Accept one client ─────────────────────────────────────────
            nxsock::socket_t clientFd = ::accept(serverFd_, nullptr, nullptr);
            if (!nxsock::valid(clientFd)) {
                // EINTR is OK; any other error means server socket was closed.
                if (nxsock::wouldIntr())
                    continue;
                // Server socket closed (stop() was called) or fatal error.
                break;
            }

            // Before ANY reply can be written to this client: on macOS/BSD this is what stops a
            // vanished peer from killing the process (Linux/Bela use MSG_NOSIGNAL in sendN).
            nxsock::suppressSigpipe(clientFd);

            std::fprintf(stderr, "[ControlServer] client connected\n");

            // ── Drain frames from this client ────────────────────────────
            // Frame: 6 bytes LE = uint16_t id + float32 value.
            static const int kFrameSize = 6;
            uint8_t buf[256];   // accumulation buffer (stack; no alloc)
            int     held = 0;   // bytes currently held in buf
            // Set by a sentinel that leaves the byte stream unrecoverable (story 7.6:
            // a 0xFFF8 whose declared payload length we cannot interpret, or a client
            // that vanished mid-payload). Drops the connection instead of mis-framing
            // every later param write; the bridge reconnects.
            bool    dropClient = false;

            while (running_.load(std::memory_order_relaxed)) {
                // Read as many bytes as fit in the buffer after what's held.
                const int space = static_cast<int>(sizeof(buf)) - held;
                const int n = nxsock::recvN(clientFd, buf + held, space);

                if (n <= 0) {
                    // 0 = client closed connection; -1 = error.
                    if (n < 0 && nxsock::wouldIntr())
                        continue;
                    break; // disconnected → go back to accept()
                }

                held += n;

                // Process all complete 6-byte frames in the buffer.
                int offset = 0;
                while (held - offset >= kFrameSize) {
                    const uint8_t* f = buf + offset;

                    // Decode uint16_t id (LE).
                    uint16_t id;
                    std::memcpy(&id, f, 2);

                    // Decode float32 value (LE, IEEE-754).
                    float val;
                    std::memcpy(&val, f + 2, 4);

                    offset += kFrameSize;

                    // ── Sentinel: current-state dump (0xFFFF) ────────────
                    // id == 0xFFFF means "send me all CURRENT param values".
                    // Respond inline on this socket: [u16 count][count frames].
                    // snapshot() reads relaxed atomics — RT-safe, no lock.
                    if (id == 0xFFFFu) {
                        sendSnapshot(clientFd, *core);
                        continue;
                    }

                    // ── Sentinel: defaults dump (0xFFFE) ─────────────────
                    // id == 0xFFFE means "send me the canonical DEFAULT norms".
                    // Same wire format as 0xFFFF but sourced from kDefaultNorm[]
                    // (compile-time static const — no atomics, trivially safe).
                    if (id == 0xFFFEu) {
                        sendDefaults(clientFd);
                        continue;
                    }

                    // ── Sentinel: note on (0xFFFC) — value carries MIDI note ──
                    if (id == 0xFFFCu) {
                        core->pushNoteOn((int) val);
                        continue;
                    }
                    // ── Sentinel: note off (0xFFFB) ───────────────────────────
                    if (id == 0xFFFBu) {
                        core->pushNoteOff((int) val);
                        continue;
                    }
                    // ── Sentinel: reload samples (0xFFFD) — non-RT reconcile ──
                    if (id == 0xFFFDu) {
                        core->reloadSamplesFromConfig();
                        continue;
                    }

                    // ── Sentinel: sampler decode-failure status (0xFFFA) ──────
                    // Responds inline with [u16 mask LE]: bit i set => slot i is
                    // configured but failed to decode. The reload (0xFFFD) runs
                    // synchronously on this same thread, so a 0xFFFD→0xFFFA pair
                    // on one connection always reads a freshly-reconciled mask.
                    if (id == 0xFFFAu) {
                        sendSamplerStatus(clientFd, *core);
                        continue;
                    }

                    // ── Sentinel: routable-surface declaration (0xFFF9) ───────
                    // Story 7.6: replies inline with [u16 len][payload] (see
                    // sendRoutingDecl). Answered even with no provider registered,
                    // in which case the payload says routable=false — the Bela's
                    // answer today, and the seam story 7.9 fills in.
                    if (id == 0xFFF9u) {
                        sendRoutingDecl(clientFd, routing_.load(std::memory_order_acquire));
                        continue;
                    }

                    // ── Sentinel: apply a routing map (0xFFF8) ────────────────
                    // Story 7.6. The FIRST request on this protocol that carries a
                    // PAYLOAD. Its length travels in the frame's float32 value
                    // field, so the 6-byte framing this accumulator depends on is
                    // untouched — a second frame shape would have to be
                    // disambiguated from a param write, and there is nothing in a
                    // 6-byte frame to disambiguate it with.
                    //
                    // Reply: [u16 len][u8 ok][u16 tlen][text] — see sendRoutingResult.
                    if (id == 0xFFF8u) {
                        // The length is peer-supplied, and the ONLY length this
                        // engine's port vocabulary can mean is kRoutingApplyBytes.
                        // Anything else means we do not know how many bytes belong
                        // to this request — so the stream is unrecoverable and the
                        // connection is dropped after answering. (The bridge
                        // reconnects; a mis-framed stream would corrupt every later
                        // param write instead.)
                        // Require an exact non-negative integer: a fractional length (a malformed
                        // peer) would otherwise TRUNCATE to (unsigned)val and could silently match
                        // kRoutingApplyBytes. 0xFFFFFFFFu forces the refusal path below.
                        const unsigned want = (std::isfinite(val) && val >= 0.f
                                               && val == (float)(unsigned)val)
                                            ? (unsigned)val : 0xFFFFFFFFu;
                        if (want != nxhost::kRoutingApplyBytes) {
                            sendRoutingResult(clientFd, false,
                                "Unexpected routing payload length for this engine.");
                            dropClient = true;
                            break;
                        }

                        uint8_t payload[nxhost::kRoutingApplyBytes];
                        // Part of the payload may already sit in the accumulator
                        // (one recv() can deliver the frame and its body together);
                        // take that first, then read the remainder from the socket.
                        const unsigned inBuf  = (unsigned)(held - offset);
                        const unsigned fromBuf = inBuf < want ? inBuf : want;
                        std::memcpy(payload, buf + offset, fromBuf);
                        offset += (int)fromBuf;
                        unsigned have = fromBuf;
                        while (have < want) {
                            const int r = nxsock::recvN(clientFd, payload + have,
                                                        static_cast<int>(want - have));
                            if (r <= 0) {
                                if (r < 0 && nxsock::wouldIntr()) continue;
                                dropClient = true;   // disconnected mid-payload
                                break;
                            }
                            have += (unsigned)r;
                        }
                        if (dropClient) break;

                        char msg[nxhost::kRoutingMsgMax];
                        msg[0] = '\0';
                        nxhost::IRoutingProvider* p = routing_.load(std::memory_order_acquire);
                        bool ok = false;
                        if (p) ok = p->applyRouting(payload, want, msg, sizeof(msg));
                        else    std::snprintf(msg, sizeof(msg),
                                              "This host does not offer audio routing.");
                        sendRoutingResult(clientFd, ok, msg);
                        continue;
                    }

                    // ── Validate ──────────────────────────────────────────
                    // Drop out-of-range id.
                    if (id >= kParamCount)
                        continue;

                    // Drop NaN/Inf and clamp to [0, 1].
                    if (!std::isfinite(val))
                        continue;
                    if (val < 0.f) val = 0.f;
                    if (val > 1.f) val = 1.f;

                    // ── Push into SPSC queue (single producer) ────────────
                    // pushParam is wait-free and alloc/lock-free.
                    // If the queue is full, the frame is silently dropped
                    // (process() drains ~1 ms; 1024-slot queue at 5 frames/s
                    // is never full in practice).
                    core->pushParam(ParamMsg{id, val});
                }

                if (dropClient)
                    break;   // out of the recv loop → back to accept()

                // Shift remaining partial frame to front.
                if (offset > 0 && held > offset) {
                    std::memmove(buf, buf + offset, static_cast<size_t>(held - offset));
                }
                held -= offset;
            }

            nxsock::closeSock(clientFd);
            std::fprintf(stderr, "[ControlServer] client disconnected\n");
        }
    }

    // ── State ───────────────────────────────────────────────────────────────
    std::atomic<bool>  running_  { false };
    nxsock::socket_t   serverFd_ { nxsock::kInvalid };
    std::thread        thread_;
    // Story 7.6: the host's routable-surface provider, or null on a host that offers
    // no routing (the Bela). Read by the socket thread on every 0xFFF9; written by
    // the host thread, which may do so after start() when the device is chosen.
    std::atomic<nxhost::IRoutingProvider*> routing_ { nullptr };
};
